// The particle pass on the RHI (see ParticlePass.hpp): one description of the pass, GLSL for the OpenGL backend, HLSL
// for the Direct3D 11 backend and the same maths as C++ functions for the Software backend.
//
// The quad: corner k in {-1, 1}^2. A billboard turns k by the particle's rotation and places it on the camera's right
// and up axes; a stretched particle (Stretch mode) lays x along its velocity direction d and y along d x (eye - pos),
// x lengthened by 1 + |stretch|. Either way the corner is centre + axes * k * halfSize. The soft puff (no picture) is
// ParticleSystem's untextured look: a bright core out to 0.625 of the quad and a halo at a third of the alpha out to
// its edge, with short smooth edges. Written by us; see ParticlePass.hpp for the sources.
#include "okay/Render/RHI/ParticlePass.hpp"
#include "okay/Render/RHI/SpirvStage.hpp"
#include "okay/Components/ParticleSystem.hpp"
#include "okay/Math/Mathf.hpp"   // SmoothStep: GLSL smoothstep
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace okay {
namespace rhi {

namespace {

// Uniform block (HLSL cbuffer rules): uVP mat4 @0, uRight vec3 @64, uLinear @76, uUp vec3 @80, uShape @92, uEye vec3 @96.
struct ParticleUniforms {
    float vp[16];
    float right[3]; float linear;
    float up[3]; float shape;   // 1: the soft puff, 0: the picture
    float eye[3]; float pad;
};
static_assert(sizeof(ParticleUniforms) == 112, "the uniform block layout");

const char* const kParticleVertGlsl =
    "#version 120\n"
    "attribute vec2 aCorner; attribute vec4 aPosSize; attribute vec4 aStretchRot; attribute vec4 aUV; attribute vec4 aColor;\n"
    "uniform mat4 uVP; uniform vec3 uRight; uniform float uLinear; uniform vec3 uUp; uniform vec3 uEye;\n"
    "varying vec2 vUV; varying vec2 vCorner; varying vec4 vColor;\n"
    "void main(){\n"
    "  float c = cos(aStretchRot.w), s = sin(aStretchRot.w);\n"
    "  vec2 k = vec2(aCorner.x * c - aCorner.y * s, aCorner.x * s + aCorner.y * c);\n"
    "  vec3 ax = uRight, ay = uUp; float lx = 1.0;\n"
    "  float st = length(aStretchRot.xyz);\n"
    "  if (st > 1e-6) {\n"
    "    vec3 d = aStretchRot.xyz / st; vec3 side = cross(d, uEye - aPosSize.xyz); float sl = length(side);\n"
    "    if (sl > 1e-6) { ax = d; ay = side / sl; lx = 1.0 + st; k = aCorner; }\n"
    "  }\n"
    "  vec3 wp = aPosSize.xyz + (ax * (k.x * lx) + ay * k.y) * aPosSize.w;\n"
    "  gl_Position = uVP * vec4(wp, 1.0);\n"
    "  vec2 t = aCorner * 0.5 + 0.5;\n"
    "  vUV = vec2(mix(aUV.x, aUV.z, t.x), mix(aUV.w, aUV.y, t.y));\n"   // the top edge (corner y = 1) reads v0
    "  vCorner = aCorner;\n"
    "  vColor = aColor;\n"
    "  if (uLinear > 0.5) vColor.rgb = pow(vColor.rgb, vec3(2.2));\n"
    "}\n";

const char* const kParticleFragGlsl =
    "#version 120\n"
    "uniform sampler2D uTex; uniform float uShape;\n"
    "varying vec2 vUV; varying vec2 vCorner; varying vec4 vColor;\n"
    "void main(){\n"
    "  vec4 c = vColor;\n"
    "  if (uShape > 0.5) {\n"
    "    float r = length(vCorner);\n"
    "    float core = 1.0 - smoothstep(0.5, 0.625, r);\n"
    "    float halo = (1.0 - smoothstep(0.85, 1.0, r)) * (1.0 / 3.0);\n"
    "    c.a *= max(core, halo);\n"
    "  } else {\n"
    "    c *= texture2D(uTex, vUV);\n"
    "  }\n"
    "  gl_FragColor = c;\n"
    "}\n";

// The same stages in HLSL for the Direct3D 11 backend (RHI rules: TEXCOORDn inputs, cbuffer b0, t0 / s0, rhiClip).
const char* const kParticleVertHlsl =
    "cbuffer U : register(b0) { float4x4 uVP; float3 uRight; float uLinear; float3 uUp; float uShape; float3 uEye; };\n"   // dup-allow: an RHI pass shader; its HLSL lives with its GLSL and C++ twins (docs/rendering/rhi.md)
    "struct VOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; float2 corner : TEXCOORD1; float4 col : TEXCOORD2; };\n"
    "VOut VSMain(float2 aCorner : TEXCOORD0, float4 aPosSize : TEXCOORD1, float4 aStretchRot : TEXCOORD2, float4 aUV : TEXCOORD3,\n"
    "            float4 aColor : TEXCOORD4) {\n"
    "  float c = cos(aStretchRot.w), s = sin(aStretchRot.w);\n"
    "  float2 k = float2(aCorner.x * c - aCorner.y * s, aCorner.x * s + aCorner.y * c);\n"
    "  float3 ax = uRight, ay = uUp; float lx = 1.0;\n"
    "  float st = length(aStretchRot.xyz);\n"
    "  if (st > 1e-6) {\n"
    "    float3 d = aStretchRot.xyz / st; float3 side = cross(d, uEye - aPosSize.xyz); float sl = length(side);\n"
    "    if (sl > 1e-6) { ax = d; ay = side / sl; lx = 1.0 + st; k = aCorner; }\n"
    "  }\n"
    "  float3 wp = aPosSize.xyz + (ax * (k.x * lx) + ay * k.y) * aPosSize.w;\n"
    "  VOut o;\n"
    "  o.pos = rhiClip(mul(uVP, float4(wp, 1.0)));\n"
    "  float2 t = aCorner * 0.5 + 0.5;\n"
    "  o.uv = float2(lerp(aUV.x, aUV.z, t.x), lerp(aUV.w, aUV.y, t.y));\n"
    "  o.corner = aCorner;\n"
    "  o.col = aColor;\n"
    "  if (uLinear > 0.5) o.col.rgb = pow(max(o.col.rgb, 0.0), 2.2);\n"
    "  return o;\n"
    "}\n";

const char* const kParticleFragHlsl =
    "cbuffer U : register(b0) { float4x4 uVP; float3 uRight; float uLinear; float3 uUp; float uShape; float3 uEye; };\n"   // dup-allow: an RHI pass shader; its HLSL lives with its GLSL and C++ twins (docs/rendering/rhi.md)
    "Texture2D uTex : register(t0); SamplerState uTexS : register(s0);\n"
    "float4 PSMain(float4 pos : SV_Position, float2 vUV : TEXCOORD0, float2 vCorner : TEXCOORD1, float4 vColor : TEXCOORD2) : SV_Target {\n"
    "  float4 c = vColor;\n"
    "  if (uShape > 0.5) {\n"
    "    float r = length(vCorner);\n"
    "    float core = 1.0 - smoothstep(0.5, 0.625, r);\n"
    "    float halo = (1.0 - smoothstep(0.85, 1.0, r)) * (1.0 / 3.0);\n"
    "    c.a *= max(core, halo);\n"
    "  } else {\n"
    "    c *= uTex.Sample(uTexS, vUV);\n"
    "  }\n"
    "  return c;\n"
    "}\n";

// The same stages on the CPU (Software backend). Varyings: uv (2), corner (2), colour (4).
void ParticleVertCpu(const float (*a)[4], const void* u, const void*, float clip[4], float* var) {
    const ParticleUniforms& U = *static_cast<const ParticleUniforms*>(u);
    const float* corner = a[0]; const float* ps = a[1]; const float* sr = a[2]; const float* uv = a[3]; const float* col = a[4];
    const float c = std::cos(sr[3]), s = std::sin(sr[3]);
    float k[2] = {corner[0] * c - corner[1] * s, corner[0] * s + corner[1] * c};
    float ax[3] = {U.right[0], U.right[1], U.right[2]}, ay[3] = {U.up[0], U.up[1], U.up[2]};
    float lx = 1.0f;
    const float st = std::sqrt(sr[0] * sr[0] + sr[1] * sr[1] + sr[2] * sr[2]);
    if (st > 1e-6f) {
        const float d[3] = {sr[0] / st, sr[1] / st, sr[2] / st};
        const float e[3] = {U.eye[0] - ps[0], U.eye[1] - ps[1], U.eye[2] - ps[2]};
        const float side[3] = {d[1] * e[2] - d[2] * e[1], d[2] * e[0] - d[0] * e[2], d[0] * e[1] - d[1] * e[0]};
        const float sl = std::sqrt(side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
        if (sl > 1e-6f) {
            for (int i = 0; i < 3; ++i) { ax[i] = d[i]; ay[i] = side[i] / sl; }
            lx = 1.0f + st; k[0] = corner[0]; k[1] = corner[1];
        }
    }
    float wp[4];
    for (int i = 0; i < 3; ++i) wp[i] = ps[i] + (ax[i] * (k[0] * lx) + ay[i] * k[1]) * ps[3];
    wp[3] = 1.0f;
    for (int r = 0; r < 4; ++r) clip[r] = U.vp[r] * wp[0] + U.vp[4 + r] * wp[1] + U.vp[8 + r] * wp[2] + U.vp[12 + r];
    const float tx = corner[0] * 0.5f + 0.5f, ty = corner[1] * 0.5f + 0.5f;
    var[0] = uv[0] + (uv[2] - uv[0]) * tx;
    var[1] = uv[3] + (uv[1] - uv[3]) * ty;
    var[2] = corner[0]; var[3] = corner[1];
    for (int i = 0; i < 4; ++i) var[4 + i] = col[i];
    if (U.linear > 0.5f) for (int i = 0; i < 3; ++i) var[4 + i] = std::pow(var[4 + i] > 0.0f ? var[4 + i] : 0.0f, 2.2f);
}

bool ParticleFragCpu(const float* v, const FragmentContext& ctx, float out[4]) {
    const ParticleUniforms& U = *static_cast<const ParticleUniforms*>(ctx.uniforms);
    for (int i = 0; i < 4; ++i) out[i] = v[4 + i];
    if (U.shape > 0.5f) {
        const float r = std::sqrt(v[2] * v[2] + v[3] * v[3]);
        const float core = 1.0f - Mathf::SmoothStep(0.5f, 0.625f, r);
        const float halo = (1.0f - Mathf::SmoothStep(0.85f, 1.0f, r)) * (1.0f / 3.0f);
        out[3] *= std::max(core, halo);
    } else {
        float t[4]; ctx.Sample(0, v[0], v[1], t);
        for (int i = 0; i < 4; ++i) out[i] *= t[i];
    }
    return true;
}

// The same stages in SPIR-V for the Vulkan backend (rhi::SpirvStage). The GLSL's `if`s become selects: both sides are
// worked out and one is kept, which gives the same values (the side not taken may divide by zero; its result is dropped).
// Varyings: uv at location 0, corner at 1, colour at 2.
std::vector<std::uint32_t> ParticleVertSpirv(const ShaderDesc& d) {
    using spirv::Id;
    SpirvStage v(spirv::ExecModel::Vertex, d);
    const Id corner = v.Attr(0, 2), ps = v.Attr(1, 4), sr = v.Attr(2, 4), uv = v.Attr(3, 4), col = v.Attr(4, 4);
    const Id c = v.Ext(spirv::GlslCos, v.TFloat(), {v.X(sr, 3)}), s = v.Ext(spirv::GlslSin, v.TFloat(), {v.X(sr, 3)});
    const Id cx = v.X(corner, 0), cy = v.X(corner, 1);
    const Id kRot = v.Join({v.Sub(v.Mul(cx, c), v.Mul(cy, s)), v.Add(v.Mul(cx, s), v.Mul(cy, c))});
    const Id dir = v.Swz(sr, {0, 1, 2}), pos = v.Swz(ps, {0, 1, 2});
    const Id st = v.Ext(spirv::GlslLength, v.TFloat(), {dir});
    const Id d3 = v.Div(dir, st);
    const Id side = v.Ext(spirv::GlslCross, v.TVec(3), {d3, v.Sub(v.U("uEye"), pos)});
    const Id sl = v.Ext(spirv::GlslLength, v.TFloat(), {side});
    const Id stretch = v.Bin(spirv::OpLogicalAnd, v.Gt(st, v.F(1e-6f)), v.Gt(sl, v.F(1e-6f)));
    const Id ax = v.Select(stretch, d3, v.U("uRight"));
    const Id ay = v.Select(stretch, v.Div(side, sl), v.U("uUp"));
    const Id lx = v.Select(stretch, v.Add(v.F(1.0f), st), v.F(1.0f));
    const Id k = v.Select(stretch, corner, kRot);
    const Id wp = v.Add(pos, v.Mul(v.Add(v.Mul(ax, v.Mul(v.X(k, 0), lx)), v.Mul(ay, v.X(k, 1))), v.X(ps, 3)));
    v.Position(v.MatTimesVec(v.U("uVP"), v.Join({wp, v.F(1.0f)})));
    const Id t = v.Add(v.Mul(corner, v.F(0.5f)), v.F(0.5f));
    const Id uvOut = v.Join({v.Ext(spirv::GlslFMix, v.TFloat(), {v.X(uv, 0), v.X(uv, 2), v.X(t, 0)}),
                             v.Ext(spirv::GlslFMix, v.TFloat(), {v.X(uv, 3), v.X(uv, 1), v.X(t, 1)})});
    v.Out(0, uvOut);
    v.Out(1, corner);
    const Id rgb = v.Swz(col, {0, 1, 2});
    const Id lin = v.Ext(spirv::GlslPow, v.TVec(3), {v.Ext(spirv::GlslFMax, v.TVec(3), {rgb, v.CVec({0, 0, 0})}), v.CVec({2.2f, 2.2f, 2.2f})});
    const Id rgbOut = v.Select(v.Gt(v.U("uLinear"), v.F(0.5f)), lin, rgb);
    v.Out(2, v.Join({rgbOut, v.X(col, 3)}));
    return v.Finish();
}

std::vector<std::uint32_t> ParticleFragSpirv(const ShaderDesc& d) {
    using spirv::Id;
    SpirvStage f(spirv::ExecModel::Fragment, d);
    const Id uv = f.In(0, 2), corner = f.In(1, 2), col = f.In(2, 4);
    const Id r = f.Ext(spirv::GlslLength, f.TFloat(), {corner});
    const Id core = f.Sub(f.F(1.0f), f.Ext(spirv::GlslSmoothStep, f.TFloat(), {f.F(0.5f), f.F(0.625f), r}));
    const Id halo = f.Mul(f.Sub(f.F(1.0f), f.Ext(spirv::GlslSmoothStep, f.TFloat(), {f.F(0.85f), f.F(1.0f), r})), f.F(1.0f / 3.0f));
    const Id puff = f.Join({f.Swz(col, {0, 1, 2}), f.Mul(f.X(col, 3), f.Ext(spirv::GlslFMax, f.TFloat(), {core, halo}))});
    const Id pic = f.Bin(spirv::OpFMul, col, f.Tex(0, uv));
    f.Out(0, f.Select(f.Gt(f.U("uShape"), f.F(0.5f)), puff, pic));
    return f.Finish();
}

// A sort key that orders back to front with plain integer compares: the depth's float bits made monotonic (negative
// floats flipped whole, positive ones get the sign bit), inverted so the farthest comes first, then the index (ties
// keep the given order).
std::uint64_t BackToFrontKey(float depth, std::uint32_t index) {
    std::uint32_t u; std::memcpy(&u, &depth, 4);
    u = (u & 0x80000000u) ? ~u : (u | 0x80000000u);
    return ((std::uint64_t)~u << 32) | index;
}

Vec3 Row3(const Mat4& m, int r) { return Vec3{m.m[r], m.m[4 + r], m.m[8 + r]}; }

std::uint8_t ToByte(float v) {
    if (!(v > 0.0f)) return 0;
    if (v >= 1.0f) return 255;
    return (std::uint8_t)std::lrint(v * 255.0f);
}

} // namespace

ParticleView ParticleView::FromCamera(const Mat4& viewProj, const Vec3& eye, bool linearColor, bool rowsTopDown) {
    ParticleView v;
    v.viewProj = viewProj; v.eye = eye; v.linearColor = linearColor;
    if (rowsTopDown) for (int c = 0; c < 4; ++c) v.viewProj.m[c * 4 + 1] = -v.viewProj.m[c * 4 + 1];   // clip y negated (row 1)
    // Clip w = row 3 . (p, 1) = the distance along the view direction for a perspective camera (the view looks down
    // its -z, and w = -z_view), so row 3 is the forward axis; for an orthographic one row 3 is (0, 0, 0, 1) and row 2
    // (clip z, growing with the distance) carries it instead. Rows 0 and 1 are the right and up axes, scaled by the
    // projection (and, off centre, mixed with the forward axis: taken out below).
    Vec3 f = Row3(viewProj, 3);
    if (f.Magnitude() < 1e-6f) f = Row3(viewProj, 2);
    if (f.Magnitude() < 1e-6f) return v;
    f = f.Normalized();
    Vec3 r = Row3(viewProj, 0); r = r - f * Vec3::Dot(r, f);
    Vec3 u = Row3(viewProj, 1); u = u - f * Vec3::Dot(u, f);
    if (r.Magnitude() < 1e-6f || u.Magnitude() < 1e-6f) return v;
    v.forward = f; v.right = r.Normalized(); v.up = u.Normalized();
    return v;
}

ShaderDesc ParticleShaderDesc() {
    ShaderDesc d;
    d.debugName = "particles";
    d.attributes = {"aCorner", "aPosSize", "aStretchRot", "aUV", "aColor"};
    d.uniforms = {UniformField{"uVP", UniformType::Mat4, 0}, UniformField{"uRight", UniformType::Vec3, 64},
                  UniformField{"uLinear", UniformType::Float, 76}, UniformField{"uUp", UniformType::Vec3, 80},
                  UniformField{"uShape", UniformType::Float, 92}, UniformField{"uEye", UniformType::Vec3, 96}};
    d.uniformBytes = sizeof(ParticleUniforms);
    d.textures = {"uTex"};
    d.glslVertex = kParticleVertGlsl; d.glslFragment = kParticleFragGlsl;
    d.hlslVertex = kParticleVertHlsl; d.hlslFragment = kParticleFragHlsl;
    d.cpuVertex = &ParticleVertCpu; d.cpuFragment = &ParticleFragCpu; d.cpuVaryings = 8;
    d.spirvVertex = ParticleVertSpirv(d); d.spirvFragment = ParticleFragSpirv(d);
    return d;
}

VertexLayout ParticleLayout() {
    VertexLayout L;
    L.streams = {VertexStream{8, InputRate::PerVertex}, VertexStream{sizeof(ParticleInstance), InputRate::PerInstance}};
    L.attributes = {VertexAttribute{0, VertexFormat::Float2, 0, 0},
                    VertexAttribute{1, VertexFormat::Float4, offsetof(ParticleInstance, pos), 1},
                    VertexAttribute{2, VertexFormat::Float4, offsetof(ParticleInstance, stretch), 1},
                    VertexAttribute{3, VertexFormat::Float4, offsetof(ParticleInstance, uv), 1},
                    VertexAttribute{4, VertexFormat::UNorm8x4, offsetof(ParticleInstance, color), 1}};
    return L;
}

bool ParticlePass::Init(Device& dev) {
    Shutdown();
    m_dev = &dev;
    m_shader = dev.CreateShader(ParticleShaderDesc());
    PipelineDesc pd;
    pd.shader = m_shader; pd.layout = ParticleLayout(); pd.cull = CullMode::None;
    pd.depth.test = true; pd.depth.write = false; pd.depth.compare = CompareOp::LessEqual;
    // Alpha: colour "over" (src alpha, 1 - src alpha); the target's alpha becomes the coverage a + d (1 - a), so a
    // host that shows a sky behind clear pixels sees the particle's own alpha there.
    pd.blend.enable = true;
    pd.blend.srcColor = BlendFactor::SrcAlpha; pd.blend.dstColor = BlendFactor::OneMinusSrcAlpha;
    pd.blend.srcAlpha = BlendFactor::One; pd.blend.dstAlpha = BlendFactor::OneMinusSrcAlpha;
    pd.debugName = "particles (alpha)";
    if (m_shader) m_alpha = dev.CreatePipeline(pd);
    // Additive: colour times its alpha added; the target's alpha is kept.
    pd.blend.srcColor = BlendFactor::SrcAlpha; pd.blend.dstColor = BlendFactor::One;
    pd.blend.srcAlpha = BlendFactor::Zero; pd.blend.dstAlpha = BlendFactor::One;
    pd.debugName = "particles (additive)";
    if (m_shader) m_additive = dev.CreatePipeline(pd);
    const float corners[8] = {-1, -1, 1, -1, 1, 1, -1, 1};
    const std::uint16_t idx[6] = {0, 1, 2, 0, 2, 3};
    BufferDesc bd; bd.size = sizeof(corners); bd.initialData = corners; bd.debugName = "particle corners";
    m_corners = dev.CreateBuffer(bd);
    bd.usage = BufferUsage::Index; bd.size = sizeof(idx); bd.initialData = idx; bd.debugName = "particle indices";
    m_indices = dev.CreateBuffer(bd);
    const std::uint8_t white[4] = {255, 255, 255, 255};
    TextureDesc td; td.width = 1; td.height = 1; td.initialData = white; td.debugName = "particle white";
    m_white = dev.CreateTexture(td);
    SamplerDesc sd;   // linear, clamp
    m_linear = dev.CreateSampler(sd);
    if (!m_shader || !m_alpha || !m_additive || !m_corners || !m_indices || !m_white || !m_linear) {
        Shutdown();   // dev.LastError() still says what was refused
        return false;
    }
    return true;
}

void ParticlePass::Shutdown() {
    if (!m_dev) return;
    Device& d = *m_dev;
    for (PipelineHandle p : {m_alpha, m_additive}) if (p) d.Destroy(p);
    if (m_shader) d.Destroy(m_shader);
    for (BufferHandle b : {m_corners, m_indices, m_instanceBuf}) if (b) d.Destroy(b);
    if (m_white) d.Destroy(m_white);
    if (m_linear) d.Destroy(m_linear);
    m_alpha = m_additive = {}; m_shader = {}; m_corners = m_indices = m_instanceBuf = {}; m_white = {}; m_linear = {};
    m_capacity = 0;
    m_dev = nullptr;
}

void ParticlePass::Begin(const ParticleView& view) {
    m_view = view;
    m_instances.clear();
    m_moves.clear();
    m_sheet.clear();
    m_batches.clear();
}

void ParticlePass::AddBatch(const ParticleInstance* p, std::size_t n, TextureHandle picture, ParticleBlend blend) {
    // The size check comes first: nothing grows past the frame's limit.
    const std::size_t room = kMaxInstances - m_instances.size();
    if (!p || n == 0 || room == 0) return;
    if (n > room) n = room;
    Batch b;
    b.first = (std::uint32_t)m_instances.size(); b.picture = picture; b.blend = blend;
    const Vec3& e = m_view.eye; const Vec3& f = m_view.forward;
    auto depthOf = [&](const ParticleInstance& q) { return (q.pos[0] - e.x) * f.x + (q.pos[1] - e.y) * f.y + (q.pos[2] - e.z) * f.z; };
    double sum = 0.0;
    if (blend == ParticleBlend::Alpha) {
        // Back to front: the farthest first, so nearer particles blend over farther ones.
        // (key, index) pairs side by side, so the sort walks one array; ties keep the given order.
        m_order.resize(n);
        for (std::size_t i = 0; i < n; ++i) {
            const float k = depthOf(p[i]);
            sum += k;
            m_order[i] = BackToFrontKey(k, (std::uint32_t)i);
        }
        std::sort(m_order.begin(), m_order.end());
        const std::size_t at = m_instances.size();
        m_instances.resize(at + n);
        for (std::size_t i = 0; i < n; ++i) m_instances[at + i] = p[(std::uint32_t)m_order[i]];
    } else {
        for (std::size_t i = 0; i < n; ++i) sum += depthOf(p[i]);
        m_instances.insert(m_instances.end(), p, p + n);
    }
    b.count = (std::uint32_t)n;
    b.depth = (float)(sum / (double)n);
    m_moves.resize(m_instances.size() * 3, 0.0f);
    m_sheet.resize(m_instances.size() * 3, 0.0f);
    m_batches.push_back(b);
}

void ParticlePass::AddScene(const Scene& scene, const std::function<TextureHandle(const std::string&)>& textureFor,
                            const GameObject* ignore) {
    for (const auto& up : scene.Objects()) {
        GameObject* go = up.get();
        if (!go || !go->ActiveInHierarchy() || go->HiddenFromCamera(ignore)) continue;
        ParticleSystem* ps = go->GetComponent<ParticleSystem>();
        if (!ps || !ps->enabled) continue;
        TextureHandle pic = ps->texture.empty() || !textureFor ? TextureHandle{} : textureFor(ps->texture);
        const bool stretchMode = ps->renderMode == ParticleSystem::RenderMode::Stretch;
        const float sizeScale = pic ? 0.5f : 0.5f * 1.6f;   // the puff's halo reaches 1.6 radii (the core is 1/1.6 of it)
        const std::vector<ParticleSystem::Particle>& parts = ps->Particles();
        // Sort the live particles' (depth, index) first, then write each instance once, straight into its place in
        // the frame's list (no copy of the system's instances in between). Alpha blended: back to front.
        const Vec3& e = m_view.eye; const Vec3& f = m_view.forward;
        m_order.clear();
        double sum = 0.0;
        for (std::size_t i = 0; i < parts.size(); ++i) {
            const ParticleSystem::Particle& p = parts[i];
            if (!p.alive) continue;
            if (!std::isfinite(p.position.x) || !std::isfinite(p.position.y) || !std::isfinite(p.position.z) || !(p.size > 0.0f)) continue;
            const float k = (p.position.x - e.x) * f.x + (p.position.y - e.y) * f.y + (p.position.z - e.z) * f.z;
            sum += k;
            m_order.push_back(BackToFrontKey(k, (std::uint32_t)i));
        }
        const std::size_t room = kMaxInstances - m_instances.size();   // the frame's limit, checked before growing
        if (m_order.size() > room) m_order.resize(room);
        if (m_order.empty()) continue;
        std::sort(m_order.begin(), m_order.end());
        Batch b;
        b.first = (std::uint32_t)m_instances.size(); b.count = (std::uint32_t)m_order.size(); b.picture = pic;
        b.blend = ParticleBlend::Alpha; b.depth = (float)(sum / (double)m_order.size());
        // (hostile values held: a NaN gives 0)
        b.lighting = !(ps->lighting > 0.0f) ? 0.0f : (ps->lighting > 1.0f ? 1.0f : ps->lighting);
        b.softness = !(ps->softness > 0.0f) ? 0.0f : (ps->softness > 100.0f ? 100.0f : ps->softness);
        b.shadows = ps->receiveShadows;
        b.castShadows = ps->castShadows;
        // Round 15: a flipbook's frame grid (ParticleSystem::sheetColumns x sheetRows), played sheetCycles times a life.
        const int sheetC = ps->SheetColumns(), sheetR = ps->SheetRows(), frames = sheetC * sheetR;
        const float cycles = std::isfinite(ps->sheetCycles) && ps->sheetCycles > 0.0f ? std::min(ps->sheetCycles, 1000.0f) : 1.0f;
        b.sheetBlend = frames > 1 && ps->sheetBlend;
        m_instances.resize(b.first + m_order.size());
        m_moves.resize(m_instances.size() * 3, 0.0f);
        m_sheet.resize(m_instances.size() * 3, 0.0f);
        float* sh = m_sheet.data() + (std::size_t)b.first * 3;
        ParticleInstance* out = m_instances.data() + b.first;
        float* mv = m_moves.data() + (std::size_t)b.first * 3;
        const float step = ps->LastStep();
        for (const std::uint64_t key : m_order) {
            const ParticleSystem::Particle& p = parts[(std::uint32_t)key];
            ParticleInstance& q = *out++;
            const bool fin = std::isfinite(p.velocity.x) && std::isfinite(p.velocity.y) && std::isfinite(p.velocity.z);
            *mv++ = fin ? p.velocity.x * step : 0.0f; *mv++ = fin ? p.velocity.y * step : 0.0f; *mv++ = fin ? p.velocity.z * step : 0.0f;
            q.pos[0] = p.position.x; q.pos[1] = p.position.y; q.pos[2] = p.position.z;
            q.halfSize = p.size * sizeScale;
            q.rotation = -p.rotation * 0.017453292f;   // degrees clockwise on screen (the 2D painter's) -> radians counter-clockwise
            q.stretch[0] = q.stretch[1] = q.stretch[2] = 0.0f;
            if (stretchMode && p.velocity.Magnitude() > 1e-3f) {
                // The player's streak: length rad * (1 + stretchScale * speed) along the velocity, so the extra
                // length (in half sizes) is stretchScale * speed: the velocity times stretchScale.
                const float k = ps->stretchScale;
                q.stretch[0] = p.velocity.x * k; q.stretch[1] = p.velocity.y * k; q.stretch[2] = p.velocity.z * k;
            }
            q.uv[0] = 0.0f; q.uv[1] = 0.0f; q.uv[2] = 1.0f; q.uv[3] = 1.0f;
            if (frames > 1) {   // round 15: this frame's cell, and the next one's offset and share for the mix
                const float age = p.maxLife > 0.0f ? std::min(std::max(1.0f - p.life / p.maxLife, 0.0f), 1.0f) : 0.0f;
                const float fpos = std::isfinite(age) ? age * cycles * (float)frames : 0.0f;
                const float fl = std::floor(fpos);
                const int f0 = (int)std::fmod(fl, (float)frames), f1 = (f0 + 1) % frames;
                const float cw = 1.0f / (float)sheetC, ch = 1.0f / (float)sheetR;
                q.uv[0] = (float)(f0 % sheetC) * cw; q.uv[1] = (float)(f0 / sheetC) * ch;
                q.uv[2] = q.uv[0] + cw; q.uv[3] = q.uv[1] + ch;
                sh[0] = (float)(f1 % sheetC) * cw - q.uv[0]; sh[1] = (float)(f1 / sheetC) * ch - q.uv[1];
                sh[2] = b.sheetBlend ? fpos - fl : 0.0f;
            }
            sh += 3;
            q.color[0] = ToByte(p.color.r); q.color[1] = ToByte(p.color.g); q.color[2] = ToByte(p.color.b); q.color[3] = ToByte(p.color.a);
        }
        m_batches.push_back(b);
    }
}

bool ParticlePass::EnsureCapacity(std::size_t n) {
    if (n <= m_capacity && m_instanceBuf) return true;
    std::size_t cap = m_capacity ? m_capacity : 1024;
    while (cap < n) cap *= 2;
    if (cap > kMaxInstances) cap = kMaxInstances;
    if (m_instanceBuf) m_dev->Destroy(m_instanceBuf);
    BufferDesc bd; bd.size = cap * sizeof(ParticleInstance); bd.dynamic = true; bd.debugName = "particle instances";
    m_instanceBuf = m_dev->CreateBuffer(bd);
    m_capacity = m_instanceBuf ? cap : 0;
    return (bool)m_instanceBuf;
}

bool ParticlePass::Record(CommandList& cl) {
    if (!m_dev || m_batches.empty()) return true;
    if (!EnsureCapacity(m_instances.size())) return false;
    if (!m_dev->UpdateBufferDiscard(m_instanceBuf, m_instances.data(), m_instances.size() * sizeof(ParticleInstance))) return false;
    // Batches far to near (alpha batches blend over what is behind them; additive ones do not care).
    m_batchOrder.resize(m_batches.size());
    for (std::size_t i = 0; i < m_batches.size(); ++i) m_batchOrder[i] = i;
    std::stable_sort(m_batchOrder.begin(), m_batchOrder.end(), [&](std::size_t a, std::size_t b) { return m_batches[a].depth > m_batches[b].depth; });
    ParticleUniforms u;
    std::memcpy(u.vp, m_view.viewProj.m, sizeof(u.vp));
    u.right[0] = m_view.right.x; u.right[1] = m_view.right.y; u.right[2] = m_view.right.z;
    u.up[0] = m_view.up.x; u.up[1] = m_view.up.y; u.up[2] = m_view.up.z;
    u.eye[0] = m_view.eye.x; u.eye[1] = m_view.eye.y; u.eye[2] = m_view.eye.z;
    u.linear = m_view.linearColor ? 1.0f : 0.0f; u.pad = 0.0f;
    PipelineHandle bound;
    for (std::size_t bi : m_batchOrder) {
        const Batch& b = m_batches[bi];
        const PipelineHandle want = b.blend == ParticleBlend::Additive ? m_additive : m_alpha;
        if (want != bound) {
            cl.SetPipeline(want);
            cl.SetVertexStream(0, m_corners);
            cl.SetIndexBuffer(m_indices, IndexType::U16);
            bound = want;
        }
        u.shape = b.picture ? 0.0f : 1.0f;
        cl.SetTexture(0, b.picture ? b.picture : m_white, m_linear);
        cl.SetUniforms(&u, sizeof(u));
        if (m_instanced) {
            cl.SetVertexStream(1, m_instanceBuf, b.first * (std::uint32_t)sizeof(ParticleInstance));
            cl.DrawIndexedInstanced(6, b.count);
        } else {
            for (std::uint32_t i = 0; i < b.count; ++i) {
                cl.SetVertexStream(1, m_instanceBuf, (b.first + i) * (std::uint32_t)sizeof(ParticleInstance));
                cl.DrawIndexed(6);
            }
        }
    }
    return true;
}

bool ParticlePass::Draw(TextureHandle color, TextureHandle depth) {
    if (!m_dev || m_batches.empty()) return true;
    m_list.Reset();
    RenderPassDesc rp; rp.color = color; rp.depth = depth;
    rp.colorLoad = LoadOp::Load; rp.depthLoad = LoadOp::Load;
    m_list.BeginRenderPass(rp);
    if (!Record(m_list)) return false;
    m_list.EndRenderPass();
    return m_dev->Submit(m_list);
}

} // namespace rhi
} // namespace okay
