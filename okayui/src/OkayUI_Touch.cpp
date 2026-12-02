#include "OkayUI_ContextState.hpp"
// OkayUI on phones and tablets: fingers driving the pointer (tap, drag-to-scroll with momentum, long press, pinch, touch targets), the
// safe area, the on-screen keyboard (show / hide callback, the focused field scrolled above it) and the display scale. The API is in
// okay/UI/OkayUI.hpp ("Phones and tablets"); the widgets call the hooks declared in OkayUIInternal.hpp.
//
// Written for OkaySpace from the platforms' documented touch behaviour (Apple's Human Interface Guidelines and UIScrollView
// documentation, Android's ViewConfiguration and scrolling guides: a tap fires on the lift; a drag past a small "touch slop" distance
// scrolls the content under the finger and cancels the press; a flick keeps the content moving and it slows down; a finger that lands
// on moving content stops it; a long press after about half a second; touch targets of 44 points / 48 dp). The fling and target maths
// are okay/Input/TouchMath.hpp (shared with the engine's game UI) and the long press and pinch come from okay::GestureRecognizer.
// No code from any other project.
#include <cmath>
#include <vector>
#include "okay/UI/OkayUI.hpp"
#include "okay/UI/OkayUICompat.hpp"
#include "OkayUIInternal.hpp"
#include "okay/Input/GestureRecognizer.hpp"
#include "okay/Input/TouchMath.hpp"

namespace OkayUI {
using namespace ui_core;

namespace {

enum TouchMode : int {
    Mode_Idle = 0,
    Mode_Pending,    // a finger is down and has not moved past the slop: it is a press (or a long press to come)
    Mode_Dragging,   // it moved, but not on a region that scrolls that way: the press goes on as a drag (a slider)
    Mode_Scrolling,  // it moved on a scrolling region: the region follows the finger, the press was cancelled
    Mode_Fling,      // the finger lifted from a scroll: the region glides on and slows down
    Mode_LongHeld,   // a long press fired: the finger is still down, nothing more happens until the lift
    Mode_Multi,      // two or more fingers: a pinch, no press
};

struct TouchState {
    TouchSettings set;
    int    mode = Mode_Idle;
    bool   hasPrimary = false;
    long long primary = 0;
    float  pressX = 0.0f, pressY = 0.0f, lastX = 0.0f, lastY = 0.0f;
    bool   caught = false;           // the finger landed on gliding content: it stopped it, and does not click
    bool   pointerTouch = false;     // TouchActive()
    float  rawX = 0.0f, rawY = 0.0f; // the host's mouse as last seen (a change gives the pointer back to the mouse)
    bool   rawDown = false, rawRight = false, rawSeen = false;
    // the pointer OkayUI is shown this frame while touch drives it
    float  ptrX = 0.0f, ptrY = 0.0f;
    bool   ptrDown = false, ptrAway = true, ptrRight = false;
    int    rightClick = 0;           // 2: the right button is down this frame, 1: up this frame (a long press's right click)
    // scrolling regions: the one under the press (the smallest that scrolls), collected while the frame is built
    int    candPrev = 0, candCur = 0;
    float  candArea = 0.0f;
    int    target = 0;
    float  pending = 0.0f;           // how far the target scrolls this frame (points, + = content moves up)
    float  velocity = 0.0f;          // points per second, in scroll terms
    float  pull = 0.0f;              // pull to refresh: how far the finger has dragged the target past its top (GetTouchPull)
    float  pullDone = 0.0f;          // > 0 on the frame the finger lifted after a pull: how far it had gone
    // gestures
    okay::GestureRecognizer rec;
    bool   longNow = false;
    float  longX = 0.0f, longY = 0.0f;
    Pinch  pinch;
    double lastT = -1.0;
    // the on-screen keyboard
    TextInputCallback kbFn = nullptr;
    void*  kbUser = nullptr;
    bool   kbShown = false;
    float  kbInset = 0.0f;
    int    reveal = 0;               // frames left to scroll the focused field above the keyboard
    bool   revealHandled = false;
    // the safe area and the display scale
    float  safeL = 0.0f, safeT = 0.0f, safeR = 0.0f, safeB = 0.0f;
    float  scale = 1.0f;
};
TouchState g_touch;

constexpr float kAway = -100000.0f;   // where the pointer goes when no finger is on the screen (nothing is under it)

float sane(float v, float lo, float hi, float dflt) { return std::isfinite(v) ? (v < lo ? lo : (v > hi ? hi : v)) : dflt; }

const TouchPoint* findTouch(const Input& in, long long id) {
    for (int i = 0; i < in.touchCount && i < kMaxTouches; ++i) if (in.touches[i].id == id) return &in.touches[i];
    return nullptr;
}
bool liveTouch(const TouchPoint& p) { return p.phase != Touch_Ended && p.phase != Touch_Cancelled; }

// The press the primary finger made is not a click: the widget that took it lets go (BeginFrame then sees the button go up with no
// widget active, so nothing fires).
void cancelPress(TouchState& t) { g_active = 0; t.ptrDown = false; }

void feedGestures(TouchState& t, const Input& in, double now) {
    okay::GestureSettings gs = t.rec.Settings();
    gs.moveSlop = t.set.slop > 0.0f ? t.set.slop : 1.0f;
    gs.longPressSeconds = t.set.longPressSeconds > 0.0f ? t.set.longPressSeconds : 0.5f;
    t.rec.SetSettings(gs);
    std::vector<okay::GestureEvent> ev;
    for (int i = 0; i < in.touchCount && i < kMaxTouches; ++i) {
        const TouchPoint& p = in.touches[i];
        if (p.phase == Touch_Cancelled) { t.rec.Cancel(p.id); continue; }
        if (p.phase == Touch_Stationary && t.rec.Tracking(p.id)) continue;
        okay::TouchSample s;
        s.id = p.id; s.x = p.x; s.y = p.y; s.time = now;
        s.phase = p.phase == Touch_Began ? 0 : (p.phase == Touch_Ended ? 2 : 1);
        t.rec.Feed(s, ev);
    }
    t.rec.Advance(now, ev);
    for (const okay::GestureEvent& e : ev)
        if (e.kind == okay::GestureKind::LongPress && t.mode == Mode_Pending && t.hasPrimary) {
            const TouchPoint* p = findTouch(in, t.primary);
            if (p && liveTouch(*p)) { t.longNow = true; t.longX = p->x; t.longY = p->y; }
        }
    // the pinch: the recogniser's scale of the first two fingers, and the point between them
    const float prevScale = t.pinch.active ? t.pinch.scale : 1.0f;
    if (t.rec.Pinching()) {
        const TouchPoint* a = nullptr; const TouchPoint* b = nullptr;
        for (int i = 0; i < in.touchCount && i < kMaxTouches; ++i)
            if (liveTouch(in.touches[i])) { if (!a) a = &in.touches[i]; else if (!b) b = &in.touches[i]; }
        t.pinch.active = true;
        t.pinch.scale = t.rec.PinchScale();
        t.pinch.delta = prevScale > 0.0f ? t.pinch.scale / prevScale : 1.0f;
        if (a && b) { t.pinch.centerX = (a->x + b->x) * 0.5f; t.pinch.centerY = (a->y + b->y) * 0.5f; }
    } else {
        t.pinch = Pinch();
    }
}

} // namespace

// ---- the frame ------------------------------------------------------------------------------------------------------------------
const Input& ui_core::touchFrameStart(const Input& raw, Input& out) {
    TouchState& t = g_touch;
    const double now = raw.time > 0.0 ? raw.time : (double)(g_frameCount + 1) / 60.0;
    float dt = 1.0f / 60.0f;
    if (t.lastT >= 0.0 && now > t.lastT) dt = (float)std::min(now - t.lastT, 0.1);
    t.lastT = now;
    t.longNow = false;
    t.candPrev = t.candCur; t.candCur = 0; t.candArea = 0.0f;
    t.pending = 0.0f;
    t.revealHandled = false;
    t.pullDone = 0.0f;

    // The host's mouse moved or clicked while no finger is down: the mouse has the pointer again.
    const bool fingers = raw.touchCount > 0;
    if (!fingers && t.rawSeen && (raw.mouseX != t.rawX || raw.mouseY != t.rawY || (raw.mouseDown && !t.rawDown) || (raw.rightDown && !t.rawRight)))
        t.pointerTouch = false;
    t.rawX = raw.mouseX; t.rawY = raw.mouseY; t.rawDown = raw.mouseDown; t.rawRight = raw.rightDown; t.rawSeen = true;
    if (fingers) t.pointerTouch = true;

    if (!fingers && t.mode == Mode_Idle && !t.hasPrimary && t.rightClick == 0) {
        if (t.pinch.active) t.pinch = Pinch();
        if (!t.pointerTouch) return raw;   // a desktop, or the mouse is back: exactly the host's input
        out = raw;
        out.mouseX = out.mouseY = kAway; out.mouseDown = false; out.rightDown = false;
        return out;
    }

    feedGestures(t, raw, now);

    // The primary finger: the first one down while none is.
    if (!t.hasPrimary) {
        for (int i = 0; i < raw.touchCount && i < kMaxTouches; ++i) {
            const TouchPoint& p = raw.touches[i];
            if (p.phase != Touch_Began) continue;
            int live = 0;
            for (int k = 0; k < raw.touchCount && k < kMaxTouches; ++k) if (liveTouch(raw.touches[k])) ++live;
            if (live > 1 || t.mode == Mode_Multi) break;   // a second finger of a pinch is never a press
            t.hasPrimary = true; t.primary = p.id;
            t.caught = t.mode == Mode_Fling;                // landing on gliding content stops it
            t.mode = Mode_Pending;
            t.pressX = t.lastX = p.x; t.pressY = t.lastY = p.y;
            t.velocity = 0.0f;
            t.ptrX = p.x; t.ptrY = p.y; t.ptrAway = t.caught; t.ptrDown = !t.caught;
            break;
        }
    }

    int live = 0;
    for (int i = 0; i < raw.touchCount && i < kMaxTouches; ++i) if (liveTouch(raw.touches[i])) ++live;
    const TouchPoint* p = t.hasPrimary ? findTouch(raw, t.primary) : nullptr;
    const bool lost = t.hasPrimary && !p;   // the host dropped it without a lift: a cancel
    const bool cancelled = lost || (p && p->phase == Touch_Cancelled);
    const bool ended = cancelled || (p && p->phase == Touch_Ended);
    const float x = p ? p->x : t.lastX, y = p ? p->y : t.lastY;
    const float slop = t.set.slop > 0.0f ? t.set.slop : 0.0f;
    bool lift = false;   // the finger lifts this frame: the pointer is shown up where it was, then leaves

    switch (t.mode) {
    case Mode_Pending:
        if (live >= 2) { cancelPress(t); t.mode = Mode_Multi; t.ptrAway = true; t.hasPrimary = false; break; }
        if (cancelled) { cancelPress(t); t.mode = Mode_Idle; t.ptrAway = true; t.hasPrimary = false; break; }
        if (t.longNow) {
            if (t.set.longPressRightClick) { cancelPress(t); t.rightClick = 2; }
            t.mode = Mode_LongHeld;
            t.ptrX = x; t.ptrY = y; t.ptrAway = false;
            if (ended) { t.mode = Mode_Idle; t.hasPrimary = false; lift = true; }
            break;
        }
        {
            const float dx = x - t.pressX, dy = y - t.pressY;
            if (dx * dx + dy * dy > slop * slop) {
                if (t.candPrev != 0 && std::fabs(dy) >= std::fabs(dx)) {   // a scroll: the region follows the finger, from where it landed
                    t.mode = Mode_Scrolling; t.target = t.candPrev;
                    cancelPress(t); t.ptrAway = true;
                    t.pending = -dy;
                    t.velocity = okay::FlingTrack(okay::Vec2{0.0f, 0.0f}, okay::Vec2{0.0f, -dy}, dt).y;
                } else if (!t.caught) {
                    t.mode = Mode_Dragging;
                }
            }
        }
        if (t.mode != Mode_Scrolling) { t.ptrX = x; t.ptrY = y; }
        if (ended) {
            t.hasPrimary = false;
            if (t.mode == Mode_Scrolling) { t.mode = std::fabs(t.velocity) > okay::kFlingStopSpeed ? Mode_Fling : Mode_Idle; }
            else { t.mode = Mode_Idle; t.ptrDown = false; lift = !t.caught; }
        }
        break;
    case Mode_Dragging:
        t.ptrX = x; t.ptrY = y;
        if (cancelled) { cancelPress(t); t.mode = Mode_Idle; t.ptrAway = true; t.hasPrimary = false; }
        else if (ended) { t.ptrDown = false; t.mode = Mode_Idle; t.hasPrimary = false; lift = true; }
        break;
    case Mode_Scrolling: {
        const float moved = -(y - t.lastY);
        t.pending = moved;
        // a lift reports where the finger already was: that is not the finger stopping, so it does not halve the fling speed
        if (!(ended && moved == 0.0f)) t.velocity = okay::FlingTrack(okay::Vec2{0.0f, t.velocity}, okay::Vec2{0.0f, moved}, dt).y;
        if (ended) {
            t.hasPrimary = false;
            if (cancelled) t.velocity = 0.0f;
            if (t.pull > 0.0f) {   // the lift after a pull: reported once (not after a cancel), and the region does not glide
                if (!cancelled) t.pullDone = t.pull;
                t.pull = 0.0f;
                t.velocity = 0.0f;
            }
            t.mode = std::fabs(t.velocity) > okay::kFlingStopSpeed ? Mode_Fling : Mode_Idle;
        }
        break;
    }
    case Mode_Fling: {
        okay::Vec2 v{0.0f, t.velocity};
        t.pending = okay::FlingStep(v, t.set.friction > 0.0f ? t.set.friction : 4.0f, dt).y;
        t.velocity = v.y;
        if (t.velocity == 0.0f) t.mode = Mode_Idle;
        break;
    }
    case Mode_LongHeld:
        t.ptrX = x; t.ptrY = y;
        if (ended) { t.mode = Mode_Idle; t.hasPrimary = false; lift = !cancelled; t.ptrAway = cancelled; }
        break;
    case Mode_Multi:
        t.hasPrimary = false;
        if (live == 0) t.mode = Mode_Idle;
        break;
    default:
        if (ended) t.hasPrimary = false;
        break;
    }
    if (p) { t.lastX = p->x; t.lastY = p->y; }
    if (t.mode == Mode_Idle && !t.hasPrimary && !lift && t.rightClick == 0) t.ptrAway = true;

    out = raw;
    if (!t.pointerTouch) return out;   // the mouse moved during a glide: the glide goes on, the mouse keeps the pointer
    const bool away = t.ptrAway && !lift;
    out.mouseX = away ? kAway : t.ptrX;
    out.mouseY = away ? kAway : t.ptrY;
    out.mouseDown = !away && t.ptrDown && (t.mode == Mode_Pending || t.mode == Mode_Dragging) && !t.caught;
    out.rightDown = t.rightClick == 2;
    out.middleDown = false;
    if (t.rightClick > 0) --t.rightClick;
    if (lift) t.ptrAway = true;   // the next frame has no pointer
    return out;
}

void ui_core::touchFrameEnd() {
    TouchState& t = g_touch;
    const bool want = g_focus != 0;
    if (want != t.kbShown) {
        t.kbShown = want;
        t.reveal = want ? 3 : 0;
        if (t.kbFn) t.kbFn(want, g_ime, t.kbUser);
    }
    if (t.reveal > 0 && !t.revealHandled) --t.reveal;
}

void ui_core::touchReset() {
    const TextInputCallback fn = g_touch.kbFn; void* user = g_touch.kbUser;
    g_touch = TouchState();
    g_touch.kbFn = fn; g_touch.kbUser = user;   // the host's hook stays (it is not UI state)
    g_io.DisplayFramebufferScale = Vec2{1.0f, 1.0f};
}

float ui_core::touchScroll(int id, float x, float y, float w, float h, float scroll, float maxScroll) {
    TouchState& t = g_touch;
    if (id == 0) return scroll;
    // the region under the press: the smallest one that scrolls
    if (t.mode == Mode_Pending && t.hasPrimary && maxScroll > 0.0f && pointIn(t.pressX, t.pressY, x, y, w, h)) {
        const float area = w * h;
        if (t.candCur == 0 || area < t.candArea) { t.candCur = id; t.candArea = area; }
    }
    if ((t.mode == Mode_Scrolling || t.mode == Mode_Fling) && t.target == id && t.pending != 0.0f) {
        float move = t.pending;
        t.pending = 0.0f;
        if (t.mode == Mode_Scrolling && t.hasPrimary) {
            if (t.pull > 0.0f && move > 0.0f) { const float back = std::min(move, t.pull); t.pull -= back; move -= back; }   // back up: the pull first
            if (scroll + move < 0.0f) { t.pull += -(scroll + move); move = -scroll; }   // down past the top: a pull, the region stays
        }
        scroll += move;
        if (scroll <= 0.0f) { scroll = 0.0f; if (t.mode == Mode_Fling) { t.velocity = 0.0f; t.mode = Mode_Idle; } }
        if (scroll >= maxScroll) { scroll = maxScroll > 0.0f ? maxScroll : 0.0f; if (t.mode == Mode_Fling) { t.velocity = 0.0f; t.mode = Mode_Idle; } }
    }
    return scroll;
}

void ui_core::touchReveal(float x, float y, float w, float h, float* scroll, float maxScroll) {
    TouchState& t = g_touch;
    if (t.reveal <= 0 || t.revealHandled || !scroll || !g_ime.valid) return;
    const Rect& c = g_ime.caret;
    if (c.x < x || c.x > x + w || c.y < y || c.y > y + h) return;   // the field with the keyboard is not in this region
    t.revealHandled = true;
    t.reveal = 0;
    const float margin = 8.0f;
    float visibleBottom = y + h;
    if (t.kbInset > 0.0f && g_dispH > 0.0f) visibleBottom = std::min(visibleBottom, g_dispH - t.kbInset);
    const float over = c.y + c.h + margin - visibleBottom;
    if (over > 0.0f) {
        *scroll += over;
        if (*scroll > maxScroll) *scroll = maxScroll > 0.0f ? maxScroll : 0.0f;
    }
}

bool ui_core::hitTouch(float x, float y, float w, float h) {
    const TouchState& t = g_touch;
    if (t.pointerTouch && t.set.minTargetSize > 0.0f) {
        const okay::Vec2 r = okay::TouchTargetReach(okay::Vec2{w, h}, t.set.minTargetSize);
        x -= r.x; y -= r.y; w += 2.0f * r.x; h += 2.0f * r.y;
    }
    return hit(x, y, w, h);
}

void ui_core::safeContentInsets(float x, float y, float w, float h, float& l, float& tp, float& r, float& b) {
    const TouchState& t = g_touch;
    l = tp = r = b = 0.0f;
    if (t.safeL <= 0.0f && t.safeT <= 0.0f && t.safeR <= 0.0f && t.safeB <= 0.0f) return;
    const Rect s = GetSafeRect();
    l = std::max(0.0f, s.x - x);
    tp = std::max(0.0f, s.y - y);
    if (g_dispW > 0.0f) r = std::max(0.0f, (x + w) - (s.x + s.w));
    if (g_dispH > 0.0f) b = std::max(0.0f, (y + h) - (s.y + s.h));
}

float ui_core::displayScale() { return g_touch.scale; }

// ---- the API --------------------------------------------------------------------------------------------------------------------
void SetTouchSettings(const TouchSettings& s) {
    TouchSettings v = s;
    v.slop = sane(v.slop, 0.0f, 200.0f, 10.0f);
    v.longPressSeconds = sane(v.longPressSeconds, 0.05f, 10.0f, 0.5f);
    v.friction = sane(v.friction, 0.1f, 100.0f, 4.0f);
    v.minTargetSize = sane(v.minTargetSize, 0.0f, 200.0f, 0.0f);
    g_touch.set = v;
}
TouchSettings GetTouchSettings() { return g_touch.set; }
bool TouchActive() { return g_touch.pointerTouch; }
bool IsLongPressed(float* x, float* y) {
    if (!g_touch.longNow) return false;
    if (x) *x = g_touch.longX;
    if (y) *y = g_touch.longY;
    return true;
}
Pinch GetPinch() { return g_touch.pinch; }
bool IsTouchScrolling() { return g_touch.mode == Mode_Scrolling || g_touch.mode == Mode_Fling; }
TouchPull GetTouchPull() {
    TouchPull p;
    const TouchState& t = g_touch;
    if (t.pullDone > 0.0f) { p.distance = t.pullDone; p.released = true; }
    else if (t.mode == Mode_Scrolling && t.hasPrimary && t.pull > 0.0f) { p.distance = t.pull; p.held = true; }
    return p;
}

void SetSafeArea(float left, float top, float right, float bottom) {
    g_touch.safeL = sane(left, 0.0f, 1.0e5f, 0.0f); g_touch.safeT = sane(top, 0.0f, 1.0e5f, 0.0f);
    g_touch.safeR = sane(right, 0.0f, 1.0e5f, 0.0f); g_touch.safeB = sane(bottom, 0.0f, 1.0e5f, 0.0f);
}
Rect GetSafeRect() {
    const TouchState& t = g_touch;
    Rect r;
    r.x = t.safeL; r.y = t.safeT;
    r.w = std::max(0.0f, g_dispW - t.safeL - t.safeR);
    r.h = std::max(0.0f, g_dispH - t.safeT - t.safeB);
    return r;
}

void SetTextInputCallback(TextInputCallback fn, void* user) { g_touch.kbFn = fn; g_touch.kbUser = user; }
void SetKeyboardInset(float bottom) {
    const float v = sane(bottom, 0.0f, 1.0e5f, 0.0f);
    if (v != g_touch.kbInset && v > 0.0f && g_touch.kbShown) g_touch.reveal = 3;
    g_touch.kbInset = v;
}
float GetKeyboardInset() { return g_touch.kbInset; }

void SetDisplayScale(float pixelsPerPoint) {
    g_touch.scale = sane(pixelsPerPoint, 0.25f, 16.0f, 1.0f);
    g_io.DisplayFramebufferScale = Vec2{g_touch.scale, g_touch.scale};
}
float GetDisplayScale() { return g_touch.scale; }

} // namespace OkayUI

// ---- What belongs to one context (OkayUI_ContextState.hpp: each context keeps its own copy of these) ----
namespace OkayUI {
OKAYUI_CONTEXT_STATE(
    OKAYUI_CTX_VAR(g_touch))
} // namespace OkayUI
