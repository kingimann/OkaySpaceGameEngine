#pragma once
// A plain popup (a right-click menu, a small list a button opens): how tall its rows are, and how it is kept on the display when it
// is taller than the display. Pure maths with no UI in it, so it is unit tested (tests/test_editor_layout.cpp;
// okayui/tests/test_okayui_compat.cpp checks it through BeginPopup and MenuItem). Written for OkayUI from the editor UI audit
// (docs/editor/editor_ui_audit.md, item 29): the editor's right-click menus had rows of one text line and the item spacing (18 px at
// 100%), much tighter than its menu bar's lists, and a plain popup taller than the display ran off its bottom, because only modals,
// combo lists and menu bar lists scrolled.
//
// The rules:
//   Rows. A popup row (MenuItem and a sub-menu's row inside a plain popup, in Dear ImGui's look, StyleVar_FramedWidgets) is `asked`
//   pixels tall (SetPopupRowHeight), never shorter than a text line and the item spacing (the old height, which is also the height
//   when nothing was asked: 0 or less, or not finite). Its text is centred in the row; its highlight fills the row.
//   Height. A plain popup whose box (its content and the padding above and below) is taller than the display less `margin` above and
//   below is made that tall, placed `margin` from the top, and its content scrolls in it (the wheel; the keys bring the chosen row
//   into view), as a tall modal's does. A popup that fits is left where it is. A display too short to leave any room (64 px or less)
//   keeps the old behaviour.
#include <algorithm>
#include <cmath>

namespace OkayUI {
/// The height of a plain popup's rows in Dear ImGui's look (MenuItem and BeginMenu inside BeginPopup / BeginPopupContext*), in pixels.
/// 0 (the default) or less: one text line and the item spacing, as before. Never shorter than that. OkayUI's own; the editor sets it
/// once a frame from its spacing scale (UI round 9).
void SetPopupRowHeight(float px);
float GetPopupRowHeight();
/// The padding round a plain popup's content (a right-click menu, the small list a button opens, a combo's list), left and right and
/// above and below, in pixels. 0 (the default) or less, or not finite: 6 px, as before. At most 40. A pushed StyleVar_PopupPadding
/// still wins, and a modal keeps its window padding. OkayUI's own; the editor sets it once a frame from its UI scale (UI round 11,
/// audit item 41: the text sat 6 px from the box's edges at every scale, closer than the menu bar's lists at 150%).
void SetPopupPadding(float px);
float GetPopupPadding();
}

namespace OkayUI::popfit {

/// A plain popup's padding: `asked` when above 0 and finite (at most 40), otherwise 6 px (the old padding).
inline float Padding(float asked) {
    return std::isfinite(asked) && asked > 0.0f ? std::min(asked, 40.0f) : 6.0f;
}

/// A popup row's height: `asked` (when above 0 and finite), never under `textH + spacingY`.
inline float RowHeight(float asked, float textH, float spacingY) {
    const float base = (std::isfinite(textH) ? std::max(0.0f, textH) : 0.0f) + (std::isfinite(spacingY) ? std::max(0.0f, spacingY) : 0.0f);
    return std::isfinite(asked) && asked > base ? std::min(asked, 4096.0f) : base;
}

/// Where a plain popup's box goes when it may be taller than the display. `y` is where it would start, `contentH` its content's
/// height, `padY` the padding above and below the content, `dispH` the display's height. Returns the box's top, the content height
/// shown (the rest scrolls) and whether it scrolls.
struct TallBox { float y = 0.0f; float contentH = 0.0f; bool scrolls = false; };
inline TallBox FitTallPopup(float y, float contentH, float padY, float dispH, float margin) {
    TallBox r{y, contentH, false};
    if (!std::isfinite(y) || !std::isfinite(contentH) || !std::isfinite(dispH) || dispH <= 64.0f) return r;
    const float pad = std::isfinite(padY) ? std::max(0.0f, padY) : 0.0f;
    const float m = std::isfinite(margin) ? std::clamp(margin, 0.0f, dispH * 0.25f) : 0.0f;
    const float room = dispH - 2.0f * m - 2.0f * pad;   // the content height the display can show
    if (contentH <= room + 0.5f || room <= 0.0f) return r;
    r.contentH = room; r.y = m; r.scrolls = true;
    return r;
}

/// Where a popup opened at the pointer goes (a right-click menu): its box `w` x `h` starts `gap` pixels right of and below the pointer
/// (`px`, `py`). Only an axis that does not fit the display (`dispW` x `dispH`) flips to the other side of the pointer (left of it, or
/// above it); one that fits on neither side is pushed inside the display. A display of 0 or less on an axis leaves that axis as it is.
/// Written for OkayUI (owner's report 2026-12-10: near the right edge the editor's tab menu was pushed in over the tab under the pointer).
struct PointerBox { float x = 0.0f; float y = 0.0f; bool flippedX = false; bool flippedY = false; };
inline float PlaceAlong(float at, float size, float room, float gap, bool& flipped) {
    flipped = false;
    if (!std::isfinite(at) || !std::isfinite(size)) return at;
    const float after = at + gap;
    if (!(std::isfinite(room) && room > 0.0f) || after + size <= room) return after;
    const float before = at - gap - size;
    if (before >= 0.0f) { flipped = true; return before; }
    return std::max(0.0f, room - size);   // fits on neither side: as far in as the display allows
}
inline PointerBox PlaceAtPointer(float px, float py, float w, float h, float dispW, float dispH, float gap) {
    PointerBox b;
    const float g = std::isfinite(gap) ? std::max(0.0f, gap) : 0.0f;
    b.x = PlaceAlong(px, w, dispW, g, b.flippedX);
    b.y = PlaceAlong(py, h, dispH, g, b.flippedY);
    return b;
}

/// Which side of its parent list a sub-menu's list goes on. The parent list spans [parentX0, parentX1); the new list is `w` wide.
/// It goes right against the parent's right edge when it fits the display (`dispW`), and is flipped to the left against the parent's
/// left edge when it does not; a chain that already turned left (`leftward`) keeps going left while that fits. It is placed against its
/// own parent list only, never against the whole chain: a third list that does not fit on the right goes to the left of the second list
/// (as a desktop menu does), not to the left of the first one, far from the row it was opened from (owner's report 2026-12-10). With no
/// room on either side it goes on the side with more room, pushed inside the display.
struct SubSide { float x = 0.0f; bool leftward = false; };
inline SubSide PlaceSubMenu(float parentX0, float parentX1, float w, float dispW, bool leftward) {
    SubSide s;
    const float rx = parentX1, lx = parentX0 - w;
    const bool hasW = std::isfinite(dispW) && dispW > 0.0f;
    const bool rightFits = !hasW || rx + w <= dispW + 0.5f, leftFits = lx >= -0.5f;
    if (leftward && leftFits) { s.x = std::max(0.0f, lx); s.leftward = true; }
    else if (rightFits) { s.x = rx; s.leftward = false; }
    else if (leftFits) { s.x = std::max(0.0f, lx); s.leftward = true; }
    else if (hasW && dispW - parentX1 >= parentX0) { s.x = std::max(0.0f, dispW - w); s.leftward = false; }
    else { s.x = 0.0f; s.leftward = true; }
    return s;
}

} // namespace OkayUI::popfit
