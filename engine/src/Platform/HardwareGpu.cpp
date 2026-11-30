// okay::hw, round H2: graphics adapters and the rendering APIs this machine offers.
//
// Windows: dxgi.dll's CreateDXGIFactory1, IDXGIFactory1::EnumAdapters1 and IDXGIAdapter1::GetDesc1 (name, PCI ids,
// dedicated video memory, shared memory, the software flag); D3D11CreateDevice with no output device, which per its
// documentation only reports the highest feature level the adapter supports; D3D12CreateDevice with a null output,
// which per its documentation only tests whether a device could be made. All three DLLs are loaded at run time, so no
// program needs a new link library and a PC without D3D12 just reports "no".
// Linux: /sys/class/drm/card<N>/device/{vendor,device,uevent,mem_info_vram_total} (the kernel's DRM sysfs
// documentation; mem_info_vram_total is amdgpu's), and dlopen of libGL.so.1 / libvulkan.so.1 for the API list.
// Written from those documents; no code from another project.
#include "okay/Platform/Hardware.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <dxgi.h>
#  include <d3dcommon.h>
#elif !defined(__EMSCRIPTEN__)
#  include <dirent.h>
#  include <dlfcn.h>
#endif

namespace okay::hw {

void DetectGpus(Snapshot& s);   // called by Detect (Hardware.cpp)

namespace {

#if defined(_WIN32)
// {770aae78-f26f-4dba-a829-253c83d1b387}: IDXGIFactory1 (dxgi.h).
const GUID kIidDxgiFactory1 = {0x770aae78, 0xf26f, 0x4dba, {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}};
// {189819f1-1db6-4b57-be54-1821339b85f7}: ID3D12Device (d3d12.h).
const GUID kIidD3D12Device = {0x189819f1, 0x1db6, 0x4b57, {0xbe, 0x54, 0x18, 0x21, 0x33, 0x9b, 0x85, 0xf7}};

std::string Narrow(const wchar_t* w) {
    if (!w || !*w) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return std::string();
    std::string out((std::size_t)n - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), n, nullptr, nullptr);
    return out;
}

// True when the DLL exists in the system folder. LOAD_LIBRARY_AS_DATAFILE maps it without running its start-up code.
bool SystemDllPresent(const wchar_t* name) {
    HMODULE m = LoadLibraryExW(name, nullptr, 0x00000002 /*LOAD_LIBRARY_AS_DATAFILE*/ | 0x00000800 /*LOAD_LIBRARY_SEARCH_SYSTEM32*/);
    if (!m) m = LoadLibraryExW(name, nullptr, 0x00000002);   // Windows 7 without KB2533623 refuses the SEARCH flag
    if (!m) return false;
    FreeLibrary(m);
    return true;
}

using CreateFactory1Fn = HRESULT(WINAPI*)(REFIID, void**);
// D3D11CreateDevice(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL*, UINT, UINT SDKVersion,
//                   ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**)
using D3D11CreateDeviceFn = HRESULT(WINAPI*)(IDXGIAdapter*, int, HMODULE, UINT, const D3D_FEATURE_LEVEL*, UINT, UINT,
                                             void**, D3D_FEATURE_LEVEL*, void**);
// D3D12CreateDevice(IUnknown* adapter, D3D_FEATURE_LEVEL minimum, REFIID, void** device)
using D3D12CreateDeviceFn = HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);

int ProbeD3D11Level(D3D11CreateDeviceFn create, IDXGIAdapter* adapter) {
    if (!create) return 0;
    const D3D_FEATURE_LEVEL all[] = {(D3D_FEATURE_LEVEL)0xc100, (D3D_FEATURE_LEVEL)0xc000, (D3D_FEATURE_LEVEL)0xb100,
                                     (D3D_FEATURE_LEVEL)0xb000, (D3D_FEATURE_LEVEL)0xa100, (D3D_FEATURE_LEVEL)0xa000,
                                     (D3D_FEATURE_LEVEL)0x9300, (D3D_FEATURE_LEVEL)0x9200, (D3D_FEATURE_LEVEL)0x9100};
    D3D_FEATURE_LEVEL got = (D3D_FEATURE_LEVEL)0;
    // D3D_DRIVER_TYPE_UNKNOWN (0) is required with an explicit adapter; SDK version 7 is D3D11_SDK_VERSION.
    HRESULT hr = create(adapter, 0, nullptr, 0, all, 9, 7, nullptr, &got, nullptr);
    if (hr == E_INVALIDARG)   // an older runtime does not know the 12_x / 11_1 levels: ask again without them
        hr = create(adapter, 0, nullptr, 0, all + 3, 6, 7, nullptr, &got, nullptr);
    return SUCCEEDED(hr) ? (int)got : 0;
}
#elif !defined(__EMSCRIPTEN__)
std::string ReadLine(const std::string& path) {
    std::ifstream f(path);
    std::string s;
    if (f) std::getline(f, s);
    return s;
}
std::uint64_t ReadU64(const std::string& path) {
    const std::string s = ReadLine(path);
    return s.empty() ? 0 : std::strtoull(s.c_str(), nullptr, 0);
}
bool CanDlopen(const char* name) {
    void* h = dlopen(name, RTLD_LAZY | RTLD_LOCAL);
    if (!h) return false;
    dlclose(h);
    return true;
}
#endif

} // namespace

void DetectGpus(Snapshot& s) {
#if defined(_WIN32)
    s.apis.openglLibrary = SystemDllPresent(L"opengl32.dll");
    s.apis.vulkanLoader = SystemDllPresent(L"vulkan-1.dll");
    HMODULE dxgi = LoadLibraryW(L"dxgi.dll");
    if (!dxgi) return;
    auto createFactory = reinterpret_cast<CreateFactory1Fn>(reinterpret_cast<void*>(GetProcAddress(dxgi, "CreateDXGIFactory1")));
    HMODULE d3d11 = LoadLibraryW(L"d3d11.dll");
    HMODULE d3d12 = LoadLibraryW(L"d3d12.dll");   // absent before Windows 10: then no D3D12
    auto create11 = d3d11 ? reinterpret_cast<D3D11CreateDeviceFn>(reinterpret_cast<void*>(GetProcAddress(d3d11, "D3D11CreateDevice"))) : nullptr;
    auto create12 = d3d12 ? reinterpret_cast<D3D12CreateDeviceFn>(reinterpret_cast<void*>(GetProcAddress(d3d12, "D3D12CreateDevice"))) : nullptr;
    IDXGIFactory1* factory = nullptr;
    if (createFactory && SUCCEEDED(createFactory(kIidDxgiFactory1, reinterpret_cast<void**>(&factory))) && factory) {
        for (UINT i = 0; i < 16; ++i) {
            IDXGIAdapter1* a = nullptr;
            if (factory->EnumAdapters1(i, &a) == DXGI_ERROR_NOT_FOUND || !a) break;
            DXGI_ADAPTER_DESC1 d{};
            if (SUCCEEDED(a->GetDesc1(&d))) {
                GpuInfo g;
                g.name = Narrow(d.Description);
                g.vendorId = d.VendorId;
                g.deviceId = d.DeviceId;
                g.vendor = GpuVendorName(d.VendorId);
                g.dedicatedVideoBytes = (std::uint64_t)d.DedicatedVideoMemory;
                g.sharedSystemBytes = (std::uint64_t)d.SharedSystemMemory;
                // DXGI_ADAPTER_FLAG_SOFTWARE (2); the Basic Render Driver (1414:008c) is the WARP software rasterizer.
                g.software = (d.Flags & 2u) != 0 || (d.VendorId == 0x1414 && d.DeviceId == 0x8c);
                g.d3d11FeatureLevel = ProbeD3D11Level(create11, a);
                if (create12) g.d3d12 = SUCCEEDED(create12(a, (D3D_FEATURE_LEVEL)0xb000, kIidD3D12Device, nullptr));
                g.source = "DXGI";
                if (g.d3d11FeatureLevel > s.apis.d3d11FeatureLevel && !g.software) s.apis.d3d11FeatureLevel = g.d3d11FeatureLevel;
                if (g.d3d11FeatureLevel > 0) s.apis.d3d11 = true;
                if (g.d3d12 && !g.software) s.apis.d3d12 = true;
                s.gpus.push_back(g);
            }
            a->Release();
        }
        factory->Release();
    }
    if (d3d12) FreeLibrary(d3d12);
    if (d3d11) FreeLibrary(d3d11);
    FreeLibrary(dxgi);
#elif defined(__EMSCRIPTEN__)
    s.apis.openglLibrary = true;   // WebGL 2 is the only API (the page checks for it before the player starts)
#else
    s.apis.openglLibrary = CanDlopen("libGL.so.1");
    s.apis.vulkanLoader = CanDlopen("libvulkan.so.1");
    DIR* d = opendir("/sys/class/drm");
    if (!d) return;
    std::vector<std::string> cards;
    while (dirent* e = readdir(d)) {
        const std::string n = e->d_name;   // "card0" is a device; "card0-HDMI-A-1" is one of its outputs
        if (n.rfind("card", 0) == 0 && n.find('-') == std::string::npos && n.size() > 4) cards.push_back(n);
    }
    closedir(d);
    std::sort(cards.begin(), cards.end());
    for (const std::string& c : cards) {
        const std::string dev = "/sys/class/drm/" + c + "/device/";
        GpuInfo g;
        g.vendorId = (std::uint32_t)ReadU64(dev + "vendor");
        g.deviceId = (std::uint32_t)ReadU64(dev + "device");
        if (!g.vendorId) continue;   // not a PCI device (a virtual display card)
        g.vendor = GpuVendorName(g.vendorId);
        std::string driver;
        std::ifstream ue(dev + "uevent");
        std::string line;
        while (std::getline(ue, line)) if (line.rfind("DRIVER=", 0) == 0) driver = line.substr(7);
        char name[96];
        std::snprintf(name, sizeof(name), "%s GPU %04x:%04x", g.vendor.empty() ? "PCI" : g.vendor.c_str(), g.vendorId, g.deviceId);
        g.name = name;
        if (!driver.empty()) g.name += " (driver " + driver + ")";
        g.dedicatedVideoBytes = ReadU64(dev + "mem_info_vram_total");   // amdgpu only; others leave it unknown
        g.software = driver == "vgem" || driver == "vkms";
        g.source = "sysfs";
        s.gpus.push_back(g);
    }
#endif
}

} // namespace okay::hw
