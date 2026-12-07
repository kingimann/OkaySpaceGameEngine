// OkayRenderer on a real API (docs/rendering/okay_renderer.md): bgfx's OpenGL backend under Xvfb with Mesa
// (tests/run_under_xvfb.sh). Real pixels, compared with the renderers we have:
//   * the box scene against the CPU software renderer (rhitest::CheckAgainstSoftware, the check the D3D11 / D3D12
//     renderer tests use), and against the old OpenGL renderer's frame of the same scene (the reference picture: the
//     current renderer's output) within a tolerance;
//   * the material: an unlit box shows its colour exactly; a red point light lights only what it reaches;
//   * the sun's shadow: the floor under a raised box is darker than open floor, and darker than with shadows off;
//   * a texture; a transparent object blends.
// Skips (77) without a display or when bgfx's OpenGL does not start here.
//
// Another backend: OKAY_RENDERER_TEST_BACKEND=d3d11|d3d12|vulkan runs the same checks on it (Windows CI: Direct3D 11 and
// 12 on WARP with OKAY_RENDERER_ADAPTER=warp, the job "OkayRenderer on Windows (WARP)"). Then the backend must start
// (exit 1 if not, never a skip), and the comparisons with the old OpenGL renderer run only where it can draw ($DISPLAY).
#include "test_framework.hpp"
#include "renderer_box_scene.hpp"
#include "gl_test_context.hpp"
#include "okay/Render/OkayRenderer/OkayRenderer.hpp"
#include "okay/Render/OkayRenderer/SceneRenderer.hpp"
#include "okay/Render/OkayRenderer/ShaderCompile.hpp"
#include "okay/Render/GLRenderer.hpp"
#include "okay/Debug/GpuTimer.hpp"
#include "okay/Render/Visibility.hpp"
#include "okay/Components/LODGroup.hpp"
#include "okay/Components/SkinnedMesh.hpp"
#include "okay/Render/OkayRenderer/ShaderCompile.hpp"
#include "okay/Render/OkayRenderer/Pbr.hpp"
#include "okay/Render/OkayRenderer/RayTracing.hpp"
#include "okay/Render/OkayRenderer/EngineShaders.hpp"

#include <filesystem>
#include <system_error>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace okay;
using namespace okay::okr;

namespace {

// A light grey floor slab, 0.2 thick, its top at y = 0, `size` across (the shadow scenes below).
void AddLightFloor(Scene& s, float size) {
    GameObject* floor = s.CreateGameObject("Floor");
    auto* fr = floor->AddComponent<MeshRenderer>();
    fr->mesh = Mesh::Cube(1.0f);
    fr->color = Color::FromBytes(220, 220, 220);
    floor->transform->localPosition = Vec3{0, -0.1f, 0};
    floor->transform->localScale = Vec3{size, 0.2f, size};
}

double MeanAbs(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b, int* bigDiffs) {
    double sum = 0; int n = 0; int big = 0;
    for (std::size_t i = 0; i + 3 < a.size() && i + 3 < b.size(); i += 4) {
        if (a[i + 3] == 0 && b[i + 3] == 0) continue;
        int m = 0;
        for (int k = 0; k < 3; ++k) { const int d = std::abs((int)a[i + k] - (int)b[i + k]); sum += d; m = d > m ? d : m; }
        big += m > 40;
        ++n;
    }
    if (bigDiffs) *bigDiffs = big;
    return n ? sum / (3.0 * n) : 255.0;
}

float Luma(const std::vector<std::uint8_t>& px, std::size_t at) {
    return at + 2 < px.size() ? 0.2126f * px[at] + 0.7152f * px[at + 1] + 0.0722f * px[at + 2] : -1.0f;
}

// Draw one full-screen pass of `program` (an .okayshader program text with `attribute vec2 a_position;` and a texture
// slot `tex`) into a w x 1 RGBA8 target and read it back: the device-level probe of the texture checks (cube faces and
// levels, compressed formats). `lod` goes to the program's u_lod.x. Empty when anything fails (printed).
std::vector<std::uint8_t> Probe(Device& dev, const std::string& program, okr::TextureHandle tex, const SamplerDesc& sd, float lod, int w) {
    std::vector<std::uint8_t> out;
    ShaderTarget target;
    if (!ShaderTargetFor(dev.GetCaps().backend, target)) return out;
    const ProgramBinaries b = BuildProgram(program, oshader::ProgramOptions(), target, "probe.okayshader");
    if (!b.ok) { std::printf("  probe program: %s\n", b.error.c_str()); return out; }
    const ProgramHandle prog = dev.CreateProgram(ToProgramDesc(b));
    if (!prog.Valid()) { std::printf("  probe program refused: %s\n", dev.LastError().c_str()); return out; }
    RenderTargetDesc rd; rd.width = w; rd.height = 1; rd.depth = false; rd.readBack = true;
    const RenderTargetHandle rt = dev.CreateRenderTarget(rd);
    const float quad[12] = {-1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1};
    VertexLayout vl; vl.Add(Attrib::Position, 2);
    const VertexBufferHandle vb = dev.CreateVertexBuffer(vl, quad, 6);
    ViewDesc v; v.target = rt; v.width = w; v.height = 1; v.clearColor = true;
    dev.SetView(0, v);
    const float l[4] = {lod, 0, 0, 0};
    dev.SetUniform(dev.FindUniform(prog, "u_lod"), l);
    dev.SetTexture(0, dev.FindUniform(prog, "s_tex"), tex, sd);
    dev.SetVertexBuffer(vb);
    RenderState st; st.depth = RenderState::Depth::Off; st.depthWrite = false; st.cull = RenderState::Cull::None;
    dev.SetState(st);
    dev.Submit(0, prog);
    out.assign((std::size_t)w * 4u, 0);
    if (!dev.ReadRenderTarget(rt, out.data())) { std::printf("  probe read-back: %s\n", dev.LastError().c_str()); out.clear(); }
    dev.Destroy(vb); dev.Destroy(rt); dev.Destroy(prog);
    return out;
}

bool Near(const std::uint8_t* px, int r, int g, int b, int tol) {
    return std::abs(px[0] - r) <= tol && std::abs(px[1] - g) <= tol && std::abs(px[2] - b) <= tol;
}

} // namespace

int main() {
    RUN_SUITE("okay_renderer_gl");
    Backend want = Backend::OpenGL;
    const char* named = std::getenv("OKAY_RENDERER_TEST_BACKEND");
    if (named && *named && (!ParseBackend(named, want) || want == Backend::Auto || want == Backend::Software || want == Backend::Noop)) {
        std::printf("FAIL: OKAY_RENDERER_TEST_BACKEND=%s is not a GPU backend\n", named);
        return 1;
    }
    const bool asked = want != Backend::OpenGL;   // a backend named on purpose must run: no skip
    if (!asked && !std::getenv("DISPLAY")) { std::printf("SKIP: no $DISPLAY (run through tests/run_under_xvfb.sh)\n"); return 77; }
    Config cfg; cfg.backend = want; cfg.readEnvironment = false; cfg.allowSoftwareFallback = false;
    if (const char* a = std::getenv("OKAY_RENDERER_ADAPTER")) cfg.device.softwareAdapter = std::strcmp(a, "warp") == 0;
    auto r = OkayRenderer::Create(cfg);
    std::printf("  %s\n", r->GetChoice().Summary().c_str());
    if (r->ActiveBackend() != want) {
        if (asked) { std::printf("FAIL: %s did not start\n", BackendName(want)); return 1; }
        std::printf("SKIP: bgfx's OpenGL backend did not start here\n");
        return 77;
    }
    const bool canOldGl = std::getenv("DISPLAY") != nullptr;   // the old GL renderer's reference frames (Xvfb)
    const Caps& caps = r->GetDevice()->GetCaps();
    std::printf("  renderer %s, %s, depth %s, origin %s, max texture %u\n", caps.rendererName.c_str(), caps.adapter.c_str(),
                caps.homogeneousDepth ? "-1..1" : "0..1", caps.originBottomLeft ? "bottom-left" : "top-left", caps.maxTextureSize);
    const char* shots = std::getenv("OKAY_TEST_SHOTS");   // optional: save the pictures there
    // Ray tracing is on by default where the device has compute; the steps before the ray tracing ones check the shadow
    // maps and compare pictures with the old OpenGL renderer, so they take the shadow maps (the ray tracing steps below
    // turn it on and compare the two).
    const bool rtDefault = SceneRenderer::RayTracing();
    SceneRenderer::RayTracing() = false;

    TEST_STEP("the box scene: OkayRenderer (OpenGL) against the software renderer");
    rhitest::BoxScene b;
    const float clear[4] = {0, 0, 0, 0};
    std::vector<std::uint8_t> okr = rhitest::Bytes(r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear), b.W, b.H);
    CHECK(r->GpuFrames() == 1 && !r->FellBack());
    rhitest::CheckAgainstSoftware(b, okr, (std::string("OkayRenderer ") + BackendName(want)).c_str(), shots, "okr_gl_box");
    {   // the unlit box shows exactly its colour (no lighting, no tone mapping)
        const std::size_t at = b.Pixel(Vec3{0.0f, 0.0f, 0.6f});
        std::printf("  unlit box pixel: %d %d %d %d\n", okr[at], okr[at + 1], okr[at + 2], okr[at + 3]);
        CHECK(std::abs((int)okr[at] - 200) <= 2 && std::abs((int)okr[at + 1] - 120) <= 2 && std::abs((int)okr[at + 2] - 40) <= 2);
        CHECK(okr[at + 3] == 255);
        const std::size_t corner = 0;   // top-left: sky, nothing drawn -> the clear colour (transparent)
        CHECK(okr[corner + 3] == 0);
    }

    TEST_STEP("the same scene against the old OpenGL renderer (the reference picture)");
    {
        std::unique_ptr<platform::Window> win;
        const int rc = canOldGl ? gltest::OpenContext("okr-reference", 64, 64, win) : 77;
        if (rc != 0) {
            std::printf("  (old OpenGL renderer not available here: %d; reference comparison not run)\n", rc);
        } else {
            GLRenderer old;
            const std::uint32_t* px = old.RenderToPixels(b.s, b.vp, b.eye, b.W, b.H, 1, 0, 0, 0, 0, nullptr);
            const std::vector<std::uint8_t> ref = rhitest::Bytes(px, b.W, b.H);
            old.Destroy();
            platform::Default()->ReleaseCurrent();
            CHECK(px != nullptr);
            int big = 0, coverDiff = 0;
            for (std::size_t i = 3; i < ref.size(); i += 4) coverDiff += (ref[i] > 0) != (okr[i] > 0);
            const double mean = MeanAbs(okr, ref, &big);
            std::printf("  against the old GL renderer: mean colour difference %.2f, pixels off by more than 40: %d, coverage differs at %d of %d\n",
                        mean, big, coverDiff, b.W * b.H);
            CHECK(mean < 6.0);
            CHECK(big <= b.W * b.H / 50);
            CHECK(coverDiff <= b.W * b.H / 40);
            if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_box_oldgl.png", rhitest::FlipRows(ref.data(), b.W, b.H), b.W, b.H);
            // A second OkayRenderer frame after the other GL context was used: still right.
            std::vector<std::uint8_t> again = rhitest::Bytes(r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear), b.W, b.H);
            CHECK(again == okr);
        }
    }

    TEST_STEP("a red point light lights the floor near it, not far away");
    {
        Scene s{"point light"};
        GameObject* floor = s.CreateGameObject("Floor");
        auto* fr = floor->AddComponent<MeshRenderer>();
        fr->mesh = Mesh::Cube(1.0f);
        fr->color = Color::FromBytes(200, 200, 200);
        fr->specular = 0.0f;
        floor->transform->localPosition = Vec3{0, -0.1f, 0};
        floor->transform->localScale = Vec3{10, 0.2f, 10};
        GameObject* lamp = s.CreateGameObject("Lamp");
        auto* l = lamp->AddComponent<Light>();
        l->type = Light::Type::Point;
        l->color = Color::FromBytes(255, 0, 0);
        l->intensity = 2.0f;
        l->range = 3.0f;
        lamp->transform->localPosition = Vec3{-2.0f, 1.0f, 0};
        s.renderSettings.skybox = false;
        const Vec3 eye{0, 6, 6};
        const Mat4 vp = Mat4::Perspective(50.0f, 128.0f / 96.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, 128, 96, clear), 128, 96);
        auto pix = [&](Vec3 p) { const Vec4 c = vp * Vec4{p, 1.0f};
            const int x = (int)((c.x / c.w * 0.5f + 0.5f) * 128), y = (int)((0.5f - c.y / c.w * 0.5f) * 96);
            return ((std::size_t)y * 128 + (std::size_t)x) * 4; };
        const std::size_t nearL = pix(Vec3{-2.0f, 0.0f, 0.0f}), farL = pix(Vec3{2.5f, 0.0f, 0.0f});
        std::printf("  near the lamp %d %d %d, far %d %d %d\n", px[nearL], px[nearL + 1], px[nearL + 2], px[farL], px[farL + 1], px[farL + 2]);
        CHECK(px[nearL] > px[nearL + 1] + 40);            // red light: red well above green near it
        CHECK(std::abs((int)px[farL] - (int)px[farL + 1]) <= 6);   // out of range: grey (ambient only)
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_point.png", rhitest::FlipRows(px.data(), 128, 96), 128, 96);
    }

    TEST_STEP("the sun's shadow: the floor under a raised box is darker");
    {
        Scene s{"shadow"};
        AddLightFloor(s, 12.0f);
        GameObject* box = s.CreateGameObject("Box");
        box->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
        box->transform->localPosition = Vec3{0, 1.5f, 0};
        GameObject* sun = s.CreateGameObject("Sun");
        sun->AddComponent<Light>();
        sun->transform->localRotation = Quat::Euler(90.0f, 0, 0);   // straight down
        if (sun->transform->Forward().y > 0.0f) sun->transform->localRotation = Quat::Euler(-90.0f, 0, 0);
        const Vec3 eye{0, 7, 7};
        const Mat4 vp = Mat4::Perspective(50.0f, 128.0f / 96.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        auto pix = [&](Vec3 p) { const Vec4 c = vp * Vec4{p, 1.0f};
            const int x = (int)((c.x / c.w * 0.5f + 0.5f) * 128), y = (int)((0.5f - c.y / c.w * 0.5f) * 96);
            return ((std::size_t)y * 128 + (std::size_t)x) * 4; };
        // A floor point the box does not cover in the picture but is under it from the sun: just behind the box's foot.
        const Vec3 under{0.0f, 0.0f, -0.35f}, open{3.0f, 0.0f, 2.0f};
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        std::vector<std::uint8_t> on = rhitest::Bytes(r->RenderScene(s, vp, eye, 128, 96, clear), 128, 96);
        const SceneRenderer::Stats st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        ShadowsEnabled() = false;
        std::vector<std::uint8_t> off = rhitest::Bytes(r->RenderScene(s, vp, eye, 128, 96, clear), 128, 96);
        ShadowsEnabled() = wasOn;
        const float lUnder = Luma(on, pix(under)), lOpen = Luma(on, pix(open)), lUnderOff = Luma(off, pix(under));
        std::printf("  cascades %u, casters %u; floor under the box %.1f (shadows off %.1f), open floor %.1f\n",
                    st.cascades, st.shadowCasters, lUnder, lUnderOff, lOpen);
        CHECK(st.cascades >= 1 && st.shadowCasters >= 2);
        CHECK(lUnder < lOpen - 25.0f);
        CHECK(lUnder < lUnderOff - 25.0f);
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_shadow.png", rhitest::FlipRows(on.data(), 128, 96), 128, 96);
    }

    TEST_STEP("a picture on a material, and a transparent object");
    {
        Image img(2, 2);
        img.SetPixel(0, 0, Color::FromBytes(255, 0, 0)); img.SetPixel(1, 0, Color::FromBytes(255, 0, 0));
        img.SetPixel(0, 1, Color::FromBytes(255, 0, 0)); img.SetPixel(1, 1, Color::FromBytes(255, 0, 0));
        RegisterTexture("@okr_red", img);
        Scene s{"texture"};
        GameObject* q = s.CreateGameObject("Quad");
        auto* mr = q->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube(2.0f);
        mr->unlit = true;
        mr->texture = "@okr_red";
        GameObject* glass = s.CreateGameObject("Glass");
        auto* gm = glass->AddComponent<MeshRenderer>();
        gm->mesh = Mesh::Cube(1.0f);
        gm->unlit = true;
        gm->color = Color{0.0f, 0.0f, 1.0f, 0.5f};
        glass->transform->localPosition = Vec3{0, 0, 2.0f};
        const Vec3 eye{0, 0, 6};
        const Mat4 vp = Mat4::Perspective(50.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, 64, 64, clear), 64, 64);
        const std::size_t centre = ((std::size_t)32 * 64 + 32) * 4;
        const std::size_t side = ((std::size_t)32 * 64 + 20) * 4;   // the textured box (x 18..46), beside the glass (x 23..41)
        std::printf("  textured %d %d %d; through the glass %d %d %d\n", px[side], px[side + 1], px[side + 2], px[centre], px[centre + 1], px[centre + 2]);
        CHECK(px[side] >= 250 && px[side + 1] <= 5 && px[side + 2] <= 5);                 // the picture's red
        // Both faces of the glass box blend (no culling, as the GL renderer): 0.5 blue over 0.5 blue over red.
        CHECK(std::abs((int)px[centre] - 64) <= 4 && px[centre + 1] <= 4 && std::abs((int)px[centre + 2] - 191) <= 4);
    }

    // ---- stage 2: the rest of the old renderers' look, each against the old OpenGL renderer's frame of the same scene ----
    std::unique_ptr<platform::Window> glWin;
    const bool haveGl = canOldGl && gltest::OpenContext("okr-stage2", 64, 64, glWin) == 0;
    std::unique_ptr<GLRenderer> oldGl;
    if (haveGl) { oldGl.reset(new GLRenderer()); platform::Default()->ReleaseCurrent(); }
    else std::printf("  (old OpenGL renderer not available here: the stage-2 reference comparisons are not run)\n");
    // The old renderer's frame (rows top-down, as OkayRenderer's).
    auto oldFrame = [&](const Scene& sc, const Mat4& vp, const Vec3& eye, int w, int h, int samples, bool particles) {
        std::vector<std::uint8_t> out;
        if (!oldGl || !glWin->MakeCurrent()) return out;
        oldGl->SetDrawParticles(particles);
        const std::uint32_t* px = oldGl->RenderToPixels(sc, vp, eye, w, h, samples, 0, 0, 0, 0, nullptr);
        if (px) out = rhitest::Bytes(px, w, h);
        platform::Default()->ReleaseCurrent();
        return out;
    };
    auto compare = [&](const char* what, const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& ref,
                       double maxMean, int maxBigPermille) {
        if (ref.empty()) { std::printf("  %s: no reference frame\n", what); return; }
        int big = 0;
        const double mean = MeanAbs(a, ref, &big);
        int px = 0;
        for (std::size_t i = 3; i < ref.size(); i += 4) px += ref[i] > 0 || a[i] > 0;
        std::printf("  %s against the old GL renderer: mean difference %.2f, off by more than 40: %d of %d\n", what, mean, big, px);
        CHECK(mean < maxMean);
        CHECK(big * 1000 <= px * maxBigPermille);
    };
    auto groundScene = [](Scene& sc) {
        GameObject* floor = sc.CreateGameObject("Floor");
        auto* fr = floor->AddComponent<MeshRenderer>();
        fr->mesh = Mesh::Cube(1.0f);
        fr->color = Color::FromBytes(190, 190, 190);
        floor->transform->localPosition = Vec3{0, -0.1f, 0};
        floor->transform->localScale = Vec3{14, 0.2f, 14};
        GameObject* box = sc.CreateGameObject("Box");
        auto* bm = box->AddComponent<MeshRenderer>();
        bm->mesh = Mesh::Cube(1.0f);
        bm->color = Color::FromBytes(230, 120, 60);
        bm->emissive = Color{1.6f, 0.9f, 0.3f, 1.0f};   // bright: bloom has something to spread
        box->transform->localPosition = Vec3{0, 0.8f, 0};
        GameObject* sun = sc.CreateGameObject("Sun");
        sun->AddComponent<Light>();
        sun->transform->localRotation = Quat::Euler(50.0f, 30.0f, 0);
    };
    const int SW = 160, SH = 96;
    const Vec3 sEye{0, 3.0f, 7.0f};
    const Mat4 sVp = Mat4::Perspective(55.0f, (float)SW / (float)SH, 0.1f, 200.0f) * Mat4::LookAt(sEye, Vec3{0, 1.0f, 0}, Vec3{0, 1, 0});

    TEST_STEP("the procedural sky drawn behind the meshes (both renderers' sky pass)");
    {
        Scene s{"sky"};
        groundScene(s);
        s.renderSettings.skybox = true;
        s.renderSettings.skyMode = Scene::RenderSettings::SkyProcedural;
        s.renderSettings.cloudCover = 0.5f;
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        SkyPassEnabled() = true;
        std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, sVp, sEye, SW, SH, clear), SW, SH);
        const SceneRenderer::Stats st = r->Scene3D()->LastStats();
        CHECK(st.sky);
        int sky = 0;
        for (int x = 0; x < SW; ++x) sky += px[((std::size_t)2 * SW + x) * 4 + 3] == 255;   // the top row: all sky, opaque
        CHECK(sky == SW);
        compare("procedural sky", px, oldFrame(s, sVp, sEye, SW, SH, 1, false), 4.0, 30);
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_sky.png", rhitest::FlipRows(px.data(), SW, SH), SW, SH);
    }

    TEST_STEP("the post chain: filmic HDR, bloom, grading, vignette, ambient occlusion, depth of field, edge smoothing");
    {
        Scene s{"post"};
        groundScene(s);
        auto& rs = s.renderSettings;
        rs.skybox = true;
        rs.tonemap = true;
        rs.post.tonemap = Scene::RenderSettings::PostSettings::TonemapFilmic;
        rs.post.exposure = 1.2f;
        rs.post.bloom = true; rs.post.bloomThreshold = 0.8f; rs.post.bloomIntensity = 0.8f;
        rs.post.grading = true; rs.post.saturation = 1.3f; rs.post.contrast = 1.1f; rs.post.temperature = 0.2f;
        rs.vignette = 0.4f;
        rs.post.ssao = true;
        rs.post.dof = true; rs.post.dofFocus = 7.0f; rs.post.dofRange = 3.0f;
        rs.post.fxaa = true;
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, sVp, sEye, SW, SH, clear), SW, SH);
        const SceneRenderer::Stats st = r->Scene3D()->LastStats();
        std::printf("  post chain: %u passes, hdr %d, sky %d\n", st.postPasses, (int)st.hdr, (int)st.sky);
        CHECK(st.postChain && st.hdr && st.postPasses >= 15);
        compare("post chain", px, oldFrame(s, sVp, sEye, SW, SH, 1, false), 5.0, 40);
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_post.png", rhitest::FlipRows(px.data(), SW, SH), SW, SH);
    }

    TEST_STEP("MSAA: 4 samples smooth the box's edges");
    {
        Scene s{"msaa"};
        groundScene(s);
        s.renderSettings.skybox = false;
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        const std::vector<std::uint8_t> one = rhitest::Bytes(r->RenderScene(s, sVp, sEye, SW, SH, clear, nullptr, 1), SW, SH);
        const std::vector<std::uint8_t> four = rhitest::Bytes(r->RenderScene(s, sVp, sEye, SW, SH, clear, nullptr, 4), SW, SH);
        CHECK(r->Scene3D()->LastStats().samples == 4);
        // Edge pixels against the empty background: partly covered (alpha strictly between 0 and 255) only with MSAA.
        int partial1 = 0, partial4 = 0;
        for (std::size_t i = 3; i < one.size(); i += 4) { partial1 += one[i] > 0 && one[i] < 255; partial4 += four[i] > 0 && four[i] < 255; }
        const std::vector<std::uint8_t> ref4 = oldFrame(s, sVp, sEye, SW, SH, 4, false);
        {
            const std::vector<std::uint8_t> ref1 = oldFrame(s, sVp, sEye, SW, SH, 1, false);
            int p1 = 0;
            for (std::size_t i = 3; i < ref1.size(); i += 4) p1 += ref1[i] > 0 && ref1[i] < 255;
            std::printf("  the old GL renderer asked for 1 sample: %d partly covered pixels; same as 4 samples: %s\n", p1, ref1 == ref4 ? "yes" : "no");
        }
        int partialGl = 0;
        for (std::size_t i = 3; i < ref4.size(); i += 4) partialGl += ref4[i] > 0 && ref4[i] < 255;
        std::printf("  partly covered pixels: %d with 1 sample, %d with 4 (device max %u samples); the old GL renderer at 4: %d\n",
                    partial1, partial4, (unsigned)r->GetDevice()->GetCaps().maxSamples, partialGl);
        CHECK(partial1 == 0);
        if (r->GetDevice()->GetCaps().maxSamples >= 4) CHECK(partial4 > 20);
        compare("MSAA x4", four, ref4, 3.0, 20);
    }

    TEST_STEP("particles inside the frame: depth-tested against the meshes");
    {
        rhitest::FrameParticleScene ps;
        r->SetDrawParticles(false);
        const std::vector<std::uint8_t> base = rhitest::Bytes(r->RenderScene(ps.s, ps.vp, ps.eye, ps.W, ps.H, clear), ps.W, ps.H);
        r->SetDrawParticles(true);
        const std::vector<std::uint8_t> with = rhitest::Bytes(r->RenderScene(ps.s, ps.vp, ps.eye, ps.W, ps.H, clear), ps.W, ps.H);
        const SceneRenderer::Stats st = r->Scene3D()->LastStats();
        r->SetDrawParticles(false);
        std::printf("  particles %u in %u batches\n", st.particles, st.particleBatches);
        CHECK(st.particles == 15 && st.particleBatches == 3);
        ps.Check(rhitest::FlipRows(base.data(), ps.W, ps.H), rhitest::FlipRows(with.data(), ps.W, ps.H));
        compare("particles", with, oldFrame(ps.s, ps.vp, ps.eye, ps.W, ps.H, 1, true), 4.0, 40);
    }

    TEST_STEP("spot and point light shadows (the local shadow tiles)");
    {
        Scene s{"local shadows"};
        AddLightFloor(s, 14.0f);
        GameObject* pillar = s.CreateGameObject("Pillar");
        pillar->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
        pillar->transform->localPosition = Vec3{0, 1.0f, 0};
        pillar->transform->localScale = Vec3{0.6f, 2.0f, 0.6f};
        GameObject* spot = s.CreateGameObject("Spot");
        auto* sl = spot->AddComponent<Light>();
        sl->type = Light::Type::Spot; sl->spotAngle = 80.0f; sl->range = 14.0f; sl->intensity = 3.0f;
        spot->transform->localPosition = Vec3{-3.0f, 3.0f, 0};
        spot->transform->LookAt(Vec3{1.0f, 0, 0});
        GameObject* lamp = s.CreateGameObject("Lamp");
        auto* pl = lamp->AddComponent<Light>();
        pl->type = Light::Type::Point; pl->range = 8.0f; pl->intensity = 2.0f;
        lamp->transform->localPosition = Vec3{2.5f, 2.0f, 2.5f};
        s.renderSettings.skybox = false;
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        const Vec3 eye{0, 8, 7};
        const Mat4 vp = Mat4::Perspective(55.0f, (float)SW / (float)SH, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        auto pix = [&](Vec3 p) { const Vec4 c = vp * Vec4{p, 1.0f};
            const int x = (int)((c.x / c.w * 0.5f + 0.5f) * SW), y = (int)((0.5f - c.y / c.w * 0.5f) * SH);
            return ((std::size_t)y * SW + (std::size_t)x) * 4; };
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        const std::vector<std::uint8_t> on = rhitest::Bytes(r->RenderScene(s, vp, eye, SW, SH, clear), SW, SH);
        const SceneRenderer::Stats st = r->Scene3D()->LastStats();
        const std::vector<std::uint8_t> ref = oldFrame(s, vp, eye, SW, SH, 1, false);
        ShadowsEnabled() = false;
        const std::vector<std::uint8_t> off = rhitest::Bytes(r->RenderScene(s, vp, eye, SW, SH, clear), SW, SH);
        ShadowsEnabled() = wasOn;
        const Vec3 behind{1.8f, 0.0f, 0.0f};   // the floor behind the pillar, seen from the spot light
        std::printf("  local tiles %u; behind the pillar %.1f (shadows off %.1f)\n", st.localShadowTiles, Luma(on, pix(behind)), Luma(off, pix(behind)));
        CHECK(st.localShadowTiles == 7);   // one spot tile + six point-light faces
        CHECK(Luma(on, pix(behind)) < Luma(off, pix(behind)) - 15.0f);
        compare("local shadows", on, ref, 4.0, 30);
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_local.png", rhitest::FlipRows(on.data(), SW, SH), SW, SH);
    }

    TEST_STEP("a rectangle area light and a light mask (cookie) on a spot light");
    {
        Scene s{"panels and masks"};
        GameObject* floor = s.CreateGameObject("Floor");
        auto* fr = floor->AddComponent<MeshRenderer>();
        fr->mesh = Mesh::Cube(1.0f);
        fr->color = Color::FromBytes(210, 210, 210);
        floor->transform->localPosition = Vec3{0, -0.1f, 0};
        floor->transform->localScale = Vec3{14, 0.2f, 14};
        GameObject* spot = s.CreateGameObject("Masked spot");
        auto* sl = spot->AddComponent<Light>();
        sl->type = Light::Type::Spot; sl->spotAngle = 70.0f; sl->range = 12.0f; sl->intensity = 3.0f;
        sl->cookie = "builtin:blinds"; sl->castShadows = false;
        spot->transform->localPosition = Vec3{-2.0f, 4.0f, 0};
        spot->transform->LookAt(Vec3{-2.0f, 0, 0}, Vec3{0, 0, 1});
        GameObject* panel = s.CreateGameObject("Panel");
        auto* al = panel->AddComponent<Light>();
        al->type = Light::Type::Area; al->areaWidth = 2.0f; al->areaHeight = 1.0f; al->range = 8.0f; al->intensity = 2.0f;
        al->color = Color::FromBytes(120, 160, 255); al->castShadows = false;
        panel->transform->localPosition = Vec3{2.5f, 2.0f, 0};
        panel->transform->LookAt(Vec3{2.5f, 0, 0}, Vec3{0, 0, 1});
        s.renderSettings.skybox = false;
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        const Vec3 eye{0, 8, 6};
        const Mat4 vp = Mat4::Perspective(55.0f, (float)SW / (float)SH, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        const std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, SW, SH, clear), SW, SH);
        // The blinds: stripes under the spot, so the floor there is not one brightness.
        auto pix = [&](Vec3 p) { const Vec4 c = vp * Vec4{p, 1.0f};
            const int x = (int)((c.x / c.w * 0.5f + 0.5f) * SW), y = (int)((0.5f - c.y / c.w * 0.5f) * SH);
            return ((std::size_t)y * SW + (std::size_t)x) * 4; };
        float lo = 1e9f, hi = -1e9f;
        for (int k = 0; k < 24; ++k) { const float l = Luma(px, pix(Vec3{-2.0f, 0.0f, -1.2f + 0.1f * (float)k})); lo = std::min(lo, l); hi = std::max(hi, l); }
        std::printf("  under the masked spot: luma %.1f .. %.1f\n", lo, hi);
        CHECK(hi - lo > 20.0f);
        compare("area panel and light mask", px, oldFrame(s, vp, eye, SW, SH, 1, false), 4.0, 30);
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_masks.png", rhitest::FlipRows(px.data(), SW, SH), SW, SH);
    }

    TEST_STEP("shading modes and a custom .okayshader surface");
    {
        Scene s{"modes"};
        groundScene(s);
        s.renderSettings.skybox = false;
        GameObject* toon = s.CreateGameObject("Toon");
        auto* tm = toon->AddComponent<MeshRenderer>();
        tm->mesh = Mesh::Sphere(0.7f, 16, 12);
        tm->shader = MeshRenderer::Shader::Toon; tm->toonBands = 3;
        toon->transform->localPosition = Vec3{-2.0f, 0.8f, 0};
        GameObject* grad = s.CreateGameObject("Gradient");
        auto* gm = grad->AddComponent<MeshRenderer>();
        gm->mesh = Mesh::Sphere(0.7f, 16, 12);
        gm->shader = MeshRenderer::Shader::Gradient;
        grad->transform->localPosition = Vec3{2.0f, 0.8f, 0};
        s.Start(); s.Update(0.0f); ApplySceneLight(s);
        const std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, sVp, sEye, SW, SH, clear), SW, SH);
        compare("toon and gradient", px, oldFrame(s, sVp, sEye, SW, SH, 1, false), 4.0, 30);

        // A custom surface: an unlit flat green written by the surface.
        std::error_code tmpEc;   // the system temp folder (Windows has no /tmp)
        const std::string path = (std::filesystem::temp_directory_path(tmpEc) / "okr_test_green.okayshader").generic_string();
        if (FILE* f = std::fopen(path.c_str(), "wb")) {
            std::fputs("shader \"okr test green\";\nmode unlit;\nproperty color tint = (0.0, 1.0, 0.0);\nsurface {\n  albedo = tint;\n  emission = vec3(0.0);\n}\n", f);
            std::fclose(f);
        }
        Scene c{"custom"};
        GameObject* q = c.CreateGameObject("Q");
        auto* qm = q->AddComponent<MeshRenderer>();
        qm->mesh = Mesh::Cube(2.0f);
        qm->shader = MeshRenderer::Shader::Custom;
        qm->customShader = path;
        qm->shaderParams = "tint=0.2,0.8,0.4";
        c.Start(); c.Update(0.0f); ApplySceneLight(c);
        const Vec3 eye{0, 0, 6};
        const Mat4 vp = Mat4::Perspective(50.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        const std::vector<std::uint8_t> cp = rhitest::Bytes(r->RenderScene(c, vp, eye, 64, 64, clear), 64, 64);
        const std::size_t centre = ((std::size_t)32 * 64 + 32) * 4;
        std::printf("  custom surface pixel %d %d %d\n", cp[centre], cp[centre + 1], cp[centre + 2]);
        CHECK(std::abs((int)cp[centre] - 51) <= 3 && std::abs((int)cp[centre + 1] - 204) <= 3 && std::abs((int)cp[centre + 2] - 102) <= 3);
        std::remove(path.c_str());
    }

    TEST_STEP("shadow casters with an LOD Group draw one level coarser (visibility::ShadowLodBias)");
    {
        Scene s{"lod shadows"};
        AddLightFloor(s, 24.0f);
        const Mesh ball = Mesh::Sphere(0.45f, 24);
        for (int i = 0; i < 144; ++i) {
            GameObject* go = s.CreateGameObject("Ball");
            auto* mr = go->AddComponent<MeshRenderer>();
            mr->mesh = ball;
            mr->color = Color::FromBytes(200, 150, 90);
            go->transform->localPosition = Vec3{(float)(i % 12) * 1.6f - 8.8f, 1.2f, (float)(i / 12) * 1.6f - 8.8f};
            go->AddComponent<LODGroup>()->Generate(mr->mesh);
        }
        GameObject* sun = s.CreateGameObject("Sun");
        sun->AddComponent<Light>();
        sun->transform->localRotation = Quat::Euler(60.0f, 30.0f, 0);
        const Vec3 eye{0, 9, 13};
        const int LW = 160, LH = 120;
        const Mat4 vp = Mat4::Perspective(50.0f, (float)LW / (float)LH, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        SceneRenderer::GpuShadowCulling() = false;   // the CPU path: its triangle counts (indirect draws are not counted)
        auto run = [&](int bias, std::vector<std::uint8_t>& px, double& ms, std::uint64_t& tris) {
            visibility::ShadowLodBias() = bias;
            px = rhitest::Bytes(r->RenderScene(s, vp, eye, LW, LH, clear), LW, LH);   // warm-up
            const auto t0 = std::chrono::steady_clock::now();
            const int frames = 12;
            for (int f = 0; f < frames; ++f) px = rhitest::Bytes(r->RenderScene(s, vp, eye, LW, LH, clear), LW, LH);
            ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / frames;
            tris = r->GetDevice()->LastFrame().triangles;
        };
        std::vector<std::uint8_t> same, coarse;
        double msSame = 0, msCoarse = 0;
        std::uint64_t trSame = 0, trCoarse = 0;
        run(0, same, msSame, trSame);
        run(1, coarse, msCoarse, trCoarse);
        run(0, same, msSame, trSame);   // again, in the other order's place, against the machine's drift
        int big = 0;
        const double mean = MeanAbs(same, coarse, &big);
        std::printf("  triangles drawn per frame: %llu with the camera's level, %llu one level coarser; %.1f vs %.1f ms per frame;"
                    " pictures: mean difference %.2f, %d pixels off by more than 40\n",
                    (unsigned long long)trSame, (unsigned long long)trCoarse, msSame, msCoarse, mean, big);
        CHECK(trCoarse < trSame);          // the shadow views draw fewer triangles
        CHECK(mean < 2.0);                 // and the picture barely changes
        visibility::ShadowLodBias() = 1;
        SceneRenderer::GpuShadowCulling() = true;
        ShadowsEnabled() = wasOn;
    }

    // ---- physically based light: GGX highlights, metals, energy, the environment and the light probes ----
    // One sphere in front of the camera, a sun from above-front-left, the sky off unless a step turns it on.
    const int PW = 96, PH = 96;
    const Vec3 pEye{0, 0, 4.0f};
    const Mat4 pVp = Mat4::Perspective(40.0f, 1.0f, 0.1f, 50.0f) * Mat4::LookAt(pEye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
    auto sphereScene = [](Scene& sc, Color base, float metal, float specular, float shininess, float sunIntensity, float ambient) {
        GameObject* ball = sc.CreateGameObject("Ball");
        auto* mr = ball->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Sphere(1.0f, 48, 64);
        mr->color = base;
        mr->metallic = metal;
        mr->specular = specular;
        mr->shininess = shininess;
        GameObject* sun = sc.CreateGameObject("Sun");
        auto* l = sun->AddComponent<Light>();
        l->intensity = sunIntensity;
        l->ambient = ambient;
        // The light travels down and away from the camera (it comes from above, behind the camera, a little to the left).
        bool aimed = false;
        for (float pitch : {35.0f, -35.0f})
            for (float yaw : {25.0f, 205.0f, -25.0f, 155.0f}) {
                if (aimed) break;
                sun->transform->localRotation = Quat::Euler(pitch, yaw, 0);
                const Vec3 f = sun->transform->Forward();
                aimed = f.y < 0.0f && f.z < 0.0f && f.x > 0.0f;
            }
        sc.renderSettings.skybox = false;
        sc.renderSettings.tonemap = false;   // the plain path: colours in and out, no tone curve
        sc.renderSettings.ambientMode = Scene::RenderSettings::AmbientFlat;
    };
    auto renderBall = [&](Scene& sc) {
        sc.Start(); sc.Update(0.0f); ApplySceneLight(sc);
        return rhitest::Bytes(r->RenderScene(sc, pVp, pEye, PW, PH, clear), PW, PH);
    };
    // Pixels on the sphere (alpha 255) and its brightest one.
    auto onBall = [&](const std::vector<std::uint8_t>& px, std::size_t i) { return px[i * 4 + 3] == 255; };

    TEST_STEP("GGX: a smooth surface has a smaller, brighter highlight than a rough one");
    {
        // White metal spheres (F0 = 1: the highlight is all the light there is), the sun on against the sun off: the
        // difference is the sun's highlight alone. Its size: the pixels above half its peak.
        int area[2] = {0, 0};
        float peak[2] = {0, 0};
        const float shin[2] = {256.0f, 2.0f};   // roughness 0.30 and 0.84 (Pbr.hpp RoughnessFromShininess)
        for (int k = 0; k < 2; ++k) {
            Scene a{"ggx"}, b{"ggx no sun"};
            sphereScene(a, Color{0.8f, 0.8f, 0.8f, 1.0f}, 1.0f, 0.5f, shin[k], 0.6f, 0.05f);
            sphereScene(b, Color{0.8f, 0.8f, 0.8f, 1.0f}, 1.0f, 0.5f, shin[k], 0.0f, 0.05f);
            const std::vector<std::uint8_t> lit = renderBall(a), dark = renderBall(b);
            std::vector<float> d((std::size_t)PW * PH, 0.0f);
            for (std::size_t i = 0; i < d.size(); ++i)
                if (onBall(lit, i)) { d[i] = Luma(lit, i * 4) - Luma(dark, i * 4); peak[k] = std::max(peak[k], d[i]); }
            for (float v : d) area[k] += v > 0.5f * peak[k];
            if (shots) rhitest::SaveUpright(std::string(shots) + (k ? "/okr_pbr_rough.png" : "/okr_pbr_smooth.png"), rhitest::FlipRows(lit.data(), PW, PH), PW, PH);
        }
        std::printf("  the sun's highlight: smooth (roughness %.2f) peak %.1f, %d pixels above half of it; rough (%.2f) peak %.1f, %d pixels\n",
                    pbr::RoughnessFromShininess(shin[0]), peak[0], area[0], pbr::RoughnessFromShininess(shin[1]), peak[1], area[1]);
        CHECK(peak[0] > peak[1] + 20.0f);
        CHECK(peak[1] > 10.0f);
        CHECK(area[0] > 0 && area[0] * 4 < area[1]);
    }

    TEST_STEP("metal against dielectric: a metal's highlight takes its colour and it has no diffuse");
    {
        const Color red{0.9f, 0.15f, 0.1f, 1.0f};
        Scene m{"metal"}, d{"dielectric"}, m0{"metal, no sun"}, d0{"dielectric, no sun"};
        sphereScene(m, red, 1.0f, 0.5f, 64.0f, 1.0f, 0.05f);
        sphereScene(d, red, 0.0f, 0.5f, 64.0f, 1.0f, 0.05f);
        sphereScene(m0, red, 1.0f, 0.5f, 64.0f, 0.0f, 0.05f);
        sphereScene(d0, red, 0.0f, 0.5f, 64.0f, 0.0f, 0.05f);
        const std::vector<std::uint8_t> pm = renderBall(m), pd = renderBall(d), pm0 = renderBall(m0), pd0 = renderBall(d0);
        // The highlight's colour where it is not clipped: the pixel whose red rose most while staying under 200.
        std::size_t hm = 0, hd = 0;
        int bestM = -1, bestD = -1;
        for (std::size_t i = 0; i < (std::size_t)PW * PH; ++i) {
            if (!onBall(pm, i)) continue;
            const int rm = (int)pm[i * 4] - (int)pm0[i * 4];
            if (pm[i * 4] < 200 && rm > bestM) { bestM = rm; hm = i; }
            const int gd = (int)pd[i * 4 + 1] - (int)pd0[i * 4 + 1];
            if (pd[i * 4] < 255 && gd > bestD) { bestD = gd; hd = i; }
        }
        const int mR = (int)pm[hm * 4] - (int)pm0[hm * 4], mG = (int)pm[hm * 4 + 1] - (int)pm0[hm * 4 + 1];
        const int dR = (int)pd[hd * 4] - (int)pd0[hd * 4], dG = (int)pd[hd * 4 + 1] - (int)pd0[hd * 4 + 1];
        // A lit point away from the highlight: left of the centre.
        const std::size_t side = (std::size_t)(PH / 2) * PW + (std::size_t)(PW / 2 - 14);
        std::printf("  the sun adds to the metal %d red, %d green; to the non-metal %d red, %d green; beside the highlight: metal %d %d %d, non-metal %d %d %d\n",
                    mR, mG, dR, dG, pm[side * 4], pm[side * 4 + 1], pm[side * 4 + 2], pd[side * 4], pd[side * 4 + 1], pd[side * 4 + 2]);
        CHECK(mR > 40 && mG * 3 < mR);                         // the metal's highlight is red (F0 = its colour)
        CHECK(dG > 40);                                         // the non-metal's adds white: green rises too
        CHECK(Luma(pm, side * 4) + 20.0f < Luma(pd, side * 4)); // no diffuse on the metal
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_pbr_metal.png", rhitest::FlipRows(pm.data(), PW, PH), PW, PH);
            rhitest::SaveUpright(std::string(shots) + "/okr_pbr_dielectric.png", rhitest::FlipRows(pd.data(), PW, PH), PW, PH);
        }
    }

    TEST_STEP("white furnace: a sphere inside an even grey sky with the same ambient shows that grey (energy kept)");
    {
        // No light, the sky one grey C everywhere and the ambient C: a non-metal shows C at every angle and roughness
        // (what it reflects of the environment it does not also diffuse); a white metal shows C x (A + B) of the split-sum
        // table (Pbr.hpp EnvironmentBrdf), the one-bounce GGX energy.
        const float C = 0.5f;
        struct Case { float metal, shin; const char* name; };
        const Case cases[3] = {{0.0f, 256.0f, "smooth non-metal"}, {0.0f, 2.0f, "rough non-metal"}, {1.0f, 2.0f, "rough white metal"}};
        for (const Case& c : cases) {
            Scene s{"furnace"};
            sphereScene(s, Color::White, c.metal, 0.5f, c.shin, 0.0f, C);
            s.renderSettings.skybox = true;
            s.renderSettings.skyMode = Scene::RenderSettings::SkyColour;
            s.renderSettings.skyTop = s.renderSettings.skyHorizon = s.renderSettings.skyBottom = Color{C, C, C, 1.0f};
            const std::vector<std::uint8_t> px = renderBall(s);
            CHECK(r->Scene3D()->LastStats().environment);
            double sum = 0; int n = 0, worst = 0;
            for (std::size_t i = 0; i < (std::size_t)PW * PH; ++i) {
                if (!onBall(px, i)) continue;
                for (int k = 0; k < 3; ++k) { sum += px[i * 4 + k]; worst = std::max(worst, std::abs((int)px[i * 4 + k] - (int)px[i * 4])); }
                ++n;
            }
            const double mean = n ? sum / (3.0 * n) : 0.0;
            const std::size_t centre = (std::size_t)(PH / 2) * PW + PW / 2;
            float want = C * 255.0f;
            if (c.metal > 0.5f) {   // the centre faces the camera: n.v about 1
                float A = 0, B = 0;
                pbr::EnvironmentBrdf(0.984f, pbr::RoughnessFromShininess(c.shin), 256, A, B);
                want *= A + B;
            }
            std::printf("  %s: mean %.1f over %d pixels, centre %d (expected %.1f), grey within %d\n", c.name, mean, n, px[centre * 4], want, worst);
            CHECK(n > 1000);
            CHECK(std::abs((float)px[centre * 4] - want) <= 6.0f);
            CHECK(worst <= 3);
            if (c.metal < 0.5f) CHECK(std::fabs(mean - want) <= 4.0);
        }
    }

    TEST_STEP("the environment's reflection: a smooth metal shows the sky above and the ground below");
    {
        Scene s{"reflection"};
        sphereScene(s, Color::White, 1.0f, 0.5f, 256.0f, 0.0f, 0.1f);
        s.renderSettings.skybox = true;
        s.renderSettings.skyMode = Scene::RenderSettings::SkyColour;
        s.renderSettings.skyTop = Color{0.1f, 0.2f, 0.9f, 1.0f};
        s.renderSettings.skyHorizon = Color{0.6f, 0.6f, 0.6f, 1.0f};
        s.renderSettings.skyBottom = Color{0.6f, 0.3f, 0.1f, 1.0f};
        const std::vector<std::uint8_t> px = renderBall(s);
        const SceneRenderer::Stats st = r->Scene3D()->LastStats();
        const std::vector<std::uint8_t> again = renderBall(s);
        const SceneRenderer::Stats st2 = r->Scene3D()->LastStats();
        const std::uint32_t bakes = r->Scene3D()->EnvironmentBakes();
        const std::size_t top = (std::size_t)(PH / 2 - 26) * PW + PW / 2, bottom = (std::size_t)(PH / 2 + 26) * PW + PW / 2;
        std::printf("  upper sphere %d %d %d, lower sphere %d %d %d; baked this frame %d, then %d (%u bakes so far)\n",
                    px[top * 4], px[top * 4 + 1], px[top * 4 + 2], px[bottom * 4], px[bottom * 4 + 1], px[bottom * 4 + 2],
                    (int)st.environmentBaked, (int)st2.environmentBaked, bakes);
        CHECK(st.environment && st2.environment);
        CHECK(!st2.environmentBaked);   // nothing changed: the atlas is kept
        CHECK(px[top * 4 + 2] > px[top * 4] + 40);         // the sky's blue above
        CHECK(px[bottom * 4] > px[bottom * 4 + 2] + 30);   // the ground's brown below
        CHECK(again == px);
        s.renderSettings.skyTop = Color{0.9f, 0.2f, 0.1f, 1.0f};   // a red sky: baked again, and the reflection follows
        const std::vector<std::uint8_t> red = renderBall(s);
        CHECK(r->Scene3D()->LastStats().environmentBaked);
        CHECK(red[top * 4] > red[top * 4 + 2] + 40);
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_pbr_reflection.png", rhitest::FlipRows(px.data(), PW, PH), PW, PH);
    }

    TEST_STEP("light probes on the GPU: the baked grid colours the ambient, and follows the grid");
    {
        Scene s{"probes"};
        GameObject* floor = s.CreateGameObject("Floor");
        auto* fr = floor->AddComponent<MeshRenderer>();
        fr->mesh = Mesh::Cube(1.0f);
        fr->color = Color::FromBytes(220, 220, 220);
        floor->transform->localPosition = Vec3{0, -0.1f, 0};
        floor->transform->localScale = Vec3{8, 0.2f, 8};
        GameObject* sun = s.CreateGameObject("Sun");
        auto* l = sun->AddComponent<Light>();
        l->intensity = 0.0f;   // the ambient alone
        l->ambient = 0.3f;
        s.renderSettings.skybox = false;
        s.renderSettings.tonemap = false;
        const Vec3 eye{0, 5, 5};
        const Mat4 vp = Mat4::Perspective(50.0f, 1.0f, 0.1f, 50.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        // A 2 x 2 x 2 grid whose every probe sees one colour from every direction: L00 = colour / Y00 gives that colour back.
        auto fill = [&](Vec3 c) {
            LightProbeGrid& g = s.renderSettings.probes;
            g.enabled = true; g.origin = Vec3{-4, -1, -4}; g.spacing = 8.0f; g.nx = g.ny = g.nz = 2;
            g.sh.assign(8u * 12u, 0.0f);
            for (int p = 0; p < 8; ++p) { g.sh[p * 12 + 0] = c.x / LightProbeGrid::kY00; g.sh[p * 12 + 1] = c.y / LightProbeGrid::kY00; g.sh[p * 12 + 2] = c.z / LightProbeGrid::kY00; }
        };
        s.Start(); s.Update(0.0f);
        auto shot = [&]() { ApplySceneLight(s); return rhitest::Bytes(r->RenderScene(s, vp, eye, 64, 64, clear), 64, 64); };
        const std::size_t mid = ((std::size_t)32 * 64 + 32) * 4;
        const std::vector<std::uint8_t> plain = shot();
        CHECK(!r->Scene3D()->LastStats().probes);
        fill(Vec3{0.8f, 0.1f, 0.05f});
        const std::uint32_t up0 = r->Scene3D()->ProbeUploads();
        const std::vector<std::uint8_t> red = shot();
        CHECK(r->Scene3D()->LastStats().probes);
        const std::vector<std::uint8_t> red2 = shot();
        const std::uint32_t up1 = r->Scene3D()->ProbeUploads();
        fill(Vec3{0.05f, 0.1f, 0.8f});
        const std::vector<std::uint8_t> blue = shot();
        const std::uint32_t up2 = r->Scene3D()->ProbeUploads();
        s.renderSettings.probes.enabled = false;
        const std::vector<std::uint8_t> off = shot();
        // The CPU's ambient for the same point (LightProbeGrid::Ambient), times the floor's colour: the GPU's must match.
        fill(Vec3{0.8f, 0.1f, 0.05f});
        const Vec3 cpu = s.renderSettings.probes.Ambient(Vec3{0, 0, 0}, Vec3{0, 1, 0});
        std::printf("  no probes %d %d %d; red probes %d %d %d (CPU %.0f %.0f %.0f); blue probes %d %d %d; off again %d %d %d; uploads %u %u %u\n",
                    plain[mid], plain[mid + 1], plain[mid + 2], red[mid], red[mid + 1], red[mid + 2],
                    cpu.x * 220.0f, cpu.y * 220.0f, cpu.z * 220.0f, blue[mid], blue[mid + 1], blue[mid + 2],
                    off[mid], off[mid + 1], off[mid + 2], up0, up1, up2);
        CHECK(std::abs((int)plain[mid] - (int)plain[mid + 1]) <= 8);
        CHECK(red[mid] > red[mid + 1] + 80);
        CHECK(std::abs((float)red[mid] - cpu.x * 220.0f) <= 6.0f && std::abs((float)red[mid + 2] - cpu.z * 220.0f) <= 6.0f);
        CHECK(blue[mid + 2] > blue[mid] + 80);
        CHECK(red2 == red);
        CHECK(up1 == up0 + 1 && up2 == up1 + 1);   // uploaded when it changed, not every frame
        CHECK(off == plain);
        s.renderSettings.probes.Clear();
    }

    TEST_STEP("statistics and the GPU frame timer");
    {
        const okr::FrameStats f = r->GetDevice()->LastFrame();
        std::printf("  last frame: %u draws, %llu triangles, %u uploads, %u read-backs, gpu %.3f ms (frame %llu)\n", f.draws,
                    (unsigned long long)f.triangles, f.uploads, f.readbacks, f.gpuMs, (unsigned long long)f.gpuFrame);
        CHECK(f.draws > 0 && f.triangles > 0 && f.readbacks >= 1);   // the frame's own, and the occluder picture's when one started
        GpuTimer* t = r->HardwareTimer();
        CHECK(t != nullptr);
        if (t) {
            SetActiveGpuTimer(t);
            rhitest::BoxScene bb;
            for (int i = 0; i < 4; ++i) r->RenderScene(bb.s, bb.vp, bb.eye, bb.W, bb.H, clear);
            GpuFrameTiming gt;
            int got = 0;
            while (t->Poll(gt)) { ++got; CHECK(gt.fromHardware && gt.totalMs >= 0.0); }
            SetActiveGpuTimer(nullptr);
            std::printf("  GPU timer: %d frames answered (timer queries %s)\n", got, r->GetDevice()->GetCaps().gpuTiming ? "on" : "not offered");
            if (r->GetDevice()->GetCaps().gpuTiming) CHECK(got >= 1);
        }
    }
    TEST_STEP("cube textures: six faces with their levels, sampled by direction");
    {
        Device& dev = *r->GetDevice();
        const Caps& c = dev.GetCaps();
        std::printf("  cube formats 0x%x, native 2D formats 0x%x, emulated 0x%x\n", c.cubeFormats, c.textureFormats, c.emulatedFormats);
        CHECK(TextureFormatUsable(c, TextureFormat::RGBA8, true));
        // Faces 4 x 4 with 3 levels. Level 0 of face f: its own colour, except face 0 (+X) and face 2 (+Y), whose last
        // row (t > 0.75) is white; level 1: the face colour halved; level 2: black with the face index in blue.
        const int faceRgb[6][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 0}, {255, 0, 255}, {0, 255, 255}};
        std::vector<std::vector<std::uint8_t>> data;
        std::vector<TextureLevel> levels;
        for (int f = 0; f < 6; ++f)
            for (int l = 0, sz = 4; l < 3; ++l, sz /= 2) {
                std::vector<std::uint8_t> px((std::size_t)sz * sz * 4u);
                for (int y = 0; y < sz; ++y)
                    for (int x = 0; x < sz; ++x) {
                        std::uint8_t* p = &px[((std::size_t)y * sz + x) * 4u];
                        const bool white = l == 0 && (f == 0 || f == 2) && y == sz - 1;
                        for (int k = 0; k < 3; ++k) p[k] = white ? 255 : l == 0 ? faceRgb[f][k] : l == 1 ? faceRgb[f][k] / 2 : 0;
                        if (l == 2) p[2] = (std::uint8_t)(f * 40);
                        p[3] = 255;
                    }
                data.push_back(std::move(px));
            }
        for (const auto& d : data) levels.push_back(TextureLevel{d.data(), (std::uint32_t)d.size()});
        TextureDesc td; td.width = td.height = 4; td.cube = true;
        const okr::TextureHandle cube = dev.CreateTextureLevels(td, levels.data(), 3);
        if (!cube.Valid()) std::printf("  cube refused: %s\n", dev.LastError().c_str());
        CHECK(cube.Valid());
        // Wrong inputs are refused with a reason.
        TextureDesc bad = td; bad.height = 2;
        CHECK(!dev.CreateTextureLevels(bad, levels.data(), 3).Valid() && !dev.LastError().empty());
        CHECK(!dev.CreateTextureLevels(td, levels.data(), 2).Valid());   // neither 1 level nor the whole chain
        const std::string program =
            "program;\nattribute vec2 a_position;\ntexture tex cube;\nuniform vec4 u_lod;\n"
            "vertex { clip = vec4(a_position, 0.0, 1.0); }\n"
            "fragment {\n"
            "  float i = floor(fragcoord.x);\n"
            "  vec3 d = vec3(1.0, 0.0, 0.0);\n"
            "  if (i > 0.5) d = vec3(-1.0, 0.0, 0.0);\n"
            "  if (i > 1.5) d = vec3(0.0, 1.0, 0.0);\n"
            "  if (i > 2.5) d = vec3(0.0, -1.0, 0.0);\n"
            "  if (i > 3.5) d = vec3(0.0, 0.0, 1.0);\n"
            "  if (i > 4.5) d = vec3(0.0, 0.0, -1.0);\n"
            "  if (i > 5.5) d = vec3(1.0, -0.6, 0.0);\n"     // +X, below the middle: t = 0.8, the white last row
            "  if (i > 6.5) d = vec3(0.0, 1.0, 0.6);\n"      // +Y, towards +Z: t = 0.8, the white last row
            "  color = sampleLevel(tex, d, u_lod.x);\n"
            "}\n";
        SamplerDesc sd; sd.linear = false; sd.clamp = true;
        for (int lod = 0; lod < 3 && cube.Valid(); ++lod) {
            const std::vector<std::uint8_t> px = Probe(dev, program, cube, sd, (float)lod, 8);
            CHECK(px.size() == 32);
            if (px.size() != 32) break;
            std::printf("  level %d:", lod);
            for (int i = 0; i < 8; ++i) std::printf(" (%d %d %d)", px[i * 4], px[i * 4 + 1], px[i * 4 + 2]);
            std::printf("\n");
            for (int f = 0; f < 6; ++f) {
                // Axis directions hit the middle of the face (rows 1 and 2, never the white last row).
                const bool white = false;
                const int want[3] = {white ? 255 : lod == 0 ? faceRgb[f][0] : lod == 1 ? faceRgb[f][0] / 2 : 0,
                                     white ? 255 : lod == 0 ? faceRgb[f][1] : lod == 1 ? faceRgb[f][1] / 2 : 0,
                                     white ? 255 : lod == 0 ? faceRgb[f][2] : lod == 1 ? faceRgb[f][2] / 2 : f * 40};
                CHECK(Near(&px[(std::size_t)f * 4u], want[0], want[1], want[2], 2));
            }
            if (lod == 0) { CHECK(Near(&px[24], 255, 255, 255, 2)); CHECK(Near(&px[28], 255, 255, 255, 2)); }
        }
        {   // the other way, t = 0.2: the face colour (row 0), so a face's rows run from t = 0 as given
            std::string p2 = program;
            p2.replace(p2.find("vec3(1.0, -0.6, 0.0)"), 20, "vec3(1.0, 0.6, 0.0)  ");
            p2.replace(p2.find("vec3(0.0, 1.0, 0.6)"), 19, "vec3(0.0, 1.0, -0.6)");
            const std::vector<std::uint8_t> px = cube.Valid() ? Probe(dev, p2, cube, sd, 0.0f, 8) : std::vector<std::uint8_t>();
            CHECK(px.size() == 32 && Near(&px[24], 255, 0, 0, 2) && Near(&px[28], 0, 0, 255, 2));
        }
        dev.Destroy(cube);
        // A 2D texture through the same call (one RGBA16F level, 2 x 1: half floats 1.0 and 0.5).
        const std::uint16_t half[8] = {0x3C00, 0x3800, 0x0000, 0x3C00, 0x0000, 0x3C00, 0x3800, 0x3C00};
        TextureDesc t2; t2.width = 2; t2.height = 1; t2.format = TextureFormat::RGBA16F;
        const TextureLevel hl{half, sizeof(half)};
        const okr::TextureHandle hdr = dev.CreateTextureLevels(t2, &hl, 1);
        CHECK(hdr.Valid());
        const std::string prog2 =
            "program;\nattribute vec2 a_position;\ntexture tex;\nuniform vec4 u_lod;\n"
            "vertex { clip = vec4(a_position, 0.0, 1.0); }\n"
            "fragment { color = sampleLevel(tex, vec2((floor(fragcoord.x) + 0.5) / 2.0, 0.5), u_lod.x); }\n";
        const std::vector<std::uint8_t> px = hdr.Valid() ? Probe(dev, prog2, hdr, sd, 0.0f, 2) : std::vector<std::uint8_t>();
        CHECK(px.size() == 8 && Near(&px[0], 255, 128, 0, 2) && Near(&px[4], 0, 255, 128, 2));
        dev.Destroy(hdr);
    }

    if (oldGl && glWin->MakeCurrent()) { oldGl->Destroy(); platform::Default()->ReleaseCurrent(); }
    oldGl.reset();
    glWin.reset();

    TEST_STEP("small casters: ones narrower than a texel of a cascade are left out of it (SceneRenderer::SmallCasterTexels)");
    {
        Scene s{"pebbles"};
        AddLightFloor(s, 80.0f);
        const Mesh pebble = Mesh::Sphere(0.02f, 6);   // 4 cm: wider than a texel of the near cascade, narrower than the far ones'
        for (int i = 0; i < 2500; ++i) {
            GameObject* go = s.CreateGameObject("Pebble");
            auto* mr = go->AddComponent<MeshRenderer>();
            mr->mesh = pebble;
            mr->color = Color::FromBytes(150, 140, 130);
            go->transform->localPosition = Vec3{(float)(i % 50) * 1.4f - 35.0f, 0.02f, (float)(i / 50) * 1.4f - 35.0f};
        }
        GameObject* sun = s.CreateGameObject("Sun");
        sun->AddComponent<Light>();
        sun->transform->localRotation = Quat::Euler(55.0f, 30.0f, 0);
        const Vec3 eye{0, 6, 12};
        const int LW = 160, LH = 120;
        const Mat4 vp = Mat4::Perspective(55.0f, (float)LW / (float)LH, 0.1f, 200.0f) * Mat4::LookAt(eye, Vec3{0, 0, -10}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        SceneRenderer::GpuShadowCulling() = false;   // the CPU path counts what it leaves out (the GPU path is checked below)
        auto run = [&](float texels, std::vector<std::uint8_t>& px, double& ms, SceneRenderer::Stats& st) {
            SceneRenderer::SmallCasterTexels() = texels;
            px = rhitest::Bytes(r->RenderScene(s, vp, eye, LW, LH, clear), LW, LH);   // warm-up
            const auto t0 = std::chrono::steady_clock::now();
            const int frames = 8;
            for (int f = 0; f < frames; ++f) px = rhitest::Bytes(r->RenderScene(s, vp, eye, LW, LH, clear), LW, LH);
            ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / frames;
            st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        };
        std::vector<std::uint8_t> all, some;
        double msAll = 0, msSome = 0;
        SceneRenderer::Stats stAll, stSome;
        run(0.0f, all, msAll, stAll);
        run(1.0f, some, msSome, stSome);
        run(0.0f, all, msAll, stAll);   // again, in the other order's place
        int big = 0;
        const double mean = MeanAbs(all, some, &big);
        std::printf("  cascades %u; shadow casters drawn %u with every caster, %u with the rule (%u left out); %.1f vs %.1f ms per frame;"
                    " pictures: mean difference %.3f, %d pixels off by more than 40\n",
                    stSome.cascades, stAll.shadowCasters, stSome.shadowCasters, stSome.smallCastersSkipped, msAll, msSome, mean, big);
        CHECK(stSome.smallCastersSkipped > 0 && stSome.shadowCasters < stAll.shadowCasters);
        CHECK(mean < 0.5);
        SceneRenderer::SmallCasterTexels() = 1.0f;
        // The same scene with the casters culled on the GPU (compute + indirect draws where the device has them): the same
        // picture as the CPU path with the rule.
        SceneRenderer::GpuShadowCulling() = true;
        std::vector<std::uint8_t> gpu;
        double msGpu = 0;
        SceneRenderer::Stats stGpu;
        run(1.0f, gpu, msGpu, stGpu);
        run(1.0f, some, msSome, stSome);   // (GpuShadowCulling is on for this run too: only the picture is compared)
        int bigG = 0;
        const double meanG = MeanAbs(gpu, some, &bigG);
        SceneRenderer::GpuShadowCulling() = false;
        run(1.0f, some, msSome, stSome);
        const double meanCpu = MeanAbs(gpu, some, &bigG);
        SceneRenderer::GpuShadowCulling() = true;
        std::printf("  GPU-culled casters: %u in %u mesh groups; %.1f ms per frame (the CPU path %.1f); pictures GPU vs CPU path:"
                    " mean difference %.3f, %d pixels off by more than 40\n", stGpu.gpuCasters, stGpu.gpuCasterGroups, msGpu, msSome, meanCpu, bigG);
        if (r->GetDevice()->GetComputeCaps().compute && r->GetDevice()->GetComputeCaps().drawIndirect) {
            CHECK(stGpu.gpuCasters == 2501 && stGpu.gpuCasterGroups == 2);   // the pebbles and the floor
            CHECK(meanCpu < 0.05 && bigG == 0);
        }
        (void)meanG;
        ShadowsEnabled() = wasOn;
    }

    TEST_STEP("occlusion: items behind an earlier frame's big occluders are left out of the colour pass");
    {
        Scene s{"behind the wall"};
        AddLightFloor(s, 60.0f);
        GameObject* wall = s.CreateGameObject("Wall");
        auto* wr = wall->AddComponent<MeshRenderer>();
        wr->mesh = Mesh::Cube(1.0f);
        wr->color = Color::FromBytes(120, 120, 130);
        wall->transform->localPosition = Vec3{0, 4, 0};
        wall->transform->localScale = Vec3{40, 8, 1};
        const Mesh ball = Mesh::Sphere(0.4f, 12);
        for (int i = 0; i < 400; ++i) {   // behind the wall
            GameObject* go = s.CreateGameObject("Hidden");
            auto* mr = go->AddComponent<MeshRenderer>();
            mr->mesh = ball;
            mr->color = Color::FromBytes(200, 60, 60);
            go->transform->localPosition = Vec3{(float)(i % 20) * 1.5f - 14.0f, 0.5f + (float)((i / 20) % 4), -3.0f - (float)(i / 80) * 1.5f};
        }
        for (int i = 0; i < 20; ++i) {   // in front of it
            GameObject* go = s.CreateGameObject("Shown");
            auto* mr = go->AddComponent<MeshRenderer>();
            mr->mesh = ball;
            mr->color = Color::FromBytes(60, 200, 60);
            go->transform->localPosition = Vec3{(float)i * 1.5f - 14.0f, 0.5f, 4.0f};
        }
        GameObject* sun = s.CreateGameObject("Sun");
        sun->AddComponent<Light>();
        sun->transform->localRotation = Quat::Euler(50.0f, 20.0f, 0);
        const Vec3 eye{0, 3, 16};
        const int LW = 160, LH = 90;
        const Mat4 vp = Mat4::Perspective(55.0f, (float)LW / (float)LH, 0.1f, 200.0f) * Mat4::LookAt(eye, Vec3{0, 3, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        auto run = [&](bool occ, std::vector<std::uint8_t>& px, double& ms, SceneRenderer::Stats& st) {
            SceneRenderer::OcclusionCulling() = occ;
            for (int f = 0; f < 4; ++f) px = rhitest::Bytes(r->RenderScene(s, vp, eye, LW, LH, clear), LW, LH);   // the picture arrives
            const auto t0 = std::chrono::steady_clock::now();
            const int frames = 8;
            for (int f = 0; f < frames; ++f) px = rhitest::Bytes(r->RenderScene(s, vp, eye, LW, LH, clear), LW, LH);
            ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / frames;
            st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        };
        std::vector<std::uint8_t> off, on;
        double msOff = 0, msOn = 0;
        SceneRenderer::Stats stOff, stOn;
        run(false, off, msOff, stOff);
        run(true, on, msOn, stOn);
        run(false, off, msOff, stOff);   // again, in the other order's place
        int big = 0;
        const double mean = MeanAbs(off, on, &big);
        std::printf("  occluders %u; items drawn %u without occlusion, %u with it (%u left out); %.1f vs %.1f ms per frame;"
                    " pictures: mean difference %.3f, %d pixels off by more than 40\n",
                    stOn.occluders, stOff.items, stOn.items, stOn.occlusionCulled, msOff, msOn, mean, big);
        CHECK(stOn.occlusionReady && stOn.occluders >= 1);
        CHECK(stOn.occlusionCulled >= 300);              // most of the 400 behind the wall
        CHECK(stOn.items + stOn.occlusionCulled == stOff.items);
        CHECK(big == 0 && mean < 0.05);                  // nothing that shows was left out
        SceneRenderer::OcclusionCulling() = true;
    }

    TEST_STEP("geometry streaming: the mesh upload cap spreads a burst of new meshes over frames");
    {
        auto burst = [&](std::uint64_t cap, float salt, double& worstMs, int& framesToAll) {
            Scene s{"burst"};
            AddLightFloor(s, 40.0f);
            for (int i = 0; i < 400; ++i) {   // 400 different meshes appear at once (a cell's worth)
                Mesh m = Mesh::Sphere(0.3f, 32);
                for (Vec3& v : m.vertices) v.x += 0.0001f * (float)i + salt;   // new content each run: nothing on the device yet
                GameObject* go = s.CreateGameObject("New");
                go->AddComponent<MeshRenderer>()->mesh = m;
                go->transform->localPosition = Vec3{(float)(i % 20) - 9.5f, 0.3f, (float)(i / 20) - 9.5f};
            }
            GameObject* sun = s.CreateGameObject("Sun");
            sun->AddComponent<Light>();
            sun->transform->localRotation = Quat::Euler(55.0f, 30.0f, 0);
            s.Start(); s.Update(0.0f);
            ApplySceneLight(s);
            const Vec3 eye{0, 12, 16};
            const Mat4 vp = Mat4::Perspective(55.0f, 160.0f / 90.0f, 0.1f, 200.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
            SceneRenderer::MeshUploadCapBytes() = cap;
            worstMs = 0; framesToAll = 0;
            for (int f = 0; f < 40; ++f) {
                const auto t0 = std::chrono::steady_clock::now();
                r->RenderScene(s, vp, eye, 160, 90, clear);
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                worstMs = std::max(worstMs, ms);
                ++framesToAll;
                if (r->Scene3D() && r->Scene3D()->LastStats().meshDeferred == 0) break;
            }
        };
        const std::uint64_t cap0 = SceneRenderer::MeshUploadCapBytes();
        double worstNoCap = 0, worstCap = 0;
        int framesNoCap = 0, framesCap = 0;
        burst(~0ull, 0.01f, worstNoCap, framesNoCap);
        burst(4ull << 20, 0.02f, worstCap, framesCap);
        SceneRenderer::MeshUploadCapBytes() = cap0;
        std::printf("  400 new meshes (about 29 MB): no cap: worst frame %.1f ms, %d frame(s); a 4 MB cap: worst frame %.1f ms, all in after %d frames\n",
                    worstNoCap, framesNoCap, worstCap, framesCap);
        CHECK(framesNoCap == 1 && framesCap > 1 && framesCap < 40);
    }

    TEST_STEP("clustered lighting: the lights sorted into clusters on the GPU; past 16 lights, every one shows");
    {
        // A floor under a grid of coloured point lights. `lamps` lights; the fixed-list renderer (a second SceneRenderer on
        // the same device, built without clusters) takes the first 16.
        auto scene = [&](Scene& s, int lamps) {
            AddLightFloor(s, 60.0f);
            for (int i = 0; i < lamps; ++i) {
                GameObject* lamp = s.CreateGameObject("Lamp");
                auto* l = lamp->AddComponent<Light>();
                l->type = Light::Type::Point;
                l->color = Color::FromBytes((std::uint8_t)(80 + (i * 53) % 176), (std::uint8_t)(80 + (i * 97) % 176), (std::uint8_t)(80 + (i * 31) % 176));
                l->intensity = 1.5f;
                l->range = 3.5f;
                l->castShadows = false;
                lamp->transform->localPosition = Vec3{(float)(i % 16) * 3.0f - 22.5f, 0.8f, -(float)(i / 16) * 3.0f + 4.0f};
            }
            s.renderSettings.skybox = false;
            s.Start(); s.Update(0.0f);
            ApplySceneLight(s);
        };
        const int CW = 192, CH = 108;
        const Vec3 eye{0, 14, 14};
        const Mat4 vp = Mat4::Perspective(60.0f, (float)CW / (float)CH, 0.1f, 150.0f) * Mat4::LookAt(eye, Vec3{0, 0, -10}, Vec3{0, 1, 0});
        SceneRenderer* clusteredR = r->Scene3D();
        SceneRenderer::ClusteredLighting() = false;
        SceneRenderer fixedR(*r->GetDevice());
        const bool fixedOk = fixedR.Init();
        SceneRenderer::ClusteredLighting() = true;
        CHECK(fixedOk);
        const bool canCluster = r->GetDevice()->GetComputeCaps().compute;
        auto draw = [&](SceneRenderer& sr, Scene& s, std::vector<std::uint8_t>& px, double& ms) {
            px.assign((std::size_t)CW * CH * 4, 0);
            sr.Render(s, vp, eye, CW, CH, clear, nullptr, px.data());   // warm-up
            const auto t0 = std::chrono::steady_clock::now();
            for (int f = 0; f < 5; ++f) sr.Render(s, vp, eye, CW, CH, clear, nullptr, px.data());
            ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 5.0;
        };
        auto meanLuma = [&](const std::vector<std::uint8_t>& px) {
            double sum = 0;
            for (std::size_t i = 0; i + 3 < px.size(); i += 4) sum += Luma(px, i);
            return sum / (double)(px.size() / 4);
        };
        if (clusteredR && fixedOk) {
            // 16 lights: both paths shade the same lights, so the pictures match.
            Scene s16{"16 lamps"};
            scene(s16, 16);
            std::vector<std::uint8_t> a, b;
            double msA = 0, msB = 0;
            draw(*clusteredR, s16, a, msA);
            const SceneRenderer::Stats st16 = clusteredR->LastStats();
            draw(fixedR, s16, b, msB);
            int big = 0;
            const double mean = MeanAbs(a, b, &big);
            std::printf("  16 lights: clustered %s, %.1f ms; the fixed list %.1f ms; pictures: mean difference %.3f, %d pixels off by more than 40\n",
                        st16.clustered ? "yes" : "no", msA, msB, mean, big);
            CHECK(st16.clustered == canCluster);
            CHECK(mean < 0.5 && big == 0);
            // 160 lights: the clusters take all of them, the fixed list 16; the floor far from the first 16 is lit only with
            // clusters.
            Scene s160{"160 lamps"};
            scene(s160, 160);
            double msC = 0, msD = 0;
            draw(*clusteredR, s160, a, msC);
            const SceneRenderer::Stats stC = clusteredR->LastStats();
            draw(fixedR, s160, b, msD);
            const SceneRenderer::Stats stD = fixedR.LastStats();
            const double lumC = meanLuma(a), lumD = meanLuma(b);
            std::printf("  160 lights: clustered %u lights (%u dropped), mean brightness %.1f, %.1f ms; the fixed list %u lights (%u dropped),"
                        " mean brightness %.1f, %.1f ms\n", stC.lights, stC.lightsDropped, lumC, msC, stD.lights, stD.lightsDropped, lumD, msD);
            CHECK(stD.lights == 16 && stD.lightsDropped == 144 && !stD.clustered);
            if (canCluster) {
                CHECK(stC.clustered && stC.lights == 160 && stC.lightsDropped == 0);
                CHECK(lumC > lumD + 5.0);
            }
            // More than two shadowed point lights: the local atlas grows to 8 x 8 tiles with the clusters (the fixed list
            // keeps 4 x 4: two point lights' twelve faces). Five lamps, each with a pillar beside it; the floor behind the
            // farthest pillar is in its lamp's shadow only where that lamp has tiles.
            Scene s5{"five shadowed lamps"};
            AddLightFloor(s5, 40.0f);
            for (int i = 0; i < 5; ++i) {
                const float z = 4.0f - 4.0f * (float)i;
                GameObject* lamp = s5.CreateGameObject("Lamp");
                auto* l = lamp->AddComponent<Light>();
                l->type = Light::Type::Point; l->range = 6.0f; l->intensity = 2.0f;
                lamp->transform->localPosition = Vec3{0.0f, 2.0f, z};
                GameObject* pillar = s5.CreateGameObject("Pillar");
                pillar->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
                pillar->transform->localPosition = Vec3{1.2f, 1.0f, z};
                pillar->transform->localScale = Vec3{0.4f, 2.0f, 0.4f};
            }
            s5.renderSettings.skybox = false;
            s5.Start(); s5.Update(0.0f); ApplySceneLight(s5);
            const bool wasOn = ShadowsEnabled();
            ShadowsEnabled() = true;
            std::vector<std::uint8_t> withC(CW * CH * 4), withF(CW * CH * 4);
            const Vec3 eye5{0, 12, 12};
            const Mat4 vp5 = Mat4::Perspective(60.0f, (float)CW / (float)CH, 0.1f, 150.0f) * Mat4::LookAt(eye5, Vec3{0, 0, -4}, Vec3{0, 1, 0});
            clusteredR->Render(s5, vp5, eye5, CW, CH, clear, nullptr, withC.data());
            const SceneRenderer::Stats stT = clusteredR->LastStats();
            fixedR.Render(s5, vp5, eye5, CW, CH, clear, nullptr, withF.data());
            const SceneRenderer::Stats stF = fixedR.LastStats();
            ShadowsEnabled() = wasOn;
            auto pix5 = [&](Vec3 p) { const Vec4 c = vp5 * Vec4{p, 1.0f};
                const int x = (int)((c.x / c.w * 0.5f + 0.5f) * CW), y = (int)((0.5f - c.y / c.w * 0.5f) * CH);
                return ((std::size_t)y * CW + (std::size_t)x) * 4; };
            const Vec3 behindFar{2.4f, 0.0f, -12.0f};   // behind the farthest pillar, seen from its lamp
            std::printf("  five shadowed point lights: clustered %u local tiles, behind the far pillar %.1f; the fixed list %u tiles, %.1f\n",
                        stT.localShadowTiles, Luma(withC, pix5(behindFar)), stF.localShadowTiles, Luma(withF, pix5(behindFar)));
            CHECK(stF.localShadowTiles == 12);
            if (canCluster) {
                CHECK(stT.localShadowTiles == 30);
                CHECK(Luma(withC, pix5(behindFar)) < Luma(withF, pix5(behindFar)) - 8.0f);
            }
        }
    }

    TEST_STEP("compute: a compute pass writes per-instance data and indirect draw commands that a draw then reads");
    if (Device* dev = r->GetDevice()) {
        const ComputeCaps cc = dev->GetComputeCaps();
        std::printf("  compute %s, indirect draws %s\n", cc.compute ? "yes" : "no", cc.drawIndirect ? "yes" : "no");
        ShaderTarget target;
        if (!cc.compute || !cc.drawIndirect || !ShaderTargetFor(dev->GetCaps().backend, target)) {
            std::printf("  (no compute or indirect draws on this device: the step is not run)\n");
        } else {
            // 16 quads in a 4 x 4 grid; the compute pass places them and keeps the even ones (instance count 1, the odd
            // ones 0), one indexed command per quad whose first instance is the quad's record in the buffer it wrote.
            const char* kCull =
                "shader \"Test/PlaceQuads\";\nprogram;\nuniform vec4 u_count;\nbuffer quads write;\nindirect draws;\n"
                "compute(8) {\n"
                "    float i = globalId.x;\n"
                "    if (i < u_count.x) {\n"
                "        quads[i] = vec4(-0.75 + mod(i, 4.0) * 0.5, -0.75 + floor(i / 4.0) * 0.5, 0.15, 1.0);\n"
                "        drawIndexedIndirect(draws, i, 6.0, mod(i, 2.0) < 0.5 ? 1.0 : 0.0, 0.0, 0.0, i);\n"
                "    }\n"
                "}\n";
            const char* kQuad =
                "shader \"Test/Quad\";\nprogram;\nattribute vec3 a_position;\nattribute vec4 i_data0;\n"
                "vertex { clip = vec4(a_position.xy * i_data0.z + i_data0.xy, 0.5, 1.0); }\n"
                "fragment { color = vec4(1.0, 1.0, 1.0, 1.0); }\n";
            const ProgramBinaries cb = BuildProgram(kCull, oshader::ProgramOptions(), target);
            const ProgramBinaries qb = BuildProgram(kQuad, oshader::ProgramOptions(), target);
            if (!cb.ok) std::printf("  compute program: %s\n", cb.error.c_str());
            if (!qb.ok) std::printf("  quad program: %s\n", qb.error.c_str());
            CHECK(cb.ok && cb.info.isCompute && cb.info.buffers.size() == 2 && qb.ok);
            const ProgramHandle cp = cb.ok ? dev->CreateComputeProgram(ToComputeProgramDesc(cb)) : ProgramHandle{};
            const ProgramHandle qp = qb.ok ? dev->CreateProgram(ToProgramDesc(qb)) : ProgramHandle{};
            if (!cp.Valid()) std::printf("  CreateComputeProgram: %s\n", dev->LastError().c_str());
            CHECK(cp.Valid() && qp.Valid());
            if (cp.Valid() && qp.Valid() && cb.info.buffers.size() == 2) {
                const float corners[12] = {-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, 1, 0};
                const std::uint32_t idx[6] = {0, 1, 2, 0, 2, 3};
                VertexLayout vl; vl.Add(Attrib::Position, 3);
                const VertexBufferHandle vb = dev->CreateVertexBuffer(vl, corners, 4);
                const IndexBufferHandle ib = dev->CreateIndexBuffer(idx, 6);
                const ComputeBufferHandle quads = dev->CreateComputeBuffer(16);
                const IndirectBufferHandle draws = dev->CreateIndirectBuffer(16);
                RenderTargetDesc td; td.width = 64; td.height = 64; td.depth = false; td.readBack = true;
                const RenderTargetHandle rt = dev->CreateRenderTarget(td);
                CHECK(vb.Valid() && ib.Valid() && quads.Valid() && draws.Valid() && rt.Valid());
                ViewDesc cv; cv.target = rt; cv.width = 64; cv.height = 64;
                dev->SetView(200, cv);
                ViewDesc dv; dv.target = rt; dv.width = 64; dv.height = 64; dv.clearColor = true;
                dev->SetView(201, dv);
                const float count[4] = {16, 0, 0, 0};
                dev->SetUniform(dev->FindUniform(cp, "u_count"), count);
                dev->SetComputeBuffer((std::uint8_t)cb.info.buffers[0].stage, quads, BufferAccess::Write);
                dev->SetComputeBuffer((std::uint8_t)cb.info.buffers[1].stage, draws, BufferAccess::Write);
                dev->Dispatch(200, cp, 2);   // 2 workgroups of 8
                dev->SetVertexBuffer(vb);
                dev->SetIndexBuffer(ib);
                dev->SetInstanceBuffer(quads, 0, 16);
                RenderState st; st.depth = RenderState::Depth::Off; st.depthWrite = false; st.cull = RenderState::Cull::None;
                dev->SetState(st);
                dev->SubmitIndirect(201, qp, draws, 0, 16);
                std::vector<std::uint8_t> px(64 * 64 * 4, 0);
                CHECK(dev->ReadRenderTarget(rt, px.data()));
                // Which quads drew: one character per quad ('#' drawn, '.' not), and how many were right.
                auto look = [&](std::string& map) {
                    int right = 0;
                    map.clear();
                    for (int i = 0; i < 16; ++i) {   // each quad's centre: white where it was kept, the clear colour where not
                        const float cx = -0.75f + (float)(i % 4) * 0.5f, cy = -0.75f + (float)(i / 4) * 0.5f;
                        const int x = (int)((cx * 0.5f + 0.5f) * 64.0f), y = (int)((0.5f - cy * 0.5f) * 64.0f);
                        const std::uint8_t v = px[((std::size_t)y * 64 + (std::size_t)x) * 4];
                        const bool kept = i % 2 == 0;
                        if ((kept && v > 200) || (!kept && v < 50)) ++right;
                        map += v > 200 ? '#' : v < 50 ? '.' : '?';
                    }
                    return right;
                };
                std::string drawn;
                const int right = look(drawn);
                int white = 0;
                for (std::size_t k = 0; k < px.size(); k += 4) white += px[k] > 200 ? 1 : 0;
                std::printf("  quads right: %d of 16 (drawn %s, want #.#.#.#.#.#.#.#.); white pixels %d (8 quads of about %d)\n", right, drawn.c_str(),
                            white, (int)(0.15f * 32 * 0.15f * 32 * 4));
                if (right != 16) {
                    // Tell the parts apart for the next run: the same commands drawn one submit each (the device walking
                    // several commands, or the commands themselves?), then one plain instanced draw of the 16 records
                    // (the compute pass's per-instance data alone, no indirect buffer).
                    dev->SetView(201, dv);
                    for (std::uint32_t i = 0; i < 16; ++i) {
                        dev->SetVertexBuffer(vb); dev->SetIndexBuffer(ib); dev->SetInstanceBuffer(quads, 0, 16); dev->SetState(st);
                        dev->SubmitIndirect(201, qp, draws, i, 1);
                    }
                    CHECK(dev->ReadRenderTarget(rt, px.data()));
                    std::string one;
                    const int rightOne = look(one);
                    dev->SetView(201, dv);
                    dev->SetVertexBuffer(vb); dev->SetIndexBuffer(ib); dev->SetInstanceBuffer(quads, 0, 16); dev->SetState(st);
                    dev->Submit(201, qp);
                    CHECK(dev->ReadRenderTarget(rt, px.data()));
                    std::string plain;
                    look(plain);
                    std::printf("  diagnosis: one command per submit: %d right (drawn %s); the records as a plain instanced draw of 16: drawn %s"
                                " (want all '#': the positions the compute pass wrote)\n", rightOne, one.c_str(), plain.c_str());
                }
                CHECK(right == 16);
                dev->Destroy(vb); dev->Destroy(ib); dev->Destroy(quads); dev->Destroy(draws); dev->Destroy(rt);
                dev->SetView(200, ViewDesc{}); dev->SetView(201, ViewDesc{});   // the views no longer name the target
            }
            if (cp.Valid()) dev->Destroy(cp);
            if (qp.Valid()) dev->Destroy(qp);
        }
    }

    // ---- ray tracing (docs/rendering/okay_renderer.md, "Ray tracing") ------------------------------------------------
    SceneRenderer::RayTracing() = rtDefault;
    const bool rtReady = r->Scene3D() && r->Scene3D()->RayTracingReady();
    std::printf("  ray tracing on by default: %s; programs built: %s\n", rtDefault ? "yes" : "no", rtReady ? "yes" : "no");
    CHECK(rtDefault);
    // A top-down view of a floor and what stands on it, for the shadow steps.
    auto rtScenePixel = [](const Mat4& vp, int W, int H, Vec3 p) {
        const Vec4 c = vp * Vec4{p, 1.0f};
        const int x = (int)((c.x / c.w * 0.5f + 0.5f) * W), y = (int)((0.5f - c.y / c.w * 0.5f) * H);
        return ((std::size_t)std::min(std::max(y, 0), H - 1) * W + (std::size_t)std::min(std::max(x, 0), W - 1)) * 4;
    };
    auto rtSun = [](Scene& s, float pitch, float yaw, float soft) {
        GameObject* sun = s.CreateGameObject("Sun");
        Light* l = sun->AddComponent<Light>();
        l->shadowSoftness = soft;
        sun->transform->localRotation = Quat::Euler(pitch, yaw, 0);
        return sun;
    };

    TEST_STEP("ray tracing: the GPU's walk of the hierarchy finds what the CPU's walk finds");
    if (Device* dev = r->GetDevice()) {
        ShaderTarget target;
        std::string src;
        if (!dev->GetComputeCaps().compute || !ShaderTargetFor(dev->GetCaps().backend, target) || !EngineShaderSource("raytrace", src)) {
            std::printf("  (no compute here: not run)\n");
        } else {
            // 40 objects of three meshes, turned and scaled; one camera ray per pixel on the GPU (raytrace.okayshader
            // MODE 2), the same rays walked on the CPU (RayScene::Trace, the same layout).
            Mesh sphere = Mesh::Sphere(0.7f, 14, 10), cube = Mesh::Cube(1.0f), cyl = Mesh::Cylinder(0.4f, 1.5f, 12);
            RayScene rs;
            rs.Begin();
            std::uint32_t seed = 99u;
            auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return (float)(seed >> 8) / 16777216.0f; };
            for (int i = 0; i < 40; ++i) {
                const Mesh& m = i % 3 == 0 ? sphere : i % 3 == 1 ? cube : cyl;
                const Mat4 model = Mat4::TRS(Vec3{rnd() * 12.0f - 6.0f, rnd() * 6.0f - 3.0f, rnd() * 10.0f - 8.0f},
                                             Quat::Euler(rnd() * 360.0f, rnd() * 360.0f, rnd() * 360.0f),
                                             Vec3{0.6f + rnd(), 0.6f + rnd(), 0.6f + rnd()});
                rs.Add(m, model, RayMaterial{});
            }
            CHECK(rs.Commit(1000000));
            oshader::ProgramOptions po;
            po.defines = {{"MODE", 2.0f}};
            po.spirv = target == ShaderTarget::Spirv;
            const ProgramBinaries b = BuildProgram(src, po, target, "raytrace.okayshader (MODE 2)");
            if (!b.ok) std::printf("  %s\n", b.error.c_str());
            CHECK(b.ok);
            const ProgramHandle prog = b.ok ? dev->CreateProgram(ToProgramDesc(b)) : ProgramHandle{};
            CHECK(prog.Valid());
            if (prog.Valid()) {
                const int W = 96, H = 72;
                const Vec3 eye{0, 1, 9};
                const Mat4 vp = Mat4::Perspective(60.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, -2}, Vec3{0, 1, 0});
                const Mat4 inv = vp.Inverse();
                const ComputeBufferHandle buf = dev->CreateComputeBuffer(rs.Records(), rs.Data().data());
                const float quad[18] = {-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, -1, 0, 1, 1, 0, -1, 1, 0};
                VertexLayout vl; vl.Add(Attrib::Position, 3);
                const VertexBufferHandle vb = dev->CreateVertexBuffer(vl, quad, 6);
                RenderTargetDesc td; td.width = W; td.height = H; td.depth = false; td.readBack = true;
                const RenderTargetHandle rt = dev->CreateRenderTarget(td);
                ViewDesc v; v.target = rt; v.width = W; v.height = H; v.clearColor = true;
                dev->SetView(202, v);
                const float scale = 20.0f;
                const float sceneU[4] = {(float)rs.TopRoot(), (float)rs.TopEnd(), 1000.0f, scale};
                dev->SetUniform(dev->FindUniform(prog, "u_rtInvViewProj"), inv.m);
                dev->SetUniform(dev->FindUniform(prog, "u_rtScene"), sceneU);
                const float zero[4] = {0, 0, 0, 0};
                dev->SetUniform(dev->FindUniform(prog, "u_rtSun"), zero);
                for (const oshader::ProgramBuffer& pb : b.info.buffers)
                    if (pb.name == "rtScene" && pb.stage >= 0) dev->SetComputeBuffer((std::uint8_t)pb.stage, buf, BufferAccess::Read);
                dev->SetVertexBuffer(vb);
                RenderState st; st.depth = RenderState::Depth::Off; st.depthWrite = false; st.cull = RenderState::Cull::None;
                dev->SetState(st);
                dev->Submit(202, prog);
                std::vector<std::uint8_t> px((std::size_t)W * H * 4, 0);
                CHECK(dev->ReadRenderTarget(rt, px.data()));
                int gpuHits = 0, cpuHits = 0, hitDiff = 0, instDiff = 0, tDiff = 0, cpuMaxSteps = 0;
                double gpuSteps = 0.0;
                for (int y = 0; y < H; ++y)
                    for (int x = 0; x < W; ++x) {
                        const std::uint8_t* q = &px[((std::size_t)y * W + x) * 4];
                        const float nx = (x + 0.5f) / W * 2.0f - 1.0f, ny = 1.0f - (y + 0.5f) / H * 2.0f;
                        const Vec4 a = inv * Vec4{nx, ny, -1.0f, 1.0f}, c = inv * Vec4{nx, ny, 1.0f, 1.0f};
                        const Vec3 o{a.x / a.w, a.y / a.w, a.z / a.w};
                        const Vec3 d = (Vec3{c.x / c.w, c.y / c.w, c.z / c.w} - o).Normalized();
                        RayHit h;
                        int steps = 0;
                        const bool cpu = rs.Trace(o, d, 1000.0f, false, h, 0, 4096, &steps);
                        cpuMaxSteps = std::max(cpuMaxSteps, steps);
                        const bool gpu = q[3] > 127;
                        gpuHits += gpu; cpuHits += cpu;
                        gpuSteps += q[2] / 255.0 * 4096.0;
                        if (gpu != cpu) { ++hitDiff; continue; }
                        if (!gpu) continue;
                        if (q[1] != h.instance + 1) ++instDiff;
                        if (std::fabs(q[0] / 255.0f * scale - std::min(h.t, scale)) > scale / 255.0f + 0.01f) ++tDiff;
                    }
                std::printf("  %d x %d rays: GPU hits %d, CPU hits %d; hit or miss differs at %d, the object at %d, the distance at %d;"
                            " GPU steps per ray %.1f (CPU at most %d of 4096)\n",
                            W, H, gpuHits, cpuHits, hitDiff, instDiff, tDiff, gpuSteps / (W * H), cpuMaxSteps);
                CHECK(cpuHits > W * H / 10);
                CHECK(hitDiff <= W * H / 500);   // a ray grazing an edge may round either way on the two
                CHECK(instDiff <= W * H / 500 && tDiff <= W * H / 500);
                if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_camera.png", rhitest::FlipRows(px.data(), W, H), W, H);
                dev->SetView(202, ViewDesc{});
                dev->Destroy(rt); dev->Destroy(vb); dev->Destroy(buf); dev->Destroy(prog);
            }
        }
    }

    TEST_STEP("ray tracing: sun shadows match the shadow map's on a simple scene");
    {
        Scene s{"rt shadow"};
        AddLightFloor(s, 14.0f);
        GameObject* box = s.CreateGameObject("Box");
        box->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
        box->transform->localPosition = Vec3{0, 1.2f, 0};
        GameObject* sph = s.CreateGameObject("Ball");
        sph->AddComponent<MeshRenderer>()->mesh = Mesh::Sphere(0.6f, 24, 16);
        sph->transform->localPosition = Vec3{-2.5f, 0.6f, 1.0f};
        rtSun(s, 60.0f, 30.0f, 0.2f);
        s.renderSettings.skybox = false;
        const int W = 160, H = 120;
        const Vec3 eye{0, 8, 8};
        const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        SceneRenderer::RayTracing() = true;
        std::vector<std::uint8_t> rtPx = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        SceneRenderer::RayTracing() = false;
        std::vector<std::uint8_t> mapPx = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st2 = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        SceneRenderer::RayTracing() = true;
        ShadowsEnabled() = wasOn;
        // The cost, roughly (llvmpipe: the "GPU" is the CPU): five frames of each after one to settle.
        auto timeFrames = [&](bool traced) {
            SceneRenderer::RayTracing() = traced;
            ShadowsEnabled() = true;
            r->RenderScene(s, vp, eye, W, H, clear);
            const auto t0 = std::chrono::steady_clock::now();
            for (int k = 0; k < 5; ++k) r->RenderScene(s, vp, eye, W, H, clear);
            ShadowsEnabled() = wasOn;
            SceneRenderer::RayTracing() = true;
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 5.0;
        };
        const double msTraced = timeFrames(true), msMaps = timeFrames(false);
        std::printf("  %d x %d, OpenGL here: %.1f ms per frame traced, %.1f ms with the shadow maps\n", W, H, msTraced, msMaps);
        int big = 0;
        const double mean = MeanAbs(rtPx, mapPx, &big);
        // The shadow of the box on the floor: under it toward away from the sun.
        const Vec3 toSun = SceneLight::Direction() * -1.0f;
        const Vec3 shade = Vec3{0, 1.2f, 0} - toSun * (1.2f / std::max(toSun.y, 0.1f));
        const float rtShade = Luma(rtPx, rtScenePixel(vp, W, H, shade)), mapShade = Luma(mapPx, rtScenePixel(vp, W, H, shade));
        const float rtOpen = Luma(rtPx, rtScenePixel(vp, W, H, Vec3{4.5f, 0, 3.5f})), mapOpen = Luma(mapPx, rtScenePixel(vp, W, H, Vec3{4.5f, 0, 3.5f}));
        std::printf("  traced: %s, %u objects, %llu triangles, cascades %u (shadow maps: cascades %u); in the box's shadow %.1f"
                    " against %.1f, open floor %.1f against %.1f; mean difference %.2f, pixels off by more than 40: %d of %d\n",
                    st.rayTraced ? "yes" : "no", st.rtInstances, (unsigned long long)st.rtTriangles, st.cascades, st2.cascades,
                    rtShade, mapShade, rtOpen, mapOpen, mean, big, W * H);
        CHECK(st.rayTraced && st.cascades == 0 && st.rtInstances == 3);
        CHECK(!st2.rayTraced && st2.cascades >= 1);
        CHECK(rtShade < rtOpen - 25.0f);
        CHECK(std::fabs(rtShade - mapShade) < 20.0f && std::fabs(rtOpen - mapOpen) < 6.0f);
        CHECK(mean < 4.0 && big <= W * H / 50);
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_shadow.png", rhitest::FlipRows(rtPx.data(), W, H), W, H);
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_shadow_maps.png", rhitest::FlipRows(mapPx.data(), W, H), W, H);
        }
    }

    TEST_STEP("ray tracing: soft shadows are hard where the caster touches and softer away from it");
    {
        // A tall thin post on the floor, the sun low from one side with wide Soft Edges, seen from straight above: across
        // the post's shadow, the edge's blur (10 % to 90 % of the way from open floor to full shadow) is measured near the
        // post's foot and near the far end of the shadow.
        Scene s{"rt penumbra"};
        AddLightFloor(s, 20.0f);
        GameObject* post = s.CreateGameObject("Post");
        post->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
        post->transform->localScale = Vec3{0.3f, 5.0f, 0.3f};
        post->transform->localPosition = Vec3{-3.0f, 2.5f, 0};
        GameObject* sunGo = rtSun(s, 40.0f, 0.0f, 1.0f);
        s.renderSettings.skybox = false;
        const int W = 256, H = 256;
        const Vec3 eye{0.5f, 14, 0.001f};
        const Mat4 vp = Mat4::Perspective(40.0f, 1.0f, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0.5f, 0, 0}, Vec3{0, 0, -1});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        ShadowsEnabled() = wasOn;
        // The shadow runs from the foot away from the sun along the floor.
        Vec3 away = SceneLight::Direction();
        away.y = 0.0f;
        away = away.Normalized();
        const Vec3 side = Vec3::Cross(Vec3{0, 1, 0}, away).Normalized();
        const Vec3 foot{-3.0f, 0, 0};
        auto blur = [&](float along) {   // metres of the 10-90 % edge across the shadow at `along` from the foot
            std::vector<float> l;
            for (int k = 0; k <= 160; ++k) l.push_back(Luma(px, rtScenePixel(vp, W, H, foot + away * along + side * (-2.0f + k * 0.025f))));
            float lo = 255.0f, hi = 0.0f;
            for (float v : l) { lo = std::min(lo, v); hi = std::max(hi, v); }
            const float a = lo + 0.1f * (hi - lo), b = lo + 0.9f * (hi - lo);
            // The edge on the side of +side: from the darkest sample outward.
            std::size_t c = 0;
            for (std::size_t k = 0; k < l.size(); ++k) if (l[k] < l[c]) c = k;
            std::size_t k10 = c, k90 = c;
            while (k10 + 1 < l.size() && l[k10] < a) ++k10;
            while (k90 + 1 < l.size() && l[k90] < b) ++k90;
            return std::make_pair((float)(k90 - k10) * 0.025f, hi - lo);
        };
        const auto nearB = blur(0.6f), farB = blur(4.8f);
        std::printf("  traced %s; the edge's blur near the foot %.3f m (contrast %.0f), 4.8 m along the shadow %.3f m (contrast %.0f)\n",
                    st.rayTraced ? "yes" : "no", nearB.first, nearB.second, farB.first, farB.second);
        CHECK(st.rayTraced);
        CHECK(nearB.second > 40.0f && farB.second > 20.0f);
        CHECK(nearB.first <= 0.2f);
        CHECK(farB.first >= nearB.first * 2.0f && farB.first >= 0.15f);
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_penumbra.png", rhitest::FlipRows(px.data(), W, H), W, H);
        (void)sunGo;
    }

    TEST_STEP("ray tracing: a mirror floor reflects an object that is off screen");
    {
        Scene s{"rt mirror"};
        GameObject* floor = s.CreateGameObject("Mirror");
        auto* fr = floor->AddComponent<MeshRenderer>();
        fr->mesh = Mesh::Cube(1.0f);
        fr->color = Color::FromBytes(230, 230, 230);
        fr->metallic = 1.0f;
        fr->specular = 1.0f;
        fr->shininess = 2000.0f;
        floor->transform->localPosition = Vec3{0, -0.1f, 0};
        floor->transform->localScale = Vec3{30, 0.2f, 30};
        GameObject* box = s.CreateGameObject("Red");
        auto* br = box->AddComponent<MeshRenderer>();
        br->mesh = Mesh::Cube(1.0f);
        br->color = Color::FromBytes(230, 20, 20);
        box->transform->localScale = Vec3{3.0f, 2.0f, 0.5f};
        box->transform->localPosition = Vec3{0, 3.5f, -1.0f};   // above the camera's view: never on screen
        rtSun(s, 50.0f, 20.0f, 0.2f);
        s.renderSettings.skybox = false;
        const int W = 160, H = 120;
        const Vec3 eye{0, 1.5f, 6};
        const Mat4 vp = Mat4::Perspective(40.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 2.5f}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        // Where the floor reflects the box: the mirror point between the eye and the box's centre's image below the floor.
        const Vec3 image{0, -3.5f, -1.0f};
        const float tt = eye.y / (eye.y - image.y);
        const Vec3 onFloor = eye + (image - eye) * tt;
        std::vector<std::uint8_t> on = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        SceneRenderer::RayTracing() = false;
        std::vector<std::uint8_t> off = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        SceneRenderer::RayTracing() = true;
        // The reddest pixel within 8 pixels of where the box's centre is mirrored (the box's underside: lit by the
        // ambient only, so a dim red).
        std::size_t at = rtScenePixel(vp, W, H, onFloor);
        {
            const int cx = (int)((at / 4) % (std::size_t)W), cy = (int)((at / 4) / (std::size_t)W);
            int bestRed = -1000;
            for (int y = std::max(cy - 8, 0); y <= std::min(cy + 8, H - 1); ++y)
                for (int x = std::max(cx - 8, 0); x <= std::min(cx + 8, W - 1); ++x) {
                    const std::size_t q = ((std::size_t)y * W + x) * 4;
                    const int red = (int)on[q] - std::max((int)on[q + 1], (int)on[q + 2]);
                    if (red > bestRed) { bestRed = red; at = q; }
                }
        }
        const Vec4 boxClip = vp * Vec4{Vec3{0, 2.5f, -1.0f}, 1.0f};
        std::printf("  traced %s, reflectors %u, items in the colour pass %u (the box is a shadow caster; not on screen); the box's lowest edge at clip y %.2f (above the view);"
                    " the floor at the reflection: %d %d %d traced, %d %d %d without\n",
                    st.rayTraced ? "yes" : "no", st.rtReflectors, st.items, boxClip.y / boxClip.w,
                    on[at], on[at + 1], on[at + 2], off[at], off[at + 1], off[at + 2]);
        CHECK(st.rayTraced && st.rtReflectors == 1);
        CHECK(boxClip.y / boxClip.w > 1.0f);
        CHECK(on[at] >= on[at + 1] + 20 && on[at] >= on[at + 2] + 20);   // red in the mirror (its underside: ambient light only)
        CHECK(std::abs((int)off[at] - (int)off[at + 1]) < 20);           // without the rays: the plain environment
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_mirror.png", rhitest::FlipRows(on.data(), W, H), W, H);
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_mirror_off.png", rhitest::FlipRows(off.data(), W, H), W, H);
        }
    }

    TEST_STEP("ray tracing: ambient occlusion darkens the floor where a box meets it");
    {
        Scene s{"rt occlusion"};
        AddLightFloor(s, 12.0f);
        GameObject* box = s.CreateGameObject("Box");
        box->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
        box->transform->localPosition = Vec3{0, 0.5f, 0};
        GameObject* sun = rtSun(s, 90.0f, 0.0f, 0.2f);
        if (sun->transform->Forward().y > 0.0f) sun->transform->localRotation = Quat::Euler(-90.0f, 0, 0);
        sun->GetComponent<Light>()->intensity = 0.2f;   // mostly ambient light
        s.renderSettings.skybox = false;
        const int W = 160, H = 120;
        const Vec3 eye{0, 5, 5};
        const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const float keep = SceneRenderer::RayTracedOcclusion();
        std::vector<std::uint8_t> ao = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        SceneRenderer::RayTracedOcclusion() = 0.0f;
        std::vector<std::uint8_t> noAo = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        SceneRenderer::RayTracedOcclusion() = keep;
        const std::size_t nearBox = rtScenePixel(vp, W, H, Vec3{0.62f, 0, 0}), open = rtScenePixel(vp, W, H, Vec3{3.5f, 0, 0});
        std::printf("  floor beside the box %.1f with occlusion, %.1f without; open floor %.1f and %.1f\n",
                    Luma(ao, nearBox), Luma(noAo, nearBox), Luma(ao, open), Luma(noAo, open));
        CHECK(Luma(ao, nearBox) < Luma(noAo, nearBox) - 8.0f);
        CHECK(std::fabs(Luma(ao, open) - Luma(noAo, open)) < 4.0f);
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_occlusion.png", rhitest::FlipRows(ao.data(), W, H), W, H);
    }

    TEST_STEP("ray tracing, round 2: copies of one mesh trace in one instanced draw");
    {
        Scene s{"rt instanced"};
        AddLightFloor(s, 30.0f);
        for (int i = 0; i < 400; ++i) {
            GameObject* g = s.CreateGameObject("Crate");
            g->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(0.4f);
            g->transform->localPosition = Vec3{(i % 20) * 0.9f - 9.0f, 0.2f + (i % 3) * 0.3f, (i / 20) * 0.9f - 9.0f};
        }
        rtSun(s, 55.0f, 25.0f, 0.3f);
        s.renderSettings.skybox = false;
        const int W = 160, H = 120;
        const Vec3 eye{0, 12, 12};
        const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        // Against the shadow maps without the traced occlusion (which darkens between the crates on purpose).
        const float keepAo = SceneRenderer::RayTracedOcclusion();
        SceneRenderer::RayTracedOcclusion() = 0.0f;
        std::vector<std::uint8_t> noAo = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        SceneRenderer::RayTracedOcclusion() = keepAo;
        SceneRenderer::RayTracing() = false;
        std::vector<std::uint8_t> maps = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        SceneRenderer::RayTracing() = true;
        ShadowsEnabled() = wasOn;
        int big = 0;
        const double mean = MeanAbs(noAo, maps, &big);
        std::printf("  traced %s: %u visible items, %u trace-pass draws (%u instanced); without the occlusion against the"
                    " shadow maps: mean difference %.2f\n", st.rayTraced ? "yes" : "no", st.items, st.rtDraws, st.rtInstancedDraws, mean);
        CHECK(st.rayTraced && st.rtInstancedDraws >= 1 && st.rtDraws <= 8);
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_instanced.png", rhitest::FlipRows(px.data(), W, H), W, H);
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_instanced_maps.png", rhitest::FlipRows(maps.data(), W, H), W, H);
        }
        CHECK(mean < 8.0 && big <= W * H / 25);   // soft traced edges against the maps' filter on 400 small crates
    }

    TEST_STEP("ray tracing, round 2: a mesh skinned on the GPU casts its traced shadow where it is posed, not in its bind pose");
    {
        Scene s{"rt skinned"};
        AddLightFloor(s, 16.0f);
        GameObject* rig = s.CreateGameObject("Rig");
        GameObject* bone = s.CreateGameObject("Bone");
        bone->transform->SetParent(rig->transform);
        auto* mr = rig->AddComponent<MeshRenderer>();
        Mesh body = Mesh::Cube(1.0f);
        for (Vec3& v : body.vertices) v = Vec3{v.x * 0.8f, v.y * 0.8f + 1.5f, v.z * 0.8f};   // a block floating at 1.5 m
        mr->mesh = body;
        auto* sk = rig->AddComponent<SkinnedMesh>();
        sk->bind = body;
        sk->jointIdx.assign(body.vertices.size(), {0, 0, 0, 0});
        sk->jointWt.assign(body.vertices.size(), {1.0f, 0.0f, 0.0f, 0.0f});
        sk->joints = {bone->transform};
        sk->inverseBind = {Mat4::Identity()};
        GameObject* sun = rtSun(s, 90.0f, 0.0f, 0.1f);
        if (sun->transform->Forward().y > 0.0f) sun->transform->localRotation = Quat::Euler(-90.0f, 0, 0);
        s.renderSettings.skybox = false;
        const bool gpuSkin = SkinnedMesh::GpuSkinning();
        SkinnedMesh::GpuSkinning() = r->SupportsGpuSkinning();
        const int W = 160, H = 120;
        const Vec3 eye{0, 9, 6};
        const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start();
        bone->transform->localPosition = Vec3{3.0f, 0, 0};   // the pose: the block moved 3 m along x
        s.Update(0.0f);
        sk->Skin();
        ApplySceneLight(s);
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        bone->transform->localPosition = Vec3{-2.0f, 0, 0};   // a second pose: refitted, not rebuilt
        s.Update(0.0f);
        sk->Skin();
        std::vector<std::uint8_t> px2 = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st2 = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        ShadowsEnabled() = wasOn;
        SkinnedMesh::GpuSkinning() = gpuSkin;
        // Floor points just beside the block's foot, so the block itself does not cover them in the picture.
        const Vec3 posed{3.0f, 0, -0.3f}, bindSpot{0.0f, 0, -0.3f}, second{-2.0f, 0, -0.3f};
        const float a = Luma(px, rtScenePixel(vp, W, H, posed)), b = Luma(px, rtScenePixel(vp, W, H, bindSpot));
        const float c = Luma(px2, rtScenePixel(vp, W, H, second)), d = Luma(px2, rtScenePixel(vp, W, H, posed));
        std::printf("  GPU skinning %s; traced %s, skinned meshes in the ray scene %u; first pose: floor under the block %.1f,"
                    " under its bind pose %.1f; second pose: under it %.1f, under the first pose %.1f; trees built %u then %u\n",
                    r->SupportsGpuSkinning() ? "yes" : "no", st.rayTraced ? "yes" : "no", st.rtDeforming, a, b, c, d, st.rtMeshesBuilt,
                    st2.rtMeshesBuilt);
        CHECK(r->SupportsGpuSkinning());
        CHECK(st.rayTraced && st.rtDeforming == 1);
        CHECK(a < b - 25.0f && c < d - 25.0f);
        CHECK(st2.rtMeshesBuilt == 0);   // the second pose refitted the tree
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_skinned.png", rhitest::FlipRows(px.data(), W, H), W, H);
    }

    TEST_STEP("ray tracing, round 2: a non-caster shows in the mirror; a see-through surface gets the sun's traced shadow");
    {
        Scene s{"rt masks"};
        GameObject* floor = s.CreateGameObject("Mirror");
        auto* fr = floor->AddComponent<MeshRenderer>();
        fr->mesh = Mesh::Cube(1.0f);
        fr->color = Color::FromBytes(230, 230, 230);
        fr->metallic = 1.0f; fr->specular = 1.0f; fr->shininess = 2000.0f;
        floor->transform->localPosition = Vec3{0, -0.1f, 0};
        floor->transform->localScale = Vec3{30, 0.2f, 30};
        GameObject* box = s.CreateGameObject("Red");
        auto* br = box->AddComponent<MeshRenderer>();
        br->mesh = Mesh::Cube(1.0f);
        br->color = Color::FromBytes(230, 20, 20);
        br->castShadows = false;   // seen by reflection rays only
        box->transform->localScale = Vec3{3.0f, 2.0f, 0.5f};
        box->transform->localPosition = Vec3{0, 3.5f, -1.0f};
        // A see-through panel standing on the right, half of it in the shadow of a post between it and the sun.
        GameObject* glass = s.CreateGameObject("Glass");
        auto* gm = glass->AddComponent<MeshRenderer>();
        gm->mesh = Mesh::Cube(1.0f);
        gm->color = Color{0.9f, 0.9f, 0.9f, 0.6f};
        glass->transform->localScale = Vec3{1.2f, 0.05f, 1.0f};
        glass->transform->localPosition = Vec3{-0.6f, 0.6f, 3.6f};
        GameObject* post = s.CreateGameObject("Shade");
        post->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
        post->transform->localScale = Vec3{0.6f, 0.1f, 1.4f};
        post->transform->localPosition = Vec3{-0.3f, 2.5f, 3.6f};   // a slab above the panel's right half
        GameObject* sun = rtSun(s, 90.0f, 0.0f, 0.1f);
        if (sun->transform->Forward().y > 0.0f) sun->transform->localRotation = Quat::Euler(-90.0f, 0, 0);
        s.renderSettings.skybox = false;
        const int W = 160, H = 120;
        const Vec3 eye{0, 1.5f, 6};
        const Mat4 vp = Mat4::Perspective(40.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 2.5f}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        ShadowsEnabled() = wasOn;
        // The reddest pixel near where the box is mirrored.
        const Vec3 image{0, -3.5f, -1.0f};
        const Vec3 onFloor = eye + (image - eye) * (eye.y / (eye.y - image.y));
        std::size_t at = rtScenePixel(vp, W, H, onFloor);
        int bestRed = -1000;
        {
            const int cx = (int)((at / 4) % (std::size_t)W), cy = (int)((at / 4) / (std::size_t)W);
            for (int y = std::max(cy - 8, 0); y <= std::min(cy + 8, H - 1); ++y)
                for (int x = std::max(cx - 8, 0); x <= std::min(cx + 8, W - 1); ++x) {
                    const std::size_t q = ((std::size_t)y * W + x) * 4;
                    const int red = (int)px[q] - std::max((int)px[q + 1], (int)px[q + 2]);
                    if (red > bestRed) { bestRed = red; at = q; }
                }
        }
        const float shaded = Luma(px, rtScenePixel(vp, W, H, Vec3{-0.15f, 0.63f, 3.6f}));
        const float sunny = Luma(px, rtScenePixel(vp, W, H, Vec3{-1.05f, 0.63f, 3.6f}));
        std::printf("  traced %s, see-through items traced %u; the non-caster in the mirror: red over the others by %d;"
                    " the glass panel under the slab %.1f, in the sun %.1f\n", st.rayTraced ? "yes" : "no", st.rtSeeThrough,
                    bestRed, shaded, sunny);
        CHECK(st.rayTraced && st.rtSeeThrough >= 1);
        CHECK(bestRed >= 20);
        CHECK(shaded < sunny - 15.0f);
        if (shots) rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_masks.png", rhitest::FlipRows(px.data(), W, H), W, H);
    }

    TEST_STEP("ray tracing, round 2: a reflected hit has its picture, smooth normals and the local lights");
    {
        Image green(4, 4);
        for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x) green.SetPixel(x, y, Color::FromBytes(20, 220, 40));
        RegisterTexture("@okr_rt_green", green);
        auto build = [&](Scene& s, bool lamp) {
            GameObject* floor = s.CreateGameObject("Mirror");
            auto* fr = floor->AddComponent<MeshRenderer>();
            fr->mesh = Mesh::Cube(1.0f);
            fr->color = Color::FromBytes(230, 230, 230);
            fr->metallic = 1.0f; fr->specular = 1.0f; fr->shininess = 2000.0f;
            floor->transform->localPosition = Vec3{0, -0.1f, 0};
            floor->transform->localScale = Vec3{30, 0.2f, 30};
            GameObject* box = s.CreateGameObject("Painted");
            auto* br = box->AddComponent<MeshRenderer>();
            br->mesh = Mesh::Cube(1.0f);
            br->texture = "@okr_rt_green";   // white albedo times a green picture
            box->transform->localScale = Vec3{3.0f, 2.0f, 0.5f};
            box->transform->localPosition = Vec3{0, 3.5f, -1.0f};
            if (lamp) {   // a lamp in front of the box's lower face: that face, seen in the mirror, gets brighter
                GameObject* l = s.CreateGameObject("Lamp");
                auto* li = l->AddComponent<Light>();
                li->type = Light::Type::Point;
                li->color = Color::FromBytes(255, 255, 255);
                li->intensity = 3.0f;
                li->range = 3.0f;
                li->castShadows = false;
                l->transform->localPosition = Vec3{0, 1.8f, 0.0f};   // in front of the box's face the mirror shows
            }
            rtSun(s, 50.0f, 20.0f, 0.2f);
            s.renderSettings.skybox = false;
        };
        const int W = 160, H = 120;
        const Vec3 eye{0, 1.5f, 6};
        const Mat4 vp = Mat4::Perspective(40.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 2.5f}, Vec3{0, 1, 0});
        const Vec3 image{0, -3.5f, -1.0f};
        const std::size_t at = rtScenePixel(vp, W, H, eye + (image - eye) * (eye.y / (eye.y - image.y)));
        std::vector<std::uint8_t> plain, lit;
        SceneRenderer::Stats st;
        for (int lamp = 0; lamp < 2; ++lamp) {
            Scene s{"rt hits"};
            build(s, lamp != 0);
            s.Start(); s.Update(0.0f);
            ApplySceneLight(s);
            r->RenderScene(s, vp, eye, W, H, clear);   // the picture loads into the atlas on first use
            (lamp ? lit : plain) = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
            if (!lamp) st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        }
        std::printf("  clustered %s; traced %s, pictures in the atlas %u; in the mirror: %d %d %d (no lamp), %d %d %d (a lamp in front of the box)\n",
                    st.clustered ? "yes" : "no", st.rayTraced ? "yes" : "no", st.rtPictures, plain[at], plain[at + 1], plain[at + 2], lit[at], lit[at + 1], lit[at + 2]);
        CHECK(st.rayTraced && st.rtPictures >= 1);
        CHECK(plain[at + 1] > plain[at] + 15 && plain[at + 1] > plain[at + 2] + 15);   // the green picture, not the white albedo
        CHECK(Luma(lit, at) > Luma(plain, at) + 15.0f);                               // the lamp lights the reflected face
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_hits.png", rhitest::FlipRows(plain.data(), W, H), W, H);
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_hits_lamp.png", rhitest::FlipRows(lit.data(), W, H), W, H);
        }
    }

    TEST_STEP("ray tracing, round 2: a point light's shadow is traced instead of drawn into tiles");
    {
        Scene s{"rt local"};
        AddLightFloor(s, 14.0f);
        GameObject* pillar = s.CreateGameObject("Pillar");
        pillar->AddComponent<MeshRenderer>()->mesh = Mesh::Cube(1.0f);
        pillar->transform->localScale = Vec3{0.6f, 2.5f, 0.6f};
        pillar->transform->localPosition = Vec3{0, 1.25f, 0};
        GameObject* lamp = s.CreateGameObject("Lamp");
        auto* l = lamp->AddComponent<Light>();
        l->type = Light::Type::Point;
        l->color = Color::FromBytes(255, 230, 200);
        l->intensity = 3.0f;
        l->range = 8.0f;
        l->shadowSoftness = 0.3f;
        lamp->transform->localPosition = Vec3{-2.0f, 1.5f, 0};
        GameObject* sun = rtSun(s, 50.0f, 0.0f, 0.2f);
        sun->GetComponent<Light>()->intensity = 0.15f;
        s.renderSettings.skybox = false;
        const int W = 160, H = 120;
        const Vec3 eye{0, 7, 6};
        const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
        const bool wasOn = ShadowsEnabled();
        ShadowsEnabled() = true;
        std::vector<std::uint8_t> on = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        SceneRenderer::RayTracing() = false;
        std::vector<std::uint8_t> maps = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
        const SceneRenderer::Stats st2 = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
        SceneRenderer::RayTracing() = true;
        ShadowsEnabled() = wasOn;
        const Vec3 behind{1.4f, 0, 0}, beside{0, 0, 1.6f};
        std::printf("  traced lights %u, local tiles %u (shadow maps: %u); behind the pillar %.1f traced, %.1f with tiles;"
                    " beside it %.1f and %.1f\n", st.rtLocalLights, st.localShadowTiles, st2.localShadowTiles,
                    Luma(on, rtScenePixel(vp, W, H, behind)), Luma(maps, rtScenePixel(vp, W, H, behind)),
                    Luma(on, rtScenePixel(vp, W, H, beside)), Luma(maps, rtScenePixel(vp, W, H, beside)));
        CHECK(st.rayTraced && st.rtLocalLights == 1 && st.localShadowTiles == 0 && st2.localShadowTiles == 6);
        CHECK(Luma(on, rtScenePixel(vp, W, H, behind)) < Luma(on, rtScenePixel(vp, W, H, beside)) - 25.0f);
        CHECK(std::fabs(Luma(on, rtScenePixel(vp, W, H, behind)) - Luma(maps, rtScenePixel(vp, W, H, behind))) < 20.0f);
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_local.png", rhitest::FlipRows(on.data(), W, H), W, H);
            rhitest::SaveUpright(std::string(shots) + "/okr_gl_rt_local_tiles.png", rhitest::FlipRows(maps.data(), W, H), W, H);
        }
    }

    TEST_STEP("ray tracing: large pictures for people to look at (only with OKAY_TEST_SHOTS)");
    if (shots) {
        // Three small showcases at 960 x 540, each with ray tracing on and off, saved as okr_rt_<name>_large_on/off.png.
        const int W = 960, H = 540;
        auto add = [](Scene& s, const char* n, const Mesh& m, Vec3 pos, Vec3 scl, Color c) {
            GameObject* g = s.CreateGameObject(n);
            auto* mr = g->AddComponent<MeshRenderer>();
            mr->mesh = m; mr->color = c;
            g->transform->localPosition = pos; g->transform->localScale = scl;
            return mr;
        };
        auto shoot = [&](Scene& s, const char* name, Vec3 eye, Vec3 at) {
            const Mat4 vp = Mat4::Perspective(50.0f, (float)W / H, 0.1f, 200.0f) * Mat4::LookAt(eye, at, Vec3{0, 1, 0});
            s.Start(); s.Update(0.0f);
            ApplySceneLight(s);
            const bool wasOn = ShadowsEnabled();
            ShadowsEnabled() = true;
            for (int on = 1; on >= 0; --on) {
                SceneRenderer::RayTracing() = on != 0;
                r->RenderScene(s, vp, eye, W, H, clear);   // settle (first-frame uploads)
                const auto t0 = std::chrono::steady_clock::now();
                std::vector<std::uint8_t> px = rhitest::Bytes(r->RenderScene(s, vp, eye, W, H, clear), W, H);
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                const SceneRenderer::Stats st = r->Scene3D() ? r->Scene3D()->LastStats() : SceneRenderer::Stats{};
                std::printf("  %s, ray tracing %s: %.0f ms (traced %s, %u objects, %llu triangles)\n", name, on ? "on" : "off", ms,
                            st.rayTraced ? "yes" : "no", st.rtInstances, (unsigned long long)st.rtTriangles);
                if (on) CHECK(st.rayTraced);
                rhitest::SaveUpright(std::string(shots) + "/okr_rt_" + name + "_large_" + (on ? "on" : "off") + ".png",
                                     rhitest::FlipRows(px.data(), W, H), W, H);
            }
            SceneRenderer::RayTracing() = true;
            ShadowsEnabled() = wasOn;
        };
        {   // soft shadows: posts, a ball and a box under a low sun with wide Soft Edges
            Scene s{"rt showcase shadows"};
            AddLightFloor(s, 40.0f);
            for (int i = 0; i < 4; ++i)
                add(s, "Post", Mesh::Cube(1.0f), Vec3{-4.5f + i * 3.0f, 2.0f + i * 0.5f, -2.0f}, Vec3{0.3f, 4.0f + i, 0.3f}, Color::FromBytes(200, 190, 170));
            add(s, "Ball", Mesh::Sphere(0.5f, 32, 24), Vec3{-1.5f, 1.6f, 1.5f}, Vec3{1.6f, 1.6f, 1.6f}, Color::FromBytes(90, 140, 220));
            add(s, "Box", Mesh::Cube(1.0f), Vec3{2.5f, 0.75f, 1.8f}, Vec3{1.5f, 1.5f, 1.5f}, Color::FromBytes(220, 120, 80));
            rtSun(s, 35.0f, 40.0f, 0.9f);
            shoot(s, "shadows", Vec3{0, 6, 11}, Vec3{0, 0.5f, 0});
        }
        {   // a mirror floor: a lit red banner hangs high ahead, above the top of the picture; the mirror shows it
            Scene s{"rt showcase mirror"};
            auto* fr = add(s, "Mirror", Mesh::Cube(1.0f), Vec3{0, -0.1f, 0}, Vec3{40, 0.2f, 40}, Color::FromBytes(225, 225, 230));
            fr->metallic = 1.0f; fr->specular = 1.0f; fr->shininess = 2000.0f;
            add(s, "Banner", Mesh::Cube(1.0f), Vec3{0, 8.5f, -8.0f}, Vec3{14, 4.0f, 0.5f}, Color::FromBytes(220, 40, 40));
            add(s, "Ball", Mesh::Sphere(0.5f, 32, 24), Vec3{-1.5f, 0.8f, -1.0f}, Vec3{1.6f, 1.6f, 1.6f}, Color::FromBytes(60, 200, 90));
            add(s, "Box", Mesh::Cube(1.0f), Vec3{1.8f, 0.6f, -2.5f}, Vec3{1.2f, 1.2f, 1.2f}, Color::FromBytes(70, 110, 230));
            rtSun(s, 40.0f, 180.0f, 0.3f);
            shoot(s, "mirror", Vec3{0, 2.2f, 7.0f}, Vec3{0, 0, -3.0f});
        }
        {   // ambient occlusion: a box against a wall in soft, mostly ambient light
            Scene s{"rt showcase occlusion"};
            AddLightFloor(s, 30.0f);
            add(s, "Wall", Mesh::Cube(1.0f), Vec3{0, 2.0f, -3.0f}, Vec3{12, 4.0f, 0.4f}, Color::FromBytes(220, 220, 220));
            add(s, "Box", Mesh::Cube(1.0f), Vec3{-1.5f, 0.6f, -2.2f}, Vec3{1.2f, 1.2f, 1.2f}, Color::FromBytes(220, 220, 220));
            add(s, "Step", Mesh::Cube(1.0f), Vec3{1.8f, 0.3f, -1.6f}, Vec3{2.0f, 0.6f, 2.4f}, Color::FromBytes(220, 220, 220));
            add(s, "Ball", Mesh::Sphere(0.5f, 32, 24), Vec3{0.3f, 0.5f, 0.2f}, Vec3{1, 1, 1}, Color::FromBytes(220, 220, 220));
            GameObject* sun = rtSun(s, 70.0f, 30.0f, 0.5f);
            sun->GetComponent<Light>()->intensity = 0.25f;
            shoot(s, "occlusion", Vec3{0, 3.5f, 6.5f}, Vec3{0, 0.8f, -1.5f});
        }
        {   // round 2: a mirror floor showing a checkered banner above the view, a smooth ball and a warm lamp
            Image check(8, 8);
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x)
                    check.SetPixel(x, y, ((x + y) & 1) ? Color::FromBytes(240, 200, 40) : Color::FromBytes(30, 60, 200));
            RegisterTexture("@okr_rt_check", check);
            Scene s{"rt showcase hits"};
            auto* fr = add(s, "Mirror", Mesh::Cube(1.0f), Vec3{0, -0.1f, 0}, Vec3{40, 0.2f, 40}, Color::FromBytes(225, 225, 230));
            fr->metallic = 1.0f; fr->specular = 1.0f; fr->shininess = 2000.0f;
            auto* banner = add(s, "Banner", Mesh::Cube(1.0f), Vec3{0, 8.5f, -8.0f}, Vec3{14, 4.0f, 0.5f}, Color::FromBytes(255, 255, 255));
            banner->texture = "@okr_rt_check";
            banner->tiling = Vec2{4.0f, 1.0f};
            add(s, "Ball", Mesh::Sphere(0.5f, 32, 24), Vec3{-1.5f, 0.8f, -1.0f}, Vec3{1.6f, 1.6f, 1.6f}, Color::FromBytes(230, 230, 230));
            GameObject* l = s.CreateGameObject("Lamp");
            auto* li = l->AddComponent<Light>();
            li->type = Light::Type::Point;
            li->color = Color::FromBytes(255, 150, 60);
            li->intensity = 4.0f;
            li->range = 6.0f;
            l->transform->localPosition = Vec3{1.5f, 1.2f, -2.0f};
            rtSun(s, 40.0f, 180.0f, 0.3f);
            shoot(s, "hits", Vec3{0, 2.2f, 7.0f}, Vec3{0, 0, -3.0f});
        }
        {   // round 2: a lamp among pillars, its shadows traced (on) or drawn into tiles (off)
            Scene s{"rt showcase local"};
            AddLightFloor(s, 30.0f);
            for (int i = 0; i < 6; ++i) {
                const float a = i * 1.0472f;
                add(s, "Pillar", Mesh::Cube(1.0f), Vec3{2.2f * std::cos(a), 1.0f, 2.2f * std::sin(a)}, Vec3{0.4f, 2.0f, 0.4f}, Color::FromBytes(210, 200, 190));
            }
            GameObject* l = s.CreateGameObject("Lamp");
            auto* li = l->AddComponent<Light>();
            li->type = Light::Type::Point;
            li->color = Color::FromBytes(255, 220, 170);
            li->intensity = 3.0f;
            li->range = 12.0f;
            li->shadowSoftness = 0.6f;
            l->transform->localPosition = Vec3{0, 1.2f, 0};
            GameObject* sun = rtSun(s, 60.0f, 30.0f, 0.3f);
            sun->GetComponent<Light>()->intensity = 0.1f;
            shoot(s, "local", Vec3{0, 9, 8}, Vec3{0, 0, 0});
        }
        {   // round 2: a block skinned on the GPU, posed away from its bind place: its traced shadow follows the pose
            Scene s{"rt showcase skinned"};
            AddLightFloor(s, 30.0f);
            GameObject* rig = s.CreateGameObject("Rig");
            GameObject* bone = s.CreateGameObject("Bone");
            bone->transform->SetParent(rig->transform);
            auto* mr = rig->AddComponent<MeshRenderer>();
            Mesh body = Mesh::Sphere(0.5f, 24, 16);
            for (Vec3& v : body.vertices) v = Vec3{v.x * 1.2f, v.y * 2.4f + 1.6f, v.z * 1.2f};
            mr->mesh = body;
            mr->color = Color::FromBytes(90, 160, 230);
            auto* sk = rig->AddComponent<SkinnedMesh>();
            sk->bind = body;
            sk->jointIdx.assign(body.vertices.size(), {0, 0, 0, 0});
            sk->jointWt.assign(body.vertices.size(), {1.0f, 0.0f, 0.0f, 0.0f});
            sk->joints = {bone->transform};
            sk->inverseBind = {Mat4::Identity()};
            rtSun(s, 45.0f, 30.0f, 0.5f);
            const bool gpuSkin = SkinnedMesh::GpuSkinning();
            SkinnedMesh::GpuSkinning() = r->SupportsGpuSkinning();
            s.Start();
            bone->transform->localPosition = Vec3{2.0f, 0, 0};
            bone->transform->localRotation = Quat::Euler(0, 0, 25.0f);
            s.Update(0.0f);
            sk->Skin();
            shoot(s, "skinned", Vec3{0, 6, 9}, Vec3{0.8f, 0.8f, 0});
            SkinnedMesh::GpuSkinning() = gpuSkin;
        }
    } else {
        std::printf("  (OKAY_TEST_SHOTS not set: not drawn)\n");
    }

    TEST_STEP("shut down");
    r.reset();
    TEST_MAIN_RESULT();
}
