// MSL text for the Metal backend: the prelude every stage gets, a structural check of MSL text and the
// Metal rules of an RHI shader description (RHI.hpp). These run on every platform, so the MSL the engine
// writes (OkayShader surfaces, the RHI's own passes) is checked on Linux even though Apple's compiler is
// not here. They are NOT a compiler: they catch the mistakes a text generator makes (an unbalanced brace,
// a helper used before it is written, a name never declared, a wrong attribute, a missing binding).
//
// Written by us from Apple's Metal Shading Language Specification (lexical rules are C++14's; the
// attribute list of section 5 (function and variable attributes: [[stage_in]], [[buffer(n)]],
// [[texture(n)]], [[sampler(n)]], [[attribute(n)]], [[position]], [[vertex_id]] ...); the standard library
// of section 6 (math, common, geometric, relational and texture functions)) and the C++ standard. No code
// from any compiler or shader tool.
#include "okay/Render/RHI/RHI.hpp"

#include <cctype>
#include <cstddef>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace okay {
namespace rhi {

const char* const kMslPrelude =
    "#include <metal_stdlib>\n"
    "using namespace metal;\n"
    "#define OKAY_RHI_METAL 1\n"
    // The RHI's clip space is OpenGL's (z from -w to w, NDC y = -1 is texture row 0). Metal wants z/w in 0..1 and
    // puts NDC y = +1 at row 0 (its viewport and textures start at the top), so y is flipped and z remapped. With y
    // flipped, the RHI's viewport y and [[position]] (= the RHI fragCoord) need no change, and the RHI's
    // counter-clockwise front faces are Metal's clockwise ones (MetalDevice.mm sets the winding to match).
    "float4 rhiClip(float4 p) { return float4(p.x, -p.y, (p.z + p.w) * 0.5, p.w); }\n";

namespace {

struct Tok {
    enum Kind { Ident, Number, Punct, Attr } kind = Punct;
    std::string text;
    int line = 1;
};

bool IdentStart(char c) { return std::isalpha((unsigned char)c) || c == '_'; }
bool IdentChar(char c) { return std::isalnum((unsigned char)c) || c == '_'; }

// Words that are not names: C++ / MSL keywords, address spaces, function qualifiers, namespaces we use.
const std::unordered_set<std::string>& Keywords() {
    static const std::unordered_set<std::string> k = {
        "struct", "return", "if", "else", "for", "while", "do", "break", "continue", "true", "false", "const", "constexpr",
        "static", "inline", "using", "namespace", "metal", "vertex", "fragment", "kernel", "constant", "device", "thread",
        "threadgroup", "template", "typedef", "enum", "switch", "case", "default", "sizeof", "static_cast", "as_type",
        "access", "filter", "address", "coord", "mip_filter", "compare_func",
    };
    return k;
}

// Scalar, vector, matrix, texture and sampler types (MSL specification, section 2).
bool BuiltinType(const std::string& s) {
    static const std::unordered_set<std::string> base = {"void", "bool", "char", "uchar", "short", "ushort", "int", "uint",
                                                          "long", "ulong", "half", "float", "size_t", "sampler",
                                                          "atomic_uint", "atomic_int"};   // section 2.5 atomic types
    if (base.count(s)) return true;
    static const char* const vec[] = {"bool", "char", "uchar", "short", "ushort", "int", "uint", "half", "float"};
    for (const char* v : vec) {
        const std::string b = v;
        for (char n = '2'; n <= '4'; ++n) {
            if (s == b + n || s == "packed_" + b + n) return true;
            if (b == "half" || b == "float")
                for (char m = '2'; m <= '4'; ++m) if (s == b + n + 'x' + m) return true;
        }
    }
    static const std::unordered_set<std::string> tex = {"texture1d", "texture2d", "texture3d", "texturecube", "texture2d_array",
                                                         "texture2d_ms", "depth2d", "depth2d_array", "depthcube", "depth2d_ms"};
    return tex.count(s) != 0;
}

// Standard library functions (MSL specification, section 6) the engine's MSL may call.
const std::unordered_set<std::string>& LibraryFunctions() {
    static const std::unordered_set<std::string> f = {
        "sin", "cos", "tan", "asin", "acos", "atan", "atan2", "sinh", "cosh", "tanh", "exp", "exp2", "exp10", "log", "log2",
        "log10", "pow", "powr", "sqrt", "rsqrt", "abs", "fabs", "sign", "floor", "ceil", "fract", "round", "rint", "trunc",
        "fmod", "fmin", "fmax", "min", "max", "clamp", "saturate", "mix", "step", "smoothstep", "fma", "length",
        "length_squared", "distance", "distance_squared", "dot", "cross", "normalize", "reflect", "refract", "faceforward",
        "select", "all", "any", "isnan", "isinf", "isfinite", "discard_fragment", "dfdx", "dfdy", "fwidth",
        "level",   // a sampling option (section 6.12: texture.sample(s, coord, level(lod))), used by OkayShader programs' sampleLevel
        "bias",    // a sampling option (section 6.12: texture.sample(s, coord, bias(b))), used by OkayShader programs' sampleBias
        "atomic_fetch_add_explicit", "memory_order_relaxed",   // section 6.15 atomics (OkayShader compute programs' addInstance)
    };
    return f;
}

// The attribute names section 5 of the specification lists for the stages the RHI uses.
bool KnownAttribute(const std::string& name) {
    static const std::unordered_set<std::string> a = {
        "stage_in", "buffer", "texture", "sampler", "attribute", "position", "color", "user", "flat", "center_perspective",
        "center_no_perspective", "sample_perspective", "vertex_id", "instance_id", "base_vertex", "base_instance",
        "front_facing", "point_coord", "point_size", "depth", "sample_id", "sample_mask", "clip_distance", "invariant",
        "thread_position_in_grid", "threadgroup_position_in_grid", "thread_position_in_threadgroup", "function_constant",
    };
    return a.count(name) != 0;
}

std::string At(int line) { return " (line " + std::to_string(line) + ")"; }

// Split into tokens. Comments and preprocessor lines (except a #define's name) are dropped; [[...]] becomes one Attr token.
std::string Lex(const std::string& s, std::vector<Tok>& out, std::vector<Tok>& defines) {
    int line = 1;
    bool lineStart = true;
    std::size_t i = 0;
    const std::size_t n = s.size();
    while (i < n) {
        const char c = s[i];
        if (c == '\n') { ++line; lineStart = true; ++i; continue; }
        if (c == ' ' || c == '\t' || c == '\r') { ++i; continue; }
        if (c == '/' && i + 1 < n && s[i + 1] == '/') { while (i < n && s[i] != '\n') ++i; continue; }
        if (c == '/' && i + 1 < n && s[i + 1] == '*') {
            const int startLine = line;
            i += 2;
            while (i + 1 < n && !(s[i] == '*' && s[i + 1] == '/')) { if (s[i] == '\n') ++line; ++i; }
            if (i + 1 >= n) return "a /* comment is never closed" + At(startLine);
            i += 2;
            continue;
        }
        if (c == '#' && lineStart) {
            std::size_t e = i; while (e < n && s[e] != '\n') ++e;
            const std::string dir = s.substr(i, e - i);
            if (dir.rfind("#define", 0) == 0) {
                std::size_t k = 7; while (k < dir.size() && dir[k] == ' ') ++k;
                std::size_t m = k; while (m < dir.size() && IdentChar(dir[m])) ++m;
                if (m == k) return "#define without a name" + At(line);
                defines.push_back({Tok::Ident, dir.substr(k, m - k), line});
            } else if (dir.rfind("#include", 0) != 0 && dir.rfind("#pragma", 0) != 0) {
                return "unexpected preprocessor line '" + dir + "'" + At(line);
            }
            i = e;
            continue;
        }
        lineStart = false;
        if (c == '"' || c == '\'') return "a string or character literal (MSL shaders have none)" + At(line);
        if (IdentStart(c)) {
            std::size_t e = i; while (e < n && IdentChar(s[e])) ++e;
            out.push_back({Tok::Ident, s.substr(i, e - i), line});
            i = e;
            continue;
        }
        if (std::isdigit((unsigned char)c) || (c == '.' && i + 1 < n && std::isdigit((unsigned char)s[i + 1]))) {
            std::size_t e = i;
            while (e < n && (IdentChar(s[e]) || s[e] == '.' || ((s[e] == '+' || s[e] == '-') && (s[e - 1] == 'e' || s[e - 1] == 'E'))))
                ++e;
            out.push_back({Tok::Number, s.substr(i, e - i), line});
            i = e;
            continue;
        }
        if (c == '[' && i + 1 < n && s[i + 1] == '[') {
            const std::size_t close = s.find("]]", i + 2);
            if (close == std::string::npos) return "a [[ attribute is never closed" + At(line);
            const std::string body = s.substr(i + 2, close - i - 2);
            std::size_t k = 0; while (k < body.size() && body[k] == ' ') ++k;
            std::size_t m = k; while (m < body.size() && IdentChar(body[m])) ++m;
            const std::string name = body.substr(k, m - k);
            if (!KnownAttribute(name)) return "unknown attribute [[" + body + "]]" + At(line);
            out.push_back({Tok::Attr, body, line});
            i = close + 2;
            continue;
        }
        if (c == ':' && i + 1 < n && s[i + 1] == ':') { out.push_back({Tok::Punct, "::", line}); i += 2; continue; }
        out.push_back({Tok::Punct, std::string(1, c), line});
        ++i;
    }
    return "";
}

} // namespace

std::string CheckMslText(const std::string& text) {
    std::vector<Tok> t, defines;
    const std::string lexErr = Lex(text, t, defines);
    if (!lexErr.empty()) return lexErr;

    // 1. Brackets balanced and nested right.
    std::vector<const Tok*> stack;
    for (const Tok& k : t) {
        if (k.kind != Tok::Punct) continue;
        const char c = k.text[0];
        if (k.text.size() != 1) continue;
        if (c == '(' || c == '[' || c == '{') stack.push_back(&k);
        else if (c == ')' || c == ']' || c == '}') {
            const char want = c == ')' ? '(' : c == ']' ? '[' : '{';
            if (stack.empty()) return std::string("'") + c + "' with nothing open" + At(k.line);
            if (stack.back()->text[0] != want)
                return std::string("'") + c + "' closes '" + stack.back()->text + "' opened on line " + std::to_string(stack.back()->line) + At(k.line);
            stack.pop_back();
        }
    }
    if (!stack.empty()) return "'" + stack.back()->text + "' is never closed" + At(stack.back()->line);

    // 2. Declarations: struct names, then any name that follows a type (directly, or after `*`, `&` or a closing
    //    template `>` that follows one), i.e. variables, parameters, members and functions.
    std::unordered_set<std::string> types;
    std::unordered_map<std::string, std::size_t> declaredAt;   // first declaring token index
    for (std::size_t i = 0; i + 1 < t.size(); ++i)
        if (t[i].kind == Tok::Ident && t[i].text == "struct" && t[i + 1].kind == Tok::Ident) {
            types.insert(t[i + 1].text);
            declaredAt.emplace(t[i + 1].text, i + 1);
        }
    auto isType = [&](std::size_t j) { return t[j].kind == Tok::Ident && (BuiltinType(t[j].text) || types.count(t[j].text)); };
    // Is token j the end of a type (so the identifier after it is being declared)?
    auto typeEndsAt = [&](std::size_t j) -> bool {
        if (isType(j)) return true;
        if (t[j].kind != Tok::Punct) return false;
        if ((t[j].text == "*" || t[j].text == "&") && j > 0) return isType(j - 1) || (t[j - 1].text == ">" && j > 1);
        if (t[j].text == ">") {   // texture2d<float> / texture2d<float, access::read>
            std::size_t k = j; int depth = 0;
            while (k > 0) {
                if (t[k].text == ">") ++depth;
                else if (t[k].text == "<" && --depth == 0) break;
                --k;
            }
            return k > 0 && depth == 0 && isType(k - 1);
        }
        return false;
    };
    for (std::size_t i = 1; i < t.size(); ++i) {
        if (t[i].kind != Tok::Ident || Keywords().count(t[i].text) || BuiltinType(t[i].text)) continue;
        if (t[i - 1].text == "." || t[i - 1].text == "::") continue;
        if (typeEndsAt(i - 1)) declaredAt.emplace(t[i].text, i);
    }

    // 3. Uses: every other identifier must be declared earlier, a #define, a keyword, a type or a library function.
    std::unordered_set<std::string> defined;
    for (const Tok& d : defines) defined.insert(d.text);
    for (std::size_t i = 0; i < t.size(); ++i) {
        const Tok& k = t[i];
        if (k.kind != Tok::Ident) continue;
        const std::string& w = k.text;
        if (Keywords().count(w) || BuiltinType(w) || defined.count(w)) continue;
        if (i > 0 && (t[i - 1].text == "." || t[i - 1].text == "::")) continue;   // member, swizzle or method; enum value
        if (i + 1 < t.size() && t[i + 1].text == "::") continue;                   // a namespace / enum name
        auto it = declaredAt.find(w);
        if (it == declaredAt.end()) {
            if (LibraryFunctions().count(w)) continue;
            return "unknown name '" + w + "'" + At(k.line);
        }
        if (it->second > i) return "'" + w + "' is used before it is declared" + At(k.line);
    }
    return "";
}

std::string ValidateMslDesc(const ShaderDesc& d) {
    if (d.mslVertex.empty() || d.mslFragment.empty()) return "no MSL";
    auto has = [](const std::string& s, const std::string& what) { return s.find(what) != std::string::npos; };
    if (!has(d.mslVertex, "vertex ") || !has(d.mslVertex, " rhiVertex(")) return "the MSL vertex stage has no `vertex ... rhiVertex(`";
    if (!has(d.mslFragment, "fragment ") || !has(d.mslFragment, " rhiFragment(")) return "the MSL fragment stage has no `fragment ... rhiFragment(`";
    if (!has(d.mslVertex, "rhiClip(")) return "the MSL vertex stage does not return rhiClip(position)";
    if (!has(d.mslVertex, "[[position]]")) return "the MSL vertex stage has no [[position]] output";
    if (!d.attributes.empty() && !has(d.mslVertex, "[[stage_in]]")) return "the MSL vertex stage has no [[stage_in]] input";
    for (std::size_t i = 0; i < d.attributes.size(); ++i)
        if (!has(d.mslVertex, "[[attribute(" + std::to_string(i) + ")]]"))
            return "vertex attribute " + std::to_string(i) + " (" + d.attributes[i] + ") is not [[attribute(" + std::to_string(i) + ")]]";
    const std::string both = d.mslVertex + d.mslFragment;
    if (d.uniformBytes && !has(both, "[[buffer(0)]]")) return "the uniform block is not at [[buffer(0)]]";
    if (has(both, "[[buffer(" + std::to_string(kMslVertexBuffer) + ")]]")) return "buffer kMslVertexBuffer is the vertex data's";
    for (const UniformField& f : d.uniforms)
        if (!has(both, f.name)) return "uniform '" + f.name + "' is not in the MSL";
    for (std::size_t i = 0; i < d.textures.size(); ++i) {
        const std::string n = std::to_string(i);
        if (!has(d.mslFragment, "[[texture(" + n + ")]]") || !has(d.mslFragment, "[[sampler(" + n + ")]]"))
            return "texture slot " + n + " (" + d.textures[i] + ") is not at [[texture(" + n + ")]] with its sampler at [[sampler(" + n + ")]]";
    }
    std::string e = CheckMslText(std::string(kMslPrelude) + d.mslVertex);
    if (!e.empty()) return "MSL vertex stage: " + e;
    e = CheckMslText(std::string(kMslPrelude) + d.mslFragment);
    if (!e.empty()) return "MSL fragment stage: " + e;
    return "";
}

} // namespace rhi
} // namespace okay
