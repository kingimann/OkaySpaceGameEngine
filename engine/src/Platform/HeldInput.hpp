#pragma once
// The keys and mouse buttons a backend's own windows have seen held: the answer to Backend::IsKeyDown and the button part
// of Backend::MouseState on the desktop backends. Pure (no OS headers); tested on Linux by tests/test_platform_win32_pure.cpp
// and through the X11 backend by tests/test_platform_window.cpp.
//
// Why a table and not an OS query: Windows' GetAsyncKeyState and X11's XQueryKeymap report the whole keyboard, whichever
// program has the focus, so a game asking them reacted to keys typed into another window. The table only changes on the
// key and button events our windows receive, and ReleaseAll empties it when the focus leaves us (alt-tab, a click on
// another program, the Start menu): the key-up for a key let go in another window never reaches us, so without the
// release that key stayed held. ReleaseAll also appends the matching KeyUp / MouseButtonUp events, so code that tracks
// keys from events (the UI) lets go at the same moment as code that asks IsKeyDown.
//
// Written from Microsoft's documentation of WM_KEYDOWN / WM_KEYUP / WM_KILLFOCUS / WM_ACTIVATEAPP and the Xlib manual's
// FocusOut. Our own code.
#include "okay/Platform/Platform.hpp"
#include <cstdint>
#include <vector>

namespace okay::platform {

class HeldInput {
public:
    /// A key went down (true) or up (false). Returns whether it was held before the event (a key-down on a held key is an
    /// auto-repeat).
    bool SetKey(Key k, bool down) {
        const int i = (int)k;
        if (i <= 0 || i >= kKeyCount) return false;
        const bool was = keys_[i];
        keys_[i] = down;
        return was;
    }
    bool KeyDown(Key k) const { const int i = (int)k; return i > 0 && i < kKeyCount && keys_[i]; }

    /// A mouse button (MouseLeft..MouseX2) went down or up.
    void SetButton(int button, bool down) {
        if (button < MouseLeft || button > MouseX2) return;
        if (down) buttons_ |= MouseMask(button); else buttons_ &= ~MouseMask(button);
    }
    /// The held buttons as MouseMask bits.
    uint32_t Buttons() const { return buttons_; }

    /// Ctrl, Shift, Alt and Gui (left or right) held, as Mod bits. The lock toggles are not keys held: the caller adds them.
    uint32_t HeldMods() const {
        uint32_t m = 0;
        if (KeyDown(Key::LShift) || KeyDown(Key::RShift)) m |= ModShift;
        if (KeyDown(Key::LCtrl) || KeyDown(Key::RCtrl)) m |= ModCtrl;
        if (KeyDown(Key::LAlt) || KeyDown(Key::RAlt)) m |= ModAlt;
        if (KeyDown(Key::LGui) || KeyDown(Key::RGui)) m |= ModGui;
        return m;
    }

    bool AnyHeld() const {
        if (buttons_) return true;
        for (bool k : keys_) if (k) return true;
        return false;
    }

    /// Let go of every held key and button. For each, `out` gets a KeyUp / MouseButtonUp copied from `base` (window, time),
    /// keys first in key-number order, then buttons. Returns how many were released.
    template <class Queue>
    int ReleaseAll(const Event& base, Queue& out) { return ReleaseKeys(base, out) + ReleaseButtons(base, out); }

    template <class Queue>
    int ReleaseKeys(const Event& base, Queue& out) {
        int n = 0;
        for (int i = 1; i < kKeyCount; ++i) {
            if (!keys_[i]) continue;
            keys_[i] = false;
            Event e = base; e.type = EventType::KeyUp; e.key = (Key)i; e.repeat = false; e.mods = 0;
            out.push_back(e);
            ++n;
        }
        return n;
    }
    template <class Queue>
    int ReleaseButtons(const Event& base, Queue& out) {
        int n = 0;
        for (int b = MouseLeft; b <= MouseX2; ++b) {
            if (!(buttons_ & MouseMask(b))) continue;
            buttons_ &= ~MouseMask(b);
            Event e = base; e.type = EventType::MouseButtonUp; e.button = b; e.clicks = 1;
            out.push_back(e);
            ++n;
        }
        return n;
    }

    /// The OS says key `k` is no longer down although the table holds it (Windows sends no key-up for the first Shift let go
    /// while the other Shift is still down): release it, with a KeyUp in `out`. True when it released something.
    template <class Queue>
    bool Sync(Key k, bool reallyDown, const Event& base, Queue& out) {
        if (reallyDown || !KeyDown(k)) return false;
        SetKey(k, false);
        Event e = base; e.type = EventType::KeyUp; e.key = k; e.repeat = false;
        out.push_back(e);
        return true;
    }

private:
    bool keys_[kKeyCount] = {};
    uint32_t buttons_ = 0;
};

} // namespace okay::platform
