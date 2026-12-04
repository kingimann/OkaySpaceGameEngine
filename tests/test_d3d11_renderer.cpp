// The Direct3D 11 scene renderer (okay::D3D11Renderer, engine/src/Render/D3D11Renderer.cpp) on a real Direct3D 11 device: WARP
// (Microsoft's software rasteriser, built into Windows), shared with the test through D3D11Renderer::InitShared, the way the
// player and the editor share the Direct3D 11 painter's device. Windows only (registered for WIN32 builds in tests/CMakeLists.txt).
//   * a fixed scene through RenderToPixels against the software renderer (RenderMeshesSS): the same pixels covered, and the
//     unlit box's colour within a tolerance; the lit scene's mean difference is printed and loosely bounded
//   * RenderToTexture into a texture equals RenderToPixels, pixel for pixel (the no-read-back path draws the same frame)
//   * particles inside the frame (SetDrawParticles): depth-tested against the box (tests/frame_particle_scene.hpp, the checks the
//     OpenGL renderer passes in test_rhi_gl)
//   OKAY_SHOT_DIR=<folder>   save d3d11_renderer_*.png there (to look at; never committed)
#include "test_framework.hpp"
#include "rhi_test_scene.hpp"
#include "frame_particle_scene.hpp"
#include <Okay.hpp>
#include "okay/Render/SoftwareRenderer.hpp"

#if defined(_WIN32)
#include "okay/Render/D3D11Renderer.hpp"
#include "d3d11_test_device.hpp"
#endif

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

using namespace okay;

#if defined(_WIN32)
namespace {

std::vector<std::uint8_t> Bytes(const std::uint32_t* px, int w, int h) {
    std::vector<std::uint8_t> out((std::size_t)w * h * 4, 0);
    if (px) std::memcpy(out.data(), px, out.size());
    return out;
}

// The box scene: an unlit box (its colour is the material colour on every renderer) and a lit floor, on a clear background.
struct BoxScene {
    static constexpr int W = 128, H = 96;
    Scene s{"d3d11 renderer test"};
    Vec3 eye{2.5f, 2.0f, 4.0f};
    Mat4 vp;
    BoxScene() {
        GameObject* box = s.CreateGameObject("Box");
        auto* mr = box->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube(1.2f);
        mr->color = Color::FromBytes(200, 120, 40);
        mr->unlit = true;
        GameObject* floor = s.CreateGameObject("Floor");
        auto* fr = floor->AddComponent<MeshRenderer>();
        fr->mesh = Mesh::Cube(1.0f);
        fr->color = Color::FromBytes(80, 110, 160);
        floor->transform->localPosition = Vec3{0, -1.0f, 0};
        floor->transform->localScale = Vec3{5, 0.2f, 5};
        s.CreateGameObject("Sun")->AddComponent<Light>();
        vp = Mat4::Perspective(50.0f, (float)W / (float)H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.0f);
        ApplySceneLight(s);
    }
    /// The pixel (top-down rows) where world point p lands.
    std::size_t Pixel(Vec3 p) const {
        const Vec4 c = vp * Vec4{p, 1.0f};
        const int x = (int)((c.x / c.w * 0.5f + 0.5f) * W), y = (int)((0.5f - c.y / c.w * 0.5f) * H);
        return ((std::size_t)y * W + (std::size_t)x) * 4;
    }
};

} // namespace
#endif

int main() {
    RUN_SUITE("d3d11_renderer");
#if !defined(_WIN32)
    std::printf("SKIP: Direct3D 11 exists on Windows only\n");
    return 77;
#else
    d3d11test::WarpDevice warp;
    CHECK(static_cast<bool>(warp));
    if (!warp) TEST_MAIN_RESULT();
    const char* shots = std::getenv("OKAY_SHOT_DIR");
    SkyPassEnabled() = false; BloomEnabled() = false; SSAOEnabled() = false; FXAAEnabled() = false; ShadowsEnabled() = false;

    auto renderer = std::make_unique<D3D11Renderer>();
    CHECK(renderer->InitShared(warp.dev));
    CHECK(renderer->Available() && renderer->Shared());
    CHECK(renderer->DeviceForPresent() == warp.dev);
    if (!renderer->Available()) TEST_MAIN_RESULT();

    // ---- A fixed scene: Direct3D 11 against the software renderer ----
    {
        BoxScene b;
        const int W = b.W, H = b.H;
        const std::vector<std::uint8_t> dx = Bytes(renderer->RenderToPixels(b.s, b.vp, b.eye, W, H, 1, 0, 0, 0, 0), W, H);
        Raster r; std::vector<std::uint32_t> down;
        const std::vector<std::uint8_t> sw = Bytes(RenderMeshesSS(r, down, b.s, b.vp, b.eye, W, H, 1, nullptr), W, H);
        int coverDiff = 0, covered = 0;
        double sum = 0; int both = 0;
        for (std::size_t i = 0; i < dx.size(); i += 4) {
            const bool a = dx[i + 3] > 0, c = sw[i + 3] > 0;
            covered += a || c;
            coverDiff += a != c;
            if (a && c) { for (int k = 0; k < 3; ++k) sum += std::abs((int)dx[i + k] - (int)sw[i + k]); ++both; }
        }
        const double mean = both ? sum / (3.0 * both) : 255.0;
        std::printf("  covered %d pixels, %d covered by one renderer only; mean colour difference where both drew %.2f\n", covered, coverDiff, mean);
        CHECK(covered > W * H / 10);
        CHECK(coverDiff <= covered / 25);   // triangle edges only (4%)
        CHECK(mean < 24.0);                 // lighting models are not identical; this catches a broken frame, not shading detail
        // The unlit box's colour: its material colour on both (centre of the side facing the camera).
        const std::size_t at = b.Pixel(Vec3{0.0f, 0.0f, 0.6f});
        std::printf("  unlit box: Direct3D 11 %d %d %d, software %d %d %d, material 200 120 40\n", dx[at], dx[at + 1], dx[at + 2], sw[at], sw[at + 1], sw[at + 2]);
        for (int k = 0; k < 3; ++k) CHECK(std::abs((int)dx[at + k] - (int)sw[at + k]) <= 12);
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/d3d11_renderer.png", rhitest::FlipRows(dx.data(), W, H), W, H);
            rhitest::SaveUpright(std::string(shots) + "/d3d11_renderer_software.png", rhitest::FlipRows(sw.data(), W, H), W, H);
        }

        // ---- RenderToTexture (no read-back) equals RenderToPixels, pixel for pixel ----
        for (int samples : {1, 4}) {
            const std::vector<std::uint8_t> viaPixels = Bytes(renderer->RenderToPixels(b.s, b.vp, b.eye, W, H, samples, 0.1f, 0.1f, 0.15f, 1.0f), W, H);
            ID3D11Texture2D* tex = warp.MakeTarget(W, H);
            CHECK(tex != nullptr);
            std::vector<std::uint8_t> viaTexture;
            CHECK(tex && renderer->RenderToTexture(b.s, b.vp, b.eye, W, H, samples, 0.1f, 0.1f, 0.15f, 1.0f, tex));
            CHECK(tex && warp.Read(tex, viaTexture));
            const rhitest::Diff d = rhitest::Compare(viaTexture, viaPixels, 0);
            std::printf("  RenderToTexture vs RenderToPixels, %d sample(s): %d pixels differ (max %d)\n", samples, d.over, d.maxDiff);
            CHECK(d.over == 0);
            if (tex) tex->Release();
        }
        // A texture of the wrong size is refused (nothing drawn), not resized.
        ID3D11Texture2D* halfWide = warp.MakeTarget(W / 2, H);
        CHECK(halfWide && !renderer->RenderToTexture(b.s, b.vp, b.eye, W, H, 1, 0, 0, 0, 0, halfWide));
        if (halfWide) halfWide->Release();
    }

    // ---- Particles inside the frame (SetDrawParticles): depth-tested on the GPU (scene and checks: frame_particle_scene.hpp) ----
    rhitest::RunFrameParticles(*renderer, shots, "d3d11_renderer");

    renderer->Destroy();
    TEST_MAIN_RESULT();
#endif
}
