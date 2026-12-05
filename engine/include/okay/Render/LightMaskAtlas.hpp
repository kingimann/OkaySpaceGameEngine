#pragma once
// The light masks (okay::LightCookies, Lighting.hpp) as one picture for a GPU shader, the same for every GPU renderer
// (the OpenGL renderer and OkayRenderer).
#include "okay/Render/Lighting.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace okay {

/// The first `rows` masks as one RGBA8 picture: 64 x 64 per mask, one mask per row of the atlas (64 x 64*rows), rows
/// top-down, the mask's value in every channel, white where there is no mask.
inline std::vector<std::uint8_t> LightMaskAtlas(int rows) {
    std::vector<std::uint8_t> px((std::size_t)64 * 64 * (std::size_t)rows * 4, 255);
    const auto& st = LightCookies::Store();
    for (int r = 0; r < rows && r < (int)st.size(); ++r) {
        const LightCookie& ck = st[(std::size_t)r];
        if (ck.w <= 0 || ck.h <= 0) continue;
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) {
                float v = ck.At(x * ck.w / 64, y * ck.h / 64);
                v = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
                std::uint8_t* d = &px[(((std::size_t)r * 64 + y) * 64 + x) * 4];
                d[0] = d[1] = d[2] = d[3] = (std::uint8_t)(v * 255.0f + 0.5f);
            }
    }
    return px;
}

} // namespace okay
