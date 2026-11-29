// okay-winrun's own Windows audio (WASAPI): the MMDeviceEnumerator COM class and the objects it leads to, with the
// sound played through our engine's own platform layer (okay::platform's AudioDevice: ALSA on Linux, or its null
// device). Written from Microsoft's documentation of IMMDeviceEnumerator, IMMDeviceCollection, IMMDevice,
// IPropertyStore, IAudioClient, IAudioRenderClient, WAVEFORMATEX / WAVEFORMATEXTENSIBLE, PROPERTYKEY and the
// AUDCLNT_* return codes and flags. The interface IDs and the order of each interface's methods are interface facts
// (checked against the declaration order in MinGW's mmdeviceapi.h, audioclient.h and propsys.h); the code is our own.
//
// The model: one render endpoint, "Speakers (okay-winrun)", in shared mode, whose mix format is 32-bit float, 48 kHz,
// stereo. An IAudioClient owns a buffer of the size Initialize asked for (at least one 10 ms device period). The program
// writes into it with IAudioRenderClient::GetBuffer / ReleaseBuffer; the padding is what it wrote and nobody played yet.
// A platform audio device opened at the client's own rate, channels and sample type (callback mode, one 10 ms period
// per call) plays the oldest frames, lowers the padding and, in event mode, signals the program's event. An underrun
// plays silence. Formats other than the mix format need AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM, as on Windows; with it,
// 8/16/24/32-bit integer PCM and 32-bit float play (16-bit as 16-bit, the others as float).
//
// No capture endpoint (GetDefaultAudioEndpoint(eCapture) gives E_NOTFOUND, as on a machine without a microphone), no
// exclusive mode, no loopback, no IAudioClock / volume services (GetService answers E_NOINTERFACE).
//
// OKAY_WINRUN_AUDIO=null plays into the engine's null device (no sound card needed: the program's timing is real);
// OKAY_WINRUN_AUDIO=none hides the endpoint. Otherwise, when the platform's default output does not open, there is no
// endpoint either (E_NOTFOUND, one line on stderr), so a program takes the path it takes on a Windows without sound.
#include "com.hpp"
#include "handles.hpp"
#include "winrun.hpp"

#include "Internal.hpp"   // engine/src/Platform: OpenNullAudio
#include "okay/Platform/Platform.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace okaywinrun {
namespace {

namespace P = okay::platform;

// ---- identifiers (Microsoft's documented values) ----
constexpr Guid kCLSID_MMDeviceEnumerator = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
constexpr Guid kIID_IMMDeviceEnumerator = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
constexpr Guid kIID_IMMDeviceCollection = {0x0BD7A1BE, 0x7A1A, 0x44DB, {0x83, 0x97, 0xCC, 0x53, 0x92, 0x38, 0x7B, 0x5E}};
constexpr Guid kIID_IMMDevice = {0xD666063F, 0x1587, 0x4E43, {0x81, 0xF1, 0xB9, 0x48, 0xE8, 0x07, 0x36, 0x3F}};
constexpr Guid kIID_IPropertyStore = {0x886D8EEB, 0x8CF2, 0x4446, {0x8D, 0x02, 0xCD, 0xBA, 0x1D, 0xBD, 0xCF, 0x99}};
constexpr Guid kIID_IAudioClient = {0x1CB9AD4C, 0xDBFA, 0x4C32, {0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2}};
constexpr Guid kIID_IAudioRenderClient = {0xF294ACFC, 0x3146, 0x4483, {0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2}};
constexpr Guid kIID_IAudioCaptureClient = {0xC8ADBD64, 0xE71E, 0x48A0, {0xA4, 0xDE, 0x18, 0x5C, 0x39, 0x5C, 0xD3, 0x17}};
// WAVEFORMATEXTENSIBLE sub-formats: the format tag followed by the fixed 0000-0010-8000-00AA00389B71 tail.
constexpr Guid kSubtypePcm = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
constexpr Guid kSubtypeFloat = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
// Property keys (a format ID and a property number): PKEY_Device_FriendlyName (14), PKEY_Device_DeviceDesc (2) and
// PKEY_DeviceInterface_FriendlyName (2).
struct PropertyKey {
    Guid fmtid;
    uint32_t pid;
};
constexpr Guid kDeviceKeys = {0xA45C254E, 0xDF1C, 0x4EFD, {0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0}};
constexpr Guid kInterfaceKeys = {0x026E516E, 0xB814, 0x414B, {0x83, 0xCD, 0x85, 0x6D, 0x6F, 0xEF, 0x48, 0x22}};

// ---- return codes: FACILITY_AUDCLNT is 0x889 ----
constexpr int32_t Audclnt(uint32_t n) { return static_cast<int32_t>(0x88890000u | n); }
const int32_t AUDCLNT_E_NOT_INITIALIZED = Audclnt(0x1), AUDCLNT_E_ALREADY_INITIALIZED = Audclnt(0x2),
              AUDCLNT_E_WRONG_ENDPOINT_TYPE = Audclnt(0x3), AUDCLNT_E_NOT_STOPPED = Audclnt(0x5),
              AUDCLNT_E_BUFFER_TOO_LARGE = Audclnt(0x6), AUDCLNT_E_OUT_OF_ORDER = Audclnt(0x7),
              AUDCLNT_E_UNSUPPORTED_FORMAT = Audclnt(0x8), AUDCLNT_E_INVALID_SIZE = Audclnt(0x9),
              AUDCLNT_E_BUFFER_OPERATION_PENDING = Audclnt(0xB), AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED = Audclnt(0xE),
              AUDCLNT_E_ENDPOINT_CREATE_FAILED = Audclnt(0xF), AUDCLNT_E_EVENTHANDLE_NOT_EXPECTED = Audclnt(0x11),
              AUDCLNT_E_EVENTHANDLE_NOT_SET = Audclnt(0x14);
constexpr int32_t E_ACCESSDENIED_ = static_cast<int32_t>(0x80070005);
constexpr int32_t STG_E_ACCESSDENIED_ = static_cast<int32_t>(0x80030005);

// EDataFlow, ERole, DEVICE_STATE_*, AUDCLNT_SHAREMODE, AUDCLNT_STREAMFLAGS_*, AUDCLNT_BUFFERFLAGS_SILENT, STGM_READ.
constexpr uint32_t eRender = 0, eCapture = 1, eAll = 2, kRoleCount = 3;
constexpr uint32_t kDeviceStateActive = 0x1, kDeviceStateMaskAll = 0xF;
constexpr uint32_t kShareShared = 0, kShareExclusive = 1;
constexpr uint32_t kFlagLoopback = 0x00020000, kFlagEventCallback = 0x00040000, kFlagAutoConvertPcm = 0x80000000;
constexpr uint32_t kKnownStreamFlags = 0x00020000 | 0x00040000 | 0x00080000 | 0x00100000 | 0x08000000 | 0x10000000 |
                                       0x20000000 | 0x40000000 | 0x80000000;
constexpr uint32_t kBufferFlagSilent = 0x2;
constexpr uint32_t kStgmRead = 0;

// The shared-mode engine's period: 10 ms by default, 3 ms at least (REFERENCE_TIME is in 100 ns units).
constexpr int64_t kDefaultPeriodHns = 100000, kMinimumPeriodHns = 30000;
constexpr uint32_t kMixRate = 48000, kMixChannels = 2;

const char16_t kDeviceId[] = u"{0.0.0.00000000}.{6f6b6179-7769-6e72-756e-000000000001}";
const char16_t kDeviceName[] = u"Speakers (okay-winrun)";
const char16_t kDeviceDesc[] = u"Speakers";
const char16_t kInterfaceName[] = u"okay-winrun";

// ---- the output behind the endpoint ----
enum class Output { Platform, Null, None };
Output OutputMode() {
    const char* e = std::getenv("OKAY_WINRUN_AUDIO");
    if (e && std::strcmp(e, "null") == 0) return Output::Null;
    if (e && std::strcmp(e, "none") == 0) return Output::None;
    return Output::Platform;
}

void SilentFill(void*, uint8_t* stream, int len) { std::memset(stream, 0, static_cast<size_t>(len)); }

std::unique_ptr<P::AudioDevice> OpenOutput(const P::AudioSpec& spec, std::string& err) {
    P::AudioSpec got;
    if (OutputMode() == Output::Null) return P::OpenNullAudio(spec, false, &got, err);
    P::Backend* b = P::Default();
    if (!b) { err = "no platform layer"; return nullptr; }
    auto d = b->OpenAudio(spec, false, nullptr, &got);
    if (!d) { err = b->LastError(); return nullptr; }
    if (got.freq != spec.freq || got.channels != spec.channels || got.format != spec.format) {
        err = "the sound output changed the format";
        return nullptr;
    }
    return d;
}

// Whether the render endpoint exists: the platform's default output opened once (at the mix format) and closed.
bool RenderEndpointPresent() {
    static const bool present = [] {
        const Output mode = OutputMode();
        if (mode == Output::None) return false;
        if (mode == Output::Null) return true;
        P::AudioSpec s;
        s.freq = kMixRate;
        s.channels = kMixChannels;
        s.format = P::SampleFormat::F32;
        s.frames = static_cast<int>(kMixRate / 100);
        s.callback = &SilentFill;
        std::string err;
        if (OpenOutput(s, err)) return true;
        std::fprintf(stderr, "okay-winrun: no sound output (%s): programs find no audio device\n", err.c_str());
        return false;
    }();
    return present;
}

// ---- formats (WAVEFORMATEX: tag 0, channels 2, rate 4, bytes per second 8, block align 12, bits 14, cbSize 16;
// WAVEFORMATEXTENSIBLE adds valid bits 18, channel mask 20, sub-format 24: 40 bytes) ----
enum class Sample { U8, S16, S24, S32, F32 };
struct Format {
    Sample sample = Sample::F32;
    uint32_t channels = 0, rate = 0, blockAlign = 0;
};
constexpr uint16_t kTagPcm = 1, kTagFloat = 3, kTagExtensible = 0xFFFE;

template <typename T>
T Field(const uint8_t* p, size_t at) {
    T v;
    std::memcpy(&v, p + at, sizeof v);
    return v;
}

// False for what no shared-mode stream can carry (AUDCLNT_E_UNSUPPORTED_FORMAT).
bool ReadFormat(const void* wfx, Format& f) {
    const auto* p = static_cast<const uint8_t*>(wfx);
    uint16_t tag = Field<uint16_t>(p, 0);
    const uint16_t channels = Field<uint16_t>(p, 2), blockAlign = Field<uint16_t>(p, 12), bits = Field<uint16_t>(p, 14);
    const uint32_t rate = Field<uint32_t>(p, 4), perSecond = Field<uint32_t>(p, 8);
    if (tag == kTagExtensible) {
        if (Field<uint16_t>(p, 16) < 22) return false;
        const Guid sub = Field<Guid>(p, 24);
        const uint16_t valid = Field<uint16_t>(p, 18);
        if (valid > bits) return false;
        if (sub == kSubtypePcm) tag = kTagPcm;
        else if (sub == kSubtypeFloat) tag = kTagFloat;
        else return false;
    }
    if (channels < 1 || channels > 8 || rate < 8000 || rate > 384000) return false;
    if (blockAlign != channels * (bits / 8) || bits % 8 != 0 || perSecond != rate * blockAlign) return false;
    if (tag == kTagFloat) {
        if (bits != 32) return false;
        f.sample = Sample::F32;
    } else if (tag == kTagPcm) {
        switch (bits) {
            case 8: f.sample = Sample::U8; break;
            case 16: f.sample = Sample::S16; break;
            case 24: f.sample = Sample::S24; break;
            case 32: f.sample = Sample::S32; break;
            default: return false;
        }
    } else {
        return false;
    }
    f.channels = channels;
    f.rate = rate;
    f.blockAlign = blockAlign;
    return true;
}

bool IsMixFormat(const Format& f) { return f.sample == Sample::F32 && f.channels == kMixChannels && f.rate == kMixRate; }

void* NewMixFormat() {
    auto* p = static_cast<uint8_t*>(ComTaskAlloc(40));
    std::memset(p, 0, 40);
    const uint16_t tag = kTagExtensible, channels = kMixChannels, blockAlign = kMixChannels * 4, bits = 32, cb = 22, valid = 32;
    const uint32_t rate = kMixRate, perSecond = kMixRate * kMixChannels * 4, mask = 0x3;  // front left, front right
    std::memcpy(p + 0, &tag, 2);
    std::memcpy(p + 2, &channels, 2);
    std::memcpy(p + 4, &rate, 4);
    std::memcpy(p + 8, &perSecond, 4);
    std::memcpy(p + 12, &blockAlign, 2);
    std::memcpy(p + 14, &bits, 2);
    std::memcpy(p + 16, &cb, 2);
    std::memcpy(p + 18, &valid, 2);
    std::memcpy(p + 20, &mask, 4);
    std::memcpy(p + 24, &kSubtypeFloat, 16);
    return p;
}

// One sample of the program's format as float in [-1, 1).
float SampleToFloat(Sample s, const uint8_t* p) {
    switch (s) {
        case Sample::U8: return (static_cast<int>(p[0]) - 128) / 128.0f;
        case Sample::S24: {
            const int32_t v = static_cast<int32_t>(static_cast<uint32_t>(p[0]) << 8 | static_cast<uint32_t>(p[1]) << 16 |
                                                   static_cast<uint32_t>(p[2]) << 24) >> 8;
            return static_cast<float>(v) / 8388608.0f;
        }
        case Sample::S32: return static_cast<float>(Field<int32_t>(p, 0) / 2147483648.0);
        case Sample::S16: return Field<int16_t>(p, 0) / 32768.0f;
        case Sample::F32: return Field<float>(p, 0);
    }
    return 0.0f;
}

// ---- IUnknown entries every vtable starts with ----
#define OKAY_IUNKNOWN reinterpret_cast<const void*>(&ComQueryInterface), reinterpret_cast<const void*>(&ComAddRef), \
                      reinterpret_cast<const void*>(&ComRelease)

template <typename T>
int32_t Hand(T* object, const Guid& iid, void** out) {
    const int32_t hr = ComQueryInterface(object, &iid, out);
    ComRelease(object);  // the caller holds the reference QueryInterface took, or the object is gone
    return hr;
}

// ---- IAudioClient ----
struct AudioClient : ComObject {
    std::mutex lock;
    bool initialized = false, running = false, eventMode = false;
    Format format;
    P::SampleFormat outFormat = P::SampleFormat::F32;
    uint32_t bufferFrames = 0, padding = 0, readFrame = 0, writeFrame = 0;
    bool pending = false;     // a GetBuffer waits for its ReleaseBuffer
    uint32_t pendingFrames = 0;
    std::vector<uint8_t> ring, staging;
    std::shared_ptr<KernelObject> event;
    std::unique_ptr<P::AudioDevice> output;  // stopped first when the object goes (it calls Pull on its own thread)

    ~AudioClient() { output.reset(); }

    // The platform device's callback: play the oldest written frames, silence for the rest.
    static void Pull(void* user, uint8_t* stream, int len) {
        auto* c = static_cast<AudioClient*>(user);
        std::shared_ptr<KernelObject> signal;
        {
            std::lock_guard<std::mutex> g(c->lock);
            const uint32_t outFrameBytes = static_cast<uint32_t>(P::BytesPerSample(c->outFormat)) * c->format.channels;
            const uint32_t want = static_cast<uint32_t>(len) / outFrameBytes;
            const uint32_t take = c->running ? std::min(want, c->padding) : 0;
            const uint32_t block = c->format.blockAlign, bytesPerSample = block / c->format.channels;
            for (uint32_t i = 0; i < take; ++i) {
                const uint8_t* in = c->ring.data() + static_cast<size_t>((c->readFrame + i) % c->bufferFrames) * block;
                uint8_t* out = stream + static_cast<size_t>(i) * outFrameBytes;
                if (c->outFormat == P::SampleFormat::S16 || c->format.sample == Sample::F32) {
                    std::memcpy(out, in, block);
                } else {
                    for (uint32_t ch = 0; ch < c->format.channels; ++ch) {
                        const float v = SampleToFloat(c->format.sample, in + ch * bytesPerSample);
                        std::memcpy(out + ch * 4, &v, 4);
                    }
                }
            }
            std::memset(stream + static_cast<size_t>(take) * outFrameBytes, 0, static_cast<size_t>(len) - static_cast<size_t>(take) * outFrameBytes);
            c->readFrame = (c->readFrame + take) % c->bufferFrames;
            c->padding -= take;
            if (c->running && c->eventMode) signal = c->event;  // a period went by: the program may write again
        }
        if (signal) SignalEventObject(signal);
    }
};

int32_t WINAPI ClientInitialize(AudioClient* c, uint32_t shareMode, uint32_t flags, int64_t bufferHns, int64_t /*periodicity*/,
                                const void* wfx, const Guid* /*session*/) {
    std::lock_guard<std::mutex> g(c->lock);
    if (c->initialized) return AUDCLNT_E_ALREADY_INITIALIZED;
    if (!wfx) return E_POINTER_;
    if (shareMode == kShareExclusive) return AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED;
    if (shareMode != kShareShared || (flags & ~kKnownStreamFlags) != 0 || bufferHns < 0) return E_INVALIDARG_;
    if (flags & kFlagLoopback) return AUDCLNT_E_WRONG_ENDPOINT_TYPE;  // no loopback capture here
    Format f;
    if (!ReadFormat(wfx, f)) return AUDCLNT_E_UNSUPPORTED_FORMAT;
    if (!IsMixFormat(f) && !(flags & kFlagAutoConvertPcm)) return AUDCLNT_E_UNSUPPORTED_FORMAT;

    const uint32_t periodFrames = static_cast<uint32_t>(static_cast<int64_t>(f.rate) * kDefaultPeriodHns / 10000000);
    int64_t frames = (bufferHns * f.rate + 9999999) / 10000000;
    frames = std::max<int64_t>(frames, periodFrames);
    frames = std::min<int64_t>(frames, 2 * static_cast<int64_t>(f.rate));  // two seconds at most
    c->format = f;
    c->outFormat = f.sample == Sample::S16 ? P::SampleFormat::S16 : P::SampleFormat::F32;
    c->bufferFrames = static_cast<uint32_t>(frames);
    c->ring.assign(static_cast<size_t>(c->bufferFrames) * f.blockAlign, 0);
    c->staging.assign(c->ring.size(), 0);
    c->eventMode = (flags & kFlagEventCallback) != 0;

    P::AudioSpec spec;
    spec.freq = static_cast<int>(f.rate);
    spec.channels = static_cast<int>(f.channels);
    spec.format = c->outFormat;
    spec.frames = static_cast<int>(periodFrames);
    spec.callback = &AudioClient::Pull;
    spec.user = c;
    std::string err;
    c->output = OpenOutput(spec, err);
    if (!c->output) {
        std::fprintf(stderr, "okay-winrun: the sound output did not open (%s)\n", err.c_str());
        return AUDCLNT_E_ENDPOINT_CREATE_FAILED;
    }
    c->initialized = true;
    static std::once_flag said;  // one line per run, so a user can see that the program's sound has somewhere to go
    std::call_once(said, [&] {
        std::fprintf(stderr, "okay-winrun: sound output opened (%u Hz, %u channels, %s, %s)\n", f.rate, f.channels,
                     c->outFormat == P::SampleFormat::S16 ? "16-bit" : "float",
                     OutputMode() == Output::Null ? "null device" : "platform audio");
    });
    return S_OK_;
}

int32_t WINAPI ClientGetBufferSize(AudioClient* c, uint32_t* out) {
    if (!out) return E_POINTER_;
    std::lock_guard<std::mutex> g(c->lock);
    if (!c->initialized) return AUDCLNT_E_NOT_INITIALIZED;
    *out = c->bufferFrames;
    return S_OK_;
}

int32_t WINAPI ClientGetStreamLatency(AudioClient* c, int64_t* out) {
    if (!out) return E_POINTER_;
    std::lock_guard<std::mutex> g(c->lock);
    if (!c->initialized) return AUDCLNT_E_NOT_INITIALIZED;
    *out = kDefaultPeriodHns;  // the output plays one period at a time
    return S_OK_;
}

int32_t WINAPI ClientGetCurrentPadding(AudioClient* c, uint32_t* out) {
    if (!out) return E_POINTER_;
    std::lock_guard<std::mutex> g(c->lock);
    if (!c->initialized) return AUDCLNT_E_NOT_INITIALIZED;
    *out = c->padding;
    return S_OK_;
}

int32_t WINAPI ClientIsFormatSupported(AudioClient*, uint32_t shareMode, const void* wfx, void** closest) {
    if (!wfx) return E_POINTER_;
    if (shareMode == kShareExclusive) {
        if (closest) *closest = nullptr;
        return AUDCLNT_E_UNSUPPORTED_FORMAT;
    }
    if (shareMode != kShareShared) return E_INVALIDARG_;
    if (!closest) return E_POINTER_;
    *closest = nullptr;
    Format f;
    if (!ReadFormat(wfx, f)) return AUDCLNT_E_UNSUPPORTED_FORMAT;
    if (IsMixFormat(f)) return S_OK_;
    *closest = NewMixFormat();  // the nearest format the engine takes without conversion
    return S_FALSE_;
}

int32_t WINAPI ClientGetMixFormat(AudioClient*, void** out) {
    if (!out) return E_POINTER_;
    *out = NewMixFormat();
    return S_OK_;
}

int32_t WINAPI ClientGetDevicePeriod(AudioClient*, int64_t* defaultPeriod, int64_t* minimumPeriod) {
    if (!defaultPeriod && !minimumPeriod) return E_POINTER_;
    if (defaultPeriod) *defaultPeriod = kDefaultPeriodHns;
    if (minimumPeriod) *minimumPeriod = kMinimumPeriodHns;
    return S_OK_;
}

int32_t WINAPI ClientStart(AudioClient* c) {
    std::lock_guard<std::mutex> g(c->lock);
    if (!c->initialized) return AUDCLNT_E_NOT_INITIALIZED;
    if (c->running) return AUDCLNT_E_NOT_STOPPED;
    if (c->eventMode && !c->event) return AUDCLNT_E_EVENTHANDLE_NOT_SET;
    c->running = true;
    c->output->Pause(false);
    return S_OK_;
}

int32_t WINAPI ClientStop(AudioClient* c) {
    std::lock_guard<std::mutex> g(c->lock);
    if (!c->initialized) return AUDCLNT_E_NOT_INITIALIZED;
    if (!c->running) return S_FALSE_;
    c->running = false;
    c->output->Pause(true);  // the frames not played yet stay (Reset drops them)
    return S_OK_;
}

int32_t WINAPI ClientReset(AudioClient* c) {
    std::lock_guard<std::mutex> g(c->lock);
    if (!c->initialized) return AUDCLNT_E_NOT_INITIALIZED;
    if (c->running) return AUDCLNT_E_NOT_STOPPED;
    if (c->pending) return AUDCLNT_E_BUFFER_OPERATION_PENDING;
    c->padding = c->readFrame = c->writeFrame = 0;
    return S_OK_;
}

int32_t WINAPI ClientSetEventHandle(AudioClient* c, void* handle) {
    std::lock_guard<std::mutex> g(c->lock);
    if (!c->initialized) return AUDCLNT_E_NOT_INITIALIZED;
    if (!c->eventMode) return AUDCLNT_E_EVENTHANDLE_NOT_EXPECTED;
    std::shared_ptr<KernelObject> e = handle ? EventObjectOf(handle) : nullptr;
    if (!e) return E_INVALIDARG_;
    c->event = e;
    return S_OK_;
}

int32_t WINAPI ClientGetService(AudioClient* c, const Guid* iid, void** out);

const void* const kClientVtbl[] = {
    OKAY_IUNKNOWN,
    reinterpret_cast<const void*>(&ClientInitialize),
    reinterpret_cast<const void*>(&ClientGetBufferSize),
    reinterpret_cast<const void*>(&ClientGetStreamLatency),
    reinterpret_cast<const void*>(&ClientGetCurrentPadding),
    reinterpret_cast<const void*>(&ClientIsFormatSupported),
    reinterpret_cast<const void*>(&ClientGetMixFormat),
    reinterpret_cast<const void*>(&ClientGetDevicePeriod),
    reinterpret_cast<const void*>(&ClientStart),
    reinterpret_cast<const void*>(&ClientStop),
    reinterpret_cast<const void*>(&ClientReset),
    reinterpret_cast<const void*>(&ClientSetEventHandle),
    reinterpret_cast<const void*>(&ClientGetService),
};
const Guid* const kClientIids[] = {&kIID_IAudioClient, nullptr};

// ---- IAudioRenderClient: holds a reference to its client ----
struct RenderClient : ComObject {
    AudioClient* client = nullptr;
};

int32_t WINAPI RenderGetBuffer(RenderClient* r, uint32_t frames, uint8_t** data) {
    if (!data) return E_POINTER_;
    AudioClient* c = r->client;
    std::lock_guard<std::mutex> g(c->lock);
    *data = nullptr;
    if (c->pending) return AUDCLNT_E_OUT_OF_ORDER;
    if (frames > c->bufferFrames - c->padding) return AUDCLNT_E_BUFFER_TOO_LARGE;
    c->pending = true;
    c->pendingFrames = frames;
    if (frames) *data = c->staging.data();  // copied into the ring at ReleaseBuffer (the ring may wrap)
    return S_OK_;
}

int32_t WINAPI RenderReleaseBuffer(RenderClient* r, uint32_t frames, uint32_t flags) {
    AudioClient* c = r->client;
    std::lock_guard<std::mutex> g(c->lock);
    if (flags & ~kBufferFlagSilent) return E_INVALIDARG_;
    if (!c->pending) return frames == 0 ? S_OK_ : AUDCLNT_E_OUT_OF_ORDER;  // releasing nothing is no error (as under Wine)
    if (frames > c->pendingFrames) {
        c->pending = false;
        return AUDCLNT_E_INVALID_SIZE;
    }
    const uint32_t block = c->format.blockAlign;
    for (uint32_t i = 0; i < frames; ++i) {
        uint8_t* to = c->ring.data() + static_cast<size_t>((c->writeFrame + i) % c->bufferFrames) * block;
        if (flags & kBufferFlagSilent) {
            // Silence: zero, except unsigned 8-bit PCM, whose middle value is 128.
            std::memset(to, c->format.sample == Sample::U8 ? 0x80 : 0, block);
        } else {
            std::memcpy(to, c->staging.data() + static_cast<size_t>(i) * block, block);
        }
    }
    c->writeFrame = (c->writeFrame + frames) % c->bufferFrames;
    c->padding += frames;
    c->pending = false;
    return S_OK_;
}

const void* const kRenderVtbl[] = {
    OKAY_IUNKNOWN,
    reinterpret_cast<const void*>(&RenderGetBuffer),
    reinterpret_cast<const void*>(&RenderReleaseBuffer),
};
const Guid* const kRenderIids[] = {&kIID_IAudioRenderClient, nullptr};

int32_t WINAPI ClientGetService(AudioClient* c, const Guid* iid, void** out) {
    if (!out) return E_POINTER_;
    *out = nullptr;
    if (!iid) return E_POINTER_;
    {
        std::lock_guard<std::mutex> g(c->lock);
        if (!c->initialized) return AUDCLNT_E_NOT_INITIALIZED;
    }
    if (*iid == kIID_IAudioCaptureClient) return AUDCLNT_E_WRONG_ENDPOINT_TYPE;
    if (!(*iid == kIID_IAudioRenderClient)) return E_NOINTERFACE_;
    auto* r = NewComObject<RenderClient>(kRenderVtbl, kRenderIids);
    ComAddRef(c);
    r->client = c;
    r->destroy = [](ComObject* p) {
        auto* self = static_cast<RenderClient*>(p);
        ComRelease(self->client);
        delete self;
    };
    *out = r;
    return S_OK_;
}

// ---- IPropertyStore (read only): the endpoint's names ----
struct PropertyStore : ComObject {};

const PropertyKey kKeys[] = {{kDeviceKeys, 14}, {kDeviceKeys, 2}, {kInterfaceKeys, 2}};
const char16_t* const kValues[] = {kDeviceName, kDeviceDesc, kInterfaceName};
constexpr uint32_t kKeyCount = sizeof(kKeys) / sizeof(kKeys[0]);

int32_t WINAPI StoreGetCount(PropertyStore*, uint32_t* out) {
    if (!out) return E_POINTER_;
    *out = kKeyCount;
    return S_OK_;
}
int32_t WINAPI StoreGetAt(PropertyStore*, uint32_t index, PropertyKey* key) {
    if (!key) return E_POINTER_;
    if (index >= kKeyCount) return E_INVALIDARG_;
    *key = kKeys[index];
    return S_OK_;
}
int32_t WINAPI StoreGetValue(PropertyStore*, const PropertyKey* key, uint8_t* pv) {
    if (!key || !pv) return E_POINTER_;
    std::memset(pv, 0, 24);  // a property the store does not have is VT_EMPTY, with S_OK (documented)
    for (uint32_t i = 0; i < kKeyCount; ++i)
        if (kKeys[i].fmtid == key->fmtid && kKeys[i].pid == key->pid) PropVariantSetString(pv, kValues[i]);
    return S_OK_;
}
int32_t WINAPI StoreSetValue(PropertyStore*, const PropertyKey*, const uint8_t*) { return STG_E_ACCESSDENIED_; }
int32_t WINAPI StoreCommit(PropertyStore*) { return STG_E_ACCESSDENIED_; }

const void* const kStoreVtbl[] = {
    OKAY_IUNKNOWN,
    reinterpret_cast<const void*>(&StoreGetCount),
    reinterpret_cast<const void*>(&StoreGetAt),
    reinterpret_cast<const void*>(&StoreGetValue),
    reinterpret_cast<const void*>(&StoreSetValue),
    reinterpret_cast<const void*>(&StoreCommit),
};
const Guid* const kStoreIids[] = {&kIID_IPropertyStore, nullptr};

// ---- IMMDevice: the one render endpoint ----
struct Device : ComObject {};

int32_t WINAPI DeviceActivate(Device*, const Guid* iid, uint32_t /*context*/, const void* /*params*/, void** out) {
    if (!out) return E_POINTER_;
    *out = nullptr;
    if (!iid) return E_POINTER_;
    if (!(*iid == kIID_IAudioClient)) return E_NOINTERFACE_;
    return Hand(NewComObject<AudioClient>(kClientVtbl, kClientIids), *iid, out);
}
int32_t WINAPI DeviceOpenPropertyStore(Device*, uint32_t access, void** out) {
    if (!out) return E_POINTER_;
    *out = nullptr;
    if (access != kStgmRead) return E_ACCESSDENIED_;
    return Hand(NewComObject<PropertyStore>(kStoreVtbl, kStoreIids), kIID_IPropertyStore, out);
}
int32_t WINAPI DeviceGetId(Device*, char16_t** out) {
    if (!out) return E_POINTER_;
    *out = static_cast<char16_t*>(ComTaskAlloc(sizeof kDeviceId));
    std::memcpy(*out, kDeviceId, sizeof kDeviceId);
    return S_OK_;
}
int32_t WINAPI DeviceGetState(Device*, uint32_t* out) {
    if (!out) return E_POINTER_;
    *out = kDeviceStateActive;
    return S_OK_;
}

const void* const kDeviceVtbl[] = {
    OKAY_IUNKNOWN,
    reinterpret_cast<const void*>(&DeviceActivate),
    reinterpret_cast<const void*>(&DeviceOpenPropertyStore),
    reinterpret_cast<const void*>(&DeviceGetId),
    reinterpret_cast<const void*>(&DeviceGetState),
};
const Guid* const kDeviceIids[] = {&kIID_IMMDevice, nullptr};

int32_t NewDevice(void** out) { return Hand(NewComObject<Device>(kDeviceVtbl, kDeviceIids), kIID_IMMDevice, out); }

// ---- IMMDeviceCollection: none or the one endpoint ----
struct Collection : ComObject {
    uint32_t count = 0;
};

int32_t WINAPI CollectionGetCount(Collection* c, uint32_t* out) {
    if (!out) return E_POINTER_;
    *out = c->count;
    return S_OK_;
}
int32_t WINAPI CollectionItem(Collection* c, uint32_t index, void** out) {
    if (!out) return E_POINTER_;
    *out = nullptr;
    if (index >= c->count) return E_INVALIDARG_;
    return NewDevice(out);
}

const void* const kCollectionVtbl[] = {
    OKAY_IUNKNOWN,
    reinterpret_cast<const void*>(&CollectionGetCount),
    reinterpret_cast<const void*>(&CollectionItem),
};
const Guid* const kCollectionIids[] = {&kIID_IMMDeviceCollection, nullptr};

// ---- IMMDeviceEnumerator ----
struct Enumerator : ComObject {
    std::mutex lock;
    std::vector<void*> clients;  // registered notification clients (never called: the endpoint never changes)
};

int32_t WINAPI EnumEndpoints(Enumerator*, uint32_t flow, uint32_t stateMask, void** out) {
    if (!out) return E_POINTER_;
    *out = nullptr;
    if (flow > eAll || stateMask == 0 || (stateMask & ~kDeviceStateMaskAll) != 0) return E_INVALIDARG_;
    auto* c = NewComObject<Collection>(kCollectionVtbl, kCollectionIids);
    c->count = (flow != eCapture && (stateMask & kDeviceStateActive) && RenderEndpointPresent()) ? 1 : 0;
    return Hand(c, kIID_IMMDeviceCollection, out);
}
int32_t WINAPI EnumDefaultEndpoint(Enumerator*, uint32_t flow, uint32_t role, void** out) {
    if (!out) return E_POINTER_;
    *out = nullptr;
    if (flow >= eAll || role >= kRoleCount) return E_INVALIDARG_;
    if (flow == eCapture || !RenderEndpointPresent()) return E_NOTFOUND_;
    return NewDevice(out);
}
int32_t WINAPI EnumGetDevice(Enumerator*, const char16_t* id, void** out) {
    if (!out || !id) return E_POINTER_;
    *out = nullptr;
    size_t n = 0;
    while (id[n] && kDeviceId[n] && id[n] == kDeviceId[n]) ++n;
    if (id[n] != kDeviceId[n] || !RenderEndpointPresent()) return E_NOTFOUND_;
    return NewDevice(out);
}
int32_t WINAPI EnumRegister(Enumerator* e, void* client) {
    if (!client) return E_POINTER_;
    std::lock_guard<std::mutex> g(e->lock);
    e->clients.push_back(client);
    return S_OK_;
}
int32_t WINAPI EnumUnregister(Enumerator* e, void* client) {
    if (!client) return E_POINTER_;
    std::lock_guard<std::mutex> g(e->lock);
    auto it = std::find(e->clients.begin(), e->clients.end(), client);
    if (it == e->clients.end()) return E_NOTFOUND_;
    e->clients.erase(it);
    return S_OK_;
}

const void* const kEnumeratorVtbl[] = {
    OKAY_IUNKNOWN,
    reinterpret_cast<const void*>(&EnumEndpoints),
    reinterpret_cast<const void*>(&EnumDefaultEndpoint),
    reinterpret_cast<const void*>(&EnumGetDevice),
    reinterpret_cast<const void*>(&EnumRegister),
    reinterpret_cast<const void*>(&EnumUnregister),
};
const Guid* const kEnumeratorIids[] = {&kIID_IMMDeviceEnumerator, nullptr};

int32_t CreateEnumerator(const Guid& iid, void** out) {
    return Hand(NewComObject<Enumerator>(kEnumeratorVtbl, kEnumeratorIids), iid, out);
}
const ComClass gEnumeratorClass(&kCLSID_MMDeviceEnumerator, &CreateEnumerator);

#undef OKAY_IUNKNOWN

}  // namespace
}  // namespace okaywinrun
