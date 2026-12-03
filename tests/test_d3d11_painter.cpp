// The Direct3D 11 okay::platform::Painter (engine/src/Platform/D3D11Painter.cpp: TrianglePainter + D3D11Draw2D) on a real Direct3D 11
// device: WARP (Microsoft's software rasteriser, built into Windows; CreateD3D11PainterOffscreen), so it runs on the windows-tests
// workflow's runner, which has no graphics card. Windows only (registered for WIN32 builds in tests/CMakeLists.txt).
//   * kind, names, refusals (bad sizes, bad updates, a texture that is not a target)
//   * one frame of every primitive (fills with and without blending, outlines, lines, points, clip, scale, text, nearest and
//     linear textures, rotated and flipped copies, colour and alpha mods, a sub-rectangle update, indexed and textured
//     geometry, a render target drawn into and then drawn from) against the software painter (the reference,
//     OkayUI::soft::CreateBitmapPainter) within GPU rounding, plus exact spots
//   * the 3D frame shown with no read-back: D3D11Renderer on the painter's own device (InitShared) draws straight into a painter
//     texture (D3D11Texture + RenderToTexture); the painter's picture equals the read-back path's (RenderToPixels +
//     UpdateTexture) pixel for pixel
//   * a window: the painter on an own-backend window (a DXGI flip-model swap chain) draws the same frame; when this machine will
//     not give a window a swap chain the reason is printed as NOT TESTED
//   OKAY_SHOT_DIR=<folder>   writes d3d11_painter.ppm and d3d11_painter_soft.ppm there (to look at, never committed)
#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Platform/Platform.hpp"
#include "okay/Platform/Painter.hpp"
#include "okay/UI/UIRenderer.hpp"
#include "OkayUI_SoftPainter.hpp"
#include "painter_test_scene.hpp"

#if defined(_WIN32)
#include "okay/Render/D3D11Renderer.hpp"
#endif

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace okay::platform;
namespace ui2d = okay::ui2d;

#if defined(_WIN32)
namespace {
using namespace paintertest;

bool Near(const std::vector<std::uint8_t>& px, int x, int y, int r, int g, int b) {
    const std::uint8_t* q = &px[((std::size_t)y * W + x) * 4];
    return std::abs(q[0] - r) <= 1 && std::abs(q[1] - g) <= 1 && std::abs(q[2] - b) <= 1;
}

// The frame through `p` against the software painter: within GPU rounding, exact at a few spots.
void CheckAgainstSoftware(Painter& p, const char* what) {
    std::unique_ptr<Painter> ref = OkayUI::soft::CreateBitmapPainter(W, H);
    CHECK(ref != nullptr);
    if (!ref) return;
    Frame(p);
    Frame(*ref);
    std::vector<std::uint8_t> g, s; int gw = 0, gh = 0, sw = 0, sh = 0;
    CHECK(p.ReadPixels(g, gw, gh));
    CHECK(ref->ReadPixels(s, sw, sh));
    CHECK(gw == W && gh == H && sw == W && sh == H);
    if (gw != W || gh != H || sw != W || sh != H) return;
    const Diff df = Compare(g, s, 8);
    std::printf("  %s vs software: %d pixels differ by more than 8 (of %d), mean %.3f, max %d\n", what, df.bad, W * H, df.mean, df.maxd);
    CHECK(df.bad <= W * H / 200);   // 0.5 percent: edges of the rotated copy and linear sampling round differently
    CHECK(df.mean < 1.0);
    CHECK(Near(g, 250, 100, 30, 30, 45));       // the clear colour
    CHECK(Near(g, 20, 20, 240, 60, 20));        // opaque fill
    CHECK(Near(g, 116, 14, 10, 250, 10));       // a None fill keeps its colour
    CHECK(Near(g, 215, 25, 250, 220, 40) && !Near(g, 195, 25, 250, 220, 40));   // inside / outside the clip
    CHECK(Near(g, 9, 125, 255, 255, 255));      // the ramp's white top-left texel, nearest, scaled 8x
    CHECK(Near(g, 202, 166, 250, 150, 0) && Near(g, 246, 186, 0, 150, 250));   // the render target's two quarters
    for (int y : {50, 160})
        for (int x : {30, 150}) {
            const std::uint8_t* a = &g[((std::size_t)y * W + x) * 4];
            const std::uint8_t* b = &s[((std::size_t)y * W + x) * 4];
            CHECK(std::abs(a[0] - b[0]) <= 2 && std::abs(a[1] - b[1]) <= 2 && std::abs(a[2] - b[2]) <= 2);
        }
    if (const char* dir = std::getenv("OKAY_SHOT_DIR")) {
        WritePpm(std::string(dir) + "/d3d11_painter.ppm", g, W, H);
        WritePpm(std::string(dir) + "/d3d11_painter_soft.ppm", s, W, H);
    }
}

} // namespace
#endif

int main() {
    RUN_SUITE("d3d11_painter");
#if !defined(_WIN32)
    std::printf("SKIP: Direct3D 11 exists on Windows only\n");
    return 77;
#else
    std::string err;
    CHECK(CreateD3D11PainterOffscreen(0, 10, true, &err) == nullptr);
    std::unique_ptr<Painter> p = CreateD3D11PainterOffscreen(W, H, true, &err);
    CHECK(p != nullptr);
    if (!p) { std::printf("  CreateD3D11PainterOffscreen: %s\n", err.c_str()); TEST_MAIN_RESULT(); }
    CHECK(p->Kind() == PainterKind::Direct3D11);
    CHECK(std::string(p->Name()) == "direct3d11" && p->DriverName() == "direct3d11");
    CHECK(!p->IsAccelerated());   // WARP is a software device
    CHECK(p->D3D11Device() != nullptr && p->GLShareWindow() == nullptr);
    int ow = 0, oh = 0; p->OutputSize(&ow, &oh);
    CHECK(ow == W && oh == H);
    paintertest::CheckTextureRules(*p);
    {   // the Direct3D 11 texture behind a painter texture: there while it lives, gone after, never for the current target
        TextureDesc td; td.width = 5; td.height = 7;
        ui2d::Tex t = p->CreateTexture(td, nullptr);
        CHECK(p->D3D11Texture(t) != nullptr);
        p->DestroyTexture(t);
        CHECK(p->D3D11Texture(t) == nullptr);
        TextureDesc rt; rt.width = 4; rt.height = 4; rt.target = true;
        ui2d::Tex target = p->CreateTexture(rt, nullptr);
        CHECK(target && p->SetRenderTarget(target));
        CHECK(p->D3D11Texture(target) == nullptr);              // never while it is being drawn into
        CHECK(p->SetRenderTarget(nullptr));
        p->DestroyTexture(target);
    }

    // ---- the same frame on the Direct3D 11 painter and on the software painter ----
    CheckAgainstSoftware(*p, "direct3d11 (WARP, offscreen)");
    p->Present();

    // ---- the 3D frame with no read-back: the renderer on the painter's device draws into a painter texture ----
    {
        okay::SkyPassEnabled() = false; okay::BloomEnabled() = false;
        okay::D3D11Renderer renderer;
        CHECK(renderer.InitShared(p->D3D11Device()) && renderer.Shared());
        okay::Scene s("painter 3D");
        okay::GameObject* box = s.CreateGameObject("Box");
        auto* mr = box->AddComponent<okay::MeshRenderer>();
        mr->mesh = okay::Mesh::Cube(1.2f);
        mr->color = okay::Color::FromBytes(90, 200, 120);
        s.CreateGameObject("Sun")->AddComponent<okay::Light>();
        const int vw = 160, vh = 120;
        const okay::Vec3 eye{2, 1.5f, 3.5f};
        const okay::Mat4 vp = okay::Mat4::Perspective(50.0f, (float)vw / vh, 0.1f, 100.0f) * okay::Mat4::LookAt(eye, okay::Vec3{0, 0, 0}, okay::Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        okay::ApplySceneLight(s);
        auto show = [&](ui2d::Tex t, std::vector<std::uint8_t>& out) {
            p->SetBlendMode(BlendMode::None); p->SetDrawColor(10, 10, 10, 255); p->Clear();
            ui2d::Rect dst{20, 30, vw, vh}; p->Copy(t, nullptr, &dst);
            int rw = 0, rh = 0;
            CHECK(p->ReadPixels(out, rw, rh) && rw == W && rh == H);
        };
        TextureDesc td; td.width = vw; td.height = vh; td.streaming = true;
        // the read-back path: RenderToPixels, then UpdateTexture
        ui2d::Tex readTex = p->CreateTexture(td, nullptr);
        const std::uint32_t* px = renderer.RenderToPixels(s, vp, eye, vw, vh, 4, 0, 0, 0, 0);
        CHECK(px && readTex && p->UpdateTexture(readTex, nullptr, px, vw * 4));
        std::vector<std::uint8_t> viaReadback, direct;
        show(readTex, viaReadback);
        // the direct path: RenderToTexture into the painter's own texture (a target texture too, so the post chain can write it)
        for (bool target : {false, true}) {
            td.target = target;
            ui2d::Tex dirTex = p->CreateTexture(td, nullptr);
            const std::uint64_t changes = PainterTextureChanges();
            void* dst = dirTex ? p->D3D11Texture(dirTex) : nullptr;
            CHECK(dst != nullptr);
            CHECK(dst && renderer.RenderToTexture(s, vp, eye, vw, vh, 4, 0, 0, 0, 0, dst));
            p->D3D11TextureWritten(dirTex);
            CHECK(PainterTextureChanges() > changes);
            show(dirTex, direct);
            const Diff d = Compare(direct, viaReadback, 0);
            std::printf("  3D frame, direct (%s texture) vs read back: %d pixels differ (max %d)\n", target ? "target" : "plain", d.bad, d.maxd);
            CHECK(d.bad == 0);
            p->DestroyTexture(dirTex);
        }
        p->DestroyTexture(readTex);
        renderer.Destroy();
    }

    // ---- a window: the flip-model swap chain ----
    Backend* b = Get(BackendKind::Own);
    if (!b || !b->Init(InitFlags{true, false, false})) {
        std::printf("  NOT TESTED: the window path (no own platform backend here)\n");
    } else {
        WindowDesc d;
        d.title = "d3d11 painter test"; d.width = W; d.height = H; d.hidden = true; d.resizable = false; d.opengl = false;
        std::unique_ptr<Window> win = b->MakeWindow(d);
        std::unique_ptr<Painter> wp = win ? CreateD3D11Painter(*win, PainterDesc(), &err) : nullptr;
        if (!win) std::printf("  NOT TESTED: the window path (no window: %s)\n", b->LastError().c_str());
        else if (!wp) std::printf("  NOT TESTED: the window path (%s)\n", err.c_str());
        else {
            int ww = 0, wh = 0; win->GetDrawableSize(ww, wh);
            std::printf("  window painter: %s, %dx%d\n", wp->IsAccelerated() ? "hardware" : "software device", ww, wh);
            if (ww == W && wh == H) CheckAgainstSoftware(*wp, "direct3d11 (window swap chain)");
            else std::printf("  NOT TESTED: the window's drawable size is %dx%d, not %dx%d\n", ww, wh, W, H);
            wp->Present();
            wp->Present();   // the back buffer is bound again after a flip-model Present
            wp.reset();
        }
        win.reset();
        b->Shutdown();
    }

    p.reset();
    TEST_MAIN_RESULT();
#endif
}
