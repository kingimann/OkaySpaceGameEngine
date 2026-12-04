// The RHI's Direct3D 11 backend (engine/src/Render/RHI/D3D11Device.cpp) against its Software backend, on a real Direct3D 11
// device: WARP (Microsoft's software rasteriser, built into Windows), so it runs on the windows-tests workflow's runner, which has
// no graphics card. Windows only (registered for WIN32 builds in tests/CMakeLists.txt). The same scenes as tests/test_rhi_gl.cpp
// (tests/rhi_test_scene.hpp), with the same tolerances:
//   * upload and read-back, byte for byte
//   * the RHI test scene (triangle, indexed cube with depth and culling, textured quad, blending) against Software
//   * instancing: one DrawInstanced / DrawIndexedInstanced equals n separate draws exactly; against Software
//   * particles (rhi::ParticlePass): one instanced draw per batch equals one draw per particle exactly; against Software,
//     which includes the depth test (the blue puff behind the wall stays hidden)
//   OKAY_SHOT_DIR=<folder>   save rhi_d3d11*.png there (to look at; never committed)
#include "test_framework.hpp"
#include "rhi_test_scene.hpp"

#if defined(_WIN32)
#include "d3d11_test_device.hpp"
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

using namespace okay;

#if defined(_WIN32)
namespace {
void Line(const char* what, const rhitest::Diff& d, std::size_t pixels) {
    std::printf("  %s: max %d, mean %.3f, pixels over the limit %d of %zu\n", what, d.maxDiff, d.mean, d.over, pixels);
}
} // namespace
#endif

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
    auto sw = rhi::CreateSoftwareDevice();
    CHECK(dx != nullptr);
    if (!dx) TEST_MAIN_RESULT();
    const char* shots = std::getenv("OKAY_SHOT_DIR");
    std::printf("  device: %s, instancing %s\n", dx->GetCaps().deviceName.c_str(), dx->GetCaps().instancing ? "yes" : "no");
    CHECK(dx->GetBackend() == rhi::Backend::D3D11 && dx->GetCaps().maxTextureSize >= 1024 && dx->GetCaps().instancing);

    // ---- Upload and read back ----
    CHECK(rhitest::UploadReadsBack(*dx));

    // ---- The test scene on both backends ----
    {
        const int W = 128, H = 128;
        std::vector<std::uint8_t> a, s; std::string err;
        CHECK(rhitest::DrawTestScene(*dx, W, H, a, &err));
        if (!err.empty()) std::printf("  d3d11 scene: %s\n", err.c_str());
        CHECK(rhitest::DrawTestScene(*sw, W, H, s, &err));
        CHECK(dx->LiveResources() == 0);
        const rhitest::Diff d = rhitest::Compare(a, s, 8);
        Line("scene Direct3D 11 vs Software (limit 8)", d, (std::size_t)W * H);
        CHECK(d.mean < 1.0);
        CHECK(d.over <= W * H / 50);   // only triangle edges may differ (2%)
        if (shots) {
            rhitest::SaveUpright(std::string(shots) + "/rhi_d3d11.png", a, W, H);
            rhitest::SaveUpright(std::string(shots) + "/rhi_d3d11_software_ref.png", s, W, H);
        }
    }

    // ---- Instanced draws: one DrawInstanced against n separate draws and against Software ----
    {
        const int W = 96, H = 64, N = 9;
        for (int indexed = 0; indexed < 2; ++indexed) {
            std::vector<std::uint8_t> one, sep, ref; std::string err;
            const rhi::Stats s0 = dx->GetStats();
            CHECK(rhitest::DrawInstancedScene(*dx, W, H, N, true, indexed != 0, one, &err));
            if (!err.empty()) std::printf("  d3d11 instanced: %s\n", err.c_str());
            const rhi::Stats s1 = dx->GetStats();
            CHECK(s1.instances - s0.instances == (std::uint64_t)N);
            CHECK(s1.draws - s0.draws == 1);
            CHECK(rhitest::DrawInstancedScene(*dx, W, H, N, false, indexed != 0, sep, &err));
            const rhitest::Diff exact = rhitest::Compare(one, sep, 0);
            Line(indexed ? "indexed instanced vs separate draws, Direct3D 11 (exact)" : "instanced vs separate draws, Direct3D 11 (exact)", exact, (std::size_t)W * H);
            CHECK(!one.empty() && exact.over == 0);
            CHECK(rhitest::DrawInstancedScene(*sw, W, H, N, true, indexed != 0, ref, &err));
            const rhitest::Diff d = rhitest::Compare(one, ref, 2);
            Line("instanced Direct3D 11 vs Software (limit 2)", d, (std::size_t)W * H);
            CHECK(d.over <= W * H / 50 && d.mean < 1.0);   // only quad edges may differ
            if (shots && !indexed) rhitest::SaveUpright(std::string(shots) + "/rhi_d3d11_instanced.png", one, W, H);
        }
        CHECK(dx->LiveResources() == 0);
    }

    // ---- Particles (rhi::ParticlePass): Direct3D 11 against Software, instanced against one draw per particle ----
    {
        const rhitest::ParticleScene sc;
        std::vector<std::uint8_t> one, each, ref; std::string err; std::size_t batches = 0;
        const rhi::Stats s0 = dx->GetStats();
        CHECK(rhitest::DrawParticleScene(*dx, sc, true, one, &err, &batches));
        if (!err.empty()) std::printf("  d3d11 particles: %s\n", err.c_str());
        const rhi::Stats s1 = dx->GetStats();
        CHECK(s1.draws - s0.draws == 1 + batches);   // the wall, then one instanced draw per batch
        CHECK(s1.uploads - s0.uploads >= 1);
        CHECK(rhitest::DrawParticleScene(*dx, sc, false, each, &err));
        const rhitest::Diff same = rhitest::Compare(one, each, 0);
        Line("particles: one instanced draw per batch vs one draw per particle, Direct3D 11 (exact)", same, (std::size_t)sc.W * sc.H);
        CHECK(!one.empty() && same.over == 0);
        CHECK(rhitest::DrawParticleScene(*sw, sc, true, ref, &err));
        const rhitest::Diff d = rhitest::Compare(one, ref, 3);
        Line("particles: Direct3D 11 vs Software (limit 3)", d, (std::size_t)sc.W * sc.H);
        CHECK(d.over <= sc.W * sc.H / 50 && d.mean < 1.0);   // quad edges and sampling may differ a little
        // The depth test: the blue puff sits behind the wall, so at its centre the picture is the wall's colour.
        if (one.size() == (std::size_t)sc.W * sc.H * 4) {
            float x = 0, y = 0;
            sc.Project(sc.puffs[2].pos, x, y);
            const std::uint8_t* p = &one[((std::size_t)(int)y * sc.W + (std::size_t)(int)x) * 4];
            std::printf("  hidden puff's centre: %d %d %d (wall %d %d %d)\n", p[0], p[1], p[2], sc.wall[0], sc.wall[1], sc.wall[2]);
            for (int k = 0; k < 3; ++k) CHECK(std::abs((int)p[k] - (int)sc.wall[k]) <= 1);
        }
        if (shots) rhitest::SaveUpright(std::string(shots) + "/rhi_d3d11_particles.png", one, sc.W, sc.H);
        CHECK(dx->LiveResources() == 0 && sw->LiveResources() == 0);
    }

    dx.reset();
    TEST_MAIN_RESULT();
#endif
}
