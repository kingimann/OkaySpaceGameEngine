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
#include "okay/Input/Input.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"
#include "okay/Components/UIInputField.hpp"
#include "okay/Components/UIContextMenu.hpp"
#include <cctype>
#include <string>
#include <vector>

namespace okay {

/// A screen-space dropdown / option selector: a header box
/// showing the current choice; clicking it opens a list of options below, and
/// picking one sets `value` (the selected index) and calls the sibling
/// ScriptComponent's on_change() handler. Position/size are window pixels
/// (origin top-left); each open option is `size.y` tall.
class UIDropdown final : public Behaviour {
public:
    Vec2 position{20.0f, 20.0f};
    Vec2 size{180.0f, 32.0f};
    std::vector<std::string> options{"Option A", "Option B", "Option C"};
    int  value = 0;                                 // selected option index
    bool open  = false;                             // list expanded
    Color color       = Color::FromBytes(41, 46, 59);
    Color hoverColor  = Color::FromBytes(55, 62, 80);   // highlighted option
    Color listColor   = Color::FromBytes(30, 33, 41);   // open list background
    Color textColor   = Color::White;
    Color borderColor = Color::FromBytes(255, 255, 255, 22);
    UIAnchor anchor = UIAnchor::TopLeft;
    // Silhouette + corner radius for the header (and list) — clean rounded selects.
    UIShape shape = UIShape::Rounded;
    float cornerRadius = 6.0f;
    /// Shown in the header (dimmed) when nothing is chosen (value < 0).
    std::string placeholder = "Select...";
    // grok/ui-controls — off by default, so the open list stays the old row-per-option path.
    /// A search row at the top of the open list. Typing filters `options` (not saved).
    bool searchable = false;
    /// How many matching options the open list shows. 0 = every match.
    int maxVisible = 0;
    /// Short glyph drawn in front of each option ("" = none). Not a texture.
    std::vector<std::string> optionIcons;

    void SetSearchable(bool on) { searchable = on; if (!on) m_filter.clear(); }
    void SetMaxVisible(int n) { maxVisible = n < 0 ? 0 : n; }
    void SetOptionIcon(int i, const std::string& glyph) {
        if (i < 0) return;
        if ((int)optionIcons.size() <= i) optionIcons.resize((std::size_t)i + 1);
        optionIcons[(std::size_t)i] = glyph;
    }
    bool Searchable() const { return searchable; }
    int MaxVisible() const { return maxVisible; }
    /// How many options match the filter (all of them when it is empty).
    int MatchCount() const { int n = 0; for (int i = 0; i < (int)options.size(); ++i) if (PassesFilter(i)) ++n; return n; }
    /// True when the open list holds more matches than it shows at once, so it scrolls.
    bool Scrolls() const { return maxVisible > 0 && MatchCount() > maxVisible; }
    /// First match shown (0 = the top). Always inside 0 .. matches - maxVisible.
    int ScrollOffset() const {
        if (maxVisible <= 0) return 0;
        const int top = MatchCount() - maxVisible;
        return m_scroll < 0 ? 0 : (m_scroll > top ? (top < 0 ? 0 : top) : m_scroll);
    }
    /// Scroll the list by `rows` (positive = down), clamped.
    void ScrollBy(int rows) { m_scroll = ScrollOffset() + rows; m_scroll = ScrollOffset(); }
    /// Scroll just enough that option `i` is on screen (no change if it already is or is filtered out).
    void EnsureVisible(int i) {
        if (maxVisible <= 0 || i < 0 || i >= (int)options.size() || !PassesFilter(i)) return;
        int mi = 0;
        for (int k = 0; k < i; ++k) if (PassesFilter(k)) ++mi;
        const int first = ScrollOffset();
        if (mi < first) m_scroll = mi;
        else if (mi >= first + maxVisible) m_scroll = mi - maxVisible + 1;
        m_scroll = ScrollOffset();
    }
    const std::string& Filter() const { return m_filter; }
    const std::string& IconOf(int i) const {
        static const std::string none;
        return (i >= 0 && i < (int)optionIcons.size()) ? optionIcons[(std::size_t)i] : none;
    }
    /// True when the open list is not the plain one-row-per-option list.
    bool ListExtras() const {
        if (searchable || maxVisible > 0) return true;
        for (const std::string& ic : optionIcons) if (!ic.empty()) return true;
        return false;
    }

    /// The currently selected option text (empty if none).
    const std::string& Selected() const {
        static const std::string empty;
        if (value >= 0 && value < (int)options.size()) return options[value];
        return empty;
    }

    /// Header text: the selection, or the placeholder when none is chosen.
    const std::string& HeaderText() const {
        return (value >= 0 && value < (int)options.size()) ? options[value] : placeholder;
    }
    bool HasSelection() const { return value >= 0 && value < (int)options.size(); }

    /// Set the selection by index, firing on_change if it actually changed.
    void SetValue(int v) {
        if (v < 0 || v >= (int)options.size() || v == value) return;
        value = v;
        EnsureVisible(v);
        Fire();
    }

    /// True while a press in an open scrolling list has become a drag.
    bool IsDragScrolling() const { return m_dragging; }
    bool IsHovered() const { return m_hover; }
    int  HoveredOption() const { return m_hoverOption; }   // -1 = none

    // Keyboard/gamepad menu focus (driven by NavigateUI).
    bool focusable = true;
    bool IsFocused() const { return m_focused; }
    void SetFocused(bool f) { m_focused = f; }
    /// Move the selection by `dir` (-1/+1), clamped, firing on_change.
    void Cycle(int dir) {
        int v = value + dir;
        if (v < 0) v = 0;
        if (v > (int)options.size() - 1) v = (int)options.size() - 1;
        SetValue(v);
    }

    /// A screen point mapped into this widget's own frame (where it is really drawn:
    /// inside its UI parent, at the Canvas scale). See UIToLocal.
    Vec2 ToLocal(const Vec2& p) const {
        Vec2 o, sz;
        return UIControlPoint(gameObject, anchor, position, size, p, o, sz);
    }
    /// Header rectangle (resolved, so a stretch dropdown is the real bar).
    void HeaderBox(Vec2& o, Vec2& sz) const { UIControlRect(anchor, position, size, o, sz); }
    /// Header rectangle origin (resolved against the anchor).
    Vec2 Origin() const { Vec2 o, sz; HeaderBox(o, sz); return o; }

    bool HeaderContains(const Vec2& p) const {
        Vec2 o, sz; HeaderBox(o, sz);
        return p.x >= o.x && p.y >= o.y &&
               p.x <= o.x + sz.x && p.y <= o.y + sz.y;
    }

    /// Search row of an open searchable list (not an option index).
    static constexpr int kSearchRow = -2;

    /// Which open option (0..N-1) the point is over, or -1 (also -1 when closed).
    /// A searchable list returns kSearchRow for the filter row.
    int OptionAt(const Vec2& p) const {
        if (!open) return -1;
        Vec2 o, sz; HeaderBox(o, sz);
        if (sz.y <= 0.0f) return -1;
        if (p.x < o.x || p.x > o.x + sz.x) return -1;
        float top = o.y + sz.y;
        if (!ListExtras()) {
            for (int i = 0; i < (int)options.size(); ++i) {
                float y = top + i * sz.y;
                if (p.y >= y && p.y <= y + sz.y) return i;
            }
            return -1;
        }
        if (searchable) {
            if (p.y >= top && p.y <= top + sz.y) return kSearchRow;
            top += sz.y;
        }
        for (int i = 0; i < (int)options.size(); ++i) {
            const int slot = ShownSlot(i);
            if (slot < 0) continue;
            float y = top + slot * sz.y;
            if (p.y >= y && p.y <= y + sz.y) return i;
        }
        return -1;
    }
    /// On-screen option row (0 = first match, after the search row), or -1.
    int ShownSlot(int optionIndex) const {
        if (optionIndex < 0 || optionIndex >= (int)options.size() || !PassesFilter(optionIndex)) return -1;
        const int cap = maxVisible > 0 ? maxVisible : 1000000;
        const int first = ScrollOffset();
        int mi = 0;
        for (int i = 0; i < (int)options.size(); ++i) {
            if (!PassesFilter(i)) continue;
            if (i == optionIndex) {
                const int slot = mi - first;
                return (slot >= 0 && slot < cap) ? slot : -1;
            }
            ++mi;
        }
        return -1;
    }

    bool interactable = true;   // when false: greyed out, ignores clicks

    /// Rows in the open list (search row included). 0 when closed.
    int OpenRowCount() const {
        if (!open) return 0;
        if (!ListExtras()) return (int)options.size();
        int n = searchable ? 1 : 0;
        int shown = 0;
        const int cap = maxVisible > 0 ? maxVisible : 1000000;
        for (int i = 0; i < (int)options.size() && shown < cap; ++i)
            if (ShownSlot(i) >= 0) { ++shown; ++n; }
        return n;
    }

    /// The open list in the same pixel space as the mouse. The header is not included.
    bool ListScreenRect(Vec2& origin, Vec2& extent) const {
        if (!open) return false;
        const int rows = OpenRowCount();
        if (rows <= 0) return false;
        Vec2 ho, hs;
        if (gameObject && UIWorld().rectOf && UIWorld().rectOf(gameObject, ho, hs)) {
            origin = {ho.x, ho.y + hs.y};
            extent = {hs.x, hs.y * (float)rows};
            return extent.x > 0.0f && extent.y > 0.0f;
        }
        UIControlRect(anchor, position, size, ho, hs);
        origin = {ho.x, ho.y + hs.y};
        extent = {hs.x, hs.y * (float)rows};
        return extent.x > 0.0f && extent.y > 0.0f;
    }

    /// An open dropdown list or context menu owns this click, so widgets under
    /// the popup must not take it. `self` is the popup's own object (it still
    /// receives the click). Order-independent: the list is open until the
    /// dropdown's Update closes it, and a flag covers the rest of that frame.
    static bool HoldsClick(GameObject* self) {
        if (!Input::GetMouseButton(0)) { ClickClaim() = nullptr; return false; }
        if (ClickClaim() && ClickClaim() != self) return true;
        Scene* sc = self ? self->scene() : nullptr;
        if (!sc) return false;
        // Walks the objects instead of FindObjectsOfType (which builds a list): every button and toggle asks this each
        // frame a finger or the mouse is held, and the UI must not allocate per frame on a phone.
        for (const auto& up : sc->Objects()) {
            GameObject* g = up.get();
            if (!g || g == self) continue;
            if (const auto* d = g->GetComponent<UIDropdown>(); d && d->open && d->enabled && BranchActive(g)) return true;
            if (const auto* m = g->GetComponent<UIContextMenu>(); m && m->IsOpen() && BranchActive(g)) return true;
        }
        return false;
    }
    static void ClaimClick(GameObject* self) { if (Input::GetMouseButton(0)) ClickClaim() = self; }

    void Update(float) override {
        if (!interactable) { m_hover = false; m_hoverOption = -1; open = false; m_ptr.Reset(); return; }
        // The header follows its own finger: on a touch screen it opens and closes when the finger is lifted on it without
        // dragging (a scroll that starts on it does not open it), and a small header takes a finger near it.
        const bool touchNow = Input::PointerIsTouch();
        m_ptr.Update(this, [this](const Vec2& sp) { return HeaderContains(ToLocal(sp)); },
                     [this](const Vec2& sp) { return UITouchNearRect(gameObject, anchor, position, size, sp); }, /*dragCancels*/ true);
        auto toggle = [&] {
            open = !open;                       // toggle the list
            if (open) EnsureVisible(value);     // opens with the chosen option on screen
            if (!open) m_filter.clear();
        };
        // Claim before the list closes, so a button that updates later this frame
        // still sees the popup as the owner of the click.
        if (open && Input::GetMouseButtonDown(0)) ClaimClick(gameObject);
        Vec2 m = ToLocal(Input::MousePosition());   // header / option tests work in the widget's frame
        m_hover = HeaderContains(m);
        m_hoverOption = OptionAt(m);
        if (open && Scrolls()) {                    // the wheel scrolls a long list while the pointer is over it or its header
            const float wheel = Input::MouseWheel();
            Vec2 lo, ls; HeaderBox(lo, ls);
            const bool overList = m_hover || (m.x >= lo.x && m.x <= lo.x + ls.x && m.y >= lo.y + ls.y &&
                                              m.y <= lo.y + ls.y * (float)(1 + OpenRowCount()));
            if (wheel != 0.0f && overList) { ScrollBy(wheel > 0.0f ? -1 : 1); m_hoverOption = OptionAt(m); }
        }
        // Drag-to-scroll (mouse, or a finger: touch drives the same pointer). A press on an
        // option of a scrolling list only arms a pick; moving past kTouchDragPixels turns it into
        // a scroll, and the pick happens on release over the same row (a tap). A drag never picks.
        // A finger picks any list's option on lift the same way (it may be the start of a scroll of the screen).
        if (open && (Scrolls() || touchNow) && Input::GetMouseButtonDown(0) && !m_hover && m_hoverOption >= 0) {
            m_pressOption = m_hoverOption; m_pressStartY = m.y; m_pressScroll = ScrollOffset();
            m_pressing = true; m_dragging = false; m_pressTouch = touchNow;
            ClaimClick(gameObject);
        }
        if (m_pressing) {
            if (!open || (!Scrolls() && !m_pressTouch)) { m_pressing = false; m_dragging = false; }
            else if (Input::GetMouseButton(0)) {
                const float dy = m.y - m_pressStartY;
                if (!m_dragging && (dy > Input::kTouchDragPixels || dy < -Input::kTouchDragPixels)) m_dragging = true;
                if (m_dragging) {
                    Vec2 ro, rs; HeaderBox(ro, rs);
                    if (rs.y > 0.0f) {
                        const float rows = -dy / rs.y;   // finger up -> list moves up -> later rows
                        m_scroll = m_pressScroll + (int)(rows < 0.0f ? rows - 0.5f : rows + 0.5f);
                        m_scroll = ScrollOffset();
                        m_hoverOption = OptionAt(m);
                    }
                }
            }
        }
        const bool pressUp = m_pressing && !Input::GetMouseButton(0);
        if (pressUp) {
            m_pressing = false;
            const bool tap = !m_dragging && m_hoverOption >= 0 && m_hoverOption == m_pressOption;
            m_dragging = false;
            if (tap) { SetValue(m_hoverOption); open = false; m_filter.clear(); }
        } else if (m_pressing) {
            // finger / button still down: nothing else reacts to this press
        } else if (Input::GetMouseButtonDown(0)) {
            if (m_hover || (touchNow && m_ptr.pressed)) {
                if (!touchNow) toggle();            // the mouse toggles on press; a finger on lift (below)
            } else if (open && m_hoverOption == kSearchRow) {
                // The filter row stays open so the player can type.
            } else if (open && m_hoverOption >= 0) {
                SetValue(m_hoverOption);            // pick an option
                open = false;
                m_filter.clear();
            } else if (open) {
                open = false;                       // click outside closes
                m_filter.clear();
            }
        }
        if (m_ptr.finger && m_ptr.tap && !m_pressing) toggle();
        // grok/ui-controls: typing filters a searchable list, unless a text field has focus.
        if (open && searchable && !FieldFocused()) {
            for (char c : Input::TypedText()) {
                if ((unsigned char)c >= 32 && m_filter.size() < 32) m_filter.push_back(c);
            }
            if (Input::GetKeyDown((char)8) || Input::GetKeyDown((char)127)) {
                if (!m_filter.empty()) m_filter.pop_back();
            }
        }
    }

private:
    bool PassesFilter(int i) const {
        if (i < 0 || i >= (int)options.size()) return false;
        if (m_filter.empty()) return true;
        auto lower = [](unsigned char c) { return (char)std::tolower(c); };
        const std::string& hay = options[(std::size_t)i];
        std::size_t n = m_filter.size();
        if (n > hay.size()) return false;
        for (std::size_t a = 0; a + n <= hay.size(); ++a) {
            bool ok = true;
            for (std::size_t b = 0; b < n; ++b)
                if (lower((unsigned char)hay[a + b]) != lower((unsigned char)m_filter[b])) { ok = false; break; }
            if (ok) return true;
        }
        return false;
    }
    bool FieldFocused() const {
        Scene* s = gameObject ? gameObject->scene() : nullptr;
        if (!s) return false;
        for (const auto& up : s->Objects())
            if (up->active)
                if (auto* in = up->GetComponent<UIInputField>())
                    if (in->focused) return true;
        return false;
    }
    void Fire() {
        if (gameObject)
            if (auto* sc = gameObject->GetComponent<ScriptComponent>())
                if (sc->VM()) sc->VM()->CallEvent("on_change");
    }
    bool m_hover = false;
    bool m_focused = false;
    int  m_hoverOption = -1;
    bool m_pressing = false;   // runtime only: a press on a scrolling list's option is being decided (tap or drag)
    bool m_pressTouch = false; // runtime only: ...by a finger (any list, not only a scrolling one)
    UIWidgetPointer m_ptr;     // the mouse or the header's own finger
    bool m_dragging = false;
    int  m_pressOption = -1;
    int  m_pressScroll = 0;
    float m_pressStartY = 0.0f;
    int  m_scroll = 0;       // runtime only: first match shown in a capped list
    std::string m_filter;   // runtime only; cleared when the list closes

    static GameObject*& ClickClaim() { static GameObject* g = nullptr; return g; }
    static bool BranchActive(GameObject* go) {
        for (Transform* t = go ? go->transform : nullptr; t; t = t->Parent())
            if (!t->gameObject || !t->gameObject->active) return false;
        return go != nullptr;
    }
};

} // namespace okay
