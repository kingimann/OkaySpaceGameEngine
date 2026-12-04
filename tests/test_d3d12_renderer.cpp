// The Direct3D 12 scene renderer (okay::D3D12Renderer, engine/src/Render/D3D12Renderer.cpp) on WARP (Microsoft's software
// rasteriser, built into Windows; IDXGIFactory4::EnumWarpAdapter, given to D3D12Renderer::Init). Windows only (registered for
// WIN32 builds in tests/CMakeLists.txt).
//   * a fixed scene through RenderToPixels against the software renderer (tests/renderer_box_scene.hpp, as d3d11_renderer)
//   * the synchronous read-back: frame after frame the same pixels, and exactly one wait per frame (for that frame's pixels);
//     no other wait (the frame ring never waits when the GPU keeps up: each frame was finished before the next began)
//   * the streaming read-back (SetReadbackStream): 10 frames, the same pixels as the synchronous frame every time, and at
//     most one wait for the frame just sent (the first frame); before this change every frame waited for the GPU to finish
//   * a size change in a stream reads synchronously once and gives the new size
//   * the hardware GPU timer (timestamp query heap): frames come back from the hardware, read without waiting
//   OKAY_SHOT_DIR=<folder>   save d3d12_renderer*.png there (to look at; never committed)
#include "test_framework.hpp"
#include "renderer_box_scene.hpp"

#if defined(_WIN32)
#include "okay/Render/D3D12Renderer.hpp"
#include "okay/Debug/GpuTimer.hpp"
#include "d3d12_test_device.hpp"
#endif

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

using namespace okay;

int main() {
    RUN_SUITE("d3d12_renderer");
#if !defined(_WIN32)
    std::printf("SKIP: Direct3D 12 exists on Windows only\n");
    return 77;
#else
    d3d12test::WarpDevice warp;   // for its WARP adapter; the renderer makes its own device on it
    CHECK(warp.adapter != nullptr);
    if (!warp.adapter) TEST_MAIN_RESULT();
    const char* shots = std::getenv("OKAY_SHOT_DIR");
    SkyPassEnabled() = false; BloomEnabled() = false; SSAOEnabled() = false; FXAAEnabled() = false; ShadowsEnabled() = false;

    auto renderer = std::make_unique<D3D12Renderer>();
    CHECK(renderer->Init(warp.adapter));
    CHECK(renderer->Available());
    if (!renderer->Available()) TEST_MAIN_RESULT();

    rhitest::BoxScene b;
    const int W = b.W, H = b.H;

    // ---- A fixed scene: Direct3D 12 against the software renderer ----
    const std::vector<std::uint8_t> first = rhitest::Bytes(renderer->RenderToPixels(b.s, b.vp, b.eye, W, H, 1, 0, 0, 0, 0), W, H);
    rhitest::CheckAgainstSoftware(b, first, "Direct3D 12", shots, "d3d12_renderer");

    // ---- Synchronous read-back: one wait per frame, for that frame ----
    {
        const int kFrames = 8;
        const std::uint64_t w0 = renderer->CpuWaits(), f0 = renderer->FullGpuWaits();
        int same = 0;
        for (int i = 0; i < kFrames; ++i) {
            const std::vector<std::uint8_t> px = rhitest::Bytes(renderer->RenderToPixels(b.s, b.vp, b.eye, W, H, 1, 0, 0, 0, 0), W, H);
            same += px == first;
        }
        const std::uint64_t waits = renderer->CpuWaits() - w0, full = renderer->FullGpuWaits() - f0;
        std::printf("  synchronous: %d frames, %d equal to the first, %llu waits (%llu for the frame just sent)\n", kFrames, same,
                    (unsigned long long)waits, (unsigned long long)full);
        CHECK(same == kFrames);
        CHECK(full <= (std::uint64_t)kFrames);   // at most the read-back's wait, once per frame
        CHECK(waits == full);                    // nothing else: no wait for a frame slot, an upload or a buffer
    }

    // ---- Streaming read-back: no wait for the frame just sent, except the first ----
    {
        const int kFrames = 10;
        renderer->SetReadbackStream(0);
        const std::uint64_t w0 = renderer->CpuWaits(), f0 = renderer->FullGpuWaits();
        int same = 0;
        for (int i = 0; i < kFrames; ++i) {
            const std::vector<std::uint8_t> px = rhitest::Bytes(renderer->RenderToPixels(b.s, b.vp, b.eye, W, H, 1, 0, 0, 0, 0), W, H);
            same += px == first;
        }
        const std::uint64_t waits = renderer->CpuWaits() - w0, full = renderer->FullGpuWaits() - f0;
        std::printf("  streaming: %d frames, %d equal to the synchronous frame, %llu waits in all, %llu for the frame just sent\n",
                    kFrames, same, (unsigned long long)waits, (unsigned long long)full);
        CHECK(same == kFrames);   // a still scene: whichever finished frame comes back, it is the same picture
        CHECK(full <= 1);         // the first frame of the stream only: no per-frame full wait
        CHECK(waits < (std::uint64_t)kFrames);

        // A new size: read synchronously once (the old frames are the wrong size), the right size back.
        const int W2 = 64, H2 = 48;
        const std::uint64_t f1 = renderer->FullGpuWaits();
        const std::uint32_t* px = renderer->RenderToPixels(b.s, b.vp, b.eye, W2, H2, 1, 0, 0, 0, 0);
        CHECK(px != nullptr);
        CHECK(renderer->FullGpuWaits() - f1 <= 1);   // synchronous (counted when the GPU had not finished yet)
        if (px) {
            int covered = 0;
            for (int i = 0; i < W2 * H2; ++i) covered += (px[i] >> 24) != 0;
            std::printf("  after a resize to %dx%d: %d pixels covered\n", W2, H2, covered);
            CHECK(covered > W2 * H2 / 10);
        }
        renderer->SetReadbackStream(-1);
    }

    // ---- The hardware GPU timer: timestamps from a query heap, read without waiting ----
    {
        GpuTimer* t = renderer->HardwareTimer();
        CHECK(t != nullptr && t->IsHardware());
        if (t) {
            SetActiveGpuTimer(t);
            for (int i = 0; i < 6; ++i) renderer->RenderToPixels(b.s, b.vp, b.eye, W, H, 1, 0, 0, 0, 0);   // synchronous: all finished
            GpuFrameTiming timing;
            int frames = 0; bool hardware = true, scopes = false; double total = 0;
            while (t->Poll(timing)) { ++frames; hardware = hardware && timing.fromHardware; scopes = scopes || !timing.scopes.empty(); total += timing.totalMs; }
            SetActiveGpuTimer(nullptr);
            std::printf("  GPU timer '%s': %d frames read, %.3f ms in all, scopes %s\n", t->Name(), frames, total, scopes ? "yes" : "no");
            CHECK(frames >= 1 && hardware && scopes && total >= 0.0);
        }
    }

    renderer->Destroy();
    TEST_MAIN_RESULT();
#endif
}
