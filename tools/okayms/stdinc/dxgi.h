// okay-ms own header <dxgi.h>: the DXGI types the Direct3D headers use. Written in our own words from Microsoft's public
// pages "DXGI_SAMPLE_DESC structure (dxgicommon.h)" and "DXGI_RATIONAL structure". The DXGI interfaces (IDXGIFactory,
// IDXGIAdapter, IDXGISwapChain, ...) are only declared: the engine files that include this header call none of them
// (the swap chain lives elsewhere); Round 44 added the adapter enumeration ones below. No text from the Windows SDK, MinGW or Wine headers.
#pragma once
#include <windows.h>
#include "okay_win32/com.h"
#include <dxgiformat.h>

typedef struct DXGI_SAMPLE_DESC {
    UINT Count;
    UINT Quality;
} DXGI_SAMPLE_DESC;

typedef struct DXGI_RATIONAL {
    UINT Numerator;
    UINT Denominator;
} DXGI_RATIONAL;

struct IDXGIAdapter;
struct IDXGIFactory;
struct IDXGISwapChain;
struct IDXGIOutput;
struct DXGI_SWAP_CHAIN_DESC;

// Round 44 (engine/src/Platform/HardwareGpu.cpp lists the adapters): the adapter enumeration interfaces, from Microsoft's
// pages "IDXGIObject interface", "IDXGIFactory interface", "IDXGIFactory1 interface", "IDXGIAdapter interface",
// "IDXGIAdapter1 interface", "DXGI_ADAPTER_DESC structure", "DXGI_ADAPTER_DESC1 structure" and "DXGI_ERROR". Each
// interface's methods are in the documented order after its base's, so a call reaches the right slot. Only the methods
// up to the last one the engine calls are typed in full; the others keep their slots with the documented parameters.
#define DXGI_ERROR_NOT_FOUND ((HRESULT)0x887A0002L)
#define DXGI_ADAPTER_FLAG_NONE 0
#define DXGI_ADAPTER_FLAG_REMOTE 1
#define DXGI_ADAPTER_FLAG_SOFTWARE 2

typedef struct DXGI_ADAPTER_DESC {
    WCHAR Description[128];
    UINT VendorId;
    UINT DeviceId;
    UINT SubSysId;
    UINT Revision;
    SIZE_T DedicatedVideoMemory;
    SIZE_T DedicatedSystemMemory;
    SIZE_T SharedSystemMemory;
    LUID AdapterLuid;
} DXGI_ADAPTER_DESC;

typedef struct DXGI_ADAPTER_DESC1 {
    WCHAR Description[128];
    UINT VendorId;
    UINT DeviceId;
    UINT SubSysId;
    UINT Revision;
    SIZE_T DedicatedVideoMemory;
    SIZE_T DedicatedSystemMemory;
    SIZE_T SharedSystemMemory;
    LUID AdapterLuid;
    UINT Flags;
} DXGI_ADAPTER_DESC1;

OKAY_COM_INTERFACE(IDXGIObject, "aec22fb8-76f3-4639-9be0-28eb43a67a2e") : public IUnknown {
    STDMETHOD(SetPrivateData)(REFGUID name, UINT size, const void* data) PURE;
    STDMETHOD(SetPrivateDataInterface)(REFGUID name, const IUnknown* object) PURE;
    STDMETHOD(GetPrivateData)(REFGUID name, UINT* size, void* data) PURE;
    STDMETHOD(GetParent)(REFIID riid, void** parent) PURE;
};

OKAY_COM_INTERFACE(IDXGIAdapter, "2411e7e1-12ac-4ccf-bd14-9798e8534dc0") : public IDXGIObject {
    STDMETHOD(EnumOutputs)(UINT output, IDXGIOutput** out) PURE;
    STDMETHOD(GetDesc)(DXGI_ADAPTER_DESC* desc) PURE;
    STDMETHOD(CheckInterfaceSupport)(REFGUID interface_name, LARGE_INTEGER* umd_version) PURE;
};

OKAY_COM_INTERFACE(IDXGIAdapter1, "29038f61-3839-4626-91fd-086879011a05") : public IDXGIAdapter {
    STDMETHOD(GetDesc1)(DXGI_ADAPTER_DESC1* desc) PURE;
};

OKAY_COM_INTERFACE(IDXGIFactory, "7b7166ec-21c7-44ae-b21a-c9ae321ae369") : public IDXGIObject {
    STDMETHOD(EnumAdapters)(UINT adapter, IDXGIAdapter** out) PURE;
    STDMETHOD(MakeWindowAssociation)(HWND window, UINT flags) PURE;
    STDMETHOD(GetWindowAssociation)(HWND* window) PURE;
    STDMETHOD(CreateSwapChain)(IUnknown* device, DXGI_SWAP_CHAIN_DESC* desc, IDXGISwapChain** swap_chain) PURE;
    STDMETHOD(CreateSoftwareAdapter)(HMODULE module, IDXGIAdapter** out) PURE;
};

OKAY_COM_INTERFACE(IDXGIFactory1, "770aae78-f26f-4dba-a829-253c83d1b387") : public IDXGIFactory {
    STDMETHOD(EnumAdapters1)(UINT adapter, IDXGIAdapter1** out) PURE;
    STDMETHOD_(BOOL, IsCurrent)() PURE;
};
