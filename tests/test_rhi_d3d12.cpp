// The RHI's Direct3D 12 backend (engine/src/Render/RHI/D3D12Device.cpp) on a real Direct3D 12 device: WARP (Microsoft's software
// rasteriser, built into Windows; IDXGIFactory4::EnumWarpAdapter), so it runs on the windows-tests workflow's runner, which has no
// graphics card. Windows only (registered for WIN32 builds in tests/CMakeLists.txt).
//   * the shared device checks (tests/rhi_device_checks.hpp, as rhi_d3d11): upload and read-back, the RHI test scene,
//     instancing and particles against the Software device with rhi_gl's tolerances
//   * the PSO cache: two pipelines with the same description share one pipeline state object
//   * barriers: a texture drawn into, then sampled, then drawn into again and sampled again in one frame (render target ->
//     shader read -> render target), each picture right
//   * the frame ring: 10 frames recorded and sent with EndFrame (a dynamic vertex buffer rewritten each frame); the CPU waits
//     for a frame slot at most frames - ring size times, never for a read-back inside the loop; the last frame's picture right
//   * a dynamic buffer not rewritten for more frames than the ring holds still draws its contents (its ring copy is written
//     again the first time a later frame uses it)
//   OKAY_SHOT_DIR=<folder>   save rhi_d3d12*.png there (to look at; never committed)
#include "test_framework.hpp"
#include "rhi_device_checks.hpp"

#if defined(_WIN32)
#include "d3d12_test_device.hpp"
#endif

#include <cstdio>
#include <cstdlib>
#include <memory>

using namespace okay;

int main() {
    RUN_SUITE("rhi_d3d12");
#if !defined(_WIN32)
    std::printf("SKIP: Direct3D 12 exists on Windows only\n");
    return 77;
#else
    d3d12test::WarpDevice warp;
    CHECK(static_cast<bool>(warp));
    if (!warp) TEST_MAIN_RESULT();
    auto dx = rhi::CreateD3D12Device(warp.dev);
    CHECK(dx != nullptr);
    if (!dx) TEST_MAIN_RESULT();
    const rhi::Caps& caps = dx->GetCaps();
    std::printf("  device: %s, %s, frames in flight %d\n", caps.deviceName.c_str(), caps.version.c_str(), caps.framesInFlight);
    CHECK(caps.backend == rhi::Backend::D3D12 && caps.needsBarriers && caps.instancing && caps.framesInFlight == 3);
    const char* shots = std::getenv("OKAY_SHOT_DIR");

    rhitest::RunDeviceChecks(*dx, "Direct3D 12", "rhi_d3d12", shots, &rhitest::SettleFrames);

    // The pipeline cache, barriers, the frame ring and a long-lived dynamic buffer (shared with rhi_vulkan).
    rhitest::RunExplicitDeviceChecks(*dx, "rhi_d3d12", shots, &rhi::D3D12PipelineStates);

    dx.reset();
    TEST_MAIN_RESULT();
#endif
}
