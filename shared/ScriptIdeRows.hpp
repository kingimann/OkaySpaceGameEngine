#pragma once
// The heights of the Script Editor's fixed rows (shared/ScriptIdeApp.cpp: the menu row, the tab strip, the status line), from the text
// line and the menu bar's height. Pure maths with no UI in it, so it is unit tested (tests/test_editor_layout.cpp). Written for the
// editor UI audit (docs/editor/editor_ui_audit.md, item 40, UI round 10): the rows were a fixed 26, 30 and 24 px, so in the editor at
// 150% (a 27 px text line, a 48 px menu bar) the menu row cut the menu's words in half. A row keeps its old height while its text fits
// it as drawn, so the standalone Script Editor and the editor at 100% are unchanged; it grows only when the text would be cut.
// Written by us; no code from another project.
#include <algorithm>
#include <cmath>

namespace okayscriptide {

struct FixedRows { float menu = 26.0f; float tabs = 30.0f; float status = 24.0f; };
/// `lineH`: the text line's height; `barH`: the menu bar's height (a frame's height), whose text is centred in it.
/// Menu row: 26 px while the bar's text, centred in the bar, ends inside it (half a pixel of slack); otherwise the whole bar.
/// Tabs: 30 px while the text and 8 px fit; otherwise the text and 12 px. Status line: 24 px while the text and 4 px fit; otherwise
/// the text and 6 px. Whole pixels.
inline FixedRows FitFixedRows(float lineH, float barH) {
    lineH = std::isfinite(lineH) && lineH > 0.0f ? lineH : 0.0f;
    barH = std::isfinite(barH) && barH > 0.0f ? std::max(barH, lineH) : lineH;
    FixedRows r;
    if ((barH + lineH) * 0.5f > r.menu + 0.5f) r.menu = std::ceil(barH);
    if (lineH + 8.0f > r.tabs) r.tabs = std::ceil(lineH + 12.0f);
    if (lineH + 4.0f > r.status) r.status = std::ceil(lineH + 6.0f);
    return r;
}

} // namespace okayscriptide
