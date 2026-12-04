#pragma once
// One frame of every 2D primitive the apps draw through an okay::platform::Painter, and the helpers to compare two painters' pictures:
// for the GPU painters' tests against the software painter (OkayUI::soft::CreateBitmapPainter). Used by tests/test_d3d11_painter.cpp
// (the frame and all helpers) and tests/test_gl_painter.cpp (the helpers; it keeps its own scene, whose exact spots it checks).
// Include after test_framework.hpp (Frame and CheckTextureRules use CHECK).
#include "okay/Platform/Painter.hpp"
#include "okay/UI/UIRenderer.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace paintertest {
using namespace okay::platform;
namespace ui2d = okay::ui2d;

constexpr int W = 256, H = 192;   // the frame's size

// A 6 x 6 texture: a blue-to-yellow ramp with a white top-left texel and a half-transparent bottom row.
inline std::vector<std::uint8_t> Ramp(int n) {
    std::vector<std::uint8_t> px((std::size_t)n * n * 4);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            std::uint8_t* p = &px[((std::size_t)y * n + x) * 4];
            p[0] = (std::uint8_t)(x * 255 / (n - 1)); p[1] = (std::uint8_t)(y * 255 / (n - 1)); p[2] = (std::uint8_t)(255 - x * 40);
            p[3] = y == n - 1 ? 128 : 255;
        }
    px[0] = px[1] = px[2] = 255;
    return px;
}

// One frame of everything the apps draw through a painter.
inline void Frame(Painter& p) {
    p.SetClipRect(nullptr);
    p.SetScale(1, 1);
    p.SetBlendMode(BlendMode::None);
    p.SetDrawColor(30, 30, 45, 255);
    p.Clear();
    ui2d::Rect r{8, 8, 60, 40};
    p.SetDrawColor(240, 60, 20, 255); p.FillRect(&r);
    p.SetBlendMode(BlendMode::Blend);
    p.SetDrawColor(20, 200, 240, 100);
    r = {40, 24, 60, 40}; p.FillRect(&r);
    p.SetBlendMode(BlendMode::None);
    p.SetDrawColor(10, 250, 10, 60);   // written as it is, alpha too
    r = {110, 8, 16, 16}; p.FillRect(&r);
    p.SetBlendMode(BlendMode::Blend);
    p.SetDrawColor(255, 255, 255, 255);
    ui2d::FRect fr{130.3f, 9.6f, 21.5f, 11.2f}; p.FillRectF(&fr);
    r = {160, 8, 30, 22}; p.DrawRect(&r);
    p.DrawLine(8, 60, 100, 90);
    p.DrawLine(8, 95, 120, 95);
    p.DrawLineF(130.5f, 40.2f, 180.7f, 70.9f);
    p.DrawPoint(250, 3); p.DrawPoint(2, 186);
    ui2d::Rect clip{200, 10, 30, 30}; p.SetClipRect(&clip);
    p.SetDrawColor(250, 220, 40, 255);
    r = {190, 0, 60, 60}; p.FillRect(&r);
    p.SetClipRect(nullptr);
    p.SetScale(2, 2);
    p.SetDrawColor(200, 90, 255, 220);
    r = {100, 25, 12, 6}; p.FillRect(&r);
    p.SetScale(1, 1);
    ui2d::DrawUIText(p, "D3D11 OK", 8, 104, 2.0f, ui2d::RGBA{255, 255, 200, 255});
    // textures
    const auto ramp = Ramp(6);
    TextureDesc td; td.width = 6; td.height = 6;
    ui2d::Tex t = p.CreateTexture(td, ramp.data());
    ui2d::Rect dst{8, 124, 48, 48}; p.Copy(t, nullptr, &dst);
    ui2d::Rect src{1, 1, 3, 3}; ui2d::FRect fdst{60, 124, 30, 30}; p.CopyF(t, &src, &fdst);
    dst = {96, 124, 36, 36}; p.CopyEx(t, nullptr, &dst, 0.0, nullptr, 2);
    dst = {138, 124, 36, 36}; p.CopyEx(t, nullptr, &dst, 90.0, nullptr, 1);
    p.SetTextureColorMod(t, 255, 128, 128); p.SetTextureAlphaMod(t, 180);
    dst = {180, 124, 30, 30}; p.Copy(t, nullptr, &dst);
    p.SetTextureColorMod(t, 255, 255, 255); p.SetTextureAlphaMod(t, 255);
    std::vector<std::uint8_t> up((std::size_t)2 * 12, 0);   // 2 x 2 pixels, pitch 12 bytes
    for (int y = 0; y < 2; ++y) for (int x = 0; x < 2; ++x) { std::uint8_t* q = &up[(std::size_t)y * 12 + (std::size_t)x * 4]; q[0] = 255; q[1] = 0; q[2] = 255; q[3] = 255; }
    ui2d::Rect ur{3, 2, 2, 2};
    CHECK(p.UpdateTexture(t, &ur, up.data(), 12));
    dst = {216, 124, 36, 36}; p.Copy(t, nullptr, &dst);
    TextureDesc ld = td; ld.scale = ScaleMode::Linear;
    ui2d::Tex tl = p.CreateTexture(ld, ramp.data());
    dst = {8, 176, 60, 14}; p.Copy(tl, nullptr, &dst);
    // geometry: coloured with indices, then textured
    const ui2d::RGBA a{255, 0, 0, 255}, b{0, 255, 0, 255}, c{0, 0, 255, 160};
    ui2d::Vertex v[4] = {{{80, 164}, a, {0, 0}}, {{130, 164}, b, {1, 0}}, {{130, 190}, c, {1, 1}}, {{80, 190}, a, {0, 1}}};
    const int idx[6] = {0, 1, 2, 0, 2, 3};
    p.Geometry(nullptr, v, 4, idx, 6);
    for (auto& q : v) { q.position.x += 56; q.color = ui2d::RGBA{255, 255, 255, 255}; }
    p.Geometry(t, v, 4, idx, 6);
    // a render target, drawn into and then drawn from
    TextureDesc rt; rt.width = 24; rt.height = 16; rt.target = true;
    ui2d::Tex target = p.CreateTexture(rt, nullptr);
    CHECK(target != nullptr);
    CHECK(p.SetRenderTarget(target));
    int ow = 0, oh = 0; p.OutputSize(&ow, &oh);
    CHECK(ow == 24 && oh == 16);
    p.SetBlendMode(BlendMode::None);
    p.SetDrawColor(0, 0, 0, 0); p.Clear();
    p.SetDrawColor(250, 150, 0, 255); r = {0, 0, 12, 8}; p.FillRect(&r);
    p.SetDrawColor(0, 150, 250, 255); r = {12, 8, 12, 8}; p.FillRect(&r);
    CHECK(p.SetRenderTarget(nullptr));
    p.OutputSize(&ow, &oh);
    CHECK(ow == W && oh == H);
    dst = {200, 164, 48, 24}; p.Copy(target, nullptr, &dst);
    p.DestroyTexture(t); p.DestroyTexture(tl); p.DestroyTexture(target);
}

struct Diff { int bad = 0; double mean = 0; int maxd = 0; };
inline Diff Compare(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b, int tol) {
    Diff d; double sum = 0;
    const std::size_t n = std::min(a.size(), b.size()) / 4;
    for (std::size_t i = 0; i < n; ++i) {
        int m = 0;
        for (int k = 0; k < 3; ++k) { const int e = std::abs((int)a[i * 4 + k] - (int)b[i * 4 + k]); sum += e; m = std::max(m, e); }
        d.maxd = std::max(d.maxd, m);
        if (m > tol) ++d.bad;
    }
    d.mean = n ? sum / (3.0 * (double)n) : 255.0;
    if (a.size() != b.size()) d.bad = 1 << 30;
    return d;
}
inline void WritePpm(const std::string& path, const std::vector<std::uint8_t>& px, int w, int h) {
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fprintf(f, "P6\n%d %d\n255\n", w, h);
        for (int i = 0; i < w * h; ++i) std::fwrite(&px[(std::size_t)i * 4], 1, 3, f);
        std::fclose(f);
    }
}
/// Texture rules every painter keeps: the size reads back, a plain texture is not a target, bad sizes and bad updates are refused.
inline void CheckTextureRules(Painter& p) {
    TextureDesc td; td.width = 5; td.height = 7;
    ui2d::Tex t = p.CreateTexture(td, nullptr);
    int tw = 0, th = 0; p.QueryTexture(t, &tw, &th);
    CHECK(t && tw == 5 && th == 7);
    CHECK(!p.SetRenderTarget(t));
    ui2d::Rect bad{3, 3, 4, 4};
    std::vector<std::uint8_t> px(64 * 4, 255);
    CHECK(!p.UpdateTexture(t, &bad, px.data(), 16));
    CHECK(!p.UpdateTexture(t, nullptr, px.data(), 4));   // pitch smaller than a row
    p.DestroyTexture(t);
    td.width = 0;
    CHECK(p.CreateTexture(td, nullptr) == nullptr);
}

} // namespace paintertest
