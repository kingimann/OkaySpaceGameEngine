#pragma once
// The checks a GPU device of the RHI must pass against the Software device, used by tests/test_rhi_d3d11.cpp (Direct3D 11 on
// WARP), with rhi_gl's tolerances (the scenes: tests/rhi_test_scene.hpp):
//   * upload and read-back, byte for byte
//   * the RHI test scene (triangle, indexed cube with depth and culling, textured quad, blending) against Software
//   * instancing: one DrawInstanced / DrawIndexedInstanced equals n separate draws exactly; against Software
//   * particles (rhi::ParticlePass): one instanced draw per batch equals one draw per particle exactly; against Software,
//     which includes the depth test (the blue puff behind the wall stays hidden)
//   * the post chain (rhi::PostChain, RunPostChecks): every effect alone and all together against Software
// Include after test_framework.hpp (the checks use CHECK).
#include "rhi_test_scene.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace rhitest {

inline void DiffLine(const char* what, const Diff& d, std::size_t pixels) {
    std::printf("  %s: max %d, mean %.3f, pixels over the limit %d of %zu\n", what, d.maxDiff, d.mean, d.over, pixels);
}

/// The post chain (rhi::PostChain) on `dev` against the Software device, one case per effect and all together
/// (PostCases, on PostInputs' frame). The two run the same OkayShader programs (GLSL / HLSL against the CPU program):
/// they may differ by sampling and storage rounding (8-bit and half-float targets), and a threshold (an occluder, an
/// edge) may tip the other way on a few pixels.
inline void RunPostChecks(rhi::Device& dev, const char* api, const char* prefix, const char* shots, void (*settle)(rhi::Device&)) {
    auto sw = rhi::CreateSoftwareDevice();
    const int W = 96, H = 64;
    std::vector<std::uint8_t> plain;   // every effect must change the picture (else the comparison proves nothing)
    for (const PostCase& pc : PostCases()) {
        std::vector<std::uint8_t> a, ref; std::string err;
        const bool ran = RunPost(dev, W, H, pc.hdr, pc.s, a, &err);
        if (!ran) std::printf("  %s post %s: %s\n", api, pc.name, err.c_str());
        CHECK(ran);
        if (std::string(pc.name) == "plain") plain = a;
        else if (!pc.hdr) CHECK(Compare(a, plain, 2).over > W * H / 100);
        CHECK(RunPost(*sw, W, H, pc.hdr, pc.s, ref, &err));
        const Diff d = ComparePremultiplied(a, ref, 4);   // as seen: colour x coverage (see ComparePremultiplied)
        DiffLine((std::string("post ") + pc.name + ": " + api + " vs Software, premultiplied (limit 4)").c_str(), d, (std::size_t)W * H);
        CHECK(d.mean < 1.0);
        CHECK(d.over <= W * H / 100);   // at most 1% of the pixels past 4 / 255
        if (shots) {
            const std::string P = std::string(shots) + "/" + prefix + "_post_" + pc.name;
            SaveUpright(P + ".png", a, W, H); SaveUpright(P + "_software_ref.png", ref, W, H);
        }
    }
    if (settle) settle(dev);
    CHECK(dev.LiveResources() == 0 && sw->LiveResources() == 0);
}

/// Run every check on `dev` (named `api` in the output, e.g. "Direct3D 12"; pictures `<prefix>*.png` go to `shots` when set).
/// `settle` (may be null) is called before each leak check: a device that keeps destroyed resources for frames in flight ends
/// its frames there (EndFrame) so LiveResources can reach 0.
inline void RunDeviceChecks(rhi::Device& dev, const char* api, const char* prefix, const char* shots, void (*settle)(rhi::Device&)) {
    auto sw = rhi::CreateSoftwareDevice();
    const std::string P = shots ? std::string(shots) + "/" + prefix : std::string();
    auto line = [&](const std::string& what, const Diff& d, std::size_t px) { DiffLine(what.c_str(), d, px); };

    // ---- Upload and read back ----
    CHECK(UploadReadsBack(dev, settle));

    // ---- The test scene on both devices ----
    {
        const int W = 128, H = 128;
        std::vector<std::uint8_t> a, s; std::string err;
        CHECK(DrawTestScene(dev, W, H, a, &err));
        if (!err.empty()) std::printf("  %s scene: %s\n", api, err.c_str());
        CHECK(DrawTestScene(*sw, W, H, s, &err));
        if (settle) settle(dev);
        CHECK(dev.LiveResources() == 0);
        const Diff d = Compare(a, s, 8);
        line(std::string("scene ") + api + " vs Software (limit 8)", d, (std::size_t)W * H);
        CHECK(d.mean < 1.0);
        CHECK(d.over <= W * H / 50);   // only triangle edges may differ (2%)
        if (shots) { SaveUpright(P + ".png", a, W, H); SaveUpright(P + "_software_ref.png", s, W, H); }
    }

    // ---- Instanced draws: one DrawInstanced against n separate draws and against Software ----
    {
        const int W = 96, H = 64, N = 9;
        for (int indexed = 0; indexed < 2; ++indexed) {
            std::vector<std::uint8_t> one, sep, ref; std::string err;
            const rhi::Stats s0 = dev.GetStats();
            CHECK(DrawInstancedScene(dev, W, H, N, true, indexed != 0, one, &err));
            if (!err.empty()) std::printf("  %s instanced: %s\n", api, err.c_str());
            const rhi::Stats s1 = dev.GetStats();
            CHECK(s1.instances - s0.instances == (std::uint64_t)N);
            CHECK(s1.draws - s0.draws == 1);
            CHECK(DrawInstancedScene(dev, W, H, N, false, indexed != 0, sep, &err));
            const Diff exact = Compare(one, sep, 0);
            line(std::string(indexed ? "indexed instanced" : "instanced") + " vs separate draws, " + api + " (exact)", exact, (std::size_t)W * H);
            CHECK(!one.empty() && exact.over == 0);
            CHECK(DrawInstancedScene(*sw, W, H, N, true, indexed != 0, ref, &err));
            const Diff d = Compare(one, ref, 2);
            line(std::string("instanced ") + api + " vs Software (limit 2)", d, (std::size_t)W * H);
            CHECK(d.over <= W * H / 50 && d.mean < 1.0);   // only quad edges may differ
            if (shots && !indexed) SaveUpright(P + "_instanced.png", one, W, H);
        }
        if (settle) settle(dev);
        CHECK(dev.LiveResources() == 0);
    }

    // ---- Particles (rhi::ParticlePass): the device against Software, instanced against one draw per particle ----
    {
        const ParticleScene sc;
        std::vector<std::uint8_t> one, each, ref; std::string err; std::size_t batches = 0;
        const rhi::Stats s0 = dev.GetStats();
        CHECK(DrawParticleScene(dev, sc, true, one, &err, &batches));
        if (!err.empty()) std::printf("  %s particles: %s\n", api, err.c_str());
        const rhi::Stats s1 = dev.GetStats();
        CHECK(s1.draws - s0.draws == 1 + batches);   // the wall, then one instanced draw per batch
        CHECK(s1.uploads - s0.uploads >= 1);
        CHECK(DrawParticleScene(dev, sc, false, each, &err));
        const Diff same = Compare(one, each, 0);
        line(std::string("particles: one instanced draw per batch vs one draw per particle, ") + api + " (exact)", same, (std::size_t)sc.W * sc.H);
        CHECK(!one.empty() && same.over == 0);
        CHECK(DrawParticleScene(*sw, sc, true, ref, &err));
        const Diff d = Compare(one, ref, 3);
        line(std::string("particles: ") + api + " vs Software (limit 3)", d, (std::size_t)sc.W * sc.H);
        CHECK(d.over <= sc.W * sc.H / 50 && d.mean < 1.0);   // quad edges and sampling may differ a little
        // The depth test: the blue puff sits behind the wall, so at its centre the picture is the wall's colour.
        if (one.size() == (std::size_t)sc.W * sc.H * 4) {
            float x = 0, y = 0;
            sc.Project(sc.puffs[2].pos, x, y);
            const std::uint8_t* p = &one[((std::size_t)(int)y * sc.W + (std::size_t)(int)x) * 4];
            std::printf("  hidden puff's centre: %d %d %d (wall %d %d %d)\n", p[0], p[1], p[2], sc.wall[0], sc.wall[1], sc.wall[2]);
            for (int k = 0; k < 3; ++k) CHECK(std::abs((int)p[k] - (int)sc.wall[k]) <= 1);
        }
        if (shots) SaveUpright(P + "_particles.png", one, sc.W, sc.H);
        if (settle) settle(dev);
        CHECK(dev.LiveResources() == 0 && sw->LiveResources() == 0);
    }

    RunPostChecks(dev, api, prefix, shots, settle);
}

} // namespace rhitest
