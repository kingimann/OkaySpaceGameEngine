#pragma once
#include "okay/Scene/Component.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Components/ScriptComponent.hpp"
#include "okay/Components/UIAnchor.hpp"
#include "okay/Components/UIWorldContext.hpp"   // UIToLocal
#include "okay/Components/UITouchScroll.hpp"    // UIWidgetPointer: the mouse or this widget's own finger
#include "okay/Render/Color.hpp"
#include "okay/Math/Vec2.hpp"
#include "okay/Math/Mathf.hpp"
#include "okay/Input/Input.hpp"

namespace okay {

/// A star-rating control: `count` stars, `value` of them filled. The player clicks
/// a star to set the rating (left half = a half-star when allowHalf); read-only
/// mode just displays a score. Fires the sibling ScriptComponent's on_change().
/// Position/size are window pixels; stars are laid out across the width.
class UIRating final : public Behaviour {
public:
    Vec2  position{20.0f, 20.0f};
    Vec2  size{180.0f, 32.0f};
    int   count = 5;                    // number of stars
    float value = 3.0f;                 // filled stars (may be fractional)
    bool  allowHalf = false;            // half-star precision
    bool  readOnly = false;             // display only (no click to set)
    Color on  = Color::FromBytes(245, 200, 70);   // filled star
    Color off = Color::FromBytes(70, 70, 84);      // empty star
    UIAnchor anchor = UIAnchor::TopLeft;

    bool focusable = true;
    bool IsFocused() const { return m_focused; }
    void SetFocused(bool f) { m_focused = f; }

    float CellWidth() const {
        Vec2 o, sz; UIControlRect(anchor, position, size, o, sz);
        return count > 0 ? sz.x / (float)count : sz.x;
    }

    /// A screen point mapped into this widget's own frame (where it is really drawn:
    /// inside its UI parent, at the Canvas scale). See UIToLocal.
    Vec2 ToLocal(const Vec2& p) const {
        Vec2 o, sz;
        return UIControlPoint(gameObject, anchor, position, size, p, o, sz);
    }
    /// Star index (0..count-1) under the anchored point, or -1 if outside.
    int StarAt(const Vec2& p) const {
        Vec2 o, sz; UIControlRect(anchor, position, size, o, sz);
        if (p.x < o.x || p.y < o.y || p.x > o.x + sz.x || p.y > o.y + sz.y) return -1;
        float cw = count > 0 ? sz.x / (float)count : sz.x;
        if (cw <= 0.0f) return -1;
        int i = (int)((p.x - o.x) / cw);
        return Mathf::Clamp(i, 0, count - 1);
    }

    /// The value to draw: the live hover preview while the pointer is over the
    /// stars, otherwise the committed value. Lets the renderer light up stars as
    /// the player sweeps across them (and back down) before they click.
    float DisplayValue() const { return (!readOnly && m_hovering) ? m_hoverValue : value; }

    /// Fill fraction (0, 0.5 or 1) of star `i` for the displayed value.
    float StarFill(int i) const {
        float f = DisplayValue() - (float)i;
        if (f >= 1.0f) return 1.0f;
        if (f <= 0.0f) return 0.0f;
        return allowHalf ? (f >= 0.5f ? 0.5f : 0.0f) : (f >= 0.5f ? 1.0f : 0.0f);
    }

    /// The rating the pointer `p` maps to (1..count, or half-steps when allowHalf):
    /// the star it's over, minus a half if it's on that star's left half.
    float ValueAt(const Vec2& p) const {
        int i = StarAt(p);
        if (i < 0) return value;
        float v = (float)(i + 1);
        if (allowHalf) {
            Vec2 o, box; UIControlRect(anchor, position, size, o, box);
            float cw = count > 0 ? box.x / (float)count : box.x;
            float local = (p.x - o.x) - (float)i * cw;
            if (local < cw * 0.5f) v -= 0.5f;            // left half = half star
        }
        return v;
    }

    void SetValue(float v) {
        float nv = Mathf::Clamp(v, 0.0f, (float)count);
        if (!allowHalf) nv = Mathf::Round(nv);
        if (nv == value) return;
        value = nv;
        if (gameObject)
            if (auto* sc = gameObject->GetComponent<ScriptComponent>())
                if (sc->VM()) sc->VM()->CallEvent("on_change");
    }

    void Update(float) override {
        if (readOnly) { m_hovering = false; m_ptr.Reset(); return; }
        if (Input::PointerIsTouch() || m_ptr.touch.tracking) {
            // A finger has no hover: a tap (lifted without dragging, this widget's own finger) sets the star it landed on;
            // a finger just outside a small row (the touch-target margin) counts for the nearest star.
            m_ptr.Update(this, [this](const Vec2& p) { return StarAt(ToLocal(p)) >= 0; },
                         [this](const Vec2& p) { return UITouchNearRect(gameObject, anchor, position, size, p); }, /*dragCancels*/ true);
            m_hovering = false;
            if (m_ptr.tap) {
                Vec2 o, sz; UIControlRect(anchor, position, size, o, sz);
                Vec2 lp = ToLocal(m_ptr.touch.start);
                lp.x = Mathf::Clamp(lp.x, o.x, o.x + sz.x); lp.y = Mathf::Clamp(lp.y, o.y, o.y + sz.y);
                float v = ValueAt(lp);
                if (v == value) v = 0.0f;
                SetValue(v);
            }
            return;
        }
        Vec2 m = ToLocal(Input::MousePosition());   // StarAt / ValueAt work in the widget's frame
        m_hovering = StarAt(m) >= 0;                      // pointer is over the stars
        if (!m_hovering) return;
        m_hoverValue = ValueAt(m);                         // live preview as you sweep
        if (Input::GetMouseButtonDown(0)) {
            float v = m_hoverValue;
            if (v == value) v = 0.0f;                      // click the set value again to clear
            SetValue(v);
        }
    }

private:
    UIWidgetPointer m_ptr;
    bool  m_focused = false;
    bool  m_hovering = false;
    float m_hoverValue = 0.0f;
};

} // namespace okay
