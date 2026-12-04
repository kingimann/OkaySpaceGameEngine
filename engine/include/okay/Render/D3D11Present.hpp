#pragma once
// A DXGI flip-model swap chain for the Direct3D 11 renderer: the 3D frame is drawn straight into the back buffer
// (D3D11Renderer::RenderToTexture: draw, resolve the MSAA target, copy) and presented, with no read-back to the CPU. One
// swap chain for every Windows host: a desktop window (HWND, CreateSwapChainForHwnd) or the Xbox UWP app's CoreWindow
// (CreateSwapChainForCoreWindow; platform/xbox_uwp/XboxPresent.hpp keeps only the Xbox parts around it). Header-only, Windows only.
//
// Written from Microsoft's documentation of IDXGIFactory2::CreateSwapChainForHwnd / CreateSwapChainForCoreWindow,
// DXGI_SWAP_CHAIN_DESC1, IDXGISwapChain::GetBuffer / Present / ResizeBuffers and the "DXGI flip model" page: flip model
// (DXGI_SWAP_EFFECT_FLIP_DISCARD), two buffers, no MSAA on the swap chain itself (the renderer's own target is multisampled
// and resolved into the back buffer), R8G8B8A8_UNORM (a flip-model format RenderToTexture accepts), buffers resized with
// ResizeBuffers only while nothing holds a reference to them (Present never keeps one).
//
// Users: the Direct3D 11 painter (okay::platform::CreateD3D11Painter, engine/src/Platform/D3D11Painter.cpp) presents the Windows
// player's and editor's windows through it, and the Xbox presenter. Status: compiled with MinGW's DXGI headers only; not run on
// Windows yet: the test d3d11_painter (windows-tests workflow) makes one on a window when the machine gives one
// (docs/rendering/rhi.md, "Presentation").
#if defined(_WIN32)
#include <d3d11.h>
#include <dxgi1_2.h>
#include <cstdint>

namespace okay {

class D3D11SwapChain {
public:
    D3D11SwapChain() = default;
    D3D11SwapChain(const D3D11SwapChain&) = delete;
    D3D11SwapChain& operator=(const D3D11SwapChain&) = delete;
    ~D3D11SwapChain() { Release(); }

    /// A swap chain on a desktop window. `device` = ID3D11Device* (D3D11Renderer::DeviceForPresent), `hwnd` = the HWND.
    bool CreateForWindow(void* device, void* hwnd, int w, int h) { return Create(device, hwnd, nullptr, w, h); }
    /// A swap chain on a UWP CoreWindow (an IUnknown*).
    bool CreateForCoreWindow(void* device, void* coreWindow, int w, int h) { return Create(device, nullptr, coreWindow, w, h); }

    bool Valid() const { return sc_ != nullptr; }
    int Width() const { return w_; }
    int Height() const { return h_; }

    /// New buffer sizes (no-op when unchanged). False when the swap chain refused.
    bool Resize(int w, int h) {
        if (!sc_ || w < 1 || h < 1) return false;
        if (w == w_ && h == h_) return true;
        if (FAILED(sc_->ResizeBuffers(0, (UINT)w, (UINT)h, DXGI_FORMAT_UNKNOWN, 0))) return false;
        w_ = w; h_ = h;
        return true;
    }

    /// The back buffer (an ID3D11Texture2D* with a reference the caller releases), or null.
    ID3D11Texture2D* BackBuffer() {
        ID3D11Texture2D* bb = nullptr;
        if (!sc_ || FAILED(sc_->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb))) return nullptr;
        return bb;
    }

    /// Render `scene` into the back buffer with `renderer` (no read-back), call `after(backBuffer)` (the UI layer is drawn over
    /// the finished 3D frame there; may be null), release the buffer. Does not present. False when nothing was drawn. The
    /// arguments after `renderer` are exactly D3D11Renderer::RenderToTexture's (w, h are the swap chain's).
    template <class Renderer, class Scene, class Mat, class Vec, class After>
    bool Draw(Renderer& renderer, const Scene& scene, const Mat& vp, const Vec& eye, int samples,
              float r, float g, float b, float a, After&& after) {
        ID3D11Texture2D* bb = BackBuffer();
        if (!bb) return false;
        const bool drew = renderer.RenderToTexture(scene, vp, eye, w_, h_, samples, r, g, b, a, bb);
        if (drew) after(bb);
        bb->Release();
        return drew;
    }

    /// IDXGISwapChain::Present's result (an HRESULT: DXGI_STATUS_OCCLUDED, DXGI_ERROR_DEVICE_REMOVED / RESET ... the caller
    /// classifies it), or E_FAIL (0x80004005) without a swap chain.
    std::int32_t Present(int syncInterval) { return sc_ ? (std::int32_t)sc_->Present((UINT)syncInterval, 0) : (std::int32_t)0x80004005u; }

    void Release() { if (sc_) { sc_->Release(); sc_ = nullptr; } w_ = h_ = 0; }

private:
    bool Create(void* device, void* hwnd, void* coreWindow, int w, int h) {
        Release();
        ID3D11Device* dev = static_cast<ID3D11Device*>(device);
        if (!dev || (!hwnd && !coreWindow) || w < 1 || h < 1) return false;
        IDXGIDevice* dxgiDev = nullptr; IDXGIAdapter* adapter = nullptr; IDXGIFactory2* fac = nullptr;
        if (FAILED(dev->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgiDev))) return false;
        bool ok = SUCCEEDED(dxgiDev->GetAdapter(&adapter)) && SUCCEEDED(adapter->GetParent(__uuidof(IDXGIFactory2), (void**)&fac));
        if (ok) {
            DXGI_SWAP_CHAIN_DESC1 d = {};
            d.Width = (UINT)w; d.Height = (UINT)h;
            d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            d.SampleDesc.Count = 1;
            d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            d.BufferCount = 2;
            d.Scaling = DXGI_SCALING_STRETCH;   // the back buffer may be smaller than the window
            d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            d.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
            ok = coreWindow ? SUCCEEDED(fac->CreateSwapChainForCoreWindow(dev, static_cast<IUnknown*>(coreWindow), &d, nullptr, &sc_))
                            : SUCCEEDED(fac->CreateSwapChainForHwnd(dev, static_cast<HWND>(hwnd), &d, nullptr, nullptr, &sc_));
            if (ok && hwnd) fac->MakeWindowAssociation(static_cast<HWND>(hwnd), DXGI_MWA_NO_ALT_ENTER);   // the host owns fullscreen
        }
        if (fac) fac->Release();
        if (adapter) adapter->Release();
        dxgiDev->Release();
        if (!ok) { Release(); return false; }
        w_ = w; h_ = h;
        return true;
    }

    IDXGISwapChain1* sc_ = nullptr;
    int w_ = 0, h_ = 0;
};

} // namespace okay
#endif
