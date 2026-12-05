// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's scene path on an okr::Device (docs/rendering/okay_renderer.md, "Stage 1"). No graphics API here.
// What it draws and in which views: SceneRenderer.hpp. Our own code; the frame plan follows the GL renderer's
// (GLRenderer.cpp RenderFrame): visibility first, then the sun's cascades (ShadowSetup.hpp), then the colour pass.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/SceneRenderer.hpp"

#include "okay/Components/Character.hpp"
#include "okay/Components/LODGroup.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/ParticleSystem.hpp"
#include "okay/Components/SkinnedMesh.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Render/Atmosphere.hpp"
#include "okay/Render/Culling.hpp"
#include "okay/Render/Lighting.hpp"
#include "okay/Render/MeshHash.hpp"
#include "okay/Render/RHI/PostChain.hpp"     // PostSettingsFor: the chain's settings from the scene, as the old renderers
#include "okay/Render/SsaoMath.hpp"           // ssao::kFar
#include "okay/Render/ShadowSetup.hpp"
#include "okay/Render/SoftwareRenderer.hpp"   // the shared texture cache, EnvSky, shadow settings, SceneAmbientColors
#include "okay/Render/TextureAsset.hpp"
#include "okay/Render/Visibility.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace okay {
namespace okr {

namespace {
// Views 0..3: the sun's cascades; 4..19: the local lights' shadow tiles (SceneRenderer.hpp).
constexpr std::uint16_t kColorView = 20;
constexpr std::uint16_t kDepthView = 21;   // linear depth for the post chain
constexpr std::uint16_t kPostView = 22;    // the post chain's first pass
constexpr int kFloatsPerVertex = 12;      // SceneVertexLayout: position 3, normal 3, uv 2, colour 4
}

void ExpandMesh(const Mesh& mesh, std::vector<float>& out) {
    out.clear();
    const auto& V = mesh.vertices;
    const auto& T = mesh.triangles;
    const int nv = (int)V.size();
    const bool normals = mesh.HasNormals();
    const bool uvs = !mesh.uvs.empty() && mesh.uvs.size() == V.size();
    const bool faceColors = mesh.HasFaceColors();
    const bool vertexColors = mesh.HasVertexColors();
    out.reserve(T.size() * kFloatsPerVertex);
    for (std::size_t t = 0; t + 2 < T.size(); t += 3) {
        const int corner[3] = {T[t], T[t + 1], T[t + 2]};
        bool ok = true;
        for (int k = 0; k < 3; ++k) ok = ok && corner[k] >= 0 && corner[k] < nv;
        if (!ok) continue;
        const Vec3& a = V[corner[0]];
        Vec3 n = Vec3::Cross(V[corner[1]] - a, V[corner[2]] - a);
        const float len = n.Magnitude();
        n = len > 1e-8f ? n * (1.0f / len) : Vec3{0, 1, 0};
        // A mesh without uv gets them projected along the face's main axis, as every renderer does.
        const float ax = std::fabs(n.x), ay = std::fabs(n.y), az = std::fabs(n.z);
        const Color face = faceColors ? mesh.triColors[t / 3] : Color{1, 1, 1, 1};
        for (int k = 0; k < 3; ++k) {
            const int vi = corner[k];
            const Vec3& p = V[vi];
            const Vec3 vn = normals ? mesh.normals[vi] : n;
            float u, v;
            if (uvs) { u = mesh.uvs[vi].x; v = mesh.uvs[vi].y; }
            else if (ax >= ay && ax >= az) { u = p.z + 0.5f; v = p.y + 0.5f; }
            else if (ay >= az) { u = p.x + 0.5f; v = p.z + 0.5f; }
            else { u = p.x + 0.5f; v = p.y + 0.5f; }
            Color c = face;
            if (vertexColors) { const Color& vc = mesh.vertexColors[vi]; c.r *= vc.r; c.g *= vc.g; c.b *= vc.b; }
            const float vert[kFloatsPerVertex] = {p.x, p.y, p.z, vn.x, vn.y, vn.z, u, v, c.r, c.g, c.b, 1.0f};
            out.insert(out.end(), vert, vert + kFloatsPerVertex);
        }
    }
}

SceneRenderer::SceneRenderer(Device& dev) : m_dev(dev) {}

SceneRenderer::~SceneRenderer() {
    for (auto& kv : m_meshes) m_dev.Destroy(kv.second.vb);
    for (auto& kv : m_textures) m_dev.Destroy(kv.second);
    m_sky.Destroy();
    m_post.Destroy();
    m_particles.Destroy();
    m_depthProg.Destroy();
    m_quad.Destroy();
    m_dev.Destroy(m_white);
    m_dev.Destroy(m_out);
    m_dev.Destroy(m_depthRt);
    m_dev.Destroy(m_local);
    m_dev.Destroy(m_target);
    m_dev.Destroy(m_shadow);
    m_dev.Destroy(m_noShadow);
    m_dev.Destroy(m_prog);
    m_dev.Destroy(m_shadowProg);
}

bool SceneRenderer::Init() {
    m_error.clear();
    m_prog = m_dev.CreateProgram(SceneProgramDesc());
    if (!m_prog.Valid()) { m_error = m_dev.LastError(); return false; }
    m_shadowProg = m_dev.CreateProgram(ShadowProgramDesc());
    if (!m_shadowProg.Valid()) { m_error = m_dev.LastError(); return false; }
    for (const UniformDecl& u : SceneProgramDesc().uniforms) m_u[u.name] = m_dev.FindUniform(m_prog, u.name);
    m_uShadowDepthMvp = m_dev.FindUniform(m_shadowProg, "u_shadowMvp");
    const std::uint8_t white[4] = {255, 255, 255, 255};
    TextureDesc td; td.width = td.height = 1;
    m_white = m_dev.CreateTexture(td, white);
    // A shadow-map stand-in for frames without the sun's atlas: OpenGL refuses a draw whose 2D and shadow samplers both
    // read texture unit 0, which an unbound shadow sampler would do.
    RenderTargetDesc sd;
    sd.width = sd.height = 4; sd.color = false; sd.depth = true; sd.depthSampled = true;
    m_noShadow = m_dev.CreateRenderTarget(sd);
    return true;
}

void SceneRenderer::Uniform(const char* name, const float* v, std::uint16_t n) {
    auto it = m_u.find(name);
    if (it != m_u.end()) m_dev.SetUniform(it->second, v, n);
}

// The colour pass's target (RGBA16F for the HDR chain, multisampled when asked) and, while the post chain runs, the RGBA8
// picture it writes (the one read back).
bool SceneRenderer::EnsureTargets(int w, int h, bool hdr, int samples, bool needOut) {
    if (!(m_target.Valid() && m_tw == w && m_th == h && m_tHdr == hdr && m_tSamples == samples)) {
        m_dev.Destroy(m_target);
        RenderTargetDesc d;
        d.width = w; d.height = h;
        d.color = true; d.depth = true;
        d.colorFormat = hdr ? TextureFormat::RGBA16F : TextureFormat::RGBA8;
        d.readBack = !hdr;                     // an HDR frame is only ever read through the chain
        d.samples = (std::uint8_t)samples;
        m_target = m_dev.CreateRenderTarget(d);
        m_tw = w; m_th = h; m_tHdr = hdr; m_tSamples = samples;
        m_dev.Destroy(m_out);
        m_out = RenderTargetHandle{};
        if (!m_target.Valid()) return false;
    }
    if (needOut && !m_out.Valid()) {
        RenderTargetDesc d;
        d.width = w; d.height = h;
        d.color = true; d.depth = false; d.readBack = true;
        m_out = m_dev.CreateRenderTarget(d);
        if (!m_out.Valid()) return false;
    }
    return true;
}

bool SceneRenderer::EnsureDepthTarget(int w, int h) {
    if (m_depthRt.Valid() && m_dw == w && m_dh == h) return true;
    m_dev.Destroy(m_depthRt);
    RenderTargetDesc d;
    d.width = w; d.height = h;
    d.color = true; d.depth = true;
    m_depthRt = m_dev.CreateRenderTarget(d);
    m_dw = w; m_dh = h;
    return m_depthRt.Valid();
}

TextureHandle SceneRenderer::TextureForCb(void* self, const std::string& name) {
    return static_cast<SceneRenderer*>(self)->TextureFor(name);
}

// The vertices of one item for the next draw: a cached static buffer, or this frame's expansion of a deformed mesh.
bool SceneRenderer::BindDrawGeometry(GameObject* go, const Mesh& mesh, bool batched) {
    const bool dynamic = !batched && (go->GetComponent<Character>() != nullptr || go->GetComponent<SkinnedMesh>() != nullptr);
    if (dynamic) {
        ExpandMesh(mesh, m_scratch);
        return !m_scratch.empty() && m_dev.SetTransientVertices(SceneVertexLayout(), m_scratch.data(),
                                                                 (std::uint32_t)(m_scratch.size() / kFloatsPerVertex));
    }
    const MeshEntry* e = MeshFor(mesh, false);
    if (!e) return false;
    m_dev.SetVertexBuffer(e->vb);
    return true;
}

// Opaque meshes as packed linear distance at half size (the post chain's ambient occlusion and depth of field read it),
// the OpenGL renderer's DrawLinearDepth: transparent and wireframe materials are left out; the far plane is "no occlusion".
void SceneRenderer::DrawLinearDepth(const Scene& scene, const Mat4& vp, const Vec3& eye, int w, int h) {
    (void)scene;
    ViewDesc v;
    v.target = m_depthRt;
    v.width = w; v.height = h;
    v.clearColor = true; v.clear[0] = 1.0f; v.clear[1] = 1.0f; v.clear[2] = 0.0f; v.clear[3] = 1.0f;
    v.clearDepth = true;
    m_dev.SetView(kDepthView, v);
    const Caps& caps = m_dev.GetCaps();
    for (const visibility::Item& it : visibility::Current().items) {
        GameObject* go = it.go;
        MeshRenderer* mr = it.mr;
        if (!go || !mr || !it.mesh || mr->wireframe || mr->color.a < 0.999f) continue;
        const Mesh& mesh = *it.mesh;
        if (mesh.vertices.empty() || mesh.triangles.size() < 3) continue;
        if (!BindDrawGeometry(go, mesh, it.batched)) continue;
        const Mat4 mvp = DeviceClip(vp * it.model, caps);
        m_depthProg.Uniform("u_ldMvp", mvp.m);
        m_depthProg.Uniform("u_ldModel", it.model.m);
        m_depthProg.Uniform4("u_ldEye", eye.x, eye.y, eye.z, ssao::kFar);
        RenderState st;
        st.depth = RenderState::Depth::LessEqual;
        st.cull = RenderState::Cull::None;
        m_depthProg.Submit(kDepthView, st);
    }
}

bool SceneRenderer::EnsureShadowAtlas(int w, int h) {
    if (m_shadow.Valid() && m_sw == w && m_sh == h) return true;
    m_dev.Destroy(m_shadow);
    RenderTargetDesc d;
    d.width = w; d.height = h;
    d.color = false; d.depth = true; d.depthSampled = true; d.depthFormat = TextureFormat::Depth24;
    m_shadow = m_dev.CreateRenderTarget(d);
    m_sw = w; m_sh = h;
    return m_shadow.Valid();
}

const SceneRenderer::MeshEntry* SceneRenderer::MeshFor(const Mesh& mesh, bool dynamic) {
    if (dynamic) return nullptr;
    MeshEntry& e = m_meshes[&mesh];
    e.lastUse = m_frame;
    bool same = e.vb.Valid() &&
        e.vp == mesh.vertices.data() && e.vn == mesh.vertices.size() &&
        e.tp == mesh.triangles.data() && e.tn == mesh.triangles.size() &&
        e.np == mesh.normals.data() && e.nn == mesh.normals.size() &&
        e.up == mesh.uvs.data() && e.un == mesh.uvs.size();
    std::uint64_t sample = 0;
    if (same) { sample = meshhash::MeshSample(mesh); same = sample == e.sampleHash; }
    if (same) return e.vertexCount ? &e : nullptr;
    m_dev.Destroy(e.vb);
    e.vb = VertexBufferHandle{};
    ExpandMesh(mesh, m_scratch);
    e.vertexCount = (std::uint32_t)(m_scratch.size() / kFloatsPerVertex);
    if (e.vertexCount) e.vb = m_dev.CreateVertexBuffer(SceneVertexLayout(), m_scratch.data(), e.vertexCount);
    e.vp = mesh.vertices.data();  e.vn = mesh.vertices.size();
    e.tp = mesh.triangles.data(); e.tn = mesh.triangles.size();
    e.np = mesh.normals.data();   e.nn = mesh.normals.size();
    e.up = mesh.uvs.data();       e.un = mesh.uvs.size();
    e.sampleHash = sample ? sample : meshhash::MeshSample(mesh);
    ++m_stats.meshUploads;
    return e.vb.Valid() ? &e : nullptr;
}

TextureHandle SceneRenderer::TextureFor(const std::string& name) {
    if (name.empty()) return {};
    const TextureAsset* a = textures::ForRender(name);
    if (!a || !a->image.Valid()) return {};
    auto it = m_textures.find(name);
    if (it != m_textures.end() && m_textureSerials[name] == a->serial) return it->second;
    if (it != m_textures.end()) m_dev.Destroy(it->second);
    TextureDesc td;
    td.width = a->image.Width(); td.height = a->image.Height();
    const TextureHandle t = m_dev.CreateTexture(td, a->image.Data());
    m_textures[name] = t;
    m_textureSerials[name] = a->serial;
    return t;
}

bool SceneRenderer::Render(const Scene& scene, const Mat4& vp, const Vec3& eye, int w, int h, const float clear[4],
                           const GameObject* ignore, std::uint8_t* rgbaTopDown, int samples) {
    m_error.clear();
    m_stats = Stats{};
    ++m_frame;
    if (!m_prog.Valid()) { m_error = "Init() did not succeed"; return false; }
    const Caps& caps = m_dev.GetCaps();
    const auto& rs = scene.renderSettings;
    if (samples < 1) samples = 1;
    if (samples > caps.maxSamples) samples = caps.maxSamples;

    // The frame passes, made on first use. One that cannot be built is reported once and left out from then on (the frame
    // is complete without it), as the old renderers do with their RHI passes.
    auto ensure = [&](bool& tried, bool& ok, const char* what, auto&& make) {
        if (tried) return ok;
        tried = true;
        std::string why;
        ok = (m_quad.Valid() || m_quad.Make(m_dev)) && make(why);
        if (!ok) Log::Error("[OkayRenderer] ", what, ": ", why.empty() ? m_dev.LastError() : why);
        return ok;
    };
    // The post chain (bloom, grading, exposure, ...) wants linear colour out of the mesh shader into a float target when
    // the filmic tone curve is on; with everything off the frame takes the plain RGBA8 path (the OpenGL renderer's rule).
    const bool chain = PostActive(rs) &&
        ensure(m_postTried, m_postOk, "post chain", [&](std::string& why) { const bool k = m_post.Init(m_dev); if (!k) why = m_post.Error(); return k; });
    const bool hdr = chain && rs.tonemap;
    if (w <= 0 || h <= 0 || !EnsureTargets(w, h, hdr, samples, chain)) {
        m_error = "the colour target could not be made: " + m_dev.LastError();
        return false;
    }
    m_stats.hdr = hdr;
    m_stats.samples = (std::uint32_t)samples;
    // Clip depth -w..w (our matrices) to the device's range; the shadow atlas' v runs the device's way.
    const float frame0[4] = {caps.homogeneousDepth ? 1.0f : 0.5f, caps.homogeneousDepth ? 0.0f : 0.5f,
                             caps.originBottomLeft ? 1.0f : -1.0f, 0.0f};

    // Forget static meshes not drawn for a while (deleted objects, replaced meshes).
    if ((m_frame % 300u) == 0u) {
        for (auto it = m_meshes.begin(); it != m_meshes.end();) {
            if (m_frame - it->second.lastUse > 300u) { m_dev.Destroy(it->second.vb); it = m_meshes.erase(it); }
            else ++it;
        }
    }

    visibility::Build(scene, vp, eye, w, h, visibility::RenderViewFovY(), ignore);
    const visibility::Frame& vis = visibility::Current();

    // ---- the lights: the gathered list, or the global sun when the scene has none (as the GL renderer does) ----------
    std::vector<LightSample> lights = SceneLights::List();
    int sunIndex = SceneLights::SunIndex();
    if (lights.empty()) {
        LightSample s;
        s.type = 0;
        s.dir = SceneLight::Direction();
        s.color = Vec3{0.85f, 0.85f, 0.85f};
        lights.push_back(s);
        sunIndex = 0;
    }
    if (lights.size() > 16) lights.resize(16);
    m_stats.lights = (std::uint32_t)lights.size();

    // ---- the sun's cascades -------------------------------------------------------------------------------------------
    ShadowPlan plan;
    bool shadowOn = false;
    if (ShadowsEnabled()) {
        const int maxTex = (int)std::min<std::uint32_t>(caps.maxTextureSize ? caps.maxTextureSize : 4096u, 8192u);
        PlanShadows(scene, vp, eye, plan, maxTex);
        const int S = plan.cascadeSize;
        if (plan.cascades > 0 && S > 0 && EnsureShadowAtlas(S * plan.cascades, S)) {
            shadowOn = true;
            for (int c = 0; c < plan.cascades; ++c) {
                ViewDesc v;
                v.target = m_shadow;
                v.x = c * S; v.y = 0; v.width = S; v.height = S;
                v.clearDepth = true;
                m_dev.SetView((std::uint16_t)c, v);
                const Frustum lightFr = Frustum::FromVP(plan.cascade[c].vp);
                for (const auto& up : scene.Objects()) {
                    GameObject* go = up.get();
                    const Mesh* mesh = vis.ShadowCaster(go, ignore, lightFr);   // the casters every GPU renderer draws
                    if (!mesh) continue;
                    const bool dynamic = go->GetComponent<Character>() != nullptr || go->GetComponent<SkinnedMesh>() != nullptr;
                    const MeshEntry* e = MeshFor(*mesh, dynamic);
                    if (dynamic) {
                        ExpandMesh(*mesh, m_scratch);
                        if (m_scratch.empty() || !m_dev.SetTransientVertices(SceneVertexLayout(), m_scratch.data(),
                                                                            (std::uint32_t)(m_scratch.size() / kFloatsPerVertex))) continue;
                    } else {
                        if (!e) continue;
                        m_dev.SetVertexBuffer(e->vb);
                    }
                    const Mat4 dmvp = plan.cascade[c].vp * go->transform->LocalToWorldMatrix();
                    m_dev.SetUniform(m_uShadowDepthMvp, dmvp.m);
                    m_dev.SetUniform(m_dev.FindUniform(m_shadowProg, "u_frame"), frame0, 1);
                    RenderState st;
                    st.colorWrite = false; st.alphaWrite = false;
                    st.depth = RenderState::Depth::LessEqual;
                    st.cull = RenderState::Cull::None;   // both faces: thin and open meshes still cast
                    m_dev.SetState(st);
                    m_dev.Submit((std::uint16_t)c, m_shadowProg);
                    ++m_stats.shadowCasters;
                }
            }
            m_stats.cascades = (std::uint32_t)plan.cascades;
        }
    }

    // ---- the colour pass ----------------------------------------------------------------------------------------------
    ViewDesc cv;
    cv.target = m_target;
    cv.width = w; cv.height = h;
    cv.clearColor = true; cv.clearDepth = true;
    for (int i = 0; i < 4; ++i) cv.clear[i] = clear ? clear[i] : 0.0f;
    cv.camera = true;   // the particles read bgfx's u_viewProj
    std::memcpy(cv.proj, vp.m, sizeof cv.proj);
    m_dev.SetView(kColorView, cv);

    // The sky first, behind everything (no depth): the procedural sky, or the Colour gradient while the chain runs.
    if (SkyPass::Wanted(scene, chain) &&
        ensure(m_skyTried, m_skyOk, "sky pass", [&](std::string& why) { const bool k = m_sky.Init(m_dev); if (!k) why = m_sky.Error(); return k; })) {
        m_sky.Draw(kColorView, scene, vp, eye, w, h, hdr, m_quad);
        m_stats.sky = true;
    }

    // Frame-wide values.
    Vec3 amb = SceneLights::AmbientColor();
    if (amb.x + amb.y + amb.z < 1e-4f) amb = Vec3{0.35f, 0.36f, 0.40f};
    Vec3 ambSky, ambGround;
    SceneAmbientColors(rs, amb, ambSky, ambGround);
    EnvSky().enabled = rs.skybox;
    EffectiveSkyColors(rs, EnvSky().top, EnvSky().horizon, EnvSky().bottom);
    const EnvSkyData& sky = EnvSky();
    float frame[16] = {frame0[0], frame0[1], frame0[2], hdr ? 1.0f : 0.0f,
                       eye.x, eye.y, eye.z, rs.tonemap ? 1.0f : 0.0f,
                       ambSky.x, ambSky.y, ambSky.z, sky.enabled ? 1.0f : 0.0f,
                       ambGround.x, ambGround.y, ambGround.z, (float)lights.size()};
    const float skyc[12] = {sky.top.x, sky.top.y, sky.top.z, 0, sky.horizon.x, sky.horizon.y, sky.horizon.z, 0,
                            sky.bottom.x, sky.bottom.y, sky.bottom.z, 0};
    const Vec3 fc = EffectiveFogColor(rs);
    const float fog[12] = {fc.x, fc.y, fc.z, FogActive(rs) ? 1.0f : 0.0f,
                           rs.fogStart, rs.fogEnd, (float)rs.fogMode, rs.fogDensity,
                           rs.fogHeight, rs.fogFalloff, 0, 0};
    float L[64 * 4];
    std::memset(L, 0, sizeof L);
    for (std::size_t i = 0; i < lights.size(); ++i) {
        const LightSample& s = lights[i];
        const Vec3 d = s.dir.Normalized();
        float* o = &L[i * 16];
        o[0] = s.pos.x; o[1] = s.pos.y; o[2] = s.pos.z; o[3] = (float)s.type;
        o[4] = d.x; o[5] = d.y; o[6] = d.z; o[7] = (float)s.falloff;
        o[8] = s.color.x; o[9] = s.color.y; o[10] = s.color.z; o[11] = s.range;
        o[12] = s.cosOuter; o[13] = s.cosInner;
        o[14] = ((int)i == (plan.sunLight >= 0 ? plan.sunLight : sunIndex)) ? 1.0f : 0.0f;
    }
    const LightSample* sun = (sunIndex >= 0 && sunIndex < (int)lights.size()) ? &lights[sunIndex] : nullptr;
    const float shadowU[8] = {(float)plan.cascades, (float)std::max(plan.cascadeSize, 1), std::max(ShadowSoftness(), 0.0f),
                              sun ? sun->shadowStrength : 1.0f,
                              sun ? sun->shadowBias : 1.0f, ShadowDistance() > 0.0f ? ShadowDistance() : 0.0f,
                              shadowOn ? 1.0f : 0.0f, sun ? sun->shadowSoftness : 0.5f};
    float casVP[16 * 4], casSphere[16], casTexel[4];
    std::memset(casVP, 0, sizeof casVP); std::memset(casSphere, 0, sizeof casSphere); std::memset(casTexel, 0, sizeof casTexel);
    for (int c = 0; c < plan.cascades && c < 4; ++c) {
        std::memcpy(&casVP[c * 16], plan.cascade[c].vp.m, sizeof(float) * 16);
        casSphere[c * 4 + 0] = plan.cascade[c].center.x; casSphere[c * 4 + 1] = plan.cascade[c].center.y;
        casSphere[c * 4 + 2] = plan.cascade[c].center.z; casSphere[c * 4 + 3] = plan.cascade[c].radius;
        casTexel[c] = plan.cascade[c].texelWorld;
    }
    const TextureHandle shadowTex = m_dev.RenderTargetDepth(shadowOn ? m_shadow : m_noShadow);

    for (const visibility::Item& it : vis.items) {
        GameObject* go = it.go;
        MeshRenderer* mr = it.mr;
        if (!go || !mr || !it.mesh) continue;
        const Mesh& mesh = *it.mesh;
        if (mesh.vertices.empty() || mesh.triangles.size() < 3) continue;
        if (!BindDrawGeometry(go, mesh, it.batched)) continue;
        const Mat4 model = it.model;
        const Mat4 mvp = vp * model;
        const bool unlit = mr->unlit || mr->shader == MeshRenderer::Shader::Unlit;
        float tr = 1, tg = 1, tb = 1;
        if (it.lod >= 0) if (auto* lg = go->GetComponent<LODGroup>()) lg->DebugTint(it.lod, tr, tg, tb);
        const TextureHandle tex = TextureFor(mr->texture);
        const float alpha = mr->color.a;
        const float mat[24] = {
            mr->color.r * tr, mr->color.g * tg, mr->color.b * tb, alpha,
            mr->emissive.r, mr->emissive.g, mr->emissive.b, unlit ? 1.0f : 0.0f,
            unlit ? 0.0f : mr->specular, mr->shininess, unlit ? 0.0f : mr->metallic, unlit ? 0.0f : mr->reflectivity,
            mr->tiling.x, mr->tiling.y, mr->texOffset.x, mr->texOffset.y,
            tex.Valid() ? 1.0f : 0.0f, mr->receiveShadows ? 1.0f : 0.0f, 0, 0,
            mr->rimColor.r, mr->rimColor.g, mr->rimColor.b, mr->rimStrength};
        Uniform("u_mvp", mvp.m);
        Uniform("u_object", model.m);
        Uniform("u_frame", frame, 4);
        Uniform("u_sky", skyc, 3);
        Uniform("u_fog", fog, 3);
        Uniform("u_mat", mat, 6);
        Uniform("u_lights", L, 64);
        Uniform("u_shadow", shadowU, 2);
        Uniform("u_casVP", casVP, 4);
        Uniform("u_casSphere", casSphere, 4);
        Uniform("u_casTexel", casTexel, 1);
        SamplerDesc picture;
        picture.linear = mr->texFilter != MeshRenderer::TexFilter::Pixel;
        m_dev.SetTexture(0, m_u["s_albedo"], tex.Valid() ? tex : m_white, picture);
        SamplerDesc cmp;
        cmp.clamp = true; cmp.compareLessEqual = true;
        m_dev.SetTexture(1, m_u["s_shadow"], shadowTex, cmp);   // without the atlas: the stand-in (never read: u_shadow says off)
        RenderState st;
        st.depth = RenderState::Depth::LessEqual;
        if (alpha < 0.999f) { st.alphaBlend = true; st.depthWrite = false; }
        st.cull = RenderState::Cull::None;   // as the GL renderer: both faces (it never culls)
        m_dev.SetState(st);
        m_dev.Submit(kColorView, m_prog);
        ++m_stats.items;
    }
    m_stats.textures = (std::uint32_t)m_textures.size();

    // ---- particles inside the frame (after the meshes, depth-tested against them) -------------------------------------
    if (m_drawParticles) {
        bool any = false;   // nothing is made for a scene without live particles
        for (const auto& up : scene.Objects()) {
            const ParticleSystem* ps = up ? up->GetComponent<ParticleSystem>() : nullptr;
            if (ps && ps->enabled && ps->AliveCount() > 0) { any = true; break; }
        }
        if (any && ensure(m_particlesTried, m_particlesOk, "particle pass",
                          [&](std::string& why) { const bool k = m_particles.Init(m_dev); if (!k) why = m_particles.Error(); return k; })) {
            m_stats.particles = (std::uint32_t)m_particles.Draw(kColorView, scene, vp, eye, hdr, ignore, &SceneRenderer::TextureForCb, this);
            m_stats.particleBatches = (std::uint32_t)m_particles.LastBatches();
        }
    }

    // ---- post-processing ----------------------------------------------------------------------------------------------
    RenderTargetHandle readFrom = m_target;
    PostTargets pt;
    pt.frame = m_target; pt.w = w; pt.h = h; pt.hdr = hdr; pt.out = m_out;
    const int hw = w / 2 > 0 ? w / 2 : 1, hh = h / 2 > 0 ? h / 2 : 1;
    auto withDepth = [&]() {
        if (!ensure(m_depthTried, m_depthOk, "linear depth pass",
                    [&](std::string& why) { const bool k = m_depthProg.Build(m_dev, "lineardepth"); if (!k) why = m_depthProg.Error(); return k; }))
            return false;
        if (!EnsureDepthTarget(hw, hh)) return false;
        DrawLinearDepth(scene, vp, eye, hw, hh);
        pt.depth = m_dev.RenderTargetColor(m_depthRt);
        pt.dw = hw; pt.dh = hh;
        return true;
    };
    PostVignetteHandled() = chain && rs.vignette + rs.vignettePulse > 0.0f;
    if (chain) {
        const rhi::PostChainSettings ps = rhi::PostSettingsFor(rs, hdr);
        if (ps.ao || ps.dof) withDepth();
        const std::uint16_t end = m_post.Apply(kPostView, pt, ps);
        if (end == kPostView) { m_error = "post chain: " + m_post.Error(); return false; }
        m_stats.postChain = true;
        m_stats.postPasses = (std::uint32_t)m_post.LastPasses();
        readFrom = m_out;
    } else {
        // Without the chain: ambient occlusion, then the glow, from the process-wide switches (View > Lighting), as the
        // old renderers. Any failure skips the effect (the frame is complete without it).
        std::uint16_t view = kPostView;
        const bool wantAo = SSAOEnabled(), wantBloom = BloomEnabled();
        if ((wantAo || wantBloom) &&
            ensure(m_postTried, m_postOk, "post chain", [&](std::string& why) { const bool k = m_post.Init(m_dev); if (!k) why = m_post.Error(); return k; })) {
            if (wantAo && withDepth()) {
                view = m_post.ApplyAo(view, pt, SSAORadius(), SSAOStrength(), 1.0f, ssao::kFar);
                m_stats.postPasses += (std::uint32_t)m_post.LastPasses();
            }
            if (wantBloom) {
                view = m_post.ApplyBloom(view, pt, BloomThreshold(), BloomIntensity());
                m_stats.postPasses += (std::uint32_t)m_post.LastPasses();
            }
        }
    }

    // Draw and copy the picture back (the device runs the frames this takes).
    if (!m_dev.ReadRenderTarget(readFrom, rgbaTopDown)) { m_error = m_dev.LastError(); return false; }
    if (m_dev.Failed()) { m_error = m_dev.LastError(); return false; }
    return true;
}

} // namespace okr
} // namespace okay
