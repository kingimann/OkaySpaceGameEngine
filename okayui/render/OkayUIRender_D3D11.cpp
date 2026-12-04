// OkayUI render backend: Direct3D 11. See OkayUIRenderBackends.hpp.
//
// Replaces the old okayui/src/OkayUI_D3D11.cpp path for new hosts: it draws one scissor rectangle per span (the old one
// drew the whole index buffer in one call and ignored clipping and textures), samples textures (glyph atlas, fallback fonts,
// host images), scales by the DPI and restores the pipeline state it changed. The drawing itself (shader, state objects,
// buffers, textures, read-back) is okay::D3D11Draw2D (engine/include/okay/Render/D3D11Draw2D.hpp), shared with the Direct3D 11
// painter; this file keeps OkayUI's part: texture ids, wrapped host textures, spans, and saving the host's pipeline state.
// The shader source and the factory are compiled on every platform (the factory returns null off Windows).
#include "okay/UI/OkayUIRenderBackends.hpp"
#include "okay/Render/D3D11Hlsl.hpp"   // the 2D shader text (shared with the Direct3D 11 painter)

#include <cstring>
#include <unordered_map>

namespace OkayUI {
namespace render {

const char* D3D11ShaderSource() { return okay::D3D11Hlsl2DSource(); }

} // namespace render
} // namespace OkayUI

#if defined(_WIN32)

#include "okay/Render/D3D11Draw2D.hpp"

namespace OkayUI {
namespace render {
namespace {

template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }

class D3D11Backend final : public Backend {
public:
    D3D11Backend(ID3D11Device* d, ID3D11DeviceContext* c) : m_dev(d), m_ctx(c) { m_dev->AddRef(); m_ctx->AddRef(); }
    ~D3D11Backend() override {
        for (auto& kv : m_tex) okay::D3D11Draw2D::FreeTexture(kv.second.t);
        m_draw.Release();
        Rel(m_ctx); Rel(m_dev);
    }

    bool Init(std::string* err) { return m_draw.Init(m_dev, m_ctx, err); }

    const char* Name() const override { return "direct3d11"; }
    Caps Capabilities() const override { Caps c; c.maxTexture = 8192; return c; }

    TexId CreateTexture(int w, int h, bool linear, const std::uint8_t* rgba) override {
        if (w > 8192 || h > 8192) return 0;
        Tex t; t.linear = linear;
        if (!m_draw.MakeTexture(w, h, rgba, false, t.t)) return 0;
        const TexId id = ++m_next;
        m_tex[id] = t;
        return id;
    }
    TexId WrapNativeTexture(std::uintptr_t native, int w, int h, bool linear) override {
        // The host's ID3D11Texture2D: a shader resource view of our own on it, the texture itself held (AddRef) and never changed.
        ID3D11Texture2D* t = (ID3D11Texture2D*)native;
        if (!t || w <= 0 || h <= 0) return 0;
        D3D11_TEXTURE2D_DESC td; std::memset(&td, 0, sizeof td); t->GetDesc(&td);
        if (!(td.BindFlags & D3D11_BIND_SHADER_RESOURCE) || td.SampleDesc.Count != 1 || td.ArraySize != 1) return 0;
        ID3D11Device* owner = nullptr; t->GetDevice(&owner);
        const bool sameDevice = owner == m_dev;
        Rel(owner);
        if (!sameDevice) return 0;
        Tex x; x.linear = linear; x.wrapped = true; x.t.w = (int)td.Width; x.t.h = (int)td.Height;
        if (FAILED(m_dev->CreateShaderResourceView(t, nullptr, &x.t.srv))) return 0;
        t->AddRef(); x.t.tex = t;
        const TexId id = ++m_next;
        m_tex[id] = x;
        return id;
    }
    bool UpdateTexture(TexId id, int w, int h, const std::uint8_t* rgba) override {
        auto it = m_tex.find(id);
        if (it == m_tex.end() || !rgba || it->second.wrapped) return false;
        Tex& t = it->second;
        if (t.t.w == w && t.t.h == h) {
            m_draw.UpdateTexture(t.t, 0, 0, w, h, rgba, w * 4);
            return true;
        }
        if (w > 8192 || h > 8192) return false;
        okay::D3D11Draw2D::Texture n;
        if (!m_draw.MakeTexture(w, h, rgba, false, n)) return false;
        okay::D3D11Draw2D::FreeTexture(t.t);
        t.t = n;
        return true;
    }
    void DestroyTexture(TexId id) override {
        auto it = m_tex.find(id);
        if (it == m_tex.end()) return;
        okay::D3D11Draw2D::FreeTexture(it->second.t);
        m_tex.erase(it);
    }

    bool BeginFrame(int fbW, int fbH, float dpi) override {
        m_w = fbW; m_h = fbH;
        // ---- save what we change (the same set Dear ImGui's backend saves, minus what we do not touch) ----
        m_sNumRects = m_sNumViewports = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
        m_ctx->RSGetScissorRects(&m_sNumRects, m_sRects);
        m_ctx->RSGetViewports(&m_sNumViewports, m_sViewports);
        m_ctx->RSGetState(&m_sRaster);
        m_ctx->OMGetBlendState(&m_sBlend, m_sBlendFactor, &m_sSampleMask);
        m_ctx->OMGetDepthStencilState(&m_sDepth, &m_sStencilRef);
        m_ctx->PSGetShaderResources(0, 1, &m_sSrv);
        m_ctx->PSGetSamplers(0, 1, &m_sSamp);
        m_sPsCount = m_sVsCount = 256;
        m_ctx->PSGetShader(&m_sPs, m_sPsInst, &m_sPsCount);
        m_ctx->VSGetShader(&m_sVs, m_sVsInst, &m_sVsCount);
        m_ctx->VSGetConstantBuffers(0, 1, &m_sCb);
        m_ctx->IAGetPrimitiveTopology(&m_sTopo);
        m_ctx->IAGetIndexBuffer(&m_sIb, &m_sIbFormat, &m_sIbOffset);
        m_ctx->IAGetVertexBuffers(0, 1, &m_sVb, &m_sVbStride, &m_sVbOffset);
        m_ctx->IAGetInputLayout(&m_sLayout);
        // ---- ours: the 2D pipeline over the bound target, positions scaled by the DPI ----
        return m_draw.Begin(nullptr, fbW, fbH, dpi);
    }

    void Draw(const Vertex* vtx, int nv, const std::int32_t* idx, int ni, const Span* spans, int ns) override {
        static_assert(sizeof(Vertex) == sizeof(okay::D3D11Draw2D::Vertex), "OkayUI's vertex is the 2D drawer's vertex");
        if (!m_draw.Upload(reinterpret_cast<const okay::D3D11Draw2D::Vertex*>(vtx), nv, idx, ni)) return;
        for (int s = 0; s < ns; ++s) {
            const Span& sp = spans[s];
            ID3D11ShaderResourceView* srv = nullptr; bool linear = false;
            if (sp.tex) {
                auto it = m_tex.find(sp.tex);
                if (it == m_tex.end()) continue;
                srv = it->second.t.srv; linear = it->second.linear;
            }
            D3D11_RECT r;
            r.left = sp.clipOn ? sp.x0 : 0; r.top = sp.clipOn ? sp.y0 : 0; r.right = sp.clipOn ? sp.x1 : m_w; r.bottom = sp.clipOn ? sp.y1 : m_h;
            m_draw.Draw(sp.idxOffset, sp.idxCount, srv, linear, true, &r);   // one scissor rectangle per span
        }
    }

    void EndFrame() override {
        m_ctx->RSSetScissorRects(m_sNumRects, m_sRects);
        m_ctx->RSSetViewports(m_sNumViewports, m_sViewports);
        m_ctx->RSSetState(m_sRaster); Rel(m_sRaster);
        m_ctx->OMSetBlendState(m_sBlend, m_sBlendFactor, m_sSampleMask); Rel(m_sBlend);
        m_ctx->OMSetDepthStencilState(m_sDepth, m_sStencilRef); Rel(m_sDepth);
        m_ctx->PSSetShaderResources(0, 1, &m_sSrv); Rel(m_sSrv);
        m_ctx->PSSetSamplers(0, 1, &m_sSamp); Rel(m_sSamp);
        m_ctx->PSSetShader(m_sPs, m_sPsInst, m_sPsCount); Rel(m_sPs);
        for (UINT i = 0; i < m_sPsCount; ++i) Rel(m_sPsInst[i]);
        m_ctx->VSSetShader(m_sVs, m_sVsInst, m_sVsCount); Rel(m_sVs);
        for (UINT i = 0; i < m_sVsCount; ++i) Rel(m_sVsInst[i]);
        m_ctx->VSSetConstantBuffers(0, 1, &m_sCb); Rel(m_sCb);
        m_ctx->IASetPrimitiveTopology(m_sTopo);
        m_ctx->IASetIndexBuffer(m_sIb, m_sIbFormat, m_sIbOffset); Rel(m_sIb);
        m_ctx->IASetVertexBuffers(0, 1, &m_sVb, &m_sVbStride, &m_sVbOffset); Rel(m_sVb);
        m_ctx->IASetInputLayout(m_sLayout); Rel(m_sLayout);
    }

    bool ReadPixels(std::vector<std::uint8_t>& rgba, int& w, int& h) override {
        // The bound render target, copied to a staging texture. Only RGBA8 / BGRA8 targets are understood.
        ID3D11RenderTargetView* rtv = nullptr;
        m_ctx->OMGetRenderTargets(1, &rtv, nullptr);
        if (!rtv) return false;
        ID3D11Resource* res = nullptr; rtv->GetResource(&res); Rel(rtv);
        ID3D11Texture2D* src = nullptr;
        if (!res || FAILED(res->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&src))) { Rel(res); return false; }
        Rel(res);
        const bool ok = m_draw.ReadTexture(src, rgba, w, h);
        Rel(src);
        return ok;
    }

private:
    struct Tex { okay::D3D11Draw2D::Texture t; bool linear = false; bool wrapped = false; };

    ID3D11Device* m_dev; ID3D11DeviceContext* m_ctx;
    okay::D3D11Draw2D m_draw;
    std::unordered_map<TexId, Tex> m_tex; TexId m_next = 0;
    int m_w = 0, m_h = 0;
    // saved pipeline state
    UINT m_sNumRects = 0, m_sNumViewports = 0;
    D3D11_RECT m_sRects[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
    D3D11_VIEWPORT m_sViewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
    ID3D11RasterizerState* m_sRaster = nullptr; ID3D11BlendState* m_sBlend = nullptr; float m_sBlendFactor[4] = {0}; UINT m_sSampleMask = 0;
    ID3D11DepthStencilState* m_sDepth = nullptr; UINT m_sStencilRef = 0;
    ID3D11ShaderResourceView* m_sSrv = nullptr; ID3D11SamplerState* m_sSamp = nullptr;
    ID3D11PixelShader* m_sPs = nullptr; ID3D11VertexShader* m_sVs = nullptr; ID3D11ClassInstance *m_sPsInst[256] = {nullptr}, *m_sVsInst[256] = {nullptr};
    UINT m_sPsCount = 0, m_sVsCount = 0;
    ID3D11Buffer* m_sCb = nullptr; D3D11_PRIMITIVE_TOPOLOGY m_sTopo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    ID3D11Buffer* m_sIb = nullptr; DXGI_FORMAT m_sIbFormat = DXGI_FORMAT_UNKNOWN; UINT m_sIbOffset = 0;
    ID3D11Buffer* m_sVb = nullptr; UINT m_sVbStride = 0, m_sVbOffset = 0;
    ID3D11InputLayout* m_sLayout = nullptr;
};

} // namespace

std::unique_ptr<Backend> CreateD3D11Backend(void* device, void* context, std::string* err) {
    if (!device || !context) { if (err) *err = "null device or context"; return nullptr; }
    std::unique_ptr<D3D11Backend> b(new D3D11Backend((ID3D11Device*)device, (ID3D11DeviceContext*)context));
    if (!b->Init(err)) return nullptr;
    return std::unique_ptr<Backend>(b.release());
}

} // namespace render
} // namespace OkayUI

#else   // not Windows

namespace OkayUI {
namespace render {
std::unique_ptr<Backend> CreateD3D11Backend(void*, void*, std::string* err) {
    if (err) *err = "Direct3D 11 exists on Windows only";
    return nullptr;
}
} // namespace render
} // namespace OkayUI

#endif
