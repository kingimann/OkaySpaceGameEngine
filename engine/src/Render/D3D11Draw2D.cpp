// D3D11Draw2D (Render/D3D11Draw2D.hpp): the one Direct3D 11 2D drawer. Windows only; empty elsewhere.
//
// Written from Microsoft's public Direct3D 11 documentation (the pages named in the header). The state objects and the shader
// were in okayui/render/OkayUIRender_D3D11.cpp (OkayUI's Direct3D 11 backend) and moved here when the Direct3D 11 painter
// needed the same drawing (one copy: docs/engine/shared_code.md); added: a blend-off state (the painter's BlendMode::None),
// render-target textures and sub-rectangle updates.
#if defined(_WIN32)
#include "okay/Render/D3D11Draw2D.hpp"
#include "okay/Render/D3D11Hlsl.hpp"

#include <d3dcompiler.h>

#include <cstring>

namespace okay {
namespace {
template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }
}

bool D3D11Draw2D::Init(ID3D11Device* device, ID3D11DeviceContext* context, std::string* err) {
    Release();
    if (!device || !context) { if (err) *err = "no Direct3D 11 device"; return false; }
    m_dev = device; m_dev->AddRef();
    m_ctx = context; m_ctx->AddRef();
#if defined(OKAY_XBOX_UWP)
    if (err) *err = "a UWP app has no run-time shader compiler (the 2D shader is not in the shader bundle yet)";
    Release();
    return false;
#else
    const char* src = D3D11Hlsl2DSource();
    const SIZE_T len = std::strlen(src);
    ID3DBlob* vsb = nullptr; ID3DBlob* psb = nullptr; ID3DBlob* eb = nullptr;
    auto fail = [&](const char* what) {
        if (err) *err = std::string(what) + (eb ? std::string(": ") + (const char*)eb->GetBufferPointer() : std::string());
        Rel(eb); Rel(vsb); Rel(psb);
        Release();
        return false;
    };
    if (FAILED(D3DCompile(src, len, "okay2d", nullptr, nullptr, "VSMain", "vs_4_0", 0, 0, &vsb, &eb))) return fail("2D vertex shader");
    if (FAILED(D3DCompile(src, len, "okay2d", nullptr, nullptr, "PSMain", "ps_4_0", 0, 0, &psb, &eb))) return fail("2D pixel shader");
    bool ok = SUCCEEDED(m_dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &m_vs))
           && SUCCEEDED(m_dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &m_ps));
    const D3D11_INPUT_ELEMENT_DESC il[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,   0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR",    0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 8,  D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,   0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    static_assert(sizeof(Vertex) == 20, "the 2D vertex is 20 bytes");
    ok = ok && SUCCEEDED(m_dev->CreateInputLayout(il, 3, vsb->GetBufferPointer(), vsb->GetBufferSize(), &m_layout));
    Rel(vsb); Rel(psb);

    D3D11_BUFFER_DESC cbd; std::memset(&cbd, 0, sizeof cbd);
    cbd.ByteWidth = 16; cbd.Usage = D3D11_USAGE_DYNAMIC; cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ok = ok && SUCCEEDED(m_dev->CreateBuffer(&cbd, nullptr, &m_cb));

    // Source-over with straight alpha: rgb = s.rgb * s.a + d.rgb * (1 - s.a), alpha = s.a + d.a * (1 - s.a). Off: written as it is.
    D3D11_BLEND_DESC bd; std::memset(&bd, 0, sizeof bd);
    bd.RenderTarget[0].BlendEnable = TRUE;
    bd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA; bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA; bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE; bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA; bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    ok = ok && SUCCEEDED(m_dev->CreateBlendState(&bd, &m_blendOn));
    bd.RenderTarget[0].BlendEnable = FALSE;
    ok = ok && SUCCEEDED(m_dev->CreateBlendState(&bd, &m_blendOff));

    D3D11_RASTERIZER_DESC rd; std::memset(&rd, 0, sizeof rd);   // no culling; the scissor rectangle is each draw's clip
    rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.ScissorEnable = TRUE; rd.DepthClipEnable = TRUE;
    ok = ok && SUCCEEDED(m_dev->CreateRasterizerState(&rd, &m_raster));

    D3D11_DEPTH_STENCIL_DESC dd; std::memset(&dd, 0, sizeof dd);   // depth and stencil off
    ok = ok && SUCCEEDED(m_dev->CreateDepthStencilState(&dd, &m_depthOff));

    D3D11_SAMPLER_DESC sd; std::memset(&sd, 0, sizeof sd);
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.ComparisonFunc = D3D11_COMPARISON_NEVER; sd.MaxLOD = D3D11_FLOAT32_MAX;
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; ok = ok && SUCCEEDED(m_dev->CreateSamplerState(&sd, &m_sampLinear));
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;  ok = ok && SUCCEEDED(m_dev->CreateSamplerState(&sd, &m_sampNearest));

    const std::uint8_t white[4] = {255, 255, 255, 255};
    ok = ok && MakeTexture(1, 1, white, false, m_white);
    if (!ok) {
        if (err && err->empty()) *err = "could not create the Direct3D 11 2D objects";
        Release();
        return false;
    }
    return true;
#endif
}

void D3D11Draw2D::Release() {
    FreeTexture(m_white);
    Rel(m_vb); Rel(m_ib); Rel(m_cb); m_vbCap = m_ibCap = 0;
    Rel(m_blendOn); Rel(m_blendOff); Rel(m_raster); Rel(m_depthOff); Rel(m_sampLinear); Rel(m_sampNearest);
    Rel(m_layout); Rel(m_vs); Rel(m_ps);
    Rel(m_ctx); Rel(m_dev);
}

bool D3D11Draw2D::MakeTexture(int w, int h, const std::uint8_t* rgba, bool target, Texture& out) {
    out = Texture();
    if (!m_dev || w <= 0 || h <= 0 || w > kMaxTexture || h > kMaxTexture) return false;
    D3D11_TEXTURE2D_DESC td; std::memset(&td, 0, sizeof td);
    td.Width = (UINT)w; td.Height = (UINT)h; td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | (target ? D3D11_BIND_RENDER_TARGET : 0u);
    std::vector<std::uint8_t> zero;
    if (!rgba) { zero.assign((std::size_t)w * (std::size_t)h * 4, 0); rgba = zero.data(); }
    D3D11_SUBRESOURCE_DATA sd; sd.pSysMem = rgba; sd.SysMemPitch = (UINT)w * 4; sd.SysMemSlicePitch = 0;
    if (FAILED(m_dev->CreateTexture2D(&td, &sd, &out.tex))) { out.tex = nullptr; return false; }
    if (FAILED(m_dev->CreateShaderResourceView(out.tex, nullptr, &out.srv))) { out.srv = nullptr; FreeTexture(out); return false; }
    if (target && FAILED(m_dev->CreateRenderTargetView(out.tex, nullptr, &out.rtv))) { out.rtv = nullptr; FreeTexture(out); return false; }
    out.w = w; out.h = h;
    return true;
}

void D3D11Draw2D::UpdateTexture(const Texture& t, int x, int y, int w, int h, const void* rgba, int pitch) {
    if (!m_ctx || !t.tex || w <= 0 || h <= 0) return;
    D3D11_BOX box; box.left = (UINT)x; box.top = (UINT)y; box.front = 0; box.right = (UINT)(x + w); box.bottom = (UINT)(y + h); box.back = 1;
    m_ctx->UpdateSubresource(t.tex, 0, &box, rgba, (UINT)pitch, 0);
}

void D3D11Draw2D::FreeTexture(Texture& t) {
    Rel(t.rtv); Rel(t.srv); Rel(t.tex);
    t.w = t.h = 0;
}

bool D3D11Draw2D::ReadTexture(ID3D11Texture2D* src, std::vector<std::uint8_t>& rgba, int& w, int& h) {
    if (!m_dev || !m_ctx || !src) return false;
    D3D11_TEXTURE2D_DESC td; src->GetDesc(&td);
    const bool bgra = td.Format == DXGI_FORMAT_B8G8R8A8_UNORM || td.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    const bool rgbaFmt = td.Format == DXGI_FORMAT_R8G8B8A8_UNORM || td.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    if ((!bgra && !rgbaFmt) || td.SampleDesc.Count != 1 || td.ArraySize != 1) return false;
    td.MipLevels = 1; td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; td.MiscFlags = 0;
    ID3D11Texture2D* stg = nullptr;
    if (FAILED(m_dev->CreateTexture2D(&td, nullptr, &stg))) return false;
    m_ctx->CopySubresourceRegion(stg, 0, 0, 0, 0, src, 0, nullptr);
    D3D11_MAPPED_SUBRESOURCE ms;
    const bool ok = SUCCEEDED(m_ctx->Map(stg, 0, D3D11_MAP_READ, 0, &ms));
    if (ok) {
        w = (int)td.Width; h = (int)td.Height;
        rgba.resize((std::size_t)w * (std::size_t)h * 4);
        for (int y = 0; y < h; ++y) {
            const std::uint8_t* s = (const std::uint8_t*)ms.pData + (std::size_t)y * ms.RowPitch;
            std::uint8_t* d = &rgba[(std::size_t)y * (std::size_t)w * 4];
            if (!bgra) { std::memcpy(d, s, (std::size_t)w * 4); continue; }
            for (int x = 0; x < w; ++x) { d[x * 4] = s[x * 4 + 2]; d[x * 4 + 1] = s[x * 4 + 1]; d[x * 4 + 2] = s[x * 4]; d[x * 4 + 3] = s[x * 4 + 3]; }
        }
        m_ctx->Unmap(stg, 0);
    }
    Rel(stg);
    return ok;
}

bool D3D11Draw2D::Begin(ID3D11RenderTargetView* rtv, int w, int h, float scale) {
    if (!m_vs || w <= 0 || h <= 0) return false;
    m_w = w; m_h = h;
    if (rtv) m_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    D3D11_VIEWPORT vp; std::memset(&vp, 0, sizeof vp);
    vp.Width = (float)w; vp.Height = (float)h; vp.MinDepth = 0.0f; vp.MaxDepth = 1.0f;
    m_ctx->RSSetViewports(1, &vp);
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(m_ctx->Map(m_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return false;
    const float cb[4] = {2.0f * scale / (float)w, 2.0f * scale / (float)h, 0.0f, 0.0f};
    std::memcpy(ms.pData, cb, sizeof cb);
    m_ctx->Unmap(m_cb, 0);
    m_ctx->IASetInputLayout(m_layout);
    m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_ctx->VSSetShader(m_vs, nullptr, 0);
    m_ctx->VSSetConstantBuffers(0, 1, &m_cb);
    m_ctx->PSSetShader(m_ps, nullptr, 0);
    m_ctx->OMSetDepthStencilState(m_depthOff, 0);
    m_ctx->RSSetState(m_raster);
    return true;
}

bool D3D11Draw2D::EnsureBuffer(ID3D11Buffer*& b, int& cap, int need, int elem, UINT bind) {
    if (b && cap >= need) return true;
    Rel(b);
    if (need > (1 << 26) / elem) { cap = 0; return false; }   // far above any UI frame; keeps the size math in range
    cap = need + need / 2 + 256;
    D3D11_BUFFER_DESC bd; std::memset(&bd, 0, sizeof bd);
    bd.ByteWidth = (UINT)((std::size_t)cap * (std::size_t)elem); bd.Usage = D3D11_USAGE_DYNAMIC; bd.BindFlags = bind; bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(m_dev->CreateBuffer(&bd, nullptr, &b))) { b = nullptr; cap = 0; return false; }
    return true;
}

bool D3D11Draw2D::Upload(const Vertex* v, int nv, const std::int32_t* idx, int ni) {
    if (!m_vs || !v || nv <= 0) return false;
    if (!EnsureBuffer(m_vb, m_vbCap, nv, (int)sizeof(Vertex), D3D11_BIND_VERTEX_BUFFER)) return false;
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(m_ctx->Map(m_vb, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return false;
    std::memcpy(ms.pData, v, (std::size_t)nv * sizeof(Vertex));
    m_ctx->Unmap(m_vb, 0);
    const UINT stride = (UINT)sizeof(Vertex), offset = 0;
    m_ctx->IASetVertexBuffers(0, 1, &m_vb, &stride, &offset);
    m_indexed = idx && ni > 0;
    if (m_indexed) {
        if (!EnsureBuffer(m_ib, m_ibCap, ni, (int)sizeof(std::int32_t), D3D11_BIND_INDEX_BUFFER)) return false;
        if (FAILED(m_ctx->Map(m_ib, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return false;
        std::memcpy(ms.pData, idx, (std::size_t)ni * sizeof(std::int32_t));
        m_ctx->Unmap(m_ib, 0);
        m_ctx->IASetIndexBuffer(m_ib, DXGI_FORMAT_R32_UINT, 0);
    }
    return true;
}

void D3D11Draw2D::Draw(int first, int count, ID3D11ShaderResourceView* srv, bool linear, bool blend, const D3D11_RECT* scissor) {
    if (!m_vs || count <= 0 || first < 0) return;
    ID3D11ShaderResourceView* view = srv ? srv : m_white.srv;
    ID3D11SamplerState* smp = linear && srv ? m_sampLinear : m_sampNearest;
    m_ctx->PSSetShaderResources(0, 1, &view);
    m_ctx->PSSetSamplers(0, 1, &smp);
    const float bf[4] = {0, 0, 0, 0};
    m_ctx->OMSetBlendState(blend ? m_blendOn : m_blendOff, bf, 0xffffffffu);
    D3D11_RECT r;
    if (scissor) r = *scissor;
    else { r.left = 0; r.top = 0; r.right = m_w; r.bottom = m_h; }
    m_ctx->RSSetScissorRects(1, &r);
    if (m_indexed) m_ctx->DrawIndexed((UINT)count, (UINT)first, 0);
    else m_ctx->Draw((UINT)count, (UINT)first);
    ++m_draws;
}

} // namespace okay
#endif
