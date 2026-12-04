#pragma once
// Particles drawn INSIDE a scene renderer's 3D frame (GLRenderer / D3D11Renderer::SetDrawParticles): one scene and one set of
// checks, shared by tests/test_rhi_gl.cpp (OpenGL under Xvfb) and tests/test_d3d11_renderer.cpp (Direct3D 11 on WARP, Windows).
// A grey box, a red puff between the camera and the box, a blue puff behind the box (the box's depth must hide all of it) and a
// green puff in the open. Include after test_framework.hpp (the checks use CHECK).
#include <Okay.hpp>
#include "rhi_test_scene.hpp"
#include "okay/Render/RHI/ParticlePass.hpp"
#include "okay/Debug/RenderStats.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace rhitest {

/// Rows top-down (a renderer's read-back) <-> bottom-up (the RHI's order).
inline std::vector<std::uint8_t> FlipRows(const std::uint8_t* px, int w, int h) {
    std::vector<std::uint8_t> out((std::size_t)w * h * 4);
    for (int y = 0; y < h; ++y) std::memcpy(&out[(std::size_t)y * w * 4], px + (std::size_t)(h - 1 - y) * w * 4, (std::size_t)w * 4);
    return out;
}

struct FrameParticleScene {
    static constexpr int W = 96, H = 64;
    okay::Scene s{"particles in the frame"};
    okay::Vec3 eye{0, 0, 6};
    okay::Mat4 vp;
    okay::Vec3 front{-0.3f, 0.3f, 1.6f}, behind{0.45f, -0.4f, -1.6f}, side{2.2f, 0.0f, 0.0f};

    FrameParticleScene() {
        using namespace okay;
        GameObject* cube = s.CreateGameObject("Box");
        auto* mr = cube->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube(1.4f);
        mr->color = Color::FromBytes(150, 150, 150);
        s.CreateGameObject("Sun")->AddComponent<Light>();
        auto addPuffs = [&](const char* name, Vec3 at, Color c) {
            GameObject* go = s.CreateGameObject(name);
            go->transform->localPosition = at;
            auto* ps = go->AddComponent<ParticleSystem>();
            ps->emissionRate = 0.0f; ps->burstCount = 5; ps->startLifetime = 100.0f;
            ps->startVelocity = Vec3{0, 0, 0}; ps->velocityRandom = 0.0f; ps->gravityModifier = 0.0f; ps->windInfluence = 0.0f;
            ps->fadeOverLife = false; ps->startSize = 0.5f; ps->startColor = c;
        };
        addPuffs("Front", front, Color(1.0f, 0.1f, 0.1f, 1.0f));    // between the camera and the box
        addPuffs("Behind", behind, Color(0.1f, 0.2f, 1.0f, 1.0f));  // hidden by the box
        addPuffs("Side", side, Color(0.1f, 1.0f, 0.2f, 1.0f));      // in the open
        vp = Mat4::Perspective(55.0f, (float)W / (float)H, 0.1f, 100.0f) * Mat4::LookAt(eye, Vec3{0, 0, 0}, Vec3{0, 1, 0});
        s.Start(); s.Update(0.01f);
        ApplySceneLight(s);
        SkyPassEnabled() = false; BloomEnabled() = false;
    }

    /// Channel `k` of `img` (rows bottom-up, the RHI's order) where world point `p` lands.
    int At(const std::vector<std::uint8_t>& img, okay::Vec3 p, int k) const {
        const okay::Vec4 c = vp * okay::Vec4{p, 1.0f};
        const int x = (int)((c.x / c.w * 0.5f + 0.5f) * W), y = (int)((c.y / c.w * 0.5f + 0.5f) * H);
        return (int)img[((std::size_t)y * W + x) * 4 + k];
    }

    /// The frame without (`base`) and with (`with`) the renderer's particles, rows bottom-up: the front puff covers the box, the side
    /// puff is drawn, the hidden one changes no pixel, a sensible number of pixels changed.
    void Check(const std::vector<std::uint8_t>& base, const std::vector<std::uint8_t>& with) const {
        CHECK(base.size() == (std::size_t)W * H * 4 && with.size() == base.size());
        if (base.size() != (std::size_t)W * H * 4 || with.size() != base.size()) return;
        CHECK(At(with, front, 0) > At(base, front, 0) + 60);   // the front puff covers the box
        CHECK(At(with, side, 1) > At(base, side, 1) + 60);     // the side puff is drawn
        for (int k = 0; k < 4; ++k) CHECK(At(with, behind, k) == At(base, behind, k));   // hidden: the box's real depth
        int changed = 0;
        for (std::size_t i = 0; i < base.size(); i += 4)
            if (base[i] != with[i] || base[i + 1] != with[i + 1] || base[i + 2] != with[i + 2]) ++changed;
        std::printf("  renderer particles changed %d pixels\n", changed);
        CHECK(changed > 30 && changed < W * H / 3);
        // The hidden (blue) puff: no pixel turned blue-ish anywhere (the box's depth hid all of it).
        int blue = 0;
        for (std::size_t i = 0; i < with.size(); i += 4)
            if ((base[i] != with[i] || base[i + 1] != with[i + 1] || base[i + 2] != with[i + 2]) && with[i + 2] > with[i] + 40 && with[i + 2] > with[i + 1] + 40) ++blue;
        CHECK(blue == 0);
    }
    /// The render statistics of the frame with particles: the particles' upload is counted.
    static void CheckStats() {
        const okay::GpuFrameStats st = okay::RenderStatsCollector::Global().Last();
        std::printf("  renderer frame with particles: %llu draws, %llu uploads (%llu bytes)\n", (unsigned long long)st.drawCalls,
                    (unsigned long long)st.bufferUploads, (unsigned long long)st.uploadBytes);
        CHECK(st.bufferUploads >= 1 && st.uploadBytes >= 15 * sizeof(okay::rhi::ParticleInstance));
    }
};

/// Draw the scene without and with `renderer`'s particles (GLRenderer or D3D11Renderer: SetDrawParticles, RenderToPixels,
/// LastParticleCount / LastParticleDraws), check both frames, and save them as <shots>/<name>_particles.png and
/// <name>_no_particles.png when `shots` is set.
template <class Renderer>
inline void RunFrameParticles(Renderer& renderer, const char* shots, const char* name) {
    FrameParticleScene ps;
    const int W = ps.W, H = ps.H;
    auto frame = [&](bool particles, std::vector<std::uint8_t>& out) {
        renderer.SetDrawParticles(particles);
        const std::uint32_t* px = renderer.RenderToPixels(ps.s, ps.vp, ps.eye, W, H, 1, 0.1f, 0.12f, 0.2f, 1.0f);
        CHECK(px != nullptr);
        out = px ? FlipRows(reinterpret_cast<const std::uint8_t*>(px), W, H) : std::vector<std::uint8_t>((std::size_t)W * H * 4, 0);
    };
    std::vector<std::uint8_t> base, with;
    frame(false, base);
    CHECK(renderer.LastParticleCount() == 0);
    frame(true, with);
    std::printf("  %s: particles drawn %zu in %zu draws\n", name, renderer.LastParticleCount(), renderer.LastParticleDraws());
    CHECK(renderer.LastParticleCount() == 15 && renderer.LastParticleDraws() == 3);
    FrameParticleScene::CheckStats();
    ps.Check(base, with);
    if (shots) {
        SaveUpright(std::string(shots) + "/" + name + "_particles.png", with, W, H);
        SaveUpright(std::string(shots) + "/" + name + "_no_particles.png", base, W, H);
    }
    renderer.SetDrawParticles(false);
}

} // namespace rhitest
