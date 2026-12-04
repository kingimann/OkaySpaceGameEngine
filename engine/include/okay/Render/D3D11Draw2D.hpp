#pragma once
// D3D11Draw2D: the one Direct3D 11 2D drawer. Coloured and textured triangles in pixels of the bound target (top-left origin,
// y down), straight-alpha source-over blending or none, a scissor rectangle per draw, nearest or linear sampling; RGBA8
// textures (optionally render targets) and a staging read-back. Two users: the Direct3D 11 painter
// (engine/src/Platform/D3D11Painter.cpp, okay::platform::CreateD3D11Painter) and OkayUI's Direct3D 11 render backend
// (okayui/render/OkayUIRender_D3D11.cpp). The shader text is D3D11Hlsl2DSource() (Render/D3D11Hlsl.hpp).
//
// It sets the whole 2D pipeline in Begin and does not save what was bound before: a host that shares the context with other
// Direct3D code saves and restores around it (the OkayUI backend does; the painter owns its context's state between frames, and
// D3D11Renderer::RenderToTexture saves and restores its own).
//
// Written from Microsoft's public Direct3D 11 documentation (ID3D11Device::CreateTexture2D / CreateBuffer / CreateBlendState /
// CreateRasterizerState / CreateSamplerState, ID3D11DeviceContext::Map with D3D11_MAP_WRITE_DISCARD, UpdateSubresource,
// CopyResource into a D3D11_USAGE_STAGING texture, RSSetScissorRects, D3DCompile). Windows only; the header is empty elsewhere.
#if defined(_WIN32)
#include <d3d11.h>

#include <cstdint>
#include <string>
#include <vector>

namespace okay {

class D3D11Draw2D {
public:
    /// 20 bytes: position in target pixels, RGBA8 straight alpha, uv (v = 0 is the top row). The same layout as OkayUI::DrawVertex.
    struct Vertex { float x, y; std::uint8_t r, g, b, a; float u, v; };
    /// An RGBA8 texture with a shader view and, for a render target, a render-target view.
    struct Texture {
        ID3D11Texture2D* tex = nullptr;
        ID3D11ShaderResourceView* srv = nullptr;
        ID3D11RenderTargetView* rtv = nullptr;
        int w = 0, h = 0;
    };
    static constexpr int kMaxTexture = 16384;   // D3D_FL11_0's limit; feature level 10 devices refuse above 8192 (CreateTexture2D fails)

    D3D11Draw2D() = default;
    D3D11Draw2D(const D3D11Draw2D&) = delete;
    D3D11Draw2D& operator=(const D3D11Draw2D&) = delete;
    ~D3D11Draw2D() { Release(); }

    /// Compile the shader and make the state objects on `device` (references are taken on both). False (and `err`) on failure.
    bool Init(ID3D11Device* device, ID3D11DeviceContext* context, std::string* err = nullptr);
    void Release();
    bool Ready() const { return m_vs != nullptr; }
    ID3D11Device* Device() const { return m_dev; }
    ID3D11DeviceContext* Context() const { return m_ctx; }

    // ---- textures (RGBA8, R8G8B8A8_UNORM) ----
    /// `rgba` (w * h * 4, top row first) may be null: transparent black. `target` adds a render-target view.
    bool MakeTexture(int w, int h, const std::uint8_t* rgba, bool target, Texture& out);
    /// Replace the rectangle (x, y, w, h) with rows `pitch` bytes apart (the caller checked the rectangle).
    void UpdateTexture(const Texture& t, int x, int y, int w, int h, const void* rgba, int pitch);
    static void FreeTexture(Texture& t);
    /// A copy of `src` (single-sample, R8G8B8A8 or B8G8R8A8, any usage) as RGBA8, top row first, through a staging texture.
    bool ReadTexture(ID3D11Texture2D* src, std::vector<std::uint8_t>& rgba, int& w, int& h);

    // ---- drawing ----
    /// The whole 2D pipeline for a w x h target: `rtv` bound (null = keep what is bound), the viewport, shaders, input layout,
    /// constants (pixel scale `scale`, OkayUI's DPI; 1 for the painter), no depth test, no culling.
    bool Begin(ID3D11RenderTargetView* rtv, int w, int h, float scale = 1.0f);
    /// Vertices and (optional) 32-bit indices for the draws that follow; the buffers grow as needed (Map WRITE_DISCARD).
    bool Upload(const Vertex* v, int nv, const std::int32_t* idx = nullptr, int ni = 0);
    /// `count` vertices (or indices, when the last Upload had them) from `first`. `srv` null = untextured (a white texel);
    /// `scissor` null = the whole target.
    void Draw(int first, int count, ID3D11ShaderResourceView* srv, bool linear, bool blend, const D3D11_RECT* scissor);
    std::uint64_t Draws() const { return m_draws; }

private:
    bool EnsureBuffer(ID3D11Buffer*& b, int& cap, int need, int elem, UINT bind);

    ID3D11Device* m_dev = nullptr;
    ID3D11DeviceContext* m_ctx = nullptr;
    ID3D11VertexShader* m_vs = nullptr;
    ID3D11PixelShader* m_ps = nullptr;
    ID3D11InputLayout* m_layout = nullptr;
    ID3D11Buffer* m_vb = nullptr; int m_vbCap = 0;
    ID3D11Buffer* m_ib = nullptr; int m_ibCap = 0;
    ID3D11Buffer* m_cb = nullptr;
    ID3D11BlendState* m_blendOn = nullptr;
    ID3D11BlendState* m_blendOff = nullptr;
    ID3D11RasterizerState* m_raster = nullptr;
    ID3D11DepthStencilState* m_depthOff = nullptr;
    ID3D11SamplerState* m_sampLinear = nullptr;
    ID3D11SamplerState* m_sampNearest = nullptr;
    Texture m_white;
    bool m_indexed = false;
    int m_w = 0, m_h = 0;
    std::uint64_t m_draws = 0;
};

} // namespace okay
#endif
