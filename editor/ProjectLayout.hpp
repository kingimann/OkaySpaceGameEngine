#pragma once
// The Project panel's two layouts as plain decisions (no ImGui, no files):
//   Two columns   a folder tree on the left, the folder's contents on the right, a draggable divider between them
//   One column    a single list where folders open in place and show their contents beneath them; no right pane
// This file answers: how wide each side is and how far the divider may move (ClampTreeWidth, SplitWidths,
// DragTreeWidth), which rows an open-in-place list shows (FlattenOpen), where the arrow of a row is (RowIndent,
// OnDisclosureArrow) and where a key moves the selection (MoveSelection). The panel in main.cpp only measures,
// asks these functions and draws the answer. The choice itself (one or two columns) is saved with the editor layout
// settings (okay::edlayout::ViewPrefs::projectColumns in EditorLayoutMath.hpp); an old file without it means two.
// Written from the panel's own behaviour and the usual rules for tree lists; no outside code. No <mutex> / <thread>.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <set>
#include <string>
#include <vector>

namespace oked::projectlayout {

enum class Columns { One = 1, Two = 2 };

/// 1 means one column; anything else (0, junk, a missing key) means the default, two columns.
inline Columns ColumnsFromInt(int v) { return v == 1 ? Columns::One : Columns::Two; }
inline int ColumnsToInt(Columns c) { return c == Columns::One ? 1 : 2; }
inline Columns Other(Columns c) { return c == Columns::One ? Columns::Two : Columns::One; }
inline const char* ColumnsLabel(Columns c) { return c == Columns::One ? "One column" : "Two columns"; }

// ---- Widths (pixels at the panel's own scale) ------------------------------------------------------

inline constexpr float kMinTreeW = 140.0f;      ///< the folder tree is never narrower than this
inline constexpr float kMaxTreeW = 480.0f;      ///< ... nor wider
inline constexpr float kMinContentW = 200.0f;   ///< the contents side keeps at least this much
inline constexpr float kSplitterW = 7.0f;       ///< the grab strip between the two sides
inline constexpr float kDefaultTreeW = 200.0f;

/// A UI scale that can be used (0.25 or more and a real number), else 1.
inline float UsableScale(float scale) { return std::isfinite(scale) && scale >= 0.25f && scale <= 8.0f ? scale : 1.0f; }

/// The folder tree's width for a wanted width: kMinTreeW..kMaxTreeW, and the contents side keeps kMinContentW.
/// A panel too narrow for both minimums gives the tree 40% of it (never negative, never the whole panel).
/// UI round 21: the limits are for 100% and grow with the UI `scale` (at 150% the tree keeps 210 px and the contents 300 px, so the
/// bigger text still fits); the grab strip too. At 100% nothing changes.
inline float ClampTreeWidth(float total, float want, float scale = 1.0f) {
    if (!(total > 0.0f)) return 0.0f;
    const float k = UsableScale(scale);
    const float minTree = kMinTreeW * k, maxTree = kMaxTreeW * k;
    const float hi = std::min(maxTree, total - kMinContentW * k - std::round(kSplitterW * k));
    if (hi < minTree) return total * 0.4f;
    return std::clamp(want, minTree, hi);
}

struct Split { float tree = 0, splitter = 0, content = 0; };

/// How the panel's width is shared. One column: everything is content.
inline Split SplitWidths(Columns c, float total, float wantTree, float scale = 1.0f) {
    Split s;
    if (c == Columns::One) { s.content = std::max(0.0f, total); return s; }
    s.tree = ClampTreeWidth(total, wantTree, scale);
    s.splitter = total > s.tree ? std::min(std::round(kSplitterW * UsableScale(scale)), total - s.tree) : 0.0f;
    s.content = std::max(0.0f, total - s.tree - s.splitter);
    return s;
}

/// The tree width while the divider is dragged by `dx` pixels.
inline float DragTreeWidth(float total, float current, float dx, float scale = 1.0f) { return ClampTreeWidth(total, current + dx, scale); }

/// UI round 22: is a panel `total` pixels wide too narrow for the two columns? That is when the tree's least width, the divider and
/// the contents' least width (all times the UI `scale`) do not fit side by side; ClampTreeWidth then gives the tree 40% of the panel
/// (about 90 px in the Tall layout at 150%, where a side row showed only "... 8"). The panel then shows the one-column list instead
/// (folders open in place, the files get the whole width) until it is wide enough again; the saved choice is not changed.
/// A bad width (not a number, 0 or less) is not "too narrow": nothing to decide on.
inline bool TooNarrowForTwoColumns(float total, float scale = 1.0f) {
    if (!(total > 0.0f) || !std::isfinite(total)) return false;
    const float k = UsableScale(scale);
    return total < kMinTreeW * k + std::round(kSplitterW * k) + kMinContentW * k;
}

// ---- Tiles and the toolbar (UI round 21) -------------------------------------------------------------

/// The side of a grid tile in pixels. `saved` is the size the slider keeps (48..128 px, as at 100%), shown `scale` times bigger so the
/// name under a tile has the same room for its bigger text at 150%. In a short panel (`gridH` tall, `labelH` for the name line) the
/// tile shrinks so one whole row with its name fits, but never under 40 px (or the size itself when that is smaller): a short dock
/// at 150% keeps one row of tiles with their names rather than tiles cut off. At 100% this is the rule the panel had.
/// UI round 22: `nameNeedH` (when above 0) is the height the name needs under the tile (the gap and its line or lines). A grid too short
/// for a 40 px tile and its name (the default dock at 150% in a 1280 x 800 window, about 70 px) used to keep the 40 px and push the
/// name out of sight; now the tile gets smaller, down to kSmallestTile times the scale, so the name stays in view. Where the name
/// already showed, nothing changes.
inline constexpr float kSmallestTile = 16.0f;   ///< (at 100%) a tile is never smaller, even to keep its name in view
inline float TileSide(float saved, float scale, float gridH, float labelH, float nameNeedH = 0.0f) {
    const float k = UsableScale(scale);
    const float want = (saved > 0.0f && saved < 4096.0f ? saved : 64.0f) * k;
    const float lo = std::min(40.0f, want);
    const float room = gridH - labelH;
    float side = std::clamp(std::isfinite(room) ? room : want, lo, want);   // (a bad height: the full size)
    if (nameNeedH > 0.0f && std::isfinite(gridH) && side > gridH - nameNeedH)
        side = std::max(gridH - nameNeedH, std::min(kSmallestTile * k, want));
    return side;
}

/// UI round 22: how a grid tile is laid out. `side` is the tile's square, `colW` the column it and its name take (never narrower
/// than kTileNameMinW times the scale, so a small tile in a short dock still shows a few letters of its name, not just "..."), and
/// `lines` how many lines its name may use: 2 when the grid is tall enough for a full-size tile with two name lines (`lineH` each,
/// on top of the one-line `labelH`), else 1. Every tile of the grid uses the same plan, so the tiles stay the same height.
inline constexpr float kTileNameMinW = 56.0f;   ///< (at 100%) the least width of a tile's name
struct TilePlan { float side = 0.0f, colW = 0.0f; int lines = 1; };
inline TilePlan PlanTile(float saved, float scale, float gridH, float lineH, float labelH, float nameNeedH) {
    const float k = UsableScale(scale);
    const float want = (saved > 0.0f && saved < 4096.0f ? saved : 64.0f) * k;
    const float lh = std::isfinite(lineH) && lineH > 0.0f ? lineH : 0.0f;
    TilePlan p;
    p.lines = (lh > 0.0f && std::isfinite(gridH) && gridH >= want + labelH + lh) ? 2 : 1;
    const float extra = lh * (float)(p.lines - 1);
    p.side = TileSide(saved, scale, gridH, labelH + extra, nameNeedH > 0.0f ? nameNeedH + extra : 0.0f);
    p.colW = std::max(p.side, kTileNameMinW * k);
    return p;
}

/// UI round 22: a tile's name in at most `maxLines` lines no wider than `maxW` (`measure(text)` gives a width). A line breaks after a
/// space, "_", "-" or "." when one is on it, else between letters (never inside a UTF-8 character); only the last line is cut, with
/// "..." (U+2026). A break point in the line's first half is not used (it would waste the line). A name that fits is one line, unchanged. When not even one letter and "..." fit, the first letter and "..." are
/// given anyway (a tile always shows at least a cut name). An empty name gives no lines.
template <class Measure>
inline std::vector<std::string> TileNameLines(const std::string& name, float maxW, int maxLines, Measure measure) {
    static const std::string kEll = "\xE2\x80\xA6";
    std::vector<std::string> out;
    if (name.empty()) return out;
    maxLines = std::max(1, maxLines);
    auto next = [&](const std::string& s, std::size_t i) {   // the index after the UTF-8 character at i
        ++i;
        while (i < s.size() && ((unsigned char)s[i] & 0xC0) == 0x80) ++i;
        return i;
    };
    auto elide = [&](const std::string& s) {
        if (measure(s) <= maxW) return s;
        std::size_t keep = 0;   // the longest start (whole characters) that fits with the "..."
        for (std::size_t i = next(s, 0); i <= s.size(); i = next(s, i)) {
            if (measure(s.substr(0, i) + kEll) > maxW) break;
            keep = i;
            if (i == s.size()) break;
        }
        if (keep == 0) keep = next(s, 0);   // at least the first letter
        return s.substr(0, keep) + kEll;
    };
    std::string rest = name;
    while ((int)out.size() + 1 < maxLines && measure(rest) > maxW) {
        std::size_t fit = 0;   // the longest start (whole characters) that fits on a line
        for (std::size_t i = next(rest, 0); i <= rest.size(); i = next(rest, i)) {
            if (measure(rest.substr(0, i)) > maxW) break;
            fit = i;
            if (i == rest.size()) break;
        }
        if (fit == 0) fit = next(rest, 0);   // a line holds at least one letter
        std::size_t cut = fit;
        for (std::size_t j = fit; j > fit / 2 && j > 0; --j) {   // prefer to break after a space, _, - or . (in the line's second half)
            const char c = rest[j - 1];
            if (c == ' ' || c == '_' || c == '-' || c == '.') { cut = j; break; }
        }
        std::string line = rest.substr(0, cut);
        while (!line.empty() && line.back() == ' ') line.pop_back();
        out.push_back(line.empty() ? rest.substr(0, fit) : line);
        rest = rest.substr(line.empty() ? fit : cut);
        std::size_t sp = 0;
        while (sp < rest.size() && rest[sp] == ' ') ++sp;
        rest = rest.substr(sp);
        if (rest.empty()) return out;
    }
    out.push_back(elide(rest));
    return out;
}

/// One line of TileNameLines: `text` cut with "..." to `maxW`, at least its first letter and "..." (empty text stays empty).
template <class Measure>
inline std::string ElideName(const std::string& text, float maxW, Measure measure) {
    const std::vector<std::string> l = TileNameLines(text, maxW, 1, measure);
    return l.empty() ? std::string() : l.front();
}

/// UI round 22: the folder buttons row [<] [>] [^] [Assets] [v] (then "/ folder / folder" when inside one) in a row `rowW` wide.
/// `arrowW` is an arrow button's width, `smallGap` the 2 px between the buttons, `gap` the space after [^], `rootW` the Assets
/// button's full width, `rootMinW` its least width (its first letter and "..."), `tailW` what the folders after it want.
/// It keeps everything when it fits; else Back and Forward leave the row (they are in the [v] list then); else the Assets button
/// is shortened (down to `rootMinW`) so the folders after it keep their room. `rootShown` is the Assets button's width to draw.
struct NavRowPlan { bool backForward = true; float rootShown = 0.0f; };
inline NavRowPlan PlanNavRow(float rowW, float arrowW, float smallGap, float gap, float rootW, float rootMinW, float tailW) {
    NavRowPlan p;
    p.rootShown = rootW;
    const float tail = std::max(0.0f, tailW);
    const float core = arrowW + gap + smallGap + arrowW;   // [^] ... [v]
    if (!(rowW > 0.0f) || 2.0f * (arrowW + smallGap) + core + rootW + tail <= rowW) return p;
    p.backForward = false;
    if (core + rootW + tail <= rowW) return p;
    p.rootShown = std::clamp(rowW - core - tail, std::min(rootMinW, rootW), rootW);
    return p;
}

/// Lay a toolbar's items (their `widths`) into rows `rowW` wide, `gap` apart: each item stays on the row of the one before while it
/// fits, else starts the next row; an item wider than a row gets a row of its own. Returns each item's row (0, 1, ...).
inline std::vector<int> WrapRows(const std::vector<float>& widths, float gap, float rowW) {
    std::vector<int> row(widths.size(), 0);
    int r = 0; float used = 0.0f; bool any = false;
    for (std::size_t i = 0; i < widths.size(); ++i) {
        const float w = std::max(0.0f, widths[i]);
        if (any && used + gap + w > rowW) { ++r; used = 0.0f; any = false; }
        used += (any ? gap : 0.0f) + w;
        any = true;
        row[i] = r;
    }
    return row;
}
inline int RowCount(const std::vector<int>& rows) { return rows.empty() ? 0 : rows.back() + 1; }

/// UI round 22: how many of the list view's Type, Size and Date columns (in that order; Date goes first, then Size, then Type) a list
/// `listW` wide shows beside a name column of at least `nameMinW`. `want` holds the three columns' widths; a column may give up to
/// 40% of its width (`leastShare` 0.6) before it is dropped. In a narrow list (the one-column list in the Tall layout at 150%) the
/// columns were squeezed to about 30 px each and "Texture", "12 KB" and "3d" ran into each other; now they leave, and the name gets
/// their room. A bad width shows all three (as before).
inline int ListColumnsShown(float listW, float nameMinW, const float (&want)[3], float leastShare = 0.6f) {
    if (!std::isfinite(listW)) return 3;
    const float room = listW - std::max(0.0f, nameMinW);
    float used = 0.0f;
    int n = 0;
    for (int i = 0; i < 3; ++i) {
        used += std::max(0.0f, std::isfinite(want[i]) ? want[i] : 0.0f) * leastShare;
        if (used > room) break;
        n = i + 1;
    }
    return n;
}

// ---- Heights and the top row ---------------------------------------------------------------------------

inline constexpr float kMinListH = 110.0f;   ///< the file list above the details strip keeps at least this much

/// How tall the details strip under the file list is. `avail` is the height the list and the strip share, `want` the strip's full
/// height (about 168 px with a selection), `minStrip` the smallest strip worth drawing (one line). The list keeps kMinListH, or 60% of
/// a very short panel, and the strip gets what is left, never more than `want`; the strip scrolls when its lines do not fit. (A fixed
/// 168 px strip in the default bottom dock, about 220 px tall, left the files two rows high and cut the strip off.)
inline float DetailsStripHeight(float avail, float want, float minStrip) {
    if (!(avail > 0.0f)) return 0.0f;
    const float keepList = std::min(kMinListH, avail * 0.6f);
    float h = std::min(want, avail - keepList);
    h = std::max(h, std::min(minStrip, avail * 0.4f));
    // UI round 22: a strip too short for its one line (a panel under about 2.5 lines high: the default dock at 150% in a 1280 x 800
    // window) is not drawn; it showed half a line and took the room the tiles' names needed. The selection's details stay on hover.
    if (h < minStrip) return 0.0f;
    return std::clamp(h, 0.0f, avail);
}

/// Does the toolbar (`toolbarW` wide) fit on the row after what is already there? `usedRight` is where the row's last item ends and
/// `rowRight` where the row ends (from the same left edge), `gap` the space wanted between them. When it does not fit, the toolbar
/// goes on a row of its own instead of running past the panel's right edge.
inline bool ToolbarFitsOnRow(float usedRight, float rowRight, float toolbarW, float gap) {
    return usedRight + gap + toolbarW <= rowRight;
}

/// The breadcrumb's folder parts (A / B / C under Assets) that fit in `avail` pixels: the index of the first part shown (0: all of
/// them). The last part (the folder you are in) is always shown; older parts are dropped from the left and the panel draws a "..."
/// button (`ellipsisW` wide) in their place. `widths[i]` is part i's width including its separator.
inline int BreadcrumbFirstShown(const std::vector<float>& widths, float avail, float ellipsisW) {
    const int n = (int)widths.size();
    if (n <= 1) return 0;   // one part is always shown (clipped if it must be)
    float total = 0.0f;
    for (float w : widths) total += w;
    if (total <= avail) return 0;
    float used = ellipsisW;
    int first = n - 1;
    used += widths[(std::size_t)(n - 1)];
    for (int i = n - 2; i >= 0; --i) {
        if (used + widths[(std::size_t)i] > avail) break;
        used += widths[(std::size_t)i];
        first = i;
    }
    return std::max(first, 1);   // something was dropped, so at least part 0 is behind the "..."
}

// ---- Rows of the one-column list ---------------------------------------------------------------------

inline constexpr float kIndentStep = 18.0f;   ///< how far each folder level moves right
inline constexpr float kArrowW = 16.0f;       ///< the open / close arrow's slot at the start of a row

/// UI round 21: `scale` is the UI scale (the steps are for 100%), so the arrows and the indent grow with the text.
inline float RowIndent(int depth, float scale = 1.0f) { return depth <= 0 ? 0.0f : depth * kIndentStep * UsableScale(scale); }
inline float ArrowSlot(float scale = 1.0f) { return kArrowW * UsableScale(scale); }

/// Is a click at `mouseX` on the arrow of a row that starts at `rowX0` and sits `depth` levels deep?
inline bool OnDisclosureArrow(int depth, float rowX0, float mouseX, float scale = 1.0f) {
    const float a = rowX0 + RowIndent(depth, scale);
    return mouseX >= a && mouseX < a + ArrowSlot(scale);
}

/// What a folder holds, as the caller found it (a file or a folder, with an id such as its path).
struct Item { std::string id; bool isFolder = false; };

/// One visible row.
struct Row {
    std::string id;
    int depth = 0;
    bool isFolder = false;
    bool open = false;   ///< a folder whose contents are shown beneath it
};

/// The rows to show: the contents of `rootId`, and under every folder in `expanded` its own contents, in order.
/// `childrenOf(id)` returns the items of a folder. A folder inside a closed folder is never asked for.
/// `maxDepth` stops a loop in the data (a folder that contains itself).
template <class ChildrenOf>
inline std::vector<Row> FlattenOpen(const std::string& rootId, const std::set<std::string>& expanded,
                                    ChildrenOf childrenOf, int maxDepth = 16) {
    std::vector<Row> out;
    struct Walk {
        const std::set<std::string>& ex; ChildrenOf& kids; std::vector<Row>& out; int maxDepth;
        void go(const std::string& id, int depth) {
            for (const Item& it : kids(id)) {
                Row r; r.id = it.id; r.depth = depth; r.isFolder = it.isFolder;
                r.open = it.isFolder && ex.count(it.id) != 0 && depth < maxDepth;
                out.push_back(r);
                if (r.open) go(it.id, depth + 1);
            }
        }
    };
    Walk w{expanded, childrenOf, out, maxDepth};
    w.go(rootId, 0);
    return out;
}

inline int IndexOfId(const std::vector<Row>& rows, const std::string& id) {
    for (std::size_t i = 0; i < rows.size(); ++i) if (rows[i].id == id) return (int)i;
    return -1;
}

/// The row of the folder that holds row `i` (the nearest row above with a smaller depth), or -1 at the top level.
inline int ParentRow(const std::vector<Row>& rows, int i) {
    if (i <= 0 || i >= (int)rows.size()) return -1;
    for (int j = i - 1; j >= 0; --j) if (rows[j].depth < rows[i].depth) return j;
    return -1;
}

/// Does the row have rows beneath it that belong to it?
inline bool HasChildrenShown(const std::vector<Row>& rows, int i) {
    return i >= 0 && i + 1 < (int)rows.size() && rows[i + 1].depth > rows[i].depth;
}

// ---- Keyboard ---------------------------------------------------------------------------------------- // lint-allow: secret

enum class Key { Up, Down, Left, Right, Home, End, Enter };

/// What a key press asks for. `select` is the row to select next (-1 = none). `expand` / `collapse` name a row whose folder
/// should open / close in place, `open` names a row to open (Enter). Each is -1 when not asked.
struct Move { int select = -1; int expand = -1; int collapse = -1; int open = -1; };

inline Move MoveSelection(const std::vector<Row>& rows, int cur, Key key) {
    Move m;
    const int n = (int)rows.size();
    if (n == 0) return m;
    m.select = (cur >= 0 && cur < n) ? cur : -1;
    const bool have = m.select >= 0;
    switch (key) {
        case Key::Down: m.select = have ? std::min(cur + 1, n - 1) : 0; break;
        case Key::Up:   m.select = have ? std::max(cur - 1, 0) : 0; break;
        case Key::Home: m.select = 0; break;
        case Key::End:  m.select = n - 1; break;
        case Key::Enter: if (have) m.open = cur; break;
        case Key::Right:
            if (!have) { m.select = 0; break; }
            if (rows[cur].isFolder) {
                if (!rows[cur].open) m.expand = cur;
                else if (HasChildrenShown(rows, cur)) m.select = cur + 1;
            }
            break;
        case Key::Left:
            if (!have) { m.select = 0; break; }
            if (rows[cur].isFolder && rows[cur].open) m.collapse = cur;
            else { const int p = ParentRow(rows, cur); if (p >= 0) m.select = p; }
            break;
    }
    return m;
}

}  // namespace oked::projectlayout
