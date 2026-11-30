#pragma once
#include "okay/Input/Input.hpp"
#include "okay/Components/UIAnchor.hpp"
#include "okay/Components/UIWorldContext.hpp"   // UIWorld().rectOf: where a control is really drawn
#include "okay/Math/Vec2.hpp"
#include <cmath>
#include <vector>

namespace okay {

/// Finger drag-scrolling for Scroll Views and List Views: a finger that lands in
/// the view and moves past Input::kTouchDragPixels drags the content with it, and
/// a flick keeps it gliding for a moment after the lift. Step() returns the change
/// to add to the scroll offset this frame (content follows the finger, so moving
/// the finger up scrolls down).
struct UITouchScroll {
    long long id = 0;
    bool  tracking = false;   // a finger that landed here is down
    bool  dragging = false;   // ...and has moved far enough to be a drag
    Vec2  velocity{0.0f, 0.0f};
    float friction = 4.0f;    // fling slow-down rate (1/s)
    bool  scrollX = true;     // the axes the view scrolls; drags along the others are ignored
    bool  scrollY = true;

    /// `starts(p)`: a finger landing at screen point p begins a drag here (inside the
    /// view, not on a scrollbar). `toLocal(p)`: map a screen point into the view's
    /// own frame, so drags inside a scaled canvas move the content exactly with the finger.
    template <class Starts, class ToLocal>
    Vec2 Step(float dt, Starts starts, ToLocal toLocal) {
        if (!tracking)
            for (int i = 0; i < Input::TouchCount(); ++i) {
                const Input::Touch& t = Input::GetTouch(i);
                if (t.phase == Input::Touch::Phase::Began && starts(t.position)) {
                    id = t.id; tracking = true; dragging = false; velocity = {0.0f, 0.0f};
                    break;
                }
            }
        if (tracking) {
            const Input::Touch* t = nullptr;
            for (int i = 0; i < Input::TouchCount(); ++i)
                if (Input::GetTouch(i).id == id) t = &Input::GetTouch(i);
            if (!t) { tracking = false; return {0.0f, 0.0f}; }
            Vec2 d{0.0f, 0.0f};
            if (dragging) {
                d = -(toLocal(t->position) - toLocal(t->position - t->delta));
            } else if ((t->position - t->start).SqrMagnitude() > Input::kTouchDragPixels * Input::kTouchDragPixels) {
                dragging = true;   // catch up the distance moved before it counted as a drag
                d = -(toLocal(t->position) - toLocal(t->start));
            }
            if (!scrollX) d.x = 0.0f;
            if (!scrollY) d.y = 0.0f;
            if (dragging && dt > 0.0f) velocity = velocity * 0.5f + (d / dt) * 0.5f;
            if (t->phase == Input::Touch::Phase::Ended) {
                tracking = false;
                if (!dragging) velocity = {0.0f, 0.0f};
            }
            return d;
        }
        if (velocity.SqrMagnitude() < 25.0f) { velocity = {0.0f, 0.0f}; return velocity; }
        const Vec2 d = velocity * dt;
        velocity = velocity * std::exp(-friction * dt);
        return d;
    }

    /// Stop a fling (the content hit its end).
    void Stop() { velocity = {0.0f, 0.0f}; }
};

// ---- Fingers on buttons and toggles (multi-touch, touch targets) --------------------------------------------------------------
// Written for this engine from the platforms' public guidance on touch targets (Android Material: 48 dp; Apple's Human Interface
// Guidelines: 44 points; both about 7 to 9 mm) and the plain tap rules (press on the control, fire on the lift, a drag cancels).

/// The smallest area a finger should have to hit, in dp (1/160 inch, Android's density-independent pixel; an iOS point is the same
/// size near enough). A control drawn smaller still takes a finger this close around it; the mouse never gets the extra reach.
/// The scene's Event System sets it (EventSystem::minTouchTarget); 0 = off.
inline float& UIMinTouchTargetDp() { static float v = 44.0f; return v; }

/// Screen pixels per dp on the screen now (UIPhysicalScale(160): UICanvas::Dpi() / 160 on a phone or tablet, 1:1 on a desktop).
inline float UIScreenPxPerDp() { return UIPhysicalScale(160.0f); }

/// The extra reach on each side (x, y), in screen pixels, for a control drawn `drawnPx` big so a finger has at least `minDp` of
/// target (pure). Zero for a control already big enough, or minDp <= 0.
inline Vec2 UITouchReachPx(const Vec2& drawnPx, float minDp, float pxPerDp) {
    if (!(minDp > 0.0f) || !(pxPerDp > 0.0f)) return {0.0f, 0.0f};
    const float want = minDp * pxPerDp;
    const float rx = drawnPx.x < want ? (want - drawnPx.x) * 0.5f : 0.0f;
    const float ry = drawnPx.y < want ? (want - drawnPx.y) * 0.5f : 0.0f;
    return {rx, ry};
}

/// Is screen point `lp` (already mapped into the control's layout frame by UIControlPoint, whose rect is `o`, `extent`) within
/// the touch-target margin around control `go`? The margin is worked out in screen pixels (where the host says the control is
/// drawn: inside its parent, at the Canvas scale), so a small button in a scaled-down canvas still gets a whole finger.
inline bool UITouchNear(GameObject* go, const Vec2& lp, const Vec2& o, const Vec2& extent) {
    float kx = 1.0f, ky = 1.0f;   // screen pixels per layout unit
    Vec2 so, ss;
    if (go && UIWorld().rectOf && UIWorld().rectOf(go, so, ss)) {
        if (extent.x > 1e-4f && ss.x > 1e-4f) kx = ss.x / extent.x;
        if (extent.y > 1e-4f && ss.y > 1e-4f) ky = ss.y / extent.y;
    }
    const Vec2 r = UITouchReachPx({extent.x * kx, extent.y * ky}, UIMinTouchTargetDp(), UIScreenPxPerDp());
    const float rx = r.x / kx, ry = r.y / ky;
    return lp.x >= o.x - rx && lp.y >= o.y - ry && lp.x <= o.x + extent.x + rx && lp.y <= o.y + extent.y + ry;
}

/// Which control holds each finger: a control whose own shape is under the finger wins it from one that only reaches it through
/// the touch-target margin, so two small buttons side by side never both press from one tap.
struct UITouchOwner { long long id = 0; const void* owner = nullptr; bool exact = false; };
inline std::vector<UITouchOwner>& UITouchOwners() { static std::vector<UITouchOwner> v; return v; }
inline UITouchOwner* UIFindTouchOwner(long long id) {
    for (UITouchOwner& o : UITouchOwners()) if (o.id == id) return &o;
    return nullptr;
}
/// Forget fingers that are no longer on the screen (each control calls it; a few fingers, no allocation once warm).
inline void UIPruneTouchOwners() {
    std::vector<UITouchOwner>& v = UITouchOwners();
    for (std::size_t i = 0; i < v.size();) {
        bool live = false;
        for (int t = 0; t < Input::TouchCount(); ++t) if (Input::GetTouch(t).id == v[i].id) { live = true; break; }
        if (live) ++i; else { v[i] = v.back(); v.pop_back(); }
    }
}

/// One finger pressing one control (a button, a toggle). Each control follows its own finger, so two thumbs press two buttons at
/// once, and a finger that is lifted, cancelled or lost (the touch list was cleared) never leaves a press stuck. There is no hover:
/// a finger is either on the control or not. Update() returns what happened this frame:
///   Down    a finger landed on it (hold-repeat buttons fire now)
///   Tap     the finger was lifted on it without dragging (buttons fire, toggles flip)
///   Up      the finger was lifted off it, or after a drag (nothing fires)
///   Cancel  the finger moved past Input::kTouchDragPixels: it is a scroll, not a tap
///   Lost    the finger is gone without a lift, or another control took it
struct UITouchPress {
    enum class Step { None, Down, Tap, Up, Cancel, Lost };
    long long id = 0;
    bool tracking = false;    // a finger that landed here is down
    bool cancelled = false;   // ...and it became a drag
    bool inside = false;      // ...and it is over the control now

    /// `exact(p)`: the control's own shape is under screen point p. `nearHit(p)`: p is within the touch-target margin.
    /// `owner`: the control (claims the finger).
    template <class Exact, class Near>
    Step Update(const void* owner, Exact exact, Near nearHit) {
        UIPruneTouchOwners();
        if (!tracking) {
            for (int i = 0; i < Input::TouchCount(); ++i) {
                const Input::Touch& t = Input::GetTouch(i);
                if (!t.began) continue;
                const bool ex = exact(t.start);
                if (!ex && !nearHit(t.start)) continue;
                UITouchOwner* o = UIFindTouchOwner(t.id);
                if (o && o->owner != owner) {
                    if (!ex || o->exact) continue;   // someone has it, and we cannot take it from them
                    o->owner = owner; o->exact = true;
                } else if (!o) {
                    UITouchOwners().push_back(UITouchOwner{t.id, owner, ex});
                }
                id = t.id; tracking = true; cancelled = false; inside = true;
                if (t.phase == Input::Touch::Phase::Ended) return Finish(t, exact, nearHit);   // a tap inside one frame
                return Step::Down;
            }
            return Step::None;
        }
        const Input::Touch* t = nullptr;
        for (int i = 0; i < Input::TouchCount(); ++i)
            if (Input::GetTouch(i).id == id) { t = &Input::GetTouch(i); break; }
        const UITouchOwner* o = t ? UIFindTouchOwner(id) : nullptr;
        if (!t || !o || o->owner != owner) { Reset(); return Step::Lost; }
        inside = exact(t->position) || nearHit(t->position);
        if (t->phase == Input::Touch::Phase::Ended) return Finish(*t, exact, nearHit);
        if (!cancelled && (t->position - t->start).SqrMagnitude() > Input::kTouchDragPixels * Input::kTouchDragPixels) {
            cancelled = true;
            return Step::Cancel;
        }
        return Step::None;
    }
    /// Pressed now: a finger is on it and has not turned into a drag.
    bool Held() const { return tracking && !cancelled && inside; }
    void Reset() { tracking = cancelled = inside = false; }

private:
    template <class Exact, class Near>
    Step Finish(const Input::Touch& t, Exact& exact, Near& nearHit) {
        const bool moved = (t.position - t.start).SqrMagnitude() > Input::kTouchDragPixels * Input::kTouchDragPixels;
        const bool tap = !cancelled && !moved && (exact(t.position) || nearHit(t.position));
        Reset();
        return tap ? Step::Tap : Step::Up;
    }
};

} // namespace okay
