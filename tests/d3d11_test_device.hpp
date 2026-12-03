#pragma once
// A Direct3D 11 device on WARP (D3D_DRIVER_TYPE_WARP: Microsoft's software rasteriser, part of Windows), for the Windows tests that
// draw with Direct3D 11 on a machine with no graphics card (the windows-tests workflow's runner). Shared by test_rhi_d3d11,
// test_d3d11_renderer and test_d3d11_painter. Windows only. Written from Microsoft's D3D11CreateDevice documentation.
#if defined(_WIN32)
#include <d3d11.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace d3d11test {

/// The WARP device and its immediate context (both released by the destructor), or nulls when Windows would not make one.
struct WarpDevice {
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    WarpDevice() {
        const D3D_FEATURE_LEVEL want[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
        D3D_FEATURE_LEVEL got = D3D_FEATURE_LEVEL_10_0;
        const HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, want, 3, D3D11_SDK_VERSION, &dev, &got, &ctx);
        if (FAILED(hr)) { dev = nullptr; ctx = nullptr; std::printf("  D3D11CreateDevice(WARP) failed: 0x%08lx\n", (unsigned long)hr); }
        else std::printf("  WARP device, feature level 0x%x\n", (unsigned)got);
    }
    ~WarpDevice() { if (ctx) ctx->Release(); if (dev) dev->Release(); }
    WarpDevice(const WarpDevice&) = delete;
    WarpDevice& operator=(const WarpDevice&) = delete;
    explicit operator bool() const { return dev && ctx; }

    /// An R8G8B8A8_UNORM texture (shader resource + render target), w x h, transparent black. Release it when done.
    ID3D11Texture2D* MakeTarget(int w, int h) const {
        D3D11_TEXTURE2D_DESC td; std::memset(&td, 0, sizeof td);
        td.Width = (UINT)w; td.Height = (UINT)h; td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        ID3D11Texture2D* t = nullptr;
        if (FAILED(dev->CreateTexture2D(&td, nullptr, &t))) return nullptr;
        return t;
    }
    /// `t` (R8G8B8A8, one sample) as RGBA8 bytes, top row first, through a staging copy.
    bool Read(ID3D11Texture2D* t, std::vector<std::uint8_t>& out) const {
        D3D11_TEXTURE2D_DESC td; t->GetDesc(&td);
        td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; td.MiscFlags = 0;
        ID3D11Texture2D* st = nullptr;
        if (FAILED(dev->CreateTexture2D(&td, nullptr, &st))) return false;
        ctx->CopyResource(st, t);
        D3D11_MAPPED_SUBRESOURCE ms;
        const bool ok = SUCCEEDED(ctx->Map(st, 0, D3D11_MAP_READ, 0, &ms));
        if (ok) {
            out.resize((std::size_t)td.Width * td.Height * 4);
            for (UINT y = 0; y < td.Height; ++y)
                std::memcpy(&out[(std::size_t)y * td.Width * 4], (const std::uint8_t*)ms.pData + (std::size_t)y * ms.RowPitch, (std::size_t)td.Width * 4);
            ctx->Unmap(st, 0);
        }
        st->Release();
        return ok;
    }
};

} // namespace d3d11test
#endif
