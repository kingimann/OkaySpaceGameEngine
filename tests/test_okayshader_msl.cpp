// OkayShader's Metal Shading Language emitter and the RHI's MSL checks (MslCheck.cpp). Apple's compiler is not on
// this machine (no Mac, no `xcrun metal`), so the MSL is checked three ways here: golden text files
// (tests/golden/okayshader_msl/*.metal, rewritten with OKAY_UPDATE_GOLDEN=1 and read by a person when they change), our
// structural check (balanced brackets, every name declared before use, known attributes) and the RHI's Metal rules
// for the full shader (entry points, [[stage_in]], [[attribute(i)]], [[buffer(0)]], [[texture(i)]], [[sampler(i)]]).
// None of this proves Apple's compiler accepts the text: that needs a Mac (docs/platform/ios.md).
#include "test_framework.hpp"
#include "okay/Render/OkayShader.hpp"
#include "okay/Render/RHI/RHI.hpp"
#include "okay/Render/RHI/SurfaceShader.hpp"
#include "okay/Render/RHI/BloomPass.hpp"

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace okay;

namespace {

bool Has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

std::string ReadFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return std::string();
    std::stringstream ss; ss << f.rdbuf();
    return ss.str();
}

std::string Source(const std::string& rel) { return ReadFile(std::string(OKAY_SOURCE_DIR) + "/" + rel); }

// Compare `text` with tests/golden/okayshader_msl/<name>.metal (or write it when OKAY_UPDATE_GOLDEN=1).
bool Golden(const std::string& name, const std::string& text) {
    const std::string path = std::string(OKAY_SOURCE_DIR) + "/tests/golden/okayshader_msl/" + name + ".metal";
    const char* up = std::getenv("OKAY_UPDATE_GOLDEN");
    if (up && std::string(up) == "1") {
        std::ofstream f(path, std::ios::binary);
        f << text;
        std::cerr << "    wrote " << path << "\n";
        return (bool)f;
    }
    const std::string want = ReadFile(path);
    if (want != text) {
        std::cerr << "    " << name << ": the MSL differs from " << path << " (OKAY_UPDATE_GOLDEN=1 rewrites it)\n";
        return false;
    }
    return true;
}

const char* kLava =
    "shader \"Lava\";\n"
    "property float speed = 0.3 range(0, 2);\n"
    "property color hot = (1.0, 0.55, 0.1);\n"
    "property vec2 scale = vec2(4.0, 4.0);\n"
    "texture detail = \"proc:noise\";\n"
    "surface {\n"
    "    float n = noise(uv * scale + vec2(0.0, time * speed));\n"
    "    vec3 cool = vec3(0.2, 0.02, 0.0);\n"
    "    albedo = mix(cool, hot, n) * sample(detail, uv).rgb;\n"
    "    emission = hot * smoothstep(0.6, 1.0, n);\n"
    "    if (n < 0.1) { discard; }\n"
    "}\n";

// Every built-in function, a loop, if / else, a swizzle store, bools and the ternary operator.
const char* kEverything =
    "shader \"Everything\";\n"
    "mode unlit;\n"
    "property float k = 0.5;\n"
    "property vec4 tint = vec4(1.0, 0.5, 0.25, 1.0);\n"
    "texture a;\n"
    "texture b;\n"
    "surface {\n"
    "    float s = sin(uv.x) + cos(uv.y) + tan(k) + asin(0.5) + acos(0.5) + atan(k);\n"
    "    s += exp(k) + log(2.0) + exp2(k) + log2(4.0) + sqrt(4.0) + abs(-k) + sign(-k);\n"
    "    s += floor(k) + ceil(k) + fract(1.5) + saturate(2.0) + radians(90.0) + degrees(1.0);\n"
    "    vec3 n = normalize(position) + reflect(view, normal) + cross(view, normal);\n"
    "    s += atan2(1.0, k) + pow(2.0, k) + min(k, 1.0) + max(k, 0.0) + mod(5.0, 3.0) + step(0.5, k);\n"
    "    vec2 c = clamp(uv, 0.2, 0.8) + mix(uv, vec2(1.0), k) + smoothstep(0.0, 1.0, uv);\n"
    "    s += length(n) + distance(position, view) + dot(n, normal) + luminance(vcolor);\n"
    "    s += noise(uv) + noise(position) + hash(uv) + hash(position);\n"
    "    vec4 t = sample(a, c) + sample(b, uv) * tint;\n"
    "    bool lit = s > 1.0 && t.a >= 0.0 || !(k == 0.0);\n"
    "    for i in 0..4 { s += i * 0.25; }\n"
    "    if (lit) { albedo = t.rgb; } else { albedo = vec3(s); }\n"
    "    albedo.xy = c * (lit ? 1.0 : 0.5);\n"
    "    alpha = t.a;\n"
    "    emission = vcolor * k;\n"
    "    if (s < -100.0) { discard; }\n"
    "}\n";

struct Case { const char* name; std::string src; };

} // namespace

int main() {
    std::vector<Case> cases = {
        {"lava_inline", kLava},
        {"everything", kEverything},
        {"lava", Source("examples/shaders/lava.okayshader")},
        {"rim_glow", Source("examples/shaders/rim_glow.okayshader")},
        {"dissolve", Source("examples/shaders/dissolve.okayshader")},
    };

    // ---- 1. Every test shader: MSL emitted, golden text, structural check ------------------------------------------------
    for (const Case& cs : cases) {
        std::cerr << "  shader " << cs.name << "\n";
        CHECK(!cs.src.empty());
        oshader::Compiled c = oshader::Compile(cs.src);
        CHECK(c.ok);
        if (!c.ok) { std::cerr << "    " << c.FirstError() << "\n"; continue; }
        CHECK(!c.msl.empty());
        CHECK(Has(c.msl, "OkaySurface okaySurface("));
        // MSL spellings, never the GLSL or HLSL ones.
        CHECK(!Has(c.msl, "vec2") && !Has(c.msl, "vec3") && !Has(c.msl, "vec4"));
        CHECK(!Has(c.msl, "texture2D(") && !Has(c.msl, ".Sample(") && !Has(c.msl, "lerp(") && !Has(c.msl, "frac("));
        CHECK(!Has(c.msl, "uniform ") && !Has(c.msl, "cbuffer") && !Has(c.msl, "register("));
        CHECK(!Has(c.msl, "discard;"));
        if (c.usesDiscard) CHECK(Has(c.msl, "discard_fragment();"));
        if (!c.props.empty()) CHECK(Has(c.msl, "constant float4* okp"));
        else CHECK(!Has(c.msl, "okp["));
        for (std::size_t i = 0; i < c.textures.size(); ++i) {
            CHECK(Has(c.msl, "texture2d<float> okt_" + c.textures[i].name));
            CHECK(Has(c.msl, "okt_" + c.textures[i].name + ".sample(uSamp, "));
        }
        if (!c.textures.empty()) CHECK(Has(c.msl, "sampler uSamp"));
        for (std::size_t i = 0; i < c.props.size(); ++i)
            CHECK(Has(c.msl, "okp_" + c.props[i].name + " = okp[" + std::to_string(i) + "]"));
        const std::string err = rhi::CheckMslText(std::string(rhi::kMslPrelude) + c.msl);
        if (!err.empty()) std::cerr << "    CheckMslText: " << err << "\n";
        CHECK(err.empty());
        CHECK(Golden(cs.name, c.msl));
        // The GLSL and HLSL are unchanged by the MSL work: they still use their own spellings.
        CHECK(Has(c.glsl, "OkaySurface okaySurface(") && !Has(c.glsl, "float3") && !Has(c.glsl, "discard_fragment"));
        CHECK(!Has(c.hlsl, "discard_fragment") && !Has(c.hlsl, "constant float4*"));
    }

    // ---- 2. Specific MSL spellings ------------------------------------------------------------------------------------
    {
        oshader::Compiled c = oshader::Compile(kEverything);
        CHECK(c.ok);
        CHECK(Has(c.msl, "atan2(") && Has(c.msl, "fract(") && Has(c.msl, "saturate(") && Has(c.msl, "mix("));
        CHECK(Has(c.msl, " * 0.0174532925)") && Has(c.msl, " * 57.2957795)"));   // no radians() / degrees() in MSL
        CHECK(Has(c.msl, "clamp((x - a) / (b - a), float2(0.0), float2(1.0))"));   // one type for all three clamp values
        CHECK(Has(c.msl, "for (int li0 = 0; li0 < 4; li0++)"));
        CHECK(Has(c.msl, "const float4 okp_tint = okp[1].xyzw;"));
        CHECK(Has(c.msl, ", texture2d<float> okt_a, texture2d<float> okt_b, sampler uSamp) {"));
    }

    // ---- 3. The full Metal shaders: a surface as an RHI shader, and the RHI's own bloom pass -----------------------------
    for (const Case& cs : cases) {
        oshader::Compiled c = oshader::Compile(cs.src);
        if (!c.ok || !c.unlit) continue;   // the RHI takes unlit surfaces (round 1)
        rhi::ShaderDesc d;
        std::string why;
        CHECK(rhi::ShaderFromSurface(c, d, &why));
        CHECK(!d.mslVertex.empty() && !d.mslFragment.empty());
        const std::string e = rhi::ValidateMslDesc(d);
        if (!e.empty()) std::cerr << "    " << cs.name << ": " << e << "\n";
        CHECK(e.empty());
        CHECK(Has(d.mslVertex, "[[attribute(3)]]") && Has(d.mslVertex, "[[stage_in]]"));
        CHECK(Golden(std::string(cs.name) + "_rhi_vertex", d.mslVertex));
        CHECK(Golden(std::string(cs.name) + "_rhi_fragment", d.mslFragment));
    }
    {
        std::vector<rhi::ShaderDesc> bloom = rhi::BloomPassShaderDescs();
        CHECK(bloom.size() == 3);
        for (const rhi::ShaderDesc& d : bloom) {
            const std::string e = rhi::ValidateMslDesc(d);
            if (!e.empty()) std::cerr << "    bloom " << d.debugName << ": " << e << "\n";
            CHECK(e.empty());
            CHECK(rhi::ValidateHlslDesc(d).empty());
        }
    }

    // ---- 4. The checks catch what they are for ---------------------------------------------------------------------------
    auto bad = [](const std::string& body, const std::string& part) {
        const std::string e = rhi::CheckMslText(std::string(rhi::kMslPrelude) + body);
        if (!Has(e, part)) { std::cerr << "    wanted '" << part << "', got '" << e << "' for:\n" << body << "\n"; return false; }
        return true;
    };
    CHECK(bad("float f(float a) { return a; ", "never closed"));
    CHECK(bad("float f(float a) { return (a; }", "closes"));
    CHECK(bad("float f(float a) { return a; }}", "nothing open"));
    CHECK(bad("float f(float a) { return a + b; }", "unknown name 'b'"));
    CHECK(bad("float f(float a) { return g(a); }\nfloat g(float a) { return a; }", "used before it is declared"));
    CHECK(bad("struct S { float4 p [[positon]]; };", "unknown attribute"));
    CHECK(bad("float f(float a) { return a; } /* open", "comment"));
    CHECK(bad("#if 0\n", "preprocessor"));
    CHECK(rhi::CheckMslText(std::string(rhi::kMslPrelude) + "float f(float a) { return clamp(a, 0.0, 1.0); }").empty());
    CHECK(rhi::CheckMslText("struct V { float4 p [[position]]; float2 uv; };\n"
                            "vertex V vs(uint id [[vertex_id]], constant float4* d [[buffer(0)]]) { V o; o.p = d[id]; o.uv = o.p.xy; return o; }\n"
                            "fragment float4 fs(V i [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { return t.sample(s, i.uv); }\n")
              .empty());
    {
        oshader::Compiled c = oshader::Compile(kEverything);
        rhi::ShaderDesc d;
        CHECK(rhi::ShaderFromSurface(c, d));
        rhi::ShaderDesc noTex = d;
        const std::string from = "[[texture(1)]]";
        noTex.mslFragment.replace(noTex.mslFragment.find(from), from.size(), "[[texture(5)]]");
        CHECK(Has(rhi::ValidateMslDesc(noTex), "texture slot 1"));
        rhi::ShaderDesc noAttr = d;
        const std::string a3 = "[[attribute(3)]]";
        noAttr.mslVertex.replace(noAttr.mslVertex.find(a3), a3.size(), "");
        CHECK(Has(rhi::ValidateMslDesc(noAttr), "vertex attribute 3"));
        rhi::ShaderDesc noClip = d;
        noClip.mslVertex = "vertex float4 rhiVertex() { return float4(0.0); }";
        CHECK(Has(rhi::ValidateMslDesc(noClip), "rhiClip"));
        rhi::ShaderDesc none = d;
        none.mslVertex.clear();
        CHECK(rhi::ValidateMslDesc(none) == "no MSL");
    }
    CHECK(std::string(rhi::BackendName(rhi::Backend::Metal)) == "Metal");

    std::cerr << "    (MSL checked by our text checks only: Apple's Metal compiler (xcrun metal) is not on this machine)\n";
    TEST_MAIN_RESULT();
}
