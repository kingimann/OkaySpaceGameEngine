#pragma once
// UITouch -> the engine's finger events. Pure C++ (no Apple headers), compiled and tested on Linux.
//
// UIKit hands a view each touch as a UITouch object that stays the same object from touchesBegan to touchesEnded /
// touchesCancelled (Apple's UITouch documentation: "a touch object persists throughout a multi-touch sequence"). The
// object's address is the only identity it has, and addresses are reused once a touch ends, so this table gives each live
// touch a small finger id of its own (the lowest free one, like a slot) and forgets it on end / cancel. The view
// controller (app/IosViewController.mm) passes the address as a uintptr_t, the phase, and the location in points
// (locationInView:); points become pixels with the view's contentScaleFactor, the same pixels as the drawable.
//
// Events: FingerDown / FingerMotion / FingerUp (platform::Event: fingerId, x / y in pixels, fx / fy = 0..1 of the view;
// a cancelled touch also ends with FingerUp, as on the web backend). The game loop feeds them to Input::FeedTouch like
// every backend's finger events, and the device model (okay/Input/DeviceModel) sees touch as the active device through
// DeviceRegistry::Tick following Input::LastDevice; nothing here calls it.
//
// Written from Apple's UIKit documentation (UITouch, UITouch.Phase, UIResponder touchesBegan / Moved / Ended / Cancelled,
// UIView.contentScaleFactor). No other project's code.
#include "okay/Platform/Platform.hpp"

#include <cstdint>
#include <vector>

namespace okay::ios {

/// UITouch.Phase, the values the engine cares about (began, moved, stationary, ended, cancelled).
enum class TouchPhase : std::uint8_t { Began, Moved, Stationary, Ended, Cancelled };

class TouchIds {
public:
    static constexpr int kMaxTouches = 20;   // more than any iPhone or iPad reports at once

    /// The view's size in pixels (the drawable) and points per pixel scale (contentScaleFactor).
    void SetView(int widthPx, int heightPx, float scale) {
        w_ = widthPx > 0 ? widthPx : 1;
        h_ = heightPx > 0 ? heightPx : 1;
        scale_ = scale > 0.0f ? scale : 1.0f;
    }
    int Active() const { int n = 0; for (const Slot& s : slots_) n += s.used ? 1 : 0; return n; }
    /// The finger id of a live touch, -1 when the touch is not known.
    int IdOf(std::uintptr_t touch) const {
        for (int i = 0; i < kMaxTouches; ++i) if (slots_[i].used && slots_[i].touch == touch) return i;
        return -1;
    }

    /// One touch from one UIKit call. `xPt`, `yPt` = locationInView: in points. Appends the events it makes to `out`.
    void Feed(std::uintptr_t touch, TouchPhase ph, float xPt, float yPt, std::uint32_t timeMs, std::vector<platform::Event>& out) {
        int id = IdOf(touch);
        const int px = Px(xPt), py = Px(yPt);
        if (ph == TouchPhase::Began) {
            if (id >= 0) Emit(platform::EventType::FingerUp, id, slots_[id].x, slots_[id].y, timeMs, out);   // a lost end: close it
            if (id < 0) for (int i = 0; i < kMaxTouches; ++i) if (!slots_[i].used) { id = i; break; }
            if (id < 0) return;   // more fingers than slots: ignore the extra one
            slots_[id] = Slot{true, touch, px, py};
            Emit(platform::EventType::FingerDown, id, px, py, timeMs, out);
            return;
        }
        if (id < 0) return;   // a touch that began before we were listening (or after the slots filled)
        if (ph == TouchPhase::Moved) {
            if (px == slots_[id].x && py == slots_[id].y) return;
            slots_[id].x = px; slots_[id].y = py;
            Emit(platform::EventType::FingerMotion, id, px, py, timeMs, out);
            return;
        }
        if (ph == TouchPhase::Stationary) return;
        Emit(platform::EventType::FingerUp, id, px, py, timeMs, out);   // ended or cancelled
        slots_[id] = Slot{};
    }
    /// Every live touch ends (the app resigned active, the view went away).
    void CancelAll(std::uint32_t timeMs, std::vector<platform::Event>& out) {
        for (int i = 0; i < kMaxTouches; ++i)
            if (slots_[i].used) { Emit(platform::EventType::FingerUp, i, slots_[i].x, slots_[i].y, timeMs, out); slots_[i] = Slot{}; }
    }

private:
    struct Slot { bool used = false; std::uintptr_t touch = 0; int x = 0, y = 0; };
    int Px(float pt) const { const float v = pt * scale_; return (int)(v < 0 ? v - 0.5f : v + 0.5f); }
    void Emit(platform::EventType t, int id, int x, int y, std::uint32_t timeMs, std::vector<platform::Event>& out) const {
        platform::Event e;
        e.type = t; e.timestampMs = timeMs; e.windowId = 1;
        e.fingerId = id; e.x = x; e.y = y;
        e.fx = (float)x / (float)w_; e.fy = (float)y / (float)h_;
        out.push_back(e);
    }
    Slot slots_[kMaxTouches];
    int w_ = 1, h_ = 1;
    float scale_ = 1.0f;
};

} // namespace okay::ios
