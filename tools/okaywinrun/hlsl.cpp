// okay-winrun's own HLSL compiler: the HLSL that the engine's and small shaders use, compiled to shader model 4 and 5
// (vs_4_0, ps_4_0, vs_4_1, ps_4_1, vs_5_0, ps_5_0, vs_5_1, ps_5_1) in a DXBC container, for D3DCompile (d3dcompiler.cpp).
//
// Written from:
// - Microsoft's HLSL reference (docs.microsoft.com, "Reference for HLSL"): the grammar of declarations, statements and
//   expressions (switch, initializer lists, arrays), the scalar, vector, matrix, struct, texture (Texture1D / 1DArray /
//   2D / 2DArray / 2DMS / 3D / Cube / CubeArray) and sampler types, semantics and register() (with register spaces,
//   "Resource binding in HLSL"), the interpolation modifiers, the intrinsic functions and their definitions (lerp,
//   smoothstep, reflect, ...), the texture methods, #include, and "Packing Rules for Constant Variables" (16-byte
//   registers, matrices column-major by default).
// - Microsoft's shader model 4 and 5 assembly references ("Shader Model 4 Assembly", "Shader Model 5 Assembly", "Shader
//   Model 5.1": each instruction and what it computes; 5.1's resource ranges with an ID, first and last register and a
//   space) and the token format of shader model 4 programs that Microsoft publishes with the Windows Driver Kit
//   (d3d10tokenizedprogramformat.hpp, read as a specification of bit fields and numbers; nothing copied): the version
//   and length tokens, opcode tokens (opcode, length, saturate, test-nonzero, return types), operand tokens (components,
//   mask / swizzle / select-1, type, index dimension and representation, extended modifiers) and the declarations
//   (indexable temps, resources with their dimension and return types).
// - The reflection structures in Microsoft's documentation (D3D11_SIGNATURE_PARAMETER_DESC, D3D11_SHADER_INPUT_BIND_DESC,
//   D3D11_SHADER_BUFFER_DESC, D3D11_SHADER_VARIABLE_DESC, D3D11_SHADER_TYPE_DESC, D3D12_SHADER_INPUT_BIND_DESC's space
//   and ID, and the D3D_* enumerations they use) for what the RDEF, ISGN and OSGN chunks hold. The container's chunk
//   layout and its checksum (MD5's rounds, RFC 1321, with the container's own last block), shader model 5's RDEF header
//   ("RD11" and its sizes), its longer variable and type entries, and how a value after a struct is packed were worked
//   out by looking at containers Wine's d3dcompiler_47 makes, used as a black box only; ContainerChecksum gives the same
//   16 bytes for them (tools/okayms/tests/test_winrun_d3d.cpp). Wine has no shader model 5.1: its 5.1 layout (binding
//   entries of 40 bytes with the space and ID) follows Microsoft's D3D12 reflection structures, and Wine's
//   disassembler reads the result.
// Our own design and code: one pass over the tokens of a function emits code directly; user functions are inlined at
// each call (a function's tokens are compiled again in its own scope; overloads are picked by argument types);
// variables live in whole temp registers, arrays outside constant buffers in indexable temps (x#).
//
// Not supported (a clear error, never wrong code): function-like macros using # or ##, geometry / hull / domain /
// compute shaders, UAVs and structured buffers, arrays of textures, arrays of arrays, arrays of structs outside constant
// buffers, arrays in structs, integer matrices in constant buffers, packoffset, continue inside switch (as Wine's
// compiler; a case falling through into the next after statements is refused too).
// acos / asin / atan / atan2 use polynomial approximations from Abramowitz and Stegun (InverseTrig says which).
#include "hlsl.hpp"

#include "okay/Core/StringUtil.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <set>

namespace okaywinrun {
namespace hlsl {
namespace {

struct CompileError {
    int line, col;
    std::string msg;
    std::string code;
};
[[noreturn]] void Fail(int line, int col, const std::string& msg, const char* code = "X3000") {
    throw CompileError{line, col, msg, code};
}

// ---------------------------------------------------------------------------------------------------------------
// Tokens and the preprocessor
// ---------------------------------------------------------------------------------------------------------------
enum class TK { Ident, Int, Float, Punct, String, Newline, End };
struct Tok {
    TK k = TK::End;
    std::string s;
    double f = 0;
    uint64_t i = 0;
    bool isUint = false;
    int line = 0, col = 0;
};

std::string Describe(const Tok& t) {
    if (t.k == TK::End) return "end of file";
    return "'" + t.s + "'";
}

std::vector<Tok> Lex(const std::string& src) {
    std::vector<Tok> out;
    int line = 1;
    size_t lineStart = 0;
    size_t i = 0;
    auto push = [&](TK k, size_t b, size_t e) {
        Tok t;
        t.k = k;
        t.s = src.substr(b, e - b);
        t.line = line;
        t.col = static_cast<int>(b - lineStart) + 1;
        out.push_back(t);
        return &out.back();
    };
    static const char* const kPunct[] = {"<<=", ">>=", "++", "--", "+=", "-=", "*=", "/=", "%=", "==", "!=", "<=", ">=",
                                         "&&", "||", "<<", ">>", "&=", "|=", "^=", "::"};
    while (i < src.size()) {
        const char c = src[i];
        if (c == '\n') {
            push(TK::Newline, i, i);
            ++i;
            ++line;
            lineStart = i;
            continue;
        }
        if (c == '\\' && (i + 1 < src.size()) && (src[i + 1] == '\n' || (src[i + 1] == '\r' && i + 2 < src.size() && src[i + 2] == '\n'))) {
            i += src[i + 1] == '\n' ? 2 : 3;  // a line continuation: no new line for the preprocessor
            ++line;
            lineStart = i;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v') { ++i; continue; }
        if (c == '/' && i + 1 < src.size() && src[i + 1] == '/') {
            while (i < src.size() && src[i] != '\n') ++i;
            continue;
        }
        if (c == '/' && i + 1 < src.size() && src[i + 1] == '*') {
            i += 2;
            while (i + 1 < src.size() && !(src[i] == '*' && src[i + 1] == '/')) {
                if (src[i] == '\n') { ++line; lineStart = i + 1; }
                ++i;
            }
            i += 2;
            continue;
        }
        if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
            size_t e = i;
            while (e < src.size() && (std::isalnum(static_cast<unsigned char>(src[e])) || src[e] == '_')) ++e;
            push(TK::Ident, i, e);
            i = e;
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(c)) || (c == '.' && i + 1 < src.size() && std::isdigit(static_cast<unsigned char>(src[i + 1])))) {
            size_t e = i;
            bool isFloat = false;
            Tok* t;
            if (c == '0' && e + 1 < src.size() && (src[e + 1] == 'x' || src[e + 1] == 'X')) {
                e += 2;
                while (e < src.size() && std::isxdigit(static_cast<unsigned char>(src[e]))) ++e;
                const uint64_t v = std::strtoull(src.substr(i + 2, e - i - 2).c_str(), nullptr, 16);
                bool u = false;
                while (e < src.size() && std::strchr("uUlL", src[e])) { u = u || src[e] == 'u' || src[e] == 'U'; ++e; }
                t = push(TK::Int, i, e);
                t->i = v;
                t->isUint = u;
                i = e;
                continue;
            }
            while (e < src.size() && std::isdigit(static_cast<unsigned char>(src[e]))) ++e;
            if (e < src.size() && src[e] == '.') {
                isFloat = true;
                ++e;
                while (e < src.size() && std::isdigit(static_cast<unsigned char>(src[e]))) ++e;
            }
            if (e < src.size() && (src[e] == 'e' || src[e] == 'E')) {
                size_t x = e + 1;
                if (x < src.size() && (src[x] == '+' || src[x] == '-')) ++x;
                if (x < src.size() && std::isdigit(static_cast<unsigned char>(src[x]))) {
                    isFloat = true;
                    e = x;
                    while (e < src.size() && std::isdigit(static_cast<unsigned char>(src[e]))) ++e;
                }
            }
            const std::string digits = src.substr(i, e - i);
            bool u = false;
            if (e < src.size() && std::strchr("fFhH", src[e])) { isFloat = true; ++e; }
            else if (e < src.size() && (src[e] == 'l' || src[e] == 'L')) {
                ++e;
                if (e < src.size() && (src[e] == 'f' || src[e] == 'F')) { isFloat = true; ++e; }
            } else if (e < src.size() && (src[e] == 'u' || src[e] == 'U')) { u = true; ++e; }
            t = push(isFloat ? TK::Float : TK::Int, i, e);
            if (isFloat) t->f = std::strtod(digits.c_str(), nullptr);
            else t->i = std::strtoull(digits.c_str(), nullptr, 10);
            t->isUint = u;
            i = e;
            continue;
        }
        if (c == '"') {
            size_t e = i + 1;
            while (e < src.size() && src[e] != '"' && src[e] != '\n') ++e;
            push(TK::String, i, e < src.size() ? e + 1 : e);
            i = e + 1;
            continue;
        }
        size_t len = 1;
        for (const char* p : kPunct) {
            const size_t n = std::strlen(p);
            if (src.compare(i, n, p) == 0 && n > len) len = n;
        }
        if (len == 1 && !std::strchr("+-*/%=<>!~&|^?:;,.()[]{}#", c)) {
            Fail(line, static_cast<int>(i - lineStart) + 1, std::string("invalid character '") + c + "'");
        }
        push(TK::Punct, i, i + len);
        i += len;
    }
    Tok end;
    end.k = TK::End;
    end.line = line;
    end.col = static_cast<int>(i - lineStart) + 1;
    out.push_back(end);
    return out;
}

struct Macro {
    bool function = false;
    std::vector<std::string> params;
    std::vector<Tok> body;
};

class Preprocessor {
public:
    std::map<std::string, Macro> macros;
    int depth = 0;  // #if expression and macro expansion nesting (a limit keeps hostile text from exhausting the stack)
    struct Deeper {
        int& d;
        Deeper(int& depth, const Tok& at) : d(depth) {
            if (++d > 400) Fail(at.line, at.col, "preprocessor expression or macro nested too deeply", "X1508");
        }
        ~Deeper() { --d; }
    };

    // #include: given the name and whether it was written <name>, gives the file's text (false: cannot be opened).
    std::function<bool(const std::string& name, bool system, std::string& text)> include;

    std::vector<Tok> Run(const std::vector<Tok>& raw) {
        std::vector<Tok> out = Lines(raw, 0);
        out.push_back(raw.back());
        return out;
    }

    std::vector<Tok> Lines(const std::vector<Tok>& raw, int includeDepth) {
        std::vector<Tok> out;
        struct Cond { bool parentActive, active, taken, sawElse; };
        std::vector<Cond> conds;
        size_t i = 0;
        while (i < raw.size() && raw[i].k != TK::End) {
            std::vector<Tok> line;
            while (raw[i].k != TK::Newline && raw[i].k != TK::End) line.push_back(raw[i++]);
            if (raw[i].k == TK::Newline) ++i;
            if (line.empty()) continue;
            const bool active = conds.empty() || conds.back().active;
            if (line[0].k == TK::Punct && line[0].s == "#") {
                const Tok& d = line.size() > 1 ? line[1] : line[0];
                const std::string dir = line.size() > 1 ? line[1].s : "";
                std::vector<Tok> rest(line.begin() + (line.size() > 1 ? 2 : 1), line.end());
                if (dir == "if" || dir == "ifdef" || dir == "ifndef") {
                    bool v = false;
                    if (active) {
                        if (dir == "if") v = Evaluate(rest, d) != 0;
                        else {
                            if (rest.empty() || rest[0].k != TK::Ident) Fail(d.line, d.col, "#" + dir + " needs a name");
                            v = macros.count(rest[0].s) != 0;
                            if (dir == "ifndef") v = !v;
                        }
                    }
                    conds.push_back({active, active && v, active && v, false});
                } else if (dir == "elif") {
                    if (conds.empty() || conds.back().sawElse) Fail(d.line, d.col, "#elif without #if");
                    Cond& c = conds.back();
                    const bool v = c.parentActive && !c.taken && Evaluate(rest, d) != 0;
                    c.active = v;
                    c.taken = c.taken || v;
                } else if (dir == "else") {
                    if (conds.empty() || conds.back().sawElse) Fail(d.line, d.col, "#else without #if");
                    Cond& c = conds.back();
                    c.sawElse = true;
                    c.active = c.parentActive && !c.taken;
                    c.taken = true;
                } else if (dir == "endif") {
                    if (conds.empty()) Fail(d.line, d.col, "#endif without #if");
                    conds.pop_back();
                } else if (!active) {
                    continue;
                } else if (dir == "define") {
                    Define(rest, d);
                } else if (dir == "undef") {
                    if (!rest.empty()) macros.erase(rest[0].s);
                } else if (dir == "pragma") {
                    if (rest.size() >= 4 && rest[0].s == "pack_matrix" && rest[1].s == "(") {
                        Tok t = rest[2];
                        t.k = TK::Punct;
                        t.s = rest[2].s == "row_major" ? "#row_major" : "#column_major";
                        out.push_back(t);
                    }
                    // other pragmas (warning, message, def) change nothing in the code
                } else if (dir == "line" || dir.empty()) {
                } else if (dir == "include") {
                    // #include "name" or #include <name> (a macro naming one is not expanded).
                    std::string file;
                    bool system = false;
                    if (!rest.empty() && rest[0].k == TK::String && rest[0].s.size() >= 2) {
                        file = rest[0].s.substr(1, rest[0].s.size() - 2);
                    } else if (!rest.empty() && rest[0].s == "<") {
                        system = true;
                        size_t k = 1;
                        for (; k < rest.size() && rest[k].s != ">"; ++k) file += rest[k].s;
                        if (k == rest.size()) file.clear();
                    }
                    if (file.empty()) Fail(d.line, d.col, "#include needs a \"name\" or <name>", "X1507");
                    if (includeDepth >= 32) Fail(d.line, d.col, "#include nested too deeply", "X1507");
                    std::string text;
                    if (!include || !include(file, system, text)) Fail(d.line, d.col, "failed to open source file: '" + file + "'", "X1507");
                    std::vector<Tok> inner = Lines(Lex(text), includeDepth + 1);
                    out.insert(out.end(), inner.begin(), inner.end());
                } else if (dir == "error") {
                    std::string text;
                    for (const Tok& t : rest) text += (text.empty() ? "" : " ") + t.s;
                    Fail(d.line, d.col, "#error: " + text, "X1503");
                } else {
                    Fail(d.line, d.col, "unknown preprocessor directive #" + dir, "X1501");
                }
                continue;
            }
            if (!active) continue;
            std::set<std::string> hidden;
            std::vector<Tok> expanded = Expand(line, hidden);
            out.insert(out.end(), expanded.begin(), expanded.end());
        }
        if (!conds.empty()) Fail(raw.back().line, raw.back().col, "#if without #endif", "X1504");
        return out;
    }

    void Define(const std::vector<Tok>& rest, const Tok& d) {
        if (rest.empty() || rest[0].k != TK::Ident) Fail(d.line, d.col, "#define needs a name");
        Macro m;
        size_t b = 1;
        // A function-like macro: '(' right after the name, with no space between (the column says so).
        if (rest.size() > 1 && rest[1].s == "(" && rest[1].line == rest[0].line &&
            rest[1].col == rest[0].col + static_cast<int>(rest[0].s.size())) {
            m.function = true;
            b = 2;
            while (b < rest.size() && rest[b].s != ")") {
                if (rest[b].k == TK::Ident) m.params.push_back(rest[b].s);
                else if (rest[b].s != ",") Fail(rest[b].line, rest[b].col, "bad macro parameter list");
                ++b;
            }
            ++b;
        }
        for (size_t i = b; i < rest.size(); ++i) {
            if (rest[i].s == "#" || rest[i].s == "##") Fail(rest[i].line, rest[i].col, "# and ## in macros are not supported by okay-winrun's HLSL compiler yet");
            m.body.push_back(rest[i]);
        }
        macros[rest[0].s] = m;
    }

    std::vector<Tok> Expand(const std::vector<Tok>& in, std::set<std::string>& hidden) {
        std::vector<Tok> out;
        for (size_t i = 0; i < in.size(); ++i) {
            const Tok& t = in[i];
            auto it = t.k == TK::Ident ? macros.find(t.s) : macros.end();
            if (it == macros.end() || hidden.count(t.s)) { out.push_back(t); continue; }
            const Macro& m = it->second;
            std::vector<Tok> body;
            if (!m.function) {
                body = m.body;
            } else {
                if (i + 1 >= in.size() || in[i + 1].s != "(") { out.push_back(t); continue; }
                std::vector<std::vector<Tok>> args(1);
                int depth = 0;
                size_t j = i + 2;
                for (; j < in.size(); ++j) {
                    const std::string& s = in[j].s;
                    if (in[j].k == TK::Punct && s == ")" && depth == 0) break;
                    if (in[j].k == TK::Punct && (s == "(" || s == "[")) ++depth;
                    if (in[j].k == TK::Punct && (s == ")" || s == "]")) --depth;
                    if (in[j].k == TK::Punct && s == "," && depth == 0) { args.emplace_back(); continue; }
                    args.back().push_back(in[j]);
                }
                if (j >= in.size()) Fail(t.line, t.col, "macro '" + t.s + "': its arguments must be on one line");
                if (m.params.empty() && args.size() == 1 && args[0].empty()) args.clear();
                if (args.size() != m.params.size()) Fail(t.line, t.col, "macro '" + t.s + "': wrong number of arguments", "X1510");
                for (auto& a : args) a = Expand(a, hidden);
                for (const Tok& b : m.body) {
                    size_t p = 0;
                    while (p < m.params.size() && !(b.k == TK::Ident && b.s == m.params[p])) ++p;
                    if (p < m.params.size()) body.insert(body.end(), args[p].begin(), args[p].end());
                    else body.push_back(b);
                }
                i = j;
            }
            for (Tok& b : body) { b.line = t.line; b.col = t.col; }
            Deeper deeper(depth, t);
            hidden.insert(t.s);
            std::vector<Tok> e = Expand(body, hidden);
            hidden.erase(t.s);
            out.insert(out.end(), e.begin(), e.end());
        }
        return out;
    }

    // #if: defined(X), integer arithmetic, comparisons and logic.
    long long Evaluate(const std::vector<Tok>& rest, const Tok& d) {
        std::vector<Tok> toks;
        for (size_t i = 0; i < rest.size(); ++i) {
            if (rest[i].k == TK::Ident && rest[i].s == "defined") {
                size_t j = i + 1;
                const bool paren = j < rest.size() && rest[j].s == "(";
                if (paren) ++j;
                if (j >= rest.size()) Fail(d.line, d.col, "defined needs a name");
                Tok v = rest[j];
                v.k = TK::Int;
                v.i = macros.count(rest[j].s) ? 1 : 0;
                toks.push_back(v);
                i = j + (paren ? 1 : 0);
                continue;
            }
            toks.push_back(rest[i]);
        }
        std::set<std::string> hidden;
        toks = Expand(toks, hidden);
        size_t p = 0;
        const long long v = EvalBinary(toks, p, 0, d);
        if (p != toks.size()) Fail(d.line, d.col, "bad #if expression", "X1508");
        return v;
    }
    long long EvalUnary(const std::vector<Tok>& t, size_t& p, const Tok& d) {
        Deeper deeper(depth, d);
        if (p >= t.size()) Fail(d.line, d.col, "bad #if expression", "X1508");
        const Tok& x = t[p++];
        if (x.k == TK::Int) return static_cast<long long>(x.i);
        if (x.k == TK::Ident) return 0;  // an unknown name is 0
        if (x.s == "(") {
            const long long v = EvalBinary(t, p, 0, d);
            if (p >= t.size() || t[p].s != ")") Fail(d.line, d.col, "bad #if expression", "X1508");
            ++p;
            return v;
        }
        if (x.s == "!") return !EvalUnary(t, p, d);
        if (x.s == "-") return -EvalUnary(t, p, d);
        if (x.s == "+") return EvalUnary(t, p, d);
        if (x.s == "~") return ~EvalUnary(t, p, d);
        Fail(d.line, d.col, "bad #if expression", "X1508");
    }
    static int Prec(const std::string& s) {
        if (s == "||") return 1;
        if (s == "&&") return 2;
        if (s == "|") return 3;
        if (s == "^") return 4;
        if (s == "&") return 5;
        if (s == "==" || s == "!=") return 6;
        if (s == "<" || s == ">" || s == "<=" || s == ">=") return 7;
        if (s == "<<" || s == ">>") return 8;
        if (s == "+" || s == "-") return 9;
        if (s == "*" || s == "/" || s == "%") return 10;
        return 0;
    }
    long long EvalBinary(const std::vector<Tok>& t, size_t& p, int minPrec, const Tok& d) {
        long long l = EvalUnary(t, p, d);
        while (p < t.size() && t[p].k == TK::Punct) {
            const std::string op = t[p].s;
            const int pr = Prec(op);
            if (pr == 0 || pr < minPrec) break;
            ++p;
            const long long r = EvalBinary(t, p, pr + 1, d);
            if ((op == "/" || op == "%") && r == 0) Fail(d.line, d.col, "division by zero in #if", "X1508");
            if (op == "||") l = l || r;
            else if (op == "&&") l = l && r;
            else if (op == "|") l |= r;
            else if (op == "^") l ^= r;
            else if (op == "&") l &= r;
            else if (op == "==") l = l == r;
            else if (op == "!=") l = l != r;
            else if (op == "<") l = l < r;
            else if (op == ">") l = l > r;
            else if (op == "<=") l = l <= r;
            else if (op == ">=") l = l >= r;
            else if (op == "<<") l <<= r;
            else if (op == ">>") l >>= r;
            else if (op == "+") l += r;
            else if (op == "-") l -= r;
            else if (op == "*") l *= r;
            else if (op == "/") l /= r;
            else l %= r;
        }
        return l;
    }
};

// ---------------------------------------------------------------------------------------------------------------
// Types and values
// ---------------------------------------------------------------------------------------------------------------
enum class Base : uint8_t { Void, Bool, Int, Uint, Float, Struct, Texture, Sampler, SamplerCmp };

// Texture types (Microsoft's HLSL reference, "Texture types"): how many coordinates Sample takes (array slice
// included), how many of them are spatial (texel offsets and Load), the resource dimension of the shader model 4
// declaration (D3D10_SB_RESOURCE_DIMENSION) and of the reflection data (D3D_SRV_DIMENSION).
enum class TexKind : uint8_t { T1D, T1DArray, T2D, T2DArray, T2DMS, T3D, Cube, CubeArray };
struct TexInfo {
    const char* name;
    int coords, spatial, sbDim, srvDim;
    bool array;
};
const TexInfo& Info(TexKind k) {
    static const TexInfo kInfo[] = {
        {"Texture1D", 1, 1, 2, 2, false},      {"Texture1DArray", 2, 1, 7, 3, true}, {"Texture2D", 2, 2, 3, 4, false},
        {"Texture2DArray", 3, 2, 8, 5, true},  {"Texture2DMS", 2, 2, 4, 6, false},   {"Texture3D", 3, 3, 5, 8, false},
        {"TextureCube", 3, 3, 6, 9, false},    {"TextureCubeArray", 4, 3, 10, 10, true},
    };
    return kInfo[static_cast<int>(k)];
}

struct StructDef;
struct Type {
    Base base = Base::Void;
    int rows = 1, cols = 1;
    bool matrix = false;
    bool rowMajor = false;  // constant buffer layout of a matrix (row_major / #pragma pack_matrix)
    const StructDef* st = nullptr;
    TexKind tex = TexKind::T2D;  // Base::Texture: which texture type, and its element type (float4 unless written)
    Base elem = Base::Float;
    int elemN = 4;
    int samples = 0;  // Texture2DMS<float4, N>: N (0: not written)
    int Comps() const { return rows * cols; }
    bool Numeric() const { return base == Base::Bool || base == Base::Int || base == Base::Uint || base == Base::Float; }
    bool Scalar() const { return Numeric() && !matrix && cols == 1; }
};
struct Field {
    std::string name;
    Type type;
    std::string semantic;
    int interp = 0;
    int line = 0, col = 0;
};
struct StructDef {
    std::string name;
    std::vector<Field> fields;
};

Type Vec(Base b, int n) {
    Type t;
    t.base = b;
    t.cols = n;
    return t;
}
Type Mat(Base b, int r, int c) {
    Type t;
    t.base = b;
    t.rows = r;
    t.cols = c;
    t.matrix = true;
    return t;
}

std::string BaseName(Base b) {
    switch (b) {
        case Base::Bool: return "bool";
        case Base::Int: return "int";
        case Base::Uint: return "uint";
        case Base::Float: return "float";
        case Base::Texture: return "texture";
        case Base::Sampler: return "SamplerState";
        case Base::SamplerCmp: return "SamplerComparisonState";
        case Base::Void: return "void";
        default: return "struct";
    }
}
std::string TypeName(const Type& t) {
    if (t.base == Base::Struct) return t.st ? t.st->name : "struct";
    if (t.base == Base::Texture) return Info(t.tex).name;
    std::string s = BaseName(t.base);
    if (t.matrix) return s + std::to_string(t.rows) + "x" + std::to_string(t.cols);
    if (t.Numeric() && t.cols > 1) return s + std::to_string(t.cols);
    return s;
}
bool SameType(const Type& a, const Type& b) {
    if (a.base != b.base) return false;
    if (a.base == Base::Struct) return a.st == b.st;
    return a.matrix == b.matrix && a.rows == b.rows && a.cols == b.cols;
}

// Operand types of shader model 4 (the operand token's bits 12-19).
enum File { kTemp = 0, kInput = 1, kOutput = 2, kIdx = 3, kImm = 4, kSampler = 6, kResource = 7, kCB = 8, kDepth = 12, kNull = 13 };

// A value: where its components are. Scalars and vectors are a register (or an immediate) with a swizzle; matrices
// are consecutive registers, one per row (temps) or one per column (constant buffers, column-major); structs are their
// members. assignable: a variable's own storage (a temp register with distinct components).
struct Value {
    Type type;
    int file = kTemp;
    int reg = 0;    // temp, input or output register; the constant buffer's slot for kCB
    int cbReg = 0;  // kCB: the 16-byte register of component 0; kIdx (an array in an indexable temp x#): the element register
    int relTemp = -1, relComp = 0;  // kCB: plus temp register relTemp's component relComp (a dynamic array index)
    uint8_t sw[4] = {0, 1, 2, 3};
    uint32_t imm[16] = {};
    bool colMajor = false;
    bool assignable = false;
    std::vector<Value> members;
    int resource = -1;           // textures and samplers
    int arrayCount = 0, arrayStride = 0;  // an array before it is indexed (registers per element)
    int cb = -1;                 // kCB: which constant buffer (for its use flag)
};

uint32_t FloatBits(float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}
float BitsFloat(uint32_t u) {
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}

Value Imm(Base b, int n, const uint32_t* v) {
    Value x;
    x.type = Vec(b, n);
    x.file = kImm;
    for (int i = 0; i < n; ++i) x.imm[i] = v[i];
    return x;
}
Value ImmFloat(float f) {
    const uint32_t u = FloatBits(f);
    return Imm(Base::Float, 1, &u);
}
Value ImmInt(int32_t v, Base b = Base::Int) {
    const uint32_t u = static_cast<uint32_t>(v);
    return Imm(b, 1, &u);
}

// ---- opcodes (shader model 4) ----
enum Op {
    ADD = 0, AND = 1, BREAK = 2, BREAKC = 3, CONTINUE = 7, DERIV_RTX = 11, DERIV_RTY = 12, DISCARD = 13, DIV = 14,
    DP2 = 15, DP3 = 16, DP4 = 17, ELSE = 18, ENDIF = 21, ENDLOOP = 22, EQ = 24, EXP = 25, FRC = 26, FTOI = 27, FTOU = 28,
    GE = 29, IADD = 30, IF = 31, IEQ = 32, IGE = 33, ILT = 34, IMAD = 35, IMAX = 36, IMIN = 37, IMUL = 38, INE = 39,
    INEG = 40, ISHL = 41, ISHR = 42, ITOF = 43, LOG = 47, LOOP = 48, LT = 49, MAD = 50, MIN = 51, MAX = 52, MOV = 54,
    LD = 45, MOVC = 55, MUL = 56, NE = 57, NOT = 59, OR = 60, RET = 62, ROUND_NE = 64, ROUND_NI = 65, ROUND_PI = 66, ROUND_Z = 67,
    RSQ = 68, SAMPLE = 69, SAMPLE_C = 70, SAMPLE_C_LZ = 71, SAMPLE_L = 72, SAMPLE_D = 73, SAMPLE_B = 74, LD_MS = 46, RESINFO = 61,
    SAMPLEINFO = 111, SQRT = 75, SINCOS = 77, UDIV = 78, ULT = 79, UGE = 80,
    UMAD = 82, UMAX = 83, UMIN = 84, USHR = 85, UTOF = 86, XOR = 87, DCL_RESOURCE = 88, DCL_CONSTANT_BUFFER = 89,
    DCL_SAMPLER = 90, DCL_INPUT = 95, DCL_INPUT_SGV = 96, DCL_INPUT_PS = 98, DCL_INPUT_PS_SGV = 99,
    DCL_INPUT_PS_SIV = 100, DCL_OUTPUT = 101, DCL_OUTPUT_SIV = 103, DCL_TEMPS = 104, DCL_INDEXABLE_TEMP = 105, SWITCH = 76,
    CASE = 6, DEFAULT = 10, ENDSWITCH = 23
};
constexpr uint32_t kSaturate = 1u << 13;
constexpr uint32_t kTestNonZero = 1u << 18;
enum Mod { kNoMod = 0, kNeg = 1, kAbs = 2 };

// ---------------------------------------------------------------------------------------------------------------
// The compiler
// ---------------------------------------------------------------------------------------------------------------
struct Param {
    std::string name;
    Type type;
    int mode = 0;  // 0 in, 1 out, 2 inout
    std::string semantic;
    int interp = 0;
    int line = 0, col = 0;
};
struct Function {
    std::string name;
    Type ret;
    std::string retSemantic;
    std::vector<Param> params;
    size_t bodyBegin = 0, bodyEnd = 0;
    int line = 0, col = 0;
};
struct CBVar {
    std::string name;
    Type type;
    int count = 0;  // array elements (0: not an array)
    int offset = 0, size = 0;
};
struct CBuffer {
    std::string name;
    int slot = -1, space = 0, id = 0;  // id: shader model 5.1's range ID
    std::vector<CBVar> vars;
    int size = 0;
    bool used = false, dynamic = false;
};
struct Resource {
    std::string name;
    Base kind;
    Type type;  // textures: the texture type and its element type
    int slot = -1, space = 0, id = 0;
    bool used = false;
};
struct StaticVar {
    std::string name;
    Type type;
    bool isConst = false;
    int count = 0;                      // array elements (0: not an array; -1: from the initializer list)
    size_t initBegin = 0, initEnd = 0;  // the initializer's tokens (empty: none)
    int line = 0, col = 0;
};
struct SigElem {
    std::string name;
    int index = 0, sv = 0, compType = 3, reg = 0;
    uint8_t mask = 0, rw = 0;
};

// Each inlined function call (and the entry point): where its return value goes and the flag an early return sets.
struct FnCtx {
    const Function* fn = nullptr;
    Value ret;
    int flag = -1;        // a temp whose .x is all ones once the function returned (only with early returns)
    bool mayReturned = false;
    int returnSerial = 0;  // counts the early returns compiled so far (each needs a guard on what follows)
    bool done = false;    // returned at the body's top level: the rest is not compiled
    int nest = 0;         // block / branch nesting inside this function (1 = the body itself)
    int loops = 0;
    int switches = 0;      // switch statements being compiled (break leaves the innermost loop or switch)
    std::vector<int> switchLoops;  // per switch being compiled: the loops open around it
    bool ended = false;    // the last statement compiled was break, continue, return or discard
    std::vector<std::pair<size_t, size_t>> continueCode;  // per loop: the tokens to compile before `continue`
};

class Compiler {
public:
    Compiler(std::vector<Tok> toks, bool pixel) : t_(std::move(toks)), pixel_(pixel) {}

    std::vector<uint8_t> Run(const std::string& entry, int major, int minor) {
        major_ = major;
        minor_ = minor;
        ParseGlobals();
        AssignSlots();
        const Function* f = nullptr;
        for (const auto& fn : functions_)
            if (fn->name == entry) f = fn.get();
        if (!f) Fail(1, 1, "'" + entry + "': entrypoint not found", "X3501");
        CompileEntry(*f);
        return Container(major, minor);
    }

private:
    std::vector<Tok> t_;
    size_t p_ = 0;
    bool pixel_;
    int major_ = 4, minor_ = 0;
    bool Sm51() const { return major_ == 5 && minor_ == 1; }
    bool rowMajorDefault_ = false;
    std::map<std::string, std::unique_ptr<StructDef>> structs_;
    std::vector<std::unique_ptr<Function>> functions_;
    std::vector<CBuffer> cbuffers_;
    std::vector<Resource> resources_;
    std::vector<StaticVar> statics_;
    std::map<std::string, Value> staticValues_;
    std::vector<std::map<std::string, Value>> scopes_;
    std::vector<uint32_t> code_;
    int tempTop_ = 0, tempMax_ = 0;
    FnCtx* fn_ = nullptr;
    int inlineDepth_ = 0;
    int nesting_ = 0;  // expression and statement nesting: a limit keeps hostile text from exhausting the stack
    struct Nest {
        Compiler& c;
        Nest(Compiler& compiler, const Tok& at) : c(compiler) {
            if (++c.nesting_ > 400) Fail(at.line, at.col, "expression or statement nested too deeply", "X3000");
        }
        ~Nest() { --c.nesting_; }
    };
    std::vector<SigElem> isgn_, osgn_;
    std::vector<int> idxTemps_;  // registers of each indexable temp x# (arrays outside constant buffers)
    std::vector<uint32_t> inputDcl_, outputDcl_;

    // ---- tokens ----
    const Tok& Peek(size_t k = 0) const { return p_ + k < t_.size() ? t_[p_ + k] : t_.back(); }
    bool Is(const char* s, size_t k = 0) const { return Peek(k).k == TK::Punct && Peek(k).s == s; }
    bool IsWord(const char* s, size_t k = 0) const { return Peek(k).k == TK::Ident && Peek(k).s == s; }
    bool Accept(const char* s) {
        if (!Is(s)) return false;
        ++p_;
        return true;
    }
    bool AcceptWord(const char* s) {
        if (!IsWord(s)) return false;
        ++p_;
        return true;
    }
    [[noreturn]] void FailAt(const Tok& t, const std::string& msg, const char* code = "X3000") { Fail(t.line, t.col, msg, code); }
    void Expect(const char* s) {
        if (!Accept(s)) FailAt(Peek(), "syntax error: unexpected " + Describe(Peek()) + ", expected '" + s + "'");
    }
    std::string ExpectIdent() {
        if (Peek().k != TK::Ident) FailAt(Peek(), "syntax error: unexpected " + Describe(Peek()) + ", expected a name");
        return t_[p_++].s;
    }
    // Skips a balanced group starting at an opening bracket.
    void SkipGroup() {
        int depth = 0;
        do {
            if (Peek().k == TK::End) FailAt(Peek(), "unexpected end of file");
            const std::string& s = Peek().s;
            if (Peek().k == TK::Punct && (s == "{" || s == "(" || s == "[")) ++depth;
            if (Peek().k == TK::Punct && (s == "}" || s == ")" || s == "]")) --depth;
            ++p_;
        } while (depth > 0);
    }

    // ---- types ----
    static bool ScalarBase(const std::string& s, Base& b) {
        if (s == "bool") b = Base::Bool;
        else if (s == "int" || s == "min16int" || s == "min12int") b = Base::Int;
        else if (s == "uint" || s == "dword" || s == "min16uint") b = Base::Uint;
        else if (s == "float" || s == "half" || s == "min16float" || s == "min10float") b = Base::Float;
        else return false;
        return true;
    }
    static bool TextureKind(const std::string& s, TexKind& k) {
        for (int i = 0; i <= static_cast<int>(TexKind::CubeArray); ++i)
            if (s == Info(static_cast<TexKind>(i)).name) {
                k = static_cast<TexKind>(i);
                return true;
            }
        return false;
    }
    // A type name at token k (without consuming), or false.
    bool TypeAt(size_t k, Type& out, size_t* used = nullptr) const {
        const Tok& t = Peek(k);
        if (t.k != TK::Ident) return false;
        size_t n = 1;
        const std::string& s = t.s;
        Type ty;
        if (s == "void") ty.base = Base::Void;
        else if (TextureKind(s, ty.tex)) {
            ty.base = Base::Texture;
            if (Is("<", k + 1)) {  // Texture2D<float4>, Texture2DMS<float4, 4>: the element type (and sample count)
                Type el;
                size_t used = 0;
                if (!TypeAt(k + 2, el, &used) || !el.Numeric() || el.matrix || el.base == Base::Bool) return false;
                ty.elem = el.base;
                ty.elemN = el.cols;
                size_t j = k + 2 + used;
                if (Is(",", j)) {
                    if (Peek(j + 1).k != TK::Int || ty.tex != TexKind::T2DMS || Peek(j + 1).i < 1 || Peek(j + 1).i > 32) return false;
                    ty.samples = static_cast<int>(Peek(j + 1).i);
                    j += 2;
                }
                if (!Is(">", j)) return false;
                n = j - k + 1;
            }
        } else if (s == "SamplerState" || s == "sampler") ty.base = Base::Sampler;
        else if (s == "SamplerComparisonState") ty.base = Base::SamplerCmp;
        else if (s == "vector" && Is("<", k + 1)) {
            Base b;
            if (!ScalarBase(Peek(k + 2).s, b) || !Is(",", k + 3) || Peek(k + 4).k != TK::Int || !Is(">", k + 5)) return false;
            ty = Vec(b, static_cast<int>(Peek(k + 4).i));
            n = 6;
        } else if (s == "matrix" && Is("<", k + 1)) {
            Base b;
            if (!ScalarBase(Peek(k + 2).s, b) || !Is(",", k + 3) || Peek(k + 4).k != TK::Int || !Is(",", k + 5) ||
                Peek(k + 6).k != TK::Int || !Is(">", k + 7))
                return false;
            ty = Mat(b, static_cast<int>(Peek(k + 4).i), static_cast<int>(Peek(k + 6).i));
            n = 8;
        } else if (structs_.count(s)) {
            ty.base = Base::Struct;
            ty.st = structs_.at(s).get();
        } else {
            // scalar, vector (float3) or matrix (float4x4) names
            size_t cut = s.size();
            while (cut > 0 && (std::isdigit(static_cast<unsigned char>(s[cut - 1])) || s[cut - 1] == 'x')) --cut;
            Base b;
            if (!ScalarBase(s.substr(0, cut), b)) return false;
            const std::string suf = s.substr(cut);
            if (suf.empty()) ty = Vec(b, 1);
            else if (suf.size() == 1 && suf[0] >= '1' && suf[0] <= '4') ty = Vec(b, suf[0] - '0');
            else if (suf.size() == 3 && suf[0] >= '1' && suf[0] <= '4' && suf[1] == 'x' && suf[2] >= '1' && suf[2] <= '4')
                ty = Mat(b, suf[0] - '0', suf[2] - '0');
            else return false;
        }
        if (ty.Numeric() && (ty.cols < 1 || ty.cols > 4 || ty.rows < 1 || ty.rows > 4)) return false;
        if (used) *used = n;
        out = ty;
        return true;
    }
    Type ParseType() {
        Type ty;
        size_t n = 0;
        if (!TypeAt(0, ty, &n)) FailAt(Peek(), "unknown type " + Describe(Peek()), "X3000");
        p_ += n;
        return ty;
    }

    struct Modifiers {
        bool isStatic = false, isConst = false, uniform = false, rowMajor = false, colMajor = false;
        int mode = 0;
        int interp = 0;  // 0 default, else the shader model 4 interpolation mode
    };
    Modifiers ParseModifiers() {
        Modifiers m;
        bool noPersp = false, centroid = false, in = false, out = false;
        for (;;) {
            if (AcceptWord("static")) m.isStatic = true;
            else if (AcceptWord("const")) m.isConst = true;
            else if (AcceptWord("uniform")) m.uniform = true;
            else if (AcceptWord("extern") || AcceptWord("inline") || AcceptWord("precise") || AcceptWord("shared") || AcceptWord("volatile")) {
            } else if (AcceptWord("row_major")) m.rowMajor = true;
            else if (AcceptWord("column_major")) m.colMajor = true;
            else if (AcceptWord("in")) in = true;
            else if (AcceptWord("out")) out = true;
            else if (AcceptWord("inout")) in = out = true;
            else if (AcceptWord("nointerpolation")) m.interp = 1;
            else if (AcceptWord("linear")) { if (!m.interp) m.interp = 2; }
            else if (AcceptWord("noperspective")) noPersp = true;
            else if (AcceptWord("centroid")) centroid = true;
            else if (IsWord("sample") && Peek(1).k == TK::Ident) {
                FailAt(Peek(), "the 'sample' interpolation modifier is not supported by okay-winrun's HLSL compiler yet");
            } else if (IsWord("groupshared")) {
                FailAt(Peek(), "groupshared is not supported by okay-winrun's HLSL compiler (no compute shaders)");
            } else break;
        }
        m.mode = out ? (in ? 2 : 1) : 0;
        if (m.interp != 1 && (noPersp || centroid)) m.interp = noPersp ? (centroid ? 5 : 4) : 3;
        return m;
    }

    // ---- globals ----
    void ParseGlobals() {
        while (Peek().k != TK::End) {
            if (Accept(";")) continue;
            if (Peek().k == TK::Punct && (Peek().s == "#row_major" || Peek().s == "#column_major")) {
                rowMajorDefault_ = Peek().s == "#row_major";
                ++p_;
                continue;
            }
            if (Is("[")) { SkipGroup(); continue; }  // attributes ([numthreads], [maxvertexcount], ...)
            if (IsWord("struct")) { ParseStruct(); continue; }
            if (IsWord("cbuffer")) { ParseCBuffer(); continue; }
            if (IsWord("tbuffer") || IsWord("typedef") || IsWord("namespace") || IsWord("interface") || IsWord("class")) {
                FailAt(Peek(), "'" + Peek().s + "' is not supported by okay-winrun's HLSL compiler yet");
            }
            const Tok start = Peek();
            Modifiers m = ParseModifiers();
            Type ty = ParseType();
            const Tok nameTok = Peek();
            const std::string name = ExpectIdent();
            if (Accept("(")) {
                ParseFunction(ty, nameTok);
                continue;
            }
            ParseGlobalVar(m, ty, name, start);
            while (Accept(",")) {
                const Tok nt = Peek();
                const std::string next = ExpectIdent();
                ParseGlobalVar(m, ty, next, nt);
            }
            Expect(";");
        }
    }

    void ParseStruct() {
        ++p_;
        auto def = std::make_unique<StructDef>();
        def->name = ExpectIdent();
        StructDef* d = def.get();
        structs_[d->name] = std::move(def);
        Expect("{");
        while (!Accept("}")) {
            Modifiers m = ParseModifiers();
            Type ty = ParseType();
            ty.rowMajor = m.rowMajor || (rowMajorDefault_ && !m.colMajor);
            do {
                Field f;
                f.line = Peek().line;
                f.col = Peek().col;
                f.name = ExpectIdent();
                f.type = ty;
                f.interp = m.interp;
                if (Is("[")) FailAt(Peek(), "arrays in structs are not supported by okay-winrun's HLSL compiler yet");
                if (Accept(":")) f.semantic = ExpectIdent();
                d->fields.push_back(f);
            } while (Accept(","));
            Expect(";");
        }
        if (Peek().k == TK::Ident) FailAt(Peek(), "a variable declared with its struct is not supported by okay-winrun's HLSL compiler yet");
        Expect(";");
    }

    int RegisterSlot(char kind, int* space = nullptr) {
        // ": register(b0)" or ": register(b0, space1)" after a name (the caller saw ':' and 'register'). Register spaces
        // are shader model 5.1's (Microsoft's "Resource binding in HLSL").
        Expect("(");
        const Tok r = Peek();
        const std::string s = ExpectIdent();
        if (s.size() < 2 || std::tolower(static_cast<unsigned char>(s[0])) != kind)
            FailAt(r, "register '" + s + "' is the wrong kind for this variable", "X3530");
        for (size_t k = 1; k < s.size(); ++k)
            if (!std::isdigit(static_cast<unsigned char>(s[k]))) FailAt(r, "invalid register '" + s + "'", "X3530");
        if (Accept(",")) {
            const Tok sp = Peek();
            const std::string w = ExpectIdent();
            if (w.size() < 6 || w.compare(0, 5, "space") != 0 || !std::isdigit(static_cast<unsigned char>(w[5])))
                FailAt(sp, "invalid register space '" + w + "'", "X3530");
            if (!Sm51()) FailAt(sp, "register spaces need shader model 5.1 (vs_5_1, ps_5_1)", "X3530");
            if (space) *space = std::atoi(w.c_str() + 5);
        }
        Expect(")");
        return std::atoi(s.c_str() + 1);
    }

    // Microsoft's packing rules ("Packing Rules for Constant Variables"): 16-byte registers; a value never crosses one;
    // matrices, arrays and structs start a new one. A struct's members follow the same rules from the struct's start;
    // a value after a struct may share the struct's last register (as Wine's compiler packs it: the documentation was
    // not at hand to settle this, so Wine decided).
    struct StructLayout {
        std::vector<int> offsets;
        int size = 0;
    };
    void CheckCBType(const Type& ty, const std::string& name, const Tok& at) {
        if (ty.base == Base::Struct) {
            for (const Field& f : ty.st->fields) CheckCBType(f.type, f.name, at);
            return;
        }
        if (!ty.Numeric()) FailAt(at, "'" + name + "': a " + TypeName(ty) + " cannot be in a constant buffer");
        if (ty.matrix && ty.base != Base::Float) FailAt(at, "integer matrices in constant buffers are not supported by okay-winrun's HLSL compiler yet");
    }
    // Bytes of one value, and whether it starts a new register.
    static int ElemSize(const Type& ty, bool& newReg) {
        newReg = ty.matrix || ty.base == Base::Struct;
        if (ty.base == Base::Struct) return Layout(*ty.st).size;
        if (!ty.matrix) return ty.cols * 4;
        const bool colm = !ty.rowMajor;
        return ((colm ? ty.cols : ty.rows) - 1) * 16 + (colm ? ty.rows : ty.cols) * 4;
    }
    // Places a value (count > 0: an array) after `size` bytes; returns its offset and moves `size` past it.
    static int Place(int& size, const Type& ty, int count, int& bytes) {
        bool newReg;
        const int elem = ElemSize(ty, newReg);
        const int stride = (elem + 15) / 16 * 16;
        bytes = count > 0 ? (count - 1) * stride + elem : elem;
        int off = size;
        if (newReg || count > 0 || (off % 16) + bytes > 16) off = (off + 15) / 16 * 16;
        size = off + bytes;
        return off;
    }
    static StructLayout Layout(const StructDef& st) {
        StructLayout l;
        for (const Field& f : st.fields) {
            int bytes;
            l.offsets.push_back(Place(l.size, f.type, 0, bytes));
        }
        return l;
    }
    void AddCBVar(CBuffer& cb, const std::string& name, Type ty, int count, const Tok& at) {
        CheckCBType(ty, name, at);
        CBVar v;
        v.name = name;
        v.type = ty;
        v.count = count;
        v.offset = Place(cb.size, ty, count, v.size);
        cb.vars.push_back(v);
    }

    void ParseCBuffer() {
        ++p_;
        CBuffer cb;
        cb.name = ExpectIdent();
        if (Accept(":")) {
            if (!AcceptWord("register")) FailAt(Peek(), "expected register(bN)");
            cb.slot = RegisterSlot('b', &cb.space);
        }
        Expect("{");
        while (!Accept("}")) {
            Modifiers m = ParseModifiers();
            Type ty = ParseType();
            ty.rowMajor = m.rowMajor || (rowMajorDefault_ && !m.colMajor);
            do {
                const Tok at = Peek();
                const std::string name = ExpectIdent();
                int count = 0;
                if (Accept("[")) {
                    if (Peek().k != TK::Int) FailAt(Peek(), "array sizes must be numbers in okay-winrun's HLSL compiler");
                    count = static_cast<int>(t_[p_++].i);
                    Expect("]");
                }
                if (Accept(":")) FailAt(Peek(), "packoffset is not supported by okay-winrun's HLSL compiler yet");
                AddCBVar(cb, name, ty, count, at);
            } while (Accept(","));
            Expect(";");
        }
        Accept(";");
        cb.size = (cb.size + 15) / 16 * 16;
        cbuffers_.push_back(cb);
    }

    void ParseGlobalVar(const Modifiers& m, Type ty, const std::string& name, const Tok& at) {
        if (ty.base == Base::Texture || ty.base == Base::Sampler || ty.base == Base::SamplerCmp) {
            Resource r;
            r.name = name;
            r.kind = ty.base;
            r.type = ty;
            if (ty.base == Base::Texture && ty.tex == TexKind::CubeArray && major_ == 4 && minor_ == 0)
                FailAt(at, "TextureCubeArray needs shader model 4.1 or later", "X3004");
            if (Is("[")) FailAt(Peek(), "arrays of textures and samplers are not supported by okay-winrun's HLSL compiler yet");
            if (Accept(":")) {
                if (!AcceptWord("register")) FailAt(Peek(), "expected register()");
                r.slot = RegisterSlot(ty.base == Base::Texture ? 't' : 's', &r.space);
            }
            if (Is("{") || Is("=")) FailAt(Peek(), "sampler state blocks are not supported by okay-winrun's HLSL compiler (effects syntax)");
            resources_.push_back(r);
            return;
        }
        if (m.isStatic) {
            StaticVar s;
            s.name = name;
            s.type = ty;
            s.isConst = m.isConst;
            s.line = at.line;
            s.col = at.col;
            s.count = ArraySize(true);
            if (Accept("=")) {
                s.initBegin = p_;
                int depth = 0;
                while (Peek().k != TK::End && !(depth == 0 && (Is(",") || Is(";")))) {
                    if (Is("(") || Is("[") || Is("{")) ++depth;
                    if (Is(")") || Is("]") || Is("}")) --depth;
                    ++p_;
                }
                s.initEnd = p_;
            }
            if (s.count < 0 && s.initEnd == s.initBegin) FailAt(at, "an array without a size needs an initializer list", "X3074");
            statics_.push_back(s);
            return;
        }
        // A uniform global: a member of the $Globals constant buffer.
        CBuffer* g = nullptr;
        for (auto& cb : cbuffers_)
            if (cb.name == "$Globals") g = &cb;
        if (!g) {
            CBuffer cb;
            cb.name = "$Globals";
            cbuffers_.insert(cbuffers_.begin(), cb);
            g = &cbuffers_.front();
        }
        ty.rowMajor = m.rowMajor || (rowMajorDefault_ && !m.colMajor);
        int count = 0;
        if (Accept("[")) {
            if (Peek().k != TK::Int) FailAt(Peek(), "array sizes must be numbers in okay-winrun's HLSL compiler");
            count = static_cast<int>(t_[p_++].i);
            Expect("]");
        }
        if (Is(":")) FailAt(Peek(), "register() on a uniform global is not supported by okay-winrun's HLSL compiler yet");
        if (Is("=")) FailAt(Peek(), "default values of uniform globals are not supported by okay-winrun's HLSL compiler yet");
        AddCBVar(*g, name, ty, count, at);
    }

    void ParseFunction(const Type& ret, const Tok& nameTok) {
        auto f = std::make_unique<Function>();
        f->name = nameTok.s;
        f->ret = ret;
        f->line = nameTok.line;
        f->col = nameTok.col;
        if (!Is(")")) {
            do {
                if (IsWord("void") && Is(")", 1)) { ++p_; break; }
                Modifiers m = ParseModifiers();
                if (m.uniform) FailAt(Peek(), "uniform parameters are not supported by okay-winrun's HLSL compiler yet");
                Param prm;
                prm.type = ParseType();
                prm.line = Peek().line;
                prm.col = Peek().col;
                prm.name = ExpectIdent();
                prm.mode = m.mode;
                prm.interp = m.interp;
                if (Is("[")) FailAt(Peek(), "array parameters are not supported by okay-winrun's HLSL compiler yet");
                if (Accept(":")) prm.semantic = ExpectIdent();
                if (Is("=")) FailAt(Peek(), "default parameter values are not supported by okay-winrun's HLSL compiler yet");
                f->params.push_back(prm);
            } while (Accept(","));
        }
        Expect(")");
        if (Accept(":")) f->retSemantic = ExpectIdent();
        if (Accept(";")) return;  // a declaration only
        if (!Is("{")) FailAt(Peek(), "syntax error: unexpected " + Describe(Peek()) + ", expected '{'");
        f->bodyBegin = p_;
        SkipGroup();
        f->bodyEnd = p_;
        functions_.push_back(std::move(f));
    }

    // Registers for constant buffers, textures and samplers: register() as written, the others the lowest free slot in
    // the order they were declared ($Globals first).
    // Shader model 5.1 also numbers each kind's ranges (its range IDs), here in (space, register) order.
    void AssignSlots() {
        for (auto& c : cbuffers_) c.size = (c.size + 15) / 16 * 16;
        std::set<std::pair<int, int>> b;
        for (auto& c : cbuffers_)
            if (c.slot >= 0 && !b.insert({c.space, c.slot}).second)
                Fail(1, 1, "two constant buffers use register b" + std::to_string(c.slot), "X4500");
        for (auto& c : cbuffers_)
            if (c.slot < 0) {
                int s = 0;
                while (b.count({0, s})) ++s;
                c.slot = s;
                b.insert({0, s});
            }
        for (auto& c : cbuffers_)
            c.id = static_cast<int>(std::distance(b.begin(), b.find({c.space, c.slot})));
        std::set<std::pair<int, int>> tex, smp;
        for (auto& r : resources_)  // two declarations may share a register (a shader then uses one of them)
            if (r.slot >= 0) (r.kind == Base::Texture ? tex : smp).insert({r.space, r.slot});
        for (auto& r : resources_)
            if (r.slot < 0) {
                std::set<std::pair<int, int>>& used = r.kind == Base::Texture ? tex : smp;
                int s = 0;
                while (used.count({0, s})) ++s;
                r.slot = s;
                used.insert({0, s});
            }
        for (auto& r : resources_) {
            const auto& used = r.kind == Base::Texture ? tex : smp;
            r.id = static_cast<int>(std::distance(used.begin(), used.find({r.space, r.slot})));
        }
    }

    // ---- code emission ----
    int AllocTemp(int n = 1) {
        const int r = tempTop_;
        tempTop_ += n;
        if (tempTop_ > tempMax_) tempMax_ = tempTop_;
        return r;
    }
    Value Storage(const Type& ty, bool assignable) {
        Value v;
        v.type = ty;
        v.file = kTemp;
        v.assignable = assignable;
        if (ty.base == Base::Struct) {
            for (const Field& f : ty.st->fields) v.members.push_back(Storage(f.type, assignable));
        } else if (ty.Numeric()) {
            v.reg = AllocTemp(ty.matrix ? ty.rows : 1);
        } else {
            Fail(Peek().line, Peek().col, "a local " + TypeName(ty) + " is not supported by okay-winrun's HLSL compiler");
        }
        return v;
    }
    Value NewTemp(const Type& ty) { return Storage(ty, false); }

    // "[N]" after a name: N (a constant expression); "[]" (allowed when `unsized`) gives -1; nothing gives 0.
    int ArraySize(bool unsized) {
        if (!Is("[")) return 0;
        const Tok at = Peek();
        ++p_;
        if (unsized && Accept("]")) return -1;
        Value n = Expr();
        Expect("]");
        if (n.file != kImm || !n.type.Scalar() || n.type.base == Base::Float) FailAt(at, "array dimensions must be literal scalar expressions", "X3058");
        const int32_t v = static_cast<int32_t>(n.imm[0]);
        if (v < 1 || v > 4096) FailAt(at, "array dimension must be between 1 and 4096", "X3059");
        if (Is("[")) FailAt(Peek(), "arrays of arrays are not supported by okay-winrun's HLSL compiler yet");
        return v;
    }
    // An array outside constant buffers lives in an indexable temp register range x# (dcl_indexableTemp), so a
    // computed index works; a matrix element takes one register per row.
    Value ArrayStorage(const Type& elem, int count, const Tok& at) {
        if (!elem.Numeric()) FailAt(at, "arrays of " + TypeName(elem) + " outside constant buffers are not supported by okay-winrun's HLSL compiler yet");
        const int regs = elem.matrix ? elem.rows : 1;
        if (static_cast<long>(count) * regs > 4096) FailAt(at, "the array is too large", "X3059");
        Value v;
        v.type = elem;
        v.file = kIdx;
        v.reg = static_cast<int>(idxTemps_.size());
        idxTemps_.push_back(count * regs);
        v.arrayCount = count;
        v.arrayStride = regs;
        v.assignable = true;
        return v;
    }
    // An initializer list "{ a, b, { c, d } }": every scalar component of every value, in order (HLSL flattens them).
    void CollectInit(std::vector<Value>& out) {
        Expect("{");
        while (!Is("}")) {
            const Tok at = Peek();
            Nest nest(*this, at);
            if (Is("{")) CollectInit(out);
            else Flatten(AssignExpr(), out, at);
            if (!Accept(",")) break;
        }
        Expect("}");
        if (out.size() > 65536) FailAt(Peek(), "the initializer list is too long");
    }
    void Flatten(const Value& v, std::vector<Value>& out, const Tok& at) {
        if (v.arrayCount > 0) {
            for (int i = 0; i < v.arrayCount; ++i) {
                Value e = v;
                e.arrayCount = 0;
                ShiftCB(e, i * v.arrayStride, -1, 0);
                Flatten(e, out, at);
            }
        } else if (v.type.base == Base::Struct) {
            for (const Value& m : v.members) Flatten(m, out, at);
        } else if (v.type.matrix) {
            for (int i = 0; i < v.type.rows; ++i)
                for (int j = 0; j < v.type.cols; ++j) out.push_back(Elem(v, i, j));
        } else {
            RequireNumeric(v, at);
            for (int k = 0; k < v.type.Comps(); ++k) out.push_back(Comp(v, k));
        }
    }
    static int FlatCount(const Type& ty) {
        if (ty.base == Base::Struct) {
            int n = 0;
            for (const Field& f : ty.st->fields) n += FlatCount(f.type);
            return n;
        }
        return ty.Comps();
    }
    // Fills dst (a variable, an array element or a struct) from comps[k...].
    void FillFrom(const Value& dst, const std::vector<Value>& comps, size_t& k, const Tok& at) {
        if (dst.type.base == Base::Struct) {
            for (const Value& m : dst.members) FillFrom(m, comps, k, at);
            return;
        }
        Value d = dst;
        d.assignable = true;
        if (d.type.matrix) {
            for (int i = 0; i < d.type.rows; ++i)
                for (int j = 0; j < d.type.cols; ++j) {
                    Value r = Row(d, i);
                    r.assignable = true;
                    MoveInto(Comp(r, j), ConvertBase(comps[k++], d.type.base));
                }
            return;
        }
        for (int j = 0; j < d.type.Comps(); ++j) MoveInto(Comp(d, j), ConvertBase(comps[k++], d.type.base));
    }
    // A variable's initializer list: for an array (count elements, or as many as the list holds when count is -1)
    // or a single value. Returns the storage.
    Value InitList(const Type& ty, int count, const Tok& at) {
        std::vector<Value> comps;
        CollectInit(comps);
        const int per = FlatCount(ty);
        if (count < 0) {
            if (comps.empty() || comps.size() % per) FailAt(at, "the initializer list does not fill a whole number of elements", "X3017");
            count = static_cast<int>(comps.size() / per);
        }
        const size_t want = static_cast<size_t>(per) * (count > 0 ? count : 1);
        if (comps.size() != want)
            FailAt(at, "initializer list has " + std::to_string(comps.size()) + " values, " + std::to_string(want) + " are needed", "X3017");
        size_t k = 0;
        if (count == 0) {
            Value s = Storage(ty, true);
            FillFrom(s, comps, k, at);
            return s;
        }
        Value arr = ArrayStorage(ty, count, at);
        for (int i = 0; i < count; ++i) {
            Value e = arr;
            e.arrayCount = 0;
            ShiftCB(e, i * arr.arrayStride, -1, 0);
            FillFrom(e, comps, k, at);
        }
        return arr;
    }

    static uint32_t DstTok(int file, unsigned mask) {
        return 2u | (mask << 4) | (static_cast<uint32_t>(file) << 12) | (1u << 20);
    }
    void PutDst(std::vector<uint32_t>& o, int file, int reg, unsigned mask) {
        if (file == kNull) { o.push_back(0x0000D000u); return; }
        if (file == kDepth) { o.push_back(0x0000C001u); return; }
        o.push_back(DstTok(file, mask));
        o.push_back(static_cast<uint32_t>(reg));
    }
    void PutDst(std::vector<uint32_t>& o, const Value& v, unsigned mask) {
        if (v.file != kIdx) { PutDst(o, v.file, v.reg, mask); return; }
        // x#[element] or x#[element + r#.c]: two indices, the second immediate or immediate plus relative.
        o.push_back((DstTok(kIdx, mask) & ~(3u << 20)) | (2u << 20) | (v.relTemp >= 0 ? 3u << 25 : 0u));
        PutIndices(o, v);
    }
    void PutIndices(std::vector<uint32_t>& o, const Value& v) {
        o.push_back(static_cast<uint32_t>(v.reg));
        o.push_back(static_cast<uint32_t>(v.cbReg));
        if (v.relTemp >= 0) {
            o.push_back(2u | (2u << 2) | (static_cast<uint32_t>(v.relComp) << 4) | (kTemp << 12) | (1u << 20));
            o.push_back(static_cast<uint32_t>(v.relTemp));
        }
    }

    // A source operand: register component for each of the 4 swizzle positions comes from map[c] (a logical component
    // of v; -1 = not read). select1: one component, as conditions and scalar operands want.
    void PutSrc(std::vector<uint32_t>& o, const Value& v, const int map[4], int mod = kNoMod, bool select1 = false) {
        int first = 0;
        for (int c = 0; c < 4; ++c)
            if (map[c] >= 0) { first = map[c]; break; }
        if (v.file == kImm) {
            // One value only where one component is read: a vector destination gets all four values written out
            // (Microsoft's compiler does the same; Wine's translator does not spread a one-value immediate).
            int used = 0;
            for (int c = 0; c < 4; ++c) used += map[c] >= 0;
            uint32_t vals[4];
            for (int c = 0; c < 4; ++c) vals[c] = v.imm[map[c] >= 0 ? map[c] : first];
            if (mod & kAbs)
                for (auto& x : vals) x &= 0x7FFFFFFFu;
            if (mod & kNeg)
                for (auto& x : vals) x ^= 0x80000000u;
            if (used <= 1 || select1) {
                o.push_back(0x00004001u);
                o.push_back(vals[0]);
            } else {
                o.push_back(0x00004002u);
                for (uint32_t x : vals) o.push_back(x);
            }
            return;
        }
        uint32_t tok = 2u | (static_cast<uint32_t>(v.file) << 12);
        if (select1) {
            tok |= (2u << 2) | (static_cast<uint32_t>(v.sw[first]) << 4);
        } else {
            uint32_t swz = 0;
            for (int c = 0; c < 4; ++c) swz |= static_cast<uint32_t>(v.sw[map[c] >= 0 ? map[c] : first]) << (2 * c);
            tok |= (1u << 2) | (swz << 4);
        }
        const bool cb = v.file == kCB || v.file == kIdx;
        // Shader model 5.1 names a constant buffer by its range ID and register, then the 16-byte row: three indices.
        const bool cb3 = v.file == kCB && Sm51();
        tok |= (cb3 ? 3u : cb ? 2u : 1u) << 20;
        if (cb && v.relTemp >= 0) tok |= 3u << (cb3 ? 28 : 25);  // the row index: immediate plus relative
        if (mod) tok |= 0x80000000u;
        o.push_back(tok);
        if (mod) o.push_back(1u | (static_cast<uint32_t>(mod) << 6));
        if (cb) {
            if (cb3) o.push_back(static_cast<uint32_t>(cbuffers_[v.cb].id));
            o.push_back(static_cast<uint32_t>(v.reg));
            o.push_back(static_cast<uint32_t>(v.cbReg));
            if (v.relTemp >= 0) {
                o.push_back(2u | (2u << 2) | (static_cast<uint32_t>(v.relComp) << 4) | (kTemp << 12) | (1u << 20));
                o.push_back(static_cast<uint32_t>(v.relTemp));
            }
        } else {
            o.push_back(static_cast<uint32_t>(v.reg));
        }
    }
    void Emit(int opcode, uint32_t extra, const std::vector<uint32_t>& ops) {
        // Inlining can grow code exponentially (each function calling the next twice): stop at 4 million words.
        if (code_.size() > (4u << 20)) Fail(Peek().line, Peek().col, "the shader is too large (over 16 MB of code)", "X3000");
        code_.push_back(static_cast<uint32_t>(opcode) | extra | (static_cast<uint32_t>(ops.size() + 1) << 24));
        code_.insert(code_.end(), ops.begin(), ops.end());
    }
    static void Broadcast(const Value& v, int n, int map[4]) {
        for (int c = 0; c < 4; ++c) map[c] = c < n ? (v.type.Comps() == 1 ? 0 : c) : -1;
    }
    static unsigned Mask(int n) { return (1u << n) - 1u; }

    Value Op1(int op, const Value& a, const Type& rt, int mod = kNoMod, uint32_t extra = 0) {
        Value r = NewTemp(rt);
        std::vector<uint32_t> o;
        int m[4];
        PutDst(o, r, Mask(rt.Comps()));
        Broadcast(a, rt.Comps(), m);
        PutSrc(o, a, m, mod);
        Emit(op, extra, o);
        return r;
    }
    Value Op2(int op, const Value& a, const Value& b, const Type& rt, int modA = kNoMod, int modB = kNoMod) {
        Value r = NewTemp(rt);
        std::vector<uint32_t> o;
        int m[4];
        PutDst(o, r, Mask(rt.Comps()));
        Broadcast(a, rt.Comps(), m);
        PutSrc(o, a, m, modA);
        Broadcast(b, rt.Comps(), m);
        PutSrc(o, b, m, modB);
        Emit(op, 0, o);
        return r;
    }
    Value Op3(int op, const Value& a, const Value& b, const Value& c, const Type& rt, int modC = kNoMod) {
        Value r = NewTemp(rt);
        std::vector<uint32_t> o;
        int m[4];
        PutDst(o, r, Mask(rt.Comps()));
        Broadcast(a, rt.Comps(), m);
        PutSrc(o, a, m);
        Broadcast(b, rt.Comps(), m);
        PutSrc(o, b, m);
        Broadcast(c, rt.Comps(), m);
        PutSrc(o, c, m, modC);
        Emit(op, 0, o);
        return r;
    }
    // imul / udiv style: two destinations; `which` picks the one kept (the other is null).
    Value Op2Dual(int op, const Value& a, const Value& b, const Type& rt, int which) {
        Value r = NewTemp(rt);
        std::vector<uint32_t> o;
        int m[4];
        if (which == 0) { PutDst(o, r, Mask(rt.Comps())); PutDst(o, kNull, 0, 0); }
        else { PutDst(o, kNull, 0, 0); PutDst(o, r, Mask(rt.Comps())); }
        Broadcast(a, rt.Comps(), m);
        PutSrc(o, a, m);
        Broadcast(b, rt.Comps(), m);
        PutSrc(o, b, m);
        Emit(op, 0, o);
        return r;
    }
    void EmitCond(int op, const Value& c) {  // if_nz / breakc_nz / discard_nz on a scalar condition
        std::vector<uint32_t> o;
        const int m[4] = {0, -1, -1, -1};
        PutSrc(o, c, m, kNoMod, true);
        Emit(op, kTestNonZero, o);
    }
    void EmitCondZ(int op, const Value& c) {
        std::vector<uint32_t> o;
        const int m[4] = {0, -1, -1, -1};
        PutSrc(o, c, m, kNoMod, true);
        Emit(op, 0, o);
    }
    void MoveInto(const Value& dst, const Value& src) {
        int map[4] = {-1, -1, -1, -1};
        unsigned mask = 0;
        const int n = dst.type.Comps();
        for (int k = 0; k < n; ++k) {
            const int c = dst.sw[k];
            map[c] = src.type.Comps() == 1 ? 0 : k;
            mask |= 1u << c;
        }
        std::vector<uint32_t> o;
        PutDst(o, dst, mask);
        PutSrc(o, src, map);
        Emit(MOV, 0, o);
    }

    // ---- value views ----
    static Value Comp(const Value& v, int k) {
        Value r = v;
        r.type = Vec(v.type.base, 1);
        if (v.file == kImm) r.imm[0] = v.imm[k];
        else r.sw[0] = v.sw[k];
        return r;
    }
    static Value OffsetReg(Value v, int regs) {
        if (v.file == kCB || v.file == kIdx) v.cbReg += regs;
        else v.reg += regs;
        return v;
    }
    static Value Elem(const Value& m, int i, int j) {
        Value r;
        if (m.file == kImm) {
            r = Imm(m.type.base, 1, &m.imm[i * m.type.cols + j]);
            return r;
        }
        r = OffsetReg(m, m.colMajor ? j : i);
        r.type = Vec(m.type.base, 1);
        r.sw[0] = static_cast<uint8_t>(m.colMajor ? i : j);
        return r;
    }
    Value Row(const Value& m, int i) {
        const Type vt = Vec(m.type.base, m.type.cols);
        if (m.file == kImm) return Imm(m.type.base, m.type.cols, &m.imm[i * m.type.cols]);
        if (!m.colMajor) {
            Value r = OffsetReg(m, i);
            r.type = vt;
            for (int k = 0; k < 4; ++k) r.sw[k] = static_cast<uint8_t>(k);
            return r;
        }
        Value r = NewTemp(vt);
        for (int j = 0; j < m.type.cols; ++j) MoveInto(Comp(r, j), Elem(m, i, j));
        return r;
    }
    Value Col(const Value& m, int j) {
        const Type vt = Vec(m.type.base, m.type.rows);
        if (m.file != kImm && m.colMajor) {
            Value r = OffsetReg(m, j);
            r.type = vt;
            for (int k = 0; k < 4; ++k) r.sw[k] = static_cast<uint8_t>(k);
            return r;
        }
        Value r = NewTemp(vt);
        for (int i = 0; i < m.type.rows; ++i) MoveInto(Comp(r, i), Elem(m, i, j));
        return r;
    }

    void Assign(const Value& dst, const Value& src, const Tok& at) {
        if (!dst.assignable) FailAt(at, "l-value specifies const object", "X3025");
        if (dst.type.base == Base::Struct) {
            for (size_t i = 0; i < dst.members.size(); ++i) Assign(dst.members[i], src.members[i], at);
        } else if (dst.type.matrix) {
            for (int i = 0; i < dst.type.rows; ++i) {
                Value d = Row(dst, i);
                d.assignable = true;
                MoveInto(d, Row(src, i));
            }
        } else {
            MoveInto(dst, src);
        }
    }

    // ---- conversions ----
    static uint32_t ConvertBits(uint32_t v, Base from, Base to) {
        if (from == to) return v;
        if (to == Base::Bool) {
            if (from == Base::Float) return BitsFloat(v) != 0.0f ? 0xFFFFFFFFu : 0;
            return v ? 0xFFFFFFFFu : 0;
        }
        if (to == Base::Float) {
            if (from == Base::Int) return FloatBits(static_cast<float>(static_cast<int32_t>(v)));
            if (from == Base::Uint) return FloatBits(static_cast<float>(v));
            return FloatBits(v ? 1.0f : 0.0f);
        }
        if (from == Base::Float) {
            const float f = BitsFloat(v);
            if (to == Base::Int) return static_cast<uint32_t>(static_cast<int32_t>(f));
            return f <= 0 ? 0 : static_cast<uint32_t>(f);
        }
        if (from == Base::Bool) return v ? 1 : 0;
        return v;  // int <-> uint keep their bits
    }
    Value ConvertBase(const Value& v, Base to) {
        const Base from = v.type.base;
        const int n = v.type.Comps();
        if (from == to) return v;
        if (v.file == kImm) {
            Value r = v;
            r.type.base = to;
            for (int i = 0; i < n; ++i) r.imm[i] = ConvertBits(v.imm[i], from, to);
            return r;
        }
        const Type rt = Vec(to, n);
        if (to == Base::Float) {
            if (from == Base::Int) return Op1(ITOF, v, rt);
            if (from == Base::Uint) return Op1(UTOF, v, rt);
            return Op2(AND, v, ImmFloat(1.0f), rt);
        }
        if (to == Base::Bool) {
            if (from == Base::Float) return Op2(NE, v, ImmFloat(0.0f), rt);
            return Op2(INE, v, ImmInt(0), rt);
        }
        if (from == Base::Float) return Op1(to == Base::Int ? FTOI : FTOU, v, rt);
        if (from == Base::Bool) return Op2(AND, v, ImmInt(1), rt);
        Value r = v;  // int <-> uint
        r.type.base = to;
        return r;
    }
    Value Convert(const Value& v, const Type& to, const Tok& at, bool explicitCast = false) {
        if (to.base == Base::Struct || v.type.base == Base::Struct) {
            if (SameType(v.type, to)) return v;
            if (to.base == Base::Struct && explicitCast && v.type.Scalar()) {  // (S)0: every member from the scalar
                Value r = NewTemp(to);
                FillStruct(r, v, at);
                return r;
            }
            FailAt(at, "cannot convert from '" + TypeName(v.type) + "' to '" + TypeName(to) + "'", "X3017");
        }
        if (!to.Numeric() || !v.type.Numeric()) {
            if (SameType(v.type, to)) return v;
            FailAt(at, "cannot convert from '" + TypeName(v.type) + "' to '" + TypeName(to) + "'", "X3017");
        }
        if (to.matrix || v.type.matrix) {
            if (to.matrix && v.type.matrix && to.rows <= v.type.rows && to.cols <= v.type.cols) {
                if (to.rows == v.type.rows && to.cols == v.type.cols && to.base == v.type.base) return v;
                Value r = NewTemp(to);
                for (int i = 0; i < to.rows; ++i)
                    for (int j = 0; j < to.cols; ++j) {
                        Value d = Comp(Row(r, i), j);
                        MoveInto(d, ConvertBase(Elem(v, i, j), to.base));
                    }
                return r;
            }
            if (to.matrix && v.type.Scalar()) {
                Value s = ConvertBase(v, to.base);
                Value r = NewTemp(to);
                for (int i = 0; i < to.rows; ++i) MoveInto(Row(r, i), s);
                return r;
            }
            FailAt(at, "cannot convert from '" + TypeName(v.type) + "' to '" + TypeName(to) + "'", "X3017");
        }
        const int n = to.Comps(), m = v.type.Comps();
        Value x = v;
        if (m == 1 && n > 1) {
            if (x.file == kImm)
                for (int i = 1; i < n; ++i) x.imm[i] = x.imm[0];
            else
                for (int i = 1; i < 4; ++i) x.sw[i] = x.sw[0];
        } else if (m < n) {
            FailAt(at, "cannot implicitly convert from '" + TypeName(v.type) + "' to '" + TypeName(to) + "'", "X3017");
        }
        x.type = Vec(v.type.base, n);
        x.assignable = false;
        return ConvertBase(x, to.base);
    }
    void FillStruct(const Value& dst, const Value& s, const Tok& at) {
        for (size_t i = 0; i < dst.members.size(); ++i) {
            const Value& d = dst.members[i];
            if (d.type.base == Base::Struct) FillStruct(d, s, at);
            else {
                Value dd = d;
                dd.assignable = true;
                Assign(dd, Convert(s, d.type, at, true), at);
            }
        }
    }

    // ---- arithmetic ----
    static Base Promote(Base a, Base b) {
        if (a == Base::Float || b == Base::Float) return Base::Float;
        if (a == Base::Uint || b == Base::Uint) return Base::Uint;
        return Base::Int;
    }
    void RequireNumeric(const Value& v, const Tok& at) {
        if (!v.type.Numeric()) FailAt(at, "a " + TypeName(v.type) + " cannot be used in arithmetic", "X3020");
    }
    // Both sides to one type: scalars spread, longer vectors cut to the shorter (as HLSL does, with a warning).
    void Unify(Value& a, Value& b, Base base, const Tok& at) {
        RequireNumeric(a, at);
        RequireNumeric(b, at);
        if (a.type.matrix || b.type.matrix) {
            if (a.type.matrix && b.type.matrix && a.type.rows == b.type.rows && a.type.cols == b.type.cols) {
                a = Convert(a, Mat(base, a.type.rows, a.type.cols), at);
                b = Convert(b, Mat(base, b.type.rows, b.type.cols), at);
                return;
            }
            const Type mt = a.type.matrix ? a.type : b.type;
            if ((a.type.matrix ? b : a).type.Scalar()) {
                a = Convert(a, Mat(base, mt.rows, mt.cols), at);
                b = Convert(b, Mat(base, mt.rows, mt.cols), at);
                return;
            }
            FailAt(at, "matrix and vector arithmetic needs mul() in HLSL", "X3020");
        }
        const int na = a.type.Comps(), nb = b.type.Comps();
        const int n = na == 1 ? nb : nb == 1 ? na : std::min(na, nb);
        a = Convert(a, Vec(base, n), at, true);
        b = Convert(b, Vec(base, n), at, true);
    }
    // A matrix operation done one row at a time.
    template <typename F>
    Value PerRow(const Value& a, const Value& b, const Type& rt, F f) {
        Value r = NewTemp(rt);
        for (int i = 0; i < rt.rows; ++i) MoveInto(Row(r, i), f(Row(a, i), Row(b, i)));
        return r;
    }

    static bool FoldFloat(const std::string& op, float x, float y, uint32_t& out) {
        float r;
        if (op == "+") r = x + y;
        else if (op == "-") r = x - y;
        else if (op == "*") r = x * y;
        else if (op == "/") r = x / y;
        else return false;
        out = FloatBits(r);
        return true;
    }
    static bool FoldInt(const std::string& op, Base b, uint32_t x, uint32_t y, uint32_t& out) {
        const int32_t sx = static_cast<int32_t>(x), sy = static_cast<int32_t>(y);
        if (op == "+") out = x + y;
        else if (op == "-") out = x - y;
        else if (op == "*") out = x * y;
        else if (op == "/" || op == "%") {
            if (y == 0) return false;
            if (b == Base::Uint) out = op == "/" ? x / y : x % y;
            else out = static_cast<uint32_t>(op == "/" ? sx / sy : sx % sy);
        } else if (op == "&") out = x & y;
        else if (op == "|") out = x | y;
        else if (op == "^") out = x ^ y;
        else if (op == "<<") out = x << (y & 31);
        else if (op == ">>") out = b == Base::Uint ? x >> (y & 31) : static_cast<uint32_t>(sx >> (y & 31));
        else return false;
        return true;
    }

    Value Arith(const std::string& op, Value a, Value b, const Tok& at) {
        RequireNumeric(a, at);
        RequireNumeric(b, at);
        const bool bitwise = op == "&" || op == "|" || op == "^" || op == "<<" || op == ">>";
        Base base = Promote(a.type.base, b.type.base);
        if (bitwise) {
            if (base == Base::Float) FailAt(at, "bitwise operations need integers", "X3082");
            if (op == "<<" || op == ">>") base = a.type.base == Base::Uint ? Base::Uint : Base::Int;
        }
        Unify(a, b, base, at);
        const Type rt = a.type;
        if (rt.matrix) return PerRow(a, b, rt, [&](const Value& x, const Value& y) { return Arith(op, x, y, at); });
        const int n = rt.Comps();
        if (a.file == kImm && b.file == kImm) {
            Value r = a;
            bool ok = true;
            for (int i = 0; i < n && ok; ++i)
                ok = base == Base::Float ? FoldFloat(op, BitsFloat(a.imm[i]), BitsFloat(b.imm[i]), r.imm[i])
                                         : FoldInt(op, base, a.imm[i], b.imm[i], r.imm[i]);
            if (ok) return r;
        }
        if (base == Base::Float) {
            if (op == "+") return Op2(ADD, a, b, rt);
            if (op == "-") return Op2(ADD, a, b, rt, kNoMod, kNeg);
            if (op == "*") return Op2(MUL, a, b, rt);
            if (op == "/") return Op2(DIV, a, b, rt);
            if (op == "%") {  // fmod: a - b * trunc(a / b)
                Value q = Op1(ROUND_Z, Op2(DIV, a, b, rt), rt);
                return Op2(ADD, a, Op2(MUL, q, b, rt), rt, kNoMod, kNeg);
            }
        }
        if (op == "+") return Op2(IADD, a, b, rt);
        if (op == "-") return Op2(IADD, a, Op1(INEG, b, rt), rt);
        if (op == "*") return Op2Dual(IMUL, a, b, rt, 1);
        if (op == "&") return Op2(AND, a, b, rt);
        if (op == "|") return Op2(OR, a, b, rt);
        if (op == "^") return Op2(XOR, a, b, rt);
        if (op == "<<") return Op2(ISHL, a, b, rt);
        if (op == ">>") return Op2(base == Base::Uint ? USHR : ISHR, a, b, rt);
        if (op == "/" || op == "%") {
            if (base == Base::Uint) return Op2Dual(UDIV, a, b, rt, op == "/" ? 0 : 1);
            // Signed: divide the magnitudes, then give the quotient the sign of a*b, the remainder the sign of a.
            const Type ut = Vec(Base::Uint, n);
            Value ma = Op2(IMAX, a, Op1(INEG, a, rt), rt);
            Value mb = Op2(IMAX, b, Op1(INEG, b, rt), rt);
            Value q = Op2Dual(UDIV, ma, mb, ut, op == "/" ? 0 : 1);
            Value s = op == "/" ? Op2(ISHR, Op2(XOR, a, b, rt), ImmInt(31), rt) : Op2(ISHR, a, ImmInt(31), rt);
            q.type = rt;
            return Op2(IADD, Op2(XOR, q, s, rt), Op1(INEG, s, rt), rt);
        }
        FailAt(at, "operator " + op + " is not supported here");
    }

    Value Compare(const std::string& op, Value a, Value b, const Tok& at) {
        Base base = Promote(a.type.base == Base::Bool ? Base::Int : a.type.base, b.type.base == Base::Bool ? Base::Int : b.type.base);
        Unify(a, b, base, at);
        if (a.type.matrix) FailAt(at, "comparing matrices is not supported by okay-winrun's HLSL compiler yet");
        const Type rt = Vec(Base::Bool, a.type.Comps());
        const bool swap = op == ">" || op == "<=";
        if (swap) std::swap(a, b);
        const std::string o = op == ">" ? "<" : op == "<=" ? ">=" : op;
        if (a.file == kImm && b.file == kImm) {
            Value r = a;
            r.type = rt;
            for (int i = 0; i < rt.Comps(); ++i) {
                bool v;
                if (base == Base::Float) {
                    const float x = BitsFloat(a.imm[i]), y = BitsFloat(b.imm[i]);
                    v = o == "<" ? x < y : o == ">=" ? x >= y : o == "==" ? x == y : x != y;
                } else if (base == Base::Uint) {
                    v = o == "<" ? a.imm[i] < b.imm[i] : o == ">=" ? a.imm[i] >= b.imm[i] : o == "==" ? a.imm[i] == b.imm[i] : a.imm[i] != b.imm[i];
                } else {
                    const int32_t x = static_cast<int32_t>(a.imm[i]), y = static_cast<int32_t>(b.imm[i]);
                    v = o == "<" ? x < y : o == ">=" ? x >= y : o == "==" ? x == y : x != y;
                }
                r.imm[i] = v ? 0xFFFFFFFFu : 0;
            }
            return r;
        }
        int opc;
        if (base == Base::Float) opc = o == "<" ? LT : o == ">=" ? GE : o == "==" ? EQ : NE;
        else if (base == Base::Uint) opc = o == "<" ? ULT : o == ">=" ? UGE : o == "==" ? IEQ : INE;
        else opc = o == "<" ? ILT : o == ">=" ? IGE : o == "==" ? IEQ : INE;
        return Op2(opc, a, b, rt);
    }

    Value ToBool(const Value& v, const Tok& at) {
        RequireNumeric(v, at);
        if (v.type.matrix) FailAt(at, "a matrix cannot be a condition");
        return Convert(v, Vec(Base::Bool, v.type.Comps()), at, true);
    }
    Value ToBoolScalar(const Value& v, const Tok& at) {
        Value b = ToBool(v, at);
        if (b.type.Comps() != 1) FailAt(at, "a condition must be a scalar (use any() or all())", "X3019");
        return b;
    }
    // A scalar in a temp register (or an immediate), for conditions.
    Value Logic(const std::string& op, Value a, Value b, const Tok& at) {
        a = ToBool(a, at);
        b = ToBool(b, at);
        const int na = a.type.Comps(), nb = b.type.Comps();
        const int n = na == 1 ? nb : nb == 1 ? na : std::min(na, nb);
        a = Convert(a, Vec(Base::Bool, n), at, true);
        b = Convert(b, Vec(Base::Bool, n), at, true);
        if (a.file == kImm && b.file == kImm) {
            Value r = a;
            for (int i = 0; i < a.type.Comps(); ++i) r.imm[i] = op == "&&" ? (a.imm[i] & b.imm[i]) : (a.imm[i] | b.imm[i]);
            return r;
        }
        return Op2(op == "&&" ? AND : OR, a, b, a.type);
    }

    Value Negate(const Value& v, const Tok& at) {
        RequireNumeric(v, at);
        if (v.type.matrix) return Arith("*", v, ImmInt(-1), at);
        if (v.file == kImm) {
            Value r = v;
            if (r.type.base == Base::Bool) r = ConvertBase(r, Base::Int);
            for (int i = 0; i < r.type.Comps(); ++i)
                r.imm[i] = r.type.base == Base::Float ? r.imm[i] ^ 0x80000000u : static_cast<uint32_t>(-static_cast<int32_t>(r.imm[i]));
            return r;
        }
        if (v.type.base == Base::Float) return Op1(MOV, v, v.type, kNeg);
        Value i = v.type.base == Base::Bool ? ConvertBase(v, Base::Int) : v;
        return Op1(INEG, i, i.type);
    }

    // ---- expressions ----
    Value Expr() {
        Value v = AssignExpr();
        while (Accept(",")) v = AssignExpr();
        return v;
    }

    Value AssignExpr() {
        const Tok at = Peek();
        Value lhs = Ternary();
        static const char* const kOps[] = {"=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>="};
        for (const char* op : kOps) {
            if (!Is(op)) continue;
            const Tok opTok = Peek();
            ++p_;
            Value rhs = AssignExpr();
            if (!lhs.assignable) FailAt(opTok, "l-value specifies const object", "X3025");
            Value v;
            if (std::strcmp(op, "=") == 0) v = rhs;
            else v = Arith(std::string(op, std::strlen(op) - 1), lhs, rhs, opTok);
            Assign(lhs, Convert(v, lhs.type, opTok), opTok);
            return lhs;
        }
        (void)at;
        return lhs;
    }

    Value Ternary() {
        Value c = Binary(1);
        if (!Is("?")) return c;
        const Tok at = Peek();
        ++p_;
        Value a = AssignExpr();
        Expect(":");
        Value b = AssignExpr();
        Value cond = ToBool(c, at);
        if (a.type.base == Base::Struct || b.type.base == Base::Struct || a.type.matrix || b.type.matrix)
            FailAt(at, "?: on structs and matrices is not supported by okay-winrun's HLSL compiler yet");
        const Base base = a.type.base == b.type.base ? a.type.base : Promote(a.type.base, b.type.base);
        Unify(a, b, base, at);
        const int nc = cond.type.Comps(), n = a.type.Comps();
        if (nc > 1 && nc != n) {
            const int m = n == 1 ? nc : std::min(n, nc);
            a = Convert(a, Vec(base, m), at, true);
            b = Convert(b, Vec(base, m), at, true);
            cond = Convert(cond, Vec(Base::Bool, m), at, true);
        }
        if (cond.file == kImm && cond.type.Comps() == 1) return cond.imm[0] ? a : b;
        return Op3(MOVC, cond, a, b, a.type);
    }

    static int Prec(const Tok& t) {
        if (t.k != TK::Punct) return 0;
        const std::string& s = t.s;
        if (s == "||") return 1;
        if (s == "&&") return 2;
        if (s == "|") return 3;
        if (s == "^") return 4;
        if (s == "&") return 5;
        if (s == "==" || s == "!=") return 6;
        if (s == "<" || s == ">" || s == "<=" || s == ">=") return 7;
        if (s == "<<" || s == ">>") return 8;
        if (s == "+" || s == "-") return 9;
        if (s == "*" || s == "/" || s == "%") return 10;
        return 0;
    }
    Value Binary(int minPrec) {
        Value l = Unary();
        for (;;) {
            const Tok op = Peek();
            const int pr = Prec(op);
            if (pr == 0 || pr < minPrec) return l;
            ++p_;
            Value r = Binary(pr + 1);
            if (op.s == "||" || op.s == "&&") l = Logic(op.s, l, r, op);
            else if (pr == 6 || pr == 7) l = Compare(op.s, l, r, op);
            else l = Arith(op.s, l, r, op);
        }
    }

    Value Unary() {
        const Tok at = Peek();
        Nest nest(*this, at);
        if (Accept("-")) return Negate(Unary(), at);
        if (Accept("+")) {
            Value v = Unary();
            RequireNumeric(v, at);
            v.assignable = false;
            return v;
        }
        if (Accept("!")) {
            Value b = ToBool(Unary(), at);
            if (b.file == kImm) {
                for (int i = 0; i < b.type.Comps(); ++i) b.imm[i] = ~b.imm[i];
                return b;
            }
            return Op1(NOT, b, b.type);
        }
        if (Accept("~")) {
            Value v = Unary();
            if (v.type.base != Base::Int && v.type.base != Base::Uint) FailAt(at, "~ needs an integer", "X3082");
            if (v.file == kImm) {
                for (int i = 0; i < v.type.Comps(); ++i) v.imm[i] = ~v.imm[i];
                return v;
            }
            return Op1(NOT, v, v.type);
        }
        if (Is("++") || Is("--")) {
            const std::string op = Peek().s == "++" ? "+" : "-";
            ++p_;
            Value v = Unary();
            if (!v.assignable) FailAt(at, "l-value specifies const object", "X3025");
            Assign(v, Convert(Arith(op, v, ImmInt(1), at), v.type, at), at);
            return v;
        }
        if (Is("(")) {
            Type ty;
            size_t n = 0;
            if (TypeAt(1, ty, &n) && Is(")", 1 + n)) {
                p_ += 2 + n;
                Value v = Unary();
                return Convert(v, ty, at, true);
            }
        }
        return Postfix();
    }

    Value Postfix() {
        Value v = Primary();
        for (;;) {
            const Tok at = Peek();
            if (Accept(".")) {
                const Tok nameTok = Peek();
                const std::string name = ExpectIdent();
                if (Is("(")) {
                    v = Method(v, name, nameTok);
                    continue;
                }
                v = Member(v, name, nameTok);
            } else if (Accept("[")) {
                Value idx = Expr();
                Expect("]");
                v = Index(v, idx, at);
            } else if (Is("++") || Is("--")) {
                const std::string op = Peek().s == "++" ? "+" : "-";
                ++p_;
                if (!v.assignable) FailAt(at, "l-value specifies const object", "X3025");
                Value old = NewTemp(v.type);
                Assign(Assignable(old), v, at);
                Assign(v, Convert(Arith(op, v, ImmInt(1), at), v.type, at), at);
                v = old;
            } else {
                return v;
            }
        }
    }
    static Value Assignable(Value v) {
        v.assignable = true;
        for (auto& m : v.members) m = Assignable(m);
        return v;
    }
    static Value Constant(Value v) {  // a const variable: read only
        v.assignable = false;
        for (auto& m : v.members) m = Constant(m);
        return v;
    }

    Value Member(const Value& v, const std::string& name, const Tok& at) {
        if (v.type.base == Base::Struct) {
            for (size_t i = 0; i < v.type.st->fields.size(); ++i)
                if (v.type.st->fields[i].name == name) return v.members[i];
            FailAt(at, "'" + name + "' is not a member of '" + TypeName(v.type) + "'", "X3018");
        }
        if (!v.type.Numeric() || v.type.matrix) FailAt(at, "invalid subscript '" + name + "'", "X3018");
        if (name.empty() || name.size() > 4) FailAt(at, "invalid subscript '" + name + "'", "X3018");
        int sel[4];
        const bool xyzw = std::strchr("xyzw", name[0]) != nullptr;
        for (size_t k = 0; k < name.size(); ++k) {
            const char* set = xyzw ? "xyzw" : "rgba";
            const char* f = std::strchr(set, name[k]);
            if (!f || !*f) FailAt(at, "invalid subscript '" + name + "'", "X3018");
            sel[k] = static_cast<int>(f - set);
            if (sel[k] >= v.type.Comps()) FailAt(at, "invalid subscript '" + name + "'", "X3018");
        }
        Value r = v;
        r.type = Vec(v.type.base, static_cast<int>(name.size()));
        bool distinct = true;
        for (size_t k = 0; k < name.size(); ++k) {
            if (v.file == kImm) r.imm[k] = v.imm[sel[k]];
            else r.sw[k] = v.sw[sel[k]];
            for (size_t j = 0; j < k; ++j) distinct = distinct && sel[j] != sel[k];
        }
        r.assignable = v.assignable && distinct;
        return r;
    }

    Value Index(const Value& v, Value idx, const Tok& at) {
        if (v.arrayCount > 0) {
            idx = Convert(idx, Vec(Base::Int, 1), at, true);
            Value e = v;
            e.arrayCount = 0;
            if (idx.file == kImm) {
                const int i = static_cast<int>(idx.imm[0]);
                if (i < 0 || i >= v.arrayCount) FailAt(at, "array index out of bounds", "X3504");
                ShiftCB(e, i * v.arrayStride, -1, 0);
                return e;
            }
            if (v.relTemp >= 0) FailAt(at, "nested dynamic indexing is not supported by okay-winrun's HLSL compiler yet");
            Value scaled = idx;
            if (v.arrayStride > 1) scaled = Op2Dual(IMUL, idx, ImmInt(v.arrayStride), Vec(Base::Int, 1), 1);
            if (scaled.file != kTemp) scaled = Op1(MOV, scaled, Vec(Base::Int, 1));
            ShiftCB(e, 0, scaled.reg, scaled.sw[0]);
            if (e.file == kCB) cbuffers_[e.cb].dynamic = true;
            return e;
        }
        if (!v.type.Numeric() || v.type.Comps() == 1) FailAt(at, "indexing needs an array, a vector or a matrix", "X3121");
        idx = Convert(idx, Vec(Base::Int, 1), at, true);
        if (idx.file != kImm) FailAt(at, "a vector or matrix index must be a constant in okay-winrun's HLSL compiler");
        const int i = static_cast<int>(idx.imm[0]);
        if (v.type.matrix) {
            if (i < 0 || i >= v.type.rows) FailAt(at, "matrix row index out of bounds", "X3504");
            Value r = Row(v, i);
            r.assignable = v.assignable && !v.colMajor;
            return r;
        }
        if (i < 0 || i >= v.type.Comps()) FailAt(at, "vector index out of bounds", "X3504");
        Value r = Comp(v, i);
        return r;
    }

    Value Primary() {
        const Tok at = Peek();
        if (at.k == TK::Int) {
            ++p_;
            return ImmInt(static_cast<int32_t>(at.i), at.isUint ? Base::Uint : Base::Int);
        }
        if (at.k == TK::Float) {
            ++p_;
            return ImmFloat(static_cast<float>(at.f));
        }
        if (Accept("(")) {
            Value v = Expr();
            Expect(")");
            return v;
        }
        if (at.k != TK::Ident) FailAt(at, "syntax error: unexpected " + Describe(at));
        if (at.s == "true" || at.s == "false") {
            ++p_;
            const uint32_t u = at.s == "true" ? 0xFFFFFFFFu : 0;
            return Imm(Base::Bool, 1, &u);
        }
        Type ty;
        size_t n = 0;
        if (TypeAt(0, ty, &n) && Is("(", n)) {
            p_ += n + 1;
            std::vector<Value> args = Args();
            return Construct(ty, args, at);
        }
        ++p_;
        if (Is("(")) {
            ++p_;
            return Call(at, Args());
        }
        return Lookup(at);
    }

    std::vector<Value> Args() {  // after '(' up to and including ')'
        std::vector<Value> args;
        if (Accept(")")) return args;
        do args.push_back(AssignExpr());
        while (Accept(","));
        Expect(")");
        return args;
    }

    Value Lookup(const Tok& at) {
        for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
            auto f = it->find(at.s);
            if (f != it->end()) return f->second;
        }
        auto st = staticValues_.find(at.s);
        if (st != staticValues_.end()) return st->second;
        for (size_t c = 0; c < cbuffers_.size(); ++c) {
            for (const CBVar& v : cbuffers_[c].vars) {
                if (v.name != at.s) continue;
                cbuffers_[c].used = true;
                Value r = CBValue(v.type, static_cast<int>(c), v.offset);
                if (v.count > 0) {
                    bool newReg;
                    r.arrayCount = v.count;
                    r.arrayStride = (ElemSize(v.type, newReg) + 15) / 16;
                }
                return r;
            }
        }
        for (size_t i = 0; i < resources_.size(); ++i) {
            if (resources_[i].name != at.s) continue;
            Value r;
            r.type = resources_[i].type;
            r.resource = static_cast<int>(i);
            return r;
        }
        FailAt(at, "undeclared identifier '" + at.s + "'", "X3004");
    }

    // A constant buffer value at a byte offset: a register and swizzle, consecutive registers for a matrix, members
    // for a struct.
    Value CBValue(const Type& ty, int c, int offset) {
        Value r;
        r.type = ty;
        r.file = kCB;
        r.cb = c;
        r.reg = cbuffers_[c].slot;
        r.cbReg = offset / 16;
        if (ty.base == Base::Struct) {
            const StructLayout lay = Layout(*ty.st);
            for (size_t k = 0; k < ty.st->fields.size(); ++k) r.members.push_back(CBValue(ty.st->fields[k].type, c, offset + lay.offsets[k]));
            return r;
        }
        const int first = (offset % 16) / 4;
        for (int k = 0; k < 4; ++k) r.sw[k] = static_cast<uint8_t>(std::min(first + k, 3));
        r.colMajor = ty.matrix && !ty.rowMajor;
        return r;
    }
    // The same value `regs` registers further on, and with a dynamic index (relTemp's relComp) added: members too.
    static void ShiftCB(Value& v, int regs, int relTemp, int relComp) {
        v.cbReg += regs;
        if (relTemp >= 0) {
            v.relTemp = relTemp;
            v.relComp = relComp;
        }
        for (Value& m : v.members) ShiftCB(m, regs, relTemp, relComp);
    }

    // float3(a, b), float2x2(...): every component of every argument in order.
    Value Construct(const Type& ty, const std::vector<Value>& args, const Tok& at) {
        if (!ty.Numeric()) FailAt(at, "cannot construct a " + TypeName(ty));
        if (args.size() == 1 && args[0].type.Numeric() && (args[0].type.Comps() == ty.Comps() || args[0].type.Comps() == 1) &&
            args[0].type.matrix == ty.matrix)
            return Convert(args[0], ty, at, true);
        std::vector<Value> comps;
        for (const Value& a : args) {
            RequireNumeric(a, at);
            if (a.type.matrix) {
                for (int i = 0; i < a.type.rows; ++i)
                    for (int j = 0; j < a.type.cols; ++j) comps.push_back(ConvertBase(Elem(a, i, j), ty.base));
            } else {
                for (int k = 0; k < a.type.Comps(); ++k) comps.push_back(Comp(a, k));
            }
        }
        if (static_cast<int>(comps.size()) != ty.Comps())
            FailAt(at, "wrong number of components for " + TypeName(ty) + ": " + std::to_string(comps.size()), "X3014");
        bool allImm = true;
        for (auto& c : comps) {
            c = ConvertBase(c, ty.base);
            allImm = allImm && c.file == kImm;
        }
        if (allImm) {
            Value r;
            r.type = ty;
            r.file = kImm;
            for (size_t k = 0; k < comps.size(); ++k) r.imm[k] = comps[k].imm[0];
            return r;
        }
        Value r = NewTemp(ty);
        if (ty.matrix) {
            for (int i = 0; i < ty.rows; ++i)
                for (int j = 0; j < ty.cols; ++j) MoveInto(Comp(Row(r, i), j), comps[i * ty.cols + j]);
            return r;
        }
        // One move per run of components that come from the same argument register.
        size_t k = 0;
        while (k < comps.size()) {
            size_t e = k + 1;
            while (e < comps.size() && comps[e].file == comps[k].file && comps[e].file != kImm && comps[e].reg == comps[k].reg &&
                   comps[e].cbReg == comps[k].cbReg && comps[e].relTemp == comps[k].relTemp && e - k < 4)
                ++e;
            Value dst = r;
            dst.type = Vec(ty.base, static_cast<int>(e - k));
            for (size_t j = k; j < e; ++j) dst.sw[j - k] = static_cast<uint8_t>(j);
            Value src = comps[k];
            src.type = Vec(ty.base, static_cast<int>(e - k));
            for (size_t j = k; j < e; ++j) src.sw[j - k] = comps[j].sw[0];
            MoveInto(dst, src);
            k = e;
        }
        return r;
    }

    // ---- intrinsics ----
    Value FloatArg(const Value& v, const Tok& at) {
        RequireNumeric(v, at);
        if (v.type.matrix) FailAt(at, "this intrinsic does not take a matrix in okay-winrun's HLSL compiler");
        return Convert(v, Vec(Base::Float, v.type.Comps()), at);
    }
    void Arity(const std::vector<Value>& a, size_t n, const Tok& at) {
        if (a.size() != n) FailAt(at, "'" + at.s + "': wrong number of arguments (" + std::to_string(a.size()) + ")", "X3013");
    }
    Value Dot(Value a, Value b, const Tok& at) {
        a = FloatArg(a, at);
        b = FloatArg(b, at);
        Unify(a, b, Base::Float, at);
        const int n = a.type.Comps();
        const Type st = Vec(Base::Float, 1);
        if (n == 1) return Op2(MUL, a, b, st);
        Value r = NewTemp(st);
        std::vector<uint32_t> o;
        PutDst(o, r, 1);
        const int m[4] = {0, 1, n > 2 ? 2 : -1, n > 3 ? 3 : -1};
        PutSrc(o, a, m);
        PutSrc(o, b, m);
        Emit(n == 2 ? DP2 : n == 3 ? DP3 : DP4, 0, o);
        return r;
    }
    Value Reduce(int op, const Value& b) {  // or / and over the components of a bool vector
        Value r = Comp(b, 0);
        for (int k = 1; k < b.type.Comps(); ++k) r = Op2(op, r, Comp(b, k), Vec(Base::Bool, 1));
        return r;
    }
    Value MulIntrinsic(Value a, Value b, const Tok& at) {
        RequireNumeric(a, at);
        RequireNumeric(b, at);
        if (a.type.Scalar() || b.type.Scalar()) return Arith("*", a, b, at);
        if (!a.type.matrix && !b.type.matrix) return Dot(a, b, at);
        const Base base = Promote(a.type.base, b.type.base);
        if (base != Base::Float) FailAt(at, "mul() on integers is not supported by okay-winrun's HLSL compiler yet");
        if (!a.type.matrix) {  // row vector times matrix: r_j = sum_i v_i M_ij
            const Type& mt = b.type;
            if (a.type.Comps() < mt.rows) FailAt(at, "mul(): the vector is shorter than the matrix's rows", "X3017");
            a = Convert(a, Vec(Base::Float, mt.rows), at, true);
            Value r = NewTemp(Vec(Base::Float, mt.cols));
            if (b.colMajor) {
                for (int j = 0; j < mt.cols; ++j) MoveInto(Comp(r, j), Dot(a, Col(b, j), at));
                return r;
            }
            Value acc = Op2(MUL, Comp(a, 0), Row(b, 0), r.type);
            for (int i = 1; i < mt.rows; ++i) acc = Op3(MAD, Comp(a, i), Row(b, i), acc, r.type);
            return acc;
        }
        if (!b.type.matrix) {  // matrix times column vector: r_i = sum_j M_ij v_j
            const Type& mt = a.type;
            if (b.type.Comps() < mt.cols) FailAt(at, "mul(): the vector is shorter than the matrix's columns", "X3017");
            b = Convert(b, Vec(Base::Float, mt.cols), at, true);
            const Type rt = Vec(Base::Float, mt.rows);
            if (!a.colMajor) {
                Value r = NewTemp(rt);
                for (int i = 0; i < mt.rows; ++i) MoveInto(Comp(r, i), Dot(Row(a, i), b, at));
                return r;
            }
            Value acc = Op2(MUL, Col(a, 0), Comp(b, 0), rt);
            for (int j = 1; j < mt.cols; ++j) acc = Op3(MAD, Col(a, j), Comp(b, j), acc, rt);
            return acc;
        }
        if (a.type.cols != b.type.rows) FailAt(at, "mul(): the matrices' sizes do not match", "X3017");
        Value r = NewTemp(Mat(Base::Float, a.type.rows, b.type.cols));
        const int mark = tempTop_;
        for (int i = 0; i < a.type.rows; ++i) {
            MoveInto(Row(r, i), MulIntrinsic(Row(a, i), b, at));
            tempTop_ = mark;
        }
        return r;
    }

    // acos / asin / atan / atan2: shader model 4 has no instruction for them, so polynomial approximations from
    // Abramowitz and Stegun, "Handbook of Mathematical Functions": 4.4.45, acos(x) = sqrt(1 - x)(a0 + a1 x + a2 x^2 +
    // a3 x^3) for 0 <= x <= 1 (error at most 6.7e-5), and 4.4.47, atan(x) = x(c1 + c3 x^2 + ... + c9 x^8) for |x| <= 1
    // (error at most 1e-5); the other ranges from the identities acos(-x) = pi - acos(x), asin = pi/2 - acos,
    // atan(x) = pi/2 - atan(1/x) for x > 1, and the quadrants of atan2.
    Value InverseTrig(const std::string& n, const std::vector<Value>& a, const Tok& at) {
        const float kPi = 3.14159265f, kHalfPi = 1.57079633f;
        if (n == "atan2") {
            Arity(a, 2, at);
        } else {
            Arity(a, 1, at);
        }
        Value x = FloatArg(a[0], at);
        Value y;
        if (n == "atan2") {
            y = x;  // atan2(y, x): the first argument is y
            x = FloatArg(a[1], at);
            Unify(y, x, Base::Float, at);
        }
        const Type ft = x.type;
        auto abs = [&](const Value& v) { return Op1(MOV, v, ft, kAbs); };
        auto horner = [&](const Value& t, std::initializer_list<float> coeffs) {  // highest power first
            auto it = coeffs.begin();
            Value acc = ImmFloat(*it++);
            for (; it != coeffs.end(); ++it) acc = Op3(MAD, acc, t, ImmFloat(*it), ft);
            return acc;
        };
        auto atanUnit = [&](const Value& t) {  // atan(t) for |t| <= 1
            Value t2 = Op2(MUL, t, t, ft);
            return Op2(MUL, t, horner(t2, {0.0208351f, -0.0851330f, 0.1801410f, -0.3302995f, 0.9998660f}), ft);
        };
        auto negLt = [&](const Value& v) { return Compare("<", v, ImmFloat(0.0f), at); };
        if (n == "acos" || n == "asin") {
            Value ax = abs(x);
            Value r = Op2(MUL, Op1(SQRT, Op2(ADD, ImmFloat(1.0f), ax, ft, kNoMod, kNeg), ft),
                          horner(ax, {-0.0187293f, 0.0742610f, -0.2121144f, 1.5707288f}), ft);
            Value c = Op3(MOVC, negLt(x), Op2(ADD, ImmFloat(kPi), r, ft, kNoMod, kNeg), r, ft);
            return n == "acos" ? c : Op2(ADD, ImmFloat(kHalfPi), c, ft, kNoMod, kNeg);
        }
        if (n == "atan") {
            Value ax = abs(x);
            Value big = Compare("<", ImmFloat(1.0f), ax, at);
            Value t = Op3(MOVC, big, Op2(DIV, ImmFloat(1.0f), ax, ft), ax, ft);
            Value p = atanUnit(t);
            Value r = Op3(MOVC, big, Op2(ADD, ImmFloat(kHalfPi), p, ft, kNoMod, kNeg), p, ft);
            return Op3(MOVC, negLt(x), Op1(MOV, r, ft, kNeg), r, ft);
        }
        // atan2(y, x): the angle of the smaller over the larger magnitude, then the octant and quadrant.
        Value ax = abs(x), ay = abs(y);
        Value mx = Op2(MAX, ax, ay, ft), mn = Op2(MIN, ax, ay, ft);
        Value t = Op2(DIV, mn, Op2(MAX, mx, ImmFloat(1e-30f), ft), ft);
        Value r = atanUnit(t);
        r = Op3(MOVC, Compare("<", ax, ay, at), Op2(ADD, ImmFloat(kHalfPi), r, ft, kNoMod, kNeg), r, ft);
        r = Op3(MOVC, negLt(x), Op2(ADD, ImmFloat(kPi), r, ft, kNoMod, kNeg), r, ft);
        return Op3(MOVC, negLt(y), Op1(MOV, r, ft, kNeg), r, ft);
    }

    Value Call(const Tok& at, std::vector<Value> a) {
        const std::string& n = at.s;
        const Type f1 = Vec(Base::Float, 1);
        auto ftype = [&](const Value& v) { return Vec(Base::Float, v.type.Comps()); };
        auto simple = [&](int op) {
            Arity(a, 1, at);
            Value x = FloatArg(a[0], at);
            return Op1(op, x, ftype(x));
        };
        if (n == "mul") { Arity(a, 2, at); return MulIntrinsic(a[0], a[1], at); }
        if (n == "dot") { Arity(a, 2, at); return Dot(a[0], a[1], at); }
        if (n == "sqrt") return simple(SQRT);
        if (n == "rsqrt") return simple(RSQ);
        if (n == "exp2") return simple(EXP);
        if (n == "log2") return simple(LOG);
        if (n == "frac") return simple(FRC);
        if (n == "floor") return simple(ROUND_NI);
        if (n == "ceil") return simple(ROUND_PI);
        if (n == "round") return simple(ROUND_NE);
        if (n == "trunc") return simple(ROUND_Z);
        if (n == "ddx" || n == "ddy" || n == "ddx_coarse" || n == "ddy_coarse" || n == "ddx_fine" || n == "ddy_fine") {
            if (!pixel_) FailAt(at, "'" + n + "' is only in pixel shaders", "X4532");
            return simple(n[2] == 'x' ? DERIV_RTX : DERIV_RTY);
        }
        if (n == "saturate") {
            Arity(a, 1, at);
            Value x = FloatArg(a[0], at);
            return Op1(MOV, x, ftype(x), kNoMod, kSaturate);
        }
        if (n == "abs") {
            Arity(a, 1, at);
            RequireNumeric(a[0], at);
            if (a[0].type.base == Base::Float) return Op1(MOV, a[0], a[0].type, kAbs);
            Value x = Convert(a[0], Vec(Base::Int, a[0].type.Comps()), at);
            return Op2(IMAX, x, Op1(INEG, x, x.type), x.type);
        }
        if (n == "min" || n == "max") {
            Arity(a, 2, at);
            Value x = a[0], y = a[1];
            const Base b = Promote(x.type.base, y.type.base);
            Unify(x, y, b, at);
            const bool mn = n == "min";
            return Op2(b == Base::Float ? (mn ? MIN : MAX) : b == Base::Uint ? (mn ? UMIN : UMAX) : (mn ? IMIN : IMAX), x, y, x.type);
        }
        if (n == "clamp") {
            Arity(a, 3, at);
            std::vector<Value> lo{a[0], a[1]};
            Tok mx = at;
            mx.s = "max";
            Tok mn = at;
            mn.s = "min";
            Value m = Call(mx, lo);
            return Call(mn, {m, a[2]});
        }
        if (n == "normalize") {
            Arity(a, 1, at);
            Value x = FloatArg(a[0], at);
            Value r = Op1(RSQ, Dot(x, x, at), f1);
            return Op2(MUL, x, r, x.type);
        }
        if (n == "length") {
            Arity(a, 1, at);
            Value x = FloatArg(a[0], at);
            return Op1(SQRT, Dot(x, x, at), f1);
        }
        if (n == "distance") {
            Arity(a, 2, at);
            Value d = Arith("-", FloatArg(a[0], at), FloatArg(a[1], at), at);
            return Op1(SQRT, Dot(d, d, at), f1);
        }
        if (n == "exp" || n == "log" || n == "log10") {
            Arity(a, 1, at);
            Value x = FloatArg(a[0], at);
            if (n == "exp") return Op1(EXP, Arith("*", x, ImmFloat(1.44269504f), at), x.type);
            return Arith("*", Op1(LOG, x, x.type), ImmFloat(n == "log" ? 0.693147181f : 0.301029996f), at);
        }
        if (n == "pow") {
            Arity(a, 2, at);
            Value x = a[0], y = a[1];
            Unify(x, y, Base::Float, at);
            return Op1(EXP, Arith("*", y, Op1(LOG, x, x.type), at), x.type);
        }
        if (n == "sin" || n == "cos" || n == "tan") {
            Arity(a, 1, at);
            Value x = FloatArg(a[0], at);
            auto sincos = [&](bool sin) {
                Value r = NewTemp(x.type);
                std::vector<uint32_t> o;
                int m[4];
                if (sin) { PutDst(o, r, Mask(x.type.Comps())); PutDst(o, kNull, 0, 0); }
                else { PutDst(o, kNull, 0, 0); PutDst(o, r, Mask(x.type.Comps())); }
                Broadcast(x, x.type.Comps(), m);
                PutSrc(o, x, m);
                Emit(SINCOS, 0, o);
                return r;
            };
            if (n == "tan") return Op2(DIV, sincos(true), sincos(false), x.type);
            return sincos(n == "sin");
        }
        if (n == "acos" || n == "asin" || n == "atan" || n == "atan2") return InverseTrig(n, a, at);
        if (n == "lerp") {
            Arity(a, 3, at);
            Value x = a[0], y = a[1], s = a[2];
            Unify(x, y, Base::Float, at);
            Value d = Arith("-", y, x, at);
            s = FloatArg(s, at);
            Value s2 = s;
            Unify(s2, d, Base::Float, at);
            return Op3(MAD, s2, d, x, d.type);
        }
        if (n == "mad") {
            Arity(a, 3, at);
            Value x = a[0], y = a[1], z = a[2];
            const Base b = Promote(Promote(x.type.base, y.type.base), z.type.base);
            Unify(x, y, b, at);
            Unify(x, z, b, at);
            Unify(y, z, b, at);
            return Op3(b == Base::Float ? MAD : b == Base::Uint ? UMAD : IMAD, x, y, z, x.type);
        }
        if (n == "step") {  // step(y, x) = x >= y ? 1 : 0
            Arity(a, 2, at);
            Value c = Compare(">=", a[1], a[0], at);
            return ConvertBase(c, Base::Float);
        }
        if (n == "smoothstep") {
            Arity(a, 3, at);
            Value lo = a[0], hi = a[1], x = a[2];
            Unify(lo, x, Base::Float, at);
            Unify(hi, x, Base::Float, at);
            Unify(lo, hi, Base::Float, at);
            Value t = Op1(MOV, Arith("/", Arith("-", x, lo, at), Arith("-", hi, lo, at), at), x.type, kNoMod, kSaturate);
            Value k = Op3(MAD, t, ImmFloat(-2.0f), ImmFloat(3.0f), t.type);
            return Op2(MUL, Op2(MUL, t, t, t.type), k, t.type);
        }
        if (n == "cross") {
            Arity(a, 2, at);
            Value x = Convert(a[0], Vec(Base::Float, 3), at), y = Convert(a[1], Vec(Base::Float, 3), at);
            auto sw = [](Value v, int i, int j, int k) {
                Value r = v;
                if (v.file == kImm) {
                    const uint32_t s[3] = {v.imm[i], v.imm[j], v.imm[k]};
                    for (int q = 0; q < 3; ++q) r.imm[q] = s[q];
                } else {
                    r.sw[0] = v.sw[i];
                    r.sw[1] = v.sw[j];
                    r.sw[2] = v.sw[k];
                }
                return r;
            };
            Value t = Op2(MUL, sw(x, 2, 0, 1), sw(y, 1, 2, 0), x.type);
            return Op3(MAD, sw(x, 1, 2, 0), sw(y, 2, 0, 1), t, x.type, kNeg);
        }
        if (n == "reflect") {  // i - 2 dot(n, i) n
            Arity(a, 2, at);
            Value i = FloatArg(a[0], at), nn = FloatArg(a[1], at);
            Value d = Arith("*", Dot(i, nn, at), ImmFloat(2.0f), at);
            return Arith("-", i, Arith("*", nn, d, at), at);
        }
        if (n == "any" || n == "all") {
            Arity(a, 1, at);
            return Reduce(n == "any" ? OR : AND, ToBool(a[0], at));
        }
        if (n == "clip") {
            Arity(a, 1, at);
            if (!pixel_) FailAt(at, "clip is only in pixel shaders", "X4532");
            Value x = FloatArg(a[0], at);
            Value c = Reduce(OR, Compare("<", x, ImmFloat(0.0f), at));
            EmitCond(DISCARD, c);
            Value none;
            none.type.base = Base::Void;
            return none;
        }
        if (n == "sign") {
            Arity(a, 1, at);
            RequireNumeric(a[0], at);
            Value lt = Compare("<", a[0], ImmInt(0), at), gt = Compare("<", ImmInt(0), a[0], at);
            lt.type.base = gt.type.base = Base::Int;
            return Arith("-", lt, gt, at);
        }
        if (n == "fmod") {
            Arity(a, 2, at);
            Value x = a[0], y = a[1];
            Unify(x, y, Base::Float, at);
            Value q = Op1(ROUND_Z, Op2(DIV, x, y, x.type), x.type);
            return Arith("-", x, Arith("*", q, y, at), at);
        }
        if (n == "radians" || n == "degrees") {
            Arity(a, 1, at);
            return Arith("*", FloatArg(a[0], at), ImmFloat(n == "radians" ? 0.0174532925f : 57.2957795f), at);
        }
        if (n == "asfloat" || n == "asint" || n == "asuint") {
            Arity(a, 1, at);
            RequireNumeric(a[0], at);
            Value r = a[0];
            r.assignable = false;
            r.type.base = n == "asfloat" ? Base::Float : n == "asint" ? Base::Int : Base::Uint;
            return r;
        }
        if (n == "transpose") {
            Arity(a, 1, at);
            if (!a[0].type.matrix) FailAt(at, "transpose needs a matrix");
            const Type& mt = a[0].type;
            Value r = NewTemp(Mat(mt.base, mt.cols, mt.rows));
            for (int i = 0; i < mt.cols; ++i) MoveInto(Row(r, i), Col(a[0], i));
            return r;
        }
        // Overloads (HLSL picks by argument types): the one whose parameters need the cheapest conversions.
        const Function* best = nullptr;
        int bestCost = 1 << 30;
        for (const auto& fn : functions_) {
            if (fn->name != n || fn->params.size() != a.size()) continue;
            int cost = 0;
            for (size_t i = 0; i < a.size() && cost < (1 << 30); ++i) cost += ConversionCost(a[i].type, fn->params[i].type);
            if (cost < bestCost) {
                bestCost = cost;
                best = fn.get();
            }
        }
        if (best) return Inline(*best, a, at);
        for (const auto& fn : functions_)
            if (fn->name == n) FailAt(at, "'" + n + "': no overload takes " + std::to_string(a.size()) + " arguments", "X3013");
        FailAt(at, "undeclared identifier '" + n + "'", "X3004");
    }

    // How far an argument is from a parameter type: 0 the same, then a different base type, a scalar spread to a
    // vector, a vector cut shorter; 1 << 30 when it cannot be converted.
    static int ConversionCost(const Type& from, const Type& to) {
        if (SameType(from, to)) return 0;
        if (from.base == Base::Struct || to.base == Base::Struct || !from.Numeric() || !to.Numeric()) return 1 << 30;
        if (from.matrix != to.matrix && !from.Scalar()) return 1 << 30;
        const int base = from.base == to.base ? 0 : 1;
        if (from.Comps() == to.Comps()) return 1 + base;
        if (from.Comps() == 1) return 4 + base;
        if (from.Comps() > to.Comps() && !from.matrix) return 16 + base;
        return 1 << 30;
    }

    // Texture methods (Microsoft's HLSL reference, "Texture objects": Sample, SampleLevel, SampleBias, SampleGrad,
    // SampleCmp, SampleCmpLevelZero, Load, GetDimensions) on every texture type, as the shader model 4 sample, sample_l,
    // sample_b, sample_d, sample_c, sample_c_lz, ld, ld2dms and resinfo instructions.
    Value Method(const Value& obj, const std::string& name, const Tok& at) {
        ++p_;  // '('
        std::vector<Value> a = Args();
        if (obj.type.base != Base::Texture) FailAt(at, "'" + name + "' is not a method of " + TypeName(obj.type), "X3018");
        const TexInfo& info = Info(obj.type.tex);
        const bool ms = obj.type.tex == TexKind::T2DMS;
        const std::string what = std::string(info.name) + "." + name;
        auto sampler = [&](const Value& s, bool cmp) {
            if (s.resource < 0 || s.type.base != (cmp ? Base::SamplerCmp : Base::Sampler))
                FailAt(at, std::string("'") + name + "' needs a " + (cmp ? "SamplerComparisonState" : "SamplerState"), "X3013");
            resources_[s.resource].used = true;
        };
        resources_[obj.resource].used = true;
        const Value tex = obj;
        auto texOp = [&](std::vector<uint32_t>& o, uint32_t swz) {
            o.push_back(2u | (1u << 2) | (swz << 4) | (kResource << 12) | ((Sm51() ? 2u : 1u) << 20));
            if (Sm51()) o.push_back(static_cast<uint32_t>(resources_[tex.resource].id));
            o.push_back(static_cast<uint32_t>(resources_[tex.resource].slot));
        };
        auto smpOp = [&](std::vector<uint32_t>& o, const Value& s) {
            o.push_back((kSampler << 12) | ((Sm51() ? 2u : 1u) << 20));
            if (Sm51()) o.push_back(static_cast<uint32_t>(resources_[s.resource].id));
            o.push_back(static_cast<uint32_t>(resources_[s.resource].slot));
        };
        const Base eb = obj.type.elem;
        const Type rt = Vec(eb, 4);  // the instructions write four components; the element type's are kept
        auto result = [&](const Value& r) {
            Value v = r;
            v.type = Vec(eb, obj.type.elemN);
            return v;
        };
        // A texel offset argument: a constant int (int2, int3) in -8..7 per spatial coordinate, put in the opcode's
        // extended token (sample controls: U at bits 9-12, V at 13-16, W at 17-20, four-bit two's complement).
        auto offsetBits = [&](const Value& o) -> uint32_t {
            if (obj.type.tex == TexKind::Cube || obj.type.tex == TexKind::CubeArray) FailAt(at, "cube textures take no texel offset", "X3013");
            Value c = Convert(o, Vec(Base::Int, info.spatial), at, true);
            if (c.file != kImm) FailAt(at, "a texel offset must be a constant", "X4532");
            uint32_t bits = 1u;  // the extended token's type: sample controls
            for (int k = 0; k < info.spatial; ++k) {
                const int32_t v = static_cast<int32_t>(c.imm[k]);
                if (v < -8 || v > 7) FailAt(at, "a texel offset must be in -8..7", "X4532");
                bits |= (static_cast<uint32_t>(v) & 0xFu) << (9 + 4 * k);
            }
            return bits;
        };
        auto emitWithOffset = [&](int op, uint32_t extra, std::vector<uint32_t>& o, const Value* off) {
            if (!off) { Emit(op, extra, o); return; }
            o.insert(o.begin(), offsetBits(*off));
            Emit(op, extra | 0x80000000u, o);
        };
        // The coordinate operand: the texture's coordinates in x, y, z, w order (the rest repeat the last one).
        auto coords = [&](const Value& c, std::vector<uint32_t>& o) {
            Value uv = Convert(c, Vec(Base::Float, info.coords), at, true);
            int m[4];
            for (int k = 0; k < 4; ++k) m[k] = std::min(k, info.coords - 1);
            PutSrc(o, uv, m);
        };
        auto scalar = [&](std::vector<uint32_t>& o, const Value& v) {
            const int s[4] = {0, -1, -1, -1};
            PutSrc(o, Convert(v, Vec(Base::Float, 1), at, true), s, kNoMod, true);
        };
        auto needFloat = [&]() {
            if (eb != Base::Float) FailAt(at, "'" + what + "' needs a float texture (an integer texture can only be read with Load)", "X4532");
            if (ms) FailAt(at, "a multisampled texture can only be read with Load", "X4532");
        };
        if (name == "Load") {
            // Load(int(n+1) location with the mip level last [, int sampleIndex for Texture2DMS] [, int offset]).
            if (obj.type.tex == TexKind::Cube || obj.type.tex == TexKind::CubeArray) FailAt(at, "'" + what + "' does not exist", "X3018");
            const size_t base = ms ? 2u : 1u;
            if (a.size() != base && a.size() != base + 1) FailAt(at, "'" + what + "': wrong number of arguments", "X3013");
            const int n = info.coords + (ms ? 0 : 1);  // coordinates (and the array slice), then the mip level
            Value loc = Convert(a[0], Vec(Base::Int, n), at, true);
            Value r = NewTemp(rt);
            std::vector<uint32_t> o;
            PutDst(o, r, 0xF);
            int m[4];
            if (ms) {
                for (int k = 0; k < 4; ++k) m[k] = std::min(k, n - 1);
            } else {  // the mip level goes in .w; the unused coordinates repeat it
                for (int k = 0; k < 3; ++k) m[k] = std::min(k, n - 1);
                m[3] = n - 1;
            }
            PutSrc(o, loc, m);
            texOp(o, 0xE4);
            if (ms) {
                const int s[4] = {0, -1, -1, -1};
                PutSrc(o, Convert(a[1], Vec(Base::Int, 1), at, true), s, kNoMod, true);
            }
            emitWithOffset(ms ? LD_MS : LD, 0, o, a.size() == base + 1 ? &a[base] : nullptr);
            return result(r);
        }
        if (name == "Sample" || name == "SampleLevel" || name == "SampleBias") {
            const bool level = name == "SampleLevel", bias = name == "SampleBias";
            const size_t n = level || bias ? 3u : 2u;
            if (a.size() != n && a.size() != n + 1) FailAt(at, "'" + what + "': wrong number of arguments", "X3013");
            if (!level && !pixel_) FailAt(at, name + " is only in pixel shaders; use SampleLevel", "X4532");
            needFloat();
            sampler(a[0], false);
            Value r = NewTemp(rt);
            std::vector<uint32_t> o;
            PutDst(o, r, 0xF);
            coords(a[1], o);
            texOp(o, 0xE4);
            smpOp(o, a[0]);
            if (n == 3) scalar(o, a[2]);
            emitWithOffset(level ? SAMPLE_L : bias ? SAMPLE_B : SAMPLE, 0, o, a.size() == n + 1 ? &a[n] : nullptr);
            return result(r);
        }
        if (name == "SampleGrad") {
            if (a.size() != 4 && a.size() != 5) FailAt(at, "'" + what + "': wrong number of arguments", "X3013");
            needFloat();
            sampler(a[0], false);
            Value r = NewTemp(rt);
            std::vector<uint32_t> o;
            PutDst(o, r, 0xF);
            coords(a[1], o);
            texOp(o, 0xE4);
            smpOp(o, a[0]);
            for (int g = 2; g < 4; ++g) {  // the derivatives of the spatial coordinates
                Value d = Convert(a[g], Vec(Base::Float, info.spatial), at, true);
                int m[4];
                for (int k = 0; k < 4; ++k) m[k] = std::min(k, info.spatial - 1);
                PutSrc(o, d, m);
            }
            emitWithOffset(SAMPLE_D, 0, o, a.size() == 5 ? &a[4] : nullptr);
            return result(r);
        }
        if (name == "SampleCmp" || name == "SampleCmpLevelZero") {
            const bool lz = name == "SampleCmpLevelZero";
            if (a.size() != 3 && a.size() != 4) FailAt(at, "'" + what + "': wrong number of arguments", "X3013");
            if (!lz && !pixel_) FailAt(at, "SampleCmp is only in pixel shaders; use SampleCmpLevelZero", "X4532");
            if (obj.type.tex == TexKind::T3D) FailAt(at, "'" + what + "' does not exist", "X3018");
            needFloat();
            sampler(a[0], true);
            Value r = NewTemp(Vec(Base::Float, 1));
            std::vector<uint32_t> o;
            PutDst(o, r, 1);
            coords(a[1], o);
            texOp(o, 0x00);  // t#.xxxx: the comparison result is one value
            smpOp(o, a[0]);
            scalar(o, a[2]);
            emitWithOffset(lz ? SAMPLE_C_LZ : SAMPLE_C, 0, o, a.size() == 4 ? &a[3] : nullptr);
            return r;
        }
        if (name == "GetDimensions") {
            // GetDimensions([uint mipLevel,] out width [, out height] [, out depth / elements] [, out numberOfLevels or
            // samples]): resinfo gives (width, height, depth or elements, levels); the outputs are uint or float.
            const int dims = info.spatial == 3 && obj.type.tex != TexKind::T3D ? 2 : info.spatial;  // cubes: width, height
            const int sizes = dims + (info.array ? 1 : 0);
            std::vector<Value> outs;
            Value mip = ImmInt(0, Base::Uint);
            bool levels = false;
            if (!ms && static_cast<int>(a.size()) == sizes + 2) {
                mip = a[0];
                outs.assign(a.begin() + 1, a.end());
                levels = true;
            } else if (static_cast<int>(a.size()) == sizes || (ms && static_cast<int>(a.size()) == sizes + 1)) {
                outs = a;
                levels = ms;
            } else {
                FailAt(at, "'" + what + "': wrong number of arguments", "X3013");
            }
            bool asUint = false, asFloat = false;
            for (const Value& v : outs) {
                if (!v.assignable || !v.type.Scalar()) FailAt(at, "'" + what + "': the outputs must be scalar variables", "X3025");
                (v.type.base == Base::Float ? asFloat : asUint) = true;
            }
            if (asUint && asFloat) FailAt(at, "'" + what + "': the outputs must all be uint or all be float", "X3013");
            const Base ob = asFloat ? Base::Float : Base::Uint;
            Value r = NewTemp(Vec(ob, 4));
            std::vector<uint32_t> o;
            PutDst(o, r, 0xF);
            const int s[4] = {0, -1, -1, -1};
            PutSrc(o, Convert(mip, Vec(Base::Uint, 1), at, true), s, kNoMod, true);
            texOp(o, 0xE4);
            if (ms) {
                // The sample count comes from sampleinfo; resinfo's .w (levels) is 1 for a multisampled texture.
                if (levels && major_ == 4 && minor_ == 0) FailAt(at, "the sample count of GetDimensions needs shader model 4.1 or later", "X4532");
                Emit(RESINFO, asFloat ? 0u : (2u << 11), o);
                Value cnt = NewTemp(Vec(ob, 1));
                std::vector<uint32_t> q;
                PutDst(q, cnt, 1);
                texOp(q, 0x00);
                Emit(SAMPLEINFO, asFloat ? 0u : (1u << 11), q);
                for (int k = 0; k < sizes; ++k) Assign(outs[k], Convert(Comp(r, k), outs[k].type, at, true), at);
                if (levels) Assign(outs[sizes], Convert(cnt, outs[sizes].type, at, true), at);
            } else {
                Emit(RESINFO, asFloat ? 0u : (2u << 11), o);
                for (int k = 0; k < sizes; ++k) Assign(outs[k], Convert(Comp(r, k), outs[k].type, at, true), at);
                if (levels) Assign(outs[sizes], Convert(Comp(r, 3), outs[sizes].type, at, true), at);
            }
            Value none;
            none.type.base = Base::Void;
            return none;
        }
        FailAt(at, "'" + what + "' is not supported by okay-winrun's HLSL compiler yet");
    }

    // ---- user functions: inlined ----
    bool NeedsReturnFlag(const Function& f) const {
        int depth = 0;
        for (size_t i = f.bodyBegin; i < f.bodyEnd; ++i) {
            const Tok& t = t_[i];
            if (t.k == TK::Punct && t.s == "{") ++depth;
            if (t.k == TK::Punct && t.s == "}") --depth;
            if (t.k == TK::Ident && t.s == "return") {
                const Tok& prev = t_[i - 1];
                const bool top = depth == 1 && prev.k == TK::Punct && (prev.s == ";" || prev.s == "{" || prev.s == "}");
                if (!top) return true;
            }
        }
        return false;
    }

    Value Inline(const Function& f, const std::vector<Value>& args, const Tok& at) {
        if (++inlineDepth_ > 64) FailAt(at, "'" + f.name + "': recursion is not allowed in HLSL", "X3500");
        FnCtx ctx;
        ctx.fn = &f;
        std::map<std::string, Value> scope;
        std::vector<std::pair<Value, Value>> copyOut;
        for (size_t i = 0; i < f.params.size(); ++i) {
            const Param& prm = f.params[i];
            Value s = Storage(prm.type, true);
            if (prm.mode != 1) Assign(s, Convert(args[i], prm.type, at), at);
            if (prm.mode != 0) {
                if (!args[i].assignable) FailAt(at, "'" + f.name + "': argument " + std::to_string(i + 1) + " must be a variable (out)", "X3025");
                copyOut.push_back({args[i], s});
            }
            scope[prm.name] = s;
        }
        if (f.ret.base != Base::Void) ctx.ret = Storage(f.ret, true);
        if (NeedsReturnFlag(f)) {
            ctx.flag = AllocTemp();
            Value fl;
            fl.type = Vec(Base::Int, 1);
            fl.reg = ctx.flag;
            MoveInto(fl, ImmInt(0));
        }
        FnCtx* saved = fn_;
        std::vector<std::map<std::string, Value>> savedScopes;
        savedScopes.swap(scopes_);
        scopes_.push_back(scope);
        fn_ = &ctx;
        const size_t savedPos = p_;
        p_ = f.bodyBegin;
        Block();
        p_ = savedPos;
        fn_ = saved;
        scopes_.swap(savedScopes);
        for (auto& c : copyOut) Assign(c.first, Convert(c.second, c.first.type, at), at);
        --inlineDepth_;
        Value r = ctx.ret;
        if (f.ret.base == Base::Void) r.type.base = Base::Void;
        r.assignable = false;
        for (auto& m : r.members) m.assignable = false;
        return r;
    }

    // ---- statements ----
    void Block() {
        Expect("{");
        scopes_.emplace_back();
        ++fn_->nest;
        int guards = 0, guardedSerial = fn_->returnSerial;
        while (!Is("}")) {
            if (Peek().k == TK::End) FailAt(Peek(), "unexpected end of file, expected '}'");
            if (fn_->done) {  // after a return at the body's top level: nothing more runs
                while (!Is("}")) SkipStatement();
                break;
            }
            Statement();
            // An early return in that statement: what follows in this block runs only while the flag is clear.
            if (fn_->flag >= 0 && fn_->returnSerial != guardedSerial && !Is("}") && !fn_->done) {
                EmitCondZ(IF, FlagValue());
                ++guards;
                guardedSerial = fn_->returnSerial;
            }
        }
        Expect("}");
        for (int g = 0; g < guards; ++g) Emit(ENDIF, 0, {});
        --fn_->nest;
        scopes_.pop_back();
    }
    Value FlagValue() const {
        Value fl;
        fl.type = Vec(Base::Int, 1);
        fl.reg = fn_->flag;
        return fl;
    }
    void SkipStatement() {
        if (Is("{")) { SkipGroup(); return; }
        if (IsWord("if")) {
            ++p_;
            SkipGroup();
            SkipStatement();
            if (AcceptWord("else")) SkipStatement();
            return;
        }
        if (IsWord("for") || IsWord("while")) {
            ++p_;
            SkipGroup();
            SkipStatement();
            return;
        }
        if (AcceptWord("do")) {
            SkipStatement();
            AcceptWord("while");
            SkipGroup();
            Expect(";");
            return;
        }
        int depth = 0;
        while (Peek().k != TK::End && !(depth == 0 && Is(";"))) {
            if (Is("(") || Is("[") || Is("{")) ++depth;
            if (Is(")") || Is("]") || Is("}")) --depth;
            ++p_;
        }
        Expect(";");
    }
    // A sub-statement of if / for / while: one more nesting level.
    void SubStatement() {
        ++fn_->nest;
        Statement();
        --fn_->nest;
    }

    void Statement() {
        const int mark = tempTop_;
        const Tok at = Peek();
        Nest nest(*this, at);
        fn_->ended = false;
        if (Is("{")) { Block(); return; }
        if (Accept(";")) return;
        if (Is("[")) { SkipGroup(); Statement(); return; }  // [unroll], [loop], [branch], [flatten]
        if (AcceptWord("if")) {
            Expect("(");
            Value c = ToBoolScalar(Expr(), at);
            Expect(")");
            EmitCond(IF, c);
            tempTop_ = mark;
            SubStatement();
            if (AcceptWord("else")) {
                Emit(ELSE, 0, {});
                SubStatement();
            }
            Emit(ENDIF, 0, {});
            fn_->ended = false;
            tempTop_ = mark;
            return;
        }
        if (AcceptWord("for")) {
            Expect("(");
            scopes_.emplace_back();
            if (!Accept(";")) {
                Type ty;
                if (TypeAt(0, ty) || IsWord("const")) Declaration();
                else { Expr(); Expect(";"); }
            }
            const int loopMark = tempTop_;
            const size_t condBegin = p_;
            int depth = 0;
            while (!(depth == 0 && Is(";"))) {
                if (Peek().k == TK::End) FailAt(Peek(), "unexpected end of file in for");
                if (Is("(")) ++depth;
                if (Is(")")) --depth;
                ++p_;
            }
            const size_t condEnd = p_;
            ++p_;
            const size_t stepBegin = p_;
            depth = 0;
            while (!(depth == 0 && Is(")"))) {
                if (Peek().k == TK::End) FailAt(Peek(), "unexpected end of file in for");
                if (Is("(")) ++depth;
                if (Is(")")) --depth;
                ++p_;
            }
            const size_t stepEnd = p_;
            ++p_;
            Emit(LOOP, 0, {});
            if (condEnd > condBegin) {
                const size_t bodyPos = p_;
                p_ = condBegin;
                Value c = ToBoolScalar(Expr(), at);
                p_ = bodyPos;
                EmitCondZ(BREAKC, c);
                tempTop_ = loopMark;
            }
            ++fn_->loops;
            fn_->continueCode.push_back({stepBegin, stepEnd});
            SubStatement();
            fn_->continueCode.pop_back();
            --fn_->loops;
            CompileRange(stepBegin, stepEnd);
            tempTop_ = loopMark;
            Emit(ENDLOOP, 0, {});
            AfterLoop();
            scopes_.pop_back();
            tempTop_ = mark;
            return;
        }
        if (AcceptWord("while")) {
            Expect("(");
            const size_t condBegin = p_;
            Emit(LOOP, 0, {});
            Value c = ToBoolScalar(Expr(), at);
            Expect(")");
            EmitCondZ(BREAKC, c);
            tempTop_ = mark;
            ++fn_->loops;
            fn_->continueCode.push_back({0, 0});
            (void)condBegin;
            SubStatement();
            fn_->continueCode.pop_back();
            --fn_->loops;
            Emit(ENDLOOP, 0, {});
            AfterLoop();
            tempTop_ = mark;
            return;
        }
        if (AcceptWord("do")) {
            // do { body } while (cond); `continue` would skip the test, so it is not allowed here.
            Emit(LOOP, 0, {});
            ++fn_->loops;
            fn_->continueCode.push_back({SIZE_MAX, SIZE_MAX});
            SubStatement();
            fn_->continueCode.pop_back();
            --fn_->loops;
            if (!AcceptWord("while")) FailAt(Peek(), "expected 'while'");
            Expect("(");
            Value c = ToBoolScalar(Expr(), at);
            Expect(")");
            Expect(";");
            EmitCondZ(BREAKC, c);
            Emit(ENDLOOP, 0, {});
            AfterLoop();
            tempTop_ = mark;
            return;
        }
        if (AcceptWord("break")) {
            if (fn_->loops == 0 && fn_->switches == 0) FailAt(at, "break must be inside a loop or a switch", "X3518");
            Expect(";");
            Emit(BREAK, 0, {});
            fn_->ended = true;
            return;
        }
        if (AcceptWord("continue")) {
            if (fn_->loops == 0) FailAt(at, "continue must be inside a loop", "X3519");
            if (!fn_->switchLoops.empty() && fn_->switchLoops.back() == fn_->loops)
                FailAt(at, "continue cannot be used in a switch", "X3708");
            Expect(";");
            const auto range = fn_->continueCode.back();
            if (range.first == SIZE_MAX) FailAt(at, "continue in a do-while loop is not supported by okay-winrun's HLSL compiler yet");
            CompileRange(range.first, range.second);
            tempTop_ = mark;
            Emit(CONTINUE, 0, {});
            fn_->ended = true;
            return;
        }
        if (AcceptWord("return")) {
            Value v;
            if (!Is(";")) v = Expr();
            Expect(";");
            if (fn_->fn->ret.base != Base::Void) {
                if (v.type.base == Base::Void) FailAt(at, "'" + fn_->fn->name + "': function must return a value", "X3080");
                Assign(fn_->ret, Convert(v, fn_->fn->ret, at), at);
            }
            if (fn_->nest == 1 && fn_->loops == 0) {
                fn_->done = true;
            } else {
                if (fn_->flag < 0) FailAt(at, "internal: early return without a flag");
                Value fl = FlagValue();
                MoveInto(fl, ImmInt(-1));
                fn_->mayReturned = true;
                ++fn_->returnSerial;
                if (fn_->loops > 0 || fn_->switches > 0) Emit(BREAK, 0, {});
            }
            fn_->ended = true;
            tempTop_ = mark;
            return;
        }
        if (AcceptWord("discard")) {
            if (!pixel_) FailAt(at, "discard is only in pixel shaders", "X4532");
            Expect(";");
            EmitCond(DISCARD, ImmInt(-1));
            return;
        }
        if (AcceptWord("switch")) {
            Switch(at);
            tempTop_ = mark;
            return;
        }
        Type ty;
        size_t n = 0;
        if (IsWord("const") || IsWord("static") || IsWord("row_major") || IsWord("column_major") ||
            (TypeAt(0, ty, &n) && Peek(n).k == TK::Ident)) {
            Declaration();
            return;
        }
        Expr();
        Expect(";");
        tempTop_ = mark;
    }

    void AfterLoop() {
        fn_->ended = false;
        // A return inside the loop (or switch) broke out of it; an enclosing loop or switch of the same function must
        // stop too.
        if (fn_->flag >= 0 && fn_->mayReturned && (fn_->loops > 0 || fn_->switches > 0)) EmitCond(BREAKC, FlagValue());
    }

    // switch (int or uint) { case N: ... default: ... } as shader model 4's switch / case / default / endswitch.
    // Labels with nothing between them share their statements; a case with statements must end with break (or
    // return, continue, discard), as Microsoft's compiler requires, except the last one.
    void Switch(const Tok& at) {
        Expect("(");
        Value sel = Expr();
        Expect(")");
        RequireNumeric(sel, at);
        if (!sel.type.Scalar() || sel.type.base == Base::Float || sel.type.base == Base::Bool) {
            if (sel.type.Scalar() && sel.type.base != Base::Float) sel = ConvertBase(sel, Base::Int);
            else FailAt(at, "switch needs an int or uint scalar", "X3019");
        }
        EmitCondZ(SWITCH, sel);
        Expect("{");
        ++fn_->switches;
        fn_->switchLoops.push_back(fn_->loops);
        ++fn_->nest;
        scopes_.emplace_back();
        std::set<uint32_t> seen;
        bool sawDefault = false, labels = false, open = false;
        int guards = 0, guardedSerial = fn_->returnSerial;
        auto closeGuards = [&]() {
            for (; guards > 0; --guards) Emit(ENDIF, 0, {});
            guardedSerial = fn_->returnSerial;
        };
        while (!Is("}")) {
            if (Peek().k == TK::End) FailAt(Peek(), "unexpected end of file, expected '}'");
            const Tok lt = Peek();
            if (AcceptWord("case") || AcceptWord("default")) {
                if (open && !fn_->ended) FailAt(lt, "a case with statements must end with break or return (no falling through)", "X3533");
                closeGuards();
                if (lt.s == "case") {
                    Value v = Ternary();
                    if (v.file != kImm || !v.type.Scalar() || v.type.base == Base::Float) FailAt(lt, "a case label must be a constant integer", "X3020");
                    if (!seen.insert(v.imm[0]).second) FailAt(lt, "duplicate case " + std::to_string(static_cast<int32_t>(v.imm[0])), "X3534");
                    std::vector<uint32_t> o = {0x00004001u, v.imm[0]};  // l(N)
                    Emit(CASE, 0, o);
                } else {
                    if (sawDefault) FailAt(lt, "two default labels", "X3534");
                    sawDefault = true;
                    Emit(DEFAULT, 0, {});
                }
                Expect(":");
                labels = true;
                open = false;
                fn_->ended = false;
                continue;
            }
            if (!labels) FailAt(lt, "a statement in a switch must come after a case or default label", "X3000");
            fn_->ended = false;
            SubStatement();
            open = true;
            // An early return in that statement: the rest of this case runs only while the flag is clear.
            if (fn_->flag >= 0 && fn_->returnSerial != guardedSerial && !fn_->ended && !Is("}") && !IsWord("case") && !IsWord("default")) {
                EmitCondZ(IF, FlagValue());
                ++guards;
                guardedSerial = fn_->returnSerial;
            }
        }
        Expect("}");
        closeGuards();
        if (open && !fn_->ended) Emit(BREAK, 0, {});  // the last case may end without break
        Emit(ENDSWITCH, 0, {});
        scopes_.pop_back();
        --fn_->nest;
        --fn_->switches;
        fn_->switchLoops.pop_back();
        AfterLoop();
        fn_->ended = false;
    }

    void CompileRange(size_t b, size_t e) {
        if (e <= b) return;
        const size_t saved = p_;
        p_ = b;
        Expr();
        if (p_ != e) FailAt(Peek(), "syntax error: unexpected " + Describe(Peek()));
        p_ = saved;
    }

    void Declaration() {
        Modifiers m = ParseModifiers();
        if (m.isStatic) FailAt(Peek(), "static local variables are not supported by okay-winrun's HLSL compiler yet");
        Type ty = ParseType();
        do {
            const Tok nameTok = Peek();
            const std::string name = ExpectIdent();
            const int count = ArraySize(true);
            Value s;
            if (Accept("=")) {
                if (Is("{")) {
                    s = InitList(ty, count, nameTok);
                } else {
                    if (count != 0) FailAt(Peek(), "an array is initialized with a list in braces", "X3017");
                    s = Storage(ty, true);
                    const int mark = tempTop_;
                    Value v = AssignExpr();
                    Assign(s, Convert(v, ty, nameTok), nameTok);
                    tempTop_ = mark;
                }
            } else {
                if (count < 0) FailAt(nameTok, "an array without a size needs an initializer list", "X3074");
                s = count > 0 ? ArrayStorage(ty, count, nameTok) : Storage(ty, true);
            }
            if (m.isConst) s = Constant(s);
            scopes_.back()[name] = s;
        } while (Accept(","));
        Expect(";");
    }

    // ---- the entry point ----
    struct Leaf {
        Value storage;
        std::string semantic;
        int interp;
        int line, col;
    };
    // Every scalar / vector part of a parameter or return value, with its semantic.
    void Leaves(const Value& v, const Type& ty, const std::string& semantic, int interp, int line, int col, std::vector<Leaf>& out) {
        if (ty.base == Base::Struct) {
            if (!semantic.empty()) Fail(line, col, "a semantic on a struct is not supported by okay-winrun's HLSL compiler");
            for (size_t i = 0; i < ty.st->fields.size(); ++i) {
                const Field& f = ty.st->fields[i];
                Leaves(v.members[i], f.type, f.semantic, f.interp ? f.interp : interp, f.line, f.col, out);
            }
            return;
        }
        if (!ty.Numeric() || ty.matrix) Fail(line, col, "a " + TypeName(ty) + " cannot be a shader input or output in okay-winrun's HLSL compiler");
        if (semantic.empty()) Fail(line, col, "missing semantic", "X4502");
        out.push_back({v, semantic, interp, line, col});
    }
    static void SemanticNameAndIndex(const std::string& s, std::string& name, int& index) {
        size_t cut = s.size();
        while (cut > 0 && std::isdigit(static_cast<unsigned char>(s[cut - 1]))) --cut;
        name = s.substr(0, cut);
        index = cut < s.size() ? std::atoi(s.c_str() + cut) : 0;
    }
    static int CompType(Base b) { return b == Base::Float ? 3 : b == Base::Int ? 2 : 1; }

    void CompileEntry(const Function& f) {
        FnCtx ctx;
        ctx.fn = &f;
        fn_ = &ctx;
        scopes_.emplace_back();
        // Static globals: storage now, initialisers in declaration order.
        for (const StaticVar& s : statics_) {
            Tok at;
            at.line = s.line;
            at.col = s.col;
            if (s.initEnd > s.initBegin && (s.count != 0 || t_[s.initBegin].s == "{")) {
                const size_t saved = p_;
                p_ = s.initBegin;
                if (!Is("{")) FailAt(Peek(), "an array is initialized with a list in braces", "X3017");
                Value v = InitList(s.type, s.count, at);
                if (p_ != s.initEnd) FailAt(Peek(), "syntax error: unexpected " + Describe(Peek()));
                p_ = saved;
                staticValues_[s.name] = s.isConst ? Constant(v) : v;
            } else if (s.count > 0) {
                staticValues_[s.name] = ArrayStorage(s.type, s.count, at);
            } else if (s.initEnd > s.initBegin) {
                const size_t saved = p_;
                p_ = s.initBegin;
                Value v = Convert(AssignExpr(), s.type, at);
                if (p_ != s.initEnd) FailAt(Peek(), "syntax error: unexpected " + Describe(Peek()));
                p_ = saved;
                if (s.isConst && v.file == kImm) {
                    staticValues_[s.name] = v;
                    continue;
                }
                Value st = Storage(s.type, true);
                Assign(st, v, at);
                staticValues_[s.name] = st;
            } else {
                staticValues_[s.name] = Storage(s.type, true);
            }
        }
        // Inputs.
        std::vector<Leaf> ins, outs;
        std::vector<Value> paramStorage;
        for (const Param& prm : f.params) {
            if (prm.mode == 2) Fail(prm.line, prm.col, "inout parameters of an entry point are not supported by okay-winrun's HLSL compiler");
            Value s = Storage(prm.type, true);
            paramStorage.push_back(s);
            scopes_.back()[prm.name] = s;
            Leaves(s, prm.type, prm.semantic, prm.interp, prm.line, prm.col, prm.mode == 0 ? ins : outs);
        }
        int reg = 0;
        for (const Leaf& l : ins) {
            std::string name;
            int index;
            SemanticNameAndIndex(l.semantic, name, index);
            const std::string up = okay::str::UpperAscii(name);
            const int n = l.storage.type.Comps();
            SigElem e;
            e.name = name;
            e.index = index;
            e.reg = reg;
            e.compType = CompType(l.storage.type.base);
            e.mask = static_cast<uint8_t>(Mask(n));
            e.rw = e.mask;
            Value src;
            src.type = l.storage.type;
            src.file = kInput;
            src.reg = reg;
            std::vector<uint32_t> d;
            if (up == "SV_VERTEXID" || up == "SV_INSTANCEID" || up == "SV_ISFRONTFACE" || up == "SV_PRIMITIVEID") {
                if (n != 1) Fail(l.line, l.col, l.semantic + " must be a scalar");
                const bool vs = up == "SV_VERTEXID" || up == "SV_INSTANCEID";
                if (vs == pixel_ && up != "SV_PRIMITIVEID") Fail(l.line, l.col, "'" + l.semantic + "' is not an input of this shader stage", "X4502");
                e.sv = up == "SV_VERTEXID" ? 6 : up == "SV_INSTANCEID" ? 8 : up == "SV_ISFRONTFACE" ? 9 : 7;
                e.compType = 1;
                PutDst(d, kInput, reg, 1);
                d.push_back(static_cast<uint32_t>(e.sv));
                inputDcl_.push_back((pixel_ ? static_cast<uint32_t>(DCL_INPUT_PS_SGV) | (1u << 11) : static_cast<uint32_t>(DCL_INPUT_SGV)) | (static_cast<uint32_t>(d.size() + 1) << 24));
            } else if (up == "SV_POSITION") {
                if (!pixel_) Fail(l.line, l.col, "SV_Position is not a vertex shader input (use POSITION)", "X4502");
                e.sv = 1;
                PutDst(d, kInput, reg, e.mask);
                d.push_back(1);
                inputDcl_.push_back(DCL_INPUT_PS_SIV | (4u << 11) | (static_cast<uint32_t>(d.size() + 1) << 24));
            } else if (up.compare(0, 3, "SV_") == 0) {
                Fail(l.line, l.col, "system value '" + l.semantic + "' is not supported by okay-winrun's HLSL compiler yet", "X4502");
            } else {
                PutDst(d, kInput, reg, e.mask);
                if (pixel_) {
                    int interp = l.interp ? l.interp : 2;
                    if (l.storage.type.base != Base::Float) interp = 1;  // integers are never interpolated
                    inputDcl_.push_back(DCL_INPUT_PS | (static_cast<uint32_t>(interp) << 11) | (static_cast<uint32_t>(d.size() + 1) << 24));
                } else {
                    inputDcl_.push_back(DCL_INPUT | (static_cast<uint32_t>(d.size() + 1) << 24));
                }
            }
            inputDcl_.insert(inputDcl_.end(), d.begin(), d.end());
            isgn_.push_back(e);
            MoveInto(l.storage, src);
            ++reg;
        }
        if (f.ret.base != Base::Void) {
            ctx.ret = Storage(f.ret, true);
            Leaves(ctx.ret, f.ret, f.retSemantic, 0, f.line, f.col, outs);
        }
        if (NeedsReturnFlag(f)) {
            ctx.flag = AllocTemp();
            MoveInto(FlagValue(), ImmInt(0));
        }
        p_ = f.bodyBegin;
        Block();
        // Outputs.
        reg = 0;
        std::set<int> targets;
        for (const Leaf& l : outs) {
            std::string name;
            int index;
            SemanticNameAndIndex(l.semantic, name, index);
            const std::string up = okay::str::UpperAscii(name);
            const int n = l.storage.type.Comps();
            SigElem e;
            e.name = name;
            e.index = index;
            e.compType = CompType(l.storage.type.base);
            e.mask = static_cast<uint8_t>(Mask(n));
            Value dst;
            dst.type = l.storage.type;
            dst.file = kOutput;
            std::vector<uint32_t> d;
            if (pixel_) {
                if (up == "SV_TARGET" || up == "COLOR") {
                    if (!targets.insert(index).second) Fail(l.line, l.col, "two outputs use " + l.semantic, "X4507");
                    e.reg = index;
                    dst.reg = index;
                    PutDst(d, kOutput, index, e.mask);
                    outputDcl_.push_back(DCL_OUTPUT | (static_cast<uint32_t>(d.size() + 1) << 24));
                } else if (up == "SV_DEPTH" || up == "DEPTH") {
                    if (n != 1) Fail(l.line, l.col, "SV_Depth must be a float");
                    e.reg = -1;
                    e.mask = 1;
                    e.rw = 0x0E;
                    dst.file = kDepth;
                    PutDst(d, kDepth, 0, 1);
                    outputDcl_.push_back(DCL_OUTPUT | (static_cast<uint32_t>(d.size() + 1) << 24));
                } else {
                    Fail(l.line, l.col, "'" + l.semantic + "' is not a pixel shader output (use SV_Target or SV_Depth)", "X4502");
                }
            } else {
                e.reg = reg;
                dst.reg = reg;
                PutDst(d, kOutput, reg, e.mask);
                if (up == "SV_POSITION") {
                    if (n != 4) Fail(l.line, l.col, "SV_Position must be a float4");
                    e.sv = 1;
                    d.push_back(1);
                    outputDcl_.push_back(DCL_OUTPUT_SIV | (static_cast<uint32_t>(d.size() + 1) << 24));
                } else if (up.compare(0, 3, "SV_") == 0) {
                    Fail(l.line, l.col, "system value '" + l.semantic + "' is not supported by okay-winrun's HLSL compiler yet", "X4502");
                } else {
                    outputDcl_.push_back(DCL_OUTPUT | (static_cast<uint32_t>(d.size() + 1) << 24));
                }
                ++reg;
            }
            outputDcl_.insert(outputDcl_.end(), d.begin(), d.end());
            osgn_.push_back(e);
            MoveInto(dst, l.storage);
        }
        Emit(RET, 0, {});
    }

    // ---- the container ----
    static void Put32(std::vector<uint8_t>& b, uint32_t v) {
        for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i)));
    }
    static void Set32(std::vector<uint8_t>& b, size_t at, uint32_t v) {
        for (int i = 0; i < 4; ++i) b[at + i] = static_cast<uint8_t>(v >> (8 * i));
    }
    static void PutStr(std::vector<uint8_t>& b, const std::string& s) {
        b.insert(b.end(), s.begin(), s.end());
        b.push_back(0);
    }
    static void Pad4(std::vector<uint8_t>& b) {
        while (b.size() % 4) b.push_back(0xAB);
    }

    std::vector<uint8_t> Signature(const std::vector<SigElem>& els) {
        std::vector<uint8_t> b;
        Put32(b, static_cast<uint32_t>(els.size()));
        Put32(b, 8);
        size_t strings = 8 + 24 * els.size();
        std::vector<uint8_t> str;
        for (const SigElem& e : els) {
            Put32(b, static_cast<uint32_t>(strings + str.size()));
            PutStr(str, e.name);
            Put32(b, static_cast<uint32_t>(e.index));
            Put32(b, static_cast<uint32_t>(e.sv));
            Put32(b, static_cast<uint32_t>(e.compType));
            Put32(b, static_cast<uint32_t>(e.reg));
            b.push_back(e.mask);
            b.push_back(e.rw);
            b.push_back(0);
            b.push_back(0);
        }
        b.insert(b.end(), str.begin(), str.end());
        Pad4(b);
        return b;
    }

    // A variable's type in the reflection data (D3D11_SHADER_TYPE_DESC): class, type, rows, columns, elements,
    // members and the member table; shader model 5 adds four words and the type's name. Returns where it was put.
    size_t TypeDesc(std::vector<uint8_t>& b, const Type& ty, int count) {
        const bool sm5 = major_ == 5;
        std::vector<std::pair<std::string, size_t>> members;  // name, type position
        std::vector<int> offsets;
        if (ty.base == Base::Struct) {
            const StructLayout lay = Layout(*ty.st);
            for (size_t k = 0; k < ty.st->fields.size(); ++k) {
                members.push_back({ty.st->fields[k].name, TypeDesc(b, ty.st->fields[k].type, 0)});
                offsets.push_back(lay.offsets[k]);
            }
        }
        size_t memberAt = 0;
        if (!members.empty()) {
            std::vector<size_t> nameAt;
            for (auto& m : members) {
                nameAt.push_back(b.size());
                PutStr(b, m.first);
            }
            Pad4(b);
            memberAt = b.size();
            for (size_t k = 0; k < members.size(); ++k) {
                Put32(b, static_cast<uint32_t>(nameAt[k]));
                Put32(b, static_cast<uint32_t>(members[k].second));
                Put32(b, static_cast<uint32_t>(offsets[k]));
            }
        }
        size_t nameAt = 0;
        if (sm5) {
            nameAt = b.size();
            PutStr(b, TypeName(ty));
            Pad4(b);
        }
        const size_t at = b.size();
        uint16_t cls, svt, rows = static_cast<uint16_t>(ty.rows), cols = static_cast<uint16_t>(ty.cols);
        if (ty.base == Base::Struct) {
            cls = 5;  // D3D_SVC_STRUCT
            svt = 0;
            rows = 1;
            cols = static_cast<uint16_t>(Components(ty));
        } else {
            cls = ty.matrix ? (ty.rowMajor ? 2 : 3) : ty.cols > 1 ? 1 : 0;
            svt = ty.base == Base::Float ? 3 : ty.base == Base::Int ? 2 : ty.base == Base::Uint ? 19 : 1;
        }
        const uint16_t vals[6] = {cls, svt, rows, cols, static_cast<uint16_t>(count), static_cast<uint16_t>(members.size())};
        for (uint16_t x : vals) {
            b.push_back(static_cast<uint8_t>(x));
            b.push_back(static_cast<uint8_t>(x >> 8));
        }
        Put32(b, static_cast<uint32_t>(memberAt));
        if (sm5) {
            for (int k = 0; k < 4; ++k) Put32(b, 0);
            Put32(b, static_cast<uint32_t>(nameAt));
        }
        return at;
    }
    static int Components(const Type& ty) {
        if (ty.base != Base::Struct) return ty.Comps();
        int n = 0;
        for (const Field& f : ty.st->fields) n += Components(f.type);
        return n;
    }
    static int ReturnType(Base b) { return b == Base::Float ? 5 : b == Base::Int ? 3 : 4; }  // D3D_RESOURCE_RETURN_TYPE
    std::vector<const Resource*> UsedResources(bool textures) const {
        std::vector<const Resource*> out;
        for (const Resource& r : resources_)
            if (r.used && (r.kind == Base::Texture) == textures) out.push_back(&r);
        std::sort(out.begin(), out.end(), [](const Resource* a, const Resource* b) { return a->id < b->id; });
        return out;
    }
    std::vector<const CBuffer*> UsedCBuffers() const {
        std::vector<const CBuffer*> cbs;
        for (const CBuffer& c : cbuffers_)
            if (c.used) cbs.push_back(&c);
        std::sort(cbs.begin(), cbs.end(), [](const CBuffer* a, const CBuffer* b) { return a->id < b->id; });
        return cbs;
    }

    std::vector<uint8_t> Rdef(int major, int minor) {
        // Bindings: samplers, then textures, then constant buffers (each by register).
        struct Bind { std::string name; int type, ret, dim, samples, slot, flags, space, id; };
        std::vector<Bind> binds;
        for (const Resource* r : UsedResources(false))
            binds.push_back({r->name, 3, 0, 0, 0, r->slot, r->kind == Base::SamplerCmp ? 2 : 0, r->space, r->id});
        for (const Resource* r : UsedResources(true)) {
            const Type& t = r->type;
            const int samples = t.tex == TexKind::T2DMS ? t.samples : -1;
            binds.push_back({r->name, 2, ReturnType(t.elem), Info(t.tex).srvDim, samples, r->slot, (t.elemN - 1) << 2, r->space, r->id});
        }
        const std::vector<const CBuffer*> cbs = UsedCBuffers();
        for (const CBuffer* c : cbs) binds.push_back({c->name, 0, 0, 0, 0, c->slot, 0, c->space, c->id});
        const bool sm5 = major_ == 5;
        const size_t headerSize = sm5 ? 60 : 28, bindSize = Sm51() ? 40 : 32, varSize = sm5 ? 40 : 24;

        // Layout: header, bindings, the bindings' names, constant buffer descriptions, then per buffer its variables,
        // their types and names, and last the creator text. (Readers such as Wine's D3DReflect expect the binding
        // names between the binding table and the constant buffer table, where Microsoft's compiler puts them.)
        std::vector<uint8_t> b(headerSize + bindSize * binds.size(), 0);
        const size_t bindAt = headerSize;
        std::vector<std::pair<size_t, std::string>> names;  // (position of an offset field, string)
        for (size_t i = 0; i < binds.size(); ++i) {
            const size_t o = bindAt + bindSize * i;
            if (Sm51()) {  // shader model 5.1 adds the register space and the range ID
                Set32(b, o + 32, static_cast<uint32_t>(binds[i].space));
                Set32(b, o + 36, static_cast<uint32_t>(binds[i].id));
            }
            names.push_back({o, binds[i].name});
            Set32(b, o + 4, static_cast<uint32_t>(binds[i].type));
            Set32(b, o + 8, static_cast<uint32_t>(binds[i].ret));
            Set32(b, o + 12, static_cast<uint32_t>(binds[i].dim));
            Set32(b, o + 16, static_cast<uint32_t>(binds[i].samples));
            Set32(b, o + 20, static_cast<uint32_t>(binds[i].slot));
            Set32(b, o + 24, 1);
            Set32(b, o + 28, static_cast<uint32_t>(binds[i].flags));
        }
        auto placeNames = [&]() {
            for (auto& nm : names) {
                Set32(b, nm.first, static_cast<uint32_t>(b.size()));
                PutStr(b, nm.second);
            }
            Pad4(b);
            names.clear();
        };
        placeNames();
        const size_t cbAt = b.size();
        b.resize(cbAt + 24 * cbs.size(), 0);
        for (size_t i = 0; i < cbs.size(); ++i) {
            const CBuffer& c = *cbs[i];
            const size_t o = cbAt + 24 * i;
            names.push_back({o, c.name});
            Set32(b, o + 4, static_cast<uint32_t>(c.vars.size()));
            Set32(b, o + 12, static_cast<uint32_t>(c.size));
            Set32(b, o + 16, 0);
            Set32(b, o + 20, 0);
        }
        placeNames();
        for (size_t i = 0; i < cbs.size(); ++i) {
            const CBuffer& c = *cbs[i];
            const size_t varsAt = b.size();
            Set32(b, cbAt + 24 * i + 8, static_cast<uint32_t>(varsAt));
            b.resize(varsAt + varSize * c.vars.size(), 0);
            for (size_t v = 0; v < c.vars.size(); ++v) {
                const CBVar& var = c.vars[v];
                const size_t vo = varsAt + varSize * v;
                names.push_back({vo, var.name});
                Set32(b, vo + 4, static_cast<uint32_t>(var.offset));
                Set32(b, vo + 8, static_cast<uint32_t>(var.size));
                Set32(b, vo + 12, 2);  // D3D_SVF_USED (not tracked per variable: every one is reported used)
                Set32(b, vo + 16, static_cast<uint32_t>(TypeDesc(b, var.type, var.count)));
                Set32(b, vo + 20, 0);  // shader model 5's texture and sampler ranges (vo + 24 .. 36) stay 0
            }
            placeNames();
        }
        const size_t creator = b.size();
        PutStr(b, "okay-winrun HLSL compiler");
        Pad4(b);
        if (sm5) {  // shader model 5's header: "RD11" and the sizes of its tables' entries
            const uint32_t ext[8] = {0x31314452u, 60, 24, static_cast<uint32_t>(bindSize), 40, 36, 12, 0};
            for (int k = 0; k < 8; ++k) Set32(b, 28 + 4 * k, ext[k]);
        }
        Set32(b, 0, static_cast<uint32_t>(cbs.size()));
        Set32(b, 4, static_cast<uint32_t>(cbAt));
        Set32(b, 8, static_cast<uint32_t>(binds.size()));
        Set32(b, 12, static_cast<uint32_t>(bindAt));
        Set32(b, 16, static_cast<uint32_t>(minor | (major << 8) | ((pixel_ ? 0xFFFFu : 0xFFFEu) << 16)));
        Set32(b, 20, 0);
        Set32(b, 24, static_cast<uint32_t>(creator));
        return b;
    }

    std::vector<uint8_t> Shader(int major, int minor) {
        std::vector<uint32_t> w;
        w.push_back(static_cast<uint32_t>(minor | (major << 4) | ((pixel_ ? 0u : 1u) << 16)));
        w.push_back(0);
        // Shader model 5.1 declares each range by ID, first and last register (a three-index operand) and adds its
        // register space at the end; the earlier models name the register only.
        const bool r3 = Sm51();
        auto range = [&](int file, uint32_t first, int id, int slot) {
            // (before 5.1 a constant buffer's operand has two indices: its register and, written next, its size)
            w.push_back(first | (static_cast<uint32_t>(file) << 12) | ((r3 ? 3u : file == kCB ? 2u : 1u) << 20));
            if (r3) w.push_back(static_cast<uint32_t>(id));
            w.push_back(static_cast<uint32_t>(slot));
            if (r3) w.push_back(static_cast<uint32_t>(slot));
        };
        const uint32_t extra = r3 ? 3u : 0u;  // the ID, the last register and the space
        for (const CBuffer* c : UsedCBuffers()) {
            w.push_back(DCL_CONSTANT_BUFFER | (c->dynamic ? 1u << 11 : 0u) | ((4u + extra) << 24));
            range(kCB, 2u | (1u << 2) | (0xE4u << 4), c->id, c->slot);
            w.push_back(static_cast<uint32_t>(std::max(1, c->size / 16)));
            if (r3) w.push_back(static_cast<uint32_t>(c->space));
        }
        for (const Resource* r : UsedResources(false)) {
            w.push_back(DCL_SAMPLER | (r->kind == Base::SamplerCmp ? 1u << 11 : 0u) | ((3u + extra) << 24));
            range(kSampler, 0, r->id, r->slot);
            if (r3) w.push_back(static_cast<uint32_t>(r->space));
        }
        for (const Resource* r : UsedResources(true)) {
            const Type& t = r->type;
            const uint32_t samples = t.tex == TexKind::T2DMS ? static_cast<uint32_t>(t.samples) << 16 : 0u;
            w.push_back(DCL_RESOURCE | (static_cast<uint32_t>(Info(t.tex).sbDim) << 11) | samples | ((4u + extra) << 24));
            range(kResource, 0, r->id, r->slot);
            w.push_back(0x1111u * static_cast<uint32_t>(ReturnType(t.elem)));  // the return type of each component
            if (r3) w.push_back(static_cast<uint32_t>(r->space));
        }
        w.insert(w.end(), inputDcl_.begin(), inputDcl_.end());
        w.insert(w.end(), outputDcl_.begin(), outputDcl_.end());
        if (tempMax_ > 0) {
            w.push_back(DCL_TEMPS | (2u << 24));
            w.push_back(static_cast<uint32_t>(tempMax_));
        }
        for (size_t x = 0; x < idxTemps_.size(); ++x) {  // dcl_indexableTemp x#[registers], 4 components
            w.push_back(DCL_INDEXABLE_TEMP | (4u << 24));
            w.push_back(static_cast<uint32_t>(x));
            w.push_back(static_cast<uint32_t>(idxTemps_[x]));
            w.push_back(4);
        }
        w.insert(w.end(), code_.begin(), code_.end());
        w[1] = static_cast<uint32_t>(w.size());
        std::vector<uint8_t> b;
        for (uint32_t x : w) Put32(b, x);
        return b;
    }

    std::vector<uint8_t> Container(int major, int minor) {
        const std::vector<uint8_t> chunks[4] = {Rdef(major, minor), Signature(isgn_), Signature(osgn_), Shader(major, minor)};
        const char* names[4] = {"RDEF", "ISGN", "OSGN", major == 5 ? "SHEX" : "SHDR"};  // shader model 5: "SHEX", as Microsoft's compiler writes
        std::vector<uint8_t> b;
        b.insert(b.end(), {'D', 'X', 'B', 'C'});
        b.resize(20, 0);
        Put32(b, 1);
        const size_t sizeAt = b.size();
        Put32(b, 0);
        Put32(b, 4);
        const size_t offsAt = b.size();
        b.resize(b.size() + 16, 0);
        for (int i = 0; i < 4; ++i) {
            Set32(b, offsAt + 4 * i, static_cast<uint32_t>(b.size()));
            b.insert(b.end(), names[i], names[i] + 4);
            Put32(b, static_cast<uint32_t>(chunks[i].size()));
            b.insert(b.end(), chunks[i].begin(), chunks[i].end());
        }
        Set32(b, sizeAt, static_cast<uint32_t>(b.size()));
        ContainerChecksum(b.data(), b.size(), &b[4]);
        return b;
    }
};

// ---- MD5's compression function (RFC 1321, section 3.4) ----
uint32_t Rotl(uint32_t x, int c) { return (x << c) | (x >> (32 - c)); }
void Md5Block(uint32_t st[4], const uint8_t* p) {
    static uint32_t T[64];
    static bool ready = false;
    if (!ready) {
        for (int i = 0; i < 64; ++i) T[i] = static_cast<uint32_t>(std::fabs(std::sin(i + 1.0)) * 4294967296.0);
        ready = true;
    }
    static const int S[4][4] = {{7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21}};
    uint32_t X[16];
    for (int i = 0; i < 16; ++i)
        X[i] = p[i * 4] | (p[i * 4 + 1] << 8) | (p[i * 4 + 2] << 16) | (static_cast<uint32_t>(p[i * 4 + 3]) << 24);
    uint32_t a = st[0], b = st[1], c = st[2], d = st[3];
    for (int i = 0; i < 64; ++i) {
        const int r = i / 16;
        uint32_t f;
        int k;
        if (r == 0) { f = (b & c) | (~b & d); k = i; }
        else if (r == 1) { f = (b & d) | (c & ~d); k = (5 * i + 1) % 16; }
        else if (r == 2) { f = b ^ c ^ d; k = (3 * i + 5) % 16; }
        else { f = c ^ (b | ~d); k = (7 * i) % 16; }
        const uint32_t tmp = d;
        d = c;
        c = b;
        b = b + Rotl(a + f + X[k] + T[i], S[r][i % 4]);
        a = tmp;
    }
    st[0] += a;
    st[1] += b;
    st[2] += c;
    st[3] += d;
}

}  // namespace

void ContainerChecksum(const uint8_t* data, size_t size, uint8_t out[16]) {
    // MD5's rounds over bytes 20.. (after the magic and the checksum). The last block differs from MD5's padding: it
    // holds the bit count at its start, then the remaining bytes, 0x80, zeros, and (bits / 4) | 1 in its last word;
    // when the remaining bytes do not leave room, they get their own block (0x80, zeros) first.
    const uint8_t* p = data + 20;
    const size_t n = size - 20;
    uint32_t st[4] = {0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u};
    const size_t full = n / 64 * 64;
    for (size_t i = 0; i < full; i += 64) Md5Block(st, p + i);
    const size_t left = n - full;
    const uint32_t bits = static_cast<uint32_t>(n * 8);
    const uint32_t last = (bits >> 2) | 1u;
    uint8_t blk[64] = {};
    if (left >= 56) {
        std::memcpy(blk, p + full, left);
        blk[left] = 0x80;
        Md5Block(st, blk);
        std::memset(blk, 0, 64);
        std::memcpy(blk, &bits, 4);
        std::memcpy(blk + 60, &last, 4);
    } else {
        std::memcpy(blk, &bits, 4);
        std::memcpy(blk + 4, p + full, left);
        blk[4 + left] = 0x80;
        std::memcpy(blk + 60, &last, 4);
    }
    Md5Block(st, blk);
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) out[i * 4 + j] = static_cast<uint8_t>(st[i] >> (8 * j));
}

bool Compile(const std::string& source, const std::string& sourceName, const std::vector<Define>& defines,
             const std::string& entry, const std::string& target, std::vector<uint8_t>& code, std::string& errors,
             const IncludeFn& include) {
    const std::string name = sourceName.empty() ? "memory" : sourceName;
    int major = 0, minor = 0;
    bool pixel = false;
    static const char* const kTargets[] = {"vs_4_0", "vs_4_1", "vs_5_0", "vs_5_1", "ps_4_0", "ps_4_1", "ps_5_0", "ps_5_1"};
    bool known = false;
    for (const char* t : kTargets) known = known || target == t;
    if (known) {
        pixel = target[0] == 'p';
        major = target[3] - '0';
        minor = target[5] - '0';
    } else {
        errors = name + ": error X3523: target '" + target +
                 "' is not supported by okay-winrun's HLSL compiler (vs_4_0, vs_4_1, vs_5_0, vs_5_1 and the same for ps are)\n";
        return false;
    }
    try {
        Preprocessor pp;
        pp.include = include;
        for (const Define& d : defines) {
            std::vector<Tok> body = Lex(d.value);
            body.pop_back();
            std::vector<Tok> clean;
            for (const Tok& t : body)
                if (t.k != TK::Newline) clean.push_back(t);
            Macro m;
            m.body = clean;
            pp.macros[d.name] = m;
        }
        std::vector<Tok> toks = pp.Run(Lex(source));
        Compiler c(std::move(toks), pixel);
        code = c.Run(entry, major, minor);
        return true;
    } catch (const CompileError& e) {
        errors = name + "(" + std::to_string(e.line) + "," + std::to_string(e.col) + "): error " + e.code + ": " + e.msg + "\n";
        return false;
    }
}

}  // namespace hlsl
}  // namespace okaywinrun
