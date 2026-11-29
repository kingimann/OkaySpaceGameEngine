// WASAPI through COM (okay-winrun's mmdevapi.cpp): the device enumerator, the default render endpoint, its property
// store, an event-driven shared-mode IAudioClient playing a 440 Hz sine for half a second, and a second client that
// needs AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM (16-bit mono 44.1 kHz) driven by polling. Each check is Microsoft's
// documented result; the program prints one line per check and exits with the number that failed.
// When there is no render endpoint it checks only what a Windows without sound answers, and says so.
// Our own test, written from Microsoft's WASAPI documentation.
#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <math.h>
#include <stdio.h>

static int checks = 0, failed = 0;
static void Check(int ok, const char* what, long value) {
    ++checks;
    if (!ok) ++failed;
    printf("%s %s (%08lx)\n", ok ? "ok" : "FAIL", what, (unsigned long)value);
}

static const GUID kSubFloat = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

// A notification client that does nothing (IMMNotificationClient: IUnknown, then five callbacks).
static HRESULT STDMETHODCALLTYPE NcQuery(IMMNotificationClient* s, REFIID r, void** o) { (void)r; *o = s; return S_OK; }
static ULONG STDMETHODCALLTYPE NcRef(IMMNotificationClient* s) { (void)s; return 1; }
static HRESULT STDMETHODCALLTYPE NcState(IMMNotificationClient* s, LPCWSTR id, DWORD st) { (void)s; (void)id; (void)st; return S_OK; }
static HRESULT STDMETHODCALLTYPE NcAdded(IMMNotificationClient* s, LPCWSTR id) { (void)s; (void)id; return S_OK; }
static HRESULT STDMETHODCALLTYPE NcDefault(IMMNotificationClient* s, EDataFlow f, ERole r, LPCWSTR id) { (void)s; (void)f; (void)r; (void)id; return S_OK; }
static HRESULT STDMETHODCALLTYPE NcProp(IMMNotificationClient* s, LPCWSTR id, const PROPERTYKEY k) { (void)s; (void)id; (void)k; return S_OK; }
static IMMNotificationClientVtbl kNcVtbl = {NcQuery, NcRef, NcRef, NcState, NcAdded, NcAdded, NcDefault, NcProp};
static IMMNotificationClient gNc = {&kNcVtbl};

static double gPhase = 0;
static void Sine(float* out, UINT32 frames) {
    for (UINT32 i = 0; i < frames; ++i) {
        const float v = (float)(0.2 * sin(gPhase));
        gPhase += 2 * 3.14159265358979 * 440.0 / 48000.0;
        out[2 * i] = v;
        out[2 * i + 1] = v;
    }
}

static double Seconds(void) {
    LARGE_INTEGER c, f;
    QueryPerformanceCounter(&c);
    QueryPerformanceFrequency(&f);
    return (double)c.QuadPart / (double)f.QuadPart;
}

static void EventClient(IMMDevice* dev) {
    IAudioClient* ac = 0;
    HRESULT hr = IMMDevice_Activate(dev, &IID_IAudioClient, CLSCTX_ALL, 0, (void**)&ac);
    Check(hr == S_OK && ac, "Activate IAudioClient", hr);
    if (!ac) return;
    UINT32 n = 0;
    hr = IAudioClient_GetBufferSize(ac, &n);
    Check(hr == AUDCLNT_E_NOT_INITIALIZED, "GetBufferSize before Initialize", hr);
    WAVEFORMATEX* mix = 0;
    hr = IAudioClient_GetMixFormat(ac, &mix);
    Check(hr == S_OK && mix, "GetMixFormat", hr);
    if (!mix) { IAudioClient_Release(ac); return; }
    const WAVEFORMATEXTENSIBLE* x = (const WAVEFORMATEXTENSIBLE*)mix;
    Check(mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mix->cbSize >= 22 && IsEqualGUID(&x->SubFormat, &kSubFloat) &&
          mix->wBitsPerSample == 32 && mix->nChannels == 2 && mix->nSamplesPerSec == 48000 && mix->nBlockAlign == 8,
          "mix format is 32-bit float stereo 48 kHz", mix->nSamplesPerSec);
    REFERENCE_TIME def = 0, min = 0;
    hr = IAudioClient_GetDevicePeriod(ac, &def, &min);
    Check(hr == S_OK && def > 0 && min > 0 && min <= def, "GetDevicePeriod", (long)def);
    WAVEFORMATEX* closest = (WAVEFORMATEX*)1;
    hr = IAudioClient_IsFormatSupported(ac, AUDCLNT_SHAREMODE_SHARED, mix, &closest);
    Check(hr == S_OK && closest == 0, "IsFormatSupported(mix format)", hr);
    // A format that is not the mix format, on a client of its own (an implementation that accepts it is then
    // initialised with it, and the checks below still use a fresh client).
    WAVEFORMATEX pcm = {WAVE_FORMAT_PCM, 1, 44100, 88200, 2, 16, 0};
    IAudioClient* probe = 0;
    IMMDevice_Activate(dev, &IID_IAudioClient, CLSCTX_ALL, 0, (void**)&probe);
    if (probe) {
        closest = 0;
        hr = IAudioClient_IsFormatSupported(probe, AUDCLNT_SHAREMODE_SHARED, &pcm, &closest);
        Check(hr == S_FALSE && closest != 0, "IsFormatSupported(16-bit mono 44.1 kHz) gives a closest match", hr);
        if (closest) CoTaskMemFree(closest);
        hr = IAudioClient_Initialize(probe, AUDCLNT_SHAREMODE_SHARED, 0, 200000, 0, &pcm, 0);
        Check(hr == AUDCLNT_E_UNSUPPORTED_FORMAT, "Initialize(16-bit mono) without AUTOCONVERTPCM", hr);
        IAudioClient_Release(probe);
    }
    hr = IAudioClient_Initialize(ac, AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 200000, 0, mix, 0);
    Check(hr == S_OK, "Initialize(mix format, event callback, 20 ms)", hr);
    hr = IAudioClient_Initialize(ac, AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 200000, 0, mix, 0);
    Check(hr == AUDCLNT_E_ALREADY_INITIALIZED, "Initialize again", hr);
    CoTaskMemFree(mix);
    hr = IAudioClient_Start(ac);
    Check(hr == AUDCLNT_E_EVENTHANDLE_NOT_SET, "Start before SetEventHandle", hr);
    HANDLE ev = CreateEventW(0, FALSE, FALSE, 0);
    hr = IAudioClient_SetEventHandle(ac, ev);
    Check(hr == S_OK, "SetEventHandle", hr);
    hr = IAudioClient_GetBufferSize(ac, &n);
    Check(hr == S_OK && n >= 960, "GetBufferSize is at least 20 ms", (long)n);
    void* cap = 0;
    hr = IAudioClient_GetService(ac, &IID_IAudioCaptureClient, &cap);
    Check(hr == AUDCLNT_E_WRONG_ENDPOINT_TYPE, "GetService(IAudioCaptureClient) on a render endpoint", hr);
    IAudioRenderClient* rc = 0;
    hr = IAudioClient_GetService(ac, &IID_IAudioRenderClient, (void**)&rc);
    Check(hr == S_OK && rc, "GetService(IAudioRenderClient)", hr);
    if (!rc) { IAudioClient_Release(ac); CloseHandle(ev); return; }
    BYTE* data = 0;
    hr = IAudioRenderClient_GetBuffer(rc, n + 1, &data);
    Check(hr == AUDCLNT_E_BUFFER_TOO_LARGE, "GetBuffer larger than the buffer", hr);
    hr = IAudioRenderClient_ReleaseBuffer(rc, 1, 0);
    Check(hr == AUDCLNT_E_OUT_OF_ORDER, "ReleaseBuffer(1) without GetBuffer", hr);
    hr = IAudioRenderClient_ReleaseBuffer(rc, 0, 0);
    Check(hr == S_OK, "ReleaseBuffer(0) without GetBuffer releases nothing", hr);
    hr = IAudioRenderClient_GetBuffer(rc, n, &data);
    Check(hr == S_OK && data, "GetBuffer(whole buffer)", hr);
    if (data) Sine((float*)data, n);
    hr = IAudioRenderClient_ReleaseBuffer(rc, n, 0);
    Check(hr == S_OK, "ReleaseBuffer(whole buffer)", hr);
    UINT32 pad = 0;
    IAudioClient_GetCurrentPadding(ac, &pad);
    Check(pad == n, "padding is the whole buffer before Start", (long)pad);
    hr = IAudioClient_Start(ac);
    Check(hr == S_OK, "Start", hr);
    hr = IAudioClient_Start(ac);
    Check(hr == AUDCLNT_E_NOT_STOPPED, "Start again", hr);
    hr = IAudioClient_Reset(ac);
    Check(hr == AUDCLNT_E_NOT_STOPPED, "Reset while playing", hr);

    // Half a second of sound: wait for the event, fill what is free.
    const double t0 = Seconds();
    long written = n, events = 0, timeouts = 0, badPadding = 0, failedCalls = 0, silentOk = 1;
    while (Seconds() - t0 < 0.5) {
        if (WaitForSingleObject(ev, 200) != WAIT_OBJECT_0) { ++timeouts; continue; }
        ++events;
        if (FAILED(IAudioClient_GetCurrentPadding(ac, &pad))) { ++failedCalls; continue; }
        if (pad > n) ++badPadding;
        const UINT32 room = n - pad;
        if (!room) continue;
        if (FAILED(IAudioRenderClient_GetBuffer(rc, room, &data))) { ++failedCalls; continue; }
        const DWORD flags = events == 10 ? AUDCLNT_BUFFERFLAGS_SILENT : 0;  // one silent packet
        if (!flags) Sine((float*)data, room);
        hr = IAudioRenderClient_ReleaseBuffer(rc, room, flags);
        if (FAILED(hr)) { ++failedCalls; if (flags) silentOk = 0; continue; }
        written += room;
    }
    const double elapsed = Seconds() - t0;
    Check(timeouts == 0, "no event wait timed out", timeouts);
    Check(events >= 20, "at least 20 events in half a second", events);
    Check(badPadding == 0 && failedCalls == 0 && silentOk, "padding and buffer calls while playing", failedCalls);
    // What was played is what was written minus what is still waiting: about elapsed x 48000 frames.
    IAudioClient_GetCurrentPadding(ac, &pad);
    const double played = (double)(written - (long)pad), expected = elapsed * 48000.0;
    Check(played > expected * 0.7 && played < expected * 1.3, "frames played match the time (within 30%)", (long)played);

    hr = IAudioClient_Stop(ac);
    Check(hr == S_OK, "Stop", hr);
    hr = IAudioClient_Stop(ac);
    Check(hr == S_FALSE, "Stop again", hr);
    UINT32 a = 0, b = 0;
    IAudioClient_GetCurrentPadding(ac, &a);
    Sleep(50);
    IAudioClient_GetCurrentPadding(ac, &b);
    Check(a == b, "padding stays while stopped", (long)b);
    hr = IAudioClient_Reset(ac);
    Check(hr == S_OK, "Reset", hr);
    IAudioClient_GetCurrentPadding(ac, &pad);
    Check(pad == 0, "padding is 0 after Reset", (long)pad);
    IAudioRenderClient_Release(rc);
    IAudioClient_Release(ac);
    CloseHandle(ev);
}

// 16-bit mono 44.1 kHz with AUTOCONVERTPCM, no event: write 100 ms, check it drains while playing.
static void PollingClient(IMMDevice* dev) {
    IAudioClient* ac = 0;
    HRESULT hr = IMMDevice_Activate(dev, &IID_IAudioClient, CLSCTX_ALL, 0, (void**)&ac);
    if (!ac) { Check(0, "Activate a second IAudioClient", hr); return; }
    WAVEFORMATEX pcm = {WAVE_FORMAT_PCM, 1, 44100, 88200, 2, 16, 0};
    hr = IAudioClient_Initialize(ac, AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                 2000000, 0, &pcm, 0);
    Check(hr == S_OK, "Initialize(16-bit mono 44.1 kHz, AUTOCONVERTPCM, 200 ms)", hr);
    hr = IAudioClient_SetEventHandle(ac, (HANDLE)1);
    Check(hr == AUDCLNT_E_EVENTHANDLE_NOT_EXPECTED, "SetEventHandle without event callback", hr);
    UINT32 n = 0;
    IAudioClient_GetBufferSize(ac, &n);
    Check(n >= 8820, "buffer holds at least 200 ms", (long)n);
    IAudioRenderClient* rc = 0;
    hr = IAudioClient_GetService(ac, &IID_IAudioRenderClient, (void**)&rc);
    if (!rc) { Check(0, "GetService(IAudioRenderClient), second client", hr); IAudioClient_Release(ac); return; }
    BYTE* data = 0;
    hr = IAudioRenderClient_GetBuffer(rc, 4410, &data);
    if (data) for (int i = 0; i < 4410; ++i) ((short*)data)[i] = (short)(6000 * sin(i * 2 * 3.14159265358979 * 660.0 / 44100.0));
    hr = IAudioRenderClient_ReleaseBuffer(rc, 4410, 0);
    Check(hr == S_OK, "write 100 ms of 16-bit samples", hr);
    hr = IAudioRenderClient_GetBuffer(rc, 1, &data);
    hr = IAudioRenderClient_ReleaseBuffer(rc, 2, 0);
    Check(hr == AUDCLNT_E_INVALID_SIZE, "ReleaseBuffer of more than GetBuffer gave", hr);
    UINT32 before = 0, after = 0;
    IAudioClient_GetCurrentPadding(ac, &before);
    IAudioClient_Start(ac);
    Sleep(250);
    IAudioClient_GetCurrentPadding(ac, &after);
    Check(before == 4410 && after < before, "the 100 ms drain while playing", (long)after);
    IAudioClient_Stop(ac);
    IAudioRenderClient_Release(rc);
    IAudioClient_Release(ac);
}

int main(void) {
    setvbuf(stdout, 0, _IONBF, 0);
    CoInitializeEx(0, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* en = 0;
    HRESULT hr = CoCreateInstance(&CLSID_MMDeviceEnumerator, 0, CLSCTX_ALL, &IID_IMMDeviceEnumerator, (void**)&en);
    Check(hr == S_OK && en, "CoCreateInstance(MMDeviceEnumerator)", hr);
    if (!en) return 1;
    hr = IMMDeviceEnumerator_RegisterEndpointNotificationCallback(en, &gNc);
    Check(hr == S_OK, "RegisterEndpointNotificationCallback", hr);
    hr = IMMDeviceEnumerator_UnregisterEndpointNotificationCallback(en, &gNc);
    Check(hr == S_OK, "UnregisterEndpointNotificationCallback", hr);
    IMMDevice* dev = 0;
    hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(en, eAll, eConsole, &dev);
    Check(hr == E_INVALIDARG && !dev, "GetDefaultAudioEndpoint(eAll)", hr);
    hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(en, eRender, eConsole, &dev);
    if (FAILED(hr)) {
        printf("no render endpoint (%08lx): only the answers of a machine without sound are checked\n", (unsigned long)hr);
        Check(hr == E_NOTFOUND && !dev, "GetDefaultAudioEndpoint(eRender) without a device", hr);
        IMMDeviceCollection* col = 0;
        UINT count = 99;
        hr = IMMDeviceEnumerator_EnumAudioEndpoints(en, eRender, DEVICE_STATE_ACTIVE, &col);
        if (col) IMMDeviceCollection_GetCount(col, &count);
        Check(hr == S_OK && count == 0, "EnumAudioEndpoints(eRender) is empty", hr);
        if (col) IMMDeviceCollection_Release(col);
        IMMDeviceEnumerator_Release(en);
        CoUninitialize();
        printf("%d of %d checks passed\n", checks - failed, checks);
        return failed;
    }
    Check(dev != 0, "GetDefaultAudioEndpoint(eRender)", hr);
    LPWSTR id = 0;
    hr = IMMDevice_GetId(dev, &id);
    Check(hr == S_OK && id && id[0], "IMMDevice::GetId", hr);
    IMMDevice* again = 0;
    if (id) {
        hr = IMMDeviceEnumerator_GetDevice(en, id, &again);
        Check(hr == S_OK && again, "GetDevice(its id)", hr);
        if (again) IMMDevice_Release(again);
        CoTaskMemFree(id);
    }
    DWORD state = 0;
    IMMDevice_GetState(dev, &state);
    Check(state == DEVICE_STATE_ACTIVE, "GetState is active", (long)state);
    IMMDeviceCollection* col = 0;
    UINT count = 0;
    hr = IMMDeviceEnumerator_EnumAudioEndpoints(en, eRender, DEVICE_STATE_ACTIVE, &col);
    if (col) { IMMDeviceCollection_GetCount(col, &count); }
    Check(hr == S_OK && count >= 1, "EnumAudioEndpoints(eRender) lists the endpoint", (long)count);
    if (col) {
        IMMDevice* first = 0;
        hr = IMMDeviceCollection_Item(col, count, &first);
        Check(hr == E_INVALIDARG && !first, "IMMDeviceCollection::Item past the end", hr);
        IMMDeviceCollection_Release(col);
    }
    IPropertyStore* ps = 0;
    hr = IMMDevice_OpenPropertyStore(dev, STGM_READ, &ps);
    Check(hr == S_OK && ps, "OpenPropertyStore(STGM_READ)", hr);
    if (ps) {
        PROPVARIANT v;
        PropVariantInit(&v);
        hr = IPropertyStore_GetValue(ps, &PKEY_Device_FriendlyName, &v);
        Check(hr == S_OK && v.vt == VT_LPWSTR && v.pwszVal && v.pwszVal[0], "friendly name is a string", hr);
        if (v.vt == VT_LPWSTR) {
            char name[128];
            WideCharToMultiByte(CP_UTF8, 0, v.pwszVal, -1, name, sizeof name, 0, 0);
            printf("endpoint: %s\n", name);
        }
        PropVariantClear(&v);
        IPropertyStore_Release(ps);
    }
    EventClient(dev);
    PollingClient(dev);
    IMMDevice_Release(dev);
    IMMDeviceEnumerator_Release(en);
    CoUninitialize();
    printf("%d of %d checks passed\n", checks - failed, checks);
    return failed;
}
