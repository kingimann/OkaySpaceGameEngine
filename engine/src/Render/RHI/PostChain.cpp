// The scene's post-processing chain on the RHI (PostChain.hpp; docs/rendering/rhi.md, migration step 3).
//
// Every effect is ONE OkayShader source below; the OkayShader compiler turns it into GLSL, HLSL, MSL and the CPU
// program (rhi::ShaderFromPass), so no backend has a copy of its own. The maths was moved here unchanged from the
// OpenGL renderer's GLSL (GLRendererShaders.cpp: kSsaoFrag, kBlurFrag, kMulFrag, kDownFrag, kUberFrag, kDofFrag,
// kDofCopyFrag, kDofBlurFrag, kEdgeSmoothFrag) and BloomPass's bright / add programs, which the Direct3D HLSL copies
// (D3DPostHLSL.hpp, SsaoMath.hpp, DofMath.hpp) repeated; those copies are deleted. Where the copies disagreed, see
// docs/rendering/rhi.md ("Round 4").
//
// Sources of the maths (recorded before, kept): the tone curves aces(): K. Narkowicz, "ACES Filmic Tone Mapping
// Curve" (blog, 2016); hable() A-F and the white point 11.2: J. Hable, "Uncharted 2: HDR Lighting" (GDC 2010),
// published formulas used as published (provenance audit A10). The 9-tap gaussian in 5 linear taps: the idea from
// D. Rakos, "Efficient Gaussian blur with linear sampling" (2010), the weights worked out in SsaoMath.hpp. Rec. 709
// luma weights (ITU-R BT.709). Edge smoothing: our own pass from the general idea of image-space anti-aliasing
// (provenance audit A3; constants chosen with tests/test_gl_post_alpha.cpp). SSAO, depth of field, the bloom knee:
// our own, constants in SsaoMath.hpp, DofMath.hpp and PostQualityMath.hpp. Written by us.
#include "okay/Render/RHI/PostChain.hpp"

#include "okay/Render/Atmosphere.hpp"          // ExposureScale, LightningFlash
#include "okay/Render/DofMath.hpp"             // OKAY_DOF_* constants
#include "okay/Render/OkayShader.hpp"
#include "okay/Render/RHI/SurfaceShader.hpp"   // ShaderFromPass
#include "okay/Render/SoftwareRenderer.hpp"    // the process-wide Bloom / Ambient Occlusion switches
#include "okay/Render/SsaoMath.hpp"            // OKAY_SSAO_* constants

#include <cstring>

namespace okay {
namespace rhi {

namespace {

#define S_(x) OKAY_SSAO_STR(x)
#define D_(x) OKAY_DOF_STR(x)

// The 9-tap gaussian in 5 linear taps along `dir` (one texel H or V), SsaoMath.hpp's weights. `.rgb` + alpha 1 for
// bloom and the occlusion, the whole vec4 for the depth of field's premultiplied copy.
std::string BlurSource(bool rgba) {
    const std::string sw = rgba ? "" : ".rgb";
    const std::string ty = rgba ? "vec4" : "vec3";
    return std::string("shader \"post blur") + (rgba ? " rgba" : "") + "\";\nmode unlit;\n"
           "property vec2 dir = (0.0, 0.0);\n"
           "texture src;\n"
           "surface {\n"
           "  " + ty + " s = sample(src, uv)" + sw + " * " S_(OKAY_SSAO_BLUR_W0) ";\n"
           "  s += (sample(src, uv + dir * " S_(OKAY_SSAO_BLUR_OFF1) ")" + sw + " + sample(src, uv - dir * " S_(OKAY_SSAO_BLUR_OFF1) ")" + sw + ") * " S_(OKAY_SSAO_BLUR_W1) ";\n"
           "  s += (sample(src, uv + dir * " S_(OKAY_SSAO_BLUR_OFF2) ")" + sw + " + sample(src, uv - dir * " S_(OKAY_SSAO_BLUR_OFF2) ")" + sw + ") * " S_(OKAY_SSAO_BLUR_W2) ";\n" +
           (rgba ? "  albedo = s.rgb;\n  alpha = s.a;\n" : "  albedo = s;\n  alpha = 1.0;\n") +
           "}\n";
}

// Ambient occlusion estimate (SsaoMath.hpp: AoAt). Depth = r + g / 255 (packed RGBA8 or a float image), read with a
// nearest-texel sampler: depths must not be blended.
const char* const kAoSrc =
    "shader \"post ao\";\nmode unlit;\n"
    "property vec2 texel = (0.0, 0.0);\n"
    "property float radius = 0.5;\n"
    "property float far = " S_(OKAY_SSAO_FAR) ";\n"
    "texture depth;\n"
    "surface {\n"
    "  vec4 t = sample(depth, uv);\n"
    "  float d = t.r + t.g / 255.0;\n"
    "  float ao = 1.0;\n"
    "  if (d < " S_(OKAY_SSAO_BACKGROUND) ") {\n"                     // background / sky: no occlusion
    "    float dist = max(d * far, " S_(OKAY_SSAO_MIN_DIST) ");\n"
    "    float sr = clamp(radius / dist, " S_(OKAY_SSAO_SR_MIN) ", " S_(OKAY_SSAO_SR_MAX) ");\n"   // world radius -> screen uv
    "    float occ = 0.0;\n"
    "    float range = radius * " S_(OKAY_SSAO_RANGE_SCALE) ";\n"
    "    for i in 0.." S_(OKAY_SSAO_TAPS) " {\n"                       // golden-angle spiral
    "      float a = i * " S_(OKAY_SSAO_GOLDEN) ";\n"
    "      float rr = sr * (" S_(OKAY_SSAO_RING_MIN) " + " S_(OKAY_SSAO_RING_SPAN) " * i / " S_(OKAY_SSAO_TAPS_M1) ".0);\n"
    "      vec2 o = vec2(cos(a), sin(a)) * rr;\n"
    "      o.x *= texel.x / texel.y;\n"                                  // keep the disc round
    "      vec4 q = sample(depth, uv + o);\n"
    "      float diffW = (d - (q.r + q.g / 255.0)) * far;\n"             // + = the tap is nearer (an occluder)
    "      if (diffW > " S_(OKAY_SSAO_MIN_DIFF) " && diffW < range) {\n"
    "        occ += 1.0 - diffW / range;\n"
    "      }\n"
    "    }\n"
    "    ao = 1.0 - occ / " S_(OKAY_SSAO_TAPS) ".0;\n"
    "  }\n"
    "  albedo = vec3(ao, ao, ao);\n"
    "  alpha = 1.0;\n"
    "}\n";

// The occlusion applied: drawn with frame *= this blending (DstColor x src), so alpha stays. Strength is capped at 1
// by the host; power 1 leaves the value as it is (PostQualityMath.hpp: AoCurve).
const char* const kAoApplySrc =
    "shader \"post ao apply\";\nmode unlit;\n"
    "property float strength = 0.8;\n"
    "property float power = 1.0;\n"
    "texture ao;\n"
    "surface {\n"
    "  vec3 a = sample(ao, uv).rgb;\n"
    "  if (power != 1.0) {\n"
    "    a = pow(max(a, vec3(0.0, 0.0, 0.0)), vec3(power, power, power));\n"
    "  }\n"
    "  albedo = mix(vec3(1.0, 1.0, 1.0), a, strength);\n"
    "  alpha = 1.0;\n"
    "}\n";

// Bright pass with the soft knee (PostQualityMath.hpp: BloomGain; soft 0 = the hard cut) and a 2 x 2 box
// downsample: four taps at +-radius texels of the source. thresh 0 = a plain downsample.
const char* const kDownSrc =
    "shader \"post down\";\nmode unlit;\n"
    "property vec2 texel = (0.0, 0.0);\n"
    "property float thresh = 0.0;\n"
    "property float radius = 1.0;\n"
    "property float soft = 0.0;\n"
    "texture src;\n"
    "surface {\n"
    "  vec2 o = texel * radius;\n"
    "  float knee = thresh * soft;\n"
    "  vec3 s = vec3(0.0, 0.0, 0.0);\n"
    "  for i in 0..4 {\n"                                                  // (-,-) (+,-) (-,+) (+,+)
    "    vec2 at = uv + vec2(mod(i, 2.0) < 0.5 ? -o.x : o.x, i < 1.5 ? -o.y : o.y);\n"
    "    vec3 c = sample(src, at).rgb;\n"
    "    float l = luminance(c);\n"
    "    float q = clamp(l - thresh + knee, 0.0, 2.0 * knee);\n"
    "    q = q * q / (4.0 * knee + 0.00001);\n"
    "    s += c * (max(max(q, l - thresh), 0.0) / max(l, 0.0001));\n"
    "  }\n"
    "  albedo = s * 0.25;\n"
    "  alpha = 1.0;\n"
    "}\n";

// Exposure, bloom composite, tone curve, grading and vignette in one pass. The alpha trick: the host composites
// this image over its own sky, so a sky pixel (alpha 0) that bloom or the vignette touch is written as "colour at
// coverage" (black at alpha v darkens whatever is behind by 1 - v).
const char* const kUberSrc =
    "shader \"post uber\";\nmode unlit;\n"
    "property float exposure = 1.0;\n"
    "property float linearIn = 0.0;\n"
    "property float tonemap = 1.0;\n"
    "property float bloomOn = 0.0;\n"
    "property float bloomIntensity = 0.6;\n"
    "property float gradeOn = 0.0;\n"
    "property float temperature = 0.0;\n"
    "property float tint = 0.0;\n"
    "property float saturation = 1.0;\n"
    "property float contrast = 1.0;\n"
    "property vec3 lift = 0.0;\n"
    "property vec3 gammaAdj = 0.0;\n"
    "property vec3 gain = 0.0;\n"
    "property float vignette = 0.0;\n"
    "property float vignetteSmooth = 0.5;\n"
    "property float aspect = 1.0;\n"
    "texture src;\n"
    "texture bloomA;\n"
    "texture bloomC;\n"
    "surface {\n"
    "  vec4 s = sample(src, uv);\n"
    "  vec3 c = s.rgb * exposure;\n"
    "  float blLum = 0.0;\n"
    "  if (bloomOn > 0.5) {\n"
    "    vec3 bl = (sample(bloomA, uv).rgb + sample(bloomC, uv).rgb) * (0.5 * bloomIntensity * exposure);\n"
    "    c += bl;\n"
    "    blLum = luminance(bl);\n"
    "  }\n"
    "  if (linearIn > 0.5) {\n"
    "    if (tonemap > 1.5) {\n"                                               // filmic: Hable's curve, white point 11.2
    "      vec3 x2 = c * 2.0;\n"
    "      vec3 hv = (x2 * (0.15 * x2 + 0.10 * 0.50) + 0.20 * 0.02) / (x2 * (0.15 * x2 + 0.50) + 0.20 * 0.30) - 0.02 / 0.30;\n"
    "      float w = 11.2;\n"
    "      float hw = (w * (0.15 * w + 0.10 * 0.50) + 0.20 * 0.02) / (w * (0.15 * w + 0.50) + 0.20 * 0.30) - 0.02 / 0.30;\n"
    "      c = clamp(hv / hw, 0.0, 1.0);\n"
    "    } else {\n"
    "      if (tonemap > 0.5) {\n"                                             // ACES (Narkowicz's fit)
    "        c = clamp((c * (2.51 * c + 0.03)) / (c * (2.43 * c + 0.59) + 0.14), 0.0, 1.0);\n"
    "      } else {\n"
    "        c = clamp(c, 0.0, 1.0);\n"
    "      }\n"
    "    }\n"
    "    c = pow(max(c, vec3(0.0, 0.0, 0.0)), vec3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2));\n"   // display gamma
    "  } else {\n"
    "    c = clamp(c, 0.0, 1.0);\n"
    "  }\n"
    "  if (gradeOn > 0.5) {\n"
    "    c *= vec3(1.0 + 0.25 * temperature, 1.0 + 0.2 * tint, 1.0 - 0.25 * temperature);\n"   // white balance
    "    float l = luminance(c);\n"
    "    c = vec3(l, l, l) + (c - vec3(l, l, l)) * saturation;\n"
    "    c = (c - 0.5) * contrast + 0.5;\n"
    "    c = c * (1.0 + gain) + lift * (1.0 - c);\n"                                   // lift the blacks, scale the whites
    "    c = pow(max(c, vec3(0.0, 0.0, 0.0)), vec3(1.0, 1.0, 1.0) / max(vec3(1.0, 1.0, 1.0) + gammaAdj * 0.75, vec3(0.1, 0.1, 0.1)));\n"
    "  }\n"
    "  float cov = clamp(s.a + blLum * 2.0, 0.0, 1.0);\n"
    "  float v = 0.0;\n"
    "  if (vignette > 0.0) {\n"
    "    vec2 d = (uv - 0.5) * vec2(aspect, 1.0) * 2.0;\n"
    "    float r = length(d) / sqrt(aspect * aspect + 1.0);\n"
    "    v = 0.8 * vignette * smoothstep(max(1.0 - vignetteSmooth * 1.3, 0.0), 1.05, r);\n"
    "  }\n"
    "  vec3 pc = c * cov * (1.0 - v);\n"
    "  float oa = 1.0 - (1.0 - v) * (1.0 - cov);\n"
    "  albedo = oa > 0.0001 ? pc / oa : vec3(0.0, 0.0, 0.0);\n"
    "  alpha = oa;\n"
    "}\n";

// The depth of field's blurred copy starts as the display image premultiplied by its coverage (drawn at half size,
// so the linear sampler averages each 2 x 2 block), then the rgba blur above.
const char* const kDofCopySrc =
    "shader \"post dof copy\";\nmode unlit;\n"
    "texture src;\n"
    "surface {\n"
    "  vec4 c = sample(src, uv);\n"
    "  albedo = c.rgb * c.a;\n"
    "  alpha = c.a;\n"
    "}\n";

// Depth of field (DofMath.hpp): blend toward the blurred copy by how far the pixel's distance sits outside the focus
// range; premultiplied, so an empty pixel (alpha 0, the host's sky) stays empty and a far object fades into the sky
// without a dark fringe.
const char* const kDofSrc =
    "shader \"post dof\";\nmode unlit;\n"
    "property float focus = 10.0;\n"
    "property float range = 8.0;\n"
    "property float far = " S_(OKAY_SSAO_FAR) ";\n"
    "texture src;\n"
    "texture blur;\n"
    "texture depth;\n"
    "surface {\n"
    "  vec4 t = sample(depth, uv);\n"
    "  float dn = t.r + t.g / 255.0;\n"
    "  float d = dn >= " D_(OKAY_DOF_BACKGROUND) " ? far * " D_(OKAY_DOF_SKY_MUL) " : dn * far;\n"     // background: far away
    "  float coc = clamp((abs(d - focus) - range * " D_(OKAY_DOF_HALF) ") / max(range, " D_(OKAY_DOF_MIN_RANGE) "), 0.0, 1.0);\n"
    "  vec4 s = sample(src, uv);\n"
    "  vec4 p = mix(vec4(s.rgb * s.a, s.a), sample(blur, uv), coc);\n"          // premultiplied mix
    "  albedo = p.a > 0.0001 ? p.rgb / p.a : vec3(0.0, 0.0, 0.0);\n"
    "  alpha = p.a;\n"
    "}\n";

// Edge smoothing (the scene's "fxaa" switch; provenance audit A3). Our own pass, written from the general idea of
// image-space anti-aliasing only (find a brightness edge, blend along it), no published shader followed:
//   - brightness with the Rec. 709 luma weights at the pixel and its four side neighbours;
//   - a pixel is an edge when the spread of those five is above 0.02 + 0.06 x the brightest;
//   - the edge runs across the brightness slope (right - left, down - up); taps at 1 and 2.5 texels along it on
//     both sides, weights pixel 1 : near pair 2 : far pair 1, mixed in premultiplied alpha so a silhouette against
//     an empty background keeps its colour, and blended in by 8 x the spread (all of it from a spread of 0.125).
// The constants were chosen with tests/test_gl_post_alpha.cpp on Mesa (moved here unchanged).
const char* const kEdgeSrc =
    "shader \"post edge smoothing\";\nmode unlit;\n"
    "property vec2 texel = (0.0, 0.0);\n"
    "texture src;\n"
    "surface {\n"
    "  vec4 c = sample(src, uv);\n"
    "  float m = luminance(c.rgb);\n"
    "  float up = luminance(sample(src, uv - vec2(0.0, texel.y)).rgb);\n"
    "  float down = luminance(sample(src, uv + vec2(0.0, texel.y)).rgb);\n"
    "  float left = luminance(sample(src, uv - vec2(texel.x, 0.0)).rgb);\n"
    "  float right = luminance(sample(src, uv + vec2(texel.x, 0.0)).rgb);\n"
    "  float top = max(m, max(max(up, down), max(left, right)));\n"
    "  float spread = top - min(m, min(min(up, down), min(left, right)));\n"
    "  vec2 slope = vec2(right - left, down - up);\n"
    "  float steep = length(slope);\n"
    "  vec4 res = c;\n"
    "  if (spread >= 0.02 + 0.06 * top && steep >= 0.0001) {\n"
    "    vec2 along = vec2(-slope.y, slope.x) * (texel / steep);\n"
    "    vec4 own = vec4(c.rgb * c.a, c.a);\n"
    "    vec4 n1 = sample(src, uv + along);\n"
    "    vec4 n2 = sample(src, uv - along);\n"
    "    vec4 f1 = sample(src, uv + along * 2.5);\n"
    "    vec4 f2 = sample(src, uv - along * 2.5);\n"
    "    vec4 sum = own + (vec4(n1.rgb * n1.a, n1.a) + vec4(n2.rgb * n2.a, n2.a)) * 2.0\n"
    "             + vec4(f1.rgb * f1.a, f1.a) + vec4(f2.rgb * f2.a, f2.a);\n"
    "    vec4 o = mix(own, sum * (1.0 / 7.0), clamp(spread * 8.0, 0.0, 1.0));\n"
    "    res = o.a > 0.0001 ? vec4(o.rgb / o.a, o.a) : c;\n"
    "  }\n"
    "  albedo = res.rgb;\n"
    "  alpha = res.a;\n"
    "}\n";

// BloomPass (the glow without the chain): keep only the over-threshold part of each pixel ...
const char* const kBrightSrc =
    "shader \"bloom bright\";\nmode unlit;\n"
    "property float thresh = 1.0;\n"
    "texture src;\n"
    "surface {\n"
    "  vec3 c = sample(src, uv).rgb;\n"
    "  float l = luminance(c);\n"
    "  albedo = c * (max(l - thresh, 0.0) / max(l, 0.0001));\n"
    "  alpha = 1.0;\n"
    "}\n";
// ... and add the blurred glow back (alpha 0 with additive blending: the frame's alpha stays).
const char* const kAddSrc =
    "shader \"bloom add\";\nmode unlit;\n"
    "property float strength = 1.0;\n"
    "texture src;\n"
    "surface {\n"
    "  albedo = sample(src, uv).rgb * strength;\n"
    "  alpha = 0.0;\n"
    "}\n";

#undef S_
#undef D_

struct Compiled {
    std::vector<ShaderDesc> descs;
    std::vector<std::vector<std::string>> props;
    std::string error;
};

const Compiled& CompiledPasses() {
    static const Compiled c = [] {
        Compiled out;
        const std::vector<PostSource>& src = PostSources();
        for (const PostSource& s : src) {
            oshader::CompileOptions opt; opt.rhiRegisters = true;
            const oshader::Compiled oc = oshader::Compile(s.text, opt);
            ShaderDesc d;
            std::string err;
            if (!ShaderFromPass(oc, d, &err)) { out.error = std::string(s.name) + ": " + err; out.descs.clear(); out.props.clear(); return out; }
            d.debugName = s.name;
            std::vector<std::string> names;
            for (const oshader::Property& p : oc.props) names.push_back(p.name);
            out.props.push_back(names);
            out.descs.push_back(std::move(d));
        }
        return out;
    }();
    return c;
}

} // namespace

const float kPostQuad[12] = {-1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1};

const std::vector<PostSource>& PostSources() {
    static const std::vector<PostSource> s = {
        {"post blur", BlurSource(false)}, {"post blur rgba", BlurSource(true)}, {"post ao", kAoSrc},
        {"post ao apply", kAoApplySrc}, {"post down", kDownSrc}, {"post uber", kUberSrc}, {"post dof copy", kDofCopySrc},
        {"post dof", kDofSrc}, {"post edge smoothing", kEdgeSrc}, {"bloom bright", kBrightSrc}, {"bloom add", kAddSrc}};
    return s;
}

const std::vector<ShaderDesc>& PostShaderDescs(std::string* error) {
    const Compiled& c = CompiledPasses();
    if (error) *error = c.error;
    return c.descs;
}

const std::vector<std::string>& PostProgramProps(int prog) {
    static const std::vector<std::string> none;
    const Compiled& c = CompiledPasses();
    return prog >= 0 && prog < (int)c.props.size() ? c.props[(std::size_t)prog] : none;
}

PostUniforms::PostUniforms(int prog) : p(prog) {
    bytes = 16u + 16u * (std::uint32_t)PostProgramProps(prog).size();
}

PostUniforms& PostUniforms::Set(const char* name, float a, float b, float c) {
    const std::vector<std::string>& names = PostProgramProps(p);
    for (std::size_t i = 0; i < names.size() && i < 23; ++i)
        if (names[i] == name) { float* d = v + 4 * (i + 1); d[0] = a; d[1] = b; d[2] = c; return *this; }
    return *this;   // a name the program does not have: a mistake the tests catch (the value stays 0)
}

PipelineDesc PostPipelineDesc(ShaderHandle shader, const char* name, const BlendState& blend) {
    PipelineDesc pd;
    pd.shader = shader;
    pd.layout.stride = 8;
    pd.layout.attributes = {VertexAttribute{0, VertexFormat::Float2, 0}};
    pd.blend = blend;
    pd.debugName = name;
    return pd;
}

// ---- PostChain ------------------------------------------------------------------------

bool PostChain::Init(Device& dev) {
    Shutdown();
    m_error.clear();
    std::string err;
    const std::vector<ShaderDesc>& descs = PostShaderDescs(&err);
    if (descs.size() != (std::size_t)kPostProgCount) { m_error = "post shaders: " + err; return false; }
    m_dev = &dev;
    BufferDesc bd; bd.size = sizeof(kPostQuad); bd.initialData = kPostQuad; bd.debugName = "post quad";
    m_quad = dev.CreateBuffer(bd);
    m_linear = dev.CreateSampler(SamplerDesc{});
    SamplerDesc nd; nd.minFilter = nd.magFilter = Filter::Nearest;
    m_nearest = dev.CreateSampler(nd);
    bool ok = m_quad && m_linear && m_nearest;
    BlendState mul;   // frame *= occlusion: colour and alpha times the destination (alpha written 1: kept)
    mul.enable = true;
    mul.srcColor = BlendFactor::DstColor; mul.dstColor = BlendFactor::Zero;
    mul.srcAlpha = BlendFactor::DstAlpha; mul.dstAlpha = BlendFactor::Zero;
    for (int i = 0; ok && i < kPostProgCount; ++i) {
        if (i == kPostBright || i == kPostAdd) continue;   // BloomPass's
        m_shader[i] = dev.CreateShader(descs[(std::size_t)i]);
        if (!m_shader[i]) { ok = false; break; }
        m_pipe[i] = dev.CreatePipeline(PostPipelineDesc(m_shader[i], descs[(std::size_t)i].debugName, i == kPostAoApply ? mul : BlendState{}));
        if (!m_pipe[i]) ok = false;
    }
    if (!ok) {
        m_error = "post chain: " + dev.LastError();
        Shutdown();
        return false;
    }
    return true;
}

void PostChain::DestroySet(Set& s) {
    for (TextureHandle* t : {&s.bA, &s.bB, &s.bC, &s.bD, &s.ping[0], &s.ping[1], &s.aoA, &s.aoB}) { m_dev->Destroy(*t); *t = TextureHandle{}; }
}

void PostChain::Shutdown() {
    if (!m_dev) return;
    Device& d = *m_dev;
    for (int i = 0; i < kPostProgCount; ++i) { d.Destroy(m_pipe[i]); d.Destroy(m_shader[i]); m_pipe[i] = PipelineHandle{}; m_shader[i] = ShaderHandle{}; }
    d.Destroy(m_quad); d.Destroy(m_linear); d.Destroy(m_nearest);
    m_quad = BufferHandle{}; m_linear = m_nearest = SamplerHandle{};
    for (Set& s : m_sets) DestroySet(s);
    m_sets.clear();
    m_list.Reset();
    m_dev = nullptr;
}

PostChain::Set* PostChain::EnsureSet(const PostFrame& f) {
    ++m_use;
    for (Set& s : m_sets)
        if (s.w == f.w && s.h == f.h && s.hdr == f.hdr) { s.lastUse = m_use; return &s; }
    if ((int)m_sets.size() >= kMaxSizes) {   // forget the set used longest ago
        std::size_t old = 0;
        for (std::size_t i = 1; i < m_sets.size(); ++i) if (m_sets[i].lastUse < m_sets[old].lastUse) old = i;
        DestroySet(m_sets[old]);
        m_sets.erase(m_sets.begin() + (std::ptrdiff_t)old);
    }
    Set s; s.w = f.w; s.h = f.h; s.hdr = f.hdr; s.lastUse = m_use;
    const int hw = f.w / 2 > 0 ? f.w / 2 : 1, hh = f.h / 2 > 0 ? f.h / 2 : 1;
    const int qw = hw / 2 > 0 ? hw / 2 : 1, qh = hh / 2 > 0 ? hh / 2 : 1;
    auto make = [&](int w, int h, Format fmt, const char* name) {
        TextureDesc td; td.width = w; td.height = h; td.format = fmt; td.renderTarget = true; td.debugName = name;
        return m_dev->CreateTexture(td);
    };
    const Format ff = f.hdr ? Format::RGBA16F : Format::RGBA8;
    s.bA = make(hw, hh, ff, "post half A"); s.bB = make(hw, hh, ff, "post half B");
    s.bC = make(qw, qh, ff, "post quarter C"); s.bD = make(qw, qh, ff, "post quarter D");
    s.ping[0] = make(f.w, f.h, Format::RGBA8, "post ping 0"); s.ping[1] = make(f.w, f.h, Format::RGBA8, "post ping 1");
    if (!s.bA || !s.bB || !s.bC || !s.bD || !s.ping[0] || !s.ping[1]) {
        m_error = "post targets: " + m_dev->LastError();
        DestroySet(s);
        return nullptr;
    }
    m_sets.push_back(s);
    return &m_sets.back();
}

bool PostChain::EnsureAo(Set& s, int dw, int dh) {
    if (s.aoA && s.dw == dw && s.dh == dh) return true;
    m_dev->Destroy(s.aoA); m_dev->Destroy(s.aoB);
    TextureDesc td; td.width = dw; td.height = dh; td.format = Format::RGBA8; td.renderTarget = true;
    td.debugName = "post ao A"; s.aoA = m_dev->CreateTexture(td);
    td.debugName = "post ao B"; s.aoB = m_dev->CreateTexture(td);
    s.dw = dw; s.dh = dh;
    if (!s.aoA || !s.aoB) { m_dev->Destroy(s.aoA); m_dev->Destroy(s.aoB); s.aoA = s.aoB = TextureHandle{}; s.dw = s.dh = 0; return false; }
    return true;
}

void PostChain::Pass(TextureHandle dst, LoadOp load, PipelineHandle pipe, const PostUniforms& u, PostBind t0, PostBind t1, PostBind t2) {
    CommandList& cl = m_list;
    RenderPassDesc rp; rp.color = dst; rp.colorLoad = load;
    cl.BeginRenderPass(rp);
    cl.SetPipeline(pipe);
    cl.SetVertexBuffer(m_quad);
    const PostBind b[3] = {t0, t1, t2};
    for (int i = 0; i < 3; ++i)
        if (b[i].tex) cl.SetTexture(i, b[i].tex, b[i].nearest ? m_nearest : m_linear);
    cl.SetUniforms(u.Data(), u.Bytes());
    cl.Draw(6);
    cl.EndRenderPass();
    ++m_lastPasses;
}

void PostChain::RecordAo(const PostFrame& f, Set& s, float radius, float strength, float power, float depthFar) {
    const float dw = (float)s.dw, dh = (float)s.dh;
    Pass(s.aoA, LoadOp::DontCare, m_pipe[kPostAo],
         PostUniforms(kPostAo).Set("texel", 1.0f / dw, 1.0f / dh).Set("radius", radius).Set("far", depthFar), {f.depth, true});
    Pass(s.aoB, LoadOp::DontCare, m_pipe[kPostBlur], PostUniforms(kPostBlur).Set("dir", 1.0f / dw, 0.0f), {s.aoA});
    Pass(s.aoA, LoadOp::DontCare, m_pipe[kPostBlur], PostUniforms(kPostBlur).Set("dir", 0.0f, 1.0f / dh), {s.aoB});
    Pass(f.frame, LoadOp::Load, m_pipe[kPostAoApply],
         PostUniforms(kPostAoApply).Set("strength", strength > 1.0f ? 1.0f : strength).Set("power", power), {s.aoA});
}

bool PostChain::ApplyAo(const PostFrame& f, float radius, float strength, float power, float depthFar) {
    m_lastPasses = 0;
    if (!m_dev || !f.frame || !f.depth || f.w <= 0 || f.h <= 0 || f.dw <= 0 || f.dh <= 0) return false;
    Set* s = EnsureSet(f);
    if (!s || !EnsureAo(*s, f.dw, f.dh)) return false;
    m_list.Reset();
    RecordAo(f, *s, radius, strength, power, depthFar);
    return m_dev->Submit(m_list);
}

bool PostChain::Apply(const PostFrame& f, const PostChainSettings& ps) {
    m_lastPasses = 0;
    if (!m_dev || !f.frame || !f.out || f.w <= 0 || f.h <= 0) return false;
    Set* sp = EnsureSet(f);
    if (!sp) return false;
    Set& s = *sp;
    const bool haveDepth = f.depth && f.dw > 0 && f.dh > 0;
    const bool aoOn = ps.ao && haveDepth && EnsureAo(s, f.dw, f.dh);
    const bool dofOn = ps.dof && haveDepth;
    m_list.Reset();
    // 1) ambient occlusion, multiplied onto the frame
    if (aoOn) RecordAo(f, s, ps.aoRadius, ps.aoStrength, ps.aoPower, ps.depthFar);
    // 2) bloom: bright pass to half size, blur, down to quarter, blur (the uber pass adds both levels)
    const float hw = (float)(f.w / 2 > 0 ? f.w / 2 : 1), hh = (float)(f.h / 2 > 0 ? f.h / 2 : 1);
    const float qw = (float)((int)hw / 2 > 0 ? (int)hw / 2 : 1), qh = (float)((int)hh / 2 > 0 ? (int)hh / 2 : 1);
    if (ps.bloom) {
        Pass(s.bA, LoadOp::DontCare, m_pipe[kPostDown], PostUniforms(kPostDown).Set("texel", 1.0f / (float)f.w, 1.0f / (float)f.h)
             .Set("thresh", ps.bloomThreshold).Set("radius", 1.0f).Set("soft", ps.bloomSoftness), {f.frame});
        for (int it = 0; it < 2; ++it) {
            Pass(s.bB, LoadOp::DontCare, m_pipe[kPostBlur], PostUniforms(kPostBlur).Set("dir", ps.bloomRadius / hw, 0.0f), {s.bA});
            Pass(s.bA, LoadOp::DontCare, m_pipe[kPostBlur], PostUniforms(kPostBlur).Set("dir", 0.0f, ps.bloomRadius / hh), {s.bB});
        }
        Pass(s.bC, LoadOp::DontCare, m_pipe[kPostDown], PostUniforms(kPostDown).Set("texel", 1.0f / hw, 1.0f / hh)
             .Set("thresh", 0.0f).Set("radius", 1.0f).Set("soft", 0.0f), {s.bA});
        for (int it = 0; it < 2; ++it) {
            Pass(s.bD, LoadOp::DontCare, m_pipe[kPostBlur], PostUniforms(kPostBlur).Set("dir", ps.bloomRadius * 1.5f / qw, 0.0f), {s.bC});
            Pass(s.bC, LoadOp::DontCare, m_pipe[kPostBlur], PostUniforms(kPostBlur).Set("dir", 0.0f, ps.bloomRadius * 1.5f / qh), {s.bD});
        }
    }
    // 3) exposure, bloom composite, tone curve, grading, vignette -> out, or a ping target when more passes follow
    int after = (dofOn ? 1 : 0) + (ps.edgeSmooth ? 1 : 0);
    int ping = 0;
    auto next = [&]() -> TextureHandle {
        if (after == 0) return f.out;
        --after;
        const TextureHandle t = s.ping[ping];
        ping ^= 1;
        return t;
    };
    TextureHandle cur = next();
    {
        PostUniforms u(kPostUber);
        u.Set("exposure", ps.exposure).Set("linearIn", ps.linearIn ? 1.0f : 0.0f).Set("tonemap", (float)ps.tonemap)
         .Set("bloomOn", ps.bloom ? 1.0f : 0.0f).Set("bloomIntensity", ps.bloomIntensity)
         .Set("gradeOn", ps.grade ? 1.0f : 0.0f).Set("temperature", ps.temperature).Set("tint", ps.tint)
         .Set("saturation", ps.saturation).Set("contrast", ps.contrast)
         .Set("lift", ps.lift[0], ps.lift[1], ps.lift[2]).Set("gammaAdj", ps.gamma[0], ps.gamma[1], ps.gamma[2])
         .Set("gain", ps.gain[0], ps.gain[1], ps.gain[2])
         .Set("vignette", ps.vignette > 1.0f ? 1.0f : ps.vignette).Set("vignetteSmooth", ps.vignetteSmooth)
         .Set("aspect", (float)f.w / (float)f.h);
        Pass(cur, LoadOp::DontCare, m_pipe[kPostUber], u, {f.frame}, {s.bA}, {s.bC});
    }
    // 4) depth of field: a premultiplied half-size copy, two rgba blur rounds, mixed in by the circle of confusion
    if (dofOn) {
        Pass(s.bA, LoadOp::DontCare, m_pipe[kPostDofCopy], PostUniforms(kPostDofCopy), {cur});
        for (int it = 0; it < 2; ++it) {
            Pass(s.bB, LoadOp::DontCare, m_pipe[kPostBlurRgba], PostUniforms(kPostBlurRgba).Set("dir", 1.0f / hw, 0.0f), {s.bA});
            Pass(s.bA, LoadOp::DontCare, m_pipe[kPostBlurRgba], PostUniforms(kPostBlurRgba).Set("dir", 0.0f, 1.0f / hh), {s.bB});
        }
        const TextureHandle dst = next();
        Pass(dst, LoadOp::DontCare, m_pipe[kPostDof],
             PostUniforms(kPostDof).Set("focus", ps.dofFocus).Set("range", ps.dofRange).Set("far", ps.depthFar),
             {cur}, {s.bA}, {f.depth, true});
        cur = dst;
    }
    // 5) edge smoothing last, on the display image
    if (ps.edgeSmooth) {
        Pass(next(), LoadOp::DontCare, m_pipe[kPostEdge],
             PostUniforms(kPostEdge).Set("texel", 1.0f / (float)f.w, 1.0f / (float)f.h), {cur});
    }
    return m_dev->Submit(m_list);
}

PostChainSettings PostSettingsFor(const Scene::RenderSettings& rs, bool hdr) {
    const auto& p = rs.post;
    PostChainSettings s;
    s.ao = p.ssao || SSAOEnabled();
    s.aoRadius = p.ssao ? p.ssaoRadius : SSAORadius();
    s.aoStrength = p.ssao ? p.ssaoIntensity : SSAOStrength();
    s.aoPower = p.ssao ? p.ssaoPower : 1.0f;
    s.depthFar = ssao::kFar;
    s.bloom = p.bloom || BloomEnabled();
    s.bloomThreshold = p.bloom ? p.bloomThreshold : BloomThreshold();
    s.bloomIntensity = p.bloom ? p.bloomIntensity : BloomIntensity();
    s.bloomRadius = p.bloom ? p.bloomRadius : 1.0f;
    s.bloomSoftness = p.bloom ? p.bloomSoftness : 0.0f;
    s.exposure = ExposureScale(rs);
    s.linearIn = hdr;
    s.tonemap = p.tonemap;
    s.grade = p.grading;
    s.temperature = p.temperature; s.tint = p.tint; s.saturation = p.saturation; s.contrast = p.contrast;
    auto put = [](float* dst, const Vec3& v) { dst[0] = v.x; dst[1] = v.y; dst[2] = v.z; };
    put(s.lift, p.lift); put(s.gamma, p.gamma); put(s.gain, p.gain);
    const float vg = rs.vignette + rs.vignettePulse;
    s.vignette = vg > 1.0f ? 1.0f : vg;
    s.vignetteSmooth = p.vignetteSmooth;
    s.dof = p.dof;
    s.dofFocus = p.dofFocus; s.dofRange = p.dofRange;
    s.edgeSmooth = p.fxaa;
    s.autoExposure = p.autoExposure;
    s.exposureCompensation = p.exposureCompensation; s.adaptationSpeed = p.adaptationSpeed;
    s.lut = p.gradingLut; s.lutStrength = p.lutStrength;
    s.dofFStop = p.dofFStop; s.dofFocalLength = p.dofFocalLength; s.dofSensorHeight = p.dofSensorHeight;
    s.motionBlur = p.motionBlur; s.motionShutter = p.motionBlurShutter;
    s.grain = p.filmGrain; s.grainSize = p.grainSize;
    s.lensFlare = p.lensFlare && p.lensFlareStrength > 0.0f ? p.lensFlareStrength : 0.0f;
    return s;
}

} // namespace rhi
} // namespace okay
