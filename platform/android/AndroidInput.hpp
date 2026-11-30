#pragma once
// Android input as pure functions (no NDK headers, so the tests run on Linux): key codes to okay::platform::Key, the
// touch (motion event) action decoding, the gamepad buttons and axes, and the input sources.
//
// Written by us from Google's Android documentation: android.view.KeyEvent (the KEYCODE_* values), android.view.MotionEvent
// (ACTION_*, ACTION_MASK, ACTION_POINTER_INDEX_MASK / SHIFT, AXIS_*), android.view.InputDevice (SOURCE_*) and the NDK's
// <android/input.h> / <android/keycodes.h> reference. AndroidBackend.cpp static_asserts every value here against the NDK's
// own constants, so a wrong number fails the Android build.
#include "okay/Platform/Platform.hpp"
#include <cstdint>

namespace okay::android {

// ---- Key codes (android.view.KeyEvent) ---------------------------------------------------------------------------------
namespace keycode {
constexpr int Back = 4, N0 = 7, N9 = 16, DpadUp = 19, DpadDown = 20, DpadLeft = 21, DpadRight = 22, DpadCenter = 23;
constexpr int A = 29, Z = 54, Comma = 55, Period = 56, AltLeft = 57, AltRight = 58, ShiftLeft = 59, ShiftRight = 60;
constexpr int Tab = 61, Space = 62, Enter = 66, Del = 67, Grave = 68, Minus = 69, Equals = 70, LeftBracket = 71;
constexpr int RightBracket = 72, Backslash = 73, Semicolon = 74, Apostrophe = 75, Slash = 76, Menu = 82;
constexpr int PageUp = 92, PageDown = 93;
constexpr int ButtonA = 96, ButtonB = 97, ButtonC = 98, ButtonX = 99, ButtonY = 100, ButtonZ = 101;
constexpr int ButtonL1 = 102, ButtonR1 = 103, ButtonL2 = 104, ButtonR2 = 105, ButtonThumbL = 106, ButtonThumbR = 107;
constexpr int ButtonStart = 108, ButtonSelect = 109, ButtonMode = 110;
constexpr int Escape = 111, ForwardDel = 112, CtrlLeft = 113, CtrlRight = 114, CapsLock = 115, ScrollLock = 116;
constexpr int MetaLeft = 117, MetaRight = 118, Sysrq = 120, Break = 121, MoveHome = 122, MoveEnd = 123, Insert = 124;
constexpr int F1 = 131, F12 = 142, NumLock = 143, Numpad0 = 144, Numpad9 = 153;
constexpr int NumpadDivide = 154, NumpadMultiply = 155, NumpadSubtract = 156, NumpadAdd = 157, NumpadDot = 158, NumpadEnter = 160;
} // namespace keycode

/// The engine key for an Android key code (Key::Unknown for one the engine has no key for). The Back key is Escape, so a
/// game's pause menu and "back" work the same way as on the desktop; the gamepad buttons are not keys (GamepadButtonFor).
inline platform::Key KeyFor(int code) {
    using K = platform::Key;
    namespace kc = keycode;
    if (code >= kc::A && code <= kc::Z) return (K)((int)K::A + (code - kc::A));
    if (code == kc::N0) return K::N0;
    if (code > kc::N0 && code <= kc::N9) return (K)((int)K::N1 + (code - kc::N0 - 1));
    if (code >= kc::F1 && code <= kc::F12) return (K)((int)K::F1 + (code - kc::F1));
    if (code == kc::Numpad0) return K::Kp0;
    if (code > kc::Numpad0 && code <= kc::Numpad9) return (K)((int)K::Kp1 + (code - kc::Numpad0 - 1));
    switch (code) {
    case kc::Back: case kc::Escape: return K::Escape;
    case kc::DpadUp: return K::Up;
    case kc::DpadDown: return K::Down;
    case kc::DpadLeft: return K::Left;
    case kc::DpadRight: return K::Right;
    case kc::DpadCenter: case kc::Enter: return K::Return;
    case kc::Comma: return K::Comma;
    case kc::Period: return K::Period;
    case kc::AltLeft: return K::LAlt;
    case kc::AltRight: return K::RAlt;
    case kc::ShiftLeft: return K::LShift;
    case kc::ShiftRight: return K::RShift;
    case kc::Tab: return K::Tab;
    case kc::Space: return K::Space;
    case kc::Del: return K::Backspace;
    case kc::Grave: return K::Grave;
    case kc::Minus: return K::Minus;
    case kc::Equals: return K::Equals;
    case kc::LeftBracket: return K::LeftBracket;
    case kc::RightBracket: return K::RightBracket;
    case kc::Backslash: return K::Backslash;
    case kc::Semicolon: return K::Semicolon;
    case kc::Apostrophe: return K::Apostrophe;
    case kc::Slash: return K::Slash;
    case kc::Menu: return K::Application;
    case kc::PageUp: return K::PageUp;
    case kc::PageDown: return K::PageDown;
    case kc::ForwardDel: return K::Delete;
    case kc::CtrlLeft: return K::LCtrl;
    case kc::CtrlRight: return K::RCtrl;
    case kc::CapsLock: return K::CapsLock;
    case kc::ScrollLock: return K::ScrollLock;
    case kc::MetaLeft: return K::LGui;
    case kc::MetaRight: return K::RGui;
    case kc::Sysrq: return K::PrintScreen;
    case kc::Break: return K::Pause;
    case kc::MoveHome: return K::Home;
    case kc::MoveEnd: return K::End;
    case kc::Insert: return K::Insert;
    case kc::NumLock: return K::NumLock;
    case kc::NumpadDivide: return K::KpDivide;
    case kc::NumpadMultiply: return K::KpMultiply;
    case kc::NumpadSubtract: return K::KpMinus;
    case kc::NumpadAdd: return K::KpPlus;
    case kc::NumpadDot: return K::KpPeriod;
    case kc::NumpadEnter: return K::KpEnter;
    default: return K::Unknown;
    }
}

/// The gamepad button for a key code from a gamepad (false when it is not one). The d-pad keys count as the d-pad: most
/// pads send them as keys, some as the hat axes (PadState::SetHat).
inline bool GamepadButtonFor(int code, platform::GamepadButton& out) {
    using B = platform::GamepadButton;
    namespace kc = keycode;
    switch (code) {
    case kc::ButtonA: out = B::A; return true;
    case kc::ButtonB: out = B::B; return true;
    case kc::ButtonX: out = B::X; return true;
    case kc::ButtonY: out = B::Y; return true;
    case kc::ButtonL1: out = B::LeftShoulder; return true;
    case kc::ButtonR1: out = B::RightShoulder; return true;
    case kc::ButtonThumbL: out = B::LeftStick; return true;
    case kc::ButtonThumbR: out = B::RightStick; return true;
    case kc::ButtonStart: out = B::Start; return true;
    case kc::ButtonSelect: out = B::Back; return true;
    case kc::ButtonMode: out = B::Guide; return true;
    case kc::DpadUp: out = B::DpadUp; return true;
    case kc::DpadDown: out = B::DpadDown; return true;
    case kc::DpadLeft: out = B::DpadLeft; return true;
    case kc::DpadRight: out = B::DpadRight; return true;
    default: return false;
    }
}

/// Meta state bits (KeyEvent.META_*) to the engine's Mod bits.
namespace meta {
constexpr uint32_t Alt = 0x02, Shift = 0x01, Ctrl = 0x1000, MetaKey = 0x10000, CapsLock = 0x100000, NumLock = 0x200000;
}
inline uint32_t ModsFor(uint32_t metaState) {
    uint32_t m = 0;
    if (metaState & meta::Shift) m |= platform::ModShift;
    if (metaState & meta::Ctrl) m |= platform::ModCtrl;
    if (metaState & meta::Alt) m |= platform::ModAlt;
    if (metaState & meta::MetaKey) m |= platform::ModGui;
    if (metaState & meta::CapsLock) m |= platform::ModCaps;
    if (metaState & meta::NumLock) m |= platform::ModNum;
    return m;
}

// ---- Input sources (android.view.InputDevice.SOURCE_*) -------------------------------------------------------------------
namespace source {
constexpr uint32_t ClassMask = 0xff, ClassButton = 0x01, ClassPointer = 0x02, ClassJoystick = 0x10;
constexpr uint32_t Keyboard = 0x101, Dpad = 0x201, Gamepad = 0x401, Touchscreen = 0x1002, Mouse = 0x2002;
constexpr uint32_t Stylus = 0x4002, Touchpad = 0x100008, Joystick = 0x1000010;
}
inline bool IsGamepadSource(uint32_t s) {
    return (s & source::Gamepad) == source::Gamepad || (s & source::Joystick) == source::Joystick;
}
inline bool IsTouchSource(uint32_t s) {
    return (s & source::Touchscreen) == source::Touchscreen || (s & source::Stylus) == source::Stylus;
}
inline bool IsMouseSource(uint32_t s) { return (s & source::Mouse) == source::Mouse; }

// ---- Motion events (android.view.MotionEvent) ----------------------------------------------------------------------------
namespace motion {
constexpr int ActionMask = 0xff, PointerIndexMask = 0xff00, PointerIndexShift = 8;
constexpr int Down = 0, Up = 1, Move = 2, Cancel = 3, Outside = 4, PointerDown = 5, PointerUp = 6, HoverMove = 7, Scroll = 8;
constexpr int AxisX = 0, AxisY = 1, AxisZ = 11, AxisRz = 14, AxisHatX = 15, AxisHatY = 16, AxisLTrigger = 17, AxisRTrigger = 18;
constexpr int AxisGas = 22, AxisBrake = 23, AxisVScroll = 9, AxisHScroll = 10;
}

/// What a touch motion event means: which pointers went down, moved or went up.
struct TouchAction {
    enum Kind { None, Down, Move, Up, CancelAll } kind = None;
    int pointerIndex = 0;   // for Down and Up: the pointer that changed (Move and CancelAll: every pointer)
};
inline TouchAction DecodeTouch(int action) {
    TouchAction t;
    const int a = action & motion::ActionMask;
    const int idx = (action & motion::PointerIndexMask) >> motion::PointerIndexShift;
    switch (a) {
    case motion::Down: t.kind = TouchAction::Down; t.pointerIndex = 0; break;
    case motion::PointerDown: t.kind = TouchAction::Down; t.pointerIndex = idx; break;
    case motion::Up: t.kind = TouchAction::Up; t.pointerIndex = 0; break;
    case motion::PointerUp: t.kind = TouchAction::Up; t.pointerIndex = idx; break;
    case motion::Move: t.kind = TouchAction::Move; break;
    case motion::Cancel: t.kind = TouchAction::CancelAll; break;
    default: break;
    }
    return t;
}

/// A touch position in pixels to the 0..1 window fraction the platform's Finger events carry (clamped).
inline float TouchFraction(float px, int extent) {
    if (extent <= 1) return 0.0f;
    float f = px / (float)(extent - 1);
    return f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f;
}

/// A finger event as the platform layer carries it.
inline platform::Event FingerEvent(platform::EventType type, long long fingerId, float px, float py, int w, int h, uint32_t ms) {
    platform::Event e;
    e.type = type;
    e.fingerId = fingerId;
    e.fx = TouchFraction(px, w);
    e.fy = TouchFraction(py, h);
    e.x = (int)px; e.y = (int)py;
    e.timestampMs = ms;
    return e;
}

// ---- Gamepad state ---------------------------------------------------------------------------------------------------------
/// One pad's buttons and axes, filled from key and motion events (the backend keeps one per device id).
struct PadState {
    bool buttons[15] = {};
    int16_t axes[6] = {};
    bool hatUp = false, hatDown = false, hatLeft = false, hatRight = false;
    static int16_t Stick(float v) {   // -1..1 to the engine's -32768..32767
        if (v < -1.0f) v = -1.0f;
        if (v > 1.0f) v = 1.0f;
        return (int16_t)(v < 0 ? v * 32768.0f : v * 32767.0f);
    }
    static int16_t Trigger(float v) {   // 0..1 to 0..32767
        if (v < 0.0f) v = 0.0f;
        if (v > 1.0f) v = 1.0f;
        return (int16_t)(v * 32767.0f);
    }
    /// The joystick axes of one motion event: left stick X/Y, right stick Z/RZ, triggers (LTRIGGER/RTRIGGER, or BRAKE/GAS
    /// on pads that report those instead, the larger wins), and the hat as the d-pad.
    void SetAxes(float x, float y, float z, float rz, float lt, float rt, float brake, float gas, float hatX, float hatY) {
        using A = platform::GamepadAxis;
        axes[(int)A::LeftX] = Stick(x); axes[(int)A::LeftY] = Stick(y);
        axes[(int)A::RightX] = Stick(z); axes[(int)A::RightY] = Stick(rz);
        axes[(int)A::TriggerLeft] = Trigger(lt > brake ? lt : brake);
        axes[(int)A::TriggerRight] = Trigger(rt > gas ? rt : gas);
        hatLeft = hatX < -0.5f; hatRight = hatX > 0.5f; hatUp = hatY < -0.5f; hatDown = hatY > 0.5f;
    }
    bool Button(platform::GamepadButton b) const {
        using B = platform::GamepadButton;
        const bool k = buttons[(int)b];
        switch (b) {
        case B::DpadUp: return k || hatUp;
        case B::DpadDown: return k || hatDown;
        case B::DpadLeft: return k || hatLeft;
        case B::DpadRight: return k || hatRight;
        default: return k;
        }
    }
};

} // namespace okay::android
