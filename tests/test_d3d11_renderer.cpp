// The Direct3D 11 scene renderer (okay::D3D11Renderer, engine/src/Render/D3D11Renderer.cpp) on a real Direct3D 11 device: WARP
// (Microsoft's software rasteriser, built into Windows), shared with the test through D3D11Renderer::InitShared, the way the
// player and the editor share the Direct3D 11 painter's device. Windows only (registered for WIN32 builds in tests/CMakeLists.txt).
//   * a fixed scene through RenderToPixels against the software renderer (RenderMeshesSS): the same pixels covered, and the
//     unlit box's colour within a tolerance; the lit scene's mean difference is printed and loosely bounded
//   * RenderToTexture into a texture equals RenderToPixels, pixel for pixel (the no-read-back path draws the same frame)
//   * particles inside the frame (SetDrawParticles): depth-tested against the box (tests/frame_particle_scene.hpp, the checks the
//     OpenGL renderer passes in test_rhi_gl)
//   * the scene post chain (rhi::PostChain on the renderer's own device, round 4): every effect on, the frame changes, grading
//     with saturation 0 makes every covered pixel grey, and RenderToTexture equals RenderToPixels with the chain on too
//   OKAY_SHOT_DIR=<folder>   save d3d11_renderer_*.png there (to look at; never committed)
#include "test_framework.hpp"
#include "renderer_box_scene.hpp"   // the box scene and the comparison with the software renderer (shared with d3d12_renderer)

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
using rhitest::BoxScene;
using rhitest::Bytes;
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
        rhitest::CheckAgainstSoftware(b, dx, "Direct3D 11", shots, "d3d11_renderer");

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

    // ---- The scene post chain on the RHI (rhi::PostChain over the renderer's resolve, depth image and output) ----
    {
        BoxScene b;
        const int W = b.W, H = b.H;
        const std::vector<std::uint8_t> plain = Bytes(renderer->RenderToPixels(b.s, b.vp, b.eye, W, H, 1, 0.1f, 0.1f, 0.15f, 1.0f), W, H);
        auto& ps = b.s.renderSettings.post;
        ps.exposure = 1.5f; ps.grading = true; ps.saturation = 0.0f;   // grey: every covered pixel R = G = B
        ps.bloom = true; ps.bloomThreshold = 0.5f; ps.fxaa = true; ps.ssao = true; ps.dof = true; ps.dofFocus = 4.0f; ps.dofRange = 1.0f;
        const std::vector<std::uint8_t> post = Bytes(renderer->RenderToPixels(b.s, b.vp, b.eye, W, H, 1, 0.1f, 0.1f, 0.15f, 1.0f), W, H);
        const rhitest::Diff changed = rhitest::Compare(post, plain, 8);
        std::printf("  post chain changed %d pixels of %d\n", changed.over, W * H);
        CHECK(changed.over > W * H / 10);
        int coloured = 0, covered = 0;
        for (std::size_t i = 0; i + 3 < post.size(); i += 4) {
            if (post[i + 3] < 128) continue;
            ++covered;
            if (std::abs((int)post[i] - (int)post[i + 1]) > 2 || std::abs((int)post[i + 1] - (int)post[i + 2]) > 2) ++coloured;
        }
        std::printf("  saturation 0: %d of %d covered pixels not grey\n", coloured, covered);
        CHECK(covered > W * H / 4 && coloured == 0);
        ID3D11Texture2D* tex = warp.MakeTarget(W, H);
        std::vector<std::uint8_t> viaTexture;
        CHECK(tex && renderer->RenderToTexture(b.s, b.vp, b.eye, W, H, 1, 0.1f, 0.1f, 0.15f, 1.0f, tex));
        CHECK(tex && warp.Read(tex, viaTexture));
        const rhitest::Diff same = rhitest::Compare(viaTexture, post, 0);
        std::printf("  post chain: RenderToTexture vs RenderToPixels: %d pixels differ (max %d)\n", same.over, same.maxDiff);
        CHECK(same.over == 0);
        if (tex) tex->Release();
        if (shots) rhitest::SaveUpright(std::string(shots) + "/d3d11_renderer_post.png", rhitest::FlipRows(post.data(), W, H), W, H);
    }

    // ---- Particles inside the frame (SetDrawParticles): depth-tested on the GPU (scene and checks: frame_particle_scene.hpp) ----
    rhitest::RunFrameParticles(*renderer, shots, "d3d11_renderer");

    renderer->Destroy();
    TEST_MAIN_RESULT();
#endif
}
