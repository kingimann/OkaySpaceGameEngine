#pragma once
// ---------------------------------------------------------------------------
// A finished picture (RGBA8 bytes in memory, top row first) drawn over a whole RHI render target: the software renderer's
// frame, a video frame, a splash. One texture (made again when the size changes) and one full-screen pass with the RHI's
// full-screen vertex stage (BloomPass.hpp) and a copy fragment stage for every backend (GLSL, HLSL, MSL, C++).
//
// The picture's top row goes to the top of the target as the backend shows it: the RHI keeps texture row 0 at NDC y = -1
// (OpenGL's bottom), so the copy reads v = 1 - uv.y. That is what an iOS window's PresentPixels uses on Metal
// (platform/ios), where nothing but the RHI can reach the screen.
//
// Written by us from the RHI's own rules (RHI.hpp). See docs/rendering/rhi.md.
// ---------------------------------------------------------------------------
#include "okay/Render/RHI/RHI.hpp"

#include <cstdint>

namespace okay {
namespace rhi {

/// The copy shader as a description (what Init makes; lets the text checks run anywhere).
ShaderDesc PixelBlitShaderDesc();

class PixelBlit {
public:
    PixelBlit() = default;
    ~PixelBlit() { Shutdown(); }
    PixelBlit(const PixelBlit&) = delete;
    PixelBlit& operator=(const PixelBlit&) = delete;

    bool Init(Device& dev);
    void Shutdown();
    bool Ready() const { return m_dev != nullptr; }
    /// Draw `rgba` (w x h, 4 bytes a pixel, top row first) over the whole of `target` (a render-target texture or a swap
    /// chain's BackBuffer()), stretched to its size with linear filtering. False on a bad size or a device error.
    bool Draw(TextureHandle target, const std::uint8_t* rgba, int w, int h);

private:
    Device* m_dev = nullptr;
    ShaderHandle m_shader;
    PipelineHandle m_pipe;
    BufferHandle m_quad;
    SamplerHandle m_linear;
    TextureHandle m_tex;
    int m_tw = 0, m_th = 0;
    CommandList m_list;
};

} // namespace rhi
} // namespace okay
