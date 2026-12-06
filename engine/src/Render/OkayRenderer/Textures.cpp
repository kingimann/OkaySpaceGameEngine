// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer textures: level sizes for okr::Device::CreateTextureLevels (Device.hpp, the texture block).
//
// Written from the texture layouts themselves: RGBA8 is 4 bytes a texel, RGBA16F four IEEE half floats; a complete mip
// chain halves each side (rounded down, at least 1) down to 1 x 1, as OpenGL and Direct3D define it. Our own code.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/Device.hpp"

namespace okay {
namespace okr {

std::uint32_t TextureLevelBytes(TextureFormat f, int w, int h) {
    if (w <= 0 || h <= 0 || w > 65535 || h > 65535) return 0;
    const std::uint64_t texels = (std::uint64_t)w * (std::uint64_t)h;
    std::uint64_t bytes = 0;
    switch (f) {
        case TextureFormat::RGBA8:   bytes = texels * 4u; break;
        case TextureFormat::RGBA16F: bytes = texels * 8u; break;
        default: return 0;   // depth formats are render targets only
    }
    return bytes > 0xffffffffull ? 0u : (std::uint32_t)bytes;
}

int FullMipCount(int w, int h) {
    if (w <= 0 || h <= 0) return 0;
    int n = 1;
    while (w > 1 || h > 1) { w = w > 1 ? w / 2 : 1; h = h > 1 ? h / 2 : 1; ++n; }
    return n;
}

} // namespace okr
} // namespace okay
