#pragma once
// What the RHI's two Direct3D backends (D3D11Device.cpp, D3D12Device.cpp) share: the HLSL compile step, the DXGI formats
// of the RHI's texture and vertex formats, the blend and compare mappings, and the CPU <-> GPU pixel conversions. One copy
// for both (rule 19c). Windows only; internal to engine/src/Render/RHI.
//
// Direct3D 12 repeats Direct3D 11's numbering for blend factors (D3D12_BLEND_ZERO = D3D11_BLEND_ZERO = 1, ...) and compare
// functions (D3D12_COMPARISON_FUNC_NEVER = D3D11_COMPARISON_NEVER = 1, ...), as Microsoft's documentation of both lists
// them, so the Direct3D 12 backend casts the Direct3D 11 values below. Written by us from that documentation.
#if defined(_WIN32)

#include "okay/Render/RHI/RHI.hpp"
#include "okay/Texture/Convert.hpp"   // FloatToHalf / HalfToFloat (RGBA16F upload and read-back)

#include <d3d11.h>
#if !defined(OKAY_XBOX_UWP)
#include <d3dcompiler.h>
#endif

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace okay {
namespace rhi {
namespace d3d {

/// The DXGI format of a texture. A depth texture that is also sampled is typeless (R24G8) so it can have both a depth
/// view and a shader view.
inline DXGI_FORMAT TexFormat(Format f, bool sampledDepth) {
    switch (f) {
        case Format::RGBA8: return DXGI_FORMAT_R8G8B8A8_UNORM;
        case Format::RGBA16F: return DXGI_FORMAT_R16G16B16A16_FLOAT;
        case Format::RGBA32F: return DXGI_FORMAT_R32G32B32A32_FLOAT;
        case Format::Depth: return sampledDepth ? DXGI_FORMAT_R24G8_TYPELESS : DXGI_FORMAT_D24_UNORM_S8_UINT;
    }
    return DXGI_FORMAT_R8G8B8A8_UNORM;
}
/// The format a render target, depth or shader view reads a texture of format `f` with.
inline DXGI_FORMAT ViewFormat(Format f) { return f == Format::Depth ? DXGI_FORMAT_D24_UNORM_S8_UINT : TexFormat(f, false); }
inline int GpuBytesPerPixel(Format f) { return f == Format::RGBA8 || f == Format::Depth ? 4 : (f == Format::RGBA16F ? 8 : 16); }

inline D3D11_BLEND BlendD3D(BlendFactor f, bool alpha) {
    // The alpha factors may not name a colour (Direct3D refuses *_COLOR there); for the alpha
    // channel OpenGL's SRC_COLOR reads the source alpha anyway, so the alpha twin is the same maths.
    switch (f) {
        case BlendFactor::Zero: return D3D11_BLEND_ZERO;
        case BlendFactor::One: return D3D11_BLEND_ONE;
        case BlendFactor::SrcColor: return alpha ? D3D11_BLEND_SRC_ALPHA : D3D11_BLEND_SRC_COLOR;
        case BlendFactor::OneMinusSrcColor: return alpha ? D3D11_BLEND_INV_SRC_ALPHA : D3D11_BLEND_INV_SRC_COLOR;
        case BlendFactor::DstColor: return alpha ? D3D11_BLEND_DEST_ALPHA : D3D11_BLEND_DEST_COLOR;
        case BlendFactor::OneMinusDstColor: return alpha ? D3D11_BLEND_INV_DEST_ALPHA : D3D11_BLEND_INV_DEST_COLOR;
        case BlendFactor::SrcAlpha: return D3D11_BLEND_SRC_ALPHA;
        case BlendFactor::OneMinusSrcAlpha: return D3D11_BLEND_INV_SRC_ALPHA;
        case BlendFactor::DstAlpha: return D3D11_BLEND_DEST_ALPHA;
        case BlendFactor::OneMinusDstAlpha: return D3D11_BLEND_INV_DEST_ALPHA;
    }
    return D3D11_BLEND_ONE;
}

inline D3D11_COMPARISON_FUNC CompareD3D(CompareOp c) {
    switch (c) {
        case CompareOp::Never: return D3D11_COMPARISON_NEVER;
        case CompareOp::Less: return D3D11_COMPARISON_LESS;
        case CompareOp::Equal: return D3D11_COMPARISON_EQUAL;
        case CompareOp::LessEqual: return D3D11_COMPARISON_LESS_EQUAL;
        case CompareOp::Greater: return D3D11_COMPARISON_GREATER;
        case CompareOp::NotEqual: return D3D11_COMPARISON_NOT_EQUAL;
        case CompareOp::GreaterEqual: return D3D11_COMPARISON_GREATER_EQUAL;
        case CompareOp::Always: return D3D11_COMPARISON_ALWAYS;
    }
    return D3D11_COMPARISON_LESS_EQUAL;
}

inline DXGI_FORMAT VertexFormatD3D(VertexFormat f) {
    switch (f) {
        case VertexFormat::Float1: return DXGI_FORMAT_R32_FLOAT;
        case VertexFormat::Float2: return DXGI_FORMAT_R32G32_FLOAT;
        case VertexFormat::Float3: return DXGI_FORMAT_R32G32B32_FLOAT;
        case VertexFormat::Float4: return DXGI_FORMAT_R32G32B32A32_FLOAT;
        case VertexFormat::UNorm8x4: return DXGI_FORMAT_R8G8B8A8_UNORM;
    }
    return DXGI_FORMAT_R32G32B32_FLOAT;
}

/// A sampler description (D3D11_SAMPLER_DESC or D3D12_SAMPLER_DESC: the same fields, and the filter, address and compare
/// values are numbered the same in both APIs).
template <class SamplerDescT> void FillSamplerDesc(const SamplerDesc& d, SamplerDescT& sd) {
    std::memset(&sd, 0, sizeof(sd));
    const bool minL = d.minFilter == Filter::Linear, magL = d.magFilter == Filter::Linear;
    sd.Filter = (decltype(sd.Filter))(minL ? (magL ? D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT : D3D11_FILTER_MIN_LINEAR_MAG_MIP_POINT)
                                           : (magL ? D3D11_FILTER_MIN_POINT_MAG_LINEAR_MIP_POINT : D3D11_FILTER_MIN_MAG_MIP_POINT));
    sd.AddressU = (decltype(sd.AddressU))(d.wrapU == Wrap::Repeat ? D3D11_TEXTURE_ADDRESS_WRAP : D3D11_TEXTURE_ADDRESS_CLAMP);
    sd.AddressV = (decltype(sd.AddressV))(d.wrapV == Wrap::Repeat ? D3D11_TEXTURE_ADDRESS_WRAP : D3D11_TEXTURE_ADDRESS_CLAMP);
    sd.AddressW = (decltype(sd.AddressW))D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc = (decltype(sd.ComparisonFunc))D3D11_COMPARISON_NEVER;
    sd.MaxAnisotropy = 1; sd.MinLOD = 0.0f; sd.MaxLOD = D3D11_FLOAT32_MAX;
}

/// A viewport (D3D11_VIEWPORT or D3D12_VIEWPORT: the same fields) at x, y (top-left, the RHI's rows as stored), depth 0..1.
template <class ViewportT> ViewportT Viewport(float x, float y, float w, float h) {
    ViewportT v; std::memset(&v, 0, sizeof(v));
    v.TopLeftX = x; v.TopLeftY = y; v.Width = w; v.Height = h; v.MaxDepth = 1.0f;
    return v;
}

/// The viewport of a Viewport command (a = x, b = y, c = width, d = height; rows as stored, so the RHI's y is the top-left y).
template <class ViewportT> ViewportT ViewportOf(const CommandList::Command& cmd) {
    return Viewport<ViewportT>((float)cmd.a, (float)cmd.b, (float)cmd.c, (float)cmd.d);
}

/// CreateShader's checks for a Direct3D backend (`api`, e.g. "Direct3D 12"): the description, HLSL present and keeping the
/// rules (ValidateHlslDesc), and a run-time compiler (none in a UWP app). "" when fine, else the message for SetError.
inline std::string ShaderProblem(const ShaderDesc& d, const char* api) {
    const std::string err = ValidateShaderDesc(d);
    if (!err.empty()) return "CreateShader: " + err;
    const std::string who = std::string("CreateShader '") + d.debugName + "': ";
    if (d.hlslVertex.empty() || d.hlslFragment.empty()) return who + "no HLSL for the " + api + " backend";
    const std::string herr = ValidateHlslDesc(d);
    if (!herr.empty()) return who + herr;
#if defined(OKAY_XBOX_UWP)
    return who + "a UWP app has no run-time HLSL compiler (RHI shaders are not in the shader bundle yet)";
#else
    return std::string();
#endif
}

/// CPU pixels (BytesPerPixel layout) -> GPU rows, tightly packed (RGBA16F becomes halves).
inline void ToGpu(Format f, const void* src, int w, int h, std::vector<unsigned char>& out) {
    const std::size_t n = (std::size_t)w * h * 4;
    if (f == Format::RGBA16F) {
        out.resize(n * 2);
        const float* s = static_cast<const float*>(src);
        std::uint16_t* d = reinterpret_cast<std::uint16_t*>(out.data());
        for (std::size_t i = 0; i < n; ++i) d[i] = tex::FloatToHalf(s[i]);
    } else {
        const std::size_t bytes = n * (f == Format::RGBA32F ? 4 : 1);
        out.assign(static_cast<const unsigned char*>(src), static_cast<const unsigned char*>(src) + bytes);
    }
}

/// One GPU row of `w` pixels -> the CPU layout (RGBA16F halves become floats).
inline void FromGpuRow(Format f, const unsigned char* src, int w, unsigned char* dst) {
    if (f == Format::RGBA16F) {
        for (int i = 0; i < w * 4; ++i) {
            std::uint16_t hv; std::memcpy(&hv, src + i * 2, 2);
            const float v = tex::HalfToFloat(hv);
            std::memcpy(dst + i * 4, &v, 4);
        }
    } else {
        std::memcpy(dst, src, (std::size_t)w * BytesPerPixel(f));
    }
}

#if !defined(OKAY_XBOX_UWP)
/// Compile one HLSL stage with kHlslPrelude in front (D3DCompile). `profile`: vs_4_0 / ps_4_0 (Direct3D 11), vs_5_0 /
/// ps_5_0 (Direct3D 12). False and the compiler's message on failure.
inline bool CompileStage(const std::string& body, const char* entry, const char* profile, const char* name,
                         std::vector<unsigned char>& out, std::string& error) {
    const std::string src = std::string(kHlslPrelude) + body;
    ID3DBlob* blob = nullptr; ID3DBlob* err = nullptr;
    if (FAILED(D3DCompile(src.c_str(), (SIZE_T)src.size(), name, nullptr, nullptr, entry, profile, 0, 0, &blob, &err)) || !blob) {
        error = err ? std::string(static_cast<const char*>(err->GetBufferPointer()), err->GetBufferSize()) : std::string("unknown error");
        if (err) err->Release();
        if (blob) blob->Release();
        return false;
    }
    if (err) err->Release();
    const unsigned char* p = static_cast<const unsigned char*>(blob->GetBufferPointer());
    out.assign(p, p + blob->GetBufferSize());
    blob->Release();
    return true;
}
#endif

} // namespace d3d
} // namespace rhi
} // namespace okay

#endif // _WIN32
