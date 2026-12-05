// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's scene path on an okr::Device (docs/rendering/okay_renderer.md, "Stage 1"). No graphics API here.
// What it draws and in which views: SceneRenderer.hpp. Our own code; the frame plan follows the GL renderer's
// (GLRenderer.cpp RenderFrame): visibility first, then the sun's cascades (ShadowSetup.hpp), then the colour pass.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/SceneRenderer.hpp"
#include "okay/Render/OkayRenderer/EngineShaders.hpp"
#include "okay/Render/OkayRenderer/ShaderCache.hpp"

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
constexpr int kFloatsPerVertex = kSceneFloatsPerVertex;   // SceneVertexLayout: position 3, normal 3, tangent 3, uv 2, colour 4

// The engine's clip space (OpenGL's: z from -w to w) to the device's: 0..w where the device wants it (Caps::homogeneousDepth).
Mat4 DeviceClip(const Caps& caps) {
    Mat4 r;
    if (!caps.homogeneousDepth) { r.m[10] = 0.5f; r.m[14] = 0.5f; }
    return r;
}
// Clip space of a cascade to its shadow-map (u, v, depth), each 0..1: u = x/2 + 1/2, depth = z/2 + 1/2 (what the depth
// pass stores on every backend), v = y/2 + 1/2 where texture row 0 is the bottom (OpenGL), else 1/2 - y/2.
Mat4 ShadowTexture(const Caps& caps) {
    Mat4 b;
    b.m[0] = 0.5f; b.m[12] = 0.5f;
    b.m[5] = caps.originBottomLeft ? 0.5f : -0.5f; b.m[13] = 0.5f;
    b.m[10] = 0.5f; b.m[14] = 0.5f;
    return b;
}
}

VertexLayout SceneVertexLayout() {
    VertexLayout l;
    l.Add(Attrib::Position, 3).Add(Attrib::Normal, 3).Add(Attrib::Tangent, 3).Add(Attrib::TexCoord0, 2).Add(Attrib::Color0, 4);
    return l;
}

ProgramBinaries BuildSceneProgram(const char* name, ShaderTarget target) {
    std::string src, path;
    if (!EngineShaderSource(name, src, &path)) {
        ProgramBinaries b;
        b.error = std::string("no engine program '") + name + "'";
        return b;
    }
    return BuildProgram(src, oshader::ProgramOptions(), target, path.empty() ? std::string(name) + ".okayshader (built in)" : path);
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
        // The uv of the three corners (as below), then the face tangent: the direction u grows along the face.
        float tu[3], tv[3];
        for (int k = 0; k < 3; ++k) {
            const Vec3& p = V[corner[k]];
            if (uvs) { tu[k] = mesh.uvs[corner[k]].x; tv[k] = mesh.uvs[corner[k]].y; }
            else if (ax >= ay && ax >= az) { tu[k] = p.z + 0.5f; tv[k] = p.y + 0.5f; }
            else if (ay >= az) { tu[k] = p.x + 0.5f; tv[k] = p.z + 0.5f; }
            else { tu[k] = p.x + 0.5f; tv[k] = p.y + 0.5f; }
        }
        const Vec3 e1 = V[corner[1]] - a, e2 = V[corner[2]] - a;
        const float du1 = tu[1] - tu[0], dv1 = tv[1] - tv[0], du2 = tu[2] - tu[0], dv2 = tv[2] - tv[0];
        const float det = du1 * dv2 - du2 * dv1;
        Vec3 tan = std::fabs(det) > 1e-12f ? (e1 * dv2 - e2 * dv1) * (1.0f / det) : e1;
        const float tl = tan.Magnitude();
        tan = tl > 1e-8f ? tan * (1.0f / tl) : Vec3{1, 0, 0};
        for (int k = 0; k < 3; ++k) {
            const int vi = corner[k];
            const Vec3& p = V[vi];
            const Vec3 vn = normals ? mesh.normals[vi] : n;
            const float u = tu[k], v = tv[k];
            Color c = face;
            if (vertexColors) { const Color& vc = mesh.vertexColors[vi]; c.r *= vc.r; c.g *= vc.g; c.b *= vc.b; }
            const float vert[kFloatsPerVertex] = {p.x, p.y, p.z, vn.x, vn.y, vn.z, tan.x, tan.y, tan.z, u, v, c.r, c.g, c.b, 1.0f};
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
    m_dev.Destroy(m_colorTarget);
    m_dev.Destroy(m_shadow);
    m_dev.Destroy(m_noShadow);
    m_dev.Destroy(m_prog);
    m_dev.Destroy(m_shadowProg);
}

// Make (or replace) one of the two programs on the device from built containers. The old program stays when the new
// one is refused.
bool SceneRenderer::MakeProgram(int which, const ProgramBinaries& b) {
    if (!b.ok) { m_error = b.error; return false; }
    const ProgramDesc desc = ToProgramDesc(b);
    const ProgramHandle h = m_dev.CreateProgram(desc);
    if (!h.Valid()) { m_error = m_dev.LastError(); return false; }
    if (which == 0) {
        m_dev.Destroy(m_prog);
        m_prog = h;
        m_u.clear();
        for (const UniformDecl& u : desc.uniforms) m_u[u.name] = m_dev.FindUniform(h, u.name);
        m_stage.clear();
        for (std::size_t i = 0; i < b.info.textures.size(); ++i) m_stage["s_" + b.info.textures[i].name] = (std::uint8_t)i;
    } else {
        m_dev.Destroy(m_shadowProg);
        m_shadowProg = h;
        m_uShadowDepthMvp = m_dev.FindUniform(h, "u_shadowMvp");
    }
    return true;
}

bool SceneRenderer::Init() {
    m_error.clear();
    if (!ShaderTargetFor(m_dev.GetCaps().backend, m_target)) { m_error = std::string(BackendName(m_dev.GetCaps().backend)) + " takes no bgfx shaders"; return false; }
    const char* names[2] = {"lit", "shadow"};
    std::string src, path;
    if (EngineShaderSource("lit", src, &path) && !path.empty()) {
        // OKAY_SHADER_DIR holds the programs: build them through the hot-reload library.
        m_library = std::make_unique<ShaderLibrary>(m_target);
        for (int i = 0; i < 2; ++i) {
            std::string s2, p2;
            if (!EngineShaderSource(names[i], s2, &p2)) { m_error = std::string("no engine program '") + names[i] + "'"; return false; }
            if (p2.empty()) { m_libId[i] = -1; if (!MakeProgram(i, BuildSceneProgram(names[i], m_target))) return false; continue; }
            m_libId[i] = m_library->Load(ProgramRequest{p2, "", {}});
            const ShaderLibrary::Program* p = m_library->Get(m_libId[i]);
            if (!p || !p->binaries.ok) { m_error = p ? p->error : "no program"; return false; }
            if (!MakeProgram(i, p->binaries)) return false;
        }
        m_library->OnSwap([this](int id, const ShaderLibrary::Program& p) {
            for (int i = 0; i < 2; ++i)
                if (id == m_libId[i] && MakeProgram(i, p.binaries)) ++m_stats.shaderReloads;
        });
    } else {
        for (int i = 0; i < 2; ++i)
            if (!MakeProgram(i, BuildSceneProgram(names[i], m_target))) return false;
    }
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
    if (it != m_u.end() && it->second.Valid()) m_dev.SetUniform(it->second, v, n);
}

void SceneRenderer::Bind(const char* sampler, TextureHandle tex, const SamplerDesc& s) {
    auto st = m_stage.find(sampler);
    auto u = m_u.find(sampler);
    if (st == m_stage.end() || u == m_u.end()) return;   // the program does not sample it
    m_dev.SetTexture(st->second, u->second, tex, s);
}

// The colour pass's target (RGBA16F for the HDR chain, multisampled when asked) and, while the post chain runs, the RGBA8
// picture it writes (the one read back).
bool SceneRenderer::EnsureTargets(int w, int h, bool hdr, int samples, bool needOut) {
    if (!(m_colorTarget.Valid() && m_tw == w && m_th == h && m_tHdr == hdr && m_tSamples == samples)) {
        m_dev.Destroy(m_colorTarget);
        RenderTargetDesc d;
        d.width = w; d.height = h;
        d.color = true; d.depth = true;
        d.colorFormat = hdr ? TextureFormat::RGBA16F : TextureFormat::RGBA8;
        d.readBack = !hdr;                     // an HDR frame is only ever read through the chain
        d.samples = (std::uint8_t)samples;
        m_colorTarget = m_dev.CreateRenderTarget(d);
        m_tw = w; m_th = h; m_tHdr = hdr; m_tSamples = samples;
        m_dev.Destroy(m_out);
        m_out = RenderTargetHandle{};
        if (!m_colorTarget.Valid()) return false;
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
    if (m_library) m_library->Poll(250);   // OKAY_SHADER_DIR: an edited program is built again and replaces the old one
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
    // Our matrices are OpenGL's (clip z from -w to w): the device's depth range is folded into them here, so the programs
    // are the same text on every backend.
    const Mat4 toDevice = DeviceClip(caps);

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
                    const Mat4 dmvp = toDevice * (plan.cascade[c].vp * go->transform->LocalToWorldMatrix());
                    m_dev.SetUniform(m_uShadowDepthMvp, dmvp.m);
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
    cv.target = m_colorTarget;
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
    // The lit program's frame-wide uniforms (lit.okayshader lists them).
    const float eyeU[4] = {eye.x, eye.y, eye.z, 0.0f};
    const float frameU[4] = {rs.tonemap ? 1.0f : 0.0f, hdr ? 1.0f : 0.0f, sky.enabled ? 1.0f : 0.0f, 0.0f};
    const float ambSkyU[4] = {ambSky.x, ambSky.y, ambSky.z, 0}, ambGroundU[4] = {ambGround.x, ambGround.y, ambGround.z, 0};
    const float skyTop[4] = {sky.top.x, sky.top.y, sky.top.z, 0}, skyHor[4] = {sky.horizon.x, sky.horizon.y, sky.horizon.z, 0},
                skyBot[4] = {sky.bottom.x, sky.bottom.y, sky.bottom.z, 0};
    const Vec3 fc = EffectiveFogColor(rs);
    const float fogColor[4] = {fc.x, fc.y, fc.z, FogActive(rs) ? 1.0f : 0.0f};
    const float fogParams[4] = {rs.fogStart, rs.fogEnd, rs.fogDensity, (float)rs.fogMode};
    const float fogHeight[4] = {rs.fogHeight, rs.fogFalloff, 0, 0};
    const float lightCount[4] = {(float)lights.size(), 0, 0, 0};
    float lpos[16 * 4], ldir[16 * 4], lcol[16 * 4], lcone[16 * 4];
    std::memset(lpos, 0, sizeof lpos); std::memset(ldir, 0, sizeof ldir); std::memset(lcol, 0, sizeof lcol); std::memset(lcone, 0, sizeof lcone);
    for (std::size_t i = 0; i < lights.size(); ++i) {
        const LightSample& ls = lights[i];
        const Vec3 d = ls.dir.Normalized();
        lpos[i * 4 + 0] = ls.pos.x; lpos[i * 4 + 1] = ls.pos.y; lpos[i * 4 + 2] = ls.pos.z; lpos[i * 4 + 3] = (float)ls.type;
        ldir[i * 4 + 0] = d.x; ldir[i * 4 + 1] = d.y; ldir[i * 4 + 2] = d.z; ldir[i * 4 + 3] = ls.range;
        lcol[i * 4 + 0] = ls.color.x; lcol[i * 4 + 1] = ls.color.y; lcol[i * 4 + 2] = ls.color.z; lcol[i * 4 + 3] = (float)ls.falloff;
        lcone[i * 4 + 0] = ls.cosOuter; lcone[i * 4 + 1] = ls.cosInner;
    }
    const int shadowSun = plan.sunLight >= 0 ? plan.sunLight : sunIndex;
    const LightSample* sun = (shadowSun >= 0 && shadowSun < (int)lights.size()) ? &lights[shadowSun] : nullptr;
    const Vec3 toSun = sun ? (sun->dir.Normalized() * -1.0f) : Vec3{0, 1, 0};
    const float shadowU[4] = {shadowOn ? 1.0f : 0.0f, (float)plan.cascades, (float)std::max(plan.cascadeSize, 1), std::max(ShadowSoftness(), 0.0f)};
    const float shadowSunU[4] = {(float)shadowSun, sun ? sun->shadowStrength : 1.0f, sun ? sun->shadowBias : 1.0f,
                                 ShadowDistance() > 0.0f ? ShadowDistance() : 0.0f};
    const float sunDirU[4] = {toSun.x, toSun.y, toSun.z, 0};
    float casM[16 * 4], casSphere[16], casInfo[16];
    std::memset(casM, 0, sizeof casM); std::memset(casSphere, 0, sizeof casSphere); std::memset(casInfo, 0, sizeof casInfo);
    const Mat4 toTexture = ShadowTexture(caps);
    for (int c = 0; c < plan.cascades && c < 4; ++c) {
        const Mat4 m = toTexture * plan.cascade[c].vp;   // world -> the cascade's (u, v, depth)
        std::memcpy(&casM[c * 16], m.m, sizeof(float) * 16);
        casSphere[c * 4 + 0] = plan.cascade[c].center.x; casSphere[c * 4 + 1] = plan.cascade[c].center.y;
        casSphere[c * 4 + 2] = plan.cascade[c].center.z; casSphere[c * 4 + 3] = plan.cascade[c].radius;
        casInfo[c * 4] = plan.cascade[c].texelWorld;
    }
    const Mat4 viewProj = toDevice * vp;
    const TextureHandle shadowTex = m_dev.RenderTargetDepth(shadowOn ? m_shadow : m_noShadow);

    for (const visibility::Item& it : vis.items) {
        GameObject* go = it.go;
        MeshRenderer* mr = it.mr;
        if (!go || !mr || !it.mesh) continue;
        const Mesh& mesh = *it.mesh;
        if (mesh.vertices.empty() || mesh.triangles.size() < 3) continue;
        if (!BindDrawGeometry(go, mesh, it.batched)) continue;
        const Mat4 model = it.model;
        const bool unlit = mr->unlit || mr->shader == MeshRenderer::Shader::Unlit;
        float tr = 1, tg = 1, tb = 1;
        if (it.lod >= 0) if (auto* lg = go->GetComponent<LODGroup>()) lg->DebugTint(it.lod, tr, tg, tb);
        const TextureHandle tex = TextureFor(mr->texture);
        const float alpha = mr->color.a;
        auto prop = [&](const char* name, float x, float y = 0, float z = 0, float w = 0) {
            const float v4[4] = {x, y, z, w};
            Uniform(name, v4);
        };
        Uniform("u_object", model.m);
        Uniform("u_viewProjection", viewProj.m);
        Uniform("u_eye", eyeU);
        Uniform("u_frame", frameU);
        Uniform("u_ambientSky", ambSkyU);
        Uniform("u_ambientGround", ambGroundU);
        Uniform("u_skyTop", skyTop);
        Uniform("u_skyHorizon", skyHor);
        Uniform("u_skyBottom", skyBot);
        Uniform("u_fogColor", fogColor);
        Uniform("u_fogParams", fogParams);
        Uniform("u_fogHeight", fogHeight);
        Uniform("u_lightCount", lightCount);
        Uniform("u_lightPos", lpos, 16);
        Uniform("u_lightDir", ldir, 16);
        Uniform("u_lightColor", lcol, 16);
        Uniform("u_lightCone", lcone, 16);
        Uniform("u_shadow", shadowU);
        Uniform("u_shadowSun", shadowSunU);
        Uniform("u_sunDir", sunDirU);
        Uniform("u_cascadeMatrix", casM, 4);
        Uniform("u_cascadeSphere", casSphere, 4);
        Uniform("u_cascadeInfo", casInfo, 4);
        // The material (the lit program's properties, uniform okp_<name>).
        prop("okp_baseColor", mr->color.r * tr, mr->color.g * tg, mr->color.b * tb);
        prop("okp_emissiveColor", mr->emissive.r, mr->emissive.g, mr->emissive.b);
        prop("okp_metalness", unlit ? 0.0f : mr->metallic);
        prop("okp_specularAmount", unlit ? 0.0f : mr->specular);
        prop("okp_glossExponent", mr->shininess);
        prop("okp_opacity", alpha);
        prop("okp_reflectivity", unlit ? 0.0f : mr->reflectivity);
        prop("okp_normalStrength", 1.0f);
        prop("okp_aoStrength", 1.0f);
        prop("okp_tiling", mr->tiling.x, mr->tiling.y);
        prop("okp_texOffset", mr->texOffset.x, mr->texOffset.y);
        prop("okp_unlit", unlit ? 1.0f : 0.0f);
        prop("okp_receiveShadows", mr->receiveShadows ? 1.0f : 0.0f);
        prop("okp_useAlbedoMap", tex.Valid() ? 1.0f : 0.0f);
        prop("okp_useNormalMap", 0.0f);
        prop("okp_useMrMap", 0.0f);
        prop("okp_useEmissiveMap", 0.0f);
        prop("okp_useAoMap", 0.0f);
        prop("okp_rimGlowColor", mr->rimColor.r, mr->rimColor.g, mr->rimColor.b);
        prop("okp_rimGlowStrength", mr->rimStrength);
        SamplerDesc picture;
        picture.linear = mr->texFilter != MeshRenderer::TexFilter::Pixel;
        Bind("s_albedoMap", tex.Valid() ? tex : m_white, picture);
        // The maps the scene does not feed yet get the white picture (every sampler a program declares is bound).
        for (const char* blank : {"s_normalMap", "s_mrMap", "s_emissiveMap", "s_aoMap"}) Bind(blank, m_white, SamplerDesc{});
        // The shadow atlas: depth values read as they are (the program compares them itself), nearest, clamped.
        SamplerDesc depthRead;
        depthRead.clamp = true; depthRead.linear = false;
        Bind("s_shadowMap", shadowTex, depthRead);   // without the atlas: the stand-in (never read: u_shadow says off)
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
    RenderTargetHandle readFrom = m_colorTarget;
    PostTargets pt;
    pt.frame = m_colorTarget; pt.w = w; pt.h = h; pt.hdr = hdr; pt.out = m_out;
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
