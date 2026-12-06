#pragma once
// The engine's input glue (engine/include/okay/Input/**, engine/src/Input/**) as plain decisions on plain data, in two
// copies: the OkayScript one (okayscript/engine/input/input.okay, built into the engine by cmake/OkayScriptSystems.cmake
// as OKAY_OKAYSCRIPT_INPUT) and the C++ one (the `...Cpp` functions here), which stays as the fallback and is the
// reference the comparison test checks the OkayScript one against (tests/okayscript_compare/interop/input_compare.cpp).
// The engine's input headers and sources call the dispatching functions at the end of this file; they keep the scene
// walks, the component reads and writes, and the calls into OkayInput (okayinput/, C++), and hand this file their facts.
// An engine built with the OkayScript version has both and runs the C++ one unless OKAY_OKAYSCRIPT_INPUT=1 is set when
// it starts (UseOkayScript below: the OkayScript version is not yet as fast, CLAUDE.md rule 2b);
// -DOKAY_OKAYSCRIPT_INPUT=OFF builds the C++ one only.
//
// This header is free of the engine's other headers (only the standard library), so the comparison test can
// include it: key numbers are written out here and checked against okay::platform::Key and okay::Input's key chars by
// static_assert in PlatformKeys.hpp. Written from our own C++ (the functions it replaces, same order of every test and
// every float operation); no outside source. Our own code.
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

// The calling convention of OkayScript's C functions: the platform's own (ImageWrite.hpp has the same definition).
#ifndef OKAY_OKAYSCRIPT_CALL
#define OKAY_OKAYSCRIPT_CALL
#endif

namespace okay {
namespace inputlogic {

// ---- Key numbers ----
// okay::platform::Key (USB HID usage ids, keyboard page).
namespace hid {
enum : int {
    Unknown = 0, A = 4, N1 = 30, N0 = 39, Return = 40, Escape = 41, Backspace = 42, Tab = 43, Space = 44,
    Minus = 45, Equals = 46, LeftBracket = 47, RightBracket = 48, Backslash = 49, Semicolon = 51, Apostrophe = 52,
    Grave = 53, Comma = 54, Period = 55, Slash = 56, CapsLock = 57, F1 = 58, PrintScreen = 70, ScrollLock = 71,
    Pause = 72, Insert = 73, Home = 74, PageUp = 75, Delete = 76, End = 77, PageDown = 78, Right = 79, Left = 80,   // dup-allow: okay::platform::Key's numbers, so this header needs no engine header (PlatformKeys.hpp static_asserts them)
    Down = 81, Up = 82, NumLock = 83, KpDivide = 84, KpMultiply = 85, KpMinus = 86, KpPlus = 87, KpEnter = 88,
    Kp1 = 89, Kp0 = 98, KpPeriod = 99, Application = 101, LCtrl = 224, LShift = 225, LAlt = 226, LGui = 227,
    RCtrl = 228, RShift = 229, RAlt = 230, RGui = 231,
};
}
// okay::Input's key chars, as their byte values (Input::KeyUp ... Input::KeyMenu).
namespace ch {
enum : int {
    Up = 1, Down = 2, Left = 3, Right = 4, Shift = 16, Ctrl = 17, F1 = 128, Insert = 140, Delete = 141, Home = 142,
    End = 143, PageUp = 144, PageDown = 145, LShift = 146, RShift = 147, LCtrl = 148, RCtrl = 149, LAlt = 151,
    RAlt = 152, Cmd = 153, Kp0 = 154, KpDivide = 164, KpMultiply = 165, KpMinus = 166, KpPlus = 167, KpEnter = 168,
    KpPeriod = 169, CapsLock = 170, PrintScreen = 171, ScrollLock = 172, Pause = 173, NumLock = 174, Menu = 175,
};
}
// okay::platform::MouseButton.
enum : int { MouseLeft = 1, MouseMiddle = 2, MouseRight = 3, MouseX1 = 4, MouseX2 = 5 };
// The most chars TapChars / HeldMainKeys / ExtendedKeys add in one call (36 + 6, 36 + 13, 12 + 9 + 37).
constexpr int kMaxChars = 64;

// ---- Plain data at the C boundary (the OkayScript structs have the same fields in the same order) ----------------

/// okay::TapHold's state (TapHold.hpp): its first three members.
struct TapHoldState {
    float held;
    bool down, fired;
};

/// A finger this frame (Input::Touch).
struct TouchFinger {
    long long id;
    float x, y;
    unsigned char began, ended;
};

/// An on-screen control (TouchButton, TouchDPad, VirtualJoystick) as TouchControls::Sample reads and writes it. The
/// zone is where the control sits now (TouchControlOrigin) and its size.
struct TouchControlState {
    long long fingerId;
    float originX, originY, sizeX, sizeY;
    float valueX, valueY, knobX, knobY, floatX, floatY;
    float deadZone;
    int kind;   ///< 0 button, 1 directional pad, 2 joystick
    unsigned char hidden, tracking, hasFinger, mouseHeld, pressed, floating, diagonals, pad;
};
enum : int { kTouchButton = 0, kTouchDPad = 1, kTouchStick = 2 };

/// The mouse as the touch controls see it this frame.
struct TouchPointer {
    float x, y;
    unsigned char down, pressed, isTouch, pad;
};

/// One binding of the Interact action (InputBinding): kind 1 key, 2 mouse button, 3 controller button, 0 anything else
/// (directions and chords are not a use key).
struct UseBinding {
    int kind, code, player;
};
enum : int { kBindOther = 0, kBindKey = 1, kBindMouse = 2, kBindPad = 3 };
/// What a device read asks (InteractRead's `what`, and the plain key read of a component's own key).
enum : int { kHeld = 0, kPressed = 1, kReleased = 2 };
/// Device of a read: the bindings' kinds, and 4 for Input::GetKeyDown of a component's own key.
enum : int { kReadPlainKeyDown = 4 };

/// Reasons GameInputBlockReason gives, in the order it tests them (0: none).
enum : int {
    kReasonNone = 0, kReasonPause, kReasonBag, kReasonChest, kReasonCraft, kReasonText, kReasonModal,
    kReasonDialogue, kReasonSequence, kReasonMap, kReasonPointer,
};
inline const char* ReasonName(int r) {
    static const char* const kNames[] = {"", "pause", "bag", "chest", "craft", "text", "modal", "dialogue", "sequence", "map", "pointer"};
    return r >= 0 && r <= kReasonPointer ? kNames[r] : "";
}

/// A HoldPrompt whose object holds something: its drop keys.
struct HoldFact {
    int dropKey, altDropKey;
};
/// An enabled ItemPickup: where it is, its reach, its key, whether it is in hands, and whether its object is usable
/// (there, active, with a transform).
struct PickupFact {
    float x, y, z, range;
    int interactKey;
    unsigned char held, usable, pad0, pad1;
};
/// InteractClaimsKey's facts.
struct ClaimFacts {
    float atX, atY, atZ;   ///< the inventory player's position (0 without one)
    int key;
    unsigned char nearest;     ///< InventoryInteractable::Nearest found one
    unsigned char havePlayer;  ///< an inventory player with a transform
    unsigned char pad0, pad1;
};
/// An enabled Seat, as LeanKeyTaken reads it.
struct SeatFact {
    float whoX, whoY, whoZ;      ///< the leaning player's position (with `measurable`)
    float sitX, sitY, sitZ;      ///< Seat::SitWorld (with `measurable`)
    float useRadius;
    unsigned char occupantIsWho; ///< the leaning player sits on it
    unsigned char playerInRange;
    unsigned char measurable;    ///< the player and the seat have transforms
    unsigned char occupantLocal; ///< its occupant is a locally controlled Character
};
/// LeanKeyTaken's facts besides the lists.
struct LeanFacts {
    int key;
    unsigned char claimed;   ///< InteractClaimsKey said yes
    unsigned char haveWho;   ///< a leaning player was named
    unsigned char keyDown;   ///< Input::GetKeyDown(key)
    unsigned char pad;
};

// ---- The C++ versions ----------------------------------------------------------------------------------------------

// TapHold (TapHold.hpp): 0 nothing, 1 tap, 2 hold.
inline int TapHoldUpdateCpp(TapHoldState& s, bool isDown, float dt, float holdTime) {
    int r = 0;
    if (isDown) {
        if (!s.down) { s.held = 0.0f; s.fired = false; }
        s.held += dt;
        if (!s.fired && s.held >= holdTime) { s.fired = true; r = 2; }
    } else if (s.down && !s.fired) r = 1;
    s.down = isDown;
    return r;
}
inline float TapHoldProgressCpp(const TapHoldState& s, float holdTime) {
    if (!s.down || s.fired || holdTime <= 0.0f) return 0.0f;
    const float p = s.held / holdTime;
    return p < 0.0f ? 0.0f : (p > 1.0f ? 1.0f : p);
}

// KeyForLetter (PlatformKeys.hpp): the key a letter or digit is on.
inline int KeyForLetterCpp(int found, char c, bool byPosition) {
    if (found != hid::Unknown && !byPosition) return found;
    if (c >= 'a' && c <= 'z') return hid::A + (c - 'a');
    if (c >= '1' && c <= '9') return hid::N1 + (c - '1');
    if (c == '0') return hid::N0;
    return hid::Unknown;
}

// TapCharsForKey: `charKey(c)` gives the key (int) for a character; chars are added to `out[n]`, the count returned.
template <class CharKey>
inline int TapCharsCpp(int k, CharKey charKey, char* out) {
    int n = 0;
    if (k == hid::Unknown) return 0;
    for (char c = 'a'; c <= 'z'; ++c) if (charKey(c) == k) out[n++] = c;
    for (char c = '0'; c <= '9'; ++c) if (charKey(c) == k) out[n++] = c;
    switch (k) {
        case hid::Space:     out[n++] = ' '; break;
        case hid::Return: case hid::KpEnter: out[n++] = '\r'; break;
        case hid::Escape:    out[n++] = (char)27; break;
        case hid::Backspace: out[n++] = (char)8; break;
        case hid::Tab:       out[n++] = '\t'; break;
        case hid::Up:        out[n++] = (char)ch::Up; break;
        case hid::Left:      out[n++] = (char)ch::Left; break;
        case hid::Down:      out[n++] = (char)ch::Down; break;
        case hid::Right:     out[n++] = (char)ch::Right; break;
        default: break;
    }
    return n;
}

// AppendHeldMainKeys: `held(key)` says whether a key (int) is down.
template <class Held, class CharKey>
inline int HeldMainKeysCpp(Held held, CharKey charKey, bool escape, char* down) {
    int n = 0;
    for (char c = 'a'; c <= 'z'; ++c) if (held(charKey(c))) down[n++] = c;
    for (char c = '0'; c <= '9'; ++c) if (held(charKey(c))) down[n++] = c;
    if (held(hid::Space)) down[n++] = ' ';
    if (held(hid::LShift) || held(hid::RShift)) down[n++] = (char)ch::Shift;
    if (held(hid::LCtrl) || held(hid::RCtrl)) down[n++] = (char)ch::Ctrl;
    if (held(hid::LGui) || held(hid::RGui)) down[n++] = (char)ch::Cmd;
    if (held(hid::Backspace)) down[n++] = (char)8;
    if (held(hid::Return) || held(hid::KpEnter)) down[n++] = '\r';
    if (escape) down[n++] = (char)27;
    if (held(hid::Up))    down[n++] = (char)ch::Up;
    if (held(hid::Left))  down[n++] = (char)ch::Left;
    if (held(hid::Down))  down[n++] = (char)ch::Down;
    if (held(hid::Right)) down[n++] = (char)ch::Right;
    return n;
}

// AppendExtendedKeys.
template <class Held>
inline int ExtendedKeysCpp(Held held, char* down) {
    int n = 0;
    for (int k = 1; k <= 12; ++k) if (held(hid::F1 + (k - 1))) down[n++] = (char)(ch::F1 + k - 1);
    for (int k = 1; k <= 9; ++k) if (held(hid::Kp1 + (k - 1))) down[n++] = (char)(ch::Kp0 + k);
    static const int kMap[][2] = {
        {hid::Tab, '\t'}, {hid::Insert, ch::Insert}, {hid::Delete, ch::Delete}, {hid::Home, ch::Home}, {hid::End, ch::End},
        {hid::PageUp, ch::PageUp}, {hid::PageDown, ch::PageDown}, {hid::LShift, ch::LShift}, {hid::RShift, ch::RShift},
        {hid::LCtrl, ch::LCtrl}, {hid::RCtrl, ch::RCtrl}, {hid::LAlt, ch::LAlt}, {hid::RAlt, ch::RAlt},
        {hid::Minus, '-'}, {hid::Equals, '='}, {hid::LeftBracket, '['}, {hid::RightBracket, ']'}, {hid::Backslash, '\\'},
        {hid::Semicolon, ';'}, {hid::Apostrophe, '\''}, {hid::Grave, '`'}, {hid::Comma, ','}, {hid::Period, '.'}, {hid::Slash, '/'},
        {hid::Kp0, ch::Kp0}, {hid::KpDivide, ch::KpDivide}, {hid::KpMultiply, ch::KpMultiply}, {hid::KpMinus, ch::KpMinus},
        {hid::KpPlus, ch::KpPlus}, {hid::KpEnter, ch::KpEnter}, {hid::KpPeriod, ch::KpPeriod}, {hid::CapsLock, ch::CapsLock},
        {hid::PrintScreen, ch::PrintScreen}, {hid::ScrollLock, ch::ScrollLock}, {hid::Pause, ch::Pause},
        {hid::NumLock, ch::NumLock}, {hid::Application, ch::Menu},
    };
    for (const auto& m : kMap) if (held(m[0])) down[n++] = (char)m[1];
    return n;
}

// InputMouseMask / InputMouseButton / GameViewButtons.
inline unsigned MouseMaskCpp(std::uint32_t platformMask) {
    unsigned mask = 0;
    if (platformMask & (1u << (MouseLeft - 1)))   mask |= 1u << 0;
    if (platformMask & (1u << (MouseRight - 1)))  mask |= 1u << 1;
    if (platformMask & (1u << (MouseMiddle - 1))) mask |= 1u << 2;
    if (platformMask & (1u << (MouseX1 - 1)))     mask |= 1u << 3;
    if (platformMask & (1u << (MouseX2 - 1)))     mask |= 1u << 4;
    return mask;
}
inline int MouseButtonCpp(int platformButton) {
    switch (platformButton) {
        case MouseLeft:   return 0;
        case MouseRight:  return 1;
        case MouseMiddle: return 2;
        case MouseX1:     return 3;
        case MouseX2:     return 4;
        default:          return -1;
    }
}
inline unsigned GameViewButtonsCpp(unsigned down, unsigned pressed, bool overGame, unsigned& fromGame) {
    fromGame &= down;
    fromGame = (fromGame & ~pressed) | (overGame ? (pressed & down) : 0u);
    return fromGame;
}

// TouchControls::Sample's decisions: which control holds which finger or the mouse, and what each one reads. The
// controls come in Sample's order (buttons, then pads, then joysticks, each in scene order). Each finger a control
// takes or keeps is written to `claims` (the caller calls TouchClaims::Claim for each, in order); the count is
// returned. A control claims at most two fingers a frame (the one it lets go of as it lifts, and a new one).
namespace touch {
inline float Clamp09(float v) { return v < 0.0f ? 0.0f : (v > 0.9f ? 0.9f : v); }
inline bool InZone(const TouchControlState& c, float px, float py) {
    return px >= c.originX && py >= c.originY && px < c.originX + c.sizeX && py < c.originY + c.sizeY;
}
inline void Release(TouchControlState& c) {
    c.tracking = 0; c.hasFinger = 0; c.mouseHeld = 0;
    if (c.kind == kTouchButton) c.pressed = 0;
    if (c.kind != kTouchButton) { c.valueX = 0.0f; c.valueY = 0.0f; }
    if (c.kind == kTouchStick) { c.knobX = 0.0f; c.knobY = 0.0f; }
}
inline bool Hold(TouchControlState& c, const TouchFinger* fingers, long long nf, long long* used, long long& nUsed,
                 bool mouseDown, bool mousePressed, const TouchPointer& p, bool& mouseTaken, float& ax, float& ay,
                 long long* claims, long long& nClaims) {
    if (c.hasFinger) {
        const TouchFinger* f = nullptr;
        for (long long i = 0; i < nf; ++i) if (fingers[i].id == c.fingerId) f = &fingers[i];
        if (f) {
            used[nUsed++] = f->id;
            claims[nClaims++] = f->id;
            if (!f->ended) { ax = f->x; ay = f->y; c.tracking = 1; return true; }
        }
        Release(c);
    }
    if (c.mouseHeld) {
        if (!mouseDown || mouseTaken) { Release(c); }
        else { mouseTaken = true; ax = p.x; ay = p.y; c.tracking = 1; return true; }
    }
    for (long long i = 0; i < nf; ++i) {
        const TouchFinger& f = fingers[i];
        if (!f.began || f.ended) continue;
        bool taken = false;
        for (long long u = 0; u < nUsed; ++u) if (used[u] == f.id) { taken = true; break; }
        if (taken) continue;
        if (!InZone(c, f.x, f.y)) continue;
        c.hasFinger = 1;
        c.fingerId = f.id;
        c.tracking = 1;
        used[nUsed++] = f.id;
        claims[nClaims++] = f.id;
        ax = f.x; ay = f.y;
        return true;
    }
    if (mousePressed && !mouseTaken && !p.isTouch && InZone(c, p.x, p.y)) {
        c.mouseHeld = 1;
        c.tracking = 1;
        mouseTaken = true;
        ax = p.x; ay = p.y;
        return true;
    }
    c.tracking = 0;
    return false;
}
} // namespace touch

/// `used` and `claims` have room for 2 * nc ids each.
inline long long TouchSampleCpp(const TouchFinger* fingers, long long nf, TouchControlState* controls, long long nc,
                                const TouchPointer& p, long long* used, long long* claims) {
    const bool allowMouse = !p.isTouch;
    const bool mouseDown = p.down && allowMouse, mousePressed = p.pressed && allowMouse;
    bool mouseTaken = false;
    long long nUsed = 0, nClaims = 0;
    for (long long i = 0; i < nc; ++i) {
        TouchControlState& c = controls[i];
        if (c.hidden) { touch::Release(c); continue; }
        float ax = 0.0f, ay = 0.0f;
        const bool was = c.tracking != 0;
        const bool on = touch::Hold(c, fingers, nf, used, nUsed, mouseDown, mousePressed, p, mouseTaken, ax, ay, claims, nClaims);
        if (c.kind == kTouchButton) {
            c.pressed = c.tracking;
            continue;
        }
        if (!on) {
            c.valueX = 0.0f; c.valueY = 0.0f;
            if (c.kind == kTouchStick) { c.knobX = 0.0f; c.knobY = 0.0f; }
            continue;
        }
        const float cx = c.originX + c.sizeX * 0.5f, cy = c.originY + c.sizeY * 0.5f;
        if (c.kind == kTouchDPad) {
            const float hx = c.sizeX * 0.5f > 1.0f ? c.sizeX * 0.5f : 1.0f;
            const float hy = c.sizeY * 0.5f > 1.0f ? c.sizeY * 0.5f : 1.0f;
            float x = (ax - cx) / hx;
            float y = (cy - ay) / hy;
            const float dead = touch::Clamp09(c.deadZone);
            if (std::fabs(x) < dead) x = 0.0f; else x = x > 0.0f ? 1.0f : -1.0f;
            if (std::fabs(y) < dead) y = 0.0f; else y = y > 0.0f ? 1.0f : -1.0f;
            if (!c.diagonals && x != 0.0f && y != 0.0f) {
                if (std::fabs(ax - cx) >= std::fabs(ay - cy)) y = 0.0f;
                else x = 0.0f;
            }
            c.valueX = x; c.valueY = y;
            continue;
        }
        // A joystick.
        if (c.floating && !was) { c.floatX = ax; c.floatY = ay; }
        const float ccx = c.floating ? c.floatX : cx, ccy = c.floating ? c.floatY : cy;
        const float half = (c.sizeY < c.sizeX ? c.sizeY : c.sizeX) * 0.5f;   // std::min(size.x, size.y) * 0.5f
        const float rad = 1.0f < half ? half : 1.0f;                            // std::max(1.0f, ...)
        float dx = ax - ccx, dy = ay - ccy;
        const float len = std::sqrt(dx * dx + dy * dy);
        if (len > rad) { const float s = rad / len; dx = dx * s; dy = dy * s; }
        c.knobX = dx; c.knobY = dy;
        // ApplyDeadZone({dx / rad, -dy / rad}, deadZone)
        const float vx = dx / rad, vy = -dy / rad;
        const float dead = touch::Clamp09(c.deadZone);
        const float vlen = std::sqrt(vx * vx + vy * vy);
        if (vlen <= dead || vlen < 1.0e-4f) { c.valueX = 0.0f; c.valueY = 0.0f; continue; }
        float s = (vlen - dead) / (1.0f - dead);
        if (s > 1.0f) s = 1.0f;
        const float k = s / vlen;
        c.valueX = vx * k; c.valueY = vy * k;
    }
    return nClaims;
}

// GameInputBlockReason's order: `probe(reason)` answers whether that reason's scene fact holds; it is asked only for
// reasons in `mask`, in order, until one holds.
template <class Probe>
inline int BlockReasonCpp(unsigned mask, Probe probe) {
    static const unsigned kBit[] = {0, 1u << 0, 1u << 1, 1u << 2, 1u << 3, 1u << 4, 1u << 5, 1u << 6, 1u << 8, 1u << 1, 1u << 7};
    for (int r = kReasonPause; r <= kReasonPointer; ++r)
        if ((mask & kBit[r]) && probe(r)) return r;
    return kReasonNone;
}

// The Interact action's bindings. `read(device, what, code, player)` reads one device (a key's code is its char, widened
// as a signed char on every machine: plain char is unsigned on Linux AArch64, which handed 200 where x86-64 hands -56).
template <class Read>
inline bool InteractReadCpp(const UseBinding* b, long long n, int what, bool pads, Read read) {
    for (long long i = 0; i < n; ++i) {
        switch (b[i].kind) {
        case kBindKey:
            if (read(kBindKey, what, (int)(signed char)b[i].code, 0)) return true;
            break;
        case kBindMouse:
            if (read(kBindMouse, what, b[i].code, 0)) return true;
            break;
        case kBindPad:
            if (!pads) break;
            if (read(kBindPad, what, b[i].code, b[i].player)) return true;
            break;
        default: break;
        }
    }
    return false;
}
inline bool IsInteractKeyCpp(const UseBinding* b, long long n, char key) {
    if (!key) return false;
    for (long long i = 0; i < n; ++i)
        if (b[i].kind == kBindKey && (char)b[i].code == key) return true;
    return false;
}
template <class Read>
inline bool UseKeyDownCpp(char componentKey, bool pads, const UseBinding* b, long long n, Read read) {
    if (!componentKey) return false;
    if (componentKey == 'e') return InteractReadCpp(b, n, kPressed, pads, read);
    return read(kReadPlainKeyDown, kPressed, (int)(signed char)componentKey, 0);
}
inline bool UseKeyIsCpp(char componentKey, char key, const UseBinding* b, long long n) {
    if (!componentKey || !key) return false;
    if (componentKey == 'e') return IsInteractKeyCpp(b, n, key);
    return componentKey == key;
}
/// The binding whose label names a component's use key, or -1 (then Input::KeyName of the key).
inline long long UseKeyNameBindingCpp(char componentKey, const UseBinding* b, long long n) {
    if (componentKey == 'e')
        for (long long i = 0; i < n; ++i)
            if (b[i].kind == kBindKey || b[i].kind == kBindMouse) return i;
    return -1;
}

inline bool InteractClaimsKeyCpp(const ClaimFacts& f, const HoldFact* holds, long long nh, const PickupFact* pk, long long np,
                                 const UseBinding* b, long long n) {
    const char key = (char)f.key;
    if (!key) return false;
    if (f.nearest) return true;
    for (long long i = 0; i < nh; ++i)
        if (UseKeyIsCpp((char)holds[i].dropKey, key, b, n) || (holds[i].altDropKey && (char)holds[i].altDropKey == key)) return true;
    if (!f.havePlayer) return false;
    for (long long i = 0; i < np; ++i) {
        const PickupFact& p = pk[i];
        if (!UseKeyIsCpp((char)p.interactKey, key, b, n) || p.held) continue;
        if (!p.usable) continue;
        const float dx = p.x - f.atX, dy = p.y - f.atY, dz = p.z - f.atZ;
        if (std::sqrt(dx * dx + dy * dy + dz * dz) <= p.range) return true;
    }
    return false;
}

/// `buildKeys`: ten keys per active BuildMode (toggle, remove, rotate, move, duplicate, link, undo, redo, next, prev).
/// `toggles`: the toggle keys of the enabled InventoryUI and GridInventory components.
inline bool LeanKeyTakenCpp(const LeanFacts& f, const signed char* buildKeys, long long nBuild, const UseBinding* b,
                            long long n, const SeatFact* seats, long long ns, const int* toggles, long long nt) {
    const char key = (char)f.key;
    if (!key) return false;
    if (f.claimed) return true;
    for (long long i = 0; i < nBuild; ++i)
        if (buildKeys[i] && (char)buildKeys[i] == key) return true;
    if (IsInteractKeyCpp(b, n, key))
        for (long long i = 0; i < ns; ++i) {
            const SeatFact& s = seats[i];
            if (f.haveWho) {
                if (s.occupantIsWho) return true;
                if (s.playerInRange && s.measurable) {
                    const float dx = s.whoX - s.sitX, dy = 0.0f, dz = s.whoZ - s.sitZ;
                    if (std::sqrt(dx * dx + dy * dy + dz * dz) < s.useRadius) return true;
                }
            } else {
                if (s.playerInRange) return true;
                if (s.occupantLocal) return true;
            }
        }
    if (!f.keyDown) return false;
    for (long long i = 0; i < nt; ++i)
        if ((char)toggles[i] == key) return true;
    return false;
}

} // namespace inputlogic
} // namespace okay

// ---- The OkayScript versions (okayscript/engine/input/*.okay) --------------------------------------------------------
#if defined(OKAY_OKAYSCRIPT_INPUT)
extern "C" {
OKAY_OKAYSCRIPT_CALL int okay_input_tap_hold_update(okay::inputlogic::TapHoldState* s, bool isDown, float dt, float holdTime);
OKAY_OKAYSCRIPT_CALL float okay_input_tap_hold_progress(const okay::inputlogic::TapHoldState* s, float holdTime);
OKAY_OKAYSCRIPT_CALL int okay_input_key_for_letter(int found, int c, bool byPosition);
OKAY_OKAYSCRIPT_CALL long long okay_input_tap_chars(int key, void* ctx, int (OKAY_OKAYSCRIPT_CALL* charKey)(void*, int),
                                                    unsigned char* out);
OKAY_OKAYSCRIPT_CALL long long okay_input_held_main_keys(void* ctx, bool (OKAY_OKAYSCRIPT_CALL* held)(void*, int),
                                                         int (OKAY_OKAYSCRIPT_CALL* charKey)(void*, int), bool escape,
                                                         unsigned char* out);
OKAY_OKAYSCRIPT_CALL long long okay_input_extended_keys(void* ctx, bool (OKAY_OKAYSCRIPT_CALL* held)(void*, int), unsigned char* out);
OKAY_OKAYSCRIPT_CALL unsigned okay_input_mouse_mask(unsigned platformMask);
OKAY_OKAYSCRIPT_CALL int okay_input_mouse_button(int platformButton);
OKAY_OKAYSCRIPT_CALL unsigned okay_input_game_view_buttons(unsigned down, unsigned pressed, bool overGame, unsigned* fromGame);
OKAY_OKAYSCRIPT_CALL long long okay_input_touch_sample(const okay::inputlogic::TouchFinger* fingers, long long nf,
                                                       okay::inputlogic::TouchControlState* controls, long long nc,
                                                       const okay::inputlogic::TouchPointer* p, long long* used, long long* claims);
OKAY_OKAYSCRIPT_CALL int okay_input_block_reason(unsigned mask, void* ctx, bool (OKAY_OKAYSCRIPT_CALL* probe)(void*, int));
OKAY_OKAYSCRIPT_CALL bool okay_input_interact_read(const okay::inputlogic::UseBinding* b, long long n, int what, bool pads, void* ctx,
                                                   bool (OKAY_OKAYSCRIPT_CALL* read)(void*, int, int, int, int));
OKAY_OKAYSCRIPT_CALL bool okay_input_is_interact_key(const okay::inputlogic::UseBinding* b, long long n, int key);
OKAY_OKAYSCRIPT_CALL bool okay_input_use_key_down(int componentKey, bool pads, const okay::inputlogic::UseBinding* b, long long n,
                                                  void* ctx, bool (OKAY_OKAYSCRIPT_CALL* read)(void*, int, int, int, int));
OKAY_OKAYSCRIPT_CALL bool okay_input_use_key_is(int componentKey, int key, const okay::inputlogic::UseBinding* b, long long n);
OKAY_OKAYSCRIPT_CALL long long okay_input_use_key_name_binding(int componentKey, const okay::inputlogic::UseBinding* b, long long n);
OKAY_OKAYSCRIPT_CALL bool okay_input_interact_claims_key(const okay::inputlogic::ClaimFacts* f, const okay::inputlogic::HoldFact* holds,
                                                         long long nh, const okay::inputlogic::PickupFact* pickups, long long np,
                                                         const okay::inputlogic::UseBinding* b, long long n);
OKAY_OKAYSCRIPT_CALL bool okay_input_lean_key_taken(const okay::inputlogic::LeanFacts* f, const signed char* buildKeys, long long nBuild,
                                                    const okay::inputlogic::UseBinding* b, long long n,
                                                    const okay::inputlogic::SeatFact* seats, long long ns, const int* toggles,
                                                    long long nt);
}
#endif

namespace okay {
namespace inputlogic {

#if defined(OKAY_OKAYSCRIPT_INPUT)
/// An engine built with the OkayScript version has both; which one runs is chosen when the program starts: the
/// environment variable OKAY_OKAYSCRIPT_INPUT=1 runs the OkayScript version, anything else (or nothing) the C++ one.
/// C++ is the default while the OkayScript version is slower per call (CLAUDE.md rule 2b; docs/status/okayscript_migration.md
/// has the numbers). -1: not read yet.
inline std::atomic<int> g_okayScriptInput{-1};
inline bool UseOkayScript() {
    int v = g_okayScriptInput.load(std::memory_order_relaxed);
    if (v < 0) {
        const char* e = std::getenv("OKAY_OKAYSCRIPT_INPUT");
        v = e && e[0] == '1' ? 1 : 0;
        g_okayScriptInput.store(v, std::memory_order_relaxed);
    }
    return v != 0;
}
/// Tests: run one version or the other from now on.
inline void SetUseOkayScript(bool on) { g_okayScriptInput.store(on ? 1 : 0, std::memory_order_relaxed); }
#else
inline bool UseOkayScript() { return false; }
inline void SetUseOkayScript(bool) {}
#endif

/// Which version of the input glue this program runs, as the player logs it at start-up ("[input] input glue: ...").
inline const char* ImplementationName() {
#if defined(OKAY_OKAYSCRIPT_INPUT)
    return UseOkayScript() ? "OkayScript (okayscript/engine/input/input.okay)"
                           : "C++ (OKAY_OKAYSCRIPT_INPUT=1 runs the OkayScript version)";
#else
    return "C++ (this build has no OkayScript version)";
#endif
}

// ---- What the engine calls: the OkayScript version in an engine built with it, otherwise the C++ one ---------------
// In a namespace named after the version, so a program that links code compiled both ways (OkayConsole: the engine,
// and console/system, which uses TapHold.hpp without the engine) has two sets of functions, not one name with two
// bodies the linker would choose between.
#if defined(OKAY_OKAYSCRIPT_INPUT)
inline namespace okayscript_version {
#else
inline namespace cpp_version {
#endif
#if defined(OKAY_OKAYSCRIPT_INPUT)
namespace thunk {
template <class F> OKAY_OKAYSCRIPT_CALL int CharKey(void* ctx, int c) { return (*static_cast<F*>(ctx))((char)c); }
template <class F> OKAY_OKAYSCRIPT_CALL bool Held(void* ctx, int k) { return (*static_cast<F*>(ctx))(k); }
template <class F> OKAY_OKAYSCRIPT_CALL bool Probe(void* ctx, int r) { return (*static_cast<F*>(ctx))(r); }
template <class F> OKAY_OKAYSCRIPT_CALL bool Read(void* ctx, int d, int w, int c, int p) { return (*static_cast<F*>(ctx))(d, w, c, p); }
template <class H, class C> struct HeldAndChar { H* held; C* charKey; };
template <class H, class C> OKAY_OKAYSCRIPT_CALL bool PairHeld(void* ctx, int k) { return (*static_cast<HeldAndChar<H, C>*>(ctx)->held)(k); }
template <class H, class C> OKAY_OKAYSCRIPT_CALL int PairChar(void* ctx, int c) { return (*static_cast<HeldAndChar<H, C>*>(ctx)->charKey)((char)c); }
} // namespace thunk
#endif

inline int TapHoldUpdate(TapHoldState& s, bool isDown, float dt, float holdTime) {
#if defined(OKAY_OKAYSCRIPT_INPUT)
    if (UseOkayScript()) {
        return okay_input_tap_hold_update(&s, isDown, dt, holdTime);
    }
#endif
    return TapHoldUpdateCpp(s, isDown, dt, holdTime);
}
inline float TapHoldProgress(const TapHoldState& s, float holdTime) {
#if defined(OKAY_OKAYSCRIPT_INPUT)
    if (UseOkayScript()) {
        return okay_input_tap_hold_progress(&s, holdTime);
    }
#endif
    return TapHoldProgressCpp(s, holdTime);
}
inline int KeyForLetter(int found, char c, bool byPosition) {
#if defined(OKAY_OKAYSCRIPT_INPUT)
    if (UseOkayScript()) {
        return okay_input_key_for_letter(found, (int)c, byPosition);
    }
#endif
    return KeyForLetterCpp(found, c, byPosition);
}
/// `charKey(char) -> int`; `out` has room for kMaxChars.
template <class CharKey>
inline int TapChars(int k, CharKey charKey, char* out) {
#if defined(OKAY_OKAYSCRIPT_INPUT)
    if (UseOkayScript()) {
        return (int)okay_input_tap_chars(k, &charKey, &thunk::CharKey<CharKey>, reinterpret_cast<unsigned char*>(out));
    }
#endif
    return TapCharsCpp(k, charKey, out);
}
/// `held(int) -> bool`, `charKey(char) -> int`; `out` has room for kMaxChars.
template <class Held, class CharKey>
inline int HeldMainKeys(Held held, CharKey charKey, bool escape, char* out) {
#if defined(OKAY_OKAYSCRIPT_INPUT)
    if (UseOkayScript()) {
        thunk::HeldAndChar<Held, CharKey> both{&held, &charKey};
        return (int)okay_input_held_main_keys(&both, &thunk::PairHeld<Held, CharKey>, &thunk::PairChar<Held, CharKey>, escape,
                                              reinterpret_cast<unsigned char*>(out));
    }
#endif
    return HeldMainKeysCpp(held, charKey, escape, out);
}
template <class Held>
inline int ExtendedKeys(Held held, char* out) {
#if defined(OKAY_OKAYSCRIPT_INPUT)
    if (UseOkayScript()) {
        return (int)okay_input_extended_keys(&held, &thunk::Held<Held>, reinterpret_cast<unsigned char*>(out));
    }
#endif
    return ExtendedKeysCpp(held, out);
}
inline unsigned MouseMask(std::uint32_t platformMask) {
#if defined(OKAY_OKAYSCRIPT_INPUT)
    if (UseOkayScript()) {
        return okay_input_mouse_mask(platformMask);
    }
#endif
    return MouseMaskCpp(platformMask);
}
inline int MouseButton(int platformButton) {
#if defined(OKAY_OKAYSCRIPT_INPUT)
    if (UseOkayScript()) {
        return okay_input_mouse_button(platformButton);
    }
#endif
    return MouseButtonCpp(platformButton);
}
inline unsigned GameViewButtons(unsigned down, unsigned pressed, bool overGame, unsigned& fromGame) {
#if defined(OKAY_OKAYSCRIPT_INPUT)
    if (UseOkayScript()) {
        return okay_input_game_view_buttons(down, pressed, overGame, &fromGame);
    }
#endif
    return GameViewButtonsCpp(down, pressed, overGame, fromGame);
}
inline long long TouchSample(const TouchFinger* fingers, long long nf, TouchControlState* controls, long long nc,
                             const TouchPointer& p, long long* used, long long* claims) {
#if defined(OKAY_OKAYSCRIPT_INPUT)
    if (UseOkayScript()) {
        return okay_input_touch_sample(fingers, nf, controls, nc, &p, used, claims);
    }
#endif
    return TouchSampleCpp(fingers, nf, controls, nc, p, used, claims);
}
template <class Probe>
inline int BlockReason(unsigned mask, Probe probe) {
#if defined(OKAY_OKAYSCRIPT_INPUT)
    if (UseOkayScript()) {
        return okay_input_block_reason(mask, &probe, &thunk::Probe<Probe>);
    }
#endif
    return BlockReasonCpp(mask, probe);
}
template <class Read>
inline bool InteractRead(const UseBinding* b, long long n, int what, bool pads, Read read) {
#if defined(OKAY_OKAYSCRIPT_INPUT)
    if (UseOkayScript()) {
        return okay_input_interact_read(b, n, what, pads, &read, &thunk::Read<Read>);
    }
#endif
    return InteractReadCpp(b, n, what, pads, read);
}
inline bool IsInteractKey(const UseBinding* b, long long n, char key) {
#if defined(OKAY_OKAYSCRIPT_INPUT)
    if (UseOkayScript()) {
        return okay_input_is_interact_key(b, n, (int)key);
    }
#endif
    return IsInteractKeyCpp(b, n, key);
}
template <class Read>
inline bool UseKeyDown(char componentKey, bool pads, const UseBinding* b, long long n, Read read) {
#if defined(OKAY_OKAYSCRIPT_INPUT)
    if (UseOkayScript()) {
        return okay_input_use_key_down((int)componentKey, pads, b, n, &read, &thunk::Read<Read>);
    }
#endif
    return UseKeyDownCpp(componentKey, pads, b, n, read);
}
inline bool UseKeyIs(char componentKey, char key, const UseBinding* b, long long n) {
#if defined(OKAY_OKAYSCRIPT_INPUT)
    if (UseOkayScript()) {
        return okay_input_use_key_is((int)componentKey, (int)key, b, n);
    }
#endif
    return UseKeyIsCpp(componentKey, key, b, n);
}
inline long long UseKeyNameBinding(char componentKey, const UseBinding* b, long long n) {
#if defined(OKAY_OKAYSCRIPT_INPUT)
    if (UseOkayScript()) {
        return okay_input_use_key_name_binding((int)componentKey, b, n);
    }
#endif
    return UseKeyNameBindingCpp(componentKey, b, n);
}
inline bool InteractClaimsKey(const ClaimFacts& f, const HoldFact* holds, long long nh, const PickupFact* pk, long long np,
                              const UseBinding* b, long long n) {
#if defined(OKAY_OKAYSCRIPT_INPUT)
    if (UseOkayScript()) {
        return okay_input_interact_claims_key(&f, holds, nh, pk, np, b, n);
    }
#endif
    return InteractClaimsKeyCpp(f, holds, nh, pk, np, b, n);
}
inline bool LeanKeyTaken(const LeanFacts& f, const signed char* buildKeys, long long nBuild, const UseBinding* b, long long n,
                         const SeatFact* seats, long long ns, const int* toggles, long long nt) {
#if defined(OKAY_OKAYSCRIPT_INPUT)
    if (UseOkayScript()) {
        return okay_input_lean_key_taken(&f, buildKeys, nBuild, b, n, seats, ns, toggles, nt);
    }
#endif
    return LeanKeyTakenCpp(f, buildKeys, nBuild, b, n, seats, ns, toggles, nt);
}

} // inline namespace okayscript_version / cpp_version
} // namespace inputlogic
} // namespace okay
