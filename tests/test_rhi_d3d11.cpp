// The RHI's Direct3D 11 backend (engine/src/Render/RHI/D3D11Device.cpp) against its Software backend, on a real Direct3D 11
// device: WARP (Microsoft's software rasteriser, built into Windows), so it runs on the windows-tests workflow's runner, which has
// no graphics card. Windows only (registered for WIN32 builds in tests/CMakeLists.txt). The checks (tests/rhi_device_checks.hpp,
// shared with rhi_d3d12) are tests/test_rhi_gl.cpp's scenes with its tolerances:
//   * upload and read-back, byte for byte
//   * the RHI test scene (triangle, indexed cube with depth and culling, textured quad, blending) against Software
//   * instancing: one DrawInstanced / DrawIndexedInstanced equals n separate draws exactly; against Software
//   * particles (rhi::ParticlePass): one instanced draw per batch equals one draw per particle exactly; against Software,
//     which includes the depth test (the blue puff behind the wall stays hidden)
//   OKAY_SHOT_DIR=<folder>   save rhi_d3d11*.png there (to look at; never committed)
#include "test_framework.hpp"
#include "rhi_device_checks.hpp"

#if defined(_WIN32)
#include "d3d11_test_device.hpp"
#endif

#include <cstdio>
#include <cstdlib>
#include <memory>

using namespace okay;

int main() {
    RUN_SUITE("rhi_d3d11");
#if !defined(_WIN32)
    std::printf("SKIP: Direct3D 11 exists on Windows only\n");
    return 77;
#else
    d3d11test::WarpDevice warp;
    CHECK(static_cast<bool>(warp));
    if (!warp) TEST_MAIN_RESULT();
    auto dx = rhi::CreateD3D11Device(warp.dev);
    CHECK(dx != nullptr);
    if (!dx) TEST_MAIN_RESULT();
    std::printf("  device: %s, instancing %s\n", dx->GetCaps().deviceName.c_str(), dx->GetCaps().instancing ? "yes" : "no");
    CHECK(dx->GetBackend() == rhi::Backend::D3D11 && dx->GetCaps().maxTextureSize >= 1024 && dx->GetCaps().instancing);
    rhitest::RunDeviceChecks(*dx, "Direct3D 11", "rhi_d3d11", std::getenv("OKAY_SHOT_DIR"), nullptr);
    dx.reset();
    TEST_MAIN_RESULT();
#endif
}
