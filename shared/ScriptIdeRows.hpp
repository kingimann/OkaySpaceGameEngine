#pragma once
// The heights of the Script Editor's fixed rows (shared/ScriptIdeApp.cpp: the menu row, the tab strip, the status line), from the text
// line and the menu bar's height. Pure maths with no UI in it, so it is unit tested (tests/test_editor_layout.cpp). Written for the
// editor UI audit (docs/editor/editor_ui_audit.md, item 40, UI round 10): the rows were a fixed 26, 30 and 24 px, so in the editor at
// 150% (a 27 px text line, a 48 px menu bar) the menu row cut the menu's words in half. A row keeps its old height while its text fits
// it as drawn, so the standalone Script Editor and the editor at 100% are unchanged; it grows only when the text would be cut.
// Written by us; no code from another project.
#include "okay/UI/OkayUITabFit.hpp"   // tabfit::FitTabs: which tabs give up room first (the editor's dock strip uses it too)

#include <algorithm>
#include <cmath>
#include <cstddef>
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

// ---- UI round 18 (the owner's "fix the UI for my visual script and script editor", group 1) --------------------------------------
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

} // namespace okayscriptide
