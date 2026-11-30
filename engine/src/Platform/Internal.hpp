#pragma once
// Private to okay_platform: the backend factories (defined only when compiled in).
#include "okay/Platform/Platform.hpp"
#include <memory>
#include <string>

namespace okay::platform {
std::unique_ptr<Backend> CreateOwnBackend();    // OwnLinux.cpp / OwnWin32.cpp / WebBackend.cpp (OKAY_PLATFORM_HAVE_OWN)

/// The WakeWait flag every backend shares (BackendWait.cpp): NoteWake sets it, TakeWake reads and clears it. A backend whose
/// WaitEvents blocks in the system also gets a system wake (a pipe write, an event handle) from its own WakeWait.
void NoteWake();
bool TakeWake();

// NullAudio.cpp: the null audio device, for machines with no sound card (CI runners, servers).
/// True when OKAY_AUDIO_DEVICE=null: every backend's OpenAudio then opens OpenNullAudio, and lists one device, "null".
bool NullAudioRequested();
/// A device that plays into nowhere and records silence at the spec's real rate (callback or queue mode).
std::unique_ptr<AudioDevice> OpenNullAudio(const AudioSpec& want, bool capture, AudioSpec* got, std::string& err);

#ifdef _WIN32
namespace own {   // OwnWin32Audio.cpp (WASAPI)
std::unique_ptr<AudioDevice> OpenWasapi(const AudioSpec& want, bool capture, const char* device, AudioSpec* got, std::string& err);
int WasapiDeviceCount(bool capture);
std::string WasapiDeviceName(int index, bool capture);

/// Non-XInput game controllers through Raw Input and HidP_* (OwnWin32Hid.cpp). Everything runs on the thread that
/// pumps window messages. Layout and value maths are in Win32Hid.hpp (tested on Linux).
class RawPads {
public:
    struct Change { bool added; int instanceId; int index; };   // index among the raw pads (for an added one)
    RawPads();
    ~RawPads();
    RawPads(const RawPads&) = delete;
    RawPads& operator=(const RawPads&) = delete;
    /// RegisterRawInputDevices for joysticks and game pads, delivered to `hwnd` even when it is not focused. Also lists the pads already plugged in.
    bool Register(void* hwnd);
    void OnInput(void* hRawInput);                      // WM_INPUT: lParam
    void OnDeviceChange(unsigned wParam, void* hDevice); // WM_INPUT_DEVICE_CHANGE
    int Count() const;
    bool PopChange(Change& c);
    std::unique_ptr<Gamepad> Open(int index);           // index among the raw pads, 0..Count()-1
    /// The XInput devices ("IG_" in the path) Raw Input lists: they are read through XInput, but their vendor / product
    /// ids, product string and path come from here (OkayInput stage 2, Win32PadIdentity.hpp pairs them with XInput slots).
    struct XDeviceChange { bool added = false; uint64_t key = 0; uint16_t vid = 0, pid = 0; int bus = 0; std::string name, path; };
    bool PopXInputDevice(XDeviceChange& c);
    struct Impl;
private:
    Impl* m;
};
} // namespace own
#endif
} // namespace okay::platform
