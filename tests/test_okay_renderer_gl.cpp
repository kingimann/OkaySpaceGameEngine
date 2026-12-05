// OkayRenderer on a real API (docs/rendering/okay_renderer.md): bgfx's OpenGL backend under Xvfb with Mesa
// (tests/run_under_xvfb.sh). Real pixels, compared with the renderers we have:
//   * the box scene against the CPU software renderer (rhitest::CheckAgainstSoftware, the check the D3D11 / D3D12
//     renderer tests use), and against the old OpenGL renderer's frame of the same scene (the reference picture: the
//     current renderer's output) within a tolerance;
//   * the material: an unlit box shows its colour exactly; a red point light lights only what it reaches;
//   * the sun's shadow: the floor under a raised box is darker than open floor, and darker than with shadows off;
//   * a texture; a transparent object blends.
// Skips (77) without a display or when bgfx's OpenGL does not start here.
#include "test_framework.hpp"
#include "renderer_box_scene.hpp"
#include "gl_test_context.hpp"
#include "okay/Render/OkayRenderer/OkayRenderer.hpp"
#include "okay/Render/OkayRenderer/SceneRenderer.hpp"
#include "okay/Render/GLRenderer.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace okay;
using namespace okay::okr;

namespace {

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

} // namespace

int main() {
    RUN_SUITE("okay_renderer_gl");
    if (!std::getenv("DISPLAY")) { std::printf("SKIP: no $DISPLAY (run through tests/run_under_xvfb.sh)\n"); return 77; }
    Config cfg; cfg.backend = Backend::OpenGL; cfg.readEnvironment = false; cfg.allowSoftwareFallback = false;
    auto r = OkayRenderer::Create(cfg);
    std::printf("  %s\n", r->GetChoice().Summary().c_str());
    if (r->ActiveBackend() != Backend::OpenGL) { std::printf("SKIP: bgfx's OpenGL backend did not start here\n"); return 77; }
    const Caps& caps = r->GetDevice()->GetCaps();
    std::printf("  renderer %s, %s, depth %s, origin %s, max texture %u\n", caps.rendererName.c_str(), caps.adapter.c_str(),
                caps.homogeneousDepth ? "-1..1" : "0..1", caps.originBottomLeft ? "bottom-left" : "top-left", caps.maxTextureSize);
    const char* shots = std::getenv("OKAY_TEST_SHOTS");   // optional: save the pictures there

    TEST_STEP("the box scene: OkayRenderer (OpenGL) against the software renderer");
    rhitest::BoxScene b;
    const float clear[4] = {0, 0, 0, 0};
    std::vector<std::uint8_t> okr = rhitest::Bytes(r->RenderScene(b.s, b.vp, b.eye, b.W, b.H, clear), b.W, b.H);
    CHECK(r->GpuFrames() == 1 && !r->FellBack());
    rhitest::CheckAgainstSoftware(b, okr, "OkayRenderer OpenGL", shots, "okr_gl_box");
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
        const int rc = gltest::OpenContext("okr-reference", 64, 64, win);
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
        GameObject* floor = s.CreateGameObject("Floor");
        auto* fr = floor->AddComponent<MeshRenderer>();
        fr->mesh = Mesh::Cube(1.0f);
        fr->color = Color::FromBytes(220, 220, 220);
        floor->transform->localPosition = Vec3{0, -0.1f, 0};
        floor->transform->localScale = Vec3{12, 0.2f, 12};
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

    TEST_STEP("shut down");
    r.reset();
    TEST_MAIN_RESULT();
}
