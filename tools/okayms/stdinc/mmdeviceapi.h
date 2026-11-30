// okay-ms own header <mmdeviceapi.h>: the audio endpoint interfaces of the Multimedia Device (MMDevice) API. Written in
// our own words from Microsoft's public pages "IMMDeviceEnumerator interface (mmdeviceapi.h)" (EnumAudioEndpoints,
// GetDefaultAudioEndpoint, GetDevice, RegisterEndpointNotificationCallback, UnregisterEndpointNotificationCallback),
// "IMMDeviceCollection interface" (GetCount, Item), "IMMDevice interface" (Activate, OpenPropertyStore, GetId, GetState),
// "EDataFlow enumeration", "ERole enumeration" and "DEVICE_STATE_XXX Constants", with the interface and class
// identifiers they give. Each interface's methods are in the order of its definition (the slots of its table). The
// notification interface is only declared (nothing in the engine implements it). No text from the Windows SDK, MinGW or
// Wine headers.
#pragma once
#include <windows.h>
#include <propsys.h>

// The direction of an endpoint's stream, and the role the user gave a device.
typedef enum { eRender = 0, eCapture = 1, eAll = 2, EDataFlow_enum_count = 3 } EDataFlow;
typedef enum { eConsole = 0, eMultimedia = 1, eCommunications = 2, ERole_enum_count = 3 } ERole;

#define DEVICE_STATE_ACTIVE 0x00000001
#define DEVICE_STATE_DISABLED 0x00000002
#define DEVICE_STATE_NOTPRESENT 0x00000004
#define DEVICE_STATE_UNPLUGGED 0x00000008
#define DEVICE_STATEMASK_ALL 0x0000000f

struct IMMNotificationClient;

OKAY_COM_INTERFACE(IMMDevice, "D666063F-1587-4E43-81F1-B948E807363F") : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Activate(REFIID iid, DWORD cls_context, PROPVARIANT* activation_params, void** object) = 0;
    virtual HRESULT STDMETHODCALLTYPE OpenPropertyStore(DWORD stgm_access, IPropertyStore** properties) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetId(LPWSTR* id) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetState(DWORD* state) = 0;
};

OKAY_COM_INTERFACE(IMMDeviceCollection, "0BD7A1BE-7A1A-44DB-8397-CC5392387B5E") : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetCount(UINT* count) = 0;
    virtual HRESULT STDMETHODCALLTYPE Item(UINT index, IMMDevice** device) = 0;
};

OKAY_COM_INTERFACE(IMMDeviceEnumerator, "A95664D2-9614-4F35-A746-DE8DB63617E6") : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE EnumAudioEndpoints(EDataFlow flow, DWORD state_mask, IMMDeviceCollection** devices) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDefaultAudioEndpoint(EDataFlow flow, ERole role, IMMDevice** endpoint) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDevice(LPCWSTR id, IMMDevice** device) = 0;
    virtual HRESULT STDMETHODCALLTYPE RegisterEndpointNotificationCallback(IMMNotificationClient* client) = 0;
    virtual HRESULT STDMETHODCALLTYPE UnregisterEndpointNotificationCallback(IMMNotificationClient* client) = 0;
};

class __declspec(uuid("BCDE0395-E52F-467C-8E3D-C4579291692E")) MMDeviceEnumerator;

OKAY_COM_GUID(CLSID_MMDeviceEnumerator, 0xBCDE0395, 0xE52F, 0x467C, 0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E);
OKAY_COM_GUID(IID_IMMDeviceEnumerator, 0xA95664D2, 0x9614, 0x4F35, 0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6);
OKAY_COM_GUID(IID_IMMDevice, 0xD666063F, 0x1587, 0x4E43, 0x81, 0xF1, 0xB9, 0x48, 0xE8, 0x07, 0x36, 0x3F);
OKAY_COM_GUID(IID_IMMDeviceCollection, 0x0BD7A1BE, 0x7A1A, 0x44DB, 0x83, 0x97, 0xCC, 0x53, 0x92, 0x38, 0x7B, 0x5E);
OKAY_COM_GUID(IID_IMMNotificationClient, 0x7991EEC9, 0x7E89, 0x4D85, 0x83, 0x90, 0x6C, 0x70, 0x3C, 0xEC, 0x60, 0xC0);
