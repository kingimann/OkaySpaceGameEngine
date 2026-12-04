// The Direct3D 11 okay::platform::Painter (own code, Windows). See Painter.hpp.
//
// How it draws: TrianglePainter (TrianglePainter.hpp) turns every primitive into triangles in device pixels, with the software
// painter's rules, and batches them; this file draws a batch with okay::D3D11Draw2D (Render/D3D11Draw2D.hpp, the one Direct3D 11
// 2D drawer) into the bound target: the swap chain's back buffer (okay::D3D11SwapChain, Render/D3D11Present.hpp), an offscreen
// texture (CreateD3D11PainterOffscreen) or a render-target texture. The device is the painter's own; D3D11Renderer::InitShared
// builds the 3D renderer on it, so the renderer draws the 3D frame straight into a painter texture (D3D11Texture) and the window
// shows it with no read-back.
//
// Written from Microsoft's public documentation: D3D11CreateDevice and D3D_DRIVER_TYPE (HARDWARE, WARP), ID3D11DeviceContext::
// ClearRenderTargetView / OMSetRenderTargets / Flush, the DXGI flip model (IDXGISwapChain::Present after which the back buffer
// must be bound again; ResizeBuffers only while no view of a buffer is held), DXGI_STATUS_OCCLUDED. No other renderer's code was
// read or followed. Compiled with MinGW's Direct3D headers; see docs/rendering/rhi.md, "Presentation", for what has run where.
#include "okay/Platform/Painter.hpp"

#if defined(_WIN32)

#include "TrianglePainter.hpp"
#include "okay/Render/D3D11Draw2D.hpp"
#include "okay/Render/D3D11Present.hpp"

#include <cstring>

namespace okay::platform {
namespace {

template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }

struct D3DPainterTex final : TrianglePainter::TexRec {
    D3D11Draw2D::Texture t;
};

class D3D11Painter final : public TrianglePainter {
public:
    D3D11Painter(Window* w, bool vsync, int offW, int offH) : m_win(w), m_vsync(vsync), m_offW(offW), m_offH(offH) {}
    ~D3D11Painter() override {
        ReleaseCachedTextures();
        DestroyAllTextures();
        if (m_ctx) { m_ctx->OMSetRenderTargets(0, nullptr, nullptr); m_ctx->ClearState(); m_ctx->Flush(); }
        Rel(m_bbRtv);
        m_swap.Release();
        D3D11Draw2D::FreeTexture(m_off);
        m_draw.Release();
        Rel(m_ctx); Rel(m_dev);
    }

    bool Start(bool warp, std::string& err) {
        const D3D_FEATURE_LEVEL want[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
        D3D_FEATURE_LEVEL got = D3D_FEATURE_LEVEL_10_0;
        const HRESULT hr = D3D11CreateDevice(nullptr, warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, want, 3,
                                             D3D11_SDK_VERSION, &m_dev, &got, &m_ctx);
        if (FAILED(hr) || !m_dev || !m_ctx) {
            err = warp ? "no Direct3D 11 WARP device" : "no Direct3D 11 hardware device";
            return false;
        }
        m_warp = warp;
        if (!m_draw.Init(m_dev, m_ctx, &err)) return false;
        if (m_win) {
            void* hwnd = m_win->Win32Handle();
            if (!hwnd) hwnd = m_win->NativeHandle();
            int w = 0, h = 0;
            m_win->GetDrawableSize(w, h);
            if (w < 1) w = 1;
            if (h < 1) h = 1;
            if (!hwnd || !m_swap.CreateForWindow(m_dev, hwnd, w, h)) {
                err = "the window would not take a Direct3D 11 flip-model swap chain (a window made with WindowDesc::opengl cannot)";
                return false;
            }
        } else if (!m_draw.MakeTexture(m_offW, m_offH, nullptr, true, m_off)) {
            err = "could not make the offscreen target";
            return false;
        }
        SyncSize();
        return true;
    }

    PainterKind Kind() const override { return PainterKind::Direct3D11; }
    std::string DriverName() override { return "direct3d11"; }
    bool IsAccelerated() override { return !m_warp; }

    void Flush() override { FlushBatch(); m_ctx->Flush(); }

    // ---- one device with the 3D renderer (Painter.hpp) ----
    void* D3D11Device() override { return m_dev; }
    void* D3D11Texture(ui2d::Tex t) override {
        D3DPainterTex* x = static_cast<D3DPainterTex*>(T(t));
        if (!x) return nullptr;
        FlushBatch();   // a queued draw that reads last frame's picture goes before the renderer overwrites it
        return x->t.tex;
    }
    void D3D11TextureWritten(ui2d::Tex t) override { if (T(t)) NotePainterTextureChange(); }

    // ---- the frame ----
    void Present() override {
        FlushBatch();
        if (Target()) SetRenderTarget(nullptr);
        if (!m_win) { m_ctx->Flush(); return; }
        if (!m_swap.Valid()) return;
        const std::int32_t hr = m_swap.Present(m_vsync ? 1 : 0);
        // Minimised or covered: Present returns at once, so a loop would spin; wait out about one refresh period instead.
        if (hr == (std::int32_t)DXGI_STATUS_OCCLUDED && m_vsync) DelayMs(16);
    }
    bool SetVSync(bool on) override { m_vsync = on; return on && m_win != nullptr; }   // a sync interval of 1 waits for the display
    bool ReadPixels(std::vector<std::uint8_t>& rgba, int& w, int& h) override {
        FlushBatch(); SyncSize();
        if (const D3DPainterTex* t = static_cast<const D3DPainterTex*>(Target())) return m_draw.ReadTexture(t->t.tex, rgba, w, h);
        if (!m_win) return m_draw.ReadTexture(m_off.tex, rgba, w, h);
        if (!EnsureBackBuffer()) return false;
        ID3D11Texture2D* bb = m_swap.BackBuffer();
        const bool ok = bb && m_draw.ReadTexture(bb, rgba, w, h);
        Rel(bb);
        return ok;
    }

protected:
    // ---- TrianglePainter's hooks ----
    void BackendWindowSize(int& w, int& h) override {
        if (m_win) m_win->GetDrawableSize(w, h);
        else { w = m_offW; h = m_offH; }
    }
    void BackendBindTarget() override {
        const D3DPainterTex* t = static_cast<const D3DPainterTex*>(Target());
        m_rtv = t ? t->t.rtv : m_win ? (EnsureBackBuffer() ? m_bbRtv : nullptr) : m_off.rtv;
        if (m_rtv) m_draw.Begin(m_rtv, Width(), Height(), 1.0f);
    }
    void BackendClear(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) override {
        if (!m_rtv) return;
        const float c[4] = {r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f};
        m_ctx->ClearRenderTargetView(m_rtv, c);
    }
    void BackendDraw(const Vert* v, std::size_t n, const State& s) override {
        static_assert(sizeof(Vert) == sizeof(D3D11Draw2D::Vertex), "one vertex layout");
        if (!m_rtv || n > (std::size_t)(1 << 24)) return;
        if (!m_draw.Upload(reinterpret_cast<const D3D11Draw2D::Vertex*>(v), (int)n)) return;
        const D3DPainterTex* t = static_cast<const D3DPainterTex*>(s.tex);
        D3D11_RECT r;
        if (s.clipOn) { r.left = s.cx0; r.top = s.cy0; r.right = s.cx1; r.bottom = s.cy1; }
        m_draw.Draw(0, (int)n, t ? t->t.srv : nullptr, t && t->scale == ScaleMode::Linear, s.blend, s.clipOn ? &r : nullptr);
    }
    TexRec* BackendMakeTexture(const TextureDesc& d, const std::uint8_t* rgba) override {
        D3DPainterTex* t = new D3DPainterTex();
        if (!m_draw.MakeTexture(d.width, d.height, rgba, d.target, t->t)) { delete t; return nullptr; }
        return t;
    }
    void BackendUpload(TexRec* rec, const ui2d::Rect& rc, const std::uint8_t* rgba, int pitch) override {
        m_draw.UpdateTexture(static_cast<D3DPainterTex*>(rec)->t, rc.x, rc.y, rc.w, rc.h, rgba, pitch);
    }
    void BackendFreeTexture(TexRec* rec) override { D3D11Draw2D::FreeTexture(static_cast<D3DPainterTex*>(rec)->t); }

private:
    // The back buffer's render-target view at the window's size: the swap chain is resized (all views of its buffers released
    // first, as ResizeBuffers requires) when the drawable size changed.
    bool EnsureBackBuffer() {
        if (!m_swap.Valid()) return false;
        if (m_bbRtv && m_swap.Width() == Width() && m_swap.Height() == Height()) return true;
        if (m_bbRtv) { m_ctx->OMSetRenderTargets(0, nullptr, nullptr); Rel(m_bbRtv); }
        if (!m_swap.Resize(Width(), Height())) return false;
        ID3D11Texture2D* bb = m_swap.BackBuffer();
        if (!bb) return false;
        if (FAILED(m_dev->CreateRenderTargetView(bb, nullptr, &m_bbRtv))) m_bbRtv = nullptr;
        Rel(bb);
        return m_bbRtv != nullptr;
    }
    static void DelayMs(std::uint32_t ms) { if (Backend* b = Default()) b->DelayMs(ms); }

    Window* m_win;
    bool m_vsync;
    int m_offW, m_offH;
    bool m_warp = false;
    ID3D11Device* m_dev = nullptr;
    ID3D11DeviceContext* m_ctx = nullptr;
    D3D11Draw2D m_draw;
    D3D11SwapChain m_swap;
    ID3D11RenderTargetView* m_bbRtv = nullptr;   // the swap chain's buffer 0 (in Direct3D 11 the runtime keeps it the current back buffer)
    D3D11Draw2D::Texture m_off;                  // the offscreen "window"
    ID3D11RenderTargetView* m_rtv = nullptr;     // what BackendBindTarget bound (not owned)
};

} // namespace

std::unique_ptr<Painter> CreateD3D11Painter(Window& w, const PainterDesc& d, std::string* err) {
    std::unique_ptr<D3D11Painter> p(new D3D11Painter(&w, d.vsync, 0, 0));
    std::string e;
    if (!p->Start(false, e)) { if (err) *err = e; return nullptr; }
    return p;
}

std::unique_ptr<Painter> CreateD3D11PainterOffscreen(int w, int h, bool warp, std::string* err) {
    if (w < 1 || h < 1 || w > TrianglePainter::kMaxDim || h > TrianglePainter::kMaxDim) { if (err) *err = "bad size"; return nullptr; }
    std::unique_ptr<D3D11Painter> p(new D3D11Painter(nullptr, false, w, h));
    std::string e;
    if (!p->Start(warp, e)) { if (err) *err = e; return nullptr; }
    return p;
}

} // namespace okay::platform

#else   // not Windows

namespace okay::platform {
std::unique_ptr<Painter> CreateD3D11Painter(Window&, const PainterDesc&, std::string* err) {
    if (err) *err = "Direct3D 11 exists on Windows only";
    return nullptr;
}
std::unique_ptr<Painter> CreateD3D11PainterOffscreen(int, int, bool, std::string* err) {
    if (err) *err = "Direct3D 11 exists on Windows only";
    return nullptr;
}
} // namespace okay::platform

#endif
