#pragma once
#include "okay/Scene/Component.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Components/ScriptComponent.hpp"
#include "okay/Components/UIAnchor.hpp"
#include "okay/Components/UIWorldContext.hpp"   // UIToLocal
#include "okay/Components/UITouchScroll.hpp"    // UIWidgetPointer: the mouse or this widget\'s own finger
#include "okay/UI/UIShape.hpp"
#include "okay/Render/Color.hpp"
#include "okay/Math/Vec2.hpp"
#include "okay/Math/Mathf.hpp"
#include "okay/Input/Input.hpp"

namespace okay {

/// A numeric stepper: a [-] button, the current value, and a [+] button, for
/// picking a quantity (lives, difficulty, count…). Clicking an end button nudges
/// `value` by `step`, clamped to [minValue, maxValue], and fires the sibling
/// ScriptComponent's on_change() handler. Position/size are window pixels.
class UIStepper final : public Behaviour {
public:
    Vec2  position{20.0f, 20.0f};
    Vec2  size{160.0f, 32.0f};
    float value = 0.0f;
    float minValue = 0.0f;
    float maxValue = 10.0f;
    float step = 1.0f;
    bool  wholeNumbers = true;          // round to integers
    bool  wrap = false;                 // wrap past the ends instead of clamping
    Color background = Color::FromBytes(40, 40, 50);
    Color button     = Color::FromBytes(90, 140, 220);
    Color textColor  = Color::White;
    UIAnchor anchor = UIAnchor::TopLeft;
    UIShape shape = UIShape::Rounded;
    float cornerRadius = 5.0f;

    enum class Part { None, Minus, Plus };

    bool interactable = true;
    bool focusable = true;
    bool IsFocused() const { return m_focused; }
    void SetFocused(bool f) { m_focused = f; }

    /// Width of each end button (a square based on the height).
    float ButtonWidth() const {
        Vec2 o, sz; UIControlRect(anchor, position, size, o, sz);
        return Mathf::Min(sz.y, sz.x * 0.4f);
    }

    /// Which part the local-space (anchored) point hits.
    Part PartAt(const Vec2& p) const {
        Vec2 o, sz; UIControlRect(anchor, position, size, o, sz);
        if (p.x < o.x || p.y < o.y || p.x > o.x + sz.x || p.y > o.y + sz.y) return Part::None;
        float bw = Mathf::Min(sz.y, sz.x * 0.4f);
        if (p.x <= o.x + bw)            return Part::Minus;
        if (p.x >= o.x + sz.x - bw)     return Part::Plus;
        return Part::None;
    }

    /// A screen point mapped into this widget's own frame (where it is really drawn:
    /// inside its UI parent, at the Canvas scale). See UIToLocal.
    Vec2 ToLocal(const Vec2& p) const {
        Vec2 o, sz;
        return UIControlPoint(gameObject, anchor, position, size, p, o, sz);
    }
    bool Contains(const Vec2& sp) const {
        Vec2 o, sz, p = UIControlPoint(gameObject, anchor, position, size, sp, o, sz);
        return p.x >= o.x && p.y >= o.y && p.x <= o.x + sz.x && p.y <= o.y + sz.y;
    }

    void SetValue(float v) {
        float nv = v;
        float span = maxValue - minValue;
        if (wrap && span > 0.0f) {
            // Stepping past an end wraps to the other end (Easy<->Hard style).
            if (nv > maxValue)      nv = minValue;
            else if (nv < minValue) nv = maxValue;
        } else {
            nv = Mathf::Clamp(nv, minValue, maxValue);
        }
        if (wholeNumbers) nv = Mathf::Round(nv);
        if (nv == value) return;
        value = nv;
        Fire();
    }
    void Step(float dir) { SetValue(value + dir * step); }

    void Update(float) override {
        if (!interactable) { m_ptr.Reset(); return; }
        // The mouse steps on press; a finger (its own, so two steppers work at once) steps when lifted without dragging, by
        // the end it landed on. A finger just outside a small stepper (the touch-target margin) counts for the nearer end.
        m_ptr.Update(this, [this](const Vec2& p) { return Contains(p); },
                     [this](const Vec2& p) { return UITouchNearRect(gameObject, anchor, position, size, p); }, /*dragCancels*/ true);
        if (!m_ptr.tap) return;
        Vec2 o, sz; UIControlRect(anchor, position, size, o, sz);
        Vec2 lp = ToLocal(m_ptr.finger ? m_ptr.touch.start : m_ptr.pos);
        lp.x = Mathf::Clamp(lp.x, o.x, o.x + sz.x); lp.y = Mathf::Clamp(lp.y, o.y, o.y + sz.y);
        const Part part = PartAt(lp);
        if (part == Part::Minus) Step(-1.0f);
        else if (part == Part::Plus) Step(1.0f);
    }

private:
    UIWidgetPointer m_ptr;
    void Fire() {
        if (gameObject)
            if (auto* sc = gameObject->GetComponent<ScriptComponent>())
                if (sc->VM()) sc->VM()->CallEvent("on_change");
    }
    bool m_focused = false;
};

} // namespace okay
