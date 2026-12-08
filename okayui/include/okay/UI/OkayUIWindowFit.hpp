#pragma once
// Keeping a window that opens inside the area it is shown in (the host's display, the editor's main viewport). Pure maths with no UI
// in it, so it is unit tested (tests/test_editor_layout.cpp; okayui/tests/test_okayui_compat.cpp checks it through Begin). Written
// for OkayUI from the editor UI audit (docs/editor/editor_ui_audit.md, item 27): at 150% in a small (1280 x 800) editor window, a
// window opened at its first size could put its close box or its buttons outside the editor window, where nobody can reach them.
//
// The rule, in this order:
//   0. A window that is already wholly inside the area is left as it is (a window that fills the display, such as the dock host,
//      keeps filling it: the margin is only for windows that would cross the area's edge).
//   1. The room is the area less `margin` on each side (no margin when the area is smaller than two margins).
//   2. A window wider or taller than the room is made as wide or as tall as the room (never under 1 pixel).
//   3. The window is then moved, as little as it takes, so that all of it is inside the room: first so its right and bottom edges
//      are in, then so its left and top edges are (the top-left corner, where the title and the close box start, wins).
// Numbers that are not finite are left as they are (nothing to fit them to).
#include <cmath>

namespace OkayUI::winfit {

struct Rect { float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f; };

inline Rect FitRectInside(Rect win, Rect area, float margin) {
    if (!std::isfinite(win.x) || !std::isfinite(win.y) || !std::isfinite(win.w) || !std::isfinite(win.h)) return win;
    if (!std::isfinite(area.x) || !std::isfinite(area.y) || !(area.w > 0.0f) || !(area.h > 0.0f) || !std::isfinite(area.w) || !std::isfinite(area.h))
        return win;
    if (win.x >= area.x && win.y >= area.y && win.x + win.w <= area.x + area.w && win.y + win.h <= area.y + area.h) return win;
    const float m = std::isfinite(margin) && margin > 0.0f ? margin : 0.0f;
    const float mx = area.w > 2.0f * m ? m : 0.0f, my = area.h > 2.0f * m ? m : 0.0f;
    const float left = area.x + mx, top = area.y + my;
    const float roomW = area.w - 2.0f * mx, roomH = area.h - 2.0f * my;
    if (win.w > roomW) win.w = roomW;
    if (win.h > roomH) win.h = roomH;
    if (win.w < 1.0f) win.w = 1.0f;
    if (win.h < 1.0f) win.h = 1.0f;
    if (win.x + win.w > left + roomW) win.x = left + roomW - win.w;
    if (win.y + win.h > top + roomH) win.y = top + roomH - win.h;
    if (win.x < left) win.x = left;
    if (win.y < top) win.y = top;
    return win;
}

} // namespace OkayUI::winfit
