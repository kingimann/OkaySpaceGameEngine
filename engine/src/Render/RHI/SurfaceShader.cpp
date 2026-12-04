// OkayShader surfaces as RHI shaders (see SurfaceShader.hpp). Written by us.
#include "okay/Render/RHI/SurfaceShader.hpp"

#include "okay/Render/RHI/BloomPass.hpp"   // the full-screen vertex stage
#include "okay/Render/RHI/SpirvStage.hpp"

#include <cmath>
#include <cstring>
#include <memory>
#include <string>

namespace okay {
namespace rhi {
namespace {

// Varyings: world position (3), normal (3), uv (2), colour (3).
constexpr int kVarWorld = 0, kVarNormal = 3, kVarUv = 6, kVarColor = 8, kVarCount = 11;

const char* const kSurfaceVertGlsl =
    "#version 120\n"
    "attribute vec3 aPos; attribute vec3 aNormal; attribute vec2 aUV; attribute vec3 aColor;\n"
    "uniform mat4 uMVP; uniform mat4 uModel;\n"
    "varying vec3 vWorld; varying vec3 vN; varying vec2 vUV; varying vec3 vCol;\n"
    "void main(){\n"
    "  vWorld = (uModel * vec4(aPos, 1.0)).xyz; vN = mat3(uModel) * aNormal; vUV = aUV; vCol = aColor;\n"
    "  gl_Position = uMVP * vec4(aPos, 1.0);\n"
    "}\n";

const char* const kSurfaceFragMain =
    "uniform vec3 uEye;\n"
    "varying vec3 vWorld; varying vec3 vN; varying vec2 vUV; varying vec3 vCol;\n"
    "void main(){\n"
    "  vec3 V = uEye - vWorld; float lv = length(V); V = lv > 1e-20 ? V / lv : vec3(0.0, 0.0, 1.0);\n"
    "  vec3 N = vN; float ln = length(N); N = ln > 1e-20 ? N / ln : vec3(0.0, 1.0, 0.0);\n"
    "  OkaySurface s = okaySurface(vUV, vWorld, V, vCol, uOkTime, vec3(1.0), vec3(0.0), 1.0, N, 0.0, 0.0, 16.0);\n"
    "  gl_FragColor = vec4(s.albedo + s.emission, s.alpha);\n"
    "}\n";

// MSL (Metal backend): the same two stages in Metal's words (Apple's Metal Shading Language Specification). The uniform
// block struct has the RHI layout: float4x4 at 0 and 64, a float at 128, a float3 (16-byte aligned in MSL) at 144 and
// the property slots from 160, so the bytes SurfaceUniforms makes are read unchanged.
const char* const kSurfaceVaryingsMsl =
    "struct VOut { float4 pos [[position]]; float3 vWorld; float3 vN; float2 vUV; float3 vCol; };\n";

std::string SurfaceBlockMsl(std::size_t props) {
    std::string o = "struct SurfaceU { float4x4 uMVP; float4x4 uModel; float uOkTime; float3 uEye;";
    if (props) o += " float4 okProps[" + std::to_string(props) + "];";
    return o + " };\n";
}

std::string SurfaceVertMsl(std::size_t props) {
    return SurfaceBlockMsl(props) + kSurfaceVaryingsMsl +
           "struct VIn { float3 aPos [[attribute(0)]]; float3 aNormal [[attribute(1)]]; float2 aUV [[attribute(2)]]; float3 aColor [[attribute(3)]]; };\n"
           "vertex VOut rhiVertex(VIn i [[stage_in]], constant SurfaceU& u [[buffer(0)]]) {\n"
           "  VOut o;\n"
           "  o.vWorld = (u.uModel * float4(i.aPos, 1.0)).xyz; o.vN = (u.uModel * float4(i.aNormal, 0.0)).xyz; o.vUV = i.aUV; o.vCol = i.aColor;\n"
           "  o.pos = rhiClip(u.uMVP * float4(i.aPos, 1.0));\n"
           "  return o;\n"
           "}\n";
}

std::string SurfaceFragMsl(const oshader::Compiled& c) {
    std::string o = SurfaceBlockMsl(c.props.size()) + kSurfaceVaryingsMsl + c.msl;
    o += "fragment float4 rhiFragment(VOut i [[stage_in]], constant SurfaceU& u [[buffer(0)]]";
    for (std::size_t t = 0; t < c.textures.size(); ++t)
        o += ", texture2d<float> okt_" + c.textures[t].name + " [[texture(" + std::to_string(t) + ")]], sampler okS" +
             std::to_string(t) + " [[sampler(" + std::to_string(t) + ")]]";
    o += ") {\n"
         "  float3 V = u.uEye - i.vWorld; float lv = length(V); V = lv > 1e-20 ? V / lv : float3(0.0, 0.0, 1.0);\n"
         "  float3 N = i.vN; float ln = length(N); N = ln > 1e-20 ? N / ln : float3(0.0, 1.0, 0.0);\n"
         "  OkaySurface s = okaySurface(i.vUV, i.vWorld, V, i.vCol, u.uOkTime, float3(1.0), float3(0.0), 1.0, N, 0.0, 0.0, 16.0";
    if (!c.props.empty()) o += ", u.okProps";
    for (const oshader::TextureSlot& t : c.textures) o += ", okt_" + t.name;
    if (!c.textures.empty()) o += ", okS0";   // one sampler for the surface's textures, as in its HLSL (uSamp)
    o += ");\n"
         "  return float4(s.albedo + s.emission, s.alpha);\n"
         "}\n";
    return o;
}

// SPIR-V (Vulkan backend): the surface vertex stage, the GLSL's twin. Varyings at locations 0-3 (world position, normal,
// uv, colour), the order OkayShader's spirvSurface reads them in.
std::vector<std::uint32_t> SurfaceVertSpirv(const ShaderDesc& d) {
    SpirvStage v(spirv::ExecModel::Vertex, d);
    const spirv::Id pos = v.Attr(0, 3), nrm = v.Attr(1, 3), uv = v.Attr(2, 2), col = v.Attr(3, 3);
    const spirv::Id model = v.U("uModel");
    v.Out(0, v.Swz(v.MatTimesVec(model, v.Join({pos, v.F(1.0f)})), {0, 1, 2}));
    v.Out(1, v.Swz(v.MatTimesVec(model, v.Join({nrm, v.F(0.0f)})), {0, 1, 2}));   // mat3(uModel) * aNormal
    v.Out(2, uv);
    v.Out(3, col);
    v.Position(v.MatTimesVec(v.U("uMVP"), v.Join({pos, v.F(1.0f)})));
    return v.Finish();
}

struct SurfaceData { std::shared_ptr<const oshader::Compiled> compiled; };

void MulPoint(const float* m, const float* p, float w, float* out) {   // column-major m * (p, w)
    for (int r = 0; r < 4; ++r) out[r] = m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r] * w;
}

void SurfaceVert(const float (*attr)[4], const void* uniforms, const void*, float clip[4], float* var) {
    const float* u = static_cast<const float*>(uniforms);
    const float* mvp = u + kSurfaceMvpOffset / 4;
    const float* model = u + kSurfaceModelOffset / 4;
    MulPoint(mvp, attr[0], 1.0f, clip);
    float world[4]; MulPoint(model, attr[0], 1.0f, world);
    float n[4]; MulPoint(model, attr[1], 0.0f, n);
    for (int k = 0; k < 3; ++k) { var[kVarWorld + k] = world[k]; var[kVarNormal + k] = n[k]; var[kVarColor + k] = attr[3][k]; }
    var[kVarUv] = attr[2][0]; var[kVarUv + 1] = attr[2][1];
}

struct SampleBridge { const FragmentContext* ctx; };
void BridgeSample(const void* p, int slot, float u, float v, float rgba[4]) {
    static_cast<const SampleBridge*>(p)->ctx->Sample(slot, u, v, rgba);
}

void Normalize3(const float* in, float* out, const float* fallback) {
    const float l = std::sqrt(in[0] * in[0] + in[1] * in[1] + in[2] * in[2]);
    for (int k = 0; k < 3; ++k) out[k] = l > 1e-20f ? in[k] / l : fallback[k];
}

bool SurfaceFrag(const float* v, const FragmentContext& ctx, float out[4]) {
    const SurfaceData& sd = *static_cast<const SurfaceData*>(ctx.userData);
    const float* u = static_cast<const float*>(ctx.uniforms);
    oshader::SurfaceIn in;
    in.uv[0] = v[kVarUv]; in.uv[1] = v[kVarUv + 1];
    const float* eye = u + kSurfaceEyeOffset / 4;
    float view[3] = {eye[0] - v[kVarWorld], eye[1] - v[kVarWorld + 1], eye[2] - v[kVarWorld + 2]};
    static const float kZ[3] = {0, 0, 1}, kY[3] = {0, 1, 0};
    Normalize3(view, in.view, kZ);
    Normalize3(v + kVarNormal, in.normal, kY);
    for (int k = 0; k < 3; ++k) { in.position[k] = v[kVarWorld + k]; in.vcolor[k] = v[kVarColor + k]; }
    in.time = u[kSurfaceTimeOffset / 4];
    oshader::SurfaceOut so;
    SampleBridge bridge{&ctx};
    oshader::RunCpu(*sd.compiled->cpu, in, u + kSurfacePropsOffset / 4, &BridgeSample, &bridge, so);
    if (so.discard) return false;
    for (int k = 0; k < 3; ++k) out[k] = so.albedo[k] + so.emission[k];
    out[3] = so.alpha;
    return true;
}

// ---- Full-screen passes (ShaderFromPass) ----
// The surface's fixed inputs for a pass: position 0, view +z, vertex colour 1, normal +y, albedo / emission 0, alpha 1.
const char* const kPassFragMainGlsl =
    "varying vec2 vUV;\n"
    "void main(){\n"
    "  OkaySurface s = okaySurface(vUV, vec3(0.0), vec3(0.0, 0.0, 1.0), vec3(1.0), uOkTime, vec3(0.0), vec3(0.0), 1.0, vec3(0.0, 1.0, 0.0), 0.0, 0.0, 16.0);\n"
    "  gl_FragColor = vec4(s.albedo + s.emission, s.alpha);\n"
    "}\n";
const char* const kPassFragMainHlsl =
    "float4 PSMain(float4 pos : SV_Position, float2 vUV : TEXCOORD0) : SV_Target {\n"
    "  OkaySurface s = okaySurface(vUV, float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 1.0), float3(1.0, 1.0, 1.0), uOkTimeV.x,\n"
    "                              float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 0.0), 1.0, float3(0.0, 1.0, 0.0), 0.0, 0.0, 16.0);\n"
    "  return float4(s.albedo + s.emission, s.alpha);\n"
    "}\n";

std::string PassFragMsl(const oshader::Compiled& c) {
    std::string o = "struct VOut { float4 pos [[position]]; float2 uv; };\n" + c.msl;
    o += "struct PassU { float4 uOkTimeV;";
    if (!c.props.empty()) o += " float4 okProps[" + std::to_string(c.props.size()) + "];";
    o += " };\n";
    o += "fragment float4 rhiFragment(VOut i [[stage_in]], constant PassU& u [[buffer(0)]]";
    for (std::size_t t = 0; t < c.textures.size(); ++t)
        o += ", texture2d<float> okt_" + c.textures[t].name + " [[texture(" + std::to_string(t) + ")]], sampler okS_" +
             c.textures[t].name + " [[sampler(" + std::to_string(t) + ")]]";
    o += ") {\n"
         "  OkaySurface s = okaySurface(i.uv, float3(0.0), float3(0.0, 0.0, 1.0), float3(1.0), u.uOkTimeV.x, float3(0.0), float3(0.0), 1.0, float3(0.0, 1.0, 0.0), 0.0, 0.0, 16.0";
    if (!c.props.empty()) o += ", u.okProps";
    for (const oshader::TextureSlot& t : c.textures) o += ", okt_" + t.name + ", okS_" + t.name;
    o += ");\n"
         "  return float4(s.albedo + s.emission, s.alpha);\n"
         "}\n";
    return o;
}

bool PassFrag(const float* v, const FragmentContext& ctx, float out[4]) {
    const SurfaceData& sd = *static_cast<const SurfaceData*>(ctx.userData);
    const float* u = static_cast<const float*>(ctx.uniforms);
    oshader::SurfaceIn in;
    in.uv[0] = v[0]; in.uv[1] = v[1];
    in.albedo[0] = in.albedo[1] = in.albedo[2] = 0.0f;
    in.time = u[0];
    oshader::SurfaceOut so;
    SampleBridge bridge{&ctx};
    oshader::RunCpu(*sd.compiled->cpu, in, u + 4, &BridgeSample, &bridge, so);
    if (so.discard) return false;
    for (int k = 0; k < 3; ++k) out[k] = so.albedo[k] + so.emission[k];
    out[3] = so.alpha;
    return true;
}

UniformType PropType(oshader::Type t) {
    switch (t) {
        case oshader::Type::Vec2: return UniformType::Vec2;
        case oshader::Type::Vec3: return UniformType::Vec3;
        case oshader::Type::Vec4: return UniformType::Vec4;
        default: return UniformType::Float;
    }
}

} // namespace

bool ShaderFromSurface(const oshader::Compiled& c, ShaderDesc& d, std::string* error) {
    auto fail = [&](const std::string& e) { if (error) *error = e; return false; };
    if (!c.ok || !c.cpu) return fail("the surface did not compile: " + c.FirstError());
    if (!c.unlit) return fail("lit surfaces are not on the RHI yet (round 3: lighting)");
    d = ShaderDesc{};
    d.debugName = "okayshader surface";
    d.attributes = {"aPos", "aNormal", "aUV", "aColor"};
    d.uniforms = {UniformField{"uMVP", UniformType::Mat4, kSurfaceMvpOffset},
                  UniformField{"uModel", UniformType::Mat4, kSurfaceModelOffset},
                  UniformField{"uOkTime", UniformType::Float, kSurfaceTimeOffset},
                  UniformField{"uEye", UniformType::Vec3, kSurfaceEyeOffset}};
    for (std::size_t i = 0; i < c.props.size(); ++i)
        d.uniforms.push_back(UniformField{"okp_" + c.props[i].name, PropType(c.props[i].type),
                                          kSurfacePropsOffset + 16u * (std::uint32_t)i});
    d.uniformBytes = kSurfacePropsOffset + 16u * (std::uint32_t)c.props.size();
    for (const oshader::TextureSlot& t : c.textures) d.textures.push_back("okt_" + t.name);
    d.glslVertex = kSurfaceVertGlsl;
    d.glslFragment = std::string("#version 120\n") + c.glsl + kSurfaceFragMain;
    d.mslVertex = SurfaceVertMsl(c.props.size());
    d.mslFragment = SurfaceFragMsl(c);
    if (!c.spirvSurface.empty()) {   // compiled with CompileOptions::spirv (the Vulkan device)
        d.spirvVertex = SurfaceVertSpirv(d);
        d.spirvFragment = c.spirvSurface;
    }
    auto data = std::make_shared<SurfaceData>();
    data->compiled = std::make_shared<const oshader::Compiled>(c);
    d.cpuVertex = &SurfaceVert;
    d.cpuFragment = &SurfaceFrag;
    d.cpuVaryings = kVarCount;
    d.cpuUserData = data.get();
    d.keepAlive = data;
    const std::string err = ValidateShaderDesc(d);
    if (!err.empty()) return fail(err);
    return true;
}

bool ShaderFromPass(const oshader::Compiled& c, ShaderDesc& d, std::string* error) {
    auto fail = [&](const std::string& e) { if (error) *error = e; return false; };
    if (!c.ok || !c.cpu) return fail("the pass did not compile: " + c.FirstError());
    if (!c.unlit) return fail("a pass is written as an unlit surface (mode unlit;)");
    d = ShaderDesc{};
    d.debugName = "okayshader pass";
    d.attributes = {"aPos"};
    d.uniforms = {UniformField{"uOkTime", UniformType::Float, 0}};
    for (std::size_t i = 0; i < c.props.size(); ++i)
        d.uniforms.push_back(UniformField{"okp_" + c.props[i].name, PropType(c.props[i].type), 16u + 16u * (std::uint32_t)i});
    d.uniformBytes = 16u + 16u * (std::uint32_t)c.props.size();
    for (const oshader::TextureSlot& t : c.textures) d.textures.push_back("okt_" + t.name);
    d.glslVertex = kFullscreenVertGlsl;
    d.glslFragment = std::string("#version 120\n") + c.glsl + kPassFragMainGlsl;
    d.hlslVertex = kFullscreenVertHlsl;
    d.hlslFragment = c.hlsl + kPassFragMainHlsl;
    d.mslVertex = kFullscreenVertMsl;
    d.mslFragment = PassFragMsl(c);
    if (!c.spirvPass.empty()) { d.spirvVertex = FullscreenVertSpirv(); d.spirvFragment = c.spirvPass; }
    auto data = std::make_shared<SurfaceData>();
    data->compiled = std::make_shared<const oshader::Compiled>(c);
    d.cpuVertex = &FullscreenVertCpu;
    d.cpuFragment = &PassFrag;
    d.cpuVaryings = 2;
    d.cpuUserData = data.get();
    d.keepAlive = data;
    const std::string err = ValidateShaderDesc(d);
    if (!err.empty()) return fail(err);
    return true;
}

std::vector<std::uint8_t> SurfaceUniforms(const float mvp[16], const float model[16], float time, const float eye[3],
                                          const std::vector<float>& props) {
    std::vector<std::uint8_t> b(kSurfacePropsOffset + props.size() * sizeof(float), 0);
    std::memcpy(&b[kSurfaceMvpOffset], mvp, 64);
    std::memcpy(&b[kSurfaceModelOffset], model, 64);
    std::memcpy(&b[kSurfaceTimeOffset], &time, 4);
    std::memcpy(&b[kSurfaceEyeOffset], eye, 12);
    if (!props.empty()) std::memcpy(&b[kSurfacePropsOffset], props.data(), props.size() * sizeof(float));
    return b;
}

} // namespace rhi
} // namespace okay
