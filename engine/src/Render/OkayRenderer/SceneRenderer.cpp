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
#include "okay/Render/OkayShader.hpp"
#include "okay/Core/Time.hpp"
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
#include <fstream>
#include <sstream>
#include <cmath>
#include <cstring>

namespace okay {
namespace okr {

namespace {
// Views 0..3: the sun's cascades; 4..19: the local lights' shadow tiles (SceneRenderer.hpp).
constexpr std::uint16_t kLocalViewBase = 4;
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

void ExpandMesh(const Mesh& mesh, std::vector<float>& out, std::vector<std::array<int, 3>>* slotRanges) {
    out.clear();
    if (slotRanges) slotRanges->clear();
    const bool bySlot = slotRanges && mesh.HasSlots();
    std::vector<int> order;
    if (bySlot) order = mesh.GroupBySlot().order;
    const auto& V = mesh.vertices;
    const auto& T = mesh.triangles;
    const int nv = (int)V.size();
    const bool normals = mesh.HasNormals();
    const bool uvs = !mesh.uvs.empty() && mesh.uvs.size() == V.size();
    const bool faceColors = mesh.HasFaceColors();
    const bool vertexColors = mesh.HasVertexColors();
    out.reserve(T.size() * kFloatsPerVertex);
    const std::size_t triCount = T.size() / 3;
    for (std::size_t oi = 0; oi < triCount; ++oi) {
        const std::size_t t = (bySlot ? (std::size_t)order[oi] : oi) * 3;
        if (bySlot) {
            const int slot = mesh.triSlot[t / 3];
            const int firstVert = (int)(out.size() / kFloatsPerVertex);
            if (slotRanges->empty() || slotRanges->back()[0] != slot) slotRanges->push_back({slot, firstVert, 0});
        }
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
    if (bySlot) {   // close the ranges: each runs up to the start of the next
        const int total = (int)(out.size() / kFloatsPerVertex);
        for (std::size_t r = 0; r < slotRanges->size(); ++r)
            (*slotRanges)[r][2] = (r + 1 < slotRanges->size() ? (*slotRanges)[r + 1][1] : total) - (*slotRanges)[r][1];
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
    m_contactProg.Destroy();
    m_quad.Destroy();
    m_dev.Destroy(m_white);
    m_dev.Destroy(m_out);
    m_dev.Destroy(m_depthRt);
    m_dev.Destroy(m_local);
    m_dev.Destroy(m_colorTarget);
    m_dev.Destroy(m_shadow);
    m_dev.Destroy(m_noShadow);
    for (auto& kv : m_custom) m_dev.Destroy(kv.second.prog);
    m_dev.Destroy(m_masks);   // the light-mask atlas
    for (auto& kv : m_skinMeshes) m_dev.Destroy(kv.second.vb);
    m_dev.Destroy(m_skinProg);
    m_dev.Destroy(m_skinShadowProg);
    m_skinDepthProg.Destroy();
    m_skinContactProg.Destroy();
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
    // The SKINNED variants (GPU skinning). Without them skinned meshes are drawn deformed on the CPU, as before; the
    // host asks for GPU skinning only when SupportsGpuSkinning() says so.
    {
        oshader::ProgramOptions so;
        so.defines = {{"SKINNED", 1.0f}};
        so.spirv = m_target == ShaderTarget::Spirv;
        std::string src2, path2;
        if (EngineShaderSource("lit", src2, &path2)) {
            const ProgramBinaries b = BuildProgram(src2, so, m_target, "lit.okayshader (SKINNED)");
            if (b.ok) m_skinProg = m_dev.CreateProgram(ToProgramDesc(b));
            if (!m_skinProg.Valid()) Log::Warning("[OkayRenderer] skinned lit program: ", b.ok ? m_dev.LastError() : b.error, " (skinning stays on the CPU)");
        }
        if (EngineShaderSource("shadow", src2, &path2)) {
            const ProgramBinaries b = BuildProgram(src2, so, m_target, "shadow.okayshader (SKINNED)");
            if (b.ok) m_skinShadowProg = m_dev.CreateProgram(ToProgramDesc(b));
        }
        if (!m_skinShadowProg.Valid() || !m_skinDepthProg.Build(m_dev, "lineardepth", std::string(), so.defines) ||
            !m_skinContactProg.Build(m_dev, "contactshadow", std::string(), so.defines)) {
            m_dev.Destroy(m_skinProg);   // all or nothing: a skinned mesh must look the same in every pass
            m_skinProg = ProgramHandle{};
        }
    }
    const std::uint8_t white[4] = {255, 255, 255, 255};
    TextureDesc td; td.width = td.height = 1;
    m_white = m_dev.CreateTexture(td, white);
    // The frame passes, all built now: making a program runs a device frame (to surface driver errors), which must never
    // happen in the middle of a scene's submission. One that cannot be built is reported once and left out (the frame is
    // complete without it), as the old renderers do with their RHI passes.
    auto pass = [&](bool& tried, bool& ok, const char* what, bool built, const std::string& why) {
        tried = true;
        ok = built;
        if (!ok) Log::Warning("[OkayRenderer] ", what, ": ", why.empty() ? m_dev.LastError() : why, " (left out)");
    };
    const bool quad = m_quad.Make(m_dev);
    pass(m_skyTried, m_skyOk, "sky pass", quad && m_sky.Init(m_dev), m_sky.Error());
    pass(m_postTried, m_postOk, "post chain", quad && m_post.Init(m_dev), m_post.Error());
    pass(m_particlesTried, m_particlesOk, "particle pass", m_particles.Init(m_dev), m_particles.Error());
    pass(m_depthTried, m_depthOk, "linear depth pass", m_depthProg.Build(m_dev, "lineardepth"), m_depthProg.Error());
    pass(m_contactTried, m_contactOk, "contact shadows", m_contactProg.Build(m_dev, "contactshadow"), m_contactProg.Error());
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
    const auto& stages = m_bindStage ? *m_bindStage : m_stage;
    auto st = stages.find(sampler);
    if (st == stages.end()) return;   // the program does not sample it
    UniformHandle uh;
    auto u = m_u.find(sampler);
    if (u != m_u.end()) uh = u->second;
    else if (m_bindProg.Valid()) uh = m_dev.FindUniform(m_bindProg, sampler);   // a custom surface's own picture
    if (!uh.Valid()) return;
    m_dev.SetTexture(st->second, uh, tex, s);
}

SceneRenderer::CustomLit* SceneRenderer::CustomFor(const std::string& path, bool skinned) {
    const oshader::ShaderFile sf = oshader::LoadShaderFile(path);
    CustomLit& c = m_custom[skinned ? path + "\n(skinned)" : path];
    if (c.generation == sf.generation) return c.failed ? nullptr : &c;
    if (c.prog.Valid()) m_dev.Destroy(c.prog);
    c = CustomLit{};
    c.generation = sf.generation;
    c.failed = true;
    const oshader::Compiled* comp = sf.compiled.get();
    if (!comp || !comp->ok) return nullptr;   // LoadShaderFile logged the error once
    std::ifstream f(sf.path.empty() ? path : sf.path, std::ios::binary);
    std::string litSrc, litPath;
    if (!f || !EngineShaderSource("lit", litSrc, &litPath)) return nullptr;
    std::ostringstream ss;
    ss << f.rdbuf();
    oshader::ProgramOptions opt;
    opt.surface = ss.str();
    opt.spirv = m_target == ShaderTarget::Spirv;
    if (skinned) opt.defines = {{"SKINNED", 1.0f}};
    const ProgramBinaries b = BuildProgram(litSrc, opt, m_target, path);
    if (!b.ok) { Log::Error("[OkayRenderer] custom shader ", path, ": ", b.error, " (drawn with the Standard material)"); return nullptr; }
    c.prog = m_dev.CreateProgram(ToProgramDesc(b));
    if (!c.prog.Valid()) { Log::Error("[OkayRenderer] custom shader ", path, ": ", m_dev.LastError()); return nullptr; }
    for (std::size_t i = 0; i < b.info.textures.size(); ++i) c.stage["s_" + b.info.textures[i].name] = (std::uint8_t)i;
    c.writesAlpha = b.info.surfaceWritesAlpha;
    c.failed = false;
    return &c;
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

// The spot / point / area lights' shadow tiles: one square depth atlas of ShadowPlan::kLocalGrid x kLocalGrid tiles.
bool SceneRenderer::EnsureLocalAtlas(int size) {
    if (m_local.Valid() && m_localSize == size) return true;
    m_dev.Destroy(m_local);
    RenderTargetDesc d;
    d.width = d.height = size;
    d.color = false; d.depth = true; d.depthSampled = true; d.depthFormat = TextureFormat::Depth24;
    m_local = m_dev.CreateRenderTarget(d);
    m_localSize = size;
    return m_local.Valid();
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

// The light masks (LightCookies::Store()) in one picture: 64 x 64 each, one row of the atlas per mask, the value in every
// channel; remade when the store changes size (the OpenGL renderer's mask atlas).
TextureHandle SceneRenderer::MaskAtlas() {
    const auto& st = LightCookies::Store();
    if (m_masks.Valid() && m_maskCount == st.size()) return m_masks;
    m_dev.Destroy(m_masks);
    std::vector<std::uint8_t> px((std::size_t)64 * 64 * kMaskRows * 4, 255);
    for (int r = 0; r < kMaskRows && r < (int)st.size(); ++r) {
        const LightCookie& ck = st[(std::size_t)r];
        if (ck.w <= 0 || ck.h <= 0) continue;
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) {
                float v = ck.At(x * ck.w / 64, y * ck.h / 64);
                v = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
                const std::uint8_t b = (std::uint8_t)(v * 255.0f + 0.5f);
                std::uint8_t* d = &px[(((std::size_t)r * 64 + y) * 64 + x) * 4];
                d[0] = d[1] = d[2] = d[3] = b;
            }
    }
    TextureDesc td;
    td.width = 64; td.height = 64 * kMaskRows;
    td.sampler.clamp = true;
    m_masks = m_dev.CreateTexture(td, px.data());
    m_maskCount = st.size();
    return m_masks.Valid() ? m_masks : m_white;
}

// ---- GPU skinning ----------------------------------------------------------------------------------------------------

const SkinnedMesh* SceneRenderer::GpuSkin(GameObject* go, const Mesh& mesh, bool batched) const {
    if (batched || !go || !m_skinProg.Valid()) return nullptr;
    if (go->GetComponent<Character>() != nullptr) return nullptr;   // a Character deforms on the CPU
    const SkinnedMesh* skin = go->GetComponent<SkinnedMesh>();
    if (!skin || !skin->UsesGpuSkinning() || skin->palette.empty()) return nullptr;
    if (skin->palette.size() > m_dev.GetCaps().maxTransforms) return nullptr;
    if (skin->jointIdx.size() != mesh.vertices.size() || skin->jointWt.size() != mesh.vertices.size()) return nullptr;
    return skin;
}

bool SceneRenderer::BindSkinned(const SkinnedMesh& skin, const Mesh& mesh, const Mat4* pre) {
    SkinEntry& e = m_skinMeshes[&mesh];
    e.lastUse = m_frame;
    bool same = e.vb.Valid() && e.vp == mesh.vertices.data() && e.vn == mesh.vertices.size() &&
                e.tp == mesh.triangles.data() && e.tn == mesh.triangles.size() && e.bindVersion == skin.bindVersion;
    std::uint64_t sample = 0;
    if (same) { sample = meshhash::MeshSample(mesh); same = sample == e.sampleHash; }
    if (!same) {
        m_dev.Destroy(e.vb);
        e.vb = VertexBufferHandle{};
        // The bind pose expanded as for every mesh, then four joint indices and four weights per corner, in the same
        // triangle order (an index outside the palette reads joint 0 with no weight, as the GL renderer clamps it).
        ExpandMesh(mesh, m_scratch);
        const std::size_t corners = m_scratch.size() / kFloatsPerVertex;
        std::vector<float> out;
        out.reserve(corners * (kFloatsPerVertex + 8));
        const auto& T = mesh.triangles;
        const int nv = (int)mesh.vertices.size();
        const int maxJ = (int)skin.palette.size() - 1;
        std::size_t c = 0;
        for (std::size_t t = 0; t + 2 < T.size() && c < corners; t += 3) {
            const int tri[3] = {T[t], T[t + 1], T[t + 2]};
            bool ok = true;
            for (int k = 0; k < 3; ++k) ok = ok && tri[k] >= 0 && tri[k] < nv;
            if (!ok) continue;   // ExpandMesh skipped it too
            for (int k = 0; k < 3; ++k, ++c) {
                const float* v = &m_scratch[c * kFloatsPerVertex];
                out.insert(out.end(), v, v + kFloatsPerVertex);
                const auto& ji = skin.jointIdx[(std::size_t)tri[k]];
                const auto& jw = skin.jointWt[(std::size_t)tri[k]];
                for (int j = 0; j < 4; ++j) out.push_back((float)(ji[j] < 0 ? 0 : ji[j] > maxJ ? maxJ : ji[j]));
                for (int j = 0; j < 4; ++j) out.push_back(ji[j] < 0 || ji[j] > maxJ ? 0.0f : jw[j]);
            }
        }
        VertexLayout L = SceneVertexLayout();
        L.Add(Attrib::Indices, 4).Add(Attrib::Weight, 4);
        e.vertexCount = (std::uint32_t)(out.size() / (kFloatsPerVertex + 8));
        if (e.vertexCount) e.vb = m_dev.CreateVertexBuffer(L, out.data(), e.vertexCount);
        e.vp = mesh.vertices.data(); e.vn = mesh.vertices.size();
        e.tp = mesh.triangles.data(); e.tn = mesh.triangles.size();
        e.bindVersion = skin.bindVersion;
        e.sampleHash = sample ? sample : meshhash::MeshSample(mesh);
        ++m_stats.meshUploads;
    }
    if (!e.vb.Valid()) return false;
    m_dev.SetVertexBuffer(e.vb);
    const std::size_t n = skin.palette.size();
    m_jointScratch.resize(n * 16);
    for (std::size_t j = 0; j < n; ++j) {
        const Mat4 m = pre ? *pre * skin.palette[j] : skin.palette[j];
        std::memcpy(&m_jointScratch[j * 16], m.m, sizeof(float) * 16);
    }
    m_dev.SetTransform(m_jointScratch.data(), (std::uint16_t)n);
    return true;
}

TextureHandle SceneRenderer::TextureForCb(void* self, const std::string& name) {
    return static_cast<SceneRenderer*>(self)->TextureFor(name);
}

// The vertices of one item for the next draw: a cached static buffer, or this frame's expansion of a deformed mesh.
bool SceneRenderer::BindDrawGeometry(GameObject* go, const Mesh& mesh, bool batched, const MeshEntry** entry) {
    if (entry) *entry = nullptr;
    const bool dynamic = !batched && (go->GetComponent<Character>() != nullptr || go->GetComponent<SkinnedMesh>() != nullptr);
    if (dynamic) {
        ExpandMesh(mesh, m_scratch);
        return !m_scratch.empty() && m_dev.SetTransientVertices(SceneVertexLayout(), m_scratch.data(),
                                                                 (std::uint32_t)(m_scratch.size() / kFloatsPerVertex));
    }
    const MeshEntry* e = MeshFor(mesh, false);
    if (!e) return false;
    m_dev.SetVertexBuffer(e->vb);
    if (entry) *entry = e;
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
        const SkinnedMesh* skin = GpuSkin(go, mesh, it.batched);
        PassProgram& prog = skin ? m_skinDepthProg : m_depthProg;
        if (skin ? !BindSkinned(*skin, mesh, &it.model) : !BindDrawGeometry(go, mesh, it.batched)) continue;
        const Mat4 clipVp = DeviceClip(vp, caps);
        prog.Uniform("u_ldViewProj", clipVp.m);
        prog.Uniform("u_ldModel", it.model.m);
        prog.Uniform4("u_ldEye", eye.x, eye.y, eye.z, ssao::kFar);
        RenderState st;
        st.depth = RenderState::Depth::LessEqual;
        st.cull = RenderState::Cull::None;
        prog.Submit(kDepthView, st);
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
    ExpandMesh(mesh, m_scratch, &e.slotRanges);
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
    // The asset's own levels (our gamma-correct chain, as the GL renderer uploads; just level 0 with Mipmaps off) and its
    // import Filter / Wrap / Mipmaps settings, kept for the samplers (SamplerFor).
    std::vector<Image> scratch;
    const std::vector<Image>& levels = a->UploadLevels(scratch);
    std::vector<const void*> ptrs;
    for (const Image& lv : levels) ptrs.push_back(lv.Data());
    TextureDesc td;
    td.width = a->image.Width(); td.height = a->image.Height();
    td.mipLevels = ptrs.data();
    td.mipCount = (int)ptrs.size();
    const TextureHandle t = m_dev.CreateTexture(td, a->image.Data());
    m_textures[name] = t;
    m_textureSerials[name] = a->serial;
    TextureSampling ts = TextureSamplingOf(*a);
    if (levels.size() < 2) ts.mipmaps = false;
    if (t.Valid()) m_textureSampling[t.id] = ts;
    return t;
}

// The sampler of a picture: its import Filter (point, bilinear, trilinear), Wrap and anisotropy (the GL renderer's
// ApplyTextureSampling); `pixel` (a material's Pixel filter) makes it crisp whatever the picture says.
SamplerDesc SceneRenderer::SamplerFor(TextureHandle t, bool pixel) const {
    SamplerDesc s;
    auto it = m_textureSampling.find(t.id);
    const TextureSampling ts = it != m_textureSampling.end() ? it->second : TextureSampling{};
    const bool point = pixel || ts.filter == TextureSampling::Point;
    s.linear = !point;
    s.clamp = ts.wrap == TextureSampling::Clamp;
    s.mirror = ts.wrap == TextureSampling::Mirror;
    s.mipNearest = ts.filter == TextureSampling::Bilinear;
    s.anisotropic = !point && ts.mipmaps && ts.anisotropy > 1;
    return s;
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
        for (auto it = m_skinMeshes.begin(); it != m_skinMeshes.end();) {
            if (m_frame - it->second.lastUse > 300u) { m_dev.Destroy(it->second.vb); it = m_skinMeshes.erase(it); }
            else ++it;
        }
    }

    visibility::Build(scene, vp, eye, w, h, visibility::RenderViewFovY(), ignore);
    const visibility::Frame& vis = visibility::Current();
    // Custom surfaces' programs are built (or rebuilt after an edit) before anything of this frame is submitted: making a
    // program runs a device frame to surface driver errors, which must not cut this frame in two.
    for (const visibility::Item& it : vis.items)
        if (it.mr && it.mesh && it.mr->shader == MeshRenderer::Shader::Custom)
            CustomFor(it.mr->customShader, it.go && GpuSkin(it.go, *it.mesh, it.batched) != nullptr);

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
    bool shadowOn = false, localOn = false;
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
                    const Mat4 casterModel = go->transform->LocalToWorldMatrix();
                    const SkinnedMesh* skin = GpuSkin(go, *mesh, false);
                    if (skin ? !BindSkinned(*skin, *mesh, &casterModel) : !BindDrawGeometry(go, *mesh, false)) continue;
                    const Mat4 dmvp = skin ? toDevice * plan.cascade[c].vp : toDevice * (plan.cascade[c].vp * casterModel);
                    m_dev.SetUniform(m_uShadowDepthMvp, dmvp.m);
                    RenderState st;
                    st.colorWrite = false; st.alphaWrite = false;
                    st.depth = RenderState::Depth::LessEqual;
                    st.cull = RenderState::Cull::None;   // both faces: thin and open meshes still cast
                    m_dev.SetState(st);
                    m_dev.Submit((std::uint16_t)c, skin ? m_skinShadowProg : m_shadowProg);
                    ++m_stats.shadowCasters;
                }
            }
            m_stats.cascades = (std::uint32_t)plan.cascades;
        }
        // Spot / point / area lights: one perspective tile per spot light, six per point / area light (cube faces), in
        // the local atlas (PlanShadows assigns the tiles; the OpenGL renderer's local pass). One view per tile.
        const int T = plan.tileSize, G = ShadowPlan::kLocalGrid;
        if (!plan.local.empty() && T > 0 && EnsureLocalAtlas(T * G)) {
            localOn = true;
            const auto& L = SceneLights::List();
            for (const LocalShadowGpu& ls : plan.local) {
                if (ls.light < 0 || ls.light >= (int)L.size()) continue;
                for (int f = 0; f < ls.tiles; ++f) {
                    const int t = ls.firstTile + f;
                    if (t < 0 || t >= ShadowPlan::kMaxLocalTiles) continue;
                    const std::uint16_t view = (std::uint16_t)(kLocalViewBase + t);
                    ViewDesc v;
                    v.target = m_local;
                    v.x = (t % G) * T; v.y = (t / G) * T; v.width = T; v.height = T;
                    v.clearDepth = true;
                    m_dev.SetView(view, v);
                    ++m_stats.localShadowTiles;
                    const Frustum lightFr = Frustum::FromVP(ls.vp[f]);
                    for (const auto& up : scene.Objects()) {
                        GameObject* go = up.get();
                        const MeshRenderer* cmr = nullptr;
                        const Mesh* mesh = vis.ShadowCaster(go, ignore, lightFr, &cmr);
                        if (!mesh) continue;
                        Vec3 cc; float cr;
                        if (ObjectWorldSphere(go, cmr, cc, cr) && !CasterInLightRange(L[ls.light], cc, cr)) continue;
                        const Mat4 casterModel = go->transform->LocalToWorldMatrix();
                        const SkinnedMesh* skin = GpuSkin(go, *mesh, false);
                        if (skin ? !BindSkinned(*skin, *mesh, &casterModel) : !BindDrawGeometry(go, *mesh, false)) continue;
                        const Mat4 dmvp = skin ? toDevice * ls.vp[f] : toDevice * (ls.vp[f] * casterModel);
                        m_dev.SetUniform(m_uShadowDepthMvp, dmvp.m);
                        RenderState st;
                        st.colorWrite = false; st.alphaWrite = false;
                        st.depth = RenderState::Depth::LessEqual;
                        st.cull = RenderState::Cull::None;
                        m_dev.SetState(st);
                        m_dev.Submit(view, skin ? m_skinShadowProg : m_shadowProg);
                        ++m_stats.shadowCasters;
                    }
                }
            }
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
    // Rectangle panels and light masks: half sizes, mask row + 1 (0: none) and scale, the light's axes (okay::Lighting).
    float lrect[16 * 4], lright[16 * 4], lup[16 * 4];
    std::memset(lright, 0, sizeof lright); std::memset(lup, 0, sizeof lup);
    bool anyMask = false;
    for (int i = 0; i < 16; ++i) {
        lrect[i * 4 + 0] = lrect[i * 4 + 1] = lrect[i * 4 + 3] = 0.0f;
        lrect[i * 4 + 2] = 0.0f;
        if (i >= (int)lights.size()) continue;
        const LightSample& ls = lights[(std::size_t)i];
        lrect[i * 4 + 0] = ls.halfW; lrect[i * 4 + 1] = ls.halfH;
        lrect[i * 4 + 2] = (ls.cookie >= 0 && ls.cookie < kMaskRows) ? (float)(ls.cookie + 1) : 0.0f;
        lrect[i * 4 + 3] = ls.cookieScale;
        if (lrect[i * 4 + 2] > 0.5f) anyMask = true;
        lright[i * 4 + 0] = ls.right.x; lright[i * 4 + 1] = ls.right.y; lright[i * 4 + 2] = ls.right.z;
        lup[i * 4 + 0] = ls.up.x; lup[i * 4 + 1] = ls.up.y; lup[i * 4 + 2] = ls.up.z;
    }
    const float masksU[4] = {(float)kMaskRows, 0.0f, 0.0f, 0.0f};
    const TextureHandle masksTex = anyMask ? MaskAtlas() : m_white;
    const int shadowSun = plan.sunLight >= 0 ? plan.sunLight : sunIndex;
    const LightSample* sun = (shadowSun >= 0 && shadowSun < (int)lights.size()) ? &lights[shadowSun] : nullptr;
    const Vec3 toSun = sun ? (sun->dir.Normalized() * -1.0f) : Vec3{0, 1, 0};
    const float shadowU[4] = {shadowOn ? 1.0f : 0.0f, (float)plan.cascades, (float)std::max(plan.cascadeSize, 1), std::max(ShadowSoftness(), 0.0f)};
    const float shadowSunU[4] = {(float)shadowSun, sun ? sun->shadowStrength : 1.0f, sun ? sun->shadowBias : 1.0f,
                                 ShadowDistance() > 0.0f ? ShadowDistance() : 0.0f};
    const float sunDirU[4] = {toSun.x, toSun.y, toSun.z, 0};
    const float sunSoftU[4] = {sun ? sun->shadowSoftness : 0.5f, 0, 0, 0};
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
    // Local shadow tiles: per light the first tile (-1: none), strength, bias, texel size at 1 m; per tile its matrix.
    float localM[16 * ShadowPlan::kMaxLocalTiles], localL[16 * 4];
    std::memset(localM, 0, sizeof localM);
    for (int i = 0; i < 16; ++i) { localL[i * 4] = -1.0f; localL[i * 4 + 1] = localL[i * 4 + 2] = localL[i * 4 + 3] = 0.0f; }
    if (localOn) {
        for (const LocalShadowGpu& ls : plan.local) {
            if (ls.light < 0 || ls.light >= (int)lights.size()) continue;
            localL[ls.light * 4 + 0] = (float)ls.firstTile;
            localL[ls.light * 4 + 1] = lights[ls.light].shadowStrength;
            localL[ls.light * 4 + 2] = lights[ls.light].shadowBias;
            localL[ls.light * 4 + 3] = ls.texelAt1;
            for (int f = 0; f < ls.tiles && ls.firstTile + f < ShadowPlan::kMaxLocalTiles; ++f) {
                const Mat4 m = toTexture * ls.vp[f];
                std::memcpy(&localM[(ls.firstTile + f) * 16], m.m, sizeof(float) * 16);
            }
        }
    }
    const float localAtlasU[4] = {localOn ? 1.0f : 0.0f, (float)std::max(plan.tileSize, 1), caps.originBottomLeft ? 1.0f : 0.0f, 0.0f};
    const TextureHandle localTex = m_dev.RenderTargetDepth(localOn ? m_local : m_noShadow);
    const Mat4 viewProj = toDevice * vp;
    // Flat contact shadows stand in for real ones only when the sun casts but its shadow map is not drawn (Shadows off).
    const LightSample* sunL = SceneLights::Sun();
    const bool sunCasts = !sunL || (sunL->castShadows && sunL->shadowStrength > 0.0f);
    const bool mapsWork = ShadowsEnabled() && (plan.cascades == 0 || shadowOn);
    const bool planarShadows = sunCasts && !mapsWork;
    const Vec3 lightTravel = SceneLight::Direction();
    const TextureHandle shadowTex = m_dev.RenderTargetDepth(shadowOn ? m_shadow : m_noShadow);

    for (const visibility::Item& it : vis.items) {
        GameObject* go = it.go;
        MeshRenderer* mr = it.mr;
        if (!go || !mr || !it.mesh) continue;
        const Mesh& mesh = *it.mesh;
        if (mesh.vertices.empty() || mesh.triangles.size() < 3) continue;
        const MeshEntry* entry = nullptr;
        const SkinnedMesh* gpuSkin = GpuSkin(go, mesh, it.batched);
        if (gpuSkin ? !BindSkinned(*gpuSkin, mesh, &it.model) : !BindDrawGeometry(go, mesh, it.batched, &entry)) continue;
        const Mat4 model = it.model;
        const bool unlit = mr->unlit || mr->shader == MeshRenderer::Shader::Unlit;
        float tr = 1, tg = 1, tb = 1;
        if (it.lod >= 0) if (auto* lg = go->GetComponent<LODGroup>()) lg->DebugTint(it.lod, tr, tg, tb);
        // A custom surface: its own lit program (a file that does not compile draws with the Standard material).
        CustomLit* cust = mr->shader == MeshRenderer::Shader::Custom ? CustomFor(mr->customShader, gpuSkin != nullptr) : nullptr;
        const bool custBad = mr->shader == MeshRenderer::Shader::Custom && !cust;
        const TextureHandle tex = custBad ? TextureHandle{} : TextureFor(mr->texture);
        const float alpha = mr->color.a;
        m_bindStage = cust ? &cust->stage : nullptr;
        m_bindProg = cust ? cust->prog : ProgramHandle{};
        auto prop = [&](const char* name, float x, float y = 0, float z = 0, float w = 0) {
            const float v4[4] = {x, y, z, w};
            Uniform(name, v4);
        };
        Uniform("u_object", model.m);
        Uniform("u_viewProjection", viewProj.m);
        Uniform("u_eye", eyeU);
        const float timeU[4] = {Time::ElapsedTime(), 0.0f, 0.0f, 0.0f};   // a surface's `time` (Time::ElapsedTime, as GL)
        Uniform("u_time", timeU);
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
        Uniform("u_localMatrix", localM, ShadowPlan::kMaxLocalTiles);
        Uniform("u_localShadow", localL, 16);
        Uniform("u_localAtlas", localAtlasU);
        Uniform("u_lightRect", lrect, 16);
        Uniform("u_lightRight", lright, 16);
        Uniform("u_lightUp", lup, 16);
        Uniform("u_lightMasks", masksU);
        Uniform("u_sunSoft", sunSoftU);
        // The material (the lit program's properties, uniform okp_<name>).
        prop("okp_baseColor", mr->color.r * tr, mr->color.g * tg, mr->color.b * tb);
        prop("okp_emissiveColor", mr->emissive.r, mr->emissive.g, mr->emissive.b);
        prop("okp_metalness", unlit ? 0.0f : mr->metallic);
        prop("okp_specularAmount", unlit ? 0.0f : mr->specular);
        prop("okp_glossExponent", mr->shininess);
        prop("okp_opacity", alpha);
        prop("okp_reflectivity", unlit ? 0.0f : mr->reflectivity);
        prop("okp_normalStrength", mr->normalStrength);
        prop("okp_aoStrength", mr->aoStrength);
        prop("okp_tiling", mr->tiling.x, mr->tiling.y);
        prop("okp_texOffset", mr->texOffset.x, mr->texOffset.y);
        prop("okp_unlit", unlit ? 1.0f : 0.0f);
        prop("okp_receiveShadows", mr->receiveShadows ? 1.0f : 0.0f);
        prop("okp_useAlbedoMap", tex.Valid() ? 1.0f : 0.0f);
        // The maps (MeshRenderer: normal, gloss, ambient occlusion, metallic-roughness, emission), as the GL renderer binds them.
        const TextureHandle nTex = TextureFor(mr->normalMap), gTex = TextureFor(mr->specularMap), aoTex = TextureFor(mr->aoMap);
        const TextureHandle mrTex = TextureFor(mr->metallicRoughnessMap), eTex = TextureFor(mr->emissiveMap);
        prop("okp_useNormalMap", nTex.Valid() ? 1.0f : 0.0f);
        prop("okp_useMrMap", mrTex.Valid() ? 1.0f : 0.0f);
        prop("okp_useEmissiveMap", eTex.Valid() ? 1.0f : 0.0f);
        prop("okp_useAoMap", aoTex.Valid() ? 1.0f : 0.0f);
        prop("okp_useGlossMap", gTex.Valid() ? 1.0f : 0.0f);
        prop("okp_rimGlowColor", mr->rimColor.r, mr->rimColor.g, mr->rimColor.b);
        prop("okp_rimGlowStrength", mr->rimStrength);
        // The Standard shader's modes (Unlit is handled by okp_unlit; a Custom surface draws as Standard here).
        const int mode = (int)mr->shader;
        prop("okp_shadingMode", (mode >= 2 && mode <= 8) ? (float)mode : 0.0f);
        prop("okp_toonBands", (float)mr->toonBands);
        prop("okp_gradientTop", mr->gradientTop.r, mr->gradientTop.g, mr->gradientTop.b);
        prop("okp_gradientBottom", mr->gradientBottom.r, mr->gradientBottom.g, mr->gradientBottom.b);
        // Every binding of one draw (bgfx forgets them after each submit): the material's pictures, the shadow atlases, the
        // masks, a custom surface's own, then the state and the submit. Called once, or once per material slot.
        auto drawWith = [&](TextureHandle albedo) {
            const SamplerDesc picture = SamplerFor(albedo, mr->texFilter == MeshRenderer::TexFilter::Pixel);
            prop("okp_useAlbedoMap", albedo.Valid() ? 1.0f : 0.0f);
            Bind("s_albedoMap", albedo.Valid() ? albedo : m_white, picture);
            // A map the material has not gets the white picture (every sampler a program declares is bound).
            Bind("s_normalMap", nTex.Valid() ? nTex : m_white, SamplerFor(nTex, false));
            Bind("s_glossMap", gTex.Valid() ? gTex : m_white, SamplerFor(gTex, false));
            Bind("s_aoMap", aoTex.Valid() ? aoTex : m_white, SamplerFor(aoTex, false));
            Bind("s_mrMap", mrTex.Valid() ? mrTex : m_white, SamplerFor(mrTex, false));
            Bind("s_emissiveMap", eTex.Valid() ? eTex : m_white, SamplerFor(eTex, false));
            // The shadow atlas: depth values read as they are (the program compares them itself), nearest, clamped.
            SamplerDesc depthRead;
            depthRead.clamp = true; depthRead.linear = false;
            Bind("s_shadowMap", shadowTex, depthRead);   // without the atlas: the stand-in (never read: u_shadow says off)
            Bind("s_localShadowMap", localTex, depthRead);
            SamplerDesc maskSmp; maskSmp.clamp = true;
            Bind("s_lightMasks", masksTex, maskSmp);
            if (cust) {   // the surface's own properties and pictures (MeshRenderer::shaderParams)
                const oshader::ShaderFile sf = oshader::LoadShaderFile(mr->customShader);
                if (sf.compiled && sf.compiled->ok) {
                    const std::vector<float> pv = oshader::ResolveProperties(*sf.compiled, mr->shaderParams);
                    for (std::size_t i = 0; i < sf.compiled->props.size() && i * 4 + 3 < pv.size(); ++i) {
                        const UniformHandle uh = m_dev.FindUniform(cust->prog, "okp_" + sf.compiled->props[i].name);
                        if (uh.Valid()) m_dev.SetUniform(uh, &pv[i * 4], 1);
                    }
                    for (std::size_t i = 0; i < sf.compiled->textures.size(); ++i) {
                        const std::string pic = oshader::ResolveTexture(*sf.compiled, (int)i, mr->shaderParams);
                        const TextureHandle t = pic.empty() ? TextureHandle{} : TextureFor(pic);
                        Bind(("s_" + sf.compiled->textures[i].name).c_str(), t.Valid() ? t : m_white, SamplerFor(t, false));
                    }
                }
            }
            m_bindStage = nullptr;
            m_bindProg = ProgramHandle{};
            RenderState st;
            st.depth = RenderState::Depth::LessEqual;
            if (alpha < 0.999f || (cust && cust->writesAlpha)) { st.alphaBlend = true; st.depthWrite = false; }
            st.cull = RenderState::Cull::None;   // as the GL renderer: both faces (it never culls)
            m_dev.SetState(st);
            m_dev.Submit(kColorView, cust ? cust->prog : (gpuSkin ? m_skinProg : m_prog));
        };
        if (entry && !entry->slotRanges.empty() && !mr->slotTextures.empty() && !custBad) {
            // Material slots with their own pictures (MeshRenderer::slotTextures): each slot's triangles drawn with its
            // picture, the object's own where the slot has none (the GL renderer's per-slot draw).
            for (const auto& rg : entry->slotRanges) {
                if (rg[2] <= 0) continue;
                TextureHandle want = tex;
                if (rg[0] >= 0 && rg[0] < (int)mr->slotTextures.size() && !mr->slotTextures[(std::size_t)rg[0]].empty()) {
                    const TextureHandle st = TextureFor(mr->slotTextures[(std::size_t)rg[0]]);
                    if (st.Valid()) want = st;
                }
                m_dev.SetVertexBuffer(entry->vb, (std::uint32_t)rg[1], (std::uint32_t)rg[2]);
                m_bindStage = cust ? &cust->stage : nullptr;
                m_bindProg = cust ? cust->prog : ProgramHandle{};
                drawWith(want);
            }
        } else {
            drawWith(tex);
        }
        ++m_stats.items;

        // Ground contact shadow (only without working shadow maps): the same mesh flattened onto the ground plane along
        // the light, translucent black; a strict depth test with depth writes blends overlapping triangles once.
        if (planarShadows && !go->firstPersonOnly && mr->groundShadow && mr->castShadows && mr->groundShadowStrength > 0.001f &&
            ensure(m_contactTried, m_contactOk, "contact shadows",
                   [&](std::string& why) { const bool k = m_contactProg.Build(m_dev, "contactshadow"); if (!k) why = m_contactProg.Error(); return k; }) &&
            (gpuSkin ? BindSkinned(*gpuSkin, mesh, nullptr) : BindDrawGeometry(go, mesh, it.batched))) {
            PassProgram& cp = gpuSkin ? m_skinContactProg : m_contactProg;
            const Mat4 smvp = toDevice * (vp * (Mat4::PlanarShadow(mr->groundShadowY + 0.01f, lightTravel) * model));
            cp.Uniform("u_csMvp", smvp.m);
            cp.Uniform4("u_csAlpha", mr->groundShadowStrength > 1.0f ? 1.0f : mr->groundShadowStrength);
            RenderState cs;
            cs.depth = RenderState::Depth::Less;
            cs.blend = RenderState::Blend::Alpha;
            cs.cull = RenderState::Cull::None;
            cp.Submit(kColorView, cs);
            ++m_stats.contactShadows;
        }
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
