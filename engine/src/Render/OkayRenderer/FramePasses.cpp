// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's frame passes besides the lit material: the program helper, the sky and the particles inside the frame
// (FramePasses.hpp; docs/rendering/okay_renderer.md, "Stage 2"). Written only against okr::Device; no graphics API here.
// The sky follows the OpenGL renderer's sky pass (GLRenderer.cpp RenderFrame, "The sky as a fullscreen pass"): the same
// uniforms from the same engine helpers (SkyPaletteFor, SunDirection, WindVector). The particles reuse the RHI particle
// pass's gathering and sorting on the CPU (rhi::ParticlePass::AddScene) and draw its instances with bgfx instancing.
// Our own code.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/FramePasses.hpp"

#include "okay/Core/Log.hpp"
#include "okay/Render/OkayRenderer/EngineShaders.hpp"
#include "okay/Render/OkayRenderer/Sky.hpp"
#include "okay/Render/Atmosphere.hpp"
#include "okay/Render/RHI/ParticlePass.hpp"
#include "okay/Components/ParticleSystem.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace okay {
namespace okr {

Mat4 DeviceClip(const Mat4& m, const Caps& caps) {
    Mat4 out = m;
    if (!caps.homogeneousDepth)
        for (int c = 0; c < 4; ++c) out.m[c * 4 + 2] = 0.5f * (m.m[c * 4 + 2] + m.m[c * 4 + 3]);
    return out;
}

// ---- PassProgram --------------------------------------------------------------------------------------------------------

bool PassProgram::Build(Device& dev, const char* builtin, const std::string& surface,
                        const std::vector<std::pair<std::string, float>>& defines) {
    Destroy();
    m_dev = &dev;
    m_error.clear();
    std::string text, path;
    if (!builtin || !EngineShaderSource(builtin, text, &path)) {
        m_error = std::string("no engine program '") + (builtin ? builtin : "") + "'";
        return false;
    }
    ShaderTarget target;
    if (!ShaderTargetFor(dev.GetCaps().backend, target)) {
        m_error = std::string(BackendName(dev.GetCaps().backend)) + " takes no bgfx shader files";
        return false;
    }
    oshader::ProgramOptions opt;
    opt.surface = surface;
    opt.defines = defines;
    opt.spirv = target == ShaderTarget::Spirv;
    const ProgramBinaries b = BuildProgram(text, opt, target, path.empty() ? std::string("assets/shaders/okr/") + builtin + ".okayshader" : path);
    if (!b.ok) { m_error = b.error; return false; }
    m_info = b.info;
    m_builtin = builtin;
    m_surface = surface;
    m_defines = defines;
    m_name = builtin;
    for (const auto& d : defines) m_name += " " + d.first + "=" + std::to_string((int)d.second);
    m_prog = dev.CreateProgram(ToProgramDesc(b));
    if (!m_prog.Valid()) { m_error = std::string(builtin) + ": " + dev.LastError(); return false; }
    static std::uint32_t s_builds = 0;
    m_generation = ++s_builds;
    return true;
}

bool PassProgram::BuildVariant(Device& dev, const PassProgram& base, const char* define, float value) {
    if (base.m_builtin.empty() || !define) { Destroy(); m_error = "no program to make a variant of"; return false; }
    std::vector<std::pair<std::string, float>> d = base.m_defines;
    bool found = false;
    for (auto& kv : d) if (kv.first == define) { kv.second = value; found = true; }
    if (!found) d.push_back({define, value});
    const std::string builtin = base.m_builtin, surface = base.m_surface;   // (base may be this program)
    return Build(dev, builtin.c_str(), surface, d);
}

void PassProgram::Destroy() {
    if (m_dev && m_prog.Valid()) m_dev->Destroy(m_prog);
    m_prog = ProgramHandle{};
    m_generation = 0;
    m_u.clear();
    m_presentKnown = false;
}

UniformHandle PassProgram::Find(const std::string& name) {
    auto it = m_u.find(name);
    if (it != m_u.end()) return it->second;
    const UniformHandle h = m_dev && m_prog.Valid() ? m_dev->FindUniform(m_prog, name) : UniformHandle{};
    m_u[name] = h;
    return h;
}

void PassProgram::Prop(const char* name, float x, float y, float z, float w) {
    const float v[4] = {x, y, z, w};
    const UniformHandle h = Find(std::string("okp_") + name);
    if (h.Valid()) m_dev->SetUniform(h, v, 1);
}

void PassProgram::Uniform(const char* name, const float* v, std::uint16_t count) {
    const UniformHandle h = Find(name);
    if (h.Valid()) m_dev->SetUniform(h, v, count);
}

void PassProgram::Uniform4(const char* name, float x, float y, float z, float w) {
    const float v[4] = {x, y, z, w};
    Uniform(name, v, 1);
}

bool PassProgram::Texture(const char* name, TextureHandle tex, const SamplerDesc& s) {
    for (std::size_t i = 0; i < m_info.textures.size(); ++i) {
        if (m_info.textures[i].name != name) continue;
        const UniformHandle h = Find("s_" + m_info.textures[i].name);
        if (!h.Valid()) return false;
        m_dev->SetTexture((std::uint8_t)i, h, tex, s);
        // A binding counts for this program's next draw only if no other pass was submitted in between (it took them).
        if (m_boundAt != Submits()) { m_bound = 0; m_boundAt = Submits(); }
        if (i < 32) m_bound |= 1u << i;
        return true;
    }
    return false;
}

bool PassProgram::Buffer(const char* name, ComputeBufferHandle b, BufferAccess access) {
    for (const oshader::ProgramBuffer& pb : m_info.buffers) {
        if (pb.name != name || pb.stage < 0) continue;
        m_dev->SetComputeBuffer((std::uint8_t)pb.stage, b, access);
        return true;
    }
    return false;
}

void PassProgram::Submit(std::uint16_t view, const RenderState& st) {
    if (!m_dev || !m_prog.Valid()) return;
    // The slots the built program really samples (a texture a define's dead branch never reads has no sampler).
    if (!m_presentKnown) {
        m_present = 0;
        for (std::size_t k = 0; k < m_info.textures.size() && k < 32; ++k)
            if (Find("s_" + m_info.textures[k].name).Valid()) m_present |= 1u << k;
        m_presentKnown = true;
    }
    if (m_boundAt != Submits()) m_bound = 0;   // another pass's submit took these bindings
    if ((m_bound & m_present) != m_present) {
        if (m_unboundDraws == 0) {
            std::string slots;
            for (std::size_t k = 0; k < m_info.textures.size() && k < 32; ++k)
                if ((m_present & ~m_bound) & (1u << k)) slots += (slots.empty() ? "" : ", ") + m_info.textures[k].name;
            Log::Warning("[OkayRenderer] ", m_name, ": a draw with its texture ", slots, " not bound (Direct3D reads nothing there)");
        }
        ++m_unboundDraws;
        ++AllUnboundDraws();
    }
    m_bound = 0;   // bgfx forgets the textures with the submit
    ++Submits();
    m_dev->SetState(st);
    m_dev->Submit(view, m_prog);
}

// ---- ScreenQuad ---------------------------------------------------------------------------------------------------------

bool ScreenQuad::Make(Device& dev) {
    Destroy();
    m_dev = &dev;
    static const float kCorners[12] = {-1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1};   // two counter-clockwise triangles
    VertexLayout L;
    L.Add(Attrib::Position, 2);
    m_vb = dev.CreateVertexBuffer(L, kCorners, 6);
    return m_vb.Valid();
}

void ScreenQuad::Destroy() {
    if (m_dev && m_vb.Valid()) m_dev->Destroy(m_vb);
    m_vb = VertexBufferHandle{};
}

void ScreenQuad::Bind() const { if (m_dev) m_dev->SetVertexBuffer(m_vb); }

// ---- SkyPass ------------------------------------------------------------------------------------------------------------

SkyPass::SkyPass() = default;
SkyPass::~SkyPass() { Destroy(); }

bool SkyPass::Init(Device& dev) {
    m_dev = &dev;
    if (!m_prog.Build(dev, "sky")) return false;
    if (!m_cubeProg.Build(dev, "sky", std::string(), {{"CUBE", 1.0f}}))
        Log::Warning("[OkayRenderer] sky directions (environment light): ", m_cubeProg.Error(), " (left out)");
    if (!m_phys) m_phys = new SkyPhysical();
    const std::uint8_t black[4] = {0, 0, 0, 255};
    TextureDesc td; td.width = td.height = 1;
    if (!m_phys->black.Valid()) m_phys->black = dev.CreateTexture(td, black);
    return true;
}
void SkyPass::Destroy() {
    m_prog.Destroy();
    m_cubeProg.Destroy();
    if (m_phys) {
        if (m_dev && m_phys->black.Valid()) m_dev->Destroy(m_phys->black);
        delete m_phys;
        m_phys = nullptr;
    }
    m_physOn = m_cloudsOn = false;
}

std::uint32_t SkyPass::PhysicalGeneration() const { return m_phys && m_physOn ? m_phys->luts.Generation() : 0u; }

bool SkyPass::UpdatePhysical(const Scene& scene, const SkySettings& s, const Vec3& eye, const ScreenQuad& quad) {
    m_physOn = false;
    m_cloudsOn = false;
    m_fixedClock = s.clockSeconds;
    if (!m_phys || !m_dev) return false;
    SkyPhysical& ph = *m_phys;
    ph.settings = s;
    const auto& rs = scene.renderSettings;
    if (!s.atmosphere || !rs.skybox || rs.skyMode != Scene::RenderSettings::SkyProcedural) return false;
    if (!ph.lutsTried) {
        ph.lutsTried = true;
        ph.lutsOk = ph.luts.Init(*m_dev);
        if (!ph.lutsOk) Log::Warning("[OkayRenderer] physical sky: ", ph.luts.Error(), " (the analytic sky stays)");
    }
    if (!ph.lutsOk) return false;
    const float alt = eye.y * std::max(s.metresPerUnit, 1e-6f) * 0.001f;
    m_physOn = ph.luts.Update(s.model, SunDirection(), alt, quad);
    return m_physOn;
}

bool SkyPass::EnsureClouds(const Scene& scene, const SkySettings& s) {
    if (!m_physOn || !s.clouds || !m_phys || scene.renderSettings.cloudCover <= 0.0f) return false;
    SkyPhysical& ph = *m_phys;
    if (!ph.cloudsTried) {
        ph.cloudsTried = true;
        ph.cloudsOk = ph.clouds.Init(*m_dev);
        if (!ph.cloudsOk) Log::Warning("[OkayRenderer] volumetric clouds: ", ph.clouds.Error(), " (the flat cloud layer stays)");
    }
    return ph.cloudsOk;
}

void SkyPass::FillCloudFrame(const Scene& scene, CloudFrame& f) const {
    const auto& rs = scene.renderSettings;
    f.cover = rs.cloudCover;
    f.density = rs.cloudDensity;
    f.scale = rs.cloudScale;
    f.toSun = SunDirection();
    f.night = f.toSun.y < -0.1f;
    // The drift: the flat layer's running offset (sky clock, wind), as km.
    f.offset[0] = m_cloud[0] * 4.0f;
    f.offset[1] = m_cloud[1] * 4.0f;
}

bool SkyPass::DrawClouds(std::uint16_t view, const Scene& scene, const SkySettings& s, CloudFrame f, const ScreenQuad& quad) {
    m_cloudsOn = false;
    m_cloudsInFrame = false;
    if (!EnsureClouds(scene, s)) return false;
    SkyPhysical& ph = *m_phys;
    FillCloudFrame(scene, f);
    m_cloudEye = f.eye;
    m_cloudsOn = ph.clouds.Draw(view, f, s, ph.luts, quad);
    // Inside the frame (depth-tested against the meshes) while the camera is below the layer; else behind everything.
    const float altKm = f.eye.y * std::max(s.metresPerUnit, 1e-6f) * 0.001f;
    m_cloudsInFrame = m_cloudsOn && s.cloudsInFrame && altKm < s.cloudBottom - 0.05f;
    return m_cloudsOn;
}

bool SkyPass::CloudsInEnvironment() const {
    return m_physOn && m_phys && m_phys->settings.clouds && m_phys->settings.cloudsInEnvironment;
}

bool SkyPass::DrawCloudsMotion(std::uint16_t view, const Mat4& jitDevice, const Mat4& vp, const Mat4& prevVp) {
    if (!m_cloudsOn || !m_phys) return false;
    SkyPhysical& ph = *m_phys;
    return ph.clouds.DrawMotion(view, jitDevice, vp, prevVp, ph.settings, ph.luts);
}

bool SkyPass::DrawCloudsInFrame(std::uint16_t view, const Mat4& deviceVp, bool linearOut) {
    if (!m_cloudsInFrame || !m_phys) return false;
    SkyPhysical& ph = *m_phys;
    return ph.clouds.DrawInFrame(view, deviceVp, ph.settings, ph.luts, linearOut);
}

void SkyPass::SetPhysicalUniforms(PassProgram& p, bool clouds) {
    SamplerDesc lin; lin.linear = true; lin.clamp = true;
    if (m_physOn && m_phys) {
        const SkyPhysical& ph = *m_phys;
        ph.luts.Bind(p, ph.settings.model);
        p.Uniform4("u_atmView", ph.luts.EyeAltitude(), 0.0f, (float)AtmosphereLuts::kViewH, 0.0f);
        // u_skyPhys.y: 1 the clouds over the sky here, 2 drawn elsewhere (inside the frame, or into the cube after it).
        const bool cl = clouds && m_cloudsOn && ph.clouds.Clouds().Valid();
        const float where = cl ? (m_cloudsInFrame ? 2.0f : 1.0f) : (!clouds && m_cubeClouds ? 2.0f : 0.0f);
        p.Uniform4("u_skyPhys", 1.0f, where, ph.settings.sunIlluminance, ph.luts.EyeAltitude());
        p.Texture("cloudTex", cl ? ph.clouds.Clouds() : ph.black, lin);
    } else {
        p.Uniform4("u_skyPhys", 0.0f, 0.0f, 0.0f, 0.0f);
        const TextureHandle b = m_phys ? m_phys->black : TextureHandle{};
        p.Texture("skyLut", b, lin);
        p.Texture("transLut", b, lin);
        p.Texture("cloudTex", b, lin);
    }
}

bool SkyPass::Wanted(const Scene& scene, bool postChain) {
    const auto& rs = scene.renderSettings;
    const bool procedural = rs.skyMode == Scene::RenderSettings::SkyProcedural;
    return rs.skybox && SkyPassEnabled() && (procedural || postChain);
}

// The sky's uniforms both forms share (the clock, the clouds' drift, the sun, the settings), advancing the clock.
void SkyPass::SetSkyUniforms(PassProgram& p, const Scene& scene, const Vec3& eye, int w, int h) {
    const auto& rs = scene.renderSettings;
    const bool procedural = rs.skyMode == Scene::RenderSettings::SkyProcedural;
    const Vec3 wind = WindVector();
    const float driftX = 0.012f * rs.cloudSpeed + wind.x * 0.004f, driftZ = 0.005f * rs.cloudSpeed + wind.z * 0.004f;
    if (m_fixedClock >= 0.0) {
        // A set clock (SkySettings::clockSeconds, tests): the time and the drift are functions of it alone, so the same
        // clock gives the same sky whatever ran before.
        m_time = (float)m_fixedClock;
        m_cloud[0] = driftX * m_time;
        m_cloud[1] = driftZ * m_time;
    } else {
        const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        if (!m_clockSet) { m_clock0 = now; m_clockSet = true; }
        const float t = (float)(now - m_clock0);
        const float dt = t - m_time;
        m_time = t;
        // The clouds drift with the wind (and a little on their own), as a running offset so a new speed never jumps.
        m_cloud[0] += driftX * dt;
        m_cloud[1] += driftZ * dt;
    }
    const float t = m_time;
    const Vec3 sun = SunDirection();
    const SkyPalette pal = SkyPaletteFor(sun.y);
    p.Uniform4("u_eye", eye.x, eye.y, eye.z, t);
    p.Uniform4("u_sunDir", sun.x, sun.y, sun.z, 0.0f);
    if (procedural) p.Uniform4("u_sunColor", pal.sun.x, pal.sun.y, pal.sun.z, 0.0f);
    else p.Uniform4("u_sunColor", rs.skySunColor.r, rs.skySunColor.g, rs.skySunColor.b, 0.0f);
    p.Uniform4("u_skyZenith", pal.zenith.x, pal.zenith.y, pal.zenith.z, 0.0f);
    p.Uniform4("u_skyHorizon", pal.horizon.x, pal.horizon.y, pal.horizon.z, 0.0f);
    p.Uniform4("u_skyGround", pal.ground.x, pal.ground.y, pal.ground.z, 0.0f);
    p.Uniform4("u_skySun", rs.skySunDisc * 0.0174532925f, rs.skySunHalo, pal.sunDisc, rs.skyHaze);
    p.Uniform4("u_skyNight", pal.night, rs.skyStarDensity, rs.skyStarBright, rs.skyStars ? 1.0f : 0.0f);
    p.Uniform4("u_skyClouds", rs.cloudCover, rs.cloudDensity, rs.cloudScale, 0.0f);
    p.Uniform4("u_cloudOffset", m_cloud[0], m_cloud[1], 0.0f, 0.0f);
    p.Uniform4("u_skyMode", procedural ? 1.0f : 0.0f, rs.skyHorizonPos, rs.skySun ? 1.0f : 0.0f, rs.skySunSize);
    p.Uniform4("u_gradTop", rs.skyTop.r, rs.skyTop.g, rs.skyTop.b, 0.0f);
    p.Uniform4("u_gradHorizon", rs.skyHorizon.r, rs.skyHorizon.g, rs.skyHorizon.b, 0.0f);
    p.Uniform4("u_gradBottom", rs.skyBottom.r, rs.skyBottom.g, rs.skyBottom.b, 0.0f);
    p.Uniform4("u_gradSun", rs.skySunX, rs.skySunY, (float)w, (float)h);
}

void SkyPass::Draw(std::uint16_t view, const Scene& scene, const Mat4& vp, const Vec3& eye, int w, int h, bool linearOut,
                   const ScreenQuad& quad) {
    if (!m_prog.Valid() || !quad.Valid()) return;
    const auto& rs = scene.renderSettings;
    SetSkyUniforms(m_prog, scene, eye, w, h);
    const Mat4 inv = vp.Inverse();
    m_prog.Uniform("u_skyInvVP", inv.m);
    m_prog.Uniform4("u_skyClouds", rs.cloudCover, rs.cloudDensity, rs.cloudScale, linearOut ? 1.0f : 0.0f);
    SetPhysicalUniforms(m_prog, true);
    quad.Bind();
    RenderState st;
    st.depth = RenderState::Depth::Off;
    st.depthWrite = false;
    st.cull = RenderState::Cull::None;
    m_prog.Submit(view, st);
}

bool SkyPass::DrawDirections(std::uint16_t view, const Scene& scene, const Vec3& zenith, const Vec3& horizon,
                             const Vec3& ground, bool sunOn, bool clouds, int face, bool rowsFromTop, const ScreenQuad& quad) {
    if (!m_cubeProg.Valid() || !quad.Valid()) return false;
    const auto& rs = scene.renderSettings;
    SetSkyUniforms(m_cubeProg, scene, Vec3{0, 0, 0}, 1, 1);
    const SkyPalette pal = SkyPaletteFor(SunDirection().y);
    m_cubeProg.Uniform4("u_skyMode", 1.0f, 0.0f, 0.0f, 0.0f);   // the Procedural branch, whatever the scene's mode
    m_cubeProg.Uniform4("u_skyZenith", zenith.x, zenith.y, zenith.z, 0.0f);
    m_cubeProg.Uniform4("u_skyHorizon", horizon.x, horizon.y, horizon.z, 0.0f);
    m_cubeProg.Uniform4("u_skyGround", ground.x, ground.y, ground.z, 0.0f);
    m_cubeProg.Uniform4("u_skySun", rs.skySunDisc * 0.0174532925f, rs.skySunHalo, sunOn ? pal.sunDisc : 0.0f, sunOn ? rs.skyHaze : 0.0f);
    m_cubeProg.Uniform4("u_skyNight", sunOn ? pal.night : 0.0f, rs.skyStarDensity, rs.skyStarBright, 0.0f);
    m_cubeProg.Uniform4("u_skyClouds", clouds ? rs.cloudCover : 0.0f, rs.cloudDensity, rs.cloudScale, 1.0f);   // linear light
    m_cubeProg.Uniform4("u_skyCube", (float)face, rowsFromTop ? 1.0f : 0.0f, 0.0f, 0.0f);
    // The volumetric clouds go into the cube after the sky (clouds.okayshader MODE 3) where they draw in the frame.
    const SkySettings* ss = m_phys ? &m_phys->settings : nullptr;
    m_cubeClouds = clouds && ss && ss->cloudsInEnvironment && EnsureClouds(scene, *ss);
    SetPhysicalUniforms(m_cubeProg, false);
    quad.Bind();
    RenderState st;
    st.depth = RenderState::Depth::Off;
    st.depthWrite = false;
    st.cull = RenderState::Cull::None;
    m_cubeProg.Submit(view, st);
    if (m_cubeClouds) {
        CloudFrame f;
        f.eye = m_cloudEye;
        FillCloudFrame(scene, f);
        m_phys->clouds.DrawCube(view, face, rowsFromTop, f, *ss, m_phys->luts, quad);
    }
    m_cubeClouds = false;
    return true;
}

// ---- reading a texture back (tests) -------------------------------------------------------------------------------------

bool ReadTextureBack(Device& dev, PassProgram& copy, ScreenQuad& quad, TextureHandle tex, int w, int h,
                     std::vector<std::uint8_t>& rgba) {
    if (!tex.Valid() || w <= 0 || h <= 0) return false;
    if (!quad.Valid() && !quad.Make(dev)) return false;
    if (!copy.Valid() &&
        !copy.Build(dev, "post", "shader \"okr debug copy\";\nmode unlit;\ntexture src;\nsurface {\n  vec4 c = sample(src, uv);\n"
                                 "  albedo = c.rgb;\n  alpha = c.a;\n}\n"))
        return false;
    RenderTargetDesc d;
    d.width = w; d.height = h; d.depth = false; d.readBack = true;
    const RenderTargetHandle t = dev.CreateRenderTarget(d);
    if (!t.Valid()) return false;
    const std::uint16_t view = (std::uint16_t)(dev.GetCaps().maxViews >= 8 ? dev.GetCaps().maxViews - 4 : 200);
    ViewDesc v;
    v.target = t;
    v.width = w; v.height = h;
    dev.SetView(view, v);
    copy.Uniform4("u_uvFlip", dev.GetCaps().originBottomLeft ? 0.0f : 1.0f);
    copy.Uniform4("u_time", 0.0f);
    SamplerDesc nearest; nearest.linear = false; nearest.clamp = true;
    copy.Texture("src", tex, nearest);
    quad.Bind();
    RenderState st;
    st.depth = RenderState::Depth::Off;
    st.depthWrite = false;
    st.cull = RenderState::Cull::None;
    copy.Submit(view, st);
    rgba.assign((std::size_t)w * (std::size_t)h * 4u, 0);
    const bool ok = dev.ReadRenderTarget(t, rgba.data());
    dev.Destroy(t);
    return ok;
}

// ---- ParticleFramePass --------------------------------------------------------------------------------------------------

struct ParticleFramePass::Impl {
    rhi::ParticlePass gather;                  // only Begin / AddScene: the CPU gathering and back-to-front sorting
    std::vector<TextureHandle> pictures;       // rhi handle id - 1 -> our texture (this frame)
    std::vector<float> records;                // 16 floats per particle (i_data0..3; 20 with i_data4)
    std::vector<std::size_t> order;
    rhi::ParticleView view;                    // the last Gather's camera
    /// One batch's instances as particles.okayshader's records (i_data0..3) in `records`; with `extra` (three floats per
    /// instance of the gathering: the moves, round 12, or the flipbook's next frame, round 15) also i_data4 (20 floats each).
    /// Returns the record's size in bytes.
    std::uint16_t Records(const std::vector<rhi::ParticleInstance>& inst, const rhi::ParticlePass::Batch& b,
                          const std::vector<float>* extra = nullptr) {
        const std::size_t n = extra ? 20u : 16u;
        records.resize((std::size_t)b.count * n);
        for (std::uint32_t k = 0; k < b.count; ++k) {
            const rhi::ParticleInstance& q = inst[b.first + k];
            float* r = &records[(std::size_t)k * n];
            std::memcpy(r, q.pos, sizeof(float) * 3); r[3] = q.halfSize;
            std::memcpy(r + 4, q.stretch, sizeof(float) * 3); r[7] = q.rotation;
            std::memcpy(r + 8, q.uv, sizeof(float) * 4);
            for (int c = 0; c < 4; ++c) r[12 + c] = (float)q.color[c] * (1.0f / 255.0f);
            if (extra) {
                const std::size_t m = ((std::size_t)b.first + k) * 3;
                for (std::size_t c = 0; c < 3; ++c) r[16 + c] = m + 2 < extra->size() ? (*extra)[m + c] : 0.0f;
                r[19] = 0.0f;
            }
        }
        return (std::uint16_t)(n * 4u);
    }
};

ParticleFramePass::ParticleFramePass() : m_impl(new Impl()) {}
ParticleFramePass::~ParticleFramePass() { Destroy(); delete m_impl; }

bool ParticleFramePass::Init(Device& dev) {
    Destroy();
    m_dev = &dev;
    m_error.clear();
    if (!dev.GetCaps().instancing) { m_error = "the device has no instancing"; return false; }
    if (!m_prog.Build(dev, "particles")) { m_error = m_prog.Error(); return false; }
    if (!m_tintProg.Build(dev, "particles", std::string(), {{"TINT", 1.0f}}))   // round 12: without it particles cast no shadow
        Log::Warning("[OkayRenderer] particle shadows: ", m_tintProg.Error(), " (particles cast no shadow)");
    if (!m_motionProg.Build(dev, "particles", std::string(), {{"MOTION", 1.0f}}))   // round 12: without it TAA smears them
        Log::Warning("[OkayRenderer] particles in the motion picture: ", m_motionProg.Error(), " (left out)");
    static const float kCorners[8] = {-1, -1, 1, -1, 1, 1, -1, 1};
    static const std::uint32_t kIdx[6] = {0, 1, 2, 0, 2, 3};
    VertexLayout L;
    L.Add(Attrib::Position, 2);
    m_corners = dev.CreateVertexBuffer(L, kCorners, 4);
    m_indices = dev.CreateIndexBuffer(kIdx, 6);
    const std::uint8_t white[4] = {255, 255, 255, 255};
    TextureDesc td; td.width = td.height = 1;
    m_white = dev.CreateTexture(td, white);
    if (!m_corners.Valid() || !m_indices.Valid() || !m_white.Valid()) { m_error = dev.LastError(); Destroy(); return false; }
    return true;
}

void ParticleFramePass::Destroy() {
    m_prog.Destroy();
    m_tintProg.Destroy();
    m_motionProg.Destroy();
    if (m_dev) {
        if (m_corners.Valid()) m_dev->Destroy(m_corners);
        if (m_indices.Valid()) m_dev->Destroy(m_indices);
        if (m_white.Valid()) m_dev->Destroy(m_white);
    }
    m_corners = VertexBufferHandle{};
    m_indices = IndexBufferHandle{};
    m_white = TextureHandle{};
}

bool ParticleFramePass::WantsSoftEdges(const Scene& scene) {
    for (const auto& up : scene.Objects()) {
        const GameObject* go = up.get();
        if (!go || !go->ActiveInHierarchy()) continue;
        const ParticleSystem* ps = go->GetComponent<ParticleSystem>();
        if (ps && ps->enabled && ps->softness > 0.0f && ps->AliveCount() > 0) return true;
    }
    return false;
}

void ParticleFramePass::Gather(const Scene& scene, const Mat4& vp, const Vec3& eye, bool linearOut, const GameObject* ignore,
                               TextureHandle (*textureFor)(void*, const std::string&), void* user) {
    Impl& I = *m_impl;
    I.view = rhi::ParticleView::FromCamera(vp, eye, linearOut);
    I.gather.Begin(I.view);
    I.pictures.clear();
    I.gather.AddScene(scene, [&](const std::string& name) {
        const TextureHandle t = textureFor ? textureFor(user, name) : TextureHandle{};
        if (!t.Valid()) return rhi::TextureHandle{};
        for (std::size_t i = 0; i < I.pictures.size(); ++i)
            if (I.pictures[i].id == t.id) { rhi::TextureHandle h; h.id = (std::uint32_t)i + 1; return h; }
        I.pictures.push_back(t);
        rhi::TextureHandle h; h.id = (std::uint32_t)I.pictures.size();
        return h;
    }, ignore);
}

// Round 12: the particles in the motion picture (particles.okayshader MOTION; the header). One instanced draw per batch,
// each instance's record (i_data0..3) followed by its last step's move (i_data4).
std::size_t ParticleFramePass::DrawMotion(std::uint16_t view, const Scene& scene, const Mat4& jitDevice, const Mat4& vp,
                                          const Mat4& prevVp, const Vec3& eye, const GameObject* ignore,
                                          TextureHandle (*textureFor)(void*, const std::string&), void* user) {
    if (!m_dev || !m_motionProg.Valid()) return 0;
    Impl& I = *m_impl;
    Gather(scene, vp, eye, false, ignore, textureFor, user);
    const rhi::ParticleView& pv = I.view;
    const std::vector<rhi::ParticleInstance>& inst = I.gather.InstanceData();
    const std::vector<float>& moves = I.gather.MoveData();
    const std::vector<rhi::ParticlePass::Batch>& batches = I.gather.BatchData();
    std::size_t drawn = 0;
    for (const rhi::ParticlePass::Batch& b : batches) {
        if (b.count == 0) continue;
        I.Records(inst, b, &moves);
        if (!m_dev->SetTransientInstances(I.records.data(), b.count, 80)) { m_error = "the frame's instance space ran out"; break; }
        const TextureHandle pic = b.picture ? I.pictures[b.picture.id - 1] : TextureHandle{};
        m_motionProg.Uniform("u_viewProjection", jitDevice.m);
        m_motionProg.Uniform("u_mViewProj", vp.m);
        m_motionProg.Uniform("u_mPrevViewProj", prevVp.m);
        m_motionProg.Uniform4("u_eye", pv.eye.x, pv.eye.y, pv.eye.z, 0.0f);
        m_motionProg.Uniform4("u_cameraRight", pv.right.x, pv.right.y, pv.right.z, 0.0f);
        m_motionProg.Uniform4("u_cameraUp", pv.up.x, pv.up.y, pv.up.z, 0.0f);
        m_motionProg.Uniform4("u_particle", 0.0f, pic.Valid() ? 0.0f : 1.0f, 0.0f, 0.0f);
        SamplerDesc lin; lin.clamp = true;
        m_motionProg.Texture("picture", pic.Valid() ? pic : m_white, lin);
        m_dev->SetVertexBuffer(m_corners);
        m_dev->SetIndexBuffer(m_indices);
        RenderState st;
        st.depth = RenderState::Depth::LessEqual;   // behind an opaque mesh: that mesh's motion stays
        st.depthWrite = false;
        st.cull = RenderState::Cull::None;
        m_motionProg.Submit(view, st);
        ++drawn;
    }
    return drawn;
}

bool ParticleFramePass::WantsShadows(const Scene& scene) {
    for (const auto& up : scene.Objects()) {
        const GameObject* go = up.get();
        if (!go || !go->ActiveInHierarchy()) continue;
        const ParticleSystem* ps = go->GetComponent<ParticleSystem>();
        if (ps && ps->enabled && ps->castShadows && ps->AliveCount() > 0) return true;
    }
    return false;
}

// Round 12: the particles' shadow (particles.okayshader TINT; the header). The gathering is Draw's, from the light's view:
// rhi::ParticleView takes its axes from the rows of any view-projection, so the quads face the light (a lamp's cube face
// looks along its own axis). Batches of systems that do not cast shadows are skipped.
std::size_t ParticleFramePass::DrawShadowTint(std::uint16_t view, const Scene& scene, const Mat4& lightVp, const Mat4& tileToDevice,
                                              const Mat4& toMap, const float atlas[4], float halfTexel, TextureHandle depth,
                                              const LightSample* range, const GameObject* ignore,
                                              TextureHandle (*textureFor)(void*, const std::string&), void* user) {
    (void)range;   // (the gathering keeps what the light's frustum holds; a lamp's reach is its frustum's far plane)
    if (!m_dev || !m_tintProg.Valid() || !depth.Valid()) return 0;
    Impl& I = *m_impl;
    // The light's "eye": the middle of its near plane (an orthographic sun's or a lamp's position), the stretch's facing.
    const Mat4 inv = lightVp.Inverse();
    const Vec4 e = inv * Vec4{0.0f, 0.0f, -1.0f, 1.0f};
    const Vec3 eye = std::fabs(e.w) > 1e-8f ? Vec3{e.x / e.w, e.y / e.w, e.z / e.w} : Vec3{0, 0, 0};
    Gather(scene, lightVp, eye, false, ignore, textureFor, user);
    const rhi::ParticleView& pv = I.view;
    const std::vector<rhi::ParticleInstance>& inst = I.gather.InstanceData();
    const std::vector<rhi::ParticlePass::Batch>& batches = I.gather.BatchData();
    std::size_t drawn = 0;
    const Mat4 clip = tileToDevice * lightVp;
    for (const rhi::ParticlePass::Batch& b : batches) {
        if (b.count == 0 || !b.castShadows || b.blend == rhi::ParticleBlend::Additive) continue;   // added light casts none
        I.Records(inst, b);
        if (!m_dev->SetTransientInstances(I.records.data(), b.count, 64)) { m_error = "the frame's instance space ran out"; break; }
        const TextureHandle pic = b.picture ? I.pictures[b.picture.id - 1] : TextureHandle{};
        m_tintProg.Uniform("u_viewProjection", clip.m);
        m_tintProg.Uniform4("u_eye", pv.eye.x, pv.eye.y, pv.eye.z, 0.0f);
        m_tintProg.Uniform4("u_cameraRight", pv.right.x, pv.right.y, pv.right.z, 0.0f);
        m_tintProg.Uniform4("u_cameraUp", pv.up.x, pv.up.y, pv.up.z, 0.0f);
        m_tintProg.Uniform4("u_particle", 0.0f, pic.Valid() ? 0.0f : 1.0f, 0.0f, 0.0f);
        m_tintProg.Uniform("u_stMap", toMap.m);
        m_tintProg.Uniform("u_stAtlas", atlas);
        m_tintProg.Uniform4("u_stInfo", 0.0005f, halfTexel, 1.0f, 0.0f);   // shadow_tint's bias
        SamplerDesc lin; lin.clamp = true;
        m_tintProg.Texture("picture", pic.Valid() ? pic : m_white, lin);
        SamplerDesc cmp; cmp.clamp = true; cmp.linear = true; cmp.compareLessEqual = true;
        m_tintProg.Texture("shadowMap", depth, cmp);
        m_dev->SetVertexBuffer(m_corners);
        m_dev->SetIndexBuffer(m_indices);
        RenderState st;
        st.depth = RenderState::Depth::Off;
        st.depthWrite = false;
        st.cull = RenderState::Cull::None;
        st.blend = RenderState::Blend::MultiplyMax;   // the map times what this puff lets through; alpha its nearest 1 - depth
        m_tintProg.Submit(view, st);
        drawn += 1;
    }
    return drawn;
}

std::size_t ParticleFramePass::Draw(std::uint16_t view, const Scene& scene, const Mat4& vp, const Vec3& eye, bool linearOut,
                                    const GameObject* ignore, TextureHandle (*textureFor)(void*, const std::string&), void* user,
                                    const ParticleFrameLight& light) {
    m_lastBatches = m_lastLit = m_lastShadowed = m_lastSoft = m_lastLampShadowed = m_lastCloudShadowed = 0;
    if (!m_dev || !m_prog.Valid()) return 0;
    Impl& I = *m_impl;
    if (light.oit < 2) Gather(scene, vp, eye, linearOut, ignore, textureFor, user);   // (2, 3: the gathering of the call before)
    const rhi::ParticleView& pv = I.view;
    const std::vector<rhi::ParticleInstance>& inst = I.gather.InstanceData();
    const std::vector<rhi::ParticlePass::Batch>& batches = I.gather.BatchData();
    if (inst.empty() || batches.empty()) return 0;
    // Batches far to near (alpha batches blend over what is behind them), as the RHI pass records them.
    I.order.resize(batches.size());
    for (std::size_t i = 0; i < batches.size(); ++i) I.order[i] = i;
    std::stable_sort(I.order.begin(), I.order.end(), [&](std::size_t a, std::size_t b) { return batches[a].depth > batches[b].depth; });
    // The frame's light (round 10), the same for every batch: the lights' arrays (zeros without them), the sun's cascades
    // and the distance picture. Each batch then says how much of it its system takes (u_particle z and w).
    static const float kZero[16 * 4] = {};
    static const float kNoCascades[16 * 4] = {};
    const bool lightsOk = light.lighting && light.pos && light.dir && light.color && light.cone;
    const int lightCount = lightsOk ? std::min(std::max(light.lights, 0), 16) : 0;
    const bool cascadesOk = lightsOk && light.cascades > 0 && light.cascadeMatrices && light.cascadeSpheres && light.shadowMap.Valid() &&
                            light.sun >= 0 && light.sun < lightCount;
    const bool distOk = light.soft && light.distance.Valid();
    // Round 16: the lamps' shadow tiles and the clouds' shadow (each only with its picture).
    const bool localOk = lightsOk && light.localShadow && light.localMatrices && light.localAtlas[0] > 0.5f && light.localMap.Valid();
    const bool cloudsOk = lightsOk && light.cloudSun >= 0 && light.cloudSun < lightCount && light.lightData.Valid();
    static const float kNoTiles[16 * 16] = {};
    static const float kNoShadow[16 * 4] = {-1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0,
                                            -1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0,
                                            -1, 0, 0, 0, -1, 0, 0, 0};   // (every light: no tile)
    std::size_t drawn = 0;
    for (std::size_t bi : I.order) {
        const rhi::ParticlePass::Batch& b = batches[bi];
        if (b.count == 0) continue;
        const bool added = b.blend == rhi::ParticleBlend::Additive;
        if ((light.oit == 1 || light.oit == 2) && added) continue;   // (round 14: added light after the composite)
        if (light.oit == 3 && !added) continue;
        // (round 15: a flipbook that mixes its frames carries the next frame in i_data4)
        const std::uint16_t stride = I.Records(inst, b, b.sheetBlend ? &I.gather.SheetData() : nullptr);
        if (!m_dev->SetTransientInstances(I.records.data(), b.count, stride)) {
            m_error = "the frame's instance space ran out";
            break;
        }
        const TextureHandle pic = b.picture ? I.pictures[b.picture.id - 1] : TextureHandle{};
        const Mat4 clipVp = DeviceClip(vp, m_dev->GetCaps());
        m_prog.Uniform("u_viewProjection", clipVp.m);
        m_prog.Uniform4("u_eye", pv.eye.x, pv.eye.y, pv.eye.z, 0.0f);
        m_prog.Uniform4("u_cameraRight", pv.right.x, pv.right.y, pv.right.z, 0.0f);
        m_prog.Uniform4("u_cameraUp", pv.up.x, pv.up.y, pv.up.z, 0.0f);
        const float lighting = light.lighting ? b.lighting : 0.0f;
        const float softness = light.soft ? b.softness : 0.0f;   // (round 15: near the camera also without the picture)
        const bool shadowed = lighting > 0.0f && cascadesOk && b.shadows;
        m_prog.Uniform4("u_particle", linearOut ? 1.0f : 0.0f, pic.Valid() ? 0.0f : 1.0f, lighting, softness);
        m_prog.Uniform4("u_pAmbientSky", light.ambientSky[0], light.ambientSky[1], light.ambientSky[2], 0.0f);
        m_prog.Uniform4("u_pAmbientGround", light.ambientGround[0], light.ambientGround[1], light.ambientGround[2], 0.0f);
        m_prog.Uniform4("u_pLights", (float)lightCount, cascadesOk ? (float)light.sun : -1.0f, light.waterCut ? light.waterSide : 0.0f, 0.0f);
        m_prog.Uniform("u_pLightPos", lightsOk ? light.pos : kZero, 16);
        m_prog.Uniform("u_pLightDir", lightsOk ? light.dir : kZero, 16);
        m_prog.Uniform("u_pLightColor", lightsOk ? light.color : kZero, 16);
        m_prog.Uniform("u_pLightCone", lightsOk ? light.cone : kZero, 16);
        m_prog.Uniform4("u_pShadow", shadowed ? 1.0f : 0.0f, (float)std::max(std::min(light.cascades, 4), 1),
                        std::min(std::max(light.shadowStrength, 0.0f), 1.0f), 0.0f);
        m_prog.Uniform("u_pCascade", cascadesOk ? light.cascadeMatrices : kNoCascades, 4);
        m_prog.Uniform("u_pCascadeSphere", cascadesOk ? light.cascadeSpheres : kZero, 4);
        m_prog.Uniform4("u_pExtra", distOk && light.waterDistance.Valid() ? 1.0f : 0.0f, b.sheetBlend ? 1.0f : 0.0f, 0.0f, 0.0f);
        const bool lampsHere = localOk && lighting > 0.0f && b.shadows, cloudsHere = cloudsOk && lighting > 0.0f && b.shadows;
        m_prog.Uniform("u_pLocalShadow", lampsHere ? light.localShadow : kNoShadow, 16);
        m_prog.Uniform("u_pLocalMatrix", lampsHere ? light.localMatrices : kNoTiles, 16);
        m_prog.Uniform4("u_pLocalAtlas", lampsHere ? 1.0f : 0.0f, light.localAtlas[1], light.localAtlas[2], light.localAtlas[3]);
        m_prog.Uniform("u_waterCut", light.waterCut ? light.waterCut : kNoTiles, 8);   // (round 16; zeros: no water)
        m_prog.Uniform4("u_pClouds", cloudsHere ? 1.0f : 0.0f, cloudsHere ? (float)light.cloudSun : -1.0f, 0.0f, 0.0f);
        m_prog.Uniform4("u_pCloudRect", light.cloudRect[0], light.cloudRect[1], std::max(light.cloudRect[2], 1e-3f), 0.0f);
        m_prog.Uniform4("u_pCloudRegion", light.cloudRegion[0], light.cloudRegion[1], light.cloudRegion[2], light.cloudRegion[3]);
        m_prog.Uniform4("u_pScreen", distOk ? 1.0f : 0.0f, light.distanceFar, m_dev->GetCaps().originBottomLeft ? 0.0f : 1.0f,
                        light.oit == 1 || light.oit == 2 ? (float)light.oit : 0.0f);
        // Every slot right before the submit (bgfx forgets a draw's textures after each submit; Direct3D 11 then reads
        // nothing): the shadow slot needs a depth texture even when unused, the renderer's stand-in.
        SamplerDesc lin; lin.clamp = true;
        m_prog.Texture("picture", pic.Valid() ? pic : m_white, lin);
        SamplerDesc cmp; cmp.clamp = true; cmp.compareLessEqual = true;
        if (light.shadowMap.Valid()) m_prog.Texture("shadowMap", light.shadowMap, cmp);
        SamplerDesc nearest; nearest.linear = false; nearest.clamp = true;
        m_prog.Texture("sceneDist", distOk ? light.distance : m_white, nearest);
        m_prog.Texture("waterDist", distOk && light.waterDistance.Valid() ? light.waterDistance : m_white, nearest);
        // (round 16: the lamps' tiles need a depth texture even when unused: the cascades' stand-in, as the shadow slot)
        if (lampsHere) m_prog.Texture("localShadowMap", light.localMap, cmp);
        else if (light.shadowMap.Valid()) m_prog.Texture("localShadowMap", light.shadowMap, cmp);
        m_prog.Texture("lightData", cloudsHere ? light.lightData : m_white, nearest);
        m_dev->SetVertexBuffer(m_corners);
        m_dev->SetIndexBuffer(m_indices);
        RenderState st;
        st.depth = RenderState::Depth::LessEqual;
        st.depthWrite = false;
        st.cull = RenderState::Cull::None;
        st.blend = added ? RenderState::Blend::Add : RenderState::Blend::Over;
        if (light.oit == 1) st.blend = RenderState::Blend::Sum;        // round 14: the weighted sums
        if (light.oit == 2) st.blend = RenderState::Blend::Multiply;   // and the share let through
        m_prog.Submit(view, st);
        drawn += b.count;
        ++m_lastBatches;
        if (lighting > 0.0f) ++m_lastLit;
        if (shadowed) ++m_lastShadowed;
        if (softness > 0.0f) ++m_lastSoft;
        if (lampsHere) ++m_lastLampShadowed;
        if (cloudsHere) ++m_lastCloudShadowed;
    }
    return drawn;
}

} // namespace okr
} // namespace okay
