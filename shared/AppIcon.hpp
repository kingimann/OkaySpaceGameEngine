#pragma once
#include "okay/Core/ImageWrite.hpp"
#include "okay/Platform/Platform.hpp"
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace okay {

// The OkaySpace app logo, drawn procedurally so it needs no image file: a rounded navy tile, a sky-blue planet lit from the
// top-left with a darker rim, a thin white ring tilted up to the right, and four faint stars: the art of the Windows icon
// (launcher/okayspace.ico, editor/okayspace.ico), its sizes and colours measured from that file's 256 px picture. One drawing at
// any size (AppIconRgba): the window icon of the editor, the launcher and the OkayUI programs (SetAppIcon, 64 px), the phone
// app's home-screen icons (the iOS and Android sizes: AppIconPng, written by the .ipa and .apk packers), and the launch screen
// (AppLaunchRgba). The shapes are laid out on a 64-unit grid and scaled; each pixel is the average of 4 x 4 (3 x 3 above
// 128 px) samples, so edges stay smooth at 1024 px.
// Our own drawing; no artwork from anywhere else.

/// The icon as `n` x `n` RGBA8 pixels (bytes R, G, B, A). `opaque` (a phone's home screen: iOS wants no transparency and rounds
/// the corners itself) fills the whole square; otherwise the tile's corners are rounded and see-through (a window icon).
/// Empty for a size outside 1..4096.
inline std::vector<std::uint8_t> AppIconRgba(int n, bool opaque) {
    std::vector<std::uint8_t> out;
    if (n <= 0 || n > 4096) return out;
    out.assign((std::size_t)n * (std::size_t)n * 4u, 0);
    const float s = (float)n / 64.0f;   // grid units -> pixels
    const int ss = n <= 128 ? 4 : 3;    // samples per pixel each way
    const float stars[][2] = {{19.0f, 12.75f}, {46.0f, 15.25f}, {51.0f, 39.5f}, {14.0f, 44.75f}};
    const float radius = 13.0f;                                  // the tile's corners
    const float pcx = 28.6f, pcy = 33.3f, pr = 15.2f, rim = 0.45f;  // the planet and its darker rim
    const float hx = 24.0f, hy = 28.0f, hr = 20.0f;              // where the light is brightest, and how far it fades
    const float ringA = 24.6f, ringB = 8.2f, ringT = 0.55f;      // the ring: half-axes and thickness
    const float ringC = std::cos(-0.4992f), ringS = std::sin(-0.4992f);   // tilted 28.6 degrees up to the right
    for (int py = 0; py < n; ++py)
        for (int px = 0; px < n; ++px) {
            float acc[4] = {0, 0, 0, 0};
            for (int sy = 0; sy < ss; ++sy)
                for (int sx = 0; sx < ss; ++sx) {
                    const float x = (px + (sx + 0.5f) / ss) / s, y = (py + (sy + 0.5f) / ss) / s;   // the sample in grid units
                    if (!opaque) {   // the tile's rounded corners
                        const float qx = x < radius ? radius - x : (x > 64.0f - radius ? x - (64.0f - radius) : 0.0f);
                        const float qy = y < radius ? radius - y : (y > 64.0f - radius ? y - (64.0f - radius) : 0.0f);
                        if (qx > 0.0f && qy > 0.0f && std::sqrt(qx * qx + qy * qy) > radius) continue;
                    }
                    // The tile: navy, a little lighter towards the bottom.
                    const float t = y / 64.0f;
                    float c[3] = {20.0f + 9.0f * t, 28.0f + 13.0f * t, 48.0f + 21.0f * t};
                    auto over = [&](float r, float g, float b, float k) {
                        if (k <= 0.0f) return;
                        if (k > 1.0f) k = 1.0f;
                        c[0] += (r - c[0]) * k; c[1] += (g - c[1]) * k; c[2] += (b - c[2]) * k;
                    };
                    for (const auto& st : stars) {
                        const float dx = x - st[0], dy = y - st[1];
                        if (dx * dx + dy * dy <= 0.3f * 0.3f) over(232.0f, 233.0f, 235.0f, 1.0f);
                    }
                    // The planet: bright sky blue near the light, deeper blue away from it, a darker rim at its edge.
                    const float d = std::sqrt((x - pcx) * (x - pcx) + (y - pcy) * (y - pcy));
                    if (d < pr) {
                        float k = std::sqrt((x - hx) * (x - hx) + (y - hy) * (y - hy)) / hr;
                        k = std::pow(k > 1.0f ? 1.0f : k, 1.2f);
                        over(184.0f + (83.0f - 184.0f) * k, 237.0f + (187.0f - 237.0f) * k, 253.0f + (228.0f - 253.0f) * k, 1.0f);
                        if (d > pr - rim) over(57.0f, 117.0f, 147.0f, 1.0f);
                    }
                    // The ring, over everything: a thin white ellipse.
                    const float dx = x - pcx, dy = y - pcy;
                    const float u = dx * ringC + dy * ringS, v = -dx * ringS + dy * ringC;
                    const float e = std::sqrt((u / ringA) * (u / ringA) + (v / ringB) * (v / ringB));
                    // distance to the ellipse, roughly: the level-set difference over the gradient's length
                    const float gx = u / (ringA * ringA), gy = v / (ringB * ringB);
                    const float g = std::sqrt(gx * gx + gy * gy) / (e > 1e-4f ? e : 1e-4f);
                    if (std::fabs(e - 1.0f) / (g > 1e-4f ? g : 1e-4f) < ringT * 0.5f) over(219.0f, 231.0f, 254.0f, 1.0f);
                    acc[0] += c[0]; acc[1] += c[1]; acc[2] += c[2]; acc[3] += 1.0f;
                }
            const float cov = acc[3];
            if (cov <= 0.0f) continue;
            std::uint8_t* o = &out[((std::size_t)py * (std::size_t)n + (std::size_t)px) * 4u];
            for (int i = 0; i < 3; ++i) {
                const float v = acc[i] / cov + 0.5f;
                o[i] = (std::uint8_t)(v > 255.0f ? 255.0f : v);
            }
            o[3] = (std::uint8_t)(cov / (float)(ss * ss) * 255.0f + 0.5f);
        }
    return out;
}

/// The phone app's launch screen as `w` x `h` RGBA8 pixels: the app's page colour (23, 23, 26, OkayUI's default design) with
/// the icon (rounded) centred, a quarter of the shorter side, so start-up shows the colour and the mark of the app's first
/// frame. Empty for a size outside 1..8192.
inline std::vector<std::uint8_t> AppLaunchRgba(int w, int h) {
    std::vector<std::uint8_t> out;
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192) return out;
    out.resize((std::size_t)w * (std::size_t)h * 4u);
    for (std::size_t i = 0; i < out.size(); i += 4) { out[i] = 23; out[i + 1] = 23; out[i + 2] = 26; out[i + 3] = 255; }
    const int n = (w < h ? w : h) / 4;
    if (n < 8) return out;
    const std::vector<std::uint8_t> ic = AppIconRgba(n, false);
    const int ox = (w - n) / 2, oy = (h - n) / 2;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const std::uint8_t* s = &ic[((std::size_t)y * (std::size_t)n + (std::size_t)x) * 4u];
            std::uint8_t* d = &out[((std::size_t)(oy + y) * (std::size_t)w + (std::size_t)(ox + x)) * 4u];
            const float a = s[3] / 255.0f;
            for (int i = 0; i < 3; ++i) d[i] = (std::uint8_t)(d[i] + (s[i] - d[i]) * a + 0.5f);
        }
    return out;
}

/// The icon as PNG file bytes (the engine's PNG writer), for the phone packers (platform/ios/IosPackage.hpp,
/// platform/android/AndroidPackage.hpp). `opaque`: RGB with no alpha channel (iOS icons, the Play store icon); otherwise RGBA
/// with the rounded, see-through corners (Android launcher icons). Empty for a size outside 1..4096.
inline std::string AppIconPng(int n, bool opaque) {
    std::vector<std::uint8_t> px = AppIconRgba(n, opaque);
    if (px.empty()) return {};
    if (opaque) {   // drop the alpha bytes (all 255 here): a PNG with no alpha channel at all
        std::size_t o = 0;
        for (std::size_t i = 0; i < px.size(); i += 4) { px[o++] = px[i]; px[o++] = px[i + 1]; px[o++] = px[i + 2]; }
        px.resize(o);
    }
    const std::vector<std::uint8_t> png = ImageWrite::EncodePNG(n, n, opaque ? 3 : 4, px.data());
    return std::string(png.begin(), png.end());
}

/// The icon as the window icon of every OkaySpace program (64 px, rounded corners).
inline void SetAppIcon(okay::platform::Window& window) {
    const std::vector<std::uint8_t> px = AppIconRgba(64, false);
    window.SetIcon(px.data(), 64, 64);   // RGBA8 bytes (the platform layer's icon format)
}

} // namespace okay
