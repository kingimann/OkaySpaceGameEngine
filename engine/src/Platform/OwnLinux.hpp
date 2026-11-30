#pragma once
// Private to the own Linux backend: the three parts (X11/GLX, ALSA, evdev) and
// the few test hooks. Nothing here is public API.
#include "okay/Platform/Platform.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace okay::platform::own {

// ---- X11 / GLX, loaded with dlopen ---------------------------------------------
// One connection to the X server. Windows made through it share its event queue.
class X11System {
public:
    virtual ~X11System() = default;
    /// Connect (honours $DISPLAY). Null with `err` set when libX11 is missing,
    /// there is no display, or this build had no X11 headers.
    static std::unique_ptr<X11System> Open(std::string& err);

    virtual std::unique_ptr<Window> MakeWindow(const WindowDesc& d, std::string& err) = 0;
    virtual bool PollEvent(Event& out) = 0;
    /// The display connection's socket (XConnectionNumber), for poll(); -1 when there is none.
    virtual int ConnectionFd() const { return -1; }
    virtual void* GLProcAddress(const char* name) = 0;
    virtual void ReleaseCurrent() = 0;
    virtual GLCurrent CurrentGL() = 0;                  // glXGetCurrentContext / glXGetCurrentDrawable
    virtual bool RestoreGL(const GLCurrent& s) = 0;     // glXMakeCurrent with them (a null context releases)
    virtual void StartTextInput() = 0;
    virtual void StopTextInput() = 0;
    virtual bool IsKeyDown(Key k) = 0;
    virtual uint32_t KeyboardFocusWindowId() = 0;
    virtual uint32_t MouseFocusWindowId() = 0;
    virtual void* NativeHandleFromId(uint32_t id) = 0;
    virtual uint32_t MouseState(int* x, int* y) = 0;
    virtual bool GlobalMouseState(int* x, int* y, uint32_t* buttons) = 0;
    /// The modifier keys and locks held now (Mod bits), from the key-and-button mask XQueryPointer reports.
    virtual uint32_t ModState() = 0;
    virtual bool SetRelativeMouse(bool on) = 0;
    virtual bool IsRelativeMouse() const = 0;
    virtual void ShowCursor(bool show) = 0;
    virtual void WarpMouse(Window* w, int x, int y) = 0;
    virtual uint32_t RelativeMouseState(int* dx, int* dy) = 0;
    virtual Key KeyForChar(char c) = 0;
    virtual bool IsCursorShown() = 0;
    virtual bool SetCursorShape(CursorShape shape) = 0;
    virtual bool SetClipboardText(const std::string& t) = 0;
    virtual std::string GetClipboardText() = 0;
    /// Monitors (RandR 1.5; the X screen without it), primary first, and the video modes of one, current first.
    virtual std::vector<DisplayInfo> Displays() = 0;
    virtual std::vector<DisplayMode> DisplayModes(int index) = 0;
    /// Test hook: the window's current pixels as RGBA8 (XGetImage), top row first.
    virtual bool GrabWindow(Window& w, std::vector<uint8_t>& rgba, int& width, int& height) = 0;
};

// ---- ALSA, loaded with dlopen ----------------------------------------------------
/// `device` null = $OKAY_ALSA_DEVICE or "default". Null result: `err` says why.
std::unique_ptr<AudioDevice> OpenAlsa(const AudioSpec& want, bool capture, const char* device,
                                      AudioSpec* got, std::string& err);
int AlsaDeviceCount(bool capture);
std::string AlsaDeviceName(int index, bool capture);

/// Test hook: RGBA8 pixels of a window made by the own backend `b` (false for other backends).
bool GrabWindowPixels(Backend& b, Window& w, std::vector<uint8_t>& rgba, int& width, int& height);

// ---- evdev game controllers ----------------------------------------------------------
int EvdevGamepadCount();                 // /dev/input/event* nodes that look like gamepads
std::string EvdevGamepadPath(int index);
std::unique_ptr<Gamepad> OpenEvdevGamepad(int index);

/// What a controller reports, so the mapping can be tested with no device.
struct EvdevAbsRange { int min = 0, max = 0; bool present = false; };
struct EvdevCaps {
    EvdevAbsRange abs[64];               // indexed by ABS_* code
    bool hasTriggerButtons = false;      // BTN_TL2 / BTN_TR2 stand in for the triggers
    bool canRumble = false;
    // Who it is (EVIOCGID's struct input_id, EVIOCGUNIQ), OkayInput stage 2. 0 / "" when not known.
    uint16_t bustype = 0, vendor = 0, product = 0, version = 0;
    std::string uniq;                    // the serial (a Bluetooth pad reports its address here)
};
/// The kernel's bus type (BUS_USB 0x03, BUS_BLUETOOTH 0x05, BUS_VIRTUAL 0x06, from linux/input.h) as Gamepad::Bus().
inline int EvdevBus(uint16_t bustype) { return bustype == 0x03 ? 1 : bustype == 0x05 ? 2 : bustype == 0x06 ? 4 : 0; }
/// Test hook: a gamepad that reads struct input_event records from `fd` (a pipe).
/// Takes ownership of the fd.
std::unique_ptr<Gamepad> OpenEvdevFromFd(int fd, const EvdevCaps& caps, const char* name);
/// Poll hotplug: appends GamepadAdded / GamepadRemoved for devices that appeared
/// or went away since the last call (at most once a second), for open pads too.
void EvdevPollHotplug(std::vector<Event>& out);

} // namespace okay::platform::own
