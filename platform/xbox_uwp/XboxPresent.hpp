#pragma once
// Swap-chain presentation for the Xbox UWP app: the engine's flip-model swap chain (okay/Render/D3D11Present.hpp, shared with
// the desktop) on the CoreWindow, fed by the EXISTING D3D11Renderer through its no-read-back path (RenderToTexture draws,
// resolves MSAA and copies straight into the back buffer). This file keeps only the Xbox parts: the 1080p back-buffer cap and
// the Present() bookkeeping (PresentTracker, XboxDisplay.hpp) and the UI overlay hook. Only built when OKAY_XBOX_UWP is defined.
// UNCOMPILED on Windows: syntax-checked on Linux with MinGW's DXGI headers only. NEVER RUN.
#if defined(_WIN32) && defined(OKAY_XBOX_UWP)
#include "XboxDisplay.hpp"
#include "okay/Render/D3D11Present.hpp"
#include "okay/Render/D3D11Renderer.hpp"
#include <functional>

namespace okay::xbox {

class SwapChainPresenter {
public:
    SwapChainPresenter() = default;
    SwapChainPresenter(const SwapChainPresenter&) = delete;
    SwapChainPresenter& operator=(const SwapChainPresenter&) = delete;
    ~SwapChainPresenter() { Release(); }

    /// `device` = ID3D11Device* (D3D11Renderer::DeviceForPresent), `coreWindow` = the CoreWindow as an IUnknown*.
    bool Create(void* device, void* coreWindow, SizePx size) {
        Release();
        if (!sc_.CreateForCoreWindow(device, coreWindow, size.w, size.h)) return false;
        tracker_.SetCap(size); tracker_.WindowSized(size); tracker_.Resized(size);
        size_ = size;
        return true;
    }
    bool Valid() const { return sc_.Valid(); }
    SizePx Size() const { return size_; }
    PresentTracker& Tracker() { return tracker_; }

    /// Resize the buffers. The caller must hold no reference to the back buffer (RenderAndPresent never keeps one).
    bool Resize(SizePx size) {
        if (!sc_.Valid()) return false;
        if (size == size_) return true;
        if (!sc_.Resize(size.w, size.h)) return false;
        size_ = size; tracker_.Resized(size);
        return true;
    }

    /// Render `scene` into the back buffer with the existing renderer (no read-back) and present it. The arguments after
    /// `renderer` are exactly D3D11Renderer::RenderToTexture's. Returns false when nothing was presented.
    template <class Scene, class Mat, class Vec>
    bool RenderAndPresent(D3D11Renderer& renderer, const Scene& scene, const Mat& vp, const Vec& eye, int samples,
                          float r, float g, float b, float a, int syncInterval = 1) {
        if (!sc_.Valid() || !tracker_.ShouldDraw()) return false;
        const bool drew = sc_.Draw(renderer, scene, vp, eye, samples, r, g, b, a,
                                   [this](ID3D11Texture2D* bb) { if (afterRender_) afterRender_(bb); });   // the UI overlay over the 3D frame
        if (!drew) return false;
        tracker_.Report(sc_.Present(syncInterval));
        return !tracker_.DeviceLost();
    }

    /// Called with the back buffer (an ID3D11Texture2D*) after the 3D frame is drawn and before Present: the 2D / UI overlay hooks in here.
    void SetAfterRender(std::function<void(void*)> f) { afterRender_ = std::move(f); }

    void Release() { sc_.Release(); size_ = {}; }

private:
    D3D11SwapChain sc_;
    SizePx size_{};
    PresentTracker tracker_;
    std::function<void(void*)> afterRender_;
};

} // namespace okay::xbox
#endif
