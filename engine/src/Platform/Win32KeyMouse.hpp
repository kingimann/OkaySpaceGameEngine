#pragma once
// The keyboard and mouse messages of the own Windows backend's window procedure, as pure functions (no Windows headers;
// tested on Linux by tests/test_platform_win32_pure.cpp with made-up messages):
//   * KeyEvent: WM_KEYDOWN / WM_KEYUP / WM_SYSKEYDOWN / WM_SYSKEYUP to a KeyDown / KeyUp event, and the held-key table.
//   * ButtonEvent: the left, right, middle and both side-button messages to MouseButtonDown / MouseButtonUp and the
//     held-button mask.
//   * WheelEvent: WM_MOUSEWHEEL / WM_MOUSEHWHEEL to MouseWheel in notches.
//   * ReleaseOnFocusMessage / ReleaseButtonsOnCapture: when everything held must be let go (the focus left our windows,
//     the application was deactivated, another window took the mouse capture).
//   * MouseMove: what a WM_MOUSEMOVE means in normal and in relative (locked) mode, focused or not.
// Backend::IsKeyDown and MouseState answer from the HeldInput table these fill, never from GetAsyncKeyState (which reads
// the keyboard whichever program has the focus).
//
// Written from Microsoft's documentation of the keyboard input messages ("Keystroke Message Flags": lParam bits 16-23 scan
// code, bit 24 extended key, bit 30 previous key state, bit 31 transition), WM_KILLFOCUS (wParam: the window receiving
// the focus), WM_ACTIVATEAPP (wParam FALSE: another application's window is being activated), WM_CAPTURECHANGED (lParam:
// the window gaining the capture), WM_XBUTTONDOWN (HIWORD(wParam): XBUTTON1 = 1, XBUTTON2 = 2), WM_MOUSEWHEEL and
// WM_MOUSEHWHEEL (HIWORD(wParam) signed, WHEEL_DELTA = 120 per notch; positive = away from the user / to the right) and
// MapVirtualKey (MAPVK_VK_TO_VSC_EX: 0xE0 in the high byte for an extended key). Message numbers from WinUser.h's
// documented values. Our own code.
#include "HeldInput.hpp"
#include "Win32Keys.hpp"
#include <cstdint>

namespace okay::platform::win32kbm {

constexpr uint32_t kWmKillFocus = 0x0008, kWmActivateApp = 0x001C;
constexpr uint32_t kWmKeyDown = 0x0100, kWmKeyUp = 0x0101, kWmChar = 0x0102, kWmSysKeyDown = 0x0104, kWmSysKeyUp = 0x0105,
                   kWmSysChar = 0x0106;
constexpr uint32_t kWmMouseMove = 0x0200, kWmLButtonDown = 0x0201, kWmLButtonUp = 0x0202, kWmRButtonDown = 0x0204,
                   kWmRButtonUp = 0x0205, kWmMButtonDown = 0x0207, kWmMButtonUp = 0x0208, kWmMouseWheel = 0x020A,
                   kWmXButtonDown = 0x020B, kWmXButtonUp = 0x020C, kWmMouseHWheel = 0x020E, kWmCaptureChanged = 0x0215;
constexpr int kWheelDelta = 120;

inline bool IsKeyMessage(uint32_t m) { return m == kWmKeyDown || m == kWmKeyUp || m == kWmSysKeyDown || m == kWmSysKeyUp; }
inline bool IsKeyDownMessage(uint32_t m) { return m == kWmKeyDown || m == kWmSysKeyDown; }

/// The scan code and extended flag of a key message. Input injected with only a virtual-key code (some on-screen keyboards
/// and remapping tools) has scan code 0 in lParam: then `vkScanEx` is used, the caller's MapVirtualKey(vk,
/// MAPVK_VK_TO_VSC_EX) answer (0xE0xx = extended).
inline void ScanOf(int64_t lParam, unsigned vkScanEx, int& scan, bool& ext) {
    scan = (int)((lParam >> 16) & 0xFF);
    ext = (lParam & (1 << 24)) != 0;
    if (scan == 0 && vkScanEx != 0) {
        scan = (int)(vkScanEx & 0xFF);
        ext = (vkScanEx & 0xFF00u) == 0xE000u || (vkScanEx & 0xFF00u) == 0xE100u;
    }
}

/// A key message as an event (`base` carries the window, time and mods), with the held table updated. A key-down is a
/// repeat only when Windows says the key was already down (lParam bit 30) AND our table holds it: a key that was held
/// while another program had the focus counts as a fresh press when its first message reaches us.
inline Event KeyEvent(HeldInput& held, uint32_t msg, int scan, bool ext, int64_t lParam, const Event& base) {
    Event e = base;
    const bool down = IsKeyDownMessage(msg);
    e.type = down ? EventType::KeyDown : EventType::KeyUp;
    e.key = win32keys::KeyFromScan(scan, ext);
    const bool was = held.SetKey(e.key, down);
    e.repeat = down && was && (lParam & (1 << 30)) != 0;
    return e;
}

/// Which mouse button a button message is about, and whether it went down. False for any other message.
inline bool ButtonOf(uint32_t msg, uint64_t wParam, int& button, bool& down) {
    switch (msg) {
    case kWmLButtonDown: button = MouseLeft; down = true; return true;
    case kWmLButtonUp: button = MouseLeft; down = false; return true;
    case kWmRButtonDown: button = MouseRight; down = true; return true;
    case kWmRButtonUp: button = MouseRight; down = false; return true;
    case kWmMButtonDown: button = MouseMiddle; down = true; return true;
    case kWmMButtonUp: button = MouseMiddle; down = false; return true;
    case kWmXButtonDown: case kWmXButtonUp: {
        const unsigned which = (unsigned)((wParam >> 16) & 0xFFFF);
        if (which != 1 && which != 2) return false;
        button = which == 1 ? MouseX1 : MouseX2;
        down = msg == kWmXButtonDown;
        return true;
    }
    default: return false;
    }
}

/// A button message as an event (x, y from lParam, client pixels), with the held mask updated. `clicks` is left for the
/// caller (ClickCounter). Returns false for a message that is not a button message.
inline bool ButtonEvent(HeldInput& held, uint32_t msg, uint64_t wParam, int64_t lParam, const Event& base, Event& out) {
    int button = 0; bool down = false;
    if (!ButtonOf(msg, wParam, button, down)) return false;
    out = base;
    out.type = down ? EventType::MouseButtonDown : EventType::MouseButtonUp;
    out.button = button;
    out.x = (int16_t)(lParam & 0xFFFF);
    out.y = (int16_t)((lParam >> 16) & 0xFFFF);
    held.SetButton(button, down);
    return true;
}

/// A wheel message as a MouseWheel event in notches (+y = away from the user, +x = to the right). False for others.
inline bool WheelEvent(uint32_t msg, uint64_t wParam, const Event& base, Event& out) {
    if (msg != kWmMouseWheel && msg != kWmMouseHWheel) return false;
    out = base;
    out.type = EventType::MouseWheel;
    const float notches = (float)(int16_t)((wParam >> 16) & 0xFFFF) / (float)kWheelDelta;
    if (msg == kWmMouseWheel) out.wheelY = notches; else out.wheelX = notches;
    return true;
}

/// Whether this message means the keyboard left us, so every held key and button must be released: WM_KILLFOCUS when
/// the window getting the focus is not one of ours (`otherIsOurs`), WM_ACTIVATEAPP with wParam FALSE.
inline bool ReleaseOnFocusMessage(uint32_t msg, uint64_t wParam, bool otherIsOurs) {
    if (msg == kWmKillFocus) return !otherIsOurs;
    if (msg == kWmActivateApp) return wParam == 0;
    return false;
}

/// Whether this message means the held mouse buttons will get no button-up: WM_CAPTURECHANGED to a window that is not
/// `self` (another window took the capture). Our own ReleaseCapture, made only once no button is held, releases nothing.
inline bool ReleaseButtonsOnCapture(uint32_t msg, uint64_t newCapture, uint64_t self) {
    return msg == kWmCaptureChanged && newCapture != self;
}

/// What one WM_MOUSEMOVE at client (x, y) means. Relative (locked) mode works by putting the pointer back at the client
/// centre (cx, cy) after every move, so the move away from the centre is the motion; that is only done while our window
/// is the foreground one: a pointer passing over an unfocused game must not turn its camera, and must never be pulled to
/// the middle of another program's window.
struct Move {
    bool emit = false;        // queue a MouseMove event
    int dx = 0, dy = 0;       // its motion
    bool recentre = false;    // put the pointer back at the centre of this window
    bool accumulate = false;  // add the motion to what RelativeMouseState returns
};
inline Move MouseMove(bool relative, bool focused, int x, int y, int cx, int cy, int lastX, int lastY) {
    Move m;
    if (relative && focused) {
        if (x == cx && y == cy) return m;   // our own re-centring
        m.emit = true; m.dx = x - cx; m.dy = y - cy; m.recentre = true; m.accumulate = true;
        return m;
    }
    m.emit = true; m.dx = x - lastX; m.dy = y - lastY;
    m.accumulate = !relative;   // relative but unfocused: the game does not look around
    return m;
}

} // namespace okay::platform::win32kbm
