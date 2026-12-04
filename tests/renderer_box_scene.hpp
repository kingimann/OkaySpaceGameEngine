#pragma once
// The fixed scene a GPU scene renderer is checked with against the software renderer (RenderMeshesSS), shared by
// tests/test_d3d11_renderer.cpp and tests/test_d3d12_renderer.cpp: an unlit box (its colour is the material colour on every
// renderer) on a lit floor, and the comparison (the same pixels covered, the unlit box's colour within a tolerance, the lit
// scene's mean difference loosely bounded). Include after test_framework.hpp (the checks use CHECK).
#include <Okay.hpp>
#include "okay/Render/SoftwareRenderer.hpp"
#include "rhi_test_scene.hpp"
#include "frame_particle_scene.hpp"   // FlipRows

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace rhitest {

/// A renderer's read-back (w*h RGBA8, rows top-down) as bytes; zeros when null.
inline std::vector<std::uint8_t> Bytes(const std::uint32_t* px, int w, int h) {
    std::vector<std::uint8_t> out((std::size_t)w * h * 4, 0);
    if (px) std::memcpy(out.data(), px, out.size());
    return out;
}

struct BoxScene {
    static constexpr int W = 128, H = 96;
    okay::Scene s{"renderer test"};
    okay::Vec3 eye{2.5f, 2.0f, 4.0f};
    okay::Mat4 vp;
    BoxScene() {
        using namespace okay;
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
    std::size_t Pixel(okay::Vec3 p) const {
        const okay::Vec4 c = vp * okay::Vec4{p, 1.0f};
        const int x = (int)((c.x / c.w * 0.5f + 0.5f) * W), y = (int)((0.5f - c.y / c.w * 0.5f) * H);
        return ((std::size_t)y * W + (std::size_t)x) * 4;
    }
};

/// `gpu` (the renderer's frame of `b`) against the software renderer's frame of the same scene. `api` names the renderer in
/// the output; with `shots`, both pictures are saved as <shots>/<prefix>.png and <prefix>_software.png.
inline void CheckAgainstSoftware(const BoxScene& b, const std::vector<std::uint8_t>& gpu, const char* api, const char* shots, const char* prefix) {
    using namespace okay;
    const int W = b.W, H = b.H;
    Raster r; std::vector<std::uint32_t> down;
    const std::vector<std::uint8_t> sw = Bytes(RenderMeshesSS(r, down, b.s, b.vp, b.eye, W, H, 1, nullptr), W, H);
    int coverDiff = 0, covered = 0;
    double sum = 0; int both = 0;
    for (std::size_t i = 0; i < gpu.size() && i < sw.size(); i += 4) {
        const bool a = gpu[i + 3] > 0, c = sw[i + 3] > 0;
        covered += a || c;
        coverDiff += a != c;
        if (a && c) { for (int k = 0; k < 3; ++k) sum += std::abs((int)gpu[i + k] - (int)sw[i + k]); ++both; }
    }
    const double mean = both ? sum / (3.0 * both) : 255.0;
    std::printf("  %s: covered %d pixels, %d covered by one renderer only; mean colour difference where both drew %.2f\n", api, covered, coverDiff, mean);
    CHECK(covered > W * H / 10);
    CHECK(coverDiff <= covered / 25);   // triangle edges only (4%)
    CHECK(mean < 24.0);                 // lighting models are not identical; this catches a broken frame, not shading detail
    // The unlit box's colour: its material colour on both (centre of the side facing the camera).
    const std::size_t at = b.Pixel(Vec3{0.0f, 0.0f, 0.6f});
    if (at + 2 < gpu.size()) {
        std::printf("  unlit box: %s %d %d %d, software %d %d %d, material 200 120 40\n", api, gpu[at], gpu[at + 1], gpu[at + 2], sw[at], sw[at + 1], sw[at + 2]);
        for (int k = 0; k < 3; ++k) CHECK(std::abs((int)gpu[at + k] - (int)sw[at + k]) <= 12);
    } else {
        CHECK(false);
    }
    if (shots) {
        SaveUpright(std::string(shots) + "/" + prefix + ".png", FlipRows(gpu.data(), W, H), W, H);
        SaveUpright(std::string(shots) + "/" + prefix + "_software.png", FlipRows(sw.data(), W, H), W, H);
    }
}

} // namespace rhitest
