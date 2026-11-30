#include "okay/Components/UITooltip.hpp"
#include "okay/Components/UIElement.hpp"   // GetUIRect (collapses any widget)
#include "okay/Scene/GameObject.hpp"
#include "okay/Input/Input.hpp"

namespace okay {

void UITooltip::Update(float dt) {
    if (!gameObject) { m_inside = false; m_hover = 0.0f; return; }
    UIRect r = GetUIRect(gameObject);
    if (!r.valid) { m_inside = false; m_hover = 0.0f; return; }

    // Where the widget is really drawn (the host's rectOf: inside its UI parent, at
    // the Canvas scale), else its anchor against the whole canvas.
    Vec2 o, sz;
    if (!(UIWorld().rectOf && UIWorld().rectOf(gameObject, o, sz))) {
        o = r.OriginWith(r.position ? *r.position : Vec2{}, r.size, UICanvas::Width(), UICanvas::Height());
        sz = r.size;
    }
    auto in = [&](const Vec2& m) { return m.x >= o.x && m.y >= o.y && m.x <= o.x + sz.x && m.y <= o.y + sz.y; };
    if (Input::LastDevice() == Input::Device::Touch) {
        // A finger has no hover: the hint shows while a finger is held on the widget (a long press) and goes when it is lifted.
        // The mouse the OS made from the last finger stays where it was lifted, so it is not read until the real mouse moves.
        m_inside = false;
        for (int i = 0; i < Input::TouchCount(); ++i) {
            const Input::Touch& t = Input::GetTouch(i);
            if (t.phase != Input::Touch::Phase::Ended && in(t.position)) { m_inside = true; break; }
        }
    } else {
        m_inside = in(Input::MousePosition());
    }

    if (m_inside) m_hover += dt;
    else          m_hover = 0.0f;
}

} // namespace okay
