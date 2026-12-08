#include "test_framework.hpp"
#include "ProjectLayout.hpp"
#include "EditorLayoutMath.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace oked::projectlayout;

static void layout_columns_value() {
    CHECK(ColumnsFromInt(1) == Columns::One);
    CHECK(ColumnsFromInt(2) == Columns::Two);
    CHECK(ColumnsFromInt(0) == Columns::Two);    // anything else: the default, two columns
    CHECK(ColumnsFromInt(-4) == Columns::Two);
    CHECK(ColumnsFromInt(99) == Columns::Two);
    CHECK(ColumnsToInt(Columns::One) == 1 && ColumnsToInt(Columns::Two) == 2);
    CHECK(std::string(ColumnsLabel(Columns::One)) == "One column");
    CHECK(std::string(ColumnsLabel(Columns::Two)) == "Two columns");
    CHECK(Other(Columns::One) == Columns::Two && Other(Columns::Two) == Columns::One);
}
static void layout_divider_clamp() {
    CHECK_NEAR(ClampTreeWidth(800, 200), 200, 0.01);
    CHECK_NEAR(ClampTreeWidth(800, 10), kMinTreeW, 0.01);          // not smaller than the minimum
    CHECK_NEAR(ClampTreeWidth(2000, 5000), kMaxTreeW, 0.01);       // not bigger than the maximum
    // the right side always keeps its minimum width
    CHECK_NEAR(ClampTreeWidth(500, 480), 500 - kMinContentW - kSplitterW, 0.01);
    // a very narrow panel: still sane, never negative, never wider than the panel
    const float n = ClampTreeWidth(100, 200);
    CHECK(n >= 0 && n < 100);
    CHECK(ClampTreeWidth(0, 200) == 0);
}
static void layout_split_widths() {
    const Split two = SplitWidths(Columns::Two, 900, 250);
    CHECK_NEAR(two.tree, 250, 0.01);
    CHECK_NEAR(two.splitter, kSplitterW, 0.01);
    CHECK_NEAR(two.tree + two.splitter + two.content, 900, 0.01);
    CHECK(two.content >= kMinContentW);
    const Split one = SplitWidths(Columns::One, 900, 250);
    CHECK(one.tree == 0 && one.splitter == 0);
    CHECK_NEAR(one.content, 900, 0.01);
}
static void layout_divider_drag() {
    CHECK_NEAR(DragTreeWidth(800, 200, 30), 230, 0.01);
    CHECK_NEAR(DragTreeWidth(800, 200, -500), kMinTreeW, 0.01);
    CHECK_NEAR(DragTreeWidth(600, 200, 5000), 600 - kMinContentW - kSplitterW, 0.01);
}
static void layout_indent_and_arrow() {
    CHECK(RowIndent(0) == 0);
    CHECK(RowIndent(2) == 2 * kIndentStep);
    CHECK(RowIndent(-1) == 0);
    CHECK(OnDisclosureArrow(0, 4.0f, 10.0f));       // inside the arrow slot of a top-level row
    CHECK(!OnDisclosureArrow(0, 4.0f, 60.0f));      // on the name
    CHECK(OnDisclosureArrow(2, 4.0f, 4.0f + RowIndent(2) + 5.0f));
    CHECK(!OnDisclosureArrow(2, 4.0f, 4.0f + 3.0f));  // left of this row's arrow
}

// A small fake folder tree:  A(folder) { a1.txt, B(folder){ b1.txt }, a2.txt }   C(folder, empty)   z.txt
static std::vector<Item> kidsOf(const std::string& id) {
    static const std::map<std::string, std::vector<Item>> m = {
        {"", {{"A", true}, {"C", true}, {"z.txt", false}}},
        {"A", {{"A/a1.txt", false}, {"A/B", true}, {"A/a2.txt", false}}},
        {"A/B", {{"A/B/b1.txt", false}}},
        {"C", {}},
    };
    auto it = m.find(id);
    return it == m.end() ? std::vector<Item>() : it->second;
}
static std::vector<std::string> ids(const std::vector<Row>& r) { std::vector<std::string> o; for (auto& x : r) o.push_back(x.id); return o; }

static void layout_flatten_closed() {
    const auto rows = FlattenOpen("", {}, kidsOf);
    CHECK((ids(rows) == std::vector<std::string>{"A", "C", "z.txt"}));
    CHECK(rows[0].depth == 0 && rows[0].isFolder && !rows[0].open);
    CHECK(!rows[2].isFolder);
}
static void layout_flatten_open_in_place() {
    const auto rows = FlattenOpen("", {"A"}, kidsOf);
    CHECK((ids(rows) == std::vector<std::string>{"A", "A/a1.txt", "A/B", "A/a2.txt", "C", "z.txt"}));
    CHECK(rows[0].open);
    CHECK(rows[1].depth == 1 && rows[2].depth == 1 && rows[2].isFolder && !rows[2].open);
    const auto deep = FlattenOpen("", {"A", "A/B"}, kidsOf);
    CHECK(deep.size() == 7);
    CHECK(deep[3].id == "A/B/b1.txt" && deep[3].depth == 2);
    // an open folder whose parent is closed stays hidden
    const auto hidden = FlattenOpen("", {"A/B"}, kidsOf);
    CHECK(hidden.size() == 3);
}
static void layout_flatten_guards() {
    // a loop in the data (a folder that contains itself) must stop at the depth cap
    auto loop = [](const std::string&) { return std::vector<Item>{{"L", true}}; };
    const auto rows = FlattenOpen("", {"L"}, loop, 5);
    CHECK(rows.size() <= 6);
    CHECK(FlattenOpen("nothing", {}, kidsOf).empty());
}

static std::vector<Row> sample() { return FlattenOpen("", {"A"}, kidsOf); }   // A, a1, B, a2, C, z

static void layout_keys_up_down() {
    const auto r = sample();
    CHECK(MoveSelection(r, 0, Key::Down).select == 1);
    CHECK(MoveSelection(r, 5, Key::Down).select == 5);   // stops at the end
    CHECK(MoveSelection(r, 0, Key::Up).select == 0);     // stops at the top
    CHECK(MoveSelection(r, 3, Key::Up).select == 2);
    CHECK(MoveSelection(r, -1, Key::Down).select == 0);  // nothing selected: first row
    CHECK(MoveSelection(r, -1, Key::Up).select == 0);
    CHECK(MoveSelection(r, 2, Key::Home).select == 0);
    CHECK(MoveSelection(r, 2, Key::End).select == 5);
    CHECK(MoveSelection({}, -1, Key::Down).select == -1);
}
static void layout_keys_right_left() {
    auto r = sample();
    // Right on a closed folder opens it
    Move m = MoveSelection(r, 2, Key::Right);          // B is closed
    CHECK(m.select == 2 && m.expand == 2 && m.collapse == -1);
    // Right on an open folder steps into its first item
    m = MoveSelection(r, 0, Key::Right);
    CHECK(m.select == 1 && m.expand == -1);
    // Right on a file does nothing
    m = MoveSelection(r, 1, Key::Right);
    CHECK(m.select == 1 && m.expand == -1 && m.collapse == -1);
    // Left on an open folder closes it
    m = MoveSelection(r, 0, Key::Left);
    CHECK(m.select == 0 && m.collapse == 0);
    // Left on a file (or closed folder) goes to the folder that holds it
    m = MoveSelection(r, 1, Key::Left);
    CHECK(m.select == 0 && m.collapse == -1);
    m = MoveSelection(r, 2, Key::Left);
    CHECK(m.select == 0 && m.collapse == -1);
    // Left on a top-level closed row: nowhere to go
    m = MoveSelection(r, 4, Key::Left);
    CHECK(m.select == 4 && m.collapse == -1);
    // Right on an open but empty folder does not move
    std::vector<Row> e = {{"E", 0, true, true}, {"f", 0, false, false}};
    m = MoveSelection(e, 0, Key::Right);
    CHECK(m.select == 0);
}
static void layout_keys_enter() {
    const auto r = sample();
    CHECK(MoveSelection(r, 1, Key::Enter).open == 1);
    CHECK(MoveSelection(r, -1, Key::Enter).open == -1);
    CHECK(MoveSelection(r, 1, Key::Down).open == -1);
}
static void layout_rows_find_and_parent() {
    const auto r = sample();
    CHECK(IndexOfId(r, "A/B") == 2);
    CHECK(IndexOfId(r, "nope") == -1);
    CHECK(ParentRow(r, 3) == 0);
    CHECK(ParentRow(r, 0) == -1);
    CHECK(HasChildrenShown(r, 0));
    CHECK(!HasChildrenShown(r, 2));
}

static void layout_saved_with_editor_layout() {
    using okay::edlayout::ViewPrefs;
    // an old settings file with no project field loads as two columns
    ViewPrefs old = ViewPrefs::Parse("showcamhud 1\ndensity 1\nlayoutpreset 2\n");
    CHECK(old.projectColumns == 2);
    CHECK(old.camHud);
    ViewPrefs p;
    CHECK(p.projectColumns == 2);
    p.projectColumns = 1;
    const ViewPrefs back = ViewPrefs::Parse(p.Write());
    CHECK(back.projectColumns == 1);
    CHECK(ViewPrefs::Parse("projectcolumns 7\n").projectColumns == 2);   // junk falls back to the default
    CHECK(ViewPrefs::Parse("projectcolumns 0\n").projectColumns == 2);
    CHECK(ViewPrefs::Parse("projectcolumns 1\n").projectColumns == 1);
    // the other keys survive next to it
    ViewPrefs q; q.camHud = true; q.projectColumns = 1; q.layoutPreset = 3;
    const ViewPrefs q2 = ViewPrefs::Parse(q.Write());
    CHECK(q2.camHud && q2.projectColumns == 1 && q2.layoutPreset == 3);
}

// The details strip under the files: a short dock (the default bottom dock is about 220 px, so the list and strip share ~140 px)
// keeps a file list; a tall one gives the strip all it wants. Before: a fixed 168 px strip left a 140 px panel no list at all.
static void layout_details_strip_height() {
    const float want = 168.0f, minStrip = 36.0f;
    const float shortH = DetailsStripHeight(140.0f, want, minStrip);
    CHECK(140.0f - shortH >= 140.0f * 0.6f - 0.01f);   // the list keeps 60% of a very short panel
    CHECK(shortH >= minStrip);                           // and the strip still shows its first line
    CHECK_NEAR(DetailsStripHeight(600.0f, want, minStrip), want, 0.01);   // room: the strip's full height
    CHECK(600.0f - DetailsStripHeight(600.0f, want, minStrip) >= kMinListH);
    const float mid = DetailsStripHeight(250.0f, want, minStrip);   // in between: the list keeps kMinListH, the strip the rest
    CHECK_NEAR(mid, 250.0f - kMinListH, 0.01);
    CHECK_NEAR(DetailsStripHeight(600.0f, 36.0f, 36.0f), 36.0f, 0.01);   // nothing selected: one line
    CHECK(DetailsStripHeight(0.0f, want, minStrip) == 0.0f);
    CHECK(DetailsStripHeight(-5.0f, want, minStrip) == 0.0f);
    CHECK(DetailsStripHeight(40.0f, want, minStrip) <= 40.0f);
    CHECK(DetailsStripHeight(66.0f, 70.0f, 70.0f) == 0.0f);   // round 22: too short for the strip's line: no strip, the files get it all
    CHECK(DetailsStripHeight(89.0f, want, minStrip) == 0.0f && DetailsStripHeight(90.0f, want, minStrip) >= minStrip);   // 0.4 * 90 = 36
    for (float a = 1.0f; a < 1000.0f; a += 7.0f) { const float h = DetailsStripHeight(a, want, minStrip); CHECK(h == 0.0f || h >= minStrip); }
    for (float a = 1.0f; a < 1000.0f; a += 7.0f) {   // never negative, never more than the space, the list never below 60% or kMinListH
        const float h = DetailsStripHeight(a, want, minStrip);
        CHECK(h >= 0.0f && h <= a);
        CHECK(a - h >= std::min(kMinListH, a * 0.6f) - 0.01f);
    }
}

// The toolbar wraps to its own row when the breadcrumb leaves no room (a narrow dock ran it past the right edge).
static void layout_toolbar_row() {
    CHECK(ToolbarFitsOnRow(200.0f, 900.0f, 480.0f, 12.0f));
    CHECK(!ToolbarFitsOnRow(500.0f, 900.0f, 480.0f, 12.0f));
    CHECK(!ToolbarFitsOnRow(100.0f, 340.0f, 480.0f, 12.0f));   // the Scripting layout's narrow left column
    CHECK(ToolbarFitsOnRow(408.0f, 900.0f, 480.0f, 12.0f));     // exactly fits
}

// A deep folder's breadcrumb keeps the folder you are in and drops the oldest parts behind "...".
static void layout_breadcrumb_fit() {
    const std::vector<float> w = {60, 80, 70, 90};   // A / B / C / D
    CHECK(BreadcrumbFirstShown(w, 400, 20) == 0);     // all fit
    CHECK(BreadcrumbFirstShown(w, 290, 20) == 1);     // all is 300; 20 + 80 + 70 + 90 = 260 fits, A is dropped
    CHECK(BreadcrumbFirstShown(w, 200, 20) == 2);     // 20 + 70 + 90
    CHECK(BreadcrumbFirstShown(w, 120, 20) == 3);     // only D
    CHECK(BreadcrumbFirstShown(w, 10, 20) == 3);      // D even when nothing fits
    CHECK(BreadcrumbFirstShown({500}, 100, 20) == 0); // a single part is always shown
    CHECK(BreadcrumbFirstShown({}, 100, 20) == 0);
}

// UI round 21: the panel's sizes at 150% (the folder tree's limits, tiles, the one-column list's arrows) and the wrapped toolbar.
static void layout_scaled_sizes() {
    CHECK_NEAR(ClampTreeWidth(800, 200, 1.0f), ClampTreeWidth(800, 200), 0.01);   // 100%: as before
    CHECK_NEAR(ClampTreeWidth(1200, 100, 1.5f), kMinTreeW * 1.5f, 0.01);          // 210 px at 150%
    CHECK_NEAR(ClampTreeWidth(4000, 5000, 1.5f), kMaxTreeW * 1.5f, 0.01);
    CHECK_NEAR(ClampTreeWidth(600, 400, 1.5f), 600 - kMinContentW * 1.5f - 11.0f, 0.01);   // the contents keep 300 px and the 11 px strip
    CHECK_NEAR(ClampTreeWidth(400, 200, 1.5f), 160.0f, 0.01);                      // too narrow for both: 40%
    CHECK_NEAR(ClampTreeWidth(800, 200, std::nanf("")), ClampTreeWidth(800, 200), 0.01);   // a bad scale: 100%
    CHECK(ClampTreeWidth(std::nanf(""), 200, 1.5f) == 0.0f);
    const Split sp = SplitWidths(Columns::Two, 900, 250, 1.5f);
    CHECK_NEAR(sp.tree, 250, 0.01); CHECK_NEAR(sp.splitter, 11.0f, 0.01); CHECK_NEAR(sp.content, 639, 0.01);
    CHECK_NEAR(DragTreeWidth(900, 250, -200, 1.5f), 210, 0.01);
    CHECK_NEAR(RowIndent(2, 1.5f), 2 * kIndentStep * 1.5f, 0.01);
    CHECK(RowIndent(2, 1.0f) == RowIndent(2));
    CHECK(OnDisclosureArrow(1, 0.0f, 27.0f + 23.0f, 1.5f) && !OnDisclosureArrow(1, 0.0f, 27.0f + 25.0f, 1.5f));
    // tiles: the saved size times the scale; a short panel shrinks them, not under 40 px
    CHECK_NEAR(TileSide(64, 1.0f, 500, 40), 64, 0.01);
    CHECK_NEAR(TileSide(64, 1.5f, 500, 40), 96, 0.01);
    CHECK_NEAR(TileSide(128, 1.0f, 100, 40), 60, 0.01);     // 100 px tall: 60 px tiles fit their names
    CHECK_NEAR(TileSide(128, 1.0f, 50, 40), 40, 0.01);      // never under 40
    CHECK_NEAR(TileSide(128, 1.5f, 50, 40), 40, 0.01);      // 40 at 150% too: a short dock keeps a row of tiles with names
    CHECK_NEAR(TileSide(64, 1.5f, 130, 40), 90, 0.01);      // between: what fits
    CHECK_NEAR(TileSide(32, 1.0f, 20, 40), 32, 0.01);       // a size under 40 stays itself
    CHECK_NEAR(TileSide(64, 1.5f, std::nanf(""), 40), 96, 0.01);
    CHECK_NEAR(TileSide(-3, 1.0f, 500, 40), 64, 0.01);      // a bad saved size: 64
    // the toolbar wraps into rows that fit
    const std::vector<float> w = {45, 100, 190, 45, 45, 195};
    std::vector<int> r = WrapRows(w, 18, 2000);
    CHECK(RowCount(r) == 1 && r.back() == 0);              // a wide dock: one row
    r = WrapRows(w, 18, 400);
    CHECK(RowCount(r) == 2 && r[0] == 0 && r[1] == 0 && r[2] == 0 && r[3] == 1 && r[4] == 1 && r[5] == 1);   // 45+100+190 + gaps = 371
    r = WrapRows(w, 18, 230);                              // the Tall layout's middle column at 150%
    CHECK(RowCount(r) == 4);
    for (std::size_t i = 0; i < w.size(); ++i) {           // every row fits (or is one item wider than the row)
        float used = 0; int n = 0;
        for (std::size_t j = 0; j < w.size(); ++j) if (r[j] == r[i]) { used += (n ? 18.0f : 0.0f) + w[j]; ++n; }
        CHECK(used <= 230.0f || n == 1);
    }
    r = WrapRows({500}, 18, 100);
    CHECK(RowCount(r) == 1);                               // too wide alone: its own row
    CHECK(WrapRows({}, 18, 100).empty() && RowCount({}) == 0);
}

// UI round 22: the one-column fallback, a tile's name always in view, two-line names, the folder buttons row.
static float fakeW(const std::string& t) {   // 10 px a character ("..." U+2026 is one character)
    float n = 0; for (unsigned char c : t) if ((c & 0xC0) != 0x80) n += 1; return n * 10.0f;
}
static void layout_round22() {
    // two columns need the tree's least width, the divider and the files' least width side by side
    CHECK(!TooNarrowForTwoColumns(347.0f, 1.0f) && TooNarrowForTwoColumns(346.0f, 1.0f));   // 140 + 7 + 200 at 100%
    CHECK(TooNarrowForTwoColumns(230.0f, 1.5f));                                           // the Tall layout at 150%
    CHECK(!TooNarrowForTwoColumns(521.0f, 1.5f) && TooNarrowForTwoColumns(520.0f, 1.5f));  // 210 + 11 + 300
    CHECK(!TooNarrowForTwoColumns(570.0f, 1.5f));                                          // the default dock in 1280 x 800 at 150%
    CHECK(!TooNarrowForTwoColumns(0.0f) && !TooNarrowForTwoColumns(-5.0f) && !TooNarrowForTwoColumns(std::nanf("")));
    for (float w = 1.0f; w < 1200.0f; w += 7.0f)   // exactly where ClampTreeWidth gives up and takes 40%
        for (float k : {1.0f, 1.25f, 1.5f, 2.0f})
            CHECK(TooNarrowForTwoColumns(w, k) == (std::fabs(ClampTreeWidth(w, 200.0f, k) - w * 0.4f) < 0.001f &&
                                                   ClampTreeWidth(w, 200.0f, k) < kMinTreeW * k));
    // the name stays in view: a 70 px grid at 150% (line 25, one-line reserve 60, name needs 37) gets a 33 px tile, not 40
    CHECK_NEAR(TileSide(96, 1.5f, 70, 60), 40, 0.01);               // (without the name rule: 40, name out of sight)
    CHECK_NEAR(TileSide(96, 1.5f, 70, 60, 37), 33, 0.01);
    CHECK(TileSide(96, 1.5f, 70, 60, 37) + 37 <= 70.0f + 0.01f);
    CHECK_NEAR(TileSide(96, 1.5f, 40, 60, 37), 24, 0.01);           // never under 16 px times the scale
    CHECK_NEAR(TileSide(64, 1.0f, 500, 47, 29), 64, 0.01);          // room: unchanged
    CHECK_NEAR(TileSide(128, 1.0f, 100, 47, 29), 53, 0.01);         // the name showed: unchanged
    CHECK_NEAR(TileSide(64, 1.5f, std::nanf(""), 60, 37), 96, 0.01);
    for (float h = 10.0f; h < 400.0f; h += 3.0f)                    // whenever the smallest tile and its name fit, both show
        if (h >= 24.0f + 37.0f) CHECK(TileSide(96, 1.5f, h, 60, 37) + 37.0f <= h + 0.01f);
    // the plan: column width, lines
    TilePlan tp = PlanTile(96, 1.5f, 70, 25, 60, 37);
    CHECK_NEAR(tp.side, 33, 0.01); CHECK_NEAR(tp.colW, 84, 0.01); CHECK(tp.lines == 1);
    tp = PlanTile(64, 1.0f, 120, 17, 47, 29);                       // 64 + 47 + 17 = 128 > 120: one line
    CHECK(tp.lines == 1); CHECK_NEAR(tp.side, 64, 0.01); CHECK_NEAR(tp.colW, 64, 0.01);
    tp = PlanTile(64, 1.0f, 128, 17, 47, 29);                       // tall enough: two lines, a full tile
    CHECK(tp.lines == 2); CHECK_NEAR(tp.side, 64, 0.01);
    tp = PlanTile(96, 1.5f, 600, 25, 60, 37);
    CHECK(tp.lines == 2); CHECK_NEAR(tp.side, 144, 0.01); CHECK_NEAR(tp.colW, 144, 0.01);
    tp = PlanTile(96, 1.5f, std::nanf(""), 25, 60, 37);
    CHECK(tp.lines == 1); CHECK_NEAR(tp.side, 144, 0.01);
    CHECK(PlanTile(96, 1.5f, 600, std::nanf(""), 60, 37).lines == 1);
    // tile names
    CHECK((TileNameLines("Audio", 100, 2, fakeW) == std::vector<std::string>{"Audio"}));
    CHECK((TileNameLines("Audio", 40, 1, fakeW) == std::vector<std::string>{"Aud\xE2\x80\xA6"}));
    CHECK((TileNameLines("Audio", 5, 1, fakeW) == std::vector<std::string>{"A\xE2\x80\xA6"}));   // always a cut name, never nothing
    CHECK(TileNameLines("", 100, 2, fakeW).empty());
    std::vector<std::string> l = TileNameLines("a_really_long_texture_name.png", 100, 2, fakeW);
    CHECK(l.size() == 2 && l[0] == "a_really_" && l[1] == "long_text\xE2\x80\xA6");
    l = TileNameLines("Empty Folder", 100, 2, fakeW);
    CHECK((l == std::vector<std::string>{"Empty", "Folder"}));
    l = TileNameLines("Materials", 50, 2, fakeW);                   // no break point: between letters
    CHECK((l == std::vector<std::string>{"Mater", "ials"}));
    l = TileNameLines("Materials", 50, 1, fakeW);
    CHECK((l == std::vector<std::string>{"Mate\xE2\x80\xA6"}));
    l = TileNameLines("ab_cdefghij", 60, 2, fakeW);                 // the "_" is in the first half: not used
    CHECK((l == std::vector<std::string>{"ab_cde", "fghij"}));
    l = TileNameLines("\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9", 20, 2, fakeW);   // never inside a UTF-8 character
    CHECK((l == std::vector<std::string>{"\xC3\xA9\xC3\xA9", "\xC3\xA9\xC3\xA9"}));
    for (int lines = 1; lines <= 3; ++lines)
        for (float w = 10.0f; w < 200.0f; w += 10.0f) {
            const auto got = TileNameLines("the_quick brown-fox.jumps", w, lines, fakeW);
            CHECK(!got.empty() && (int)got.size() <= lines);
            for (const std::string& g : got) CHECK(!g.empty() && (fakeW(g) <= w || g.size() <= 4));
        }
    CHECK(ElideName("", 50, fakeW).empty() && ElideName("Assets", 30, fakeW) == "As\xE2\x80\xA6" && ElideName("Assets", 60, fakeW) == "Assets");
    // the list's Type / Size / Date columns leave a narrow list (Date first)
    const float cw100[3] = {110, 70, 110}, cw150[3] = {165, 105, 165};
    CHECK(ListColumnsShown(900, 120, cw100) == 3);
    CHECK(ListColumnsShown(120 + 174, 120, cw100) == 3 && ListColumnsShown(120 + 173, 120, cw100) == 2);   // 0.6 * 290 = 174
    CHECK(ListColumnsShown(215, 180, cw150) == 0);                  // the one-column list in the Tall layout at 150%
    CHECK(ListColumnsShown(180 + 100, 180, cw150) == 1 && ListColumnsShown(180 + 98, 180, cw150) == 0);   // (0.6 * 165 = 99)
    CHECK(ListColumnsShown(180 + 163, 180, cw150) == 2);
    CHECK(ListColumnsShown(std::nanf(""), 120, cw100) == 3);
    for (float w = 0.0f; w < 1000.0f; w += 9.0f) {                  // more room never shows fewer columns
        CHECK(ListColumnsShown(w, 120, cw100) <= ListColumnsShown(w + 9.0f, 120, cw100));
    }
    // the folder buttons row: arrows 40, gaps 2 / 12, Assets 90 (its least 50)
    NavRowPlan np = PlanNavRow(1000, 40, 2, 12, 90, 50, 0);
    CHECK(np.backForward && np.rootShown == 90);
    np = PlanNavRow(230, 40, 2, 12, 90, 50, 0);                     // the Tall layout at 150%: 268 px wanted
    CHECK(!np.backForward && np.rootShown == 90);                   // 184 px without Back / Forward
    np = PlanNavRow(230, 40, 2, 12, 90, 50, 80);                    // inside a folder: Assets gives up room
    CHECK(!np.backForward && np.rootShown == 56);
    np = PlanNavRow(230, 40, 2, 12, 90, 50, 200);
    CHECK(!np.backForward && np.rootShown == 50);                   // ... down to its least
    np = PlanNavRow(268, 40, 2, 12, 90, 50, 0);
    CHECK(np.backForward);                                          // exactly fits
    for (float w = 100.0f; w < 600.0f; w += 5.0f) {                 // what is planned fits when anything can
        const NavRowPlan p = PlanNavRow(w, 40, 2, 12, 90, 50, 60);
        const float used = (p.backForward ? 84.0f : 0.0f) + 94.0f + p.rootShown + 60.0f;
        CHECK(used <= w + 0.01f || p.rootShown == 50.0f);
        CHECK(p.rootShown >= 50.0f && p.rootShown <= 90.0f);
    }
}

int main() {
    layout_columns_value(); layout_divider_clamp(); layout_split_widths(); layout_divider_drag();
    layout_indent_and_arrow(); layout_flatten_closed(); layout_flatten_open_in_place(); layout_flatten_guards();
    layout_keys_up_down(); layout_keys_right_left(); layout_keys_enter(); layout_rows_find_and_parent();
    layout_saved_with_editor_layout(); layout_details_strip_height(); layout_toolbar_row(); layout_breadcrumb_fit(); layout_scaled_sizes(); layout_round22();
    TEST_MAIN_RESULT();
}
