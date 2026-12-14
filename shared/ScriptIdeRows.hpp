#pragma once
// The heights of the Script Editor's fixed rows (shared/ScriptIdeApp.cpp: the menu row, the tab strip, the status line), from the text
// line and the menu bar's height. Pure maths with no UI in it, so it is unit tested (tests/test_editor_layout.cpp). Written for the
// editor UI audit (docs/editor/editor_ui_audit.md, item 40, UI round 10): the rows were a fixed 26, 30 and 24 px, so in the editor at
// 150% (a 27 px text line, a 48 px menu bar) the menu row cut the menu's words in half. A row keeps its old height while its text fits
// it as drawn, so the standalone Script Editor and the editor at 100% are unchanged; it grows only when the text would be cut.
// Written by us; no code from another project.
#include "okay/UI/OkayUITabFit.hpp"   // tabfit::FitTabs: which tabs give up room first (the editor's dock strip uses it too)
#include "EditorPanelModels.hpp"      // okaypanels::FitsOnLine: the editor's one "does it still fit on this line" rule

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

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

// ---- UI round 19 (the owner's "fix the UI for my visual script and script editor", group 1) --------------------------------------
// The document tabs of the Script Editor and the Visual Script editor (okayuiapp::DrawTabStrip, shared/OkayUIAppKit.hpp), the Script
// Editor's Run toolbar in a narrow row, and where a box beside the caret goes (the completion list, quick fixes, signature help).

/// Which tabs a strip draws and how wide. `full[i]` is the width tab i wants (its whole label), `minW` the narrowest a tab may get,
/// `gap` the room after each tab, `room` the strip's width for tabs, `moreW` the width of the "N more" button, `active` the open tab.
///   * every tab fits whole: nothing changes;
///   * they fit when some are narrower: tabs give up room one at a time down to `minW`, the open tab last (tabfit::FitTabs);
///   * they do not fit even at `minW`: the "N more" button takes `moreW` at the right, and the strip shows a run of tabs from
///     `firstShown` (where the run started last frame; the host keeps it). The run moves only as far as it must to hold the open
///     tab, so a click on a tab never moves the tabs under the pointer, and it never leaves room unused after the last tab.
/// No drawn tab passes `room`: a lone tab wider than the room is cut to it.
struct TabStripFit {
    std::vector<float> width;   // the width of each tab (0 when it is not drawn)
    int first = 0, count = 0;   // the tabs drawn: first .. first + count - 1
    int hidden = 0;             // how many are not drawn
    bool more = false;          // draw the "N more" button
};
inline TabStripFit FitTabStrip(const std::vector<float>& full, float minW, float gap, float room, float moreW, int active, int firstShown = 0) {
    TabStripFit r;
    const int n = (int)full.size();
    r.width.assign((std::size_t)n, 0.0f);
    if (n == 0) return r;
    auto ok = [](float v) { return std::isfinite(v) && v > 0.0f ? v : 0.0f; };
    minW = ok(minW); gap = ok(gap); room = ok(room); moreW = ok(moreW);
    std::vector<float> want((std::size_t)n), least((std::size_t)n);
    float leastSum = 0.0f;
    for (int i = 0; i < n; ++i) {
        want[(std::size_t)i] = ok(full[(std::size_t)i]);
        least[(std::size_t)i] = std::min(want[(std::size_t)i], minW);
        leastSum += least[(std::size_t)i] + gap;
    }
    const int open = std::clamp(active, 0, n - 1);
    int first = 0, last = n - 1;
    float tabsRoom = room;
    if (leastSum > room) {   // not all of them: the run of tabs that holds the open one
        r.more = true;
        tabsRoom = std::max(0.0f, room - moreW - gap);
        auto endOf = [&](int from) {   // the last tab of the run that starts at `from` (always at least that one tab)
            float used = least[(std::size_t)from] + gap;
            int to = from;
            while (to + 1 < n && used + least[(std::size_t)to + 1] + gap <= tabsRoom) { ++to; used += least[(std::size_t)to] + gap; }
            return to;
        };
        first = std::min(std::clamp(firstShown, 0, n - 1), open);
        last = endOf(first);
        while (last < open) last = endOf(++first);
        while (first > 0 && endOf(first - 1) == n - 1) { --first; last = n - 1; }   // no unused room after the last tab
    }
    r.first = first;
    r.count = last - first + 1;
    r.hidden = n - r.count;
    const std::vector<float> w(want.begin() + first, want.begin() + last + 1), l(least.begin() + first, least.begin() + last + 1);
    const OkayUI::tabfit::TabFit fit = OkayUI::tabfit::FitTabs(w, l, std::max(0.0f, tabsRoom - gap * (float)r.count), (std::size_t)(open - first));
    for (int i = 0; i < r.count; ++i) r.width[(std::size_t)(first + i)] = fit.width[(std::size_t)i];
    return r;
}

/// The Script Editor's Run toolbar (the Run as list, Run, Stop at the right of the menu row) in a row `rowW` wide whose menu words
/// take `wordsW`. Run and Stop stay while they fit beside the words; the Run as list is as wide as its text (`prefixW`: "Run as: ",
/// `previewW`: the kind's name, `boxExtra`: the list's padding and arrow; never under the 170 px (times the scale) it always had,
/// never over 280), then loses "Run as: ", then gets narrower down to 110 px, and only then is left out. `width` is what the
/// toolbar takes from the row's right edge.
struct RunToolbarFit { bool show = false; bool runAs = false; bool prefix = false; float width = 0.0f; float runAsW = 0.0f; };
inline RunToolbarFit FitRunToolbar(const IdeSizes& sz, float scale, float rowW, float wordsW, float previewW, float prefixW, float boxExtra) {
    if (!(scale > 0.0f) || !std::isfinite(scale)) scale = 1.0f;
    auto ok = [](float v) { return std::isfinite(v) && v > 0.0f ? v : 0.0f; };
    rowW = ok(rowW); wordsW = ok(wordsW); previewW = ok(previewW); prefixW = ok(prefixW); boxExtra = ok(boxExtra);
    RunToolbarFit r;
    const float buttons = IdePx(8.0f, scale) + sz.stopW + IdePx(4.0f, scale) + sz.runW;   // Stop, Run and the right margin: 100 px
    const float lead = IdePx(24.0f, scale), gap = IdePx(6.0f, scale);                     // before the list, and between it and Run
    const float room = rowW - wordsW;
    if (room < buttons + IdePx(8.0f, scale)) return r;   // not even Run and Stop beside the menu's words (Run > Run and F5 remain)
    r.show = true;
    const float boxRoom = room - buttons - gap - lead;
    const float most = IdePx(280.0f, scale), least = IdePx(110.0f, scale);
    const float whole = std::min(most, std::max(sz.runAsW, std::ceil(prefixW + previewW + boxExtra)));
    const float bare = std::min(most, std::ceil(previewW + boxExtra));
    if (boxRoom >= whole) { r.runAs = true; r.prefix = true; r.runAsW = whole; }
    else if (boxRoom >= std::min(bare, least)) { r.runAs = true; r.runAsW = std::min(boxRoom, std::max(bare, least)); }
    r.width = r.runAs ? lead + r.runAsW + gap + buttons : IdePx(8.0f, scale) + buttons;
    return r;
}

/// Where a box beside the caret goes so that it stays inside the app's rectangle (ax, ay, aw, ah). `caretX` and `belowY` are the
/// caret's left and the bottom of its line, `lineH` the line's height, (w, h) the box. A list goes under the line; when it would pass
/// the rectangle's bottom it goes above the line instead. A note that belongs above the line (`preferAbove`: signature help, `gap`
/// px clear of the line) goes under it when there is no room above. With room on neither side it takes the side with more room and
/// is held inside. x is moved left until the box's right edge is inside, and never left of the rectangle.
/// `keep` is the side the box had on the frame before, while it stays open (CaretSide_None when it has just opened): it stays on
/// that side for as long as it fits there, so a list that gets shorter while the person types does not jump across the line.
/// `shown` is false only from PlaceCaretNote, when a note has no free place.
enum CaretSide { CaretSide_None = 0, CaretSide_Under = 1, CaretSide_Above = 2 };
struct CaretPopup { float x = 0.0f, y = 0.0f; bool above = false; bool shown = true; };
inline CaretPopup PlaceCaretPopup(float caretX, float belowY, float lineH, float w, float h, float ax, float ay, float aw, float ah,
                                  bool preferAbove = false, float gap = 0.0f, int keep = CaretSide_None) {
    auto fin = [](float v) { return std::isfinite(v) ? v : 0.0f; };
    caretX = fin(caretX); belowY = fin(belowY); ax = fin(ax); ay = fin(ay);
    lineH = std::max(0.0f, fin(lineH)); w = std::max(0.0f, fin(w)); h = std::max(0.0f, fin(h));
    aw = std::max(0.0f, fin(aw)); ah = std::max(0.0f, fin(ah)); gap = std::max(0.0f, fin(gap));
    CaretPopup p;
    const float under = belowY + (preferAbove ? gap : 0.0f), over = belowY - lineH - h - gap;
    const bool fitsUnder = under + h <= ay + ah, fitsOver = over >= ay;
    if (keep == CaretSide_Above && fitsOver) p.above = true;
    else if (keep == CaretSide_Under && fitsUnder) p.above = false;
    else if (preferAbove) p.above = fitsOver || (!fitsUnder && over - ay >= ay + ah - (under + h));
    else p.above = !fitsUnder && (fitsOver || over - ay > ay + ah - (under + h));
    p.y = p.above ? over : under;
    if (!fitsUnder && !fitsOver) p.y = std::max(ay, std::min(p.y, ay + ah - h));
    p.x = std::max(ax, std::min(caretX, ax + aw - w));
    return p;
}

/// Where a note beside the caret (signature help, `gap` px clear) goes while a list is open at the caret too (`list`, `listH` tall,
/// from PlaceCaretPopup), so that the two never cover each other: on the other side of the caret's line from the list; with no room
/// there, past the list's far edge; with no room there either it is not shown (`shown` false: the list is what the person is
/// using). With the list under the line and the note above it, this is where both always were.
inline CaretPopup PlaceCaretNote(float caretX, float belowY, float lineH, float w, float h, float ax, float ay, float aw, float ah,
                                 float gap, const CaretPopup& list, float listH) {
    auto fin = [](float v) { return std::isfinite(v) ? v : 0.0f; };
    caretX = fin(caretX); belowY = fin(belowY); ax = fin(ax); ay = fin(ay);
    lineH = std::max(0.0f, fin(lineH)); w = std::max(0.0f, fin(w)); h = std::max(0.0f, fin(h));
    aw = std::max(0.0f, fin(aw)); ah = std::max(0.0f, fin(ah)); gap = std::max(0.0f, fin(gap)); listH = std::max(0.0f, fin(listH));
    const float listY = fin(list.y);
    const float under = belowY + gap, over = belowY - lineH - h - gap;
    const float first = list.above ? under : over;                                 // across the line from the list
    const float second = list.above ? listY - h - gap : listY + listH + gap;      // past the list's far edge
    auto free = [&](float y) { return y >= ay && y + h <= ay + ah && (y + h <= listY || y >= listY + listH); };
    CaretPopup p;
    p.x = std::max(ax, std::min(caretX, ax + aw - w));
    if (free(first)) { p.y = first; p.above = !list.above; }
    else if (free(second)) { p.y = second; p.above = list.above; }
    else { p.y = first; p.above = !list.above; p.shown = false; }
    return p;
}

/// The mark at a list's right edge when it holds more rows than it shows: a bar `trackH` tall stands for all `total` rows; the part
/// from `y0` (`len` long, at least `minLen`) stands for the `shown` rows starting at `first`. `len` is 0 when every row is shown.
struct MoreRowsMark { float y0 = 0.0f, len = 0.0f; };
inline MoreRowsMark FitMoreRowsMark(int first, int shown, int total, float trackH, float minLen) {
    MoreRowsMark m;
    if (total <= 0 || shown <= 0 || shown >= total || !(trackH > 0.0f) || !std::isfinite(trackH)) return m;
    first = std::clamp(first, 0, total - shown);
    m.len = std::min(trackH, std::max(std::isfinite(minLen) && minLen > 0.0f ? minLen : 0.0f, trackH * (float)shown / (float)total));
    m.y0 = (trackH - m.len) * (float)first / (float)(total - shown);
    return m;
}

// ---- UI round 20 (the owner's "fix the UI for my visual script and script editor", group 2) --------------------------------------
// The Script Editor's bars and its bottom panel: the find bar, Find in Files, the "changed on disk" bar, the loading bars, the
// Debugger and the status line. Every row is laid out here from measured widths, so that nothing is cut or pushed off the edge in a
// narrow panel or at 150%, and the tests can ask where each thing went (tests/test_editor_layout.cpp).

/// Items put left to right in lines that wrap (okaypanels::FitsOnLine, the rule of the editor's oked::SameLineIfFits). `w` are the
/// items' widths, `gap` the room between two on a line, `room` a line's width. The first line starts at `firstX` (what stands before
/// the items there; 0 when nothing does); an item that does not fit after it starts the next line at 0. An item wider than a whole
/// line gets a line of its own. `x[i]` and `line[i]` say where item i went; `lines` counts the lines (the first one included, even
/// when no item stayed on it); `right` is where the last item ends.
struct FlowFit { std::vector<float> x; std::vector<int> line; int lines = 0; float right = 0.0f; };
inline FlowFit FitFlow(const std::vector<float>& w, float gap, float firstX, float room) {
    auto ok = [](float v) { return std::isfinite(v) && v > 0.0f ? v : 0.0f; };
    gap = ok(gap); firstX = ok(firstX); room = ok(room);
    FlowFit f;
    f.x.assign(w.size(), 0.0f);
    f.line.assign(w.size(), 0);
    f.lines = 1;
    float right = firstX;      // where the last thing on this line ends
    int line = 0;
    bool fresh = true;         // none of our items is on this line yet
    for (std::size_t i = 0; i < w.size(); ++i) {
        const float wi = ok(w[i]);
        if (fresh) {
            if (line == 0 && firstX > 0.0f && !okaypanels::FitsOnLine(firstX, 0.0f, wi, room)) { ++line; right = 0.0f; }
            f.x[i] = right;
        } else if (okaypanels::FitsOnLine(right, gap, wi, room)) {
            f.x[i] = right + gap;
        } else {
            ++line;
            f.x[i] = 0.0f;
        }
        f.line[i] = line;
        right = f.x[i] + wi;
        fresh = false;
    }
    f.lines = line + 1;
    f.right = right;
    return f;
}

/// The three find options (Match case, Whole word, Pattern) wherever they are drawn: the find bar, the sidebar's Search page and
/// Find in Files. `longW` are the widths of the check boxes with their whole words, `shortW` with the short words (Case, Word,
/// Pattern). The whole words are used when they take no more lines than the short ones, wrapping when they have to (FitFlow). The
/// short words are used when they save a line (the sidebar showed them on one line, and its list of results starts under them), and
/// when a whole one is wider than a line.
struct FindOptionsFit { bool shortWords = false; FlowFit flow; };
inline FindOptionsFit FitFindOptions(const float longW[3], const float shortW[3], float gap, float firstX, float room) {
    FindOptionsFit r;
    const std::vector<float> l(longW, longW + 3), s(shortW, shortW + 3);
    auto fin = [](float v) { return std::isfinite(v) && v > 0.0f ? v : 0.0f; };
    const float widest = std::max(fin(l[0]), std::max(fin(l[1]), fin(l[2])));
    FlowFit whole = FitFlow(l, gap, firstX, room), brief = FitFlow(s, gap, firstX, room);
    r.shortWords = !(widest <= fin(room) + 0.5f) || brief.lines < whole.lines;
    r.flow = r.shortWords ? std::move(brief) : std::move(whole);
    return r;
}

/// The find bar's first row and what follows it (Edit > Find / Replace), in a bar `rowW` wide. The row is laid out from the right:
/// the close button and the "Replace..." toggle are pinned at the right edge (`closeW`, `toggleW`), so they are never cut; the Find
/// field takes what is left of them, at least `fieldMin` and at most `fieldMax`. After the field come the three options (`optW`)
/// and then Previous, Next and the count as one group (`navW`):
///   * all of it on the first row when it fits beside a field of `fieldMin`;
///   * else the options stay and Previous / Next / the count go to a second row;
///   * else the field has the first row to itself and the options and the group wrap under it (FitFlow);
///   * and when the pinned buttons leave the field under half of `fieldMin`, the field goes to a row of its own under them
///     (`fieldLine` 1) with the bar's width, and the options and the group follow from the row after.
/// `fieldW` is never under 1: OkayUI reads a width of 0 as "to the right edge", which drew the field across the pinned buttons.
/// Every x is from the bar's left edge. `lines` is how many rows the bar needs before the Replace row (FindBarHeight).
struct FindBarFit {
    float fieldX = 0.0f, fieldW = 0.0f, toggleX = 0.0f, closeX = 0.0f; int fieldLine = 0;
    float optX[3] = {0.0f, 0.0f, 0.0f}; int optLine[3] = {0, 0, 0};
    float navX = 0.0f; int navLine = 0;
    int lines = 1;
};
inline FindBarFit FitFindBarRow(float rowW, float pad, float gap, float fieldMin, float fieldMax, const float optW[3], float navW,
                                float toggleW, float closeW) {
    auto ok = [](float v) { return std::isfinite(v) && v > 0.0f ? v : 0.0f; };
    rowW = ok(rowW); pad = ok(pad); gap = ok(gap); fieldMin = ok(fieldMin); fieldMax = std::max(fieldMin, ok(fieldMax));
    navW = ok(navW); toggleW = ok(toggleW); closeW = ok(closeW);
    const float o[3] = {ok(optW[0]), ok(optW[1]), ok(optW[2])};
    const float optsW = o[0] + gap + o[1] + gap + o[2];
    FindBarFit r;
    r.fieldX = pad;
    r.closeX = std::max(pad, rowW - pad - closeW);
    r.toggleX = std::max(pad, r.closeX - gap - toggleW);
    const float room = std::max(0.0f, r.toggleX - gap - pad);   // the first row, left of the pinned buttons
    auto optsAfterField = [&] {
        float x = r.fieldX + r.fieldW + gap;
        for (int i = 0; i < 3; ++i) { r.optX[i] = x; r.optLine[i] = 0; x += o[i] + gap; }
        return x;
    };
    if (fieldMin + gap + optsW + gap + navW <= room + 0.5f) {
        r.fieldW = std::min(fieldMax, room - (gap + optsW + gap + navW));
        r.navX = optsAfterField();
        r.navLine = 0;
        r.lines = 1;
    } else if (fieldMin + gap + optsW <= room + 0.5f) {
        r.fieldW = std::min(fieldMax, room - (gap + optsW));
        optsAfterField();
        r.navX = pad;
        r.navLine = 1;
        r.lines = 2;
    } else {
        const float inside = std::max(0.0f, rowW - pad * 2.0f);
        if (room + 0.5f >= fieldMin * 0.5f) r.fieldW = std::min(fieldMax, room);
        else { r.fieldLine = 1; r.fieldW = std::min(fieldMax, inside); }
        const int first = r.fieldLine + 1;
        const FlowFit f = FitFlow({o[0], o[1], o[2], navW}, gap, 0.0f, inside);
        for (int i = 0; i < 3; ++i) { r.optX[i] = pad + f.x[(std::size_t)i]; r.optLine[i] = first + f.line[(std::size_t)i]; }
        r.navX = pad + f.x[3];
        r.navLine = first + f.line[3];
        r.lines = first + f.lines;
    }
    r.fieldW = std::max(1.0f, r.fieldW);
    return r;
}
/// The find bar's Replace row in a bar `rowW` wide: the field (`wantW` wide when there is room) and after it the Replace and
/// Replace All buttons (`buttonsW` together, with the gap between them). The field takes the room the buttons leave; when that is
/// under `leastW`, the buttons go under the field at the left (`below`: the bar needs one more row) and the field has the bar's
/// width. `fieldW` is never under 1 (see FindBarFit).
struct ReplaceRowFit { float fieldW = 1.0f; bool below = false; };
inline ReplaceRowFit FitReplaceRow(float rowW, float pad, float gap, float wantW, float leastW, float buttonsW) {
    auto ok = [](float v) { return std::isfinite(v) && v > 0.0f ? v : 0.0f; };
    rowW = ok(rowW); pad = ok(pad); gap = ok(gap); wantW = ok(wantW); leastW = ok(leastW); buttonsW = ok(buttonsW);
    ReplaceRowFit r;
    const float beside = rowW - pad * 2.0f - gap - buttonsW;
    r.below = beside + 0.5f < std::min(leastW, wantW);
    r.fieldW = std::max(1.0f, std::min(wantW, r.below ? rowW - pad * 2.0f : beside));
    return r;
}
/// The find bar's height with `lines` rows (FitFindBarRow) and the Replace row under them, from FitFindBar's rows: one row is
/// `rows.one`, each further row `rows.step` more. One line and Replace: exactly `rows.two`, as before.
inline float FindBarHeight(const FindBarRows& rows, int lines, bool replace) {
    return rows.one + rows.step * (float)(std::clamp(lines, 1, 8) - 1 + (replace ? 1 : 0));
}

/// Find in Files' first row in the bottom panel, `rowW` wide inside its margins: the "Find in Files" label (`labelW`), the field,
/// the Search button (`searchW`) right after the field because it is the row's main action, then the three options. Everything is
/// on one line when it fits beside a field of `fieldMin`; otherwise the field takes the room left of Search (at most `fieldMax`)
/// and the options wrap to the next line (FitFindOptions). When the label and Search leave the field under half of `fieldMin`, the
/// label keeps the first line and the field and Search go under it from the left (`fieldLine` 1). `fieldW` is never under 1
/// (see FindBarFit). Every x is from the row's left; `opts.flow.line` 0 is the field's line; `lines` counts the label's line too.
struct FindFilesFit { float fieldX = 0.0f, fieldW = 0.0f, searchX = 0.0f; int fieldLine = 0; FindOptionsFit opts; int lines = 1; };
inline FindFilesFit FitFindFilesRow(float rowW, float gap, float labelW, float fieldMin, float fieldMax, float searchW,
                                    const float longW[3], const float shortW[3]) {
    auto ok = [](float v) { return std::isfinite(v) && v > 0.0f ? v : 0.0f; };
    rowW = ok(rowW); gap = ok(gap); labelW = ok(labelW); fieldMin = ok(fieldMin); fieldMax = std::max(fieldMin, ok(fieldMax)); searchW = ok(searchW);
    FindFilesFit r;
    r.fieldX = labelW > 0.0f ? labelW + gap : 0.0f;
    const float optsW = ok(longW[0]) + gap + ok(longW[1]) + gap + ok(longW[2]);
    const float rest = gap + searchW + gap + optsW;
    const float forField = rowW - r.fieldX - gap - searchW;   // with nothing after Search
    if (r.fieldX + fieldMin + rest <= rowW + 0.5f) r.fieldW = std::min(fieldMax, rowW - r.fieldX - rest);
    else if (forField + 0.5f >= fieldMin * 0.5f) r.fieldW = std::min(fieldMax, forField);
    else { r.fieldLine = 1; r.fieldX = 0.0f; r.fieldW = std::min(fieldMax, rowW - gap - searchW); }
    r.fieldW = std::max(1.0f, r.fieldW);
    r.searchX = r.fieldX + r.fieldW + gap;
    r.opts = FitFindOptions(longW, shortW, gap, r.searchX + searchW + gap, rowW);
    r.lines = r.fieldLine + r.opts.flow.lines;
    return r;
}

/// A bar with a sentence and buttons (the "changed on disk" bar): as tall as its buttons need (`frameH`: a button's height) with
/// 5 px above and below, never under the 34 px it had. The buttons (`buttonsW` together) are pinned at the right and the sentence
/// (`textW`) is fitted to the room left of them; when under 200 px (or the sentence's width, if less) would be left for it, the
/// sentence gets the first line and the buttons go under it at the left. Sizes written for 100% are times `scale`.
struct NoticeBarFit { float height = 34.0f; bool below = false; float textX = 0.0f, textY = 0.0f, textW = 0.0f, buttonsX = 0.0f, buttonsY = 0.0f; };
inline NoticeBarFit FitNoticeBar(float rowW, float frameH, float lineH, float textW, float buttonsW, float scale) {
    if (!(scale > 0.0f) || !std::isfinite(scale)) scale = 1.0f;
    auto ok = [](float v) { return std::isfinite(v) && v > 0.0f ? v : 0.0f; };
    rowW = ok(rowW); frameH = std::ceil(ok(frameH)); lineH = std::ceil(ok(lineH)); textW = ok(textW); buttonsW = ok(buttonsW);
    const float padX = IdePx(10.0f, scale), padY = IdePx(5.0f, scale);
    NoticeBarFit r;
    r.textX = padX;
    const float right = std::max(padX, rowW - padX - buttonsW);
    const float beside = right - padX - padX;
    if (beside + 0.5f >= std::min(textW, IdePx(200.0f, scale))) {
        r.height = std::max(IdePx(34.0f, scale), padY + frameH + padY);
        r.buttonsX = right;
        r.buttonsY = std::floor((r.height - frameH) * 0.5f);
        r.textY = std::floor((r.height - lineH) * 0.5f);
        r.textW = std::max(0.0f, std::min(textW, beside));
    } else {
        r.below = true;
        r.textY = padY;
        r.textW = std::max(0.0f, std::min(textW, rowW - padX * 2.0f));
        r.buttonsX = padX;
        r.buttonsY = padY + lineH + IdePx(4.0f, scale);
        r.height = std::max(IdePx(34.0f, scale), r.buttonsY + frameH + padY);
    }
    return r;
}

/// One loading bar's row above the status line, in a strip `rowW` wide: the row is a field's height (`frameH`) and 6 px, never
/// under the 28 px it had; the title's column is 260 px or 30% of the strip, whichever is less; the Cancel button is as wide as its
/// text (`cancelW`) at the right; the bar takes the room between, at least 40 px. Sizes written for 100% are times `scale`.
struct WorkRowFit { float rowH = 28.0f, itemH = 20.0f, labelW = 0.0f, barX = 0.0f, barW = 0.0f, cancelX = 0.0f; };
inline WorkRowFit FitWorkRow(float rowW, float frameH, float cancelW, float scale) {
    if (!(scale > 0.0f) || !std::isfinite(scale)) scale = 1.0f;
    auto ok = [](float v) { return std::isfinite(v) && v > 0.0f ? v : 0.0f; };
    rowW = ok(rowW); frameH = std::ceil(ok(frameH)); cancelW = ok(cancelW);
    WorkRowFit r;
    r.itemH = std::max(IdePx(20.0f, scale), frameH);
    r.rowH = std::max(IdePx(28.0f, scale), r.itemH + IdePx(6.0f, scale));
    r.labelW = std::min(IdePx(260.0f, scale), rowW * 0.3f);
    r.barX = r.labelW;
    r.cancelX = std::max(0.0f, rowW - IdePx(10.0f, scale) - cancelW);
    r.barW = std::max(IdePx(40.0f, scale), r.cancelX - IdePx(14.0f, scale) - r.barX);
    return r;
}

/// The Debugger panel's three boxes (Call stack, Locals, Watch) in a panel `W` wide with `H` of height under its head line. Side
/// by side while each is at least `minW` wide (as before: a third of the width less the gaps); otherwise two on a line and Watch
/// under them across the panel, or one under the other, and then the boxes are at least `minH` tall and the area scrolls
/// (`scroll`) when they do not fit in `H`. A box is never narrower than `minW`.
struct DebugColumnsFit { int perRow = 3, rows = 1; float colW = 0.0f, colH = 0.0f, gap = 4.0f; bool scroll = false; };
inline DebugColumnsFit FitDebugColumns(float W, float H, float minW, float minH) {
    auto ok = [](float v) { return std::isfinite(v) && v > 0.0f ? v : 0.0f; };
    W = ok(W); H = ok(H); minW = ok(minW); minH = ok(minH);
    DebugColumnsFit r;
    auto widthFor = [&](int n) { return (W - 16.0f - r.gap * (float)(n - 1)) / (float)n; };
    r.perRow = widthFor(3) >= minW ? 3 : widthFor(2) >= minW ? 2 : 1;
    r.rows = r.perRow == 3 ? 1 : r.perRow == 2 ? 2 : 3;
    r.colW = std::max(minW, widthFor(r.perRow));
    if (r.rows == 1) r.colH = std::max(20.0f, H);
    else {
        r.colH = std::max(minH, std::floor((H - r.gap * (float)(r.rows - 1)) / (float)r.rows));
        r.scroll = r.colH * (float)r.rows + r.gap * (float)(r.rows - 1) > H + 0.5f;
    }
    return r;
}

/// The status line's left text (the notice, or the file and the block the caret is in): the room it really has, from 10 px inside
/// the line's left edge to 20 px before the leftmost of the right side's words at `rightX` (both from the line's left).
inline float StatusLeftRoom(float rightX) {
    return std::isfinite(rightX) ? std::max(0.0f, rightX - 10.0f - 20.0f) : 0.0f;
}
/// Whether one more word, `wordW` wide and ending at `rightEnd` (from the line's left), may be drawn on the right side: only while
/// the left text keeps `leftLeast` after it. The left text always had 40 px, because results are reported only there; it kept them
/// by drawing over the right side's words. Now a word that would take them is left out instead, and so are the words after it.
inline bool StatusRightWordFits(float rightEnd, float wordW, float leftLeast) {
    return std::isfinite(rightEnd) && std::isfinite(wordW) && StatusLeftRoom(rightEnd - wordW) + 0.5f >= leftLeast;
}
/// What the left text shows without a notice: the file and the block the caret is in when both fit (2, `bothW` is their width);
/// otherwise the block is left out first and the file alone is shown, cut when it has to be (1); nothing when there is no room (0).
inline int StatusLeftParts(float room, float bothW) {
    if (!(room > 0.0f)) return 0;
    return std::isfinite(bothW) && bothW <= room + 0.5f ? 2 : 1;
}

/// `text` for a tooltip: lines of at most `perLine` characters, broken at a space where there is one (a tooltip does not wrap by
/// itself, so a long output line or notice would run off the screen), never inside a UTF-8 character, and at most about 900 bytes
/// (a tooltip holds 1 KB), ending in "..." when it was longer.
inline std::string TipLines(const std::string& text, std::size_t perLine = 90) {
    std::string out;
    std::size_t i = 0, onLine = 0, lastSpace = std::string::npos;
    const std::size_t most = 900;
    while (i < text.size() && out.size() < most) {
        std::size_t n = 1;
        while (i + n < text.size() && ((unsigned char)text[i + n] & 0xC0) == 0x80) ++n;   // one whole character
        if (text[i] == '\n') { onLine = 0; lastSpace = std::string::npos; out += '\n'; i += n; continue; }
        if (onLine >= perLine) {
            if (lastSpace != std::string::npos) { out[lastSpace] = '\n'; onLine = out.size() - lastSpace - 1; }
            else { out += '\n'; onLine = 0; }
            lastSpace = std::string::npos;
        }
        if (text[i] == ' ') lastSpace = out.size();
        out.append(text, i, n);
        ++onLine;
        i += n;
    }
    if (i < text.size()) out += "...";
    return out;
}

// ---- UI round 21 (the owner's "fix the UI for my visual script and script editor", group 3) --------------------------------------
// The Script Editor's sidebar pages and dialog boxes: the rows of the Problems, Find results and Uses lists, the Outline's sizes,
// the fields of New Script / New Program / New Module and the file boxes, and the hints of the empty code area.

/// The room a dialog box's rows have: the box okayuiapp::BeginDialog draws for a wanted width `bw` in an app `W` wide
/// (FitDialogBox: never wider than the app less 20 px), less its padding on both sides.
inline float DialogInnerWidth(float W, float bw, float scale) {
    const DialogBox b = FitDialogBox(0.0f, 0.0f, W, 0.0f, bw, 0.0f, scale);
    return std::max(0.0f, b.w - b.padX * 2.0f);
}
/// A field's width in a row `inner` wide when its label stands after it (`labelW`: the widest label of the box's fields, so they
/// line up; `gap`: the room between a field and its label): the `want` it always had while the label still fits after it, narrower
/// in a narrow box, and never under 1 (OkayUI reads a width of 0 as "to the right edge").
inline float LabelledFieldWidth(float inner, float labelW, float gap, float want) {
    auto ok = [](float v) { return std::isfinite(v) && v > 0.0f ? v : 0.0f; };
    inner = ok(inner); labelW = ok(labelW); gap = ok(gap); want = ok(want);
    return std::max(1.0f, std::min(want, inner - gap - labelW));
}

/// A line of hints written as pairs four spaces apart ("Go to File: Ctrl+Shift+N    Find in Files: Ctrl+Shift+F"), for a room
/// `room` wide: the line itself while it fits, otherwise one pair per line. `measure(text)` gives a text's width.
template <class Measure>
std::vector<std::string> SplitHintLine(const std::string& line, float room, Measure&& measure) {   // dup-allow: a layout rule (break only when the line does not fit, at four-space gaps); okay::str splits on one character
    std::vector<std::string> out;
    if (!(measure(line) > room)) { out.push_back(line); return out; }
    std::size_t from = 0;
    while (from <= line.size()) {
        const std::size_t cut = line.find("    ", from);
        const std::string part = line.substr(from, cut == std::string::npos ? std::string::npos : cut - from);
        if (!part.empty()) out.push_back(part);
        if (cut == std::string::npos) break;
        from = line.find_first_not_of(' ', cut);
        if (from == std::string::npos) break;
    }
    if (out.empty()) out.push_back(line);
    return out;
}

/// One row of a list that names a place (the Problems list, Find results, Uses): a small mark at the left (`mark`: the row has
/// one), then the main text, which is what the person reads (the message, the line of code), and at the right, dim, where it is
/// (`rightW`: "Player.okay:12"; `shortW`: the line number alone, "12"). `rowW` and `lineH` are the row's width and the text
/// line's height. The main text gets the room that is left and is cut there; the place is shown whole while the main text keeps
/// at least 60% of the row or fits beside it; otherwise only the line number is shown; in a row too narrow even for that, nothing
/// (the tooltip has all of it). Every x is from the row's left.
struct ListRowFit {
    float markX = 0.0f, markR = 0.0f;   // the mark's middle and its radius (0: no mark)
    float mainX = 0.0f, mainW = 0.0f;   // where the main text starts and the room it has
    float rightX = 0.0f;                // where the place starts
    int right = 0;                      // 2: the whole place, 1: the line number alone, 0: none
};
inline ListRowFit FitListRow(float rowW, float lineH, bool mark, float mainTextW, float rightW, float shortW, float scale) {
    if (!(scale > 0.0f) || !std::isfinite(scale)) scale = 1.0f;
    auto ok = [](float v) { return std::isfinite(v) && v > 0.0f ? v : 0.0f; };
    rowW = ok(rowW); lineH = ok(lineH); mainTextW = ok(mainTextW); rightW = ok(rightW); shortW = std::min(ok(shortW), rightW);
    const float pad = IdePx(6.0f, scale), gap = IdePx(10.0f, scale), endPad = IdePx(8.0f, scale);
    ListRowFit r;
    r.mainX = pad;
    if (mark) {
        r.markR = std::max(2.0f, std::round(lineH * 0.2f));
        r.markX = pad + r.markR;
        r.mainX = pad + r.markR * 2.0f + IdePx(6.0f, scale);
    }
    const float room = std::max(0.0f, rowW - r.mainX - endPad);   // for the main text, the gap and the place
    auto leftFor = [&](float w) { return room - gap - w; };
    if (rightW > 0.0f && (leftFor(rightW) + 0.5f >= mainTextW || leftFor(rightW) >= rowW * 0.6f)) r.right = 2;
    else if (shortW > 0.0f && (leftFor(shortW) + 0.5f >= mainTextW || leftFor(shortW) >= rowW * 0.4f)) r.right = 1;
    const float shown = r.right == 2 ? rightW : r.right == 1 ? shortW : 0.0f;
    r.mainW = r.right ? std::max(0.0f, leftFor(shown)) : room;
    r.rightX = rowW - endPad - shown;
    return r;
}

/// The words of one row of those lists (FitListRow draws them). `main` comes first, `right` is the place in full and `rightShort`
/// its line number alone; `tip` is all of it for the tooltip (TipLines: a tooltip does not wrap by itself); `mark` is ListMark_*.
enum ListMark { ListMark_None = 0, ListMark_Error = 1, ListMark_Warning = 2 };
struct ListRowWords { std::string main, right, rightShort, tip; int mark = ListMark_None; };
/// The file's name without its folders ("Assets/Scripts/Player.okay" gives "Player.okay").
inline std::string ListRowFileName(const std::string& file) {
    const std::size_t slash = file.find_last_of("/\\");
    return slash == std::string::npos ? file : file.substr(slash + 1);
}
/// A problem: `severity` 0 is an error and anything else a warning (the list always called a note a warning, and the status line
/// counts it as one); `line` 1-based; `file` is the file's path in the project when the problem is
/// in another file than the shown one ("" for the shown file). The message comes first; "error" and "warning" are the mark's
/// colour and the tooltip's first word instead of words that took the row's room.
inline ListRowWords MakeProblemRow(int severity, int line, const std::string& message, const std::string& file = std::string()) {
    ListRowWords w;
    w.mark = severity == 0 ? ListMark_Error : ListMark_Warning;
    w.main = message;
    w.rightShort = std::to_string(line);
    w.right = file.empty() ? w.rightShort : ListRowFileName(file) + ":" + w.rightShort;
    const char* word = w.mark == ListMark_Error ? "Error" : "Warning";
    w.tip = TipLines(std::string(word) + (file.empty() ? " on line " + w.rightShort : " in " + file + ", line " + w.rightShort) + ":\n" + message);
    return w;
}
/// A place found by Find in Files or Uses: the line's text without the spaces it starts with comes first, the file and line after.
inline ListRowWords MakePlaceRow(const std::string& file, int line, const std::string& lineText) {
    ListRowWords w;
    const std::size_t a = lineText.find_first_not_of(" \t");
    w.main = a == std::string::npos ? std::string() : lineText.substr(a);
    w.rightShort = std::to_string(line);
    w.right = ListRowFileName(file) + ":" + w.rightShort;
    w.tip = TipLines(file + ", line " + w.rightShort + (w.main.empty() ? std::string() : "\n" + w.main));
    return w;
}

/// Whether a list of places in several files (Find results, Uses, other files' problems) names each file once, on a dim line
/// above its rows, instead of at the right of every row: when the list is too narrow for "Player.okay:12" beside the row's text
/// (under 320 px at 100%: the sidebar). Its rows then show their line number alone.
inline bool ListGroupsByFile(float listW, float scale) {
    if (!(scale > 0.0f) || !std::isfinite(scale)) scale = 1.0f;
    return std::isfinite(listW) && listW < IdePx(320.0f, scale);
}

/// A Local History row in a list `room` wide: `time` is "2025-11-24 16:31:02" and `label` what the copy is ("saved"). All of it
/// while it fits; else without the year and the seconds ("11-24 16:31  saved"); else that time alone. `measure(text)` gives a
/// text's width. (The row was cut from the right, so in a narrow list the hour was the part that was lost.)
template <class Measure>
std::string HistoryRowText(const std::string& time, const std::string& label, float room, Measure&& measure) {
    const std::string whole = label.empty() ? time : time + "  " + label;
    if (!(measure(whole) > room) || time.size() < 16) return whole;
    const std::string brief = time.substr(5, 11);   // "11-24 16:31"
    const std::string both = label.empty() ? brief : brief + "  " + label;
    return !(measure(both) > room) ? both : brief;
}

/// The Outline page's row sizes from the text line's height `lineH` (they were 14 / 14 / 20 / 8 px at every size, so at 150% the
/// kind's letter was bigger than its box and touched the name). At a line of 18 to 19 px they are those numbers exactly.
struct OutlineRowFit {
    float box = 14.0f;         // the kind letter's box (a square)
    float pad = 4.0f;          // before the box
    float memberIndent = 14.0f;   // a member is this far in
    float nameX = 20.0f;       // the name, from the box's left
    float numberPad = 8.0f;    // after the line number, and at least this much between the name and it
};
inline OutlineRowFit FitOutlineRow(float lineH) {
    OutlineRowFit r;
    if (!std::isfinite(lineH) || lineH <= 0.0f) return r;
    r.box = std::max(14.0f, std::round(lineH * 0.75f));
    r.pad = std::round(r.box * 2.0f / 7.0f);
    r.memberIndent = r.box;
    r.nameX = r.box + std::round(r.box * 3.0f / 7.0f);
    r.numberPad = std::round(r.box * 4.0f / 7.0f);
    return r;
}
/// The room an Outline row's name has: from where it starts (`startX` from the row's left: the pad, a member's indent and
/// OutlineRowFit::nameX) to the line number (`numberW` wide) at the row's right, with the number's pad on both sides of it.
inline float OutlineNameRoom(const OutlineRowFit& f, float rowW, float startX, float numberW) {
    auto ok = [](float v) { return std::isfinite(v) && v > 0.0f ? v : 0.0f; };
    return std::max(0.0f, ok(rowW) - ok(startX) - ok(numberW) - f.numberPad * 2.0f);
}

/// The room a name has in a row of the Files tree: the row's width less its own inset (`inset`) and what stands before the name
/// (`leadW`: the room kept for the chevron), and `after`: how far past the row's end the name may still be drawn (the list keeps
/// room there for its scroll bar; while it does not scroll that room is free, and a name that fits in it is not cut).
inline float TreeNameRoom(float rowW, float leadW, float inset, float after) {
    auto ok = [](float v) { return std::isfinite(v) && v > 0.0f ? v : 0.0f; };
    return std::max(0.0f, ok(rowW) - ok(leadW) - ok(inset) + ok(after));
}
/// A file name cut right after its dot ("Enemy." and "...") reads as four dots: the name's own dot is left out there.
inline std::string TidyCutName(std::string cut) {
    if (cut.size() >= 4 && cut.compare(cut.size() - 4, 4, "....") == 0) cut.erase(cut.size() - 1);
    return cut;
}

/// An answer that costs a look at the disk ("is there a file with this name?"), asked again only when the question changes (a
/// dialog asked it twice on every frame it was open). `ask(key)` is called when `key` is not the one answered last; Forget() makes
/// the next Get ask again (the dialog opened again, or a file was just made).
struct AskOnce {
    std::string key;
    bool known = false, answer = false;
    template <class Ask>
    bool Get(const std::string& k, Ask&& ask) {
        if (!known || k != key) { key = k; answer = ask(k); known = true; }
        return answer;
    }
    void Forget() { known = false; }
};


// ---- two fixes after the group 3 pictures (coordinator's review, 2026-12-09) ------------------------------------------------------

/// A line of a program's output in a list `room` wide: the pieces it is drawn in, one row each (the Output panel wraps; it cut a
/// long line at its right edge). Every character is kept, the spaces that indent it too. A piece ends before the last space that
/// fits (that one space is where the line breaks), or, in a word wider than the row, after the last whole character that fits (a
/// UTF-8 character is never cut; a row always takes at least one). A line that fits is one piece; an empty line is one empty
/// piece. `measure(text)` gives a text's width.
template <class Measure>
std::vector<std::string> BreakOutputLine(const std::string& text, float room, Measure&& measure) {
    std::vector<std::string> out;
    if (!(room > 1.0f)) room = 1.0f;   // NaN or a panel with no room: still one character a row, and the loop ends
    std::size_t from = 0;
    for (;;) {
        if (!(measure(text.substr(from)) > room)) { out.push_back(text.substr(from)); break; }
        std::vector<std::size_t> ends;   // where a whole character ends, after `from`
        for (std::size_t i = from + 1; i <= text.size(); ++i)
            if (i == text.size() || (static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) ends.push_back(i);
        std::size_t lo = 0, hi = ends.size() - 1;   // the last end that fits (the widths only grow); the first one at least
        while (lo < hi) {
            const std::size_t mid = (lo + hi + 1) / 2;
            if (measure(text.substr(from, ends[mid] - from)) > room) hi = mid - 1; else lo = mid;
        }
        const std::size_t end = ends[lo];
        std::size_t cut = end, next = end;
        if (end < text.size() && text[end] == ' ') {
            next = end + 1;   // the break falls on a space: it goes, the next row starts after it
        } else {
            const std::size_t sp = text.rfind(' ', end - 1);
            const std::size_t firstWord = text.find_first_not_of(' ', from);
            if (sp != std::string::npos && sp > from && firstWord < sp) { cut = sp; next = sp + 1; }   // not inside the indent
        }
        out.push_back(text.substr(from, cut - from));
        from = next;
        if (from >= text.size()) break;
    }
    return out;
}

/// "1 script", "2 scripts" (the count and the word that goes with it). The editor's own is okaypb::ctx::Plural
/// (editor/ProjectContextModel.hpp); this header is also built into the installer, OkayInput and the engine's C interface, which
/// do not see editor/, so it says the same rule here.
inline std::string CountOf(int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

/// The status line after Check All Scripts: "Checked 3 scripts: 2 errors, 1 warning in 2 files" (one of each is said in the
/// singular; it said "1 warnings" and "1 files").
inline std::string CheckAllNotice(int scripts, int errors, int warnings, int files) {
    return "Checked " + CountOf(scripts, "script", "scripts") + ": " + CountOf(errors, "error", "errors") + ", " +
           CountOf(warnings, "warning", "warnings") + " in " + CountOf(files, "file", "files");
}

} // namespace okayscriptide
