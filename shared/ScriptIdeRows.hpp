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

// ---- UI round 11 (audit item 42): the rest of the Script Editor's fixed sizes follow the UI scale ----------------------------------
// The editor tells the app its UI scale (ScriptIdeApp::SetUiScale); the standalone Script Editor never does, so it stays at 1 and every
// IdeSizes number is exactly the old one (the find bar's rows, FitFindBar, also grow at 1 when their fields would not fit). At 1.5 the rail, its pictures, the tree's head buttons, the sidebar's widths, the run toolbar,
// the bottom panel and the code text are half again as big, so they match the rest of the editor instead of looking small.

/// A size written for 100%, at the UI scale `scale`, in whole pixels. At 1 (or a bad scale) it is `px` itself, unrounded.
inline float IdePx(float px, float scale) {
    if (!std::isfinite(px)) return 0.0f;
    if (!(scale > 0.0f) || !std::isfinite(scale) || scale == 1.0f) return px;
    return std::max(px > 0.0f ? 1.0f : px, std::round(px * std::min(scale, 8.0f)));
}

/// The Script Editor's fixed sizes at a UI scale. Every default is the size at 100%.
struct IdeSizes {
    float railW = 34.0f;        // the strip of page buttons at the sidebar's left
    float railButtonH = 34.0f;  // one page button
    float iconScale = 1.0f;     // the page buttons' pictures (drawn in a square of 8 px around their middle at 100%)
    float headButtonW = 22.0f;  // the tree head's "+" and "..." (their place; the buttons are as wide as their text)
    float sideMin = 170.0f;     // the sidebar's narrowest
    float sideMax = 260.0f;     // the sidebar's widest before it is dragged
    float runToolbarW = 300.0f; // Run as, Run and Stop at the right of the menu row
    float runAsW = 170.0f;      // the Run as list
    float runW = 62.0f;         // the Run button
    float stopW = 26.0f;        // the Stop button
    float menuRunMinW = 680.0f; // the menu row shows the run toolbar when it is at least this wide
    float panelMin = 120.0f;    // the bottom panel (Find in Files, Output, History...): its least and most height
    float panelMax = 240.0f;
    float treeIndent = 12.0f;   // one level of the file tree
    float codeFontPx = 15.0f;   // the code's text
};
/// `codeFontSetting` is View > Larger / Smaller Code Text (10 to 32 px, kept at 100% in the settings file both hosts share).
inline IdeSizes FitIdeSizes(float scale, float codeFontSetting) {
    if (!(scale > 0.0f) || !std::isfinite(scale)) scale = 1.0f;
    IdeSizes s;
    s.railW = IdePx(s.railW, scale);
    s.railButtonH = IdePx(s.railButtonH, scale);
    s.iconScale = scale == 1.0f ? 1.0f : IdePx(8.0f, scale) / 8.0f;
    s.headButtonW = IdePx(s.headButtonW, scale);
    s.sideMin = IdePx(s.sideMin, scale);
    s.sideMax = IdePx(s.sideMax, scale);
    s.runToolbarW = IdePx(s.runToolbarW, scale);
    s.runAsW = IdePx(s.runAsW, scale);
    s.runW = IdePx(s.runW, scale);
    s.stopW = IdePx(s.stopW, scale);
    s.menuRunMinW = IdePx(s.menuRunMinW, scale);
    s.panelMin = IdePx(s.panelMin, scale);
    s.panelMax = IdePx(s.panelMax, scale);
    s.treeIndent = IdePx(s.treeIndent, scale);
    const float font = std::isfinite(codeFontSetting) ? std::clamp(codeFontSetting, 10.0f, 32.0f) : 15.0f;
    s.codeFontPx = scale == 1.0f ? font : std::clamp(std::round(font * scale), 10.0f, 64.0f);
    return s;
}

/// The find bar's rows (Edit > Find / Replace), for fields `frameH` tall. At 100% in the standalone Script Editor: the fields 5 px down,
/// the Replace row 30 px under the Find row, the bar 36 px tall (66 with Replace). A row grows when its field would not fit with 4 px
/// to spare (the editor's fields are 32 px at 100% and 48 at 150%: the Replace row ran into the code and the code covered its field).
struct FindBarRows { float top = 5.0f; float step = 30.0f; float one = 36.0f; float two = 66.0f; };
inline FindBarRows FitFindBar(float frameH, float scale) {
    if (!(scale > 0.0f) || !std::isfinite(scale)) scale = 1.0f;
    const float fh = std::isfinite(frameH) && frameH > 0.0f ? std::ceil(frameH) : 0.0f;
    FindBarRows r;
    r.top = IdePx(5.0f, scale);
    r.step = std::max(IdePx(30.0f, scale), fh + IdePx(4.0f, scale));
    r.one = std::max(IdePx(36.0f, scale), r.top + fh + IdePx(5.0f, scale));
    r.two = std::max(IdePx(66.0f, scale), r.one + r.step);
    return r;
}

// ---- UI round 12: the Script Editor's dialogs (New Script, Rename, Go to File, the file dialogs, the C# Quick Reference) -----------
// okayuiapp::BeginDialog (shared/OkayUIAppKit.hpp) places a dialog box over the app. At 100% its box is at most the app's width less
// 20 px, 20 to 60 px down from the app's top, with the content 14 px in and 12 px down. Those numbers now follow the UI scale too,
// so at 150% the content is not pressed against the box's left edge. `bw` and `bh` are the box's size in pixels at the UI scale.
struct DialogBox { float x0 = 0, y0 = 0, w = 0, h = 0, padX = 14.0f, padY = 12.0f, round = 6.0f; };
inline DialogBox FitDialogBox(float X, float Y, float W, float H, float bw, float bh, float scale) {
    if (!(scale > 0.0f) || !std::isfinite(scale)) scale = 1.0f;
    auto ok = [](float v) { return std::isfinite(v) ? v : 0.0f; };
    X = ok(X); Y = ok(Y); W = std::max(0.0f, ok(W)); H = std::max(0.0f, ok(H)); bw = std::max(0.0f, ok(bw)); bh = std::max(0.0f, ok(bh));
    DialogBox b;
    b.w = std::max(0.0f, std::min(bw, W - IdePx(20.0f, scale)));
    b.h = bh;
    b.x0 = X + (W - b.w) * 0.5f;
    b.y0 = Y + std::max(IdePx(20.0f, scale), std::min(IdePx(60.0f, scale), (H - bh) * 0.3f));
    b.padX = IdePx(14.0f, scale);
    b.padY = IdePx(12.0f, scale);
    b.round = IdePx(6.0f, scale);
    return b;
}

/// The New Script dialog's height: 300 px at 100% (340 with the "Also attach it to" box), or what its rows need when they are taller:
/// the heading line, the Name, Language and Template fields, the file's path line, the "exists" warning, the attach box and the
/// buttons, each with the item spacing `spacingY` under it, two 6 px gaps, and the box's padding above and below.
inline float NewScriptDialogHeight(float lineH, float frameH, float spacingY, bool attachRow, bool existsRow, float scale) {
    if (!(scale > 0.0f) || !std::isfinite(scale)) scale = 1.0f;
    auto ok = [](float v) { return std::isfinite(v) && v > 0.0f ? v : 0.0f; };
    lineH = ok(lineH); frameH = ok(frameH); spacingY = ok(spacingY);
    const float rows = (lineH + spacingY) * (existsRow ? 2.0f : 1.0f) + lineH + spacingY + (frameH + spacingY) * 3.0f +
                       (attachRow ? frameH + spacingY : 0.0f) + frameH;
    const float need = std::ceil(rows + IdePx(6.0f, scale) * 2.0f + IdePx(12.0f, scale) * 2.0f);
    return std::max(IdePx(attachRow ? 340.0f : 300.0f, scale), need);
}

/// UI round 13 (audit item 49): a plain dialog's height (the Visual Script editor's Save As, Comment name, "Save changes?"): a line of
/// text with the item spacing `spacingY` under it, `fields` fields each 4 px below the line before (plus their spacing), a gap of
/// `gapBeforeButtons` (written for 100%), the buttons' row, 12 px of padding above and at least 8 px below (the old boxes kept 8 to 11
/// px under their buttons); all 100% sizes times `scale`. Never
/// less than `minH` (the 100% size) times the scale, so at 100% a dialog keeps its old height while its rows fit. Bad numbers: 0 for a
/// size, 1 for the scale, no fields.
inline float SimpleDialogHeight(float lineH, float frameH, float spacingY, int fields, float gapBeforeButtons, float minH, float scale) {
    if (!(scale > 0.0f) || !std::isfinite(scale)) scale = 1.0f;
    auto ok = [](float v) { return std::isfinite(v) && v > 0.0f ? v : 0.0f; };
    lineH = ok(lineH); frameH = ok(frameH); spacingY = ok(spacingY); gapBeforeButtons = ok(gapBeforeButtons); minH = ok(minH);
    fields = std::clamp(fields, 0, 64);
    const float rows = lineH + spacingY + (float)fields * (IdePx(4.0f, scale) + frameH + spacingY) + IdePx(gapBeforeButtons, scale) + frameH;
    return std::max(IdePx(minH, scale), std::ceil(rows + IdePx(12.0f, scale) + IdePx(8.0f, scale)));
}

/// UI round 13 (audit item 49): how tall a dialog's list may be. It was the box's height `bh` less `below` (the room for the rows
/// above and under it, already at the UI scale); it is never so tall that the buttons' row (the item spacing `spacingY` and 6 px
/// under the list, `frameH` tall) and the box's 12 px bottom padding would leave the box, the box starting at `top` and the list at
/// `listY`. At least two rows of `frameH`. Bad numbers count as 0 (and the scale as 1).
inline float DialogListHeight(float bh, float below, float top, float listY, float frameH, float spacingY, float scale) {
    if (!(scale > 0.0f) || !std::isfinite(scale)) scale = 1.0f;
    auto ok = [](float v) { return std::isfinite(v) ? v : 0.0f; };
    bh = std::max(0.0f, ok(bh)); below = std::max(0.0f, ok(below)); top = ok(top); listY = ok(listY); frameH = std::max(0.0f, ok(frameH));
    spacingY = std::max(0.0f, ok(spacingY));
    const float room = top + bh - listY - spacingY - IdePx(6.0f, scale) - frameH - IdePx(12.0f, scale);
    return std::max(frameH * 2.0f, std::min(bh - below, room));
}

} // namespace okayscriptide
