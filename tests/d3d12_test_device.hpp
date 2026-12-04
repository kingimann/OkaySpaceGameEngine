#pragma once
// A Direct3D 12 device on WARP (Microsoft's software rasteriser, part of Windows), for the Windows tests that draw with Direct3D 12
// on a machine with no graphics card (the windows-tests workflow's runner): IDXGIFactory4::EnumWarpAdapter gives the WARP adapter,
// D3D12CreateDevice makes the device on it. Shared by test_rhi_d3d12 and test_d3d12_renderer. Windows only. Written from
// Microsoft's documentation of CreateDXGIFactory1, IDXGIFactory4::EnumWarpAdapter and D3D12CreateDevice.
#if defined(_WIN32)
#include <d3d12.h>
#include <dxgi1_4.h>

#include <cstdio>

namespace d3d12test {

/// The WARP adapter and a device on it (released by the destructor), or nulls when Windows would not make them.
struct WarpDevice {
    IDXGIFactory4* factory = nullptr;
    IDXGIAdapter* adapter = nullptr;
    ID3D12Device* dev = nullptr;
    WarpDevice() {
        HRESULT hr = CreateDXGIFactory1(IID_IDXGIFactory4, (void**)&factory);
        if (FAILED(hr) || !factory) { factory = nullptr; std::printf("  CreateDXGIFactory1(IDXGIFactory4) failed: 0x%08lx\n", (unsigned long)hr); return; }
        hr = factory->EnumWarpAdapter(IID_IDXGIAdapter, (void**)&adapter);
        if (FAILED(hr) || !adapter) { adapter = nullptr; std::printf("  EnumWarpAdapter failed: 0x%08lx\n", (unsigned long)hr); return; }
        hr = D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, IID_ID3D12Device, (void**)&dev);
        if (FAILED(hr) || !dev) { dev = nullptr; std::printf("  D3D12CreateDevice(WARP) failed: 0x%08lx\n", (unsigned long)hr); return; }
        std::printf("  Direct3D 12 WARP device\n");
    }
    ~WarpDevice() { if (dev) dev->Release(); if (adapter) adapter->Release(); if (factory) factory->Release(); }
    WarpDevice(const WarpDevice&) = delete;
    WarpDevice& operator=(const WarpDevice&) = delete;
    explicit operator bool() const { return dev != nullptr; }
};

} // namespace d3d12test
#endif
