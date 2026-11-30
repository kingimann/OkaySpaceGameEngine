#pragma once
// The Metal backend's decisions that do not need Metal: how each RHI state maps to Metal's, the bytes a texture upload
// takes, where each draw's uniforms go in the per-frame upload buffer, and the key render pipeline states are cached
// under. Plain C++ (no Apple headers), so tests/test_rhi_metal_tables.cpp checks every one on Linux; MetalDevice.mm
// (written, not compiled: no Mac here) turns these enums into the MTL constants of the same names with a switch.
//
// Written from Apple's Metal documentation (MTLPixelFormat, MTLVertexFormat, MTLBlendFactor, MTLCompareFunction,
// MTLCullMode, MTLWinding, MTLLoadAction / MTLStoreAction, MTLSamplerMinMagFilter, MTLSamplerAddressMode, MTLIndexType,
// MTLRenderPipelineDescriptor (a pipeline state is made for given attachment pixel formats and sample count), "Metal
// feature set tables" (buffer offset alignment for setVertexBuffer:offset: of constant data: 256 bytes on macOS GPUs,
// 4 bytes on Apple GPUs; we use 256 everywhere so one rule fits both), and "Synchronizing CPU and GPU work" (frames in
// flight with a semaphore)). No code from MoltenVK or any other project.
#include "okay/Render/RHI/RHI.hpp"
#include "okay/Core/StringId.hpp"     // StringId::HashOf (the one FNV-1a)
#include "okay/Texture/Convert.hpp"   // tex::FloatToHalf / HalfToFloat (the one half-float conversion)

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <vector>

namespace okay {
namespace rhi {
namespace metal {

// ---- Mirrors of the Metal enums, by name ------------------------------------------------------------------------------
enum class PixelFormat : std::uint8_t { RGBA8Unorm, RGBA16Float, RGBA32Float, Depth32Float, BGRA8Unorm };
enum class VertexFormatM : std::uint8_t { Float, Float2, Float3, Float4, UChar4Normalized };
enum class BlendFactorM : std::uint8_t {
    Zero, One, SourceColor, OneMinusSourceColor, DestinationColor, OneMinusDestinationColor,
    SourceAlpha, OneMinusSourceAlpha, DestinationAlpha, OneMinusDestinationAlpha
};
enum class CompareM : std::uint8_t { Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always };
enum class CullM : std::uint8_t { None, Back, Front };
enum class LoadM : std::uint8_t { Load, Clear, DontCare };
enum class FilterM : std::uint8_t { Nearest, Linear };
enum class AddressM : std::uint8_t { ClampToEdge, Repeat };
enum class IndexM : std::uint8_t { UInt16, UInt32 };

/// The colour formats render into the texture formats of the same names; the swap chain's drawable is BGRA8Unorm
/// (CAMetalLayer's default pixelFormat), so a back-buffer pass uses that format instead.
inline PixelFormat ToPixelFormat(Format f) {
    switch (f) {
        case Format::RGBA8: return PixelFormat::RGBA8Unorm;
        case Format::RGBA16F: return PixelFormat::RGBA16Float;
        case Format::RGBA32F: return PixelFormat::RGBA32Float;
        case Format::Depth: return PixelFormat::Depth32Float;   // Apple GPUs have no 24-bit depth; the RHI lets the backend choose
    }
    return PixelFormat::RGBA8Unorm;
}
/// Bytes one pixel takes on the GPU (what replaceRegion:...bytesPerRow: is given).
inline int GpuBytesPerPixel(Format f) { return f == Format::RGBA16F ? 8 : f == Format::RGBA32F ? 16 : 4; }

inline VertexFormatM ToVertexFormat(VertexFormat f) {
    switch (f) {
        case VertexFormat::Float1: return VertexFormatM::Float;
        case VertexFormat::Float2: return VertexFormatM::Float2;
        case VertexFormat::Float3: return VertexFormatM::Float3;
        case VertexFormat::Float4: return VertexFormatM::Float4;
        case VertexFormat::UNorm8x4: return VertexFormatM::UChar4Normalized;
    }
    return VertexFormatM::Float3;
}
inline BlendFactorM ToBlendFactor(BlendFactor b) {
    switch (b) {
        case BlendFactor::Zero: return BlendFactorM::Zero;
        case BlendFactor::One: return BlendFactorM::One;
        case BlendFactor::SrcColor: return BlendFactorM::SourceColor;
        case BlendFactor::OneMinusSrcColor: return BlendFactorM::OneMinusSourceColor;
        case BlendFactor::DstColor: return BlendFactorM::DestinationColor;
        case BlendFactor::OneMinusDstColor: return BlendFactorM::OneMinusDestinationColor;
        case BlendFactor::SrcAlpha: return BlendFactorM::SourceAlpha;
        case BlendFactor::OneMinusSrcAlpha: return BlendFactorM::OneMinusSourceAlpha;
        case BlendFactor::DstAlpha: return BlendFactorM::DestinationAlpha;
        case BlendFactor::OneMinusDstAlpha: return BlendFactorM::OneMinusDestinationAlpha;
    }
    return BlendFactorM::One;
}
inline CompareM ToCompare(CompareOp c) { return (CompareM)(std::uint8_t)c; }   // same order, checked by the test
inline CullM ToCull(CullMode c) { return c == CullMode::Back ? CullM::Back : c == CullMode::Front ? CullM::Front : CullM::None; }
/// The RHI's front faces are counter-clockwise with window y up; rhiClip (kMslPrelude) flips y, which flips the winding,
/// so Metal is told front faces are CLOCKWISE (MTLWindingClockwise).
constexpr bool kFrontFaceClockwise = true;
inline LoadM ToLoad(LoadOp l) { return l == LoadOp::Clear ? LoadM::Clear : l == LoadOp::DontCare ? LoadM::DontCare : LoadM::Load; }
inline FilterM ToFilter(Filter f) { return f == Filter::Nearest ? FilterM::Nearest : FilterM::Linear; }
inline AddressM ToAddress(Wrap w) { return w == Wrap::Repeat ? AddressM::Repeat : AddressM::ClampToEdge; }
inline IndexM ToIndex(IndexType t) { return t == IndexType::U16 ? IndexM::UInt16 : IndexM::UInt32; }
inline std::uint32_t IndexBytes(IndexType t) { return t == IndexType::U16 ? 2u : 4u; }

/// MTLViewport from an RHI viewport. The RHI's (x, y) counts from texture row 0 (its window y goes up, and row 0 is at
/// NDC y = -1); Metal's originY counts rows from row 0 too (its top), and rhiClip's y flip puts NDC y = -1 there. So
/// the numbers carry over unchanged; depth 0..1.
struct ViewportM { double originX = 0, originY = 0, width = 0, height = 0, znear = 0, zfar = 1; };
inline ViewportM ToViewport(int x, int y, int w, int h) { ViewportM v; v.originX = x; v.originY = y; v.width = w; v.height = h; return v; }

// ---- The swap chain ---------------------------------------------------------------------------------------------------
// The RHI puts texture row 0 at NDC y = -1 (OpenGL's bottom) and rhiClip keeps that on Metal, where row 0 is the TOP of
// what a CAMetalLayer shows. Drawing straight into the drawable would show every RHI frame upside down. So a swap chain's
// BackBuffer() is an ordinary RGBA8 texture, and Present draws it into the drawable with this full-screen triangle,
// sampling v = 1 at the top of the screen (NDC y = +1 there in Metal), which turns the picture the right way up. It also
// lets ReadTexture read a back buffer (the drawable itself is framebufferOnly). One extra full-screen copy per frame.
// The text is checked by CheckMslText on Linux (tests/test_rhi_metal_tables.cpp); MetalDevice.mm compiles it.
constexpr const char* kPresentMsl =
    "struct POut { float4 pos [[position]]; float2 uv; };\n"
    "vertex POut presentVertex(uint vid [[vertex_id]]) {\n"
    "  float2 p = float2((float)((vid << 1) & 2), (float)(vid & 2));\n"   // (0,0) (2,0) (0,2): one triangle over the screen
    "  POut o; o.pos = float4(p * 2.0 - 1.0, 0.0, 1.0); o.uv = p; return o;\n"
    "}\n"
    "fragment float4 presentFragment(POut i [[stage_in]], texture2d<float> src [[texture(0)]], sampler s [[sampler(0)]]) {\n"
    "  return src.sample(s, i.uv);\n"
    "}\n";

// ---- Uniforms: a ring of upload buffers, one per frame in flight ------------------------------------------------------
constexpr int kFramesInFlight = 3;
constexpr std::uint32_t kUniformAlign = 256;

inline std::uint32_t AlignUp(std::uint32_t v, std::uint32_t a) { return (v + a - 1) / a * a; }

/// Where each SetUniforms block of a frame goes in that frame's upload buffer. Begin(frame) starts frame `frame`'s
/// buffer from 0; Place returns the offset (256-aligned) or UINT32_MAX when the buffer is full (the device then grows the
/// buffer for the next time and skips the draw, reporting it).
class UniformRing {
public:
    explicit UniformRing(std::uint32_t bytesPerFrame = 1u << 20) : cap_(AlignUp(bytesPerFrame, kUniformAlign)) {}
    std::uint32_t Capacity() const { return cap_; }
    void Begin(std::uint64_t frame) { slot_ = (int)(frame % (std::uint64_t)kFramesInFlight); used_ = 0; }
    int Slot() const { return slot_; }
    std::uint32_t Used() const { return used_; }
    std::uint32_t Place(std::uint32_t bytes) {
        const std::uint32_t at = AlignUp(used_, kUniformAlign);
        if (bytes > cap_ || at > cap_ - bytes) { wantCap_ = AlignUp(at + bytes, kUniformAlign) * 2; return UINT32_MAX; }
        used_ = at + bytes;
        return at;
    }
    /// A bigger size asked for by a Place that did not fit (0 = none); the device makes the new buffers between frames.
    std::uint32_t WantedCapacity() const { return wantCap_; }
    void Grow() { if (wantCap_ > cap_) cap_ = wantCap_; wantCap_ = 0; }
private:
    std::uint32_t cap_, used_ = 0, wantCap_ = 0;
    int slot_ = 0;
};

// ---- Pipeline states --------------------------------------------------------------------------------------------------
/// A Metal render pipeline state depends on the shader, the vertex layout, the blend state AND the attachments' pixel
/// formats; depth test / write and culling are separate objects (MTLDepthStencilState, encoder state). The RHI's
/// PipelineDesc does not know its pass, so the device keeps one MTLRenderPipelineState per (pipeline, colour format,
/// depth format), made on first use, under this key.
struct PipelineKey {
    std::uint32_t pipeline = 0;
    bool hasColor = true;
    PixelFormat color = PixelFormat::RGBA8Unorm;
    bool hasDepth = false;
    bool operator==(const PipelineKey& o) const { return pipeline == o.pipeline && hasColor == o.hasColor && color == o.color && hasDepth == o.hasDepth; }
};
/// The key's fields as bytes, hashed with the engine's one string hash (okay::StringId::HashOf, FNV-1a).
inline std::uint64_t HashKey(const PipelineKey& k) {
    char b[7] = {(char)(k.pipeline & 0xFF), (char)((k.pipeline >> 8) & 0xFF), (char)((k.pipeline >> 16) & 0xFF), (char)(k.pipeline >> 24),
                 (char)k.hasColor, (char)k.color, (char)k.hasDepth};
    return StringId::HashOf(std::string_view(b, sizeof b));
}
struct PipelineKeyHash { std::size_t operator()(const PipelineKey& k) const { return (std::size_t)HashKey(k); } };

/// A depth-stencil state is shared by every pipeline with the same depth settings: its cache key.
inline std::uint32_t DepthKey(const DepthState& d) { return (d.test ? 1u : 0u) | (d.write ? 2u : 0u) | ((std::uint32_t)d.compare << 2); }

// ---- Texture data ---------------------------------------------------------------------------------------------------
/// The bytes an UpdateTexture call uploads: the RHI's CPU data (RGBA8 bytes, or 4 floats a pixel for both float formats)
/// in the GPU format (RGBA16F as halves). Row 0 first in both; Metal's row 0 is its top row, the RHI's row 0 (see
/// ToViewport), so no flip.
inline std::vector<std::uint8_t> UploadBytes(Format f, const void* pixels, int w, int h) {
    const std::size_t n = (std::size_t)(w > 0 ? w : 0) * (std::size_t)(h > 0 ? h : 0);
    std::vector<std::uint8_t> out(n * (std::size_t)GpuBytesPerPixel(f));
    if (!pixels || out.empty()) return out;
    if (f == Format::RGBA16F) {
        const float* src = static_cast<const float*>(pixels);
        for (std::size_t i = 0; i < n * 4; ++i) { const std::uint16_t v = tex::FloatToHalf(src[i]); std::memcpy(&out[i * 2], &v, 2); }
    } else {
        std::memcpy(out.data(), pixels, out.size());
    }
    return out;
}
/// The other way for ReadTexture (RGBA16F halves back to floats; BGRA8 drawables back to RGBA).
inline std::vector<std::uint8_t> ReadbackBytes(PixelFormat gpu, const std::uint8_t* data, int w, int h) {
    const std::size_t n = (std::size_t)(w > 0 ? w : 0) * (std::size_t)(h > 0 ? h : 0);
    std::vector<std::uint8_t> out;
    if (gpu == PixelFormat::RGBA16Float) {
        out.resize(n * 16);
        for (std::size_t i = 0; i < n * 4; ++i) { std::uint16_t v; std::memcpy(&v, data + i * 2, 2); const float f = tex::HalfToFloat(v); std::memcpy(&out[i * 4], &f, 4); }
    } else if (gpu == PixelFormat::RGBA32Float) {
        out.assign(data, data + n * 16);
    } else {
        out.assign(data, data + n * 4);
        if (gpu == PixelFormat::BGRA8Unorm) for (std::size_t i = 0; i < n; ++i) { const std::uint8_t b = out[i * 4]; out[i * 4] = out[i * 4 + 2]; out[i * 4 + 2] = b; }
    }
    return out;
}

} // namespace metal
} // namespace rhi
} // namespace okay
