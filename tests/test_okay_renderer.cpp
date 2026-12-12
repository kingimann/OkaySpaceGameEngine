// OkayRenderer (docs/rendering/okay_renderer.md), headless: the backend choice and its fallback, the OKAY_RENDERER
// override, the scene path on bgfx's Noop renderer (every call accepted, nothing drawn: the API and
// the frame logic), the software renderer as the fallback, and the C interface. Pixels on a real API: okay_renderer_gl.
#include "test_framework.hpp"
#include "test_sandbox.hpp"
#include "renderer_box_scene.hpp"
#include "island_scene.hpp"
#include "okay/Render/OkayRenderer/OkayRenderer.hpp"
#include "okay/Render/OkayRenderer/OkayRendererC.h"
#include "okay/Render/OkayRenderer/SceneRenderer.hpp"
#include "okay/Render/OkayRenderer/Sky.hpp"
#include "okay/Core/DisplaySettings.hpp"
#include "okay/Components/WorldStreamer.hpp"
#include "okay/Components/LODGroup.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/Camera.hpp"
#include "okay/Components/Occluder.hpp"
#include "okay/Components/Decal.hpp"
#include "okay/Components/SkinnedMesh.hpp"
#include "okay/Components/Character.hpp"
#include "okay/Components/Water.hpp"
#include "okay/Components/Light.hpp"
#include "okay/Components/ParticleSystem.hpp"
#include "okay/Render/RHI/ParticlePass.hpp"
#include "okay/Render/OkayRenderer/ShaderCompile.hpp"
#include "okay/Render/OkayRenderer/RayTracing.hpp"
#include "okay/Render/ModelImport.hpp"
#include "okay/Render/OkayRenderer/Pbr.hpp"
#include "okay/Render/OkayRenderer/CameraEffects.hpp"
#include "okay/Render/DofMath.hpp"
#include "okay/Render/Atmosphere.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <type_traits>
#include <fstream>
#include "okay/Render/OkayRenderer/Textures.hpp"
#include "okay/Optimize/MipBudget.hpp"
#include "okay/Render/SoftwareRenderer.hpp"
#include "okay/Texture/Bc.hpp"
#include "okay/Texture/Mip.hpp"
#include "okay/Texture/Texture.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace okay;
using namespace okay::okr;

namespace {
// The end of a glTF file with one triangle (0,0,0) (1,0,0) (0,1,0) in an inline buffer: its accessor, view and buffer.
const std::string kOneTriangleGltfData =
    "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\",\"min\":[0,0,0],\"max\":[1,1,0]}],"
    "\"bufferViews\":[{\"buffer\":0,\"byteLength\":36}],"
    "\"buffers\":[{\"byteLength\":36,\"uri\":\"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA\"}]}";
void SetEnv(const char* k, const char* v) {
#if defined(_WIN32)
    _putenv_s(k, v ? v : "");
#else
    if (v) setenv(k, v, 1); else unsetenv(k);
#endif
}
bool Has(const std::vector<Backend>& v, Backend b) { for (Backend x : v) if (x == b) return true; return false; }
}

// A scene's last steps for the scene-path tests: a sun, Start / Update, the lights gathered.
static void SunAndStart(Scene& s) {
    s.CreateGameObject("Sun")->AddComponent<Light>();
    s.Start(); s.Update(0.0f);
    ApplySceneLight(s);
}
// The test camera: 50 degrees, 4:3, looking at the origin from `eye`.
static Mat4 TestView(const Vec3& eye) {
    return Mat4::Perspective(50.0f, 4.0f / 3.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
}

// A streaming cell behind the test camera: six crates of different meshes (`salt` makes their content new to the device)
// under one root, 250 units behind the eye (past the shadows' reach; they cast none, so only the camera would see them),
// and a cube in front. `front` looks at the cube, `back` at the crates.
struct CellBehind { GameObject* cell = nullptr; Vec3 eye; Mat4 front, back; };
static CellBehind BuildCellBehind(Scene& ps, int salt) {
    CellBehind out;
    out.cell = ps.CreateGameObject("Cell");
    for (int i = 0; i < 6; ++i) {
        GameObject* go = ps.CreateGameObject("Crate");
        auto* cmr = go->AddComponent<MeshRenderer>();
        cmr->mesh = Mesh::Sphere(0.4f, 24);
        for (Vec3& v : cmr->mesh.vertices) v.y += 0.001f * (float)(salt + i);
        cmr->castShadows = false;
        go->transform->SetParent(out.cell->transform);
        go->transform->localPosition = Vec3{(float)i * 4.0f - 10.0f, 0.0f, -250.0f};
    }
    GameObject* here = ps.CreateGameObject("Here");
    here->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
    here->transform->localPosition = Vec3{0, 0, 10};
    SunAndStart(ps);
    out.eye = Vec3{0, 2, 5};
    out.front = Mat4::Perspective(50.0f, 4.0f / 3.0f, 0.1f, 400.0f) * Mat4::LookAt(out.eye, Vec3{0, 0, 10}, Vec3{0, 1, 0});
    out.back = Mat4::Perspective(50.0f, 4.0f / 3.0f, 0.1f, 400.0f) * Mat4::LookAt(out.eye, Vec3{0, 0, -250}, Vec3{0, 1, 0});
    return out;
}

int main() {
    RUN_SUITE("okay_renderer");
    SetEnv("OKAY_RENDERER", nullptr);   // the developer's own setting must not decide these results

    TEST_STEP("dynamic resolution: the render scale settles on a fixed load and steps down under a load spike");
    {
        // A modelled frame: 4 ms that do not depend on the size, plus 20 ms for every full-size frame's pixels (time
        // proportional to scale^2), with a little noise; the target 16.7 ms. The scale that just fits: sqrt(12.7 / 20) = 0.80.
        UpscaleSettings us;
        us.dynamic = true;
        us.targetMs = 16.7f;
        RenderScaleController ctl;
        std::uint32_t seed = 7u;
        auto noise = [&]() { seed = seed * 1664525u + 1013904223u; return ((double)(seed >> 8) / 16777216.0 - 0.5) * 0.6; };   // +/- 0.3 ms
        double load = 20.0, last = 0.0;
        int changesLate = 0, overLate = 0;
        float lateMin = 1.0f, lateMax = 0.0f;
        for (int f = 0; f < 400; ++f) {
            const float sc = ctl.Scale();
            const double ms = 4.0 + load * (double)sc * sc + noise();
            const int before = ctl.Changes();
            ctl.Update(ms, us);
            if (f >= 200) { changesLate += ctl.Changes() - before; overLate += ms > us.targetMs * 1.05 ? 1 : 0; lateMin = std::min(lateMin, sc); lateMax = std::max(lateMax, sc); }
            last = ms;
        }
        std::printf("  fixed load: settled at %.2f (frames 200-400 between %.2f and %.2f, %d changes, %d frames over 5 %% above the"
                    " target), last frame %.1f ms, %d changes in all\n", ctl.Scale(), lateMin, lateMax, changesLate, overLate, last, ctl.Changes());
        CHECK(changesLate == 0);                       // no oscillation once settled
        CHECK(lateMin >= 0.7f && lateMax <= 0.8f);     // at or just under the scale that fits
        CHECK(overLate == 0);
        // The spike: the size-dependent cost doubles for 120 frames (sqrt(12.7 / 40) = 0.56 fits), then goes back.
        const float settled = ctl.Scale();
        load = 40.0;
        int framesToStep = -1, overDuring = 0;
        for (int f = 0; f < 120; ++f) {
            const float sc = ctl.Scale();
            const double ms = 4.0 + load * (double)sc * sc + noise();
            ctl.Update(ms, us);
            if (framesToStep < 0 && ctl.Scale() < settled) framesToStep = f + 1;
            if (f >= 40) overDuring += ms > us.targetMs * 1.05 ? 1 : 0;
        }
        const float spiked = ctl.Scale();
        load = 20.0;
        for (int f = 0; f < 200; ++f) { const float sc = ctl.Scale(); ctl.Update(4.0 + load * (double)sc * sc + noise(), us); }
        std::printf("  load spike: stepped down after %d frames to %.2f (over the target by 5 %% in %d of frames 40-120); back up to %.2f"
                    " when the load went back\n", framesToStep, spiked, overDuring, ctl.Scale());
        CHECK(framesToStep > 0 && framesToStep <= 6);
        CHECK(spiked <= 0.6f && spiked >= 0.5f);
        CHECK(overDuring == 0);
        CHECK(ctl.Scale() >= 0.7f);
        // The jitter cycle and the drawn size.
        int rw = 0, rh = 0;
        DrawnSize(1920, 1080, 0.5f, rw, rh);
        CHECK(rw == 960 && rh == 540);
        DrawnSize(1280, 720, 1.0f, rw, rh);
        CHECK(rw == 1280 && rh == 720);
        DrawnSize(101, 55, 0.67f, rw, rh);
        CHECK(rw == 68 && rh == 37);
        CHECK(JitterFramesFor(8, 1.0f) == 8 && JitterFramesFor(8, 0.5f) == 32 && JitterFramesFor(8, 0.25f) == 64);
    }

    TEST_STEP("backend names and the request");
    {
        Backend b;
        CHECK(ParseBackend("d3d11", b) && b == Backend::Direct3D11);
        CHECK(ParseBackend("D3D12", b) && b == Backend::Direct3D12);
        CHECK(ParseBackend(" Vulkan ", b) && b == Backend::Vulkan);
        CHECK(ParseBackend("gl", b) && b == Backend::OpenGL);
        CHECK(ParseBackend("opengl", b) && b == Backend::OpenGL);
        CHECK(ParseBackend("metal", b) && b == Backend::Metal);
        CHECK(ParseBackend("software", b) && b == Backend::Software);
        CHECK(ParseBackend("cpu", b) && b == Backend::Software);
        CHECK(ParseBackend("noop", b) && b == Backend::Noop);
        CHECK(ParseBackend("auto", b) && b == Backend::Auto);
        CHECK(!ParseBackend("directx9", b));
        CHECK(!ParseBackend("", b));
        CHECK(!ParseBackend(nullptr, b));
    }

    TEST_STEP("the order Auto tries, per OS");
    {
        const auto win = CandidateOrder(Backend::Auto, Os::Windows);
        CHECK(win.size() == 5 && win[0] == Backend::Direct3D11 && win[1] == Backend::Direct3D12 && win[2] == Backend::Vulkan &&
              win[3] == Backend::OpenGL && win[4] == Backend::Software);
        const auto lin = CandidateOrder(Backend::Auto, Os::Linux);
        CHECK(lin.size() == 3 && lin[0] == Backend::OpenGL && lin[1] == Backend::Vulkan && lin[2] == Backend::Software);
        const auto mac = CandidateOrder(Backend::Auto, Os::MacOS);
        CHECK(mac.size() == 2 && mac[0] == Backend::Metal && mac.back() == Backend::Software);
        CHECK(!Has(CandidateOrder(Backend::Auto, Os::Linux), Backend::Direct3D11));
        const auto named = CandidateOrder(Backend::Vulkan, Os::Windows);
        CHECK(named.size() == 2 && named[0] == Backend::Vulkan && named[1] == Backend::Software);
        CHECK(CandidateOrder(Backend::Software, Os::Linux).size() == 1);
        const auto noop = CandidateOrder(Backend::Noop, Os::Linux);
        CHECK(noop.size() == 1 && noop[0] == Backend::Noop);   // tests ask for Noop and nothing else
    }

    TEST_STEP("capability check");
    {
        Caps c;
        c.backend = Backend::OpenGL; c.shaderLanguage = ShaderLanguage::Glsl430;
        c.maxTextureSize = 16384; c.maxViews = 256; c.maxTextureSamplers = 16;
        CHECK(CheckCaps(c).empty());
        Caps small = c; small.maxTextureSize = 1024;
        CHECK(!CheckCaps(small).empty());
        Caps views = c; views.maxViews = 32;   // the stage-2 frame uses up to 64 views
        CHECK(!CheckCaps(views).empty());
        Caps vk = c; vk.backend = Backend::Vulkan; vk.shaderLanguage = ShaderLanguage::SpirV;
        CHECK(CheckCaps(vk).empty());   // the scene programs compile to SPIR-V (assets/shaders/okr; never run here: no driver)
        Caps mtl = c; mtl.backend = Backend::Metal; mtl.shaderLanguage = ShaderLanguage::Msl;
        CHECK(CheckCaps(mtl).empty());
#ifndef _WIN32
        Caps d3d = c; d3d.backend = Backend::Direct3D11; d3d.shaderLanguage = ShaderLanguage::Hlsl5;
        CHECK(CheckCaps(d3d).find("Windows") != std::string::npos);   // Direct3D bytecode needs D3DCompile
#endif
        Caps noop; noop.backend = Backend::Noop;
        CHECK(CheckCaps(noop).empty());
    }

    TEST_STEP("the scene programs: lit.okayshader and shadow.okayshader for every target built here");
    {
        for (ShaderTarget t : {ShaderTarget::Glsl, ShaderTarget::Spirv, ShaderTarget::Msl}) {
            for (const char* n : {"lit", "shadow"}) {
                const ProgramBinaries b = BuildSceneProgram(n, t);
                CHECK(b.ok);
                if (!b.ok) { std::printf("  %s: %s\n", n, b.error.c_str()); continue; }
                const ProgramDesc d = ToProgramDesc(b);
                CHECK(d.binaries.size() == 1 && d.binaries[0].language == LanguageOf(t));
                for (const UniformDecl& u : d.uniforms) CHECK(u.name != "u_model" && u.name != "u_viewProj");   // bgfx's own names
            }
        }
        const ProgramBinaries lit = BuildSceneProgram("lit", ShaderTarget::Glsl);
        int samplers = 0, shadowSamplers = 0;
        for (const UniformDecl& u : ToProgramDesc(lit).uniforms) {
            samplers += u.type == UniformType::Sampler;
            if (u.type == UniformType::ShadowSampler) { ++shadowSamplers; CHECK(u.name == "s_shadowMap" || u.name == "s_localShadowMap"); }
        }
        CHECK(samplers == 11);        // albedo, normal, metal-roughness, emissive, AO, gloss, light masks, environment cube,
                                      // data picture (split-sum table, light probes), two reflection probes' cubes
        CHECK(shadowSamplers == 2);   // the sun and local shadow atlases, read with the hardware depth compare
        CHECK(!BuildSceneProgram("nope", ShaderTarget::Glsl).ok);
        CHECK(SceneVertexLayout().Stride() == 60);
        Mesh cube = Mesh::Cube(1.0f);
        std::vector<float> v;
        ExpandMesh(cube, v);
        CHECK(v.size() == cube.triangles.size() * kSceneFloatsPerVertex);
        CHECK(v.size() >= 15 && (v[14] == 1.0f || v[14] == 0.0f));   // the colour's alpha: which way v grows (round 11, below)
        // The face tangent is a unit vector along the face (perpendicular to its normal).
        CHECK(std::fabs(v[6] * v[6] + v[7] * v[7] + v[8] * v[8] - 1.0f) < 1e-4f);
        CHECK(std::fabs(v[3] * v[6] + v[4] * v[7] + v[5] * v[8]) < 1e-4f);
    }

    TEST_STEP("software renderer requested: the CPU renderer, same picture as RenderMeshesSS");
    {
        Config cfg; cfg.backend = Backend::Software; cfg.readEnvironment = false;
        auto r = OkayRenderer::Create(cfg);
        CHECK(r->ActiveBackend() == Backend::Software);
        CHECK(r->GetDevice() == nullptr);
        rhitest::BoxScene b;
        const float clear[4] = {0, 0, 0, 0};
        const std::uint32_t* px = r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear);
        CHECK(px != nullptr);
        Raster ras; std::vector<std::uint32_t> down;
        const std::uint32_t* ref = RenderMeshesSS(ras, down, b.s, b.vp, b.eye, b.W, b.H, 1, nullptr);
        CHECK(ref && px && std::memcmp(ref, px, (std::size_t)b.W * b.H * 4) == 0);
        CHECK(r->SoftwareFrames() == 1 && r->GpuFrames() == 0);
        CHECK(r->FrameLabel().find("software") != std::string::npos);
        CHECK(r->RenderScene(b.s, b.vp, b.eye, 0, 10, clear) == nullptr);
    }

    TEST_STEP("a backend this build or OS does not have: refused with the reason, then software");
    {
        Config cfg; cfg.backend = Backend::Metal; cfg.readEnvironment = false;
#if defined(__APPLE__)
        cfg.backend = Backend::Direct3D11;
#endif
        auto r = OkayRenderer::Create(cfg);
        CHECK(r->ActiveBackend() == Backend::Software);
        const Choice& ch = r->GetChoice();
        CHECK(ch.attempts.size() == 2);
        CHECK(!ch.attempts.empty() && ch.attempts[0].result.find("not in this build") != std::string::npos);
        std::printf("  %s\n", ch.Summary().c_str());
    }

    TEST_STEP("OKAY_RENDERER overrides the config; a bad value means auto");
    {
        SetEnv("OKAY_RENDERER", "software");
        Config cfg; cfg.backend = Backend::Noop;
        auto r = OkayRenderer::Create(cfg);
        CHECK(r->ActiveBackend() == Backend::Software);
        // OKAY_RENDERER_ADAPTER=warp (the Windows WARP job) adds ", WARP from OKAY_RENDERER_ADAPTER" after it.
        CHECK(r->GetChoice().requestedFrom.rfind("OKAY_RENDERER", 0) == 0);
        r.reset();
        // A value that names no backend: Auto, with the text kept for the report. Auto would start a real device here, so
        // the request is checked with fallback only: on a machine without a working GPU API it lands on software.
        SetEnv("OKAY_RENDERER", "glide3d");
        {
            auto bad = OkayRenderer::Create(Config{});
            CHECK(bad->GetChoice().requested == Backend::Auto);
            CHECK(bad->GetChoice().badRequest == "glide3d");
            CHECK(bad->GetChoice().Summary().find("glide3d") != std::string::npos);
            std::printf("  %s\n", bad->GetChoice().Summary().c_str());
        }
        SetEnv("OKAY_RENDERER", "legacy");   // the old renderers, whatever the default
        CHECK(!RendererWanted() && FromEnvironment() == nullptr);
        SetEnv("OKAY_RENDERER", "OFF");
        CHECK(!RendererWanted());
        SetEnv("OKAY_RENDERER", "gl");
        CHECK(RendererWanted());
        SetEnv("OKAY_RENDERER", nullptr);
        CHECK(RendererWanted() == OnByDefault());   // not set: the default decides
        ShutdownShared();
        // No legacy fallback (owner, 2026-12-05: "i just want our main renderer no fall back"): what the editor and the
        // player get when no GPU backend starts is OkayRenderer's own software backend, drawing every frame, never
        // "nothing" (which made the hosts draw with the old GL / Direct3D renderers).
        TEST_STEP("a failed GPU start goes to OkayRenderer's software backend, never to the old renderers");
        CHECK(EnvironmentConfig().allowSoftwareFallback);
        {
            Config ec = EnvironmentConfig();
            ec.backend = CurrentOs() == Os::MacOS ? Backend::Direct3D12 : Backend::Metal;   // a backend this build lacks
            ec.readEnvironment = false;
            auto r = OkayRenderer::Create(ec);
            CHECK(!r->GetDevice());
            CHECK(r->ActiveBackend() == Backend::Software);
            CHECK(r->Draws());
            Scene empty{"empty"};
            const float c0[4] = {0, 0, 0, 0};
            CHECK(r->RenderScene(empty, Mat4::Identity(), Vec3{0, 0, 0}, 8, 8, c0) != nullptr);
            CHECK(r->SoftwareFrames() == 1);
        }
        {
            // The shared renderer the hosts use, asked for a backend that cannot start: it still draws (software).
            SetEnv("OKAY_RENDERER", CurrentOs() == Os::MacOS ? "d3d12" : "metal");
            ShutdownShared();
            OkayRenderer* shared = FromEnvironment();
            CHECK(shared != nullptr && shared->Draws());
            if (shared) {
                CHECK(shared->ActiveBackend() == Backend::Software);
                Scene empty{"empty"};
                const float c0[4] = {0, 0, 0, 0};
                CHECK(shared->RenderScene(empty, Mat4::Identity(), Vec3{0, 0, 0}, 8, 8, c0) != nullptr);
            }
            ShutdownShared();
            SetEnv("OKAY_RENDERER", "legacy");   // the temporary opt-in still works, and says so in the log
            CHECK(LegacyRequested() && !RendererWanted() && FromEnvironment() == nullptr);
            SetEnv("OKAY_RENDERER", nullptr);
            CHECK(!LegacyRequested());
        }
        {
            // OKAY_RENDERER_ADAPTER=warp asks Direct3D for Windows' software adapter; it is said in the report and other
            // backends ignore it (Noop starts as usual).
            SetEnv("OKAY_RENDERER", "noop");
            SetEnv("OKAY_RENDERER_ADAPTER", "warp");
            auto r = OkayRenderer::Create(Config{});
            CHECK(r->ActiveBackend() == Backend::Noop);
            CHECK(r->GetChoice().Summary().find("WARP from OKAY_RENDERER_ADAPTER") != std::string::npos);
            r.reset();
            SetEnv("OKAY_RENDERER_ADAPTER", nullptr);
            SetEnv("OKAY_RENDERER", nullptr);
        }
    }

    {
        TEST_STEP("IndexCorners: equal corners share one vertex, the triangles stay the same");
        // A quad as two triangles (6 corners, 2 repeated), 3 floats per corner.
        const std::vector<float> corners = {0, 0, 0, 1, 0, 0, 1, 1, 0,   0, 0, 0, 1, 1, 0, 0, 1, 0};
        std::vector<float> verts;
        std::vector<std::uint32_t> idx;
        IndexCorners(corners, 3, verts, idx);
        CHECK(verts.size() == 4 * 3 && idx.size() == 6);
        bool same = idx.size() == 6;
        for (std::size_t i = 0; same && i < idx.size(); ++i)
            for (int k = 0; k < 3; ++k) same = same && idx[i] * 3 + k < verts.size() && verts[idx[i] * 3 + k] == corners[i * 3 + k];
        CHECK(same);
        // Corners that differ in any float (here the last) stay apart.
        const std::vector<float> apart = {0, 0, 0, 0, 0, 1e-7f};
        IndexCorners(apart, 3, verts, idx);
        CHECK(verts.size() == 6 && idx.size() == 2 && idx[0] != idx[1]);
    }

    {
        TEST_STEP("ExpandMesh: projected uvs and the face tangent follow the old renderers' rules");
        // A thin sliver without uvs: its projected uv deltas have a determinant of 1e-9 (above the 1e-12 this copy used, at
        // most the old renderers' 1e-8), so the tangent is the first edge, (1e-4, 0, 2e-5) made unit length, not the +x the
        // uv formula would give.
        Mesh m;
        m.vertices = {Vec3{0, 0, 0}, Vec3{1e-4f, 0, 2e-5f}, Vec3{0, 0, 1e-5f}};
        m.triangles = {0, 1, 2};   // face normal along y: uvs = (x + 0.5, z + 0.5)
        std::vector<float> out;
        ExpandMesh(m, out);
        CHECK(out.size() == 3 * 15);
        if (out.size() == 3 * 15) {
            CHECK(std::fabs(out[9] - 0.5f) < 1e-6f && std::fabs(out[10] - 0.5f) < 1e-6f);   // corner 0's projected uv
            const float ex = 1e-4f / std::sqrt(1e-8f + 4e-10f), ez = 2e-5f / std::sqrt(1e-8f + 4e-10f);
            CHECK(std::fabs(out[6] - ex) < 1e-3f && std::fabs(out[7]) < 1e-4f && std::fabs(out[8] - ez) < 1e-3f);   // tangent = edge 1
        }
        // The axis rule on a tie of the y and z components: y wins (x + 0.5, z + 0.5), as GLRenderer.
        Mesh tie;
        tie.vertices = {Vec3{0, 0, 0}, Vec3{1, 0, 0}, Vec3{0, 1, -1}};
        tie.triangles = {0, 1, 2};
        ExpandMesh(tie, out);
        CHECK(out.size() == 3 * 15 && std::fabs(out[2 * 15 + 9] - 0.5f) < 1e-6f && std::fabs(out[2 * 15 + 10] - (-0.5f)) < 1e-6f);
    }

    const bool haveBgfx = BackendCompiled(Backend::Noop);
    std::printf("  bgfx in this build: %s\n", haveBgfx ? "yes" : "no (OKAY_RENDERER_BGFX=OFF)");
    if (haveBgfx) {
        TEST_STEP("Noop: the scene path end to end without drawing");
        Config cfg; cfg.backend = Backend::Noop; cfg.readEnvironment = false;
        auto r = OkayRenderer::Create(cfg);
        std::printf("  %s\n", r->GetChoice().Summary().c_str());
        CHECK(r->ActiveBackend() == Backend::Noop);
        CHECK(r->GetDevice() != nullptr);
        if (Device* dev = r->GetDevice()) {
            CHECK(dev->GetCaps().backend == Backend::Noop);
            CHECK(dev->GetCaps().rendererName == "Noop");
            // The draw counts below are the colour and shadow passes': TAA and SSR (on by default) add their own passes, so
            // they are off here; the "screen effects" step turns them on and counts them.
            if (SceneRenderer* s0 = r->Scene3D()) { s0->Screen().antiAliasing = AntiAliasing::Host; s0->Screen().ssr.on = false; s0->Screen().fog.on = false; }
            rhitest::BoxScene b;
            const float clear[4] = {0.1f, 0.2f, 0.3f, 1.0f};
            const std::uint32_t* px = r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear);
            CHECK(px != nullptr);
            CHECK(r->GpuFrames() == 1 && !r->FellBack());
            SceneRenderer* sc = r->Scene3D();
            CHECK(sc != nullptr);
            if (sc) {
                const SceneRenderer::Stats& st = sc->LastStats();
                std::printf("  items %u, shadow casters %u, cascades %u, lights %u, mesh uploads %u\n",
                            st.items, st.shadowCasters, st.cascades, st.lights, st.meshUploads);
                CHECK(st.items == 2);            // the box and the floor
                CHECK(st.cascades >= 1);         // the sun casts
                CHECK(st.shadowCasters >= 2);
                CHECK(st.lights >= 1);
                CHECK(st.meshUploads >= 1);
            }
            CHECK(dev->LastFrame().draws >= 4);   // 2 colour draws + at least 2 shadow draws
            // A second frame uploads nothing again.
            r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear);
            if (sc) CHECK(sc->LastStats().meshUploads == 0);
            CHECK(r->GpuFrames() == 2);

            TEST_STEP("texture streaming (Noop): a far picture keeps its small levels, close up level 0; a DDS plan's chain");
            if (sc) {
                Image img(128, 128);
                for (int y = 0; y < 128; ++y) for (int x = 0; x < 128; ++x) img.SetPixel(x, y, Color::FromBytes((std::uint8_t)x, (std::uint8_t)y, 90));
                RegisterTexture("@okr_noop_stream", img);
                Scene s{"stream"};
                GameObject* q = s.CreateGameObject("Box");
                auto* mr = q->AddComponent<MeshRenderer>();
                mr->mesh = Mesh::Cube(1.0f);
                mr->texture = "@okr_noop_stream";
                s.Start(); s.Update(0.0f);
                auto at = [&](float dist) {
                    const Vec3 eye{0, 0, dist};
                    const Mat4 vp = Mat4::Perspective(50.0f, 1.0f, 0.1f, 500.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
                    r->RenderScene(s, vp, eye, 64, 64, clear);
                };
                at(80.0f);
                const int farMip = sc->Textures().ResidentMip("@okr_noop_stream");
                at(1.5f);
                const int nearMip = sc->Textures().ResidentMip("@okr_noop_stream");
                std::printf("  resident level far %d, near %d\n", farMip, nearMip);
                CHECK(farMip >= 4 && nearMip == 0);
                // The tiling counts: a picture repeated 8 times across the box needs finer levels at the same distance.
                CHECK(sc->Textures().UvScale(&mr->mesh, 8.0f, 1.0f, false, 1.0f) > 7.9f);
                // A DDS whose chain stops at 4 x 4 gets its last levels made (BC1, 16 x 16: 5 levels, 3 in the file).
                tex::DdsImage d;
                d.format = tex::DdsFormat::BC1; d.width = d.height = 16;
                std::vector<std::uint8_t> px(16 * 16 * 4, 128);
                const auto chain = tex::GenerateMipsRGBA8(px.data(), 16, 16);
                for (int l = 0; l < 3; ++l) { int w = 0, h = 0; tex::MipSize(16, 16, l, &w, &h); d.mips.push_back(tex::EncodeBc(chain[(std::size_t)l].data(), w, h, tex::BcFormat::BC1)); }
                TextureUpload up;
                std::string why;
                CHECK(PlanDdsUpload(d, dev->GetCaps(), 0, &up, &why));
                CHECK(up.compressed && up.format == TextureFormat::BC1 && up.levels.size() == 5 && up.madeLevels == 2);
                CHECK(CreateUploadTexture(*dev, up, SamplerDesc()).Valid());
                // From level 2 (4 x 4) on: still compressed; from level 1 of a 12 x 12 picture (6 x 6): decoded to RGBA8.
                CHECK(PlanDdsUpload(d, dev->GetCaps(), 2, &up, &why) && up.width == 4 && up.compressed && up.levels.size() == 3);
                tex::DdsImage odd;
                odd.format = tex::DdsFormat::BC1; odd.width = odd.height = 12;
                for (int l = 0; l < 4; ++l) { int w = 0, h = 0; tex::MipSize(12, 12, l, &w, &h); odd.mips.push_back(tex::EncodeBc(px.data(), w, h, tex::BcFormat::BC1)); }
                CHECK(PlanDdsUpload(odd, dev->GetCaps(), 1, &up, &why) && up.width == 6 && !up.compressed && up.format == TextureFormat::RGBA8);
                CHECK(up.levels.size() == 3 && up.levels[0].size() == 6u * 6u * 4u);
                r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear);   // the box scene's frame again for the steps below
            }

            TEST_STEP("screen effects (Noop): the Halton jitter, TAA and SSR passes run and are counted");
            if (sc) {
                CHECK(std::fabs(Halton(1, 2) - 0.5f) < 1e-6f && std::fabs(Halton(2, 2) - 0.25f) < 1e-6f && std::fabs(Halton(3, 2) - 0.75f) < 1e-6f);
                CHECK(std::fabs(Halton(4, 2) - 0.125f) < 1e-6f && std::fabs(Halton(5, 2) - 0.625f) < 1e-6f);
                CHECK(std::fabs(Halton(1, 3) - 1.0f / 3.0f) < 1e-6f && std::fabs(Halton(2, 3) - 2.0f / 3.0f) < 1e-6f);
                CHECK(std::fabs(Halton(3, 3) - 1.0f / 9.0f) < 1e-6f && std::fabs(Halton(4, 3) - 4.0f / 9.0f) < 1e-6f && std::fabs(Halton(5, 3) - 7.0f / 9.0f) < 1e-6f);
                float jx = 0, jy = 0;
                TaaJitter(0, 8, &jx, &jy);
                CHECK(std::fabs(jx - 0.0f) < 1e-6f && std::fabs(jy + 1.0f / 6.0f) < 1e-6f);
                TaaJitter(8, 8, &jx, &jy);   // the cycle starts again
                CHECK(std::fabs(jx) < 1e-6f && std::fabs(jy + 1.0f / 6.0f) < 1e-6f);
                float sx = 0, sy = 0;   // over a cycle the offsets average near the pixel's centre
                for (int f = 0; f < 8; ++f) { TaaJitter((std::uint64_t)f, 8, &jx, &jy); sx += jx; sy += jy; CHECK(std::fabs(jx) <= 0.5f && std::fabs(jy) <= 0.5f); }
                CHECK(std::fabs(sx / 8.0f) < 0.07f && std::fabs(sy / 8.0f) < 0.07f);
                const Mat4 j = JitterMatrix(0.25f, -0.5f);
                const Vec4 c = j * Vec4{1.0f, 2.0f, 3.0f, 2.0f};
                CHECK(std::fabs(c.x - 1.5f) < 1e-6f && std::fabs(c.y - 1.0f) < 1e-6f && std::fabs(c.z - 3.0f) < 1e-6f && std::fabs(c.w - 2.0f) < 1e-6f);
                AntiAliasing aa = AntiAliasing::Host;
                CHECK(ParseAntiAliasing("TAA", aa) && aa == AntiAliasing::Temporal && ParseAntiAliasing("fxaa", aa) && aa == AntiAliasing::EdgeSmoothing);
                CHECK(!ParseAntiAliasing("smaa", aa));
                CHECK(ParseAntiAliasing("default", aa) && aa == AntiAliasing::Temporal && ParseAntiAliasing("host", aa) && aa == AntiAliasing::Host);
                SceneRenderer::ScreenSettings keep = sc->Screen();
                sc->Screen().antiAliasing = AntiAliasing::Temporal;
                sc->Screen().ssr.on = true;
                sc->Screen().screenGi.on = false;   // (round 13's bounced light adds three passes; counted below)
                for (int f = 0; f < 2; ++f) CHECK(r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear) != nullptr);
                std::printf("  taa %d, ssr %d, screen passes %u\n", (int)sc->LastStats().taa, (int)sc->LastStats().ssr, sc->LastStats().screenPasses);
                CHECK(sc->LastStats().taa && sc->LastStats().ssr && sc->LastStats().screenPasses == 7);   // motion, surface, weight, two blurs, SSR, TAA
                sc->Screen().screenGi.on = true;   // round 13: + the diffuse colour, the gather and the apply; round 14: the history
                for (int f = 0; f < 2; ++f) CHECK(r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear) != nullptr);
                std::printf("  with the bounced light: %d, screen passes %u\n", (int)sc->LastStats().screenGi, sc->LastStats().screenPasses);
                CHECK(sc->LastStats().screenGi && sc->LastStats().screenPasses == 11);
                sc->Screen().screenGi.on = false;
                CHECK(sc->LastStats().samples == 1);   // MSAA off with TAA
                // Volumetric fog: with the scene's fog on and compute on the device it replaces the analytic fog.
                b.s.renderSettings.fog = true;
                b.s.renderSettings.fogMode = Scene::RenderSettings::FogExponential;
                b.s.renderSettings.fogDensity = 0.05f;
                sc->Screen().fog.on = true;
                CHECK(r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear) != nullptr);
                std::printf("  volumetric fog on Noop: %d (compute %d)\n", (int)sc->LastStats().volumetricFog, (int)dev->GetComputeCaps().compute);
                if (dev->GetComputeCaps().compute) CHECK(sc->LastStats().volumetricFog);
                sc->Screen().fog.on = false;
                CHECK(r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear) != nullptr);
                CHECK(!sc->LastStats().volumetricFog);
                b.s.renderSettings.fog = false;
                sc->Screen() = keep;
                r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear);
                CHECK(!sc->LastStats().taa && !sc->LastStats().ssr);
            }

            TEST_STEP("camera effects (Noop): each runs when the scene asks and the switch allows, and falls back when off");
            if (sc) {
                Scene::RenderSettings& rs = b.s.renderSettings;
                const Scene::RenderSettings keepRs = rs;
                const SceneRenderer::ScreenSettings keep = sc->Screen();
                sc->Screen().antiAliasing = AntiAliasing::Host;
                Image strip(16, 4);
                for (int y = 0; y < 4; ++y) for (int x = 0; x < 16; ++x) strip.SetPixel(x, y, Color{(x % 4) / 3.0f, y / 3.0f, (x / 4) / 3.0f, 1.0f});
                RegisterTexture("@okr_noop_lut", strip);
                rs.tonemap = true;
                rs.post.autoExposure = true;
                rs.post.bloom = true;
                rs.post.dof = true; rs.post.dofFStop = 2.0f;
                rs.post.motionBlur = true;
                rs.post.gradingLut = "@okr_noop_lut";
                rs.post.filmGrain = 0.3f;
                CHECK(PostActive(rs));
                CHECK(r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear) != nullptr);
                const SceneRenderer::Stats on = sc->LastStats();
                const bool compute = dev->GetComputeCaps().compute;
                std::printf("  exposure %d (compute %d), bloom %d, look-up table %d (size %d), bokeh %d, motion blur %d, grain %d; post passes %u\n",
                            (int)on.autoExposure, (int)compute, (int)on.physicalBloom, (int)on.colorLut, sc->LutSize(), (int)on.bokeh,
                            (int)on.motionBlur, (int)on.filmGrain, on.postPasses);
                CHECK(on.postChain && on.physicalBloom && on.colorLut && sc->LutSize() == 4 && on.bokeh && on.motionBlur && on.filmGrain);
                CHECK(on.lensFlare);   // round 9: on by default, inside every chain
                // Every camera-effect draw had all its textures bound for itself (bgfx forgets them with each submit; on
                // Direct3D 11 a slot left over from an earlier pass reads nothing: the depth of field once lost its depth).
                std::printf("  camera-effect draws with a texture slot left unbound: %u\n", sc->CameraEffectsUnboundDraws());
                CHECK(sc->CameraEffectsUnboundDraws() == 0);
                std::printf("  every pass program's draws with a texture slot left unbound so far: %u\n", PassProgram::AllUnboundDraws());
                CHECK(PassProgram::AllUnboundDraws() == 0);
                if (compute) CHECK(on.autoExposure);
                // Every switch off: the old glow and depth of field, no exposure, table, motion blur or grain.
                SceneRenderer::ScreenSettings offS = sc->Screen();
                offS.camera = CameraEffectSwitches{false, false, false, false, false, false, false};
                sc->Screen() = offS;
                CHECK(r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear) != nullptr);
                const SceneRenderer::Stats off = sc->LastStats();
                CHECK(off.postChain && !off.autoExposure && !off.physicalBloom && !off.colorLut && !off.bokeh && !off.motionBlur && !off.filmGrain);
                CHECK(!off.lensFlare);
                std::printf("  with the switches off: post passes %u (the old glow and depth of field)\n", off.postPasses);
                sc->Screen() = keep;
                rs = keepRs;
            }

            TEST_STEP("casters smaller than a texel of a cascade are left out of it (SceneRenderer::SmallCasterTexels)");
            {
                Scene sc2{"small casters"};
                GameObject* floor = sc2.CreateGameObject("Floor");
                floor->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
                floor->transform->localScale = Vec3{40, 0.2f, 40};
                GameObject* big = sc2.CreateGameObject("Big");
                big->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
                big->transform->localPosition = Vec3{0, 1, 0};
                for (int i = 0; i < 40; ++i) {   // grains of 1 mm: far below a texel of any cascade
                    GameObject* g = sc2.CreateGameObject("Grain");
                    g->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(0.001f);
                    g->transform->localPosition = Vec3{(float)(i % 8) - 4.0f, 0.2f, (float)(i / 8) - 2.0f};
                }
                SunAndStart(sc2);
                const Vec3 eye2{0, 6, 10};
                const Mat4 vp2 = TestView(eye2);
                CHECK(r->RenderScene(sc2, vp2, eye2, 64, 48, clear) != nullptr);
                const SceneRenderer::Stats on = sc ? sc->LastStats() : SceneRenderer::Stats{};
                SceneRenderer::SmallCasterTexels() = 0.0f;
                CHECK(r->RenderScene(sc2, vp2, eye2, 64, 48, clear) != nullptr);
                const SceneRenderer::Stats off = sc ? sc->LastStats() : SceneRenderer::Stats{};
                SceneRenderer::SmallCasterTexels() = 1.0f;
                std::printf("  cascades %u: casters %u with the rule (%u left out), %u without\n", on.cascades, on.shadowCasters,
                            on.smallCastersSkipped, off.shadowCasters);
                CHECK(on.cascades >= 1);
                CHECK(on.smallCastersSkipped >= 40);              // every grain, in every cascade that sees it
                CHECK(off.smallCastersSkipped == 0);
                CHECK(on.shadowCasters + on.smallCastersSkipped == off.shadowCasters);
                CHECK(on.shadowCasters >= on.cascades);           // the floor and the big cube still cast
            }

            TEST_STEP("geometry streaming: an upload cap per frame, coarse LOD levels meanwhile, a memory budget, loaded cells first");
            {
                const std::uint64_t cap0 = SceneRenderer::MeshUploadCapBytes(), budget0 = SceneRenderer::MeshBudgetBytes();
                // (No uvs: round 14's smooth tangents would share more corners and make the upload smaller than MeshFor's
                // estimate, which this step's cap is counted in.)
                auto distinct = [](int i) { Mesh m = Mesh::Sphere(0.4f, 24); m.uvs.clear(); for (Vec3& v : m.vertices) v.y += 0.001f * (float)i; return m; };
                const std::uint64_t one = (std::uint64_t)distinct(0).triangles.size() * 64u;   // MeshFor's estimate of one
                // 1. The cap: 30 different meshes, room for about 4 a frame.
                Scene cs{"cap"};
                for (int i = 0; i < 30; ++i) {
                    GameObject* go = cs.CreateGameObject("Ball");
                    go->AddComponent<MeshRenderer>()->mesh = distinct(i);
                    go->transform->localPosition = Vec3{(float)(i % 6) - 2.5f, 0.0f, (float)(i / 6) - 2.0f};
                }
                SunAndStart(cs);
                const Vec3 ce{0, 8, 9};
                SceneRenderer::MeshUploadCapBytes() = one * 4;
                CHECK(r->RenderScene(cs, TestView(ce), ce, 64, 48, clear) != nullptr);
                const SceneRenderer::Stats first = sc->LastStats();
                int frames = 1;
                while (frames < 20 && sc->LastStats().meshDeferred > 0) { r->RenderScene(cs, TestView(ce), ce, 64, 48, clear); ++frames; }
                std::printf("  cap of 4 meshes a frame: first frame %u drawn, %u uploads, %u put off; all 30 after %d frames (%u drawn)\n",
                            first.items, first.meshUploads, first.meshDeferred, frames, sc->LastStats().items);
                CHECK(first.meshDeferred > 0 && first.meshUploads <= 5 && first.items < 30);
                CHECK(sc->LastStats().meshDeferred == 0 && sc->LastStats().items == 30 && frames <= 10);
                // 2. Coarse LOD levels meanwhile: two LOD objects whose full meshes do not both fit in one frame.
                Scene ls{"lod"};
                for (int i = 0; i < 2; ++i) {
                    GameObject* go = ls.CreateGameObject("Rock");
                    auto* mr = go->AddComponent<MeshRenderer>();
                    mr->mesh = Mesh::Sphere(0.5f + 0.1f * (float)i, 48);
                    mr->mesh.uvs.clear();   // (as above)
                    go->AddComponent<LODGroup>()->Generate(mr->mesh);
                    go->transform->localPosition = Vec3{(float)i * 2.0f - 1.0f, 0.0f, 0.0f};
                }
                SunAndStart(ls);
                const Vec3 le{0, 1, 3};   // near: the camera's level is the full mesh
                SceneRenderer::MeshUploadCapBytes() = (std::uint64_t)Mesh::Sphere(0.5f, 48).triangles.size() * 64u;
                CHECK(r->RenderScene(ls, TestView(le), le, 64, 48, clear) != nullptr);
                const SceneRenderer::Stats lod1 = sc->LastStats();
                r->RenderScene(ls, TestView(le), le, 64, 48, clear);
                r->RenderScene(ls, TestView(le), le, 64, 48, clear);
                const SceneRenderer::Stats lod3 = sc->LastStats();
                std::printf("  LOD: first frame %u drawn, %u with a coarser level; third frame %u drawn, %u coarser\n", lod1.items,
                            lod1.lodFallbacks, lod3.items, lod3.lodFallbacks);
                CHECK(lod1.lodFallbacks >= 1 && lod1.items == 2);   // both show at once, one of them coarse
                CHECK(lod3.lodFallbacks == 0 && lod3.items == 2);
                SceneRenderer::MeshUploadCapBytes() = cap0;
                // 3. The budget: the cap scene's 30 meshes are on the device; looking away, a small budget drops the unused.
                const Vec3 away{0, 8, 9};
                const Mat4 awayVp = Mat4::Perspective(50.0f, 4.0f / 3.0f, 0.1f, 100.0f) * Mat4::LookAt(away, Vec3{0, 8, 30}, Vec3{0, 1, 0});
                r->RenderScene(cs, TestView(ce), ce, 64, 48, clear);
                const std::uint64_t residentAll = sc->LastStats().meshResidentBytes;
                SceneRenderer::MeshBudgetBytes() = one * 3;
                r->RenderScene(cs, awayVp, away, 64, 48, clear);
                const SceneRenderer::Stats ev = sc->LastStats();
                std::printf("  budget of 3 meshes: %llu bytes on the device before, %llu after (%u entries dropped)\n",
                            (unsigned long long)residentAll, (unsigned long long)ev.meshResidentBytes, ev.meshEvicted);
                CHECK(ev.meshEvicted >= 20 && ev.meshResidentBytes <= one * 4 && ev.meshResidentBytes < residentAll);
                SceneRenderer::MeshBudgetBytes() = budget0;
                r->RenderScene(cs, TestView(ce), ce, 64, 48, clear);   // back: they upload again
                CHECK(sc->LastStats().meshUploads > 0);
                // 4. Loaded cells first: objects behind the camera, handed over as a loaded cell, are uploaded before they show.
                Scene ps{"cell"};
                const CellBehind cb = BuildCellBehind(ps, 100);
                GameObject* cell = cb.cell;
                const Vec3 pe = cb.eye;
                const Mat4 front = cb.front, back = cb.back;
                r->RenderScene(ps, front, pe, 64, 48, clear);   // the crates are behind: not drawn, not uploaded
                WorldStreamer::LoadedCellRoots().push_back(cell->InstanceId());
                r->RenderScene(ps, front, pe, 64, 48, clear);
                const SceneRenderer::Stats pre = sc->LastStats();
                r->RenderScene(ps, back, pe, 64, 48, clear);
                const SceneRenderer::Stats turned = sc->LastStats();
                std::printf("  loaded cell: %u meshes uploaded before they showed; on turning round %u drawn, %u uploads\n",
                            pre.meshPrefetched, turned.items, turned.meshUploads);
                CHECK(pre.meshPrefetched == 6);
                CHECK(turned.items >= 6 && turned.meshUploads == 0);
            }

            TEST_STEP("LOD through the renderer: by screen size with hysteresis, one instanced draw per level, the detail setting");
            {
                // 24 copies of one ball, each with its own LOD Group chosen by screen size (as the import makes them):
                // 12 in a near row, 12 in a far one. No shadows, so the counts are the colour pass's.
                Scene ls{"lod rows"};
                const Mesh ball = Mesh::Sphere(0.5f, 32);
                std::vector<LODGroup*> groups;
                // A ball with its own LOD Group chosen by screen size, with round switch points for the test: below 8 %,
                // 4 % and 2 % of the view's height.
                auto lodBall = [&ball](Scene& into) {
                    auto* mr = into.CreateGameObject("Ball")->AddComponent<MeshRenderer>();
                    mr->mesh = ball;
                    mr->castShadows = false;
                    auto* g = mr->gameObject->AddComponent<LODGroup>();
                    g->Generate(mr->mesh);
                    g->useScreenSize = true; g->cullScreen = 0.0f; g->cullDistance = 0.0f;
                    for (std::size_t k = 0; k < g->levels.size(); ++k) g->levels[k].screenSize = 0.08f / (float)(1 << k);
                    return g;
                };
                for (int i = 0; i < 24; ++i) {
                    groups.push_back(lodBall(ls));
                    groups.back()->gameObject->transform->localPosition = Vec3{(float)(i % 12) * 0.8f - 4.4f, 0.0f, i < 12 ? 0.0f : -60.0f};
                }
                SunAndStart(ls);
                const Vec3 eye{0, 1, 9};
                const Mat4 vp = Mat4::Perspective(50.0f, 4.0f / 3.0f, 0.1f, 200.0f) * Mat4::LookAt(eye, Vec3{0, 0, -20}, Vec3{0, 1, 0});
                const float bias0 = visibility::LodBias();
                visibility::LodBias() = 1.0f;
                CHECK(r->RenderScene(ls, vp, eye, 640, 480, clear) != nullptr);
                const SceneRenderer::Stats st = sc->LastStats();
                int levelsUsed[LODGroup::kMaxLevels] = {};
                for (LODGroup* g : groups) if (g->activeLevel >= 0 && g->activeLevel < LODGroup::kMaxLevels) ++levelsUsed[g->activeLevel];
                int distinctLevels = 0, nearLevel = groups[5]->activeLevel, farLevel = groups[17]->activeLevel;
                for (int n : levelsUsed) distinctLevels += n > 0;
                std::printf("  24 balls: near row level %d, far row level %d; levels in use %d (%d %d %d %d); colour draws %u,"
                            " instanced %u with %u copies\n", nearLevel, farLevel, distinctLevels, levelsUsed[0], levelsUsed[1],
                            levelsUsed[2], levelsUsed[3], st.colorDraws, st.instancedDraws, st.instances);
                CHECK(st.items == 24);
                CHECK(farLevel > nearLevel);                               // the far row draws a coarser mesh
                CHECK(distinctLevels >= 2 && distinctLevels <= 4);
                CHECK((int)st.colorDraws == distinctLevels);               // one draw per level: instancing groups per level
                CHECK(st.instances == 24);

                // The detail setting ("Detail of far objects" sets visibility::LodBias; the switches step below checks
                // that the renderer follows it): Low makes the near row coarser, Ultra the far row finer.
                auto rowsAt = [&](int detail, int& nearLv, int& farLv) {
                    visibility::LodBias() = DisplaySettings::LodBiasOf(detail);
                    for (LODGroup* g : groups) g->ForgetLevels();           // no memory of the other setting's level
                    r->RenderScene(ls, vp, eye, 640, 480, clear);
                    nearLv = groups[5]->activeLevel; farLv = groups[17]->activeLevel;
                };
                int nearLow = 0, farLow = 0, nearHigh = 0, farHigh = 0, nearUltra = 0, farUltra = 0;
                rowsAt(0, nearLow, farLow); rowsAt(3, nearUltra, farUltra); rowsAt(2, nearHigh, farHigh);
                std::printf("  detail setting: near / far row levels %d / %d at Low (x%.2f), %d / %d at High, %d / %d at Ultra (x%.0f)\n",
                            nearLow, farLow, DisplaySettings::LodBiasOf(0), nearHigh, farHigh, nearUltra, farUltra, DisplaySettings::LodBiasOf(3));
                CHECK(nearLow > nearHigh && farUltra < farHigh);
                CHECK(nearLow >= nearHigh && nearHigh >= nearUltra && farLow >= farHigh && farHigh >= farUltra);
                visibility::LodBias() = bias0;

                // Hysteresis: one ball, the camera walking out and back. The level is left farther out than it comes back,
                // and a camera trembling inside that band changes nothing (without hysteresis it flips every frame).
                Scene hs{"lod walk"};
                LODGroup* og = lodBall(hs);
                SunAndStart(hs);
                auto levelAt = [&](float z) {
                    const Vec3 e{0, 0, z};
                    r->RenderScene(hs, Mat4::Perspective(50.0f, 4.0f / 3.0f, 0.1f, 400.0f) * Mat4::LookAt(e, Vec3{0, 0, 0}, Vec3{0, 1, 0}), e, 640, 480, clear);
                    return og->activeLevel;
                };
                auto walk = [&](float& out, float& back) {
                    og->ForgetLevels(); out = back = 0.0f;
                    float z = 1.5f;
                    for (; z < 300.0f && levelAt(z) == 0; z *= 1.01f) {}
                    out = z;
                    for (; z > 1.5f && levelAt(z) != 0; z /= 1.01f) {}
                    back = z;
                };
                auto flips = [&](float z) {
                    int n = 0, last = levelAt(z);
                    for (int f = 0; f < 40; ++f) { const int lv = levelAt(z * ((f & 1) ? 1.02f : 0.98f)); n += lv != last; last = lv; }
                    return n;
                };
                float outZ = 0, backZ = 0;
                walk(outZ, backZ);
                const int steady = flips(std::sqrt(outZ * backZ));
                const float hyst0 = og->hysteresis;
                og->hysteresis = 0.0f;
                float outZ0 = 0, backZ0 = 0;
                walk(outZ0, backZ0);
                const int jumpy = flips(outZ0);
                og->hysteresis = hyst0;
                std::printf("  hysteresis %.2f: level 0 is left at %.2f and comes back at %.2f; a camera trembling 2 %% between them:"
                            " %d level changes in 40 frames (without hysteresis, at %.2f: %d)\n", hyst0, outZ, backZ, steady, outZ0, jumpy);
                CHECK(outZ < 300.0f && backZ < outZ * 0.95f);
                CHECK(steady == 0);
                CHECK(jumpy >= 20);

                // Two cameras on the one ball (the editor's Scene and Game views, a split screen): each has its own view
                // id (visibility::ViewIdScope, as the hosts set it), so each keeps its own remembered level. B stands far
                // out; A trembles just inside the distance where level 0 comes back, having come from close by. With its
                // own memory A stays at level 0; under one shared id B's level is what A is judged from and A flips.
                const int fade0 = visibility::LodFadeFrames();
                visibility::LodFadeFrames() = 0;
                auto twoCameras = [&](int idA, int idB) {
                    og->ForgetLevels();
                    auto drawAs = [&](int id, float z) { const visibility::ViewIdScope view(id); return levelAt(z); };
                    int a = drawAs(idA, backZ * 0.5f), changes = 0;
                    drawAs(idB, outZ * 1.5f);
                    for (int f = 0; f < 40; ++f) {
                        const int na = drawAs(idA, backZ * ((f & 1) ? 1.03f : 0.97f));
                        changes += na != a;
                        a = na;
                        if (drawAs(idB, outZ * 1.5f) == 0) changes += 100;   // B must stay on its coarser level
                    }
                    return changes;
                };
                const int ownMemory = twoCameras(visibility::kViewEditor, visibility::kViewEditor + 1);
                CHECK(og->ActiveLevelFor(visibility::kViewEditor) == 0 && og->ActiveLevelFor(visibility::kViewEditor + 1) > 0);
                const int sharedMemory = twoCameras(visibility::kViewMain, visibility::kViewMain);
                std::printf("  two cameras on one LOD Group: the trembling one changes level %d times in 40 frames with its own"
                            " memory, %d with one shared\n", ownMemory, sharedMemory);
                CHECK(ownMemory == 0);
                CHECK(sharedMemory >= 20);
                CHECK(visibility::RenderViewId() == visibility::kViewMain);   // the scopes put the id back

                // The cross-fade: a change of level draws both levels for 8 frames (the leaving one a second, dithered
                // draw; neither in an instanced group), then the new level alone. Off: one draw from the first frame.
                visibility::LodFadeFrames() = visibility::kLodFadeFrames;
                og->ForgetLevels();
                levelAt(backZ * 0.5f);
                const std::uint32_t drawsBefore = sc->LastStats().colorDraws;
                int fadeFrames = 0, twoDraws = 0;
                for (int f = 0; f < 12; ++f) {
                    levelAt(outZ * 1.5f);
                    fadeFrames += sc->LastStats().lodFades == 1;
                    twoDraws += sc->LastStats().colorDraws == drawsBefore + 1 && sc->LastStats().items == 1;
                }
                const std::uint32_t drawsAfter = sc->LastStats().colorDraws;
                visibility::LodFadeFrames() = 0;
                og->ForgetLevels();
                levelAt(backZ * 0.5f);
                levelAt(outZ * 1.5f);
                std::printf("  cross-fade: both levels drawn for %d frames (%d with two colour draws for the one item), then %u"
                            " draw; switched off: %u fades\n", fadeFrames, twoDraws, drawsAfter, sc->LastStats().lodFades);
                CHECK(fadeFrames == visibility::kLodFadeFrames && twoDraws == visibility::kLodFadeFrames && drawsAfter == drawsBefore);
                CHECK(sc->LastStats().lodFades == 0 && og->activeLevel > 0);
                visibility::LodFadeFrames() = fade0;
            }

            TEST_STEP("geometry streaming: a level change while the cap is spent keeps the mesh on the device; loaded cells are not forgotten by age");
            {
                const std::uint64_t cap0 = SceneRenderer::MeshUploadCapBytes();
                auto distinct = [](int i) { Mesh m = Mesh::Sphere(0.4f, 24); for (Vec3& v : m.vertices) v.y += 0.001f * (float)i; return m; };
                // 1. A rock drawn with its full mesh; then, in one frame, a new shadow caster takes the frame's upload cap
                // and the rock's level changes to one that is not on the device. The rock keeps drawing (its full mesh)
                // instead of vanishing until its new level arrives.
                Scene fs{"level change"};
                GameObject* rock = fs.CreateGameObject("Rock");
                auto* rmr = rock->AddComponent<MeshRenderer>();
                rmr->mesh = Mesh::Sphere(0.6f, 40);
                for (Vec3& v : rmr->mesh.vertices) v.x *= 1.07f;   // content no other step uploaded
                rmr->castShadows = false;
                auto* rg = rock->AddComponent<LODGroup>();
                rg->Generate(rmr->mesh);
                rg->forceLevel = 0;
                GameObject* pillar = fs.CreateGameObject("Pillar");
                pillar->AddComponent<MeshRenderer>()->mesh = distinct(300);
                pillar->transform->localPosition = Vec3{2.0f, 0.0f, 0.0f};
                pillar->active = false;
                SunAndStart(fs);
                const Vec3 fe{0, 1, 5};
                SceneRenderer::MeshUploadCapBytes() = cap0;
                r->RenderScene(fs, TestView(fe), fe, 64, 48, clear);
                CHECK(sc->LastStats().items == 1 && sc->LastStats().lodFallbacks == 0);
                SceneRenderer::MeshUploadCapBytes() = 1;   // the first new mesh of a frame goes, every other one waits
                pillar->active = true;
                rg->forceLevel = 2;
                r->RenderScene(fs, TestView(fe), fe, 64, 48, clear);
                const SceneRenderer::Stats sw = sc->LastStats();
                int framesToLevel = 1;
                while (framesToLevel < 10 && sc->LastStats().meshDeferred > 0) { r->RenderScene(fs, TestView(fe), fe, 64, 48, clear); ++framesToLevel; CHECK(sc->LastStats().items == 2); }
                std::printf("  level 0 -> 2 with the cap spent: %u items drawn in that frame (%u with another level, %u uploads put off);"
                            " the new level is in after %d frames\n", sw.items, sw.lodFallbacks, sw.meshDeferred, framesToLevel);
                CHECK(sw.meshDeferred >= 1);                 // the rock's new level had to wait
                CHECK(sw.items == 2);                        // ... and the rock was drawn all the same
                CHECK(sw.lodFallbacks >= 1);                 // (once per pass that draws it)
                CHECK(sc->LastStats().lodFallbacks == 0 && sc->LastStats().items == 2 && framesToLevel <= 4);
                SceneRenderer::MeshUploadCapBytes() = cap0;

                // 2. A loaded cell behind the camera, prefetched, then not looked at for 700 frames (more than twice the 300
                // frames after which an unseen mesh is forgotten): its meshes are still on the device when it shows.
                Scene ps{"old cell"};
                const CellBehind cb = BuildCellBehind(ps, 400);
                GameObject* cell = cb.cell;
                const Vec3 pe = cb.eye;
                const Mat4 front = cb.front, back = cb.back;
                WorldStreamer::LoadedCellRoots().push_back(cell->InstanceId());
                r->RenderScene(ps, front, pe, 64, 48, clear);
                const std::uint32_t prefetched = sc->LastStats().meshPrefetched;
                for (int f = 0; f < 700; ++f) r->RenderScene(ps, front, pe, 64, 48, clear);
                const std::uint64_t residentBefore = sc->LastStats().meshResidentBytes;
                r->RenderScene(ps, back, pe, 64, 48, clear);
                const SceneRenderer::Stats turned = sc->LastStats();
                std::printf("  a loaded cell unseen for 700 frames: %u meshes prefetched, %llu bytes on the device; on turning round"
                            " %u drawn, %u uploads\n", prefetched, (unsigned long long)residentBefore, turned.items, turned.meshUploads);
                CHECK(prefetched == 6);
                CHECK(turned.items >= 6 && turned.meshUploads == 0);
                // Once the cell is unloaded (its root destroyed) its meshes are forgotten by age like any other's.
                ps.Destroy(cell);
                ps.Update(0.0f);
                for (int f = 0; f < 700; ++f) r->RenderScene(ps, front, pe, 64, 48, clear);
                std::printf("  the cell unloaded: %llu bytes on the device 700 frames later\n", (unsigned long long)sc->LastStats().meshResidentBytes);
                CHECK(sc->LastStats().meshResidentBytes < residentBefore);

                // 3. The sizes can be given in megabytes at start (OKAY_MESH_STREAM_MB, OKAY_MESH_STREAM_UPLOAD_MB), read
                // like the pictures' (EnvMegabytes).
                SetEnv("OKAY_MESH_STREAM_TEST_MB", "1.5");
                CHECK(okr::EnvMegabytes("OKAY_MESH_STREAM_TEST_MB", 7.0f) == 1.5f * 1024.0f * 1024.0f);
                SetEnv("OKAY_MESH_STREAM_TEST_MB", "lots");
                CHECK(okr::EnvMegabytes("OKAY_MESH_STREAM_TEST_MB", 7.0f) == 7.0f);
                SetEnv("OKAY_MESH_STREAM_TEST_MB", nullptr);
                CHECK(okr::EnvMegabytes("OKAY_MESH_STREAM_TEST_MB", 7.0f) == 7.0f);
            }

            TEST_STEP("a mesh that changes every frame is animated: one plain upload per frame, then still once it stops");
            {
                MeshRenderer* boxMr = nullptr;
                for (const auto& up : b.s.Objects()) if (up->name == "Box") boxMr = up->GetComponent<MeshRenderer>();
                CHECK(boxMr != nullptr);
                if (boxMr && sc) {
                    const bool keepGi = sc->Screen().screenGi.on;
                    sc->Screen().screenGi.on = false;   // (round 13: its motion pass draws a deformed mesh on its own path)
                    CHECK(r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear) != nullptr);   // the box scene's own draw count
                    const std::uint32_t draws0 = dev->LastFrame().draws;
                    for (int f = 0; f < 6; ++f) {   // a wave: every vertex moves each frame
                        for (Vec3& v : boxMr->mesh.vertices) v.y += 0.01f;
                        CHECK(r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear) != nullptr);
                        CHECK(sc->LastStats().meshUploads == 1);   // the box only (the floor is unchanged)
                        CHECK(sc->LastStats().items == 2);
                        CHECK(dev->LastFrame().draws == draws0);   // drawn in the colour pass and every shadow view as before
                    }
                    for (int f = 0; f < 2; ++f) {   // it stops: nothing is uploaded again
                        CHECK(r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear) != nullptr);
                        CHECK(sc->LastStats().meshUploads == 0);
                    }
                    for (Vec3& v : boxMr->mesh.vertices) v.y -= 0.06f;   // as it was
                    sc->Screen().screenGi.on = keepGi;
                    CHECK(r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear) != nullptr);
                    // A new mesh object at the same address each frame (what a freed mesh's address reused by a new scene
                    // looks like): new arrays every time, so it is not animation; the in-place change above is.
                    const Mesh keep = boxMr->mesh;
                    std::uint32_t animated = 0;
                    for (int f = 0; f < 5; ++f) {
                        Mesh fresh = Mesh::Cube(1.0f + 0.01f * (float)f);
                        boxMr->mesh = Mesh();
                        boxMr->mesh = std::move(fresh);
                        CHECK(r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear) != nullptr);
                        animated += sc->LastStats().animatedMeshes;
                    }
                    CHECK(animated == 0);
                    boxMr->mesh = keep;
                    CHECK(r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear) != nullptr);
                }
            }

            TEST_STEP("instancing: copies of one mesh with one material are one draw (colour and shadows)");
            {
                Scene many{"many cubes"};
                const Mesh cube = Mesh::Cube(0.5f);
                for (int i = 0; i < 24; ++i) {
                    GameObject* go = many.CreateGameObject("Cube");
                    auto* mr = go->AddComponent<MeshRenderer>();
                    mr->mesh = cube;
                    mr->color = Color::FromBytes(90, 160, 220);
                    go->transform->localPosition = Vec3{(float)(i % 6) - 2.5f, 0.0f, (float)(i / 6) - 1.5f};
                }
                SunAndStart(many);
                const Vec3 eye{0, 6, 8};
                const Mat4 vp = TestView(eye);
                // With the contact shadows' distance pre-pass on (round 7: its copies are instanced too; round 6 had to turn
                // it off here, as it drew the items one by one).
                if (sc) sc->Screen().contactShadows = true;
                CHECK(r->RenderScene(many, vp, eye, 64, 48, clear) != nullptr);
                if (sc) {
                    const SceneRenderer::Stats& st = sc->LastStats();
                    std::printf("  items %u: colour draws %u, shadow draws %u, instanced draws %u, copies %u; contact shadows %d,"
                                " distance draws %u (%u instanced)\n", st.items, st.colorDraws, st.shadowDraws, st.instancedDraws,
                                st.instances, (int)st.screenContactShadows, st.distanceDraws, st.distanceInstancedDraws);
                    CHECK(st.screenContactShadows);
                    CHECK(st.distanceDraws == 1 && st.distanceInstancedDraws == 1);   // the 24 copies' distances in one draw
                    CHECK(st.items == 24);
                    CHECK(st.colorDraws == 1);                 // all 24 in one draw
                    CHECK(st.instancedDraws >= 2);             // the colour pass and at least one cascade
                    CHECK(st.instances >= 24 + 24);
                    CHECK(st.shadowDraws >= 1 && st.shadowDraws <= st.cascades);   // at most one draw per cascade
                }
                // The device's own count of the frame (every pass): printed with what makes it up, so a run that goes past 24
                // says which pass grew (Direct3D 11 job 150576790946 failed here once with the same sources as a run that passed).
                {
                    const okr::FrameStats& fs = dev->LastFrame();
                    std::printf("  device draws %u in %u views (API frame %llu, %u read-backs, %u uploads)", fs.draws, fs.views,
                                (unsigned long long)fs.apiFrame, fs.readbacks, fs.uploads);
                    if (sc) {
                        const SceneRenderer::Stats& st = sc->LastStats();
                        std::printf("; distance draws %u, motion draws %u, screen passes %u, post passes %u, occlusion ready %d"
                                    " culled %u", st.distanceDraws, st.motionDraws, st.screenPasses, st.postPasses,
                                    (int)st.occlusionReady, st.occlusionCulled);
                    }
                    std::printf("\n");
                }
                CHECK(dev->LastFrame().draws < 24);
            }

            TEST_STEP("instancing: the distance and motion passes draw copies of one mesh together (the island scene)");
            if (sc) {
                // The island (tests/island_scene.hpp: 446 mesh objects, 300 trees of three kinds, a sea) with TAA, SSR and
                // detailed corner shading on: a motion, a surface and a reflection-weight pass, and the water's distance
                // pass, each over every visible item. They drew one item per draw (1,588 draws for 398 items).
                Scene isl{"island"};
                const islandscene::Island info = islandscene::Build(isl);
                isl.Start(); isl.Update(0.0f);
                ApplySceneLight(isl);
                const SceneRenderer::ScreenSettings saved = sc->Screen();
                sc->Screen().antiAliasing = AntiAliasing::Temporal;
                sc->Screen().ssr.on = true;
                sc->Screen().ao = sc->Screen().aoHorizon = true;
                const Mat4 ivp = Mat4::Perspective(60.0f, 16.0f / 9.0f, 0.1f, 500.0f) * Mat4::LookAt(info.eye, info.lookAt, Vec3{0, 1, 0});
                SceneRenderer::Stats st{};
                auto passDraws = [&]() { return sc->LastStats().distanceDraws + sc->LastStats().motionDraws; };
                for (int f = 0; f < 3; ++f) {   // the third frame: every object has a last frame in this view
                    CHECK(r->RenderScene(isl, ivp, info.eye, 160, 90, clear) != nullptr);
                    st = sc->LastStats();
                }
                std::printf("  island: %d mesh objects, items %u, colour draws %u, distance and motion draws %u, screen passes %u, "
                            "device draws %u\n", info.meshObjects, st.items, st.colorDraws, passDraws(), st.screenPasses, dev->LastFrame().draws);
                CHECK(st.items >= 350);
                CHECK(st.screenPasses >= 3);              // the three motion passes ran
                CHECK(passDraws() >= 4 && st.motionInstancedDraws >= 3);                 // ... and drew
                CHECK(passDraws() <= 100);               // a few draws per pass, not one per item
                CHECK(dev->LastFrame().draws <= 160);
                // One tree moves: it alone leaves its group in the motion pass (its own last-frame matrix), nothing else.
                const std::uint32_t still = passDraws();
                for (const auto& up : isl.Objects())
                    if (up->name == "Tree") { up->transform->localPosition.x += 0.25f; break; }
                isl.Update(0.0f);
                CHECK(r->RenderScene(isl, ivp, info.eye, 160, 90, clear) != nullptr);
                std::printf("  one tree moved: distance and motion draws %u (full-size distances kept before: %d, now: %d)\n", passDraws(),
                            (int)st.distanceKept, (int)sc->LastStats().distanceKept);
                // Editor speed round 3: a still frame keeps the full-size distances (no draws); the moved tree draws them again.
                CHECK(sc->LastStats().motionDraws >= st.motionDraws && sc->LastStats().motionDraws <= st.motionDraws + 2);
                CHECK(!sc->LastStats().distanceKept);
                CHECK(passDraws() >= still);
                CHECK(r->RenderScene(isl, ivp, info.eye, 160, 90, clear) != nullptr);   // it stands again
                CHECK(passDraws() == still);
                sc->Screen() = saved;
            }

            TEST_STEP("editor speed: each added object and light costs the shadow passes its own work only (counted and timed)");
            if (sc) {
                // The components every object is asked for every frame are final: a lookup is a type compare per component,
                // never a dynamic_cast (the casts were a third of a 5000-object frame's CPU time, bench_okr_frame --scaling).
                static_assert(std::is_final<MeshRenderer>::value && std::is_final<SkinnedMesh>::value && std::is_final<Character>::value &&
                              std::is_final<Decal>::value && std::is_final<Water>::value && std::is_final<LODGroup>::value &&
                              std::is_final<Occluder>::value && std::is_final<ParticleSystem>::value && std::is_final<Camera>::value,
                              "the per-frame component lookups must not dynamic_cast");
                // A ground, `cubes` cubes as the editor's Add Cube makes them, a sun and `lamps` point lights as Add Light
                // makes them (range 12, shadows on), and as many empty objects: every frame's median CPU time on Noop.
                struct Grid { Scene s{"grid"}; Vec3 eye; };
                auto build = [](Grid& g, int cubes, int lamps) {
                    const int side = std::max(1, (int)std::ceil(std::sqrt((double)cubes)));
                    GameObject* ground = g.s.CreateGameObject("Ground");
                    ground->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
                    ground->transform->localScale = Vec3{1.6f * (float)side + 8.0f, 1.0f, 1.6f * (float)side + 8.0f};
                    ground->transform->localPosition = Vec3{0.0f, -0.5f, 0.0f};
                    for (int i = 0; i < cubes; ++i) {
                        GameObject* go = g.s.CreateGameObject("Cube");
                        go->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
                        go->transform->localPosition = Vec3{((float)(i % side) - 0.5f * (float)side) * 1.6f, 0.5f, ((float)(i / side) - 0.5f * (float)side) * 1.6f};
                    }
                    for (int i = 0; i < lamps; ++i) {
                        GameObject* go = g.s.CreateGameObject("Point Light");
                        auto* l = go->AddComponent<Light>();
                        l->type = Light::Type::Point; l->range = 12.0f;
                        go->transform->localPosition = Vec3{(float)(i % 8) * 3.0f - 10.5f, 3.0f, (float)(i / 8) * 3.0f - 10.5f};
                        g.s.CreateGameObject("Empty");
                    }
                    g.eye = Vec3{0.0f, 0.8f * 1.6f * (float)side + 6.0f, 1.6f * (float)side + 8.0f};
                    SunAndStart(g.s);
                };
                auto frameMs = [&](Grid& g, SceneRenderer::Stats& st) {
                    const Mat4 gvp = Mat4::Perspective(60.0f, 16.0f / 9.0f, 0.1f, 500.0f) * Mat4::LookAt(g.eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
                    ApplySceneLight(g.s);   // (as the editor does before each view: this scene's lights)
                    std::vector<double> ms;
                    for (int f = 0; f < 9; ++f) {
                        const auto t0 = std::chrono::steady_clock::now();
                        CHECK(r->RenderScene(g.s, gvp, g.eye, 160, 90, clear) != nullptr);
                        if (f >= 2) ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
                    }
                    st = sc->LastStats();
                    std::sort(ms.begin(), ms.end());
                    return ms[ms.size() / 2];
                };
                SceneRenderer::Stats few{}, many{}, lamp1{}, lamps{};
                Grid g1, g2, g3, g4;
                build(g1, 200, 0); build(g2, 2000, 0); build(g3, 100, 1); build(g4, 100, 64);
                const double t1 = frameMs(g1, few), t2 = frameMs(g2, many), t3 = frameMs(g3, lamp1), t4 = frameMs(g4, lamps);
                std::printf("  200 cubes %.2f ms, 2000 cubes %.2f ms (x%.1f); 100 cubes with 1 lamp %.2f ms, with 64 lamps %.2f ms (x%.1f)\n"
                            "  64 lamps: %u casters listed, %u caster tests, %u cascades, %u lamp tiles, %u lights\n",
                            t1, t2, t2 / t1, t3, t4, t4 / t3, lamps.casterList, lamps.casterTests, lamps.cascades, lamps.localShadowTiles, lamps.lights);
                // Counted: the scene is walked once a frame for the shadows; each view tests only the casters (the lamps and
                // the empty objects are never in that work), at most twice (its cache key and its draw).
                CHECK(few.casterList == 201 && many.casterList == 2001 && lamps.casterList == 101);
                CHECK(lamps.casterTests <= lamps.casterList * 2u * (lamps.cascades + lamps.localShadowTiles));
                CHECK(lamps.localShadowTiles > 0);
#if defined(NDEBUG) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
                // Timed (optimised builds only), generous for a busy machine: ten times the objects at most 30 times the
                // frame (it is about 15 here: the per-object work grows a little with the scene's memory; a pass that
                // walked the scene once per object would be about 100), and 64 shadowed lamps at most 3 times one lamp's
                // frame (about 1.2 here).
                CHECK(t2 <= 30.0 * t1);
                CHECK(t4 <= 3.0 * t3);
#endif
            }

            TEST_STEP("clustered lighting: past 16 lights where the device has compute (the fixed list of 16 elsewhere)");
            {
                Scene lamps{"lamps"};
                GameObject* floor = lamps.CreateGameObject("Floor");
                floor->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
                floor->transform->localScale = Vec3{30.0f, 0.2f, 30.0f};
                for (int i = 0; i < 40; ++i) {
                    GameObject* lamp = lamps.CreateGameObject("Lamp");
                    auto* l = lamp->AddComponent<Light>();
                    l->type = Light::Type::Point;
                    l->range = 2.0f;
                    lamp->transform->localPosition = Vec3{(float)(i % 8) * 3.0f - 10.5f, 1.0f, (float)(i / 8) * 3.0f - 6.0f};
                }
                lamps.Start(); lamps.Update(0.0f);
                ApplySceneLight(lamps);
                const Vec3 eye{0, 10, 12};
                CHECK(r->RenderScene(lamps, TestView(eye), eye, 64, 48, clear) != nullptr);
                if (sc) {
                    const SceneRenderer::Stats& st = sc->LastStats();
                    const bool compute = dev->GetComputeCaps().compute;
                    std::printf("  40 lights: clustered %s, %u lights, %u dropped\n", st.clustered ? "yes" : "no", st.lights, st.lightsDropped);
                    CHECK(st.clustered == compute);
                    CHECK(st.lights + st.lightsDropped == 40);
                    CHECK(st.lights == (compute ? 40u : 16u));
                }
                TEST_STEP("renderer switches (DisplaySettings): followed from the next frame, refused where the device cannot");
                if (sc) {
                    using RS = RendererSwitch;
                    const SceneRenderer::ScreenSettings before = sc->Screen();   // the earlier steps' choices, put back below
                    const bool cullBefore = SceneRenderer::GpuShadowCulling();
                    const bool compute = dev->GetComputeCaps().compute;
                    std::string reason;
                    // What the renderer reported when it started: the compute features where this device has compute.
                    CHECK(DisplaySettings::RendererSupported(RS::VolumetricFog, &reason) == compute);
                    CHECK(DisplaySettings::RendererSupported(RS::ManyLights) == compute);
                    CHECK(DisplaySettings::RendererSupported(RS::RayTracing) == compute && DisplaySettings::RendererSupported(RS::Clouds));
                    const float occBefore = SceneRenderer::RayTracedOcclusion(), histBefore = SceneRenderer::RayTracedHistory();
                    const bool giBefore = SceneRenderer::RayTracedGI(), reflBefore = SceneRenderer::RayTracedReflections();
                    const int decalsBefore = SceneRenderer::DecalBudget();
                    // Each change shows on the next frame.
                    auto frame = [&]() { CHECK(r->RenderScene(lamps, TestView(eye), eye, 64, 48, clear) != nullptr); };
                    CHECK(DisplaySettings::SetRendererSwitch(RS::Reflections, 0));
                    CHECK(DisplaySettings::SetRendererSwitch(RS::AntiAliasing, 1));
                    CHECK(DisplaySettings::SetRendererSwitch(RS::AmbientOcclusion, 0));
                    CHECK(DisplaySettings::SetRendererSwitch(RS::GpuCulling, 0));
                    frame();
                    CHECK(!sc->Screen().ssr.on && sc->Screen().antiAliasing == AntiAliasing::EdgeSmoothing && !sc->Screen().ao);
                    CHECK(!SceneRenderer::GpuShadowCulling());
                    // Round 3: the ray-traced parts, the decals and the sky follow the same way.
                    CHECK(DisplaySettings::SetRendererSwitch(RS::Decals, 0) && DisplaySettings::SetRendererSwitch(RS::RayTracedGi, 0));
                    CHECK(DisplaySettings::SetRendererSwitch(RS::RayTracedDenoise, 0) && DisplaySettings::SetRendererSwitch(RS::RayTracedOcclusion, 0));
                    CHECK(DisplaySettings::SetRendererSwitch(RS::RayTracedReflections, 0) && DisplaySettings::SetRendererSwitch(RS::Atmosphere, 0));
                    CHECK(DisplaySettings::SetRendererSwitch(RS::CloudShadows, 0));
                    frame();
                    CHECK(SceneRenderer::DecalBudget() == 0 && !SceneRenderer::RayTracedGI() && SceneRenderer::RayTracedHistory() == 0.0f);
                    CHECK(SceneRenderer::RayTracedOcclusion() == 0.0f && !SceneRenderer::RayTracedReflections());
                    CHECK(!sc->Screen().sky.atmosphere && !sc->Screen().sky.cloudShadows && sc->Screen().sky.clouds);
                    // The camera effects and the render scale follow the same way; automatic exposure needs compute.
                    CHECK(DisplaySettings::RendererSupported(RS::AutoExposure) == compute);
                    {
                        const CameraEffectSwitches& cam = sc->Screen().camera;
                        const UpscaleSettings& up = sc->Screen().upscale;
                        CHECK(cam.physicalBloom && cam.lut && cam.bokeh && cam.motionBlur && cam.filmGrain && cam.autoExposure == compute);
                        CHECK(cam.lensFlare);
                        CHECK(up.renderScale == 1.0f && up.sharpen == UpscaleSettings().sharpen && !up.dynamic);
                        for (RS c : {RS::AutoExposure, RS::Bloom, RS::ColourGrading, RS::DepthOfField, RS::MotionBlur, RS::FilmGrain, RS::Sharpening,
                                     RS::LensFlare})
                            CHECK(DisplaySettings::SetRendererSwitch(c, 0));
                        CHECK(DisplaySettings::SetRendererSwitch(RS::RenderScale, 3) && DisplaySettings::SetRendererSwitch(RS::DynamicResolution, 2));
                        frame();
                        CHECK(!cam.autoExposure && !cam.physicalBloom && !cam.lut && !cam.bokeh && !cam.motionBlur && !cam.filmGrain);
                        CHECK(!cam.lensFlare);
                        CHECK(up.renderScale == 0.5f && up.sharpen == 0.0f && up.dynamic && std::fabs(up.targetMs - 1000.0f / 60.0f) < 0.01f);
                        for (RS c : {RS::Bloom, RS::ColourGrading, RS::DepthOfField, RS::MotionBlur, RS::FilmGrain, RS::Sharpening, RS::LensFlare})
                            CHECK(DisplaySettings::SetRendererSwitch(c, 1));
                        std::string noCompute;   // refused with the reason where the device has no compute
                        CHECK(DisplaySettings::SetRendererSwitch(RS::AutoExposure, 1, &noCompute) == compute);
                        CHECK(compute || noCompute.find("compute") != std::string::npos);
                        CHECK(DisplaySettings::SetRendererSwitch(RS::RenderScale, 1) && DisplaySettings::SetRendererSwitch(RS::DynamicResolution, 0));
                        frame();
                        CHECK(cam.physicalBloom && cam.lut && cam.bokeh && cam.motionBlur && cam.filmGrain && cam.autoExposure == compute);
                        CHECK(cam.lensFlare);
                        CHECK(up.renderScale == 0.85f && up.sharpen == UpscaleSettings().sharpen && !up.dynamic);
                    }
                    // The water's switches (Water.hpp): followed the same way; the FFT ocean needs compute.
                    {
                        const WaterSettings& wat = sc->Screen().water;
                        CHECK(DisplaySettings::RendererSupported(RS::OceanWaves) == compute);
                        CHECK(wat.fftWaves == compute && wat.refraction && wat.reflections && wat.foam && wat.caustics && wat.underwater);
                        for (RS c : {RS::WaterRefraction, RS::WaterReflections, RS::WaterFoam, RS::Caustics, RS::Underwater})
                            CHECK(DisplaySettings::SetRendererSwitch(c, 0));
                        frame();
                        CHECK(!wat.refraction && !wat.reflections && !wat.foam && !wat.caustics && !wat.underwater);
                        for (RS c : {RS::WaterRefraction, RS::WaterReflections, RS::WaterFoam, RS::Caustics, RS::Underwater})
                            CHECK(DisplaySettings::SetRendererSwitch(c, 1));
                        frame();
                        CHECK(wat.refraction && wat.reflections && wat.foam && wat.caustics && wat.underwater);
                        // A sea with the Ocean spectrum draws with lit WATER (the FFT ocean where there is compute), from
                        // above and from under the surface; OKAY_WATER's switch off draws it as before.
                        Scene sea{"water on Noop"};
                        GameObject* go = sea.CreateGameObject("Sea");
                        auto* w = go->AddComponent<Water>();
                        w->style = Water::WaveStyle::Spectrum; w->size = 200.0f; w->resolution = 32; w->underwaterEffect = true; w->depth = 20.0f;
                        GameObject* sun = sea.CreateGameObject("Sun");
                        sun->AddComponent<Light>();
                        sea.Start(); sea.Update(0.1f); ApplySceneLight(sea);
                        const Vec3 high{0.0f, 6.0f, 8.0f}, low{0.0f, -3.0f, 8.0f};
                        CHECK(r->RenderScene(sea, TestView(high), high, 64, 48, clear) != nullptr);
                        std::printf("  water on Noop: %u water surfaces, FFT ocean %s, caustics %s\n", sc->LastStats().waterItems,
                                    sc->LastStats().oceanFft ? "yes" : "no", sc->LastStats().caustics ? "yes" : "no");
                        CHECK(sc->LastStats().waterItems == 1 && sc->LastStats().oceanFft == compute);
                        CHECK(r->RenderScene(sea, TestView(low), low, 64, 48, clear) != nullptr);
                        CHECK(sc->LastStats().waterItems == 1);
                        SceneRenderer::WaterSurfaces() = false;
                        CHECK(r->RenderScene(sea, TestView(high), high, 64, 48, clear) != nullptr);
                        CHECK(sc->LastStats().waterItems == 0);
                        SceneRenderer::WaterSurfaces() = true;
                        ApplySceneLight(lamps);   // the steps below draw the lamps again
                    }
                    if (compute) {   // the light clusters off and on again: lit is built again between two frames
                        CHECK(DisplaySettings::SetRendererSwitch(RS::ManyLights, 0));
                        frame();
                        CHECK(!sc->LastStats().clustered && sc->LastStats().lights == 16u);
                        CHECK(DisplaySettings::SetRendererSwitch(RS::ManyLights, 1));
                        frame();
                        CHECK(sc->LastStats().clustered && sc->LastStats().lights == 40u);
                    }
                    // A switch the device cannot run is refused with the reason, and the renderer keeps it off.
                    std::string why;
                    DisplaySettings::SetRendererSupport(RS::VolumetricFog, false, "This graphics device has no compute shaders (test).");
                    CHECK(!DisplaySettings::SetRendererSwitch(RS::VolumetricFog, 1, &why) && why.find("compute") != std::string::npos);
                    // Detail of far objects: the LOD Groups' bias every renderer's choice reads.
                    CHECK(DisplaySettings::SetRendererSwitch(RS::ObjectDetail, 3));
                    frame();
                    CHECK(visibility::LodBias() == 2.0f);
                    // Smooth detail changes (the LOD cross-fade) and the mesh memory follow their switches.
                    CHECK(DisplaySettings::SetRendererSwitch(RS::LodCrossFade, 0) && DisplaySettings::SetRendererSwitch(RS::MeshMemory, 3));
                    frame();
                    CHECK(visibility::LodFadeFrames() == 0);
                    CHECK(std::getenv("OKAY_MESH_STREAM_MB") || SceneRenderer::MeshBudgetBytes() == 2048ull * 1024ull * 1024ull);
                    DisplaySettings::SetQuality(2);   // a level: every switch back to High's (the Generation moves)
                    frame();
                    CHECK(visibility::LodBias() == 1.0f);
                    CHECK(visibility::LodFadeFrames() == visibility::kLodFadeFrames);
                    CHECK(std::getenv("OKAY_MESH_STREAM_MB") || SceneRenderer::MeshBudgetBytes() == 512ull * 1024ull * 1024ull);
                    CHECK(!sc->Screen().fog.on && sc->Screen().ssr.on && sc->Screen().antiAliasing == AntiAliasing::Temporal);
                    CHECK(SceneRenderer::GpuShadowCulling() && sc->Screen().ao && sc->Screen().aoHorizon);
                    CHECK(sc->Screen().camera.bokeh && sc->Screen().camera.motionBlur && sc->Screen().upscale.renderScale == 1.0f);
                    DisplaySettings::SetQuality(0);   // Low: 67 % with sharpening and TAA, no lens blur or motion blur
                    frame();
                    CHECK(visibility::LodBias() == 0.5f);
                    CHECK(sc->Screen().upscale.renderScale == 0.67f && sc->Screen().upscale.sharpen > 0.0f &&
                          sc->Screen().antiAliasing == AntiAliasing::Temporal && !sc->Screen().camera.bokeh && !sc->Screen().camera.motionBlur);
                    std::printf("  Low: TAA %s, drawn at %.2f (%u x %u), upscaled %s\n", sc->LastStats().taa ? "ran" : "did not run",
                                sc->LastStats().renderScale, sc->LastStats().renderWidth, sc->LastStats().renderHeight,
                                sc->LastStats().upscaled ? "yes" : "no");
                    CHECK(!sc->LastStats().taa || (sc->LastStats().renderScale < 0.7f && sc->LastStats().upscaled));   // drawn smaller, brought back by TAA
                    DisplaySettings::SetRendererSupport(RS::VolumetricFog, compute, "This graphics device has no compute shaders (Noop).");
                    DisplaySettings::ResetToDefaults();
                    frame();
                    CHECK(sc->Screen().fog.on == compute);
                    CHECK(visibility::LodBias() == 1.0f);   // nobody chose: the groups' own switch points
                    sc->Screen() = before;
                    SceneRenderer::GpuShadowCulling() = cullBefore;
                    SceneRenderer::RayTracedOcclusion() = occBefore; SceneRenderer::RayTracedHistory() = histBefore;
                    SceneRenderer::RayTracedGI() = giBefore; SceneRenderer::RayTracedReflections() = reflBefore;
                    SceneRenderer::DecalBudget() = decalsBefore;
                }
            }

            TEST_STEP("one device per process");
            std::string why;
            auto second = CreateBgfxDevice(Backend::Noop, &why);
            CHECK(!second);
            CHECK(why.find("another") != std::string::npos);

            TEST_STEP("device calls: a program without a build for the device's language is refused with the reason");
            ProgramDesc spirvOnly;
            spirvOnly.name = "spirv_only";
            spirvOnly.binaries.push_back({ShaderLanguage::SpirV, {1}, {1}});
            CHECK(!dev->CreateProgram(spirvOnly).Valid());
            CHECK(dev->LastError().find("no GLSL 4.30 build") != std::string::npos);
            ProgramDesc reserved = ToProgramDesc(BuildSceneProgram("shadow", ShaderTarget::Glsl));
            reserved.uniforms.push_back({"u_model", UniformType::Mat4, 1});
            CHECK(!dev->CreateProgram(reserved).Valid());
            CHECK(dev->LastError().find("keeps for itself") != std::string::npos);
            RenderTargetDesc bad; bad.width = 0;
            CHECK(!dev->CreateRenderTarget(bad).Valid());

            TEST_STEP("device calls: textures from levels (2D and cube), sizes checked");
            {
                CHECK(optimize::FullMipCount(4, 4) == 3 && optimize::FullMipCount(5, 1) == 3 && optimize::FullMipCount(1, 1) == 1);
                CHECK(TextureLevelBytes(TextureFormat::RGBA8, 3, 2) == 24 && TextureLevelBytes(TextureFormat::RGBA16F, 3, 2) == 48);
                CHECK(TextureLevelBytes(TextureFormat::Depth24, 4, 4) == 0 && TextureLevelBytes(TextureFormat::RGBA8, 0, 4) == 0);
                const Caps& c = dev->GetCaps();
                CHECK(TextureFormatUsable(c, TextureFormat::RGBA8) && TextureFormatUsable(c, TextureFormat::RGBA8, true));
                std::vector<std::uint8_t> px(4 * 4 * 4, 200);
                std::vector<TextureLevel> lv;
                for (int f = 0; f < 6; ++f)
                    for (int l = 0, sz = 4; l < 3; ++l, sz /= 2) lv.push_back(TextureLevel{px.data(), (std::uint32_t)(sz * sz * 4)});
                TextureDesc td; td.width = td.height = 4; td.cube = true;
                const okr::TextureHandle cube = dev->CreateTextureLevels(td, lv.data(), 3);
                CHECK(cube.Valid());
                dev->Destroy(cube);
                lv[4].bytes = 15;   // face 1, level 1: one byte short
                CHECK(!dev->CreateTextureLevels(td, lv.data(), 3).Valid());
                CHECK(dev->LastError().find("level 1 of face 1") != std::string::npos);
                td.cube = false; td.width = 4; td.height = 2;
                CHECK(dev->CreateTextureLevels(td, lv.data(), 1).Valid() == false);   // 4 x 2 needs 32 bytes, the level has 64
                const TextureLevel one{px.data(), 32};
                const okr::TextureHandle flat = dev->CreateTextureLevels(td, &one, 1);
                CHECK(flat.Valid());
                dev->Destroy(flat);
            }
        }
        r.reset();   // the device goes: the C interface below can start its own

        TEST_STEP("the C interface (Noop)");
        char why[512] = {0};
        okr_renderer* c = okr_create(OKR_BACKEND_NOOP, why, sizeof why);
        std::printf("  %s\n", why);
        CHECK(okr_active_backend(c) == OKR_BACKEND_NOOP);
        okr_caps caps;
        CHECK(okr_get_caps(c, &caps) == 1 && caps.backend == OKR_BACKEND_NOOP && caps.language == OKR_LANG_GLSL430);
        okr_vertex_layout layout{};
        layout.count = 1; layout.attrib[0] = OKR_ATTRIB_POSITION; layout.floats[0] = 3;
        const float tri[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
        okr_vertex_buffer vb = okr_create_vertex_buffer(c, &layout, tri, 3);
        CHECK(vb.id != 0xffff);
        const char* tri_src = "program;\nattribute vec3 a_position;\nuniform vec4 u_tint;\n"
                              "vertex { clip = vec4(a_position, 1.0); }\nfragment { color = u_tint; }\n";
        okr_program_desc pd{"c_tri", tri_src, nullptr};
        okr_program p = okr_create_program(c, &pd);
        CHECK(p.id != 0xffff);
        okr_program_desc broken{"c_broken", "program;\nvertex { }\nfragment { }\n", nullptr};
        CHECK(okr_create_program(c, &broken).id == 0xffff);
        CHECK(std::strstr(okr_last_error(c), "c_broken:") != nullptr);   // the source error, with its line and column
        okr_uniform tint = okr_find_uniform(c, p, "u_tint");
        CHECK(tint.id != 0xffff);
        okr_target_desc td{32, 32, 1, 1, 0, 1};
        okr_target t = okr_create_target(c, &td);
        CHECK(t.id != 0xffff);
        okr_view v{}; v.target = t; v.width = 32; v.height = 32; v.clear_color = 1; v.clear_depth = 1; v.clear_depth_value = 1.0f;
        okr_set_view(c, 0, &v);
        const float col[4] = {1, 0, 0, 1};
        okr_set_uniform(c, tint, col, 1);
        okr_set_vertex_buffer(c, vb);
        okr_state st{1, 1, 1, 0, 0};
        okr_set_state(c, &st);
        okr_submit(c, 0, p);
        okr_frame(c);
        CHECK(okr_last_frame_draws(c) == 1);
        std::vector<std::uint8_t> pixels(32 * 32 * 4, 7);
        CHECK(okr_read_target(c, t, pixels.data()) == 1);   // Noop: the call works; the bytes say nothing
        // Textures of any format through the C interface: sizes, what the device takes, a BC1 2D chain, an RGBA8 cube,
        // refusals with the reason.
        CHECK(okr_texture_level_bytes(OKR_FORMAT_RGBA8, 3, 2) == 24 && okr_texture_level_bytes(OKR_FORMAT_RGBA16F, 2, 2) == 32);
        CHECK(okr_texture_level_bytes(OKR_FORMAT_BC1, 5, 5) == 32 && okr_texture_level_bytes(OKR_FORMAT_BC7, 4, 4) == 16);
        CHECK(okr_texture_level_bytes(2, 4, 4) == 0 && okr_texture_level_bytes(OKR_FORMAT_BC3, 0, 4) == 0);   // a depth format, a bad size
        CHECK(okr_format_usable(c, OKR_FORMAT_RGBA8, 0) == 1 && okr_format_usable(c, OKR_FORMAT_RGBA8, 1) == 1);
        CHECK(okr_format_usable(c, 3, 0) == 0);
        {
            std::vector<std::uint8_t> b8(8, 0x55);
            const okr_texture_level bc[3] = {{b8.data(), 8}, {b8.data(), 8}, {b8.data(), 8}};   // 4 x 4, 2 x 2, 1 x 1
            okr_texture_desc td{4, 4, OKR_FORMAT_BC1, 0, 1, 1};
            const okr_texture bt = okr_create_texture_levels(c, &td, bc, 3);
            CHECK(bt.id != 0xffff);
            okr_destroy_texture(c, bt);
            CHECK(okr_create_texture_levels(c, &td, bc, 2).id == 0xffff && std::strlen(okr_last_error(c)) > 0);   // neither 1 level nor the chain
            std::vector<std::uint8_t> px(2 * 2 * 4, 9);
            std::vector<okr_texture_level> faces(6, okr_texture_level{px.data(), 16});
            okr_texture_desc cd{2, 2, OKR_FORMAT_RGBA8, 1, 0, 1};
            const okr_texture ct = okr_create_texture_levels(c, &cd, faces.data(), 1);
            CHECK(ct.id != 0xffff);
            okr_destroy_texture(c, ct);
            cd.height = 1;
            CHECK(okr_create_texture_levels(c, &cd, faces.data(), 1).id == 0xffff && std::string(okr_last_error(c)).find("square") != std::string::npos);
            okr_texture_desc bad{4, 4, 2, 0, 1, 1};   // a depth format
            CHECK(okr_create_texture_levels(c, &bad, bc, 1).id == 0xffff && std::string(okr_last_error(c)).find("format") != std::string::npos);
        }
        okr_destroy_program(c, p);
        okr_destroy_target(c, t);
        okr_destroy_vertex_buffer(c, vb);
        okr_destroy(c);

        okr_renderer* soft = okr_create(OKR_BACKEND_SOFTWARE, nullptr, 0);
        CHECK(okr_active_backend(soft) == OKR_BACKEND_SOFTWARE);
        CHECK(okr_get_caps(soft, &caps) == 0);
        CHECK(okr_create_vertex_buffer(soft, &layout, tri, 3).id == 0xffff);   // no device: nothing made
        okr_destroy(soft);
    }

    // ---- ray tracing (docs/rendering/okay_renderer.md, "Ray tracing"): the CPU side of the GPU's hierarchy ----
    TEST_STEP("ray tracing: the packed two-level hierarchy answers every ray as testing every triangle does");
    {
        // A scene of instances of three meshes (a sphere, a cube, a wavy grid), moved, turned and scaled (some not
        // uniformly), and 2,000 random rays from inside and outside: the nearest hit's distance and triangle must be the
        // brute force's, and a shadow ray (any hit) must agree that something is hit.
        Mesh sphere = Mesh::Sphere(0.6f, 16, 12), cube = Mesh::Cube(1.0f), grid;
        for (int z = 0; z <= 12; ++z)
            for (int x = 0; x <= 12; ++x) grid.vertices.push_back(Vec3{x * 0.5f - 3.0f, 0.3f * std::sin(x * 0.9f) * std::cos(z * 0.7f), z * 0.5f - 3.0f});
        for (int z = 0; z < 12; ++z)
            for (int x = 0; x < 12; ++x) {
                const int a = z * 13 + x;
                grid.triangles.insert(grid.triangles.end(), {a, a + 13, a + 1, a + 1, a + 13, a + 14});
            }
        RayScene rs;
        std::uint32_t seed = 12345u;
        auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return (float)(seed >> 8) / 16777216.0f; };
        auto place = [&](int frame) {
            rs.Begin();
            seed = 777u + (std::uint32_t)frame;   // the same placement for the same frame number
            for (int i = 0; i < 60; ++i) {
                const Mesh& m = i % 3 == 0 ? sphere : i % 3 == 1 ? cube : grid;
                const Vec3 pos{rnd() * 20.0f - 10.0f, rnd() * 6.0f - 3.0f, rnd() * 20.0f - 10.0f};
                const Vec3 scl = i % 5 == 0 ? Vec3{0.5f + rnd(), 0.5f + rnd() * 2.0f, 0.5f + rnd()} : Vec3{1, 1, 1} * (0.5f + rnd());
                const Mat4 model = Mat4::TRS(pos, Quat::Euler(rnd() * 360.0f, rnd() * 360.0f, rnd() * 360.0f), scl);
                rs.Add(m, model, RayMaterial{}, i % 7 == 0 ? (std::uint32_t)kRayReflects : (std::uint32_t)kRayAll);
            }
            return rs.Commit(1000000);
        };
        CHECK(place(0));
        std::printf("  %d instances of %u meshes, %llu triangles, %u records (%u KB)\n", rs.Instances(), rs.Meshes(),
                    (unsigned long long)rs.Triangles(), rs.Records(), rs.Records() * 16u / 1024u);
        CHECK(rs.Instances() == 60 && rs.Meshes() == 3 && rs.MeshesBuilt() == 3);
        CHECK(rs.DirtyFirst() == 0 && rs.DirtyCount() == rs.Records());
        seed = 4242u;
        int hits = 0, nearestBad = 0, anyBad = 0, shadowBad = 0, maxSteps = 0;
        long totalSteps = 0;
        for (int k = 0; k < 2000; ++k) {
            const Vec3 o{rnd() * 30.0f - 15.0f, rnd() * 12.0f - 6.0f, rnd() * 30.0f - 15.0f};
            const Vec3 d = Vec3{rnd() - 0.5f, rnd() - 0.5f, rnd() - 0.5f}.Normalized();
            RayHit a, b, c, e, f;
            int steps = 0;
            const bool ha = rs.Trace(o, d, 100.0f, false, a, 0, 0, &steps);
            const bool hb = rs.TraceBruteForce(o, d, 100.0f, b);
            const bool hc = rs.Trace(o, d, 100.0f, true, c);
            totalSteps += steps; maxSteps = std::max(maxSteps, steps);
            if (ha != hb || (ha && (std::fabs(a.t - b.t) > 1e-4f * std::max(1.0f, b.t) || a.instance != b.instance))) ++nearestBad;
            if (hc != hb || (hc && c.t < b.t - 1e-4f)) ++anyBad;
            // Shadow rays count only the instances that cast.
            const bool he = rs.Trace(o, d, 100.0f, true, e, kRayCastsShadow);
            const bool hf = rs.TraceBruteForce(o, d, 100.0f, f, kRayCastsShadow);
            if (he != hf) ++shadowBad;
            hits += ha;
        }
        std::printf("  2000 rays: %d hit; nearest wrong %d, any-hit wrong %d, shadow rays wrong %d; nodes visited mean %.1f, most %d\n",
                    hits, nearestBad, anyBad, shadowBad, totalSteps / 2000.0, maxSteps);
        CHECK(hits > 200 && hits < 1900);
        CHECK(nearestBad == 0 && anyBad == 0 && shadowBad == 0);
        // The same frame again: nothing to upload. One instance moved: only the top level.
        CHECK(place(0));
        CHECK(rs.DirtyCount() == 0 && !rs.TopRebuilt() && rs.MeshesBuilt() == 0);
        CHECK(place(1));
        CHECK(rs.TopRebuilt() && rs.MeshesBuilt() == 0 && rs.DirtyFirst() > 0 && rs.DirtyFirst() + rs.DirtyCount() == rs.Records());
        // Over the triangle budget: nothing to trace.
        rs.Begin();
        rs.Add(grid, Mat4::Identity(), RayMaterial{});
        CHECK(!rs.Commit(10));
        RayHit none;
        CHECK(!rs.Trace(Vec3{0, 5, 0}, Vec3{0, -1, 0}, 100.0f, false, none));
        CHECK(rs.Commit(1000000));
        RayHit down;
        CHECK(rs.Trace(Vec3{0.1f, 5, 0.2f}, Vec3{0, -1, 0}, 100.0f, false, down) && down.normal.y > 0.5f);
        // The cone's directions: all within the half angle, spread on both sides of the axis.
        const Vec3 axis = Vec3{0.3f, 1.0f, 0.2f}.Normalized();
        float minCos = 1.0f; Vec3 mean{0, 0, 0};
        for (int i = 0; i < 16; ++i) { const Vec3 v = ConeSample(axis, 0.1f, i, 16, 0.37f); minCos = std::min(minCos, Vec3::Dot(v, axis)); mean = mean + v; }
        std::printf("  cone of 0.1 rad: widest sample %.4f rad, mean off the axis %.4f rad\n", std::acos(std::min(minCos, 1.0f)),
                    std::acos(std::min(Vec3::Dot(mean.Normalized(), axis), 1.0f)));
        CHECK(minCos >= std::cos(0.1001f) && minCos < std::cos(0.05f));
        CHECK(Vec3::Dot(mean.Normalized(), axis) > std::cos(0.02f));
        // Round 16: an instance with painted terrain layers points (record 4's w) at its block after the instances: the
        // layers, the weights tile, then each layer's tile and (tint, repeats); one without layers points at nothing.
        rs.Begin();
        RayMaterial plainMat, layered;
        layered.layers[0] = 2.0f; layered.layers[1] = 0.5f; layered.layers[2] = 17.0f;
        layered.weightsTile[0] = 0.25f; layered.weightsTile[2] = layered.weightsTile[3] = 0.0625f;
        layered.layerTile[1][0] = 0.5f; layered.layerTile[1][2] = 0.0625f;
        layered.layerInfo[1][0] = 0.2f; layered.layerInfo[1][3] = -64.0f;
        rs.Add(cube, Mat4::Identity(), plainMat);
        rs.Add(sphere, Mat4::TRS(Vec3{3, 0, 0}, Quat{}, Vec3{1, 1, 1}), layered);
        CHECK(rs.Commit(1000000));
        const std::vector<float>& D = rs.Data();
        const std::uint32_t inst0 = rs.TopEnd(), inst1 = inst0 + RayScene::kInstanceRecords;
        const std::uint32_t block = (std::uint32_t)D[(std::size_t)(inst1 + 4) * 4 + 3];
        std::printf("  layer block: instance 0 points at %.0f, instance 1 at %u (the instances end at %u); %u records in all\n",
                    D[(std::size_t)(inst0 + 4) * 4 + 3], block, inst1 + RayScene::kInstanceRecords, rs.Records());
        CHECK(D[(std::size_t)(inst0 + 4) * 4 + 3] == 0.0f && block == inst1 + RayScene::kInstanceRecords);
        CHECK(rs.Records() == block + RayScene::kLayerRecords);
        CHECK(D[(std::size_t)block * 4] == 2.0f && D[(std::size_t)block * 4 + 1] == 0.5f && D[(std::size_t)block * 4 + 2] == 17.0f);
        CHECK(D[(std::size_t)(block + 1) * 4] == 0.25f && D[(std::size_t)(block + 1) * 4 + 2] == 0.0625f);
        CHECK(D[(std::size_t)(block + 4) * 4] == 0.5f && D[(std::size_t)(block + 5) * 4] == 0.2f && D[(std::size_t)(block + 5) * 4 + 3] == -64.0f);
    }

    TEST_STEP("ray tracing: a deforming mesh is refitted, vertex normals are blended, and each ray sees what its mask lets it");
    {
        // A wavy sheet whose vertices move every frame (as a skinned character's would): its tree is built once and then
        // refitted; after each refit the packed walk must still match testing every triangle.
        Mesh sheet;
        for (int z = 0; z <= 16; ++z)
            for (int x = 0; x <= 16; ++x) sheet.vertices.push_back(Vec3{x * 0.25f - 2.0f, 0.0f, z * 0.25f - 2.0f});
        for (int z = 0; z < 16; ++z)
            for (int x = 0; x < 16; ++x) {
                const int a = z * 17 + x;
                sheet.triangles.insert(sheet.triangles.end(), {a, a + 17, a + 1, a + 1, a + 17, a + 18});
            }
        Mesh ball = Mesh::Sphere(0.5f, 24, 16);
        RayScene rs;
        int built = 0, refit = 0, wrong = 0, hits = 0;
        std::uint32_t seed = 31u;
        auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return (float)(seed >> 8) / 16777216.0f; };
        std::vector<Vec3> pos = sheet.vertices, nrm;
        std::uint32_t firstDirty = 0, topRoot = 0;
        for (int frame = 0; frame < 5; ++frame) {
            for (std::size_t v = 0; v < pos.size(); ++v) {
                const Vec3 b = sheet.vertices[v];
                pos[v] = Vec3{b.x, 0.6f * std::sin(b.x * 1.3f + frame * 0.8f) * std::cos(b.z * 0.9f), b.z + 0.3f * frame};
            }
            rs.Begin();
            rs.AddDeforming(&sheet, sheet, pos, nrm, Mat4::TRS(Vec3{0, 1, 0}, Quat::Euler(0, 20, 0), Vec3{1, 1, 1}), RayMaterial{});
            rs.Add(ball, Mat4::TRS(Vec3{3, 1, 0}, Quat::Identity, Vec3{1, 1, 1}), RayMaterial{}, kRayReflects);   // casts no shadow
            CHECK(rs.Commit(1000000));
            built += (int)rs.MeshesBuilt(); refit += (int)rs.MeshesRefit();
            if (frame == 2) { firstDirty = rs.DirtyFirst(); topRoot = rs.TopRoot(); }
            for (int k = 0; k < 300; ++k) {
                const Vec3 o{rnd() * 8.0f - 4.0f, 4.0f, rnd() * 8.0f - 2.0f};
                const Vec3 d = Vec3{rnd() - 0.5f, -1.0f, rnd() - 0.5f}.Normalized();
                RayHit a, b;
                const bool ha = rs.Trace(o, d, 100.0f, false, a), hb = rs.TraceBruteForce(o, d, 100.0f, b);
                if (ha != hb || (ha && std::fabs(a.t - b.t) > 1e-4f * std::max(1.0f, b.t))) ++wrong;
                hits += ha;
            }
        }
        std::printf("  deforming sheet over 5 frames: trees built %d, refitted %d; 1500 rays, %d hit, %d wrong; a refit uploads"
                    " from record %u (the top level starts at %u)\n", built, refit, hits, wrong, firstDirty, topRoot);
        CHECK(built == 2 && refit == 4 && wrong == 0 && hits > 300);
        CHECK(firstDirty < topRoot);
        // The ball: reflection rays see it, shadow rays pass through it.
        RayHit r, sh;
        CHECK(rs.Trace(Vec3{3, 5, 0}, Vec3{0, -1, 0}, 100.0f, false, r, kRayReflects));
        CHECK(!rs.Trace(Vec3{3, 5, 0}, Vec3{0, -1, 0}, 100.0f, true, sh, kRayCastsShadow) || sh.instance != r.instance);
        // Blended vertex normals: on the sphere, the shading normal is the true one (the point's direction from the
        // centre) far closer than the flat face's.
        float faceErr = 0.0f, shadeErr = 0.0f;
        for (int k = 0; k < 50; ++k) {
            const Vec3 o{3.0f + rnd() * 0.6f - 0.3f, 5.0f, rnd() * 0.6f - 0.3f};
            RayHit h;
            if (!rs.Trace(o, Vec3{0, -1, 0}, 100.0f, false, h, kRayReflects)) continue;
            const Vec3 truth = (o + Vec3{0, -1, 0} * h.t - Vec3{3, 1, 0}).Normalized();
            faceErr += 1.0f - Vec3::Dot(h.normal, truth);
            shadeErr += 1.0f - Vec3::Dot(h.shadingNormal, truth);
        }
        std::printf("  sphere hits: flat normal off by %.5f, blended normal by %.5f (1 - cos, summed over 50)\n", faceErr, shadeErr);
        CHECK(shadeErr < faceErr * 0.5f);
    }

    TEST_STEP("ray tracing: a GPU-skinned mesh's tables rebuild its own records (rtskin.okayshader's steps, done here)");
    {
        // rtskin.okayshader's two steps worked here on the bind pose (every joint the identity): skinning each tree triangle
        // from its corners' vertices and uvs, then the boxes depth by depth from the deepest through the node table, must
        // give back exactly the records RayScene packed for the mesh. And every node is in one depth, its children one deeper.
        Mesh ball = Mesh::Sphere(0.6f, 16, 24);
        RayScene rs;
        rs.Begin();
        CHECK(rs.AddSkinnedGpu(&ball, ball, Mat4::Identity(), Vec3{-1, -1, -1}, Vec3{1, 1, 1}, RayMaterial{}));
        CHECK(rs.Commit(1000000));
        CHECK(rs.SkinnedGpu().size() == 1);
        if (rs.SkinnedGpu().size() == 1) {
            const RayScene::GpuSkinned& g = rs.SkinnedGpu()[0];
            const std::vector<float>& data = rs.Data();
            std::vector<float> out(data.size(), 0.0f);
            std::vector<Vec3> corner((std::size_t)g.triangles * 3);
            // MODE 0
            for (std::uint32_t t = 0; t < g.triangles; ++t) {
                const float* uv = &(*g.tris)[(std::size_t)t * 24];
                float* o = &out[((std::size_t)g.triBase + 6u * t) * 4];
                for (int k = 0; k < 3; ++k) {
                    const int v = (*g.corners)[(std::size_t)t * 3 + (std::size_t)k];
                    const Vec3 p = ball.vertices[(std::size_t)v], n = ball.normals[(std::size_t)v].Normalized();
                    corner[(std::size_t)t * 3 + (std::size_t)k] = p;
                    o[k * 4] = p.x; o[k * 4 + 1] = p.y; o[k * 4 + 2] = p.z; o[k * 4 + 3] = uv[k * 4 + 3];
                    o[12 + k * 4] = n.x; o[12 + k * 4 + 1] = n.y; o[12 + k * 4 + 2] = n.z; o[12 + k * 4 + 3] = uv[12 + k * 4 + 3];
                }
            }
            // MODE 1
            std::vector<float> boxes((std::size_t)g.nodes * 6, 0.0f);
            std::vector<int> seen(g.nodes, 0), depthOf(g.nodes, -1);
            for (std::size_t lv = 0; lv < g.levels->size(); ++lv)
                for (int nd : (*g.levels)[lv]) { ++seen[(std::size_t)nd]; depthOf[(std::size_t)nd] = (int)lv; }
            bool levelsOk = (*g.levels)[0].size() == 1 && (*g.levels)[0][0] == 0;
            for (std::size_t lv = g.levels->size(); lv-- > 0;)
                for (int nd : (*g.levels)[lv]) {
                    const float* T = &(*g.nodeTable)[(std::size_t)nd * 8];
                    Vec3 mn{1e30f, 1e30f, 1e30f}, mx{-1e30f, -1e30f, -1e30f};
                    if (T[1] > 0.5f) {
                        for (int k = 0; k < (int)T[1]; ++k)
                            for (int c = 0; c < 3; ++c) {
                                const Vec3 q = corner[(std::size_t)(T[0] + k) * 3 + (std::size_t)c];
                                mn = Vec3::Min(mn, q); mx = Vec3::Max(mx, q);
                            }
                    } else {
                        for (int ch : {(int)T[0], (int)T[2]}) {
                            levelsOk = levelsOk && depthOf[(std::size_t)ch] == (int)lv + 1;
                            const float* b = &boxes[(std::size_t)ch * 6];
                            mn = Vec3::Min(mn, Vec3{b[0], b[1], b[2]}); mx = Vec3::Max(mx, Vec3{b[3], b[4], b[5]});
                        }
                    }
                    float* b = &boxes[(std::size_t)nd * 6];
                    b[0] = mn.x; b[1] = mn.y; b[2] = mn.z; b[3] = mx.x; b[4] = mx.y; b[5] = mx.z;
                    float* o = &out[((std::size_t)g.root + 2u * (std::uint32_t)nd) * 4];
                    o[0] = mn.x; o[1] = mn.y; o[2] = mn.z;
                    o[3] = T[1] > 0.5f ? (float)g.triBase + 6.0f * T[4] : (float)g.root + T[4];
                    o[4] = mx.x; o[5] = mx.y; o[6] = mx.z; o[7] = T[5];
                }
            for (int c : seen) levelsOk = levelsOk && c == 1;
            int mismatched = 0;
            for (std::size_t r = (std::size_t)g.root * 4; r < ((std::size_t)g.triBase + 6u * g.triangles) * 4; ++r)
                if (std::fabs(out[r] - data[r]) > 1e-5f) ++mismatched;
            std::printf("  GPU-skinned ball: %u triangles, %u nodes in %zu depths; %d floats differ from RayScene's records\n",
                        g.triangles, g.nodes, g.levels->size(), mismatched);
            CHECK(levelsOk);
            CHECK(g.levels->size() >= 4);
            CHECK(mismatched == 0);
        }
    }

    TEST_STEP("volumetric fog: its 8 point / spot lights are ChooseLights' most important, and stay chosen as the camera moves");
    {
        // A sun first (the fog takes none: it has its own sun term), then 12 lamps in a row down -z, 2 m apart, the far ones
        // first in the list; one spot light near the eye.
        std::vector<LightSample> L;
        LightSample sun; sun.type = 0; L.push_back(sun);
        for (int k = 11; k >= 0; --k) {
            LightSample p; p.type = 1; p.range = 4.0f; p.pos = Vec3{0.0f, 1.0f, -2.0f * (float)k}; L.push_back(p);
        }
        LightSample spot; spot.type = 2; spot.range = 6.0f; spot.pos = Vec3{0.5f, 1.0f, 0.5f}; spot.dir = Vec3{0, -1, 0}; L.push_back(spot);
        const Vec3 eye{0.0f, 1.5f, 3.0f};
        const Mat4 vp = Mat4::Perspective(60.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 1, -10}, Vec3{0, 1, 0});
        std::vector<std::uint8_t> kept;
        const std::vector<int> pick = VolumetricFog::ChooseLights(L, vp, eye, kept);
        CHECK(pick.size() == VolumetricFog::kMaxLights);
        bool noSun = true, spotIn = false;
        float farthest = 0.0f;
        for (int i : pick) {
            noSun = noSun && L[(std::size_t)i].type != 0;
            spotIn = spotIn || L[(std::size_t)i].type == 2;
            farthest = std::max(farthest, -L[(std::size_t)i].pos.z);
        }
        CHECK(noSun && spotIn);
        CHECK(farthest <= 2.0f * 6.0f + 0.01f);   // the nearest seven lamps and the spot; the far lamps listed first are left out
        CHECK(L[(std::size_t)pick[0]].pos.z > -2.5f);   // the most important first: one of the nearest
        // A small move toward the lamps: the same eight stay (last frame's choice carried in `kept`).
        const Vec3 eye2{0.0f, 1.5f, 2.6f};
        const Mat4 vp2 = Mat4::Perspective(60.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(eye2, Vec3{0, 1, -10}, Vec3{0, 1, 0});
        std::vector<int> a = pick, b = VolumetricFog::ChooseLights(L, vp2, eye2, kept);
        std::sort(a.begin(), a.end()); std::sort(b.begin(), b.end());
        CHECK(a == b);
        // Fewer lamps than the cap: all of them, no sun.
        std::vector<LightSample> few = {sun, L[1], L[2]};
        std::vector<std::uint8_t> k2;
        CHECK(VolumetricFog::ChooseLights(few, vp, eye, k2).size() == 2);
    }

    TEST_STEP("the atmosphere's maths: transmittance against hand-worked integrals, the tables' mapping, a redder sunset");
    {
        const AtmosphereModel m;
        // Straight up from the ground: each part's optical depth has a closed form. Rayleigh and Mie fall off
        // exponentially: beta x H x (1 - exp(-100 km / H)); the ozone tent (1 at 25 km, 0 at 10 and 40 km) has area 15 km.
        const float top = m.topRadius - m.groundRadius;
        auto closedForm = [&](float h0) {
            const float rayl = m.rayleighHeight * (std::exp(-h0 / m.rayleighHeight) - std::exp(-top / m.rayleighHeight));
            const float mie = m.mieHeight * (std::exp(-h0 / m.mieHeight) - std::exp(-top / m.mieHeight));
            // The tent's area above h0 (h0 below 10 km: all of it; 50 km: none).
            const float oz = h0 <= m.ozoneCentre - m.ozoneHalfWidth ? m.ozoneHalfWidth : 0.0f;
            const Vec3 od = m.rayleighScattering * rayl + Vec3{1, 1, 1} * ((m.mieScattering + m.mieAbsorption) * mie) + m.ozoneAbsorption * oz;
            return Vec3{std::exp(-od.x), std::exp(-od.y), std::exp(-od.z)};
        };
        const Vec3 up0 = atmosphere::Transmittance(m, m.groundRadius, 1.0f, 2048);
        const Vec3 hand0 = closedForm(0.0f);
        std::printf("  zenith transmittance from the ground: %.4f %.4f %.4f (hand-worked %.4f %.4f %.4f)\n", up0.x, up0.y, up0.z,
                    hand0.x, hand0.y, hand0.z);
        CHECK(std::fabs(up0.x - hand0.x) < 2e-4f && std::fabs(up0.y - hand0.y) < 2e-4f && std::fabs(up0.z - hand0.z) < 2e-4f);
        // About (0.93, 0.86, 0.75): blue is scattered most, the sun at noon is a little yellow.
        CHECK(up0.z < up0.y && up0.y < up0.x && up0.x > 0.9f && up0.z > 0.7f);
        const Vec3 up50 = atmosphere::Transmittance(m, m.groundRadius + 50.0f, 1.0f, 2048), hand50 = closedForm(50.0f);
        CHECK(std::fabs(up50.x - hand50.x) < 1e-4f && std::fabs(up50.z - hand50.z) < 1e-4f);
        CHECK(up50.z > 0.99f);   // little air above 50 km
        // The table's mapping goes both ways, and its corners are the zenith (u 0) and the horizon (u 1) at the ground (v 0).
        for (float v : {0.0f, 0.3f, 0.8f, 1.0f})
            for (float u : {0.0f, 0.25f, 0.6f, 1.0f}) {
                float r = 0, mu = 0, u2 = 0, v2 = 0;
                atmosphere::TransmittanceRMu(m, u, v, r, mu);
                atmosphere::TransmittanceUv(m, r, mu, u2, v2);
                CHECK(std::fabs(u2 - u) < 2e-3f && std::fabs(v2 - v) < 2e-3f);
            }
        float r0 = 0, mu0 = 0;
        atmosphere::TransmittanceRMu(m, 0.0f, 0.0f, r0, mu0);
        CHECK(std::fabs(r0 - m.groundRadius) < 1e-3f && std::fabs(mu0 - 1.0f) < 1e-4f);
        atmosphere::TransmittanceRMu(m, 1.0f, 0.0f, r0, mu0);
        CHECK(std::fabs(mu0) < 1e-3f);
        // The sun near the horizon comes through far more air: much redder than at noon; below it, none.
        const float s3 = std::sin(3.0f * 3.14159265f / 180.0f);
        const Vec3 sunLow{std::sqrt(1.0f - s3 * s3), s3, 0.0f}, sunHigh{0.5f, 0.8660254f, 0.0f};
        const Vec3 tLow = atmosphere::SunTransmittance(m, 0.0f, sunLow), tHigh = atmosphere::SunTransmittance(m, 0.0f, sunHigh);
        std::printf("  sun through the air: 60 degrees %.3f %.3f %.3f, 3 degrees %.3f %.3f %.3f\n", tHigh.x, tHigh.y, tHigh.z,
                    tLow.x, tLow.y, tLow.z);
        CHECK(tLow.x / tLow.z > 3.0f * (tHigh.x / tHigh.z));
        CHECK(atmosphere::SunTransmittance(m, 0.0f, Vec3{1, -0.2f, 0}.Normalized()).x == 0.0f);
        // The sky by single scattering: blue overhead at noon; at sunset the horizon towards the sun is redder than the sky
        // above it and than the noon horizon.
        const Vec3 zen = atmosphere::SingleScatteringRadiance(m, 0.0f, Vec3{0, 1, 0}, sunHigh);
        CHECK(zen.z > zen.y && zen.y > zen.x);
        const float e2 = std::sin(2.0f * 3.14159265f / 180.0f);
        const Vec3 horizonDir{std::sqrt(1.0f - e2 * e2) * 0.8660254f, e2, std::sqrt(1.0f - e2 * e2) * 0.5f};   // 30 degrees off the sun
        const Vec3 hzSunset = atmosphere::SingleScatteringRadiance(m, 0.0f, horizonDir, sunLow);
        const Vec3 upSunset = atmosphere::SingleScatteringRadiance(m, 0.0f, Vec3{0, 1, 0}, sunLow);
        const Vec3 hzNoon = atmosphere::SingleScatteringRadiance(m, 0.0f, horizonDir, sunHigh);
        std::printf("  sunset horizon %.4f %.4f %.4f, sunset zenith %.4f %.4f %.4f, noon horizon %.4f %.4f %.4f\n", hzSunset.x,
                    hzSunset.y, hzSunset.z, upSunset.x, upSunset.y, upSunset.z, hzNoon.x, hzNoon.y, hzNoon.z);
        CHECK(hzSunset.x / hzSunset.z > upSunset.x / upSunset.z);
        CHECK(hzSunset.x / hzSunset.z > hzNoon.x / hzNoon.z);
        const Vec3 amb = atmosphere::SkyAmbient(m, 0.0f, sunHigh);
        CHECK(amb.z > amb.x && amb.x > 0.0f);
    }

    TEST_STEP("the clouds' noise: the weather map covers exactly the asked fraction; the shape volume tiles");
    {
        const std::vector<std::uint8_t> wm = CloudNoise::WeatherMap(64, 7u);
        CHECK(wm.size() == 64u * 64u * 4u);
        for (float c : {0.1f, 0.3f, 0.5f, 0.75f}) {
            const float f = CloudNoise::CoveredFraction(wm, c);
            CHECK(std::fabs(f - c) < 0.01f);
        }
        CHECK(CloudNoise::CoveredFraction(wm, 0.0f) == 0.0f);
        CHECK(CloudNoise::CoveredFraction(wm, 1.0f) == 1.0f);
        // Neighbours are close (it is noise, not shuffled): the mean step between texels is a small part of the range.
        double step = 0.0;
        for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x)
            step += std::abs((int)wm[((std::size_t)y * 64 + x) * 4] - (int)wm[((std::size_t)y * 64 + (x + 1) % 64) * 4]);
        step /= 64.0 * 64.0;
        std::printf("  weather map: mean step between neighbours %.1f of 255\n", step);
        CHECK(step < 30.0);
        const int S = 16, tiles = 4, T = S + 2;
        const std::vector<std::uint8_t> sh = CloudNoise::ShapeAtlas(S, tiles, 3u);
        const int W = T * tiles;
        CHECK(sh.size() == (std::size_t)W * (std::size_t)(T * (S / tiles)) * 4u);
        // The border texels repeat the far side of their slice.
        auto at = [&](int slice, int x, int y) { return sh[((std::size_t)((slice / tiles) * T + y) * W + (std::size_t)((slice % tiles) * T + x)) * 4]; };
        bool wraps = true;
        for (int s2 = 0; s2 < S; ++s2)
            for (int k = 1; k <= S; ++k) {
                wraps = wraps && at(s2, 0, k) == at(s2, S, k) && at(s2, S + 1, k) == at(s2, 1, k);
                wraps = wraps && at(s2, k, 0) == at(s2, k, S) && at(s2, k, S + 1) == at(s2, k, 1);
            }
        CHECK(wraps);
        int lo = 255, hi = 0;
        int loG = 255, hiG = 0;
        for (std::size_t i = 0; i < sh.size(); i += 4) {
            lo = std::min(lo, (int)sh[i]); hi = std::max(hi, (int)sh[i]);
            loG = std::min(loG, (int)sh[i + 1]); hiG = std::max(hiG, (int)sh[i + 1]);
        }
        std::printf("  shape volume: Perlin-Worley %d..%d, Worley %d..%d (of 255)\n", lo, hi, loG, hiG);
        CHECK(hi - lo > 100 && hiG - loG > 60);
    }

    TEST_STEP("glTF import: roughness as it is, F0 4 % for non-metals; saved and loaded; older materials keep -1");
    {
        // Two triangles, one smooth metal (roughness 0) and one rough (roughness 1), in a glTF with its buffer inline.
        const std::string gltf =
            "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0,1]}],"
            "\"nodes\":[{\"mesh\":0,\"name\":\"Smooth\"},{\"mesh\":1,\"name\":\"Rough\"}],"
            "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0},\"material\":0}]},{\"primitives\":[{\"attributes\":{\"POSITION\":0},\"material\":1}]}],"
            "\"materials\":[{\"pbrMetallicRoughness\":{\"metallicFactor\":1.0,\"roughnessFactor\":0.0}},"
            "{\"pbrMetallicRoughness\":{\"metallicFactor\":0.0,\"roughnessFactor\":1.0}}],"
            + kOneTriangleGltfData;
        const okaytest::Sandbox tmpDir("okr_roughness", std::string(), false);   // this run's own (runs share the temp folder)
        const std::filesystem::path dir = tmpDir.Dir();
        std::filesystem::create_directories(dir);
        const std::string file = (dir / "two.gltf").string();
        { std::ofstream f(file, std::ios::binary); f << gltf; }
        Scene s{"rough"};
        bool ok = false;
        ImportModelScene(s, file, &ok);
        CHECK(ok);
        float smooth = -2.0f, rough = -2.0f;
        for (const auto& go : s.Objects())
            if (auto* mr = go->GetComponent<MeshRenderer>()) {
                if (mr->metallic > 0.5f) smooth = mr->roughness; else rough = mr->roughness;
                // glTF's non-metals reflect 4 %: specular 0.5 (F0 = 0.08 x specular), and no extra reflectivity.
                CHECK(mr->specular == 0.5f && mr->reflectivity == 0.0f);
                CHECK(std::fabs(pbr::DielectricF0(mr->specular, mr->reflectivity) - 0.04f) < 1e-6f);
            }
        std::printf("  imported roughness: smooth metal %.3f, rough %.3f\n", smooth, rough);
        CHECK(smooth == 0.0f && rough == 1.0f);
        // Saved and loaded: the field comes back; an older material (-1) writes nothing and stays -1.
        GameObject* old = s.CreateGameObject("Older");
        old->AddComponent<MeshRenderer>()->shininess = 32.0f;
        const std::string text = SceneSerializer::Serialize(s);
        Scene back{"back"};
        CHECK(SceneSerializer::Deserialize(back, text));
        float bs = -2.0f, br = -2.0f, bo = -2.0f;
        for (const auto& go : back.Objects())
            if (auto* mr = go->GetComponent<MeshRenderer>()) {
                if (go->name == "Older") bo = mr->roughness;
                else if (mr->metallic > 0.5f) bs = mr->roughness; else br = mr->roughness;
            }
        CHECK(bs == 0.0f && br == 1.0f && bo == -1.0f);
        CHECK(SceneSerializer::Serialize(back) == text);   // save, load, save: the same text
        // A light-probe grid kept up to date on the GPU (LightProbeGrid::realtime): on by default and then not written (a
        // scene saved before the setting existed reads as on); off is saved after its grid and read back.
        LightProbeGrid& pg = s.renderSettings.probes;
        pg.nx = pg.ny = pg.nz = 1; pg.sh.assign(12, 0.25f);
        CHECK(pg.realtime);
        Scene back2{"back2"}, back3{"back3"};
        const std::string text2 = SceneSerializer::Serialize(s);
        CHECK(text2.find("probegridgpu") == std::string::npos && SceneSerializer::Deserialize(back2, text2));
        CHECK(back2.renderSettings.probes.Baked() && back2.renderSettings.probes.realtime);
        pg.realtime = false;
        const std::string text3 = SceneSerializer::Serialize(s);
        CHECK(text3.find("probegridgpu 0") != std::string::npos && SceneSerializer::Deserialize(back3, text3));
        CHECK(back3.renderSettings.probes.Baked() && !back3.renderSettings.probes.realtime);
        std::filesystem::remove_all(dir);
    }

    TEST_STEP("glTF material extensions: clear coat, sheen, anisotropy, emissive strength, diffuse transmission, volume; saved and loaded");
    {
        // One triangle per material, written from the Khronos extension specs (KHR_materials_clearcoat, _sheen,
        // _anisotropy, _emissive_strength, _diffuse_transmission, _volume).
        const std::string tri = "{\"primitives\":[{\"attributes\":{\"POSITION\":0},\"material\":%d}]}";
        std::string meshes, nodes;
        for (int i = 0; i < 5; ++i) {
            char buf[160];
            std::snprintf(buf, sizeof buf, tri.c_str(), i);
            meshes += (i ? "," : "") + std::string(buf);
            std::snprintf(buf, sizeof buf, "{\"mesh\":%d,\"name\":\"M%d\"}", i, i);
            nodes += (i ? "," : "") + std::string(buf);
        }
        const std::string gltf =
            "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0,1,2,3,4]}],"
            "\"extensionsUsed\":[\"KHR_materials_clearcoat\",\"KHR_materials_sheen\",\"KHR_materials_anisotropy\","
            "\"KHR_materials_emissive_strength\",\"KHR_materials_diffuse_transmission\",\"KHR_materials_volume\"],"
            "\"nodes\":[" + nodes + "],\"meshes\":[" + meshes + "],"
            "\"materials\":["
            "{\"extensions\":{\"KHR_materials_clearcoat\":{\"clearcoatFactor\":0.75,\"clearcoatRoughnessFactor\":0.25}}},"
            "{\"extensions\":{\"KHR_materials_sheen\":{\"sheenColorFactor\":[0.5,0.25,1.0],\"sheenRoughnessFactor\":0.75}}},"
            "{\"extensions\":{\"KHR_materials_anisotropy\":{\"anisotropyStrength\":0.5,\"anisotropyRotation\":1.5707963},"
            "\"KHR_materials_emissive_strength\":{\"emissiveStrength\":4.0}},\"emissiveFactor\":[1,0.5,0]},"
            "{\"extensions\":{\"KHR_materials_diffuse_transmission\":{\"diffuseTransmissionFactor\":0.5,"
            "\"diffuseTransmissionColorFactor\":[1.0,0.5,0.25]},\"KHR_materials_volume\":{\"thicknessFactor\":0.25,"
            "\"attenuationColor\":[0.2,0.2,0.2]}}},"
            "{\"extensions\":{\"KHR_materials_transmission\":{\"transmissionFactor\":0.9},\"KHR_materials_ior\":{\"ior\":1.33},"
            "\"KHR_materials_volume\":{\"thicknessFactor\":0.5,\"attenuationColor\":[0.5,0.75,1.0],\"attenuationDistance\":2.0},"
            "\"KHR_materials_clearcoat\":{\"clearcoatFactor\":1.0,\"clearcoatTexture\":{\"index\":0},\"clearcoatRoughnessTexture\":{\"index\":1}},"
            "\"KHR_materials_sheen\":{\"sheenColorTexture\":{\"index\":0},\"sheenRoughnessTexture\":{\"index\":1}},"
            "\"KHR_materials_anisotropy\":{\"anisotropyStrength\":0.5,\"anisotropyTexture\":{\"index\":1}}}}],"
            "\"images\":[{\"uri\":\"coat.png\"},{\"uri\":\"rough.png\"}],\"textures\":[{\"source\":0},{\"source\":1}],"
            + kOneTriangleGltfData;
        const std::filesystem::path dir = std::filesystem::temp_directory_path() / "okr_material_ext_test";
        std::filesystem::create_directories(dir);
        const std::string file = (dir / "ext.gltf").string();
        { std::ofstream f(file, std::ios::binary); f << gltf; }
        Scene s{"ext"};
        bool ok = false;
        ImportModelScene(s, file, &ok);
        CHECK(ok);
        auto find = [](Scene& sc, const char* name) -> MeshRenderer* {
            for (const auto& go : sc.Objects())
                if (go->name == name) {
                    if (auto* mr = go->GetComponent<MeshRenderer>()) return mr;
                    for (Transform* c : go->transform->Children())
                        if (auto* mr = c->gameObject->GetComponent<MeshRenderer>()) return mr;
                }
            for (const auto& go : sc.Objects())   // the importer may name the drawn part after its mesh
                if (go->name.find(name) != std::string::npos)
                    if (auto* mr = go->GetComponent<MeshRenderer>()) return mr;
            return nullptr;
        };
        auto checkAll = [&](Scene& sc, const char* label) {
            MeshRenderer *m0 = find(sc, "M0"), *m1 = find(sc, "M1"), *m2 = find(sc, "M2"), *m3 = find(sc, "M3");
            CHECK(m0 && m1 && m2 && m3);
            if (!(m0 && m1 && m2 && m3)) return;
            std::printf("  %s: coat %.2f / %.2f; sheen %.2f %.2f %.2f / %.2f; brushed %.2f at %.1f deg, glow x%.1f; "
                        "subsurface %.2f colour %.2f %.2f %.2f, thickness %.2f\n", label, m0->clearCoat, m0->clearCoatRoughness,
                        m1->sheenColor.r, m1->sheenColor.g, m1->sheenColor.b, m1->sheenRoughness, m2->anisotropy, m2->anisotropyRotation,
                        m2->emissiveStrength, m3->subsurface, m3->subsurfaceColor.r, m3->subsurfaceColor.g, m3->subsurfaceColor.b, m3->thickness);
            CHECK(std::fabs(m0->clearCoat - 0.75f) < 1e-5f && std::fabs(m0->clearCoatRoughness - 0.25f) < 1e-5f);
            CHECK(m1->clearCoat == 0.0f);
            CHECK(std::fabs(m1->sheenColor.r - 0.5f) < 1e-5f && std::fabs(m1->sheenColor.g - 0.25f) < 1e-5f && std::fabs(m1->sheenColor.b - 1.0f) < 1e-5f);
            CHECK(std::fabs(m1->sheenRoughness - 0.75f) < 1e-5f);
            CHECK(std::fabs(m2->anisotropy - 0.5f) < 1e-5f && std::fabs(m2->anisotropyRotation - 90.0f) < 1e-3f);
            CHECK(std::fabs(m2->emissiveStrength - 4.0f) < 1e-5f);
            CHECK(std::fabs(m3->subsurface - 0.5f) < 1e-5f && std::fabs(m3->thickness - 0.25f) < 1e-5f);
            CHECK(std::fabs(m3->subsurfaceColor.r - 1.0f) < 1e-5f && std::fabs(m3->subsurfaceColor.g - 0.5f) < 1e-5f);
            CHECK(m0->sheenColor.r == 0.0f && m0->anisotropy == 0.0f && m0->subsurface == 0.0f && m0->emissiveStrength == 1.0f);
        };
        checkAll(s, "imported");
        auto checkGlass = [&](Scene& sc, const char* label) {
            MeshRenderer* m4 = find(sc, "M4");
            CHECK(m4 != nullptr);
            if (!m4) return;
            auto ends = [](const std::string& a, const char* b) { const std::string t(b); return a.size() >= t.size() && a.compare(a.size() - t.size(), t.size(), t) == 0; };
            std::printf("  %s glass: transmission %.2f, ior %.2f, thickness %.2f, tint %.2f %.2f %.2f after %.2f m; maps %s %s %s %s %s\n", label,
                        m4->transmission, m4->ior, m4->thickness, m4->attenuationColor.r, m4->attenuationColor.g, m4->attenuationColor.b,
                        m4->attenuationDistance, m4->clearCoatMap.c_str(), m4->clearCoatRoughnessMap.c_str(), m4->sheenColorMap.c_str(),
                        m4->sheenRoughnessMap.c_str(), m4->anisotropyMap.c_str());
            CHECK(std::fabs(m4->transmission - 0.9f) < 1e-5f && std::fabs(m4->ior - 1.33f) < 1e-5f && std::fabs(m4->thickness - 0.5f) < 1e-5f);
            CHECK(std::fabs(m4->attenuationColor.g - 0.75f) < 1e-5f && std::fabs(m4->attenuationDistance - 2.0f) < 1e-5f);
            CHECK(ends(m4->clearCoatMap, "coat.png") && ends(m4->clearCoatRoughnessMap, "rough.png"));
            CHECK(ends(m4->sheenColorMap, "coat.png") && ends(m4->sheenRoughnessMap, "rough.png") && ends(m4->anisotropyMap, "rough.png"));
            if (MeshRenderer* m0 = find(sc, "M0")) CHECK(m0->transmission == 0.0f && m0->ior == 1.5f && m0->clearCoatMap.empty());
        };
        checkGlass(s, "imported");
        // Saved and loaded (the "matx" record), and the same text again; glow in nits too.
        if (MeshRenderer* m2 = find(s, "M2")) m2->emissiveNits = 500.0f;
        const std::string text = SceneSerializer::Serialize(s);
        CHECK(text.find("  matx") != std::string::npos);
        Scene back{"back"};
        CHECK(SceneSerializer::Deserialize(back, text));
        checkAll(back, "saved and loaded");
        checkGlass(back, "saved and loaded");
        if (MeshRenderer* m2 = find(back, "M2")) CHECK(m2->emissiveNits == 500.0f);
        CHECK(SceneSerializer::Serialize(back) == text);
        // A plain material writes no matx record.
        Scene plain{"plain"};
        plain.CreateGameObject("P")->AddComponent<MeshRenderer>();
        CHECK(SceneSerializer::Serialize(plain).find("matx") == std::string::npos);
        std::filesystem::remove_all(dir);
    }

    TEST_STEP("camera effects' maths (CameraEffects.hpp, DofMath.hpp) and the scene's settings saved and loaded");
    {
        using namespace okay::okr::camfx;
        // The histogram: one bin holds every pixel -> its centre; a few extreme pixels outside the middle shares do not count.
        float bins[kBins] = {};
        bins[BinOf(0.18f)] = 1000.0f;
        CHECK(std::fabs(HistogramMeanLog2(bins) - BinLog2(BinOf(0.18f))) < 1e-4f);
        bins[kBins - 1] = 20.0f;   // 2 % of the pixels very bright (above the 95 % share)
        bins[0] = 300.0f;          // 23 % black (below the 50 % share)
        CHECK(std::fabs(HistogramMeanLog2(bins) - BinLog2(BinOf(0.18f))) < 1e-4f);
        CHECK(BinOf(0.0f) == 0 && BinOf(1e9f) == kBins - 1);
        // Lagarde and de Rousiers' exposure: L -> 1 / (9.6 L); middle grey of a frame averaging L lands at L x exposure = 1 / 9.6.
        CHECK(std::fabs(ExposureForLuminance(0.5f, 0.0f) - 1.0f / 4.8f) < 1e-6f);
        CHECK(std::fabs(ExposureForLuminance(0.5f, 1.0f) - 2.0f / 4.8f) < 1e-6f);   // +1 EV: twice
        // Eye adaptation: exponential, toward the measured value; darkening at half the speed.
        float a = 0.0f;
        for (int i = 0; i < 100; ++i) a = AdaptLog2(a, 4.0f, 0.1f, 1.5f);
        CHECK(std::fabs(a - 4.0f) < 1e-3f);
        const float up = AdaptLog2(0.0f, 1.0f, 0.1f, 1.5f), down = AdaptLog2(1.0f, 0.0f, 0.1f, 1.5f);
        CHECK(std::fabs(up - (1.0f - std::exp(-0.15f))) < 1e-5f && std::fabs((1.0f - down) - (1.0f - std::exp(-0.075f))) < 1e-5f);
        CHECK(std::fabs(BloomStrength(0.6f) - 0.04f) < 1e-6f && BloomStrength(100.0f) == 1.0f);
        // The thin-lens circle: 50 mm at f/2 focused at 2 m, a point at 4 m: A = 25 mm, c = A f |4 - 2| / (4 (2 - 0.05))
        // = 0.3205 mm on a 24 mm sensor -> 13.35 % of the picture's height. In focus: 0.
        const float c = dof::ThinLensCoc(4.0f, 2.0f, 50.0f, 2.0f, 24.0f, 1000.0f);
        CHECK(std::fabs(c - 0.025f * 0.05f * 2.0f / (4.0f * 1.95f) / 0.024f * 1000.0f) < 1e-3f);
        CHECK(dof::ThinLensCoc(2.0f, 2.0f, 50.0f, 2.0f, 24.0f, 1000.0f) == 0.0f && dof::ThinLensCoc(4.0f, 2.0f, 50.0f, 0.0f, 24.0f, 1000.0f) == 0.0f);
        CHECK(std::fabs(dof::ThinLensCoc(4.0f, 2.0f, 50.0f, 4.0f, 24.0f, 1000.0f) * 2.0f - c) < 1e-3f);   // half the aperture, half the circle
        // The .cube reader (Adobe / Resolve text): size, domain, rows with red fastest; the identity table maps to itself.
        Lut3D lut;
        std::string err;
        const std::string cube = "TITLE \"swap\"\n# a comment\nLUT_3D_SIZE 2\nDOMAIN_MIN 0 0 0\nDOMAIN_MAX 1 1 1\n"
                                 "0 0 0\n0 1 0\n1 0 0\n1 1 0\n0 0 1\n0 1 1\n1 0 1\n1 1 1\n";   // red and green swapped
        CHECK(ParseCubeLut(cube, lut, &err) && lut.size == 2);
        float in[3] = {1.0f, 0.0f, 0.25f}, out[3];
        lut.Apply(in, out);
        CHECK(std::fabs(out[0] - 0.0f) < 1e-5f && std::fabs(out[1] - 1.0f) < 1e-5f && std::fabs(out[2] - 0.25f) < 1e-5f);
        CHECK(!ParseCubeLut("LUT_1D_SIZE 4\n", lut, &err) && !err.empty());
        CHECK(!ParseCubeLut("LUT_3D_SIZE 2\n0 0 0\n", lut, &err));   // too few rows
        const Lut3D id = IdentityLut(5);
        const std::vector<std::uint8_t> strip = LutStrip(id);
        Lut3D back;
        CHECK(LutFromStrip(strip.data(), 25, 5, back) && back.size == 5);
        float q[3] = {0.3f, 0.6f, 0.9f}, qo[3];
        back.Apply(q, qo);
        CHECK(std::fabs(qo[0] - 0.3f) < 0.01f && std::fabs(qo[1] - 0.6f) < 0.01f && std::fabs(qo[2] - 0.9f) < 0.01f);
        // Grain noise: in 0..1, about uniform (mean near 0.5), and it changes from frame to frame.
        double sum = 0.0; int changed = 0;
        for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) {
            const float g = GrainNoise((float)x, (float)y, 3.0f);
            CHECK(g >= 0.0f && g < 1.0f);
            sum += g;
            changed += std::fabs(g - GrainNoise((float)x, (float)y, 4.0f)) > 1e-4f;
        }
        CHECK(std::fabs(sum / 4096.0 - 0.5) < 0.03 && changed > 4000);
        // Saved and loaded (the postcam record), and nothing written for the defaults.
        Scene s{"cam"};
        auto& p = s.renderSettings.post;
        CHECK(SceneSerializer::Serialize(s).find("postcam") == std::string::npos);
        p.autoExposure = true; p.exposureCompensation = -0.5f; p.adaptationSpeed = 3.0f; p.gradingLut = "looks/warm film.cube";
        p.lutStrength = 0.75f; p.dofFStop = 2.8f; p.dofFocalLength = 85.0f; p.dofSensorHeight = 15.6f; p.motionBlur = true;
        p.motionBlurShutter = 0.25f; p.filmGrain = 0.2f; p.grainSize = 2.0f;
        p.lensFlare = false; p.lensFlareStrength = 2.5f;   // round 9 (on, 1.0 by default)
        const std::string text = SceneSerializer::Serialize(s);
        Scene b2{"back"};
        CHECK(text.find("postcam") != std::string::npos && SceneSerializer::Deserialize(b2, text));
        const auto& q2 = b2.renderSettings.post;
        CHECK(q2.autoExposure && q2.exposureCompensation == -0.5f && q2.adaptationSpeed == 3.0f && q2.gradingLut == "looks/warm film.cube");
        CHECK(q2.lutStrength == 0.75f && q2.dofFStop == 2.8f && q2.dofFocalLength == 85.0f && q2.dofSensorHeight == 15.6f);
        CHECK(q2.motionBlur && q2.motionBlurShutter == 0.25f && q2.filmGrain == 0.2f && q2.grainSize == 2.0f);
        CHECK(!q2.lensFlare && q2.lensFlareStrength == 2.5f);
        CHECK(SceneSerializer::Serialize(b2) == text);
        {   // a file from before round 9 (its postcam record without the flare keys) loads with the flare on at 1.0; a
            // hostile strength is clamped
            const std::size_t at = text.find("postcam");
            const std::size_t end = text.find('\n', at);
            CHECK(at != std::string::npos && end != std::string::npos);
            const std::string before = text.substr(0, at) + "postcam mblur=1" + text.substr(end);
            const std::string hostile = text.substr(0, at) + "postcam flareStr=1e30 flare=0" + text.substr(end);
            Scene old{"old"}, bad{"bad"};
            CHECK(SceneSerializer::Deserialize(old, before) && old.renderSettings.post.lensFlare &&
                  old.renderSettings.post.lensFlareStrength == 1.0f && old.renderSettings.post.motionBlur);
            CHECK(SceneSerializer::Deserialize(bad, hostile) && !bad.renderSettings.post.lensFlare &&
                  bad.renderSettings.post.lensFlareStrength == 4.0f);
        }
    }

    TEST_STEP("round 10: lamps with a size (Pbr.hpp), the particles' light and soft edge: maths, save and load, presets");
    {
        // A ball lamp 2 m straight up, the mirror ray passing 0.5 m beside its centre: the ball's nearest point is on the
        // line from the centre to the ray, `radius` out; a ray through the ball keeps its own point.
        const Vec3 c{0, 2, 0};
        const Vec3 ray = Vec3{0.5f, 2.0f, 0.0f}.Normalized();
        const Vec3 foot = ray * Vec3::Dot(c, ray);   // the ray's point nearest the centre
        const float miss = (foot - c).Magnitude();
        const Vec3 p1 = pbr::SphereLightPoint(c, ray, 0.2f), p2 = pbr::SphereLightPoint(c, ray, 1.0f);
        CHECK(std::fabs((p1 - c).Magnitude() - 0.2f) < 1e-5f && Vec3::Dot((p1 - c).Normalized(), (foot - c).Normalized()) > 0.9999f);
        CHECK(miss < 1.0f && (p2 - foot).Magnitude() < 1e-5f);
        CHECK((pbr::SphereLightPoint(c, Vec3{0, 1, 0}, 0.2f) - c).Magnitude() < 1e-6f);   // straight at the centre
        CHECK((pbr::SphereLightPoint(c, ray, 0.0f) - c).Magnitude() < 1e-6f);             // a pinpoint
        // A tube from (-1, 2, 0) to (1, 2, 0): the mirror ray toward (0.4, 2, 0) meets it there; one aimed past its end
        // gets the end; a ray that passes over it (z off) gets the point under the ray: a brute-force search agrees.
        const Vec3 a{-1, 2, 0}, b{1, 2, 0};
        CHECK((pbr::TubeLightPoint(a, b, Vec3{0.4f, 2, 0}.Normalized()) - Vec3{0.4f, 2, 0}).Magnitude() < 1e-4f);
        CHECK((pbr::TubeLightPoint(a, b, Vec3{3.0f, 2, 0}.Normalized()) - b).Magnitude() < 1e-5f);
        double worst = 0.0;
        for (const Vec3 rd : {Vec3{0.3f, 2.0f, 0.7f}, Vec3{-0.8f, 1.0f, -0.2f}, Vec3{0.1f, 0.5f, 2.0f}}) {
            const Vec3 rr = rd.Normalized();
            float best = 1e9f, bestT = 0.0f;
            for (int k = 0; k <= 2000; ++k) {
                const float t = (float)k / 2000.0f;
                const Vec3 q = a + (b - a) * t;
                const float d = (q - rr * Vec3::Dot(q, rr)).Magnitude();
                if (d < best) { best = d; bestT = t; }
            }
            worst = std::max(worst, (double)(pbr::TubeLightPoint(a, b, rr) - (a + (b - a) * bestT)).Magnitude());
        }
        std::printf("  the tube's nearest point against a search over 2001 points: worst %.5f m apart\n", worst);
        CHECK(worst < 2e-3);
        CHECK(std::fabs(pbr::LampAlpha(0.1f, 0.5f, 2.5f) - 0.2f) < 1e-6f && pbr::LampAlpha(0.9f, 5.0f, 1.0f) == 1.0f &&
              pbr::LampAlpha(0.3f, 0.0f, 1.0f) == 0.3f);

        // The light's sample carries the lamp's size for point and spot lights only, hostile values held.
        Scene s{"lamps"};
        GameObject* lg = s.CreateGameObject("Lamp");
        Light* l = lg->AddComponent<Light>();
        l->type = Light::Type::Point; l->sourceRadius = 0.15f; l->sourceLength = 1.2f;
        GameObject* sg = s.CreateGameObject("Sun");
        Light* sl = sg->AddComponent<Light>();
        sl->sourceRadius = 0.5f; sl->sourceLength = 2.0f;   // a directional light has no size
        GameObject* pg = s.CreateGameObject("Smoke");
        ParticleSystem* ps = pg->AddComponent<ParticleSystem>();
        CHECK(ps->lighting == 1.0f && ps->receiveShadows && ps->softness == 0.3f);   // on by default (rule 17)
        CHECK(SceneSerializer::Serialize(s).find("particleslight") == std::string::npos);   // nothing written for the defaults
        ps->lighting = 0.25f; ps->receiveShadows = false; ps->softness = 0.8f;
        ApplySceneLight(s);
        bool sawLamp = false, sawSun = false;
        for (const LightSample& ls : SceneLights::List()) {
            if (ls.type == 1) { sawLamp = true; CHECK(std::fabs(ls.sourceRadius - 0.15f) < 1e-6f && std::fabs(ls.sourceHalfLength - 0.6f) < 1e-6f); }
            if (ls.type == 0) { sawSun = true; CHECK(ls.sourceRadius == 0.0f && ls.sourceHalfLength == 0.0f); }
        }
        CHECK(sawLamp && sawSun);
        const std::string text = SceneSerializer::Serialize(s);
        CHECK(text.find("lightsize 0.15 1.2") != std::string::npos && text.find("particleslight 0.25 0 0.8") != std::string::npos);
        Scene back{"back"};
        CHECK(SceneSerializer::Deserialize(back, text));
        const Light* bl = nullptr;
        const ParticleSystem* bp = nullptr;
        for (const auto& go : back.Objects()) {
            if (go->name == "Lamp") bl = go->GetComponent<Light>();
            if (auto* q = go->GetComponent<ParticleSystem>()) bp = q;
        }
        CHECK(bl && bl->sourceRadius == 0.15f && bl->sourceLength == 1.2f);
        CHECK(bp && bp->lighting == 0.25f && !bp->receiveShadows && bp->softness == 0.8f);
        CHECK(SceneSerializer::Serialize(back) == text);
        {   // a file from before round 10 (no such records): a pinpoint lamp, particles lit with a 0.3 m soft edge; a
            // hand-edited file's endless or negative values are held
            auto without = [](std::string t, const char* key) {
                const std::size_t at = t.find(key);
                if (at == std::string::npos) return t;
                const std::size_t line = t.rfind('\n', at), end = t.find('\n', at);
                return t.substr(0, line) + t.substr(end);
            };
            auto replaced = [](std::string t, const char* key, const char* with) {
                const std::size_t at = t.find(key), end = t.find('\n', at);
                return at == std::string::npos ? t : t.substr(0, at) + with + t.substr(end);
            };
            Scene old{"old"}, bad{"bad"};
            CHECK(SceneSerializer::Deserialize(old, without(without(text, "lightsize"), "particleslight")));
            CHECK(SceneSerializer::Deserialize(bad, replaced(replaced(text, "lightsize", "lightsize -3 1e30"), "particleslight", "particleslight 7 1 -2")));
            for (const auto& go : old.Objects()) {
                if (go->name == "Lamp") CHECK(go->GetComponent<Light>()->sourceRadius == 0.0f && go->GetComponent<Light>()->sourceLength == 0.0f);
                if (auto* q = go->GetComponent<ParticleSystem>()) CHECK(q->lighting == 1.0f && q->receiveShadows && q->softness == 0.3f);
            }
            for (const auto& go : bad.Objects()) {
                if (go->name == "Lamp") CHECK(go->GetComponent<Light>()->sourceRadius == 0.0f && go->GetComponent<Light>()->sourceLength == 1000.0f);
                if (auto* q = go->GetComponent<ParticleSystem>()) CHECK(q->lighting == 1.0f && q->receiveShadows && q->softness == 0.0f);
            }
        }
        // The presets: what shines by itself is not lit by the scene; smoke, dust, rain and snow are.
        ParticleSystem preset;
        using PP = ParticleSystem::Preset;
        for (PP which : {PP::Fire, PP::Sparks, PP::Explosion, PP::Magic}) { preset.ApplyPreset(which); CHECK(preset.lighting == 0.0f); }
        for (PP which : {PP::Smoke, PP::Rain, PP::Snow, PP::Dust}) { preset.ApplyPreset(which); CHECK(preset.lighting == 1.0f && preset.receiveShadows); }
        // The switches reach the renderer's settings (DisplaySettings; OKAY_PARTICLE_LIGHTING, OKAY_SOFT_PARTICLES).
        {
            SceneRenderer::ScreenSettings on;
            CHECK(on.particleLighting && on.softParticles);
            CHECK(DisplaySettings::SetRendererSwitch(RendererSwitch::ParticleLighting, 0));
            CHECK(DisplaySettings::SetRendererSwitch(RendererSwitch::SoftParticles, 0));
            SceneRenderer::ScreenSettings off;
            CHECK(!off.particleLighting && !off.softParticles);
            DisplaySettings::ClearRendererChoices();
            SceneRenderer::ScreenSettings again;
            CHECK(again.particleLighting && again.softParticles);
        }
    }

    TEST_STEP("round 11: what a see-through caster lets through (ShadowTransmittance), the height picture saved and loaded, the switches");
    {
        // Hand-worked values of the rule (Pbr.hpp): add + mul x the picture (white here).
        auto through = [](float r, float g, float b, float alpha, float transmission, float ior, const float att[3], float attDist,
                          float thickness, float out[3]) {
            const float c[3] = {r, g, b};
            float add[3], mul[3];
            pbr::ShadowTransmittance(c, alpha, transmission, ior, att, attDist, thickness, add, mul);
            for (int k = 0; k < 3; ++k) out[k] = add[k] + mul[k];
        };
        const float white[3] = {1, 1, 1};
        float t[3];
        through(1, 1, 1, 1.0f, 0.0f, 1.5f, white, 0.0f, 0.1f, t);            // opaque: nothing
        CHECK(t[0] == 0.0f && t[1] == 0.0f && t[2] == 0.0f);
        through(1, 1, 1, 0.0f, 0.0f, 1.5f, white, 0.0f, 0.1f, t);            // invisible: everything
        CHECK(t[0] == 1.0f && t[1] == 1.0f && t[2] == 1.0f);
        through(1, 1, 1, 0.5f, 0.0f, 1.5f, white, 0.0f, 0.1f, t);            // half see-through white: half
        CHECK(std::fabs(t[0] - 0.5f) < 1e-6f && std::fabs(t[2] - 0.5f) < 1e-6f);
        through(1, 0, 0, 0.5f, 0.0f, 1.5f, white, 0.0f, 0.1f, t);            // half see-through red: 0.5 x mix(1, c, 0.5)
        CHECK(std::fabs(t[0] - 0.5f) < 1e-6f && std::fabs(t[1] - 0.25f) < 1e-6f && std::fabs(t[2] - 0.25f) < 1e-6f);
        through(0.2f, 0.8f, 0.3f, 1.0f, 1.0f, 1.5f, white, 0.0f, 0.1f, t);   // clear glass: (1 - 0.04) x its colour
        CHECK(std::fabs(t[0] - 0.96f * 0.2f) < 1e-6f && std::fabs(t[1] - 0.96f * 0.8f) < 1e-6f && std::fabs(t[2] - 0.96f * 0.3f) < 1e-6f);
        const float amber[3] = {1.0f, 0.5f, 0.25f};
        through(1, 1, 1, 1.0f, 1.0f, 1.0f, amber, 0.2f, 0.4f, t);            // absorbing glass, twice the tint distance thick, no Fresnel loss
        CHECK(std::fabs(t[0] - 1.0f) < 1e-6f && std::fabs(t[1] - 0.25f) < 1e-6f && std::fabs(t[2] - 0.0625f) < 1e-6f);
        through(1, 1, 1, 1.0f, 0.5f, 1.5f, white, 0.0f, 0.1f, t);            // half glass, half solid: half of the glass's share
        CHECK(std::fabs(t[0] - 0.48f) < 1e-6f);
        float lo[3], hi[3];
        through(0.3f, 0.6f, 0.9f, 0.3f, 0.0f, 1.5f, white, 0.0f, 0.1f, hi);
        through(0.3f, 0.6f, 0.9f, 0.7f, 0.0f, 1.5f, white, 0.0f, 0.1f, lo);  // more opaque: less through, in every channel
        CHECK(lo[0] < hi[0] && lo[1] < hi[1] && lo[2] < hi[2] && lo[0] >= 0.0f && hi[2] <= 1.0f);

        // The height picture's record ("relief"): written only when a picture is set, read back, the same text again.
        Scene s{"wall scene"};
        GameObject* wall = s.CreateGameObject("Wall");
        auto* mr = wall->AddComponent<MeshRenderer>();
        mr->heightMap = "bricks height.png"; mr->heightScale = 0.08f; mr->heightShadows = false; mr->heightClipEdges = true;
        s.CreateGameObject("Plain")->AddComponent<MeshRenderer>();
        const std::string text = SceneSerializer::Serialize(s);
        CHECK(text.find("  relief") != std::string::npos && text.find("  relief") == text.rfind("  relief"));   // one record: the wall's
        Scene back{"back"};
        CHECK(SceneSerializer::Deserialize(back, text));
        CHECK(SceneSerializer::Serialize(back) == text);
        for (const auto& go : back.Objects()) {
            const MeshRenderer* m = go->GetComponent<MeshRenderer>();
            if (go->name == "Wall") CHECK(m && m->heightMap == "bricks height.png" && m->heightScale == 0.08f && !m->heightShadows && m->heightClipEdges);
            if (go->name == "Plain") CHECK(m && m->heightMap.empty() && m->heightScale == 0.05f && m->heightShadows && !m->heightClipEdges);
        }
        // Hostile values: a depth that is not a number or far too large is held to 0..0.5.
        auto replaced = [](std::string txt, const char* key, const char* with) {
            const std::size_t at = txt.find(key), end = txt.find('\n', at);
            return at == std::string::npos ? txt : txt.substr(0, at) + with + txt.substr(end);
        };
        Scene bad{"bad"}, nan{"nan"};
        CHECK(SceneSerializer::Deserialize(bad, replaced(text, "  relief", "  relief map=\"h.png\" scale=1e30 shadows=1 clip=0")));
        CHECK(SceneSerializer::Deserialize(nan, replaced(text, "  relief", "  relief map=\"h.png\" scale=nan")));
        for (const auto& go : bad.Objects())
            if (go->name == "Wall") CHECK(go->GetComponent<MeshRenderer>()->heightScale == 0.5f && go->GetComponent<MeshRenderer>()->heightMap == "h.png");
        for (const auto& go : nan.Objects())
            if (go->name == "Wall") { const float v = go->GetComponent<MeshRenderer>()->heightScale; CHECK(v >= 0.0f && v <= 0.5f); }
        // Round 13: Light Spread (MeshRenderer::subsurfaceRadius) in the "matx" record, only when it differs from 0.01;
        // held to 0..0.5 m, a NaN back to 0.01.
        {
            Scene k{"skin"};
            auto* sk = k.CreateGameObject("Skin")->AddComponent<MeshRenderer>();
            sk->subsurface = 1.0f; sk->subsurfaceRadius = 0.025f;
            k.CreateGameObject("Plain")->AddComponent<MeshRenderer>();
            const std::string kt = SceneSerializer::Serialize(k);
            CHECK(kt.find(" sssRad=0.025") != std::string::npos && kt.find("sssRad") == kt.rfind("sssRad"));
            Scene kb{"skin back"};
            CHECK(SceneSerializer::Deserialize(kb, kt) && SceneSerializer::Serialize(kb) == kt);
            for (const auto& go : kb.Objects()) {
                if (go->name == "Skin") CHECK(go->GetComponent<MeshRenderer>()->subsurfaceRadius == 0.025f);
                if (go->name == "Plain") CHECK(go->GetComponent<MeshRenderer>()->subsurfaceRadius == 0.01f);
            }
            auto swapped = [](std::string txt, const char* from, const char* to) { const std::size_t at = txt.find(from);
                return at == std::string::npos ? txt : txt.substr(0, at) + to + txt.substr(at + std::strlen(from)); };
            Scene kh{"skin hostile"}, kn{"skin nan"};
            CHECK(SceneSerializer::Deserialize(kh, swapped(kt, "sssRad=0.025", "sssRad=1e30")));
            CHECK(SceneSerializer::Deserialize(kn, swapped(kt, "sssRad=0.025", "sssRad=nan")));
            for (const auto& go : kh.Objects()) if (go->name == "Skin") CHECK(go->GetComponent<MeshRenderer>()->subsurfaceRadius == 0.5f);
            for (const auto& go : kn.Objects()) if (go->name == "Skin") CHECK(go->GetComponent<MeshRenderer>()->subsurfaceRadius == 0.01f);
        }
        // Round 12: a cut-out material ("cutout" record, only when set) and a particle system that casts no shadow
        // ("particlesshadow 0", only when off); old files load with no cut-out and casting particles; hostile levels held.
        {
            Scene c{"cutouts"};
            GameObject* fence = c.CreateGameObject("Fence");
            auto* fm = fence->AddComponent<MeshRenderer>();
            fm->texture = "fence.png"; fm->alphaCutoff = 0.4f; fm->color.a = 0.5f;
            c.CreateGameObject("Plain")->AddComponent<MeshRenderer>();
            auto* smoke = c.CreateGameObject("Smoke")->AddComponent<ParticleSystem>();
            auto* fire = c.CreateGameObject("Fire")->AddComponent<ParticleSystem>();
            fire->castShadows = false;
            CHECK(smoke->castShadows && !fm->Blended() && fm->CutOut());   // a cut-out with alpha 0.5 is still solid where not cut
            const std::string ct = SceneSerializer::Serialize(c);
            CHECK(ct.find("  cutout level=0.4") != std::string::npos && ct.find("  cutout") == ct.rfind("  cutout"));
            CHECK(ct.find("  particlesshadow 0") != std::string::npos && ct.find("particlesshadow") == ct.rfind("particlesshadow"));
            Scene cb{"cutouts back"};
            CHECK(SceneSerializer::Deserialize(cb, ct));
            CHECK(SceneSerializer::Serialize(cb) == ct);
            for (const auto& go : cb.Objects()) {
                if (go->name == "Fence") CHECK(go->GetComponent<MeshRenderer>()->alphaCutoff == 0.4f);
                if (go->name == "Plain") CHECK(go->GetComponent<MeshRenderer>()->alphaCutoff == 0.0f && !go->GetComponent<MeshRenderer>()->CutOut());
                if (go->name == "Smoke") CHECK(go->GetComponent<ParticleSystem>()->castShadows);
                if (go->name == "Fire") CHECK(!go->GetComponent<ParticleSystem>()->castShadows);
            }
            auto without = [](std::string txt, const char* key) {
                for (std::size_t at; (at = txt.find(key)) != std::string::npos;) txt.erase(txt.rfind('\n', at), txt.find('\n', at) - txt.rfind('\n', at));
                return txt;
            };
            Scene old{"old"}, hostile{"hostile"};
            CHECK(SceneSerializer::Deserialize(old, without(without(ct, "  cutout"), "  particlesshadow")));
            for (const auto& go : old.Objects()) {
                if (go->name == "Fence") CHECK(go->GetComponent<MeshRenderer>()->alphaCutoff == 0.0f);
                if (go->name == "Fire") CHECK(go->GetComponent<ParticleSystem>()->castShadows);
            }
            CHECK(SceneSerializer::Deserialize(hostile, replaced(ct, "  cutout", "  cutout level=1e30")));
            for (const auto& go : hostile.Objects())
                if (go->name == "Fence") CHECK(go->GetComponent<MeshRenderer>()->alphaCutoff == 1.0f);
            Scene hn{"hostile nan"};
            CHECK(SceneSerializer::Deserialize(hn, replaced(ct, "  cutout", "  cutout level=nan")));
            for (const auto& go : hn.Objects())
                if (go->name == "Fence") CHECK(go->GetComponent<MeshRenderer>()->alphaCutoff == 0.0f);
            // The presets: what glows (fire, sparks, magic, the explosion's fireball) and thin rain cast none; smoke, snow, dust do.
            ParticleSystem pp;
            const std::pair<ParticleSystem::Preset, bool> want[] = {
                {ParticleSystem::Preset::Fire, false}, {ParticleSystem::Preset::Smoke, true}, {ParticleSystem::Preset::Sparks, false},
                {ParticleSystem::Preset::Explosion, false}, {ParticleSystem::Preset::Rain, false}, {ParticleSystem::Preset::Snow, true},
                {ParticleSystem::Preset::Magic, false}, {ParticleSystem::Preset::Dust, true}};
            for (const auto& w : want) { pp.ApplyPreset(w.first); CHECK(pp.castShadows == w.second); }
            // Round 15: a flipbook ("particlessheet", only when the picture has more than one frame); hostile grids held.
            Scene fb{"flipbook"};
            auto* sheet = fb.CreateGameObject("Sheet")->AddComponent<ParticleSystem>();
            sheet->sheetColumns = 4; sheet->sheetRows = 2; sheet->sheetCycles = 1.5f; sheet->sheetBlend = false;
            fb.CreateGameObject("Plain")->AddComponent<ParticleSystem>();
            const std::string ft = SceneSerializer::Serialize(fb);
            CHECK(ft.find("  particlessheet 4 2 1.5 0") != std::string::npos && ft.find("particlessheet") == ft.rfind("particlessheet"));
            Scene fbb{"flipbook back"};
            CHECK(SceneSerializer::Deserialize(fbb, ft));
            CHECK(SceneSerializer::Serialize(fbb) == ft);
            for (const auto& go : fbb.Objects()) {
                const ParticleSystem* q = go->GetComponent<ParticleSystem>();
                if (go->name == "Sheet") CHECK(q->sheetColumns == 4 && q->sheetRows == 2 && q->sheetCycles == 1.5f && !q->sheetBlend && q->Flipbook());
                if (go->name == "Plain") CHECK(!q->Flipbook() && q->sheetBlend);
            }
            Scene fh{"flipbook hostile"};
            CHECK(SceneSerializer::Deserialize(fh, replaced(ft, "  particlessheet", "  particlessheet -3 9999 nan 1")));
            for (const auto& go : fh.Objects())
                if (go->name == "Sheet") {
                    const ParticleSystem* q = go->GetComponent<ParticleSystem>();
                    CHECK(q->sheetColumns == 1 && q->sheetRows == 64 && q->sheetCycles == 1.0f && q->sheetBlend);
                }
            // The gathering: a two-frame sheet a quarter through a 10 s life gives frame 0's cell and the next frame half mixed.
            {
                Scene gs{"flipbook gather"};
                GameObject* go = gs.CreateGameObject("Book");
                auto* ps = go->AddComponent<ParticleSystem>();
                ps->emissionRate = 0.0f; ps->burstCount = 1; ps->startLifetime = 10.0f; ps->startLifetimeRandom = 0.0f;
                ps->startVelocity = Vec3{0, 0, 0}; ps->velocityRandom = 0.0f; ps->gravityModifier = 0.0f; ps->windInfluence = 0.0f;
                ps->sheetColumns = 2; ps->sheetRows = 1;
                gs.Start(); gs.Update(0.01f);
                for (int k = 0; k < 25; ++k) gs.Update(0.1f);
                rhi::ParticlePass gather;
                gather.Begin(rhi::ParticleView::FromCamera(Mat4::Perspective(60.0f, 1.0f, 0.1f, 50.0f) * Mat4::LookAt(Vec3{0, 0, 5}, Vec3{0, 0, 0}, Vec3{0, 1, 0}), Vec3{0, 0, 5}));
                gather.AddScene(gs, nullptr, nullptr);
                CHECK(gather.InstanceData().size() == 1 && gather.SheetData().size() == 3 && gather.BatchData().size() == 1);
                if (gather.InstanceData().size() == 1 && gather.SheetData().size() == 3) {
                    const rhi::ParticleInstance& q = gather.InstanceData()[0];
                    std::printf("  flipbook gather: cell %.2f %.2f %.2f %.2f, next +%.2f, mixed %.2f\n", q.uv[0], q.uv[1], q.uv[2], q.uv[3],
                                gather.SheetData()[0], gather.SheetData()[2]);
                    CHECK(q.uv[0] == 0.0f && q.uv[2] == 0.5f && q.uv[1] == 0.0f && q.uv[3] == 1.0f);
                    CHECK(gather.SheetData()[0] == 0.5f && std::fabs(gather.SheetData()[2] - 0.5f) < 0.03f && gather.BatchData()[0].sheetBlend);
                }
            }
        }
        // Which way v grows across a face, in the vertex colour's alpha (ExpandMesh; lit's parallax march reads it): 1 where
        // it is along normal x tangent, 0 where the uvs are mirrored. A panel facing up with u along +x: v along -z is the
        // first kind, v along +z the second.
        {
            Mesh panel = Mesh::Plane(2.0f);
            std::vector<float> pv;
            panel.uvs = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};   // v = 0.5 - z / 2
            ExpandMesh(panel, pv);
            bool allOne = !pv.empty(), allZero = true;
            for (std::size_t c = 0; c < pv.size() / kSceneFloatsPerVertex; ++c) allOne = allOne && pv[c * kSceneFloatsPerVertex + 14] == 1.0f;
            panel.uvs = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};   // v = 0.5 + z / 2: mirrored
            ExpandMesh(panel, pv);
            for (std::size_t c = 0; c < pv.size() / kSceneFloatsPerVertex; ++c) allZero = allZero && pv[c * kSceneFloatsPerVertex + 14] == 0.0f;
            CHECK(allOne && allZero && pv.size() == 6 * (std::size_t)kSceneFloatsPerVertex);
        }
        // The switches reach the renderer's settings (DisplaySettings; OKAY_SEETHROUGH_SHADOWS, OKAY_RELIEF).
        SceneRenderer::ScreenSettings on;
        CHECK(on.seeThroughShadows && on.relief);
        CHECK(DisplaySettings::SetRendererSwitch(RendererSwitch::SeeThroughShadows, 0));
        CHECK(DisplaySettings::SetRendererSwitch(RendererSwitch::Relief, 0));
        SceneRenderer::ScreenSettings off;
        CHECK(!off.seeThroughShadows && !off.relief);
        DisplaySettings::ClearRendererChoices();
        SceneRenderer::ScreenSettings again;
        CHECK(again.seeThroughShadows && again.relief);
    }

    TEST_STEP("soft shadows' maths (ShadowMath.hpp): the light's size, the penumbra by similar triangles, a round light's edge");
    {
        // The sun's half angle from Soft Edges (0: about the real sun's 0.27 degrees) and a lamp's radius; the same numbers
        // the ray-traced shadows use.
        CHECK(std::fabs(shadowmath::SunHalfAngle(0.0f) - 0.0047f) < 1e-6f && std::fabs(shadowmath::SunHalfAngle(1.0f) - 0.0447f) < 1e-6f);
        CHECK(shadowmath::SunHalfAngle(-1.0f) == shadowmath::SunHalfAngle(0.0f) && shadowmath::SunHalfAngle(5.0f) == shadowmath::SunHalfAngle(1.0f));
        CHECK(std::fabs(shadowmath::LightSourceRadius(0.0f) - 0.02f) < 1e-6f && std::fabs(shadowmath::LightSourceRadius(1.0f) - 0.32f) < 1e-6f);
        // Similar triangles: a 1 m light 10 m away, a blocker 2 m in front of the receiver: 1 x 2 / 8 = 0.25 m; touching: 0.
        CHECK(std::fabs(shadowmath::PenumbraWidth(1.0f, 10.0f, 2.0f) - 0.25f) < 1e-6f && shadowmath::PenumbraWidth(1.0f, 10.0f, 0.0f) == 0.0f);
        CHECK(shadowmath::PenumbraWidth(0.5f, 10.0f, 4.0f) > shadowmath::PenumbraWidth(0.5f, 10.0f, 2.0f));
        // The sun: 2 tan(half angle) x gap (0.1 rad, 3 m: 0.6027 m).
        CHECK(std::fabs(shadowmath::SunPenumbraWidth(0.1f, 3.0f) - 2.0f * std::tan(0.1f) * 3.0f) < 1e-6f);
        // A round light's covered share across an edge: 1/2 at the centre, 0 and 1 past the rim, and 10 % / 90 % at
        // +/-0.687 of its radius (the 10-90 % width the GL test compares with: 0.687 of the penumbra's full width).
        CHECK(std::fabs(shadowmath::DiscCoveredShare(0.0f, 1.0f) - 0.5f) < 1e-6f);
        CHECK(shadowmath::DiscCoveredShare(1.2f, 1.0f) == 0.0f && shadowmath::DiscCoveredShare(-1.2f, 1.0f) == 1.0f);
        CHECK(std::fabs(shadowmath::DiscCoveredShare(0.687f, 1.0f) - 0.1f) < 0.002f && std::fabs(shadowmath::DiscCoveredShare(-0.687f, 1.0f) - 0.9f) < 0.002f);
        float prev = 1.0f;
        for (int k = -10; k <= 10; ++k) {   // falls all the way across
            const float v = shadowmath::DiscCoveredShare(k * 0.1f, 1.0f);
            CHECK(v <= prev + 1e-6f);
            prev = v;
        }
    }

    TEST_MAIN_RESULT();
}
