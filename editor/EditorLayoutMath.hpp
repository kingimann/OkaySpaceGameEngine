#pragma once
// Editor layout and placement maths with no UI library in sight, so it is unit tested
// (tests/test_editor_layout.cpp). The drawing code in main.cpp only measures text, asks
// these functions where things go, and draws the answer.
//   - Overlay anchoring: the Scene view's camera readout sits in a corner and steps clear
//     of the top-left stats line (PlaceOverlay); the stats line keeps off the scene's own UI text (PlaceStatsLine)
//   - Label placement: the selected object's name, camera / light names and gizmo hints
//     are placed so they do not sit on each other, and fade when the view is crowded; the
//     selected object's name sits just above the object, clear of the gizmo's handles
//   - The editor's spacing (one 4 px scale, UI round 5) and the Inspector's: row heights, gaps, tab strips, and the
//     label / value columns at every width
//   - Toolbar planning: icons only or icons + text, and what moves into the "..." menu; a search box that takes its own row
//   - Maximize: Shift+Space keeps the layout to come back to
//   - The view preferences those features save in okay_settings.txt
// No <mutex> / <thread> here and no names that clash with the Windows headers.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace okay::edlayout {

struct Pt { float x = 0, y = 0; };
struct Rc {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    float W() const { return x1 - x0; }
    float H() const { return y1 - y0; }
    float Area() const { return std::max(0.0f, W()) * std::max(0.0f, H()); }
};
inline Rc MakeRc(float x, float y, float w, float h) { return Rc{x, y, x + w, y + h}; }
inline bool Overlaps(const Rc& a, const Rc& b) { return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1; }
inline float OverlapArea(const Rc& a, const Rc& b) {
    const float w = std::min(a.x1, b.x1) - std::max(a.x0, b.x0);
    const float h = std::min(a.y1, b.y1) - std::max(a.y0, b.y0);
    return (w > 0 && h > 0) ? w * h : 0.0f;
}
inline Rc Moved(Rc r, float dx, float dy) { r.x0 += dx; r.x1 += dx; r.y0 += dy; r.y1 += dy; return r; }
inline bool Inside(const Rc& outer, const Rc& r) { return r.x0 >= outer.x0 && r.y0 >= outer.y0 && r.x1 <= outer.x1 && r.y1 <= outer.y1; }
/// Shift `r` the smallest amount that puts it inside `outer` (if it is bigger, its top-left wins).
inline Rc ClampInto(Rc r, const Rc& outer) {
    if (r.x1 > outer.x1) r = Moved(r, outer.x1 - r.x1, 0);
    if (r.y1 > outer.y1) r = Moved(r, 0, outer.y1 - r.y1);
    if (r.x0 < outer.x0) r = Moved(r, outer.x0 - r.x0, 0);
    if (r.y0 < outer.y0) r = Moved(r, 0, outer.y0 - r.y0);
    return r;
}

// ---- Overlay anchoring ----------------------------------------------------------------------------

enum class Corner { TopLeft = 0, TopRight = 1, BottomLeft = 2, BottomRight = 3 };
inline constexpr int kCornerCount = 4;
inline const char* CornerName(int c) {
    static const char* k[kCornerCount] = {"Top left", "Top right", "Bottom left", "Bottom right"};
    return (c >= 0 && c < kCornerCount) ? k[c] : "";
}
inline int ClampCorner(int c) { return c < 0 ? 0 : (c >= kCornerCount ? kCornerCount - 1 : c); }

struct OverlayPlacement {
    Rc rect;               // where to draw it
    bool visible = true;   // false: the canvas is too small to show it without covering `avoid`
    bool moved = false;    // true: it had to step clear of something
};

/// Put a `size`-sized overlay in `corner` of `canvas`, `margin` in from the edges. Anything in `avoid`
/// (the stats line, the camera preview, ...) it would cover pushes it away from the top / bottom
/// edge it is anchored to, past that rectangle. If it no longer fits, `visible` is false.
inline OverlayPlacement PlaceOverlay(const Rc& canvas, Pt size, Corner corner, float margin,
                                     const std::vector<Rc>& avoid, float gap = 4.0f) {
    OverlayPlacement out;
    const bool right = corner == Corner::TopRight || corner == Corner::BottomRight;
    const bool bottom = corner == Corner::BottomLeft || corner == Corner::BottomRight;
    Rc r;
    r.x0 = right ? canvas.x1 - margin - size.x : canvas.x0 + margin;
    r.x1 = r.x0 + size.x;
    r.y0 = bottom ? canvas.y1 - margin - size.y : canvas.y0 + margin;
    r.y1 = r.y0 + size.y;
    // Several rectangles can chain (a stats line, then the preview below it): repeat until clear.
    for (int pass = 0; pass < (int)avoid.size() + 1; ++pass) {
        bool hit = false;
        for (const Rc& a : avoid) {
            if (!Overlaps(r, a)) continue;
            hit = true; out.moved = true;
            r = bottom ? Moved(r, 0, (a.y0 - gap) - r.y1) : Moved(r, 0, (a.y1 + gap) - r.y0);
        }
        if (!hit) break;
    }
    out.visible = size.x <= canvas.W() && size.y <= canvas.H() && Inside(canvas, r);
    for (const Rc& a : avoid) if (Overlaps(r, a)) out.visible = false;
    out.rect = r;
    return out;
}

/// Where the Scene view's stats line ("3D | 5 objects | 25 FPS") goes. It sits at the top left (`x`, `topY` in from
/// the canvas edges) unless that covers something the scene itself draws there (`content`: the screen-space UI text
/// and panels, such as an example's instruction text, which it used to be drawn straight over). Then it moves to the
/// bottom left (`bottomGap` in from the bottom), if that covers less. When both cover the same amount (a full-screen
/// panel, or nothing at all) it stays at the top.
inline Rc PlaceStatsLine(const Rc& canvas, Pt size, float x, float topY, float bottomGap, const std::vector<Rc>& content) {
    const Rc top = MakeRc(canvas.x0 + x, canvas.y0 + topY, size.x, size.y);
    const Rc low = MakeRc(canvas.x0 + x, canvas.y1 - bottomGap - size.y, size.x, size.y);
    float aTop = 0.0f, aLow = 0.0f;
    for (const Rc& c : content) { aTop += OverlapArea(top, c); aLow += OverlapArea(low, c); }
    if (aTop <= 0.0f || low.y0 < top.y1) return top;   // clear, or the view is too short for a second spot
    return aLow < aTop ? low : top;
}

/// How far the Game view's top-left readout block (the "560 x 454 px" line and the line under it: "Edit mode - press Play
/// to run", or the PLAYING pill and the FPS label) moves down: 0 at the top left, or down to the bottom left when the
/// game's own UI (`content`: its panels and text, such as an example's instruction panel) covers the top left more than
/// the bottom left. `inX` / `drop` are an emulated device's corner and notch insets; the bottom spot stays clear of the
/// centred cursor hint (one text line plus its padding) and of the device's inset. Same rule as PlaceStatsLine.
inline float GameViewLabelShift(const Rc& canvas, Pt block, float inX, float drop, float lineH, const std::vector<Rc>& content) {
    const float bottomGap = 6.0f + lineH + 16.0f + drop;
    const Rc at = PlaceStatsLine(canvas, block, 3.0f + inX, 2.0f + drop, bottomGap, content);
    return at.y0 - (canvas.y0 + 2.0f + drop);
}

// ---- Label placement -----------------------------------------------------------------------------

/// A straight line on screen (a gizmo arm, or one piece of a gizmo ring). `a == b` is a single point.
struct Seg { Pt a, b; };

/// Does the line a-b touch `r` grown by `pad` on every side? The line is cut against the box's left, right, top and
/// bottom edges in turn (the part of it with t in [t0, t1] is inside all the edges seen so far); it touches the box
/// when some part is left over.
inline bool SegmentHitsRect(Pt a, Pt b, Rc r, float pad = 0.0f) {
    r.x0 -= pad; r.y0 -= pad; r.x1 += pad; r.y1 += pad;
    float t0 = 0.0f, t1 = 1.0f;
    // Keep the part of the line where p * t <= q.
    auto keep = [&](float p, float q) -> bool {
        if (p == 0.0f) return q >= 0.0f;              // parallel to this edge: all in or all out
        const float t = q / p;
        if (p < 0.0f) { if (t > t1) return false; t0 = std::max(t0, t); }
        else          { if (t < t0) return false; t1 = std::min(t1, t); }
        return true;
    };
    const float dx = b.x - a.x, dy = b.y - a.y;
    return keep(-dx, a.x - r.x0) && keep(dx, r.x1 - a.x) && keep(-dy, a.y - r.y0) && keep(dy, r.y1 - a.y) && t0 <= t1;
}

struct LabelReq {
    Pt anchor;                 // the screen point the label belongs to (object origin, gizmo centre)
    Pt size;                   // text size in px
    float keepOut = 0;         // radius round the anchor to stay out of (a gizmo's handles)
    int priority = 0;          // higher gets its pick of spots first (selected name > hint > camera names)
    // An object's name: `body` is the object's outline on screen. The name then goes just above the object (or on
    // it), not round the keep-out circle: that circle is as wide as the gizmo, so the name used to land a gizmo's
    // length away, on the next object over. `avoid` are the gizmo's handle lines it must not cover (grown by
    // `avoidPad`, the distance a click still grabs them); the keep-out circle is then only the last resort.
    bool hasBody = false;
    Rc body{};
    std::vector<Seg> avoid;
    float avoidPad = 0.0f;
};
struct LabelPlaced {
    Rc rect;                   // where the text box goes
    float alpha = 1.0f;        // 1 = normal; lower when it had to overlap something
    float scale = 1.0f;        // 1 = normal; smaller when the view is crowded
    bool visible = true;       // false: no spot was clear enough, drawing it would only be noise
    bool leader = false;       // true: it ended up far from the anchor, so draw a thin line back to it
};

/// Eight spots round the anchor, nearest first: right, left, above, below, then the diagonals. Each clears
/// the `keepOut` radius.
inline std::vector<Rc> LabelCandidates(const LabelReq& q, float scale, float pad) {
    const float w = q.size.x * scale + pad * 2, h = q.size.y * scale + pad * 2;
    const float d = q.keepOut + pad;
    const float ax = q.anchor.x, ay = q.anchor.y;
    std::vector<Rc> c;
    c.push_back(MakeRc(ax + d,        ay - h * 0.5f, w, h));   // right
    c.push_back(MakeRc(ax - d - w,    ay - h * 0.5f, w, h));   // left
    c.push_back(MakeRc(ax - w * 0.5f, ay - d - h,    w, h));   // above
    c.push_back(MakeRc(ax - w * 0.5f, ay + d,        w, h));   // below
    c.push_back(MakeRc(ax + d,        ay - d - h,    w, h));   // upper right
    c.push_back(MakeRc(ax - d - w,    ay - d - h,    w, h));   // upper left
    c.push_back(MakeRc(ax + d,        ay + d,        w, h));   // lower right
    c.push_back(MakeRc(ax - d - w,    ay + d,        w, h));   // lower left
    return c;
}

/// Spots for an object's name (`q.hasBody`), nearest the object first: just above it (centred, then either side of
/// the middle, where a gizmo's up arm usually is), on its top edge, below it, to its right and to its left; then higher
/// above it, up past the gizmo; last the eight spots round the keep-out circle.
inline std::vector<Rc> BodyLabelCandidates(const LabelReq& q, float scale, float pad) {
    const float w = q.size.x * scale + pad * 2, h = q.size.y * scale + pad * 2;
    const Rc& b = q.body;
    const float cx = (b.x0 + b.x1) * 0.5f, cy = (b.y0 + b.y1) * 0.5f;
    const float side = q.avoidPad + pad;              // clear of a line straight up through the middle
    const float above = b.y0 - pad - h, onTop = b.y0 + pad;
    std::vector<Rc> c;
    c.push_back(MakeRc(cx - w * 0.5f,   above, w, h));   // above, centred
    c.push_back(MakeRc(cx + side,       above, w, h));   // above, right of the middle
    c.push_back(MakeRc(cx - side - w,   above, w, h));   // above, left of the middle
    if (b.H() >= h + pad * 2) {                          // on the object's top edge, when it is tall enough
        c.push_back(MakeRc(cx - w * 0.5f, onTop, w, h));
        c.push_back(MakeRc(cx + side,     onTop, w, h));
        c.push_back(MakeRc(cx - side - w, onTop, w, h));
    }
    c.push_back(MakeRc(cx - w * 0.5f,   b.y1 + pad,    w, h));   // below
    c.push_back(MakeRc(b.x1 + pad,      cy - h * 0.5f, w, h));   // right
    c.push_back(MakeRc(b.x0 - pad - w,  cy - h * 0.5f, w, h));   // left
    // Still covered (a Rotate gizmo's rings round a small object): higher and higher above it, half a line at a time,
    // up past the outer ring (1.2 times the keep-out radius), so the name stays over its object rather than off to a side.
    const float highest = q.anchor.y - q.keepOut * 1.25f - pad - h;
    for (float y = above - h * 0.5f; y >= highest - h * 0.5f; y -= h * 0.5f) {
        c.push_back(MakeRc(cx - w * 0.5f, y, w, h));
        c.push_back(MakeRc(cx + side,     y, w, h));
        c.push_back(MakeRc(cx - side - w, y, w, h));
    }
    for (const Rc& r : LabelCandidates(q, scale, pad)) c.push_back(r);
    return c;
}

/// How far apart two boxes are (0 when they touch or overlap).
inline float RectGap(const Rc& a, const Rc& b) {
    const float dx = std::max(0.0f, std::max(a.x0 - b.x1, b.x0 - a.x1));
    const float dy = std::max(0.0f, std::max(a.y0 - b.y1, b.y0 - a.y1));
    return std::sqrt(dx * dx + dy * dy);
}

/// Place every label. Highest priority first; each takes the first candidate spot that is inside `canvas`, clear
/// of the earlier labels and of the `obstacles` (HUD boxes). When nothing is clear it shrinks to 85%, tries again,
/// and then settles for the least-overlapping spot at reduced alpha; if even that covers more than half of
/// itself it is hidden. The result is in the SAME ORDER as `reqs`.
inline std::vector<LabelPlaced> PlaceLabels(const std::vector<LabelReq>& reqs, const Rc& canvas,
                                            const std::vector<Rc>& obstacles, float pad = 2.0f) {
    std::vector<LabelPlaced> out(reqs.size());
    std::vector<std::size_t> order(reqs.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return reqs[a].priority > reqs[b].priority; });
    std::vector<Rc> taken = obstacles;
    for (std::size_t idx : order) {
        const LabelReq& q = reqs[idx];
        const Rc disc = MakeRc(q.anchor.x - q.keepOut, q.anchor.y - q.keepOut, q.keepOut * 2, q.keepOut * 2);
        LabelPlaced best; bool found = false; float bestOv = 1e30f;
        for (int pass = 0; pass < 2 && !found; ++pass) {
            const float scale = pass == 0 ? 1.0f : 0.85f;
            const std::vector<Rc> cand = q.hasBody ? BodyLabelCandidates(q, scale, pad) : LabelCandidates(q, scale, pad);
            for (std::size_t ci = 0; ci < cand.size(); ++ci) {
                Rc r = ClampInto(cand[ci], canvas);
                float ov = 0;
                for (const Rc& t : taken) ov += OverlapArea(r, t);
                if (q.hasBody) {
                    // An object's name only has to keep off the handle lines themselves (each one it covers counts
                    // as half the box covered).
                    for (const Seg& sg : q.avoid)
                        if (SegmentHitsRect(sg.a, sg.b, r, q.avoidPad)) ov += r.Area() * 0.5f;
                } else if (q.keepOut > 0) {
                    // A clamp that dragged the box back over its own anchor's keep-out disc is not clear either.
                    ov += OverlapArea(r, disc);
                }
                const bool clear = ov <= 0.0f;
                if (clear || ov < bestOv) {
                    bestOv = ov;
                    best.rect = r; best.scale = scale;
                    best.alpha = clear ? (pass == 1 ? 0.85f : 1.0f) : 0.55f;
                    best.visible = true;
                    const float cx = (r.x0 + r.x1) * 0.5f - q.anchor.x, cy = (r.y0 + r.y1) * 0.5f - q.anchor.y;
                    best.leader = q.hasBody ? RectGap(r, q.body) > std::max(q.size.y, 10.0f) * 2.0f
                                            : std::sqrt(cx * cx + cy * cy) > q.keepOut + std::max(q.size.x, q.size.y) * 1.2f;
                    if (clear) { found = true; break; }
                }
            }
        }
        if (!found) {
            const float a = best.rect.Area();
            if (a <= 0 || bestOv > a * 0.5f) best.visible = false;
        }
        out[idx] = best;
        if (best.visible) taken.push_back(best.rect);
    }
    return out;
}

/// How strongly names should show for `count` labels in `areaPx` pixels^2: 1 when the view has room, falling toward
/// 0.35 as the labels outnumber it (the "fade when crowded" rule). One label per 9000 px^2 or more is "roomy".
inline float CrowdFade(int count, float areaPx) {
    if (count <= 1 || areaPx <= 0) return 1.0f;
    const float perLabel = areaPx / (float)count;
    const float roomy = 9000.0f, tight = 2500.0f;
    if (perLabel >= roomy) return 1.0f;
    if (perLabel <= tight) return 0.35f;
    return 0.35f + 0.65f * (perLabel - tight) / (roomy - tight);
}

// ---- The editor's spacing (one roomy look; UI round 5) ------------------------------------------------------------------------
// Owner, 2026-12-06: "it's not cramped, it's spaced out and easy to use ... everything should blend in and be seamless", then "remove
// compact and comfortable": one look, no Density choice. Every gap is a step of one spacing scale, 4 px at 100% (4, 8, 12, 16 ...), times
// the UI scale, in whole pixels. Written by us from the general 4-pixel-grid rule (docs/ui/okayui_design.md); no numbers were taken from
// another editor. (Old settings files may still hold a "density" line: ViewPrefs reads it and ignores it.)

/// `steps` steps of the spacing scale (4 px each at 100%) at UI scale `scale`, in whole pixels; a bad scale counts as 1.
inline float SpaceStep(int steps, float scale) {
    if (steps <= 0) return 0.0f;
    if (!(scale > 0.0f) || !std::isfinite(scale)) scale = 1.0f;
    return std::max(1.0f, std::round(4.0f * (float)steps * scale));
}
/// The vertical padding that makes a row `rowSteps` steps tall around one line of text `textHeight` high, never under `minSteps` steps.
inline float RowPadY(int rowSteps, float scale, float textHeight, int minSteps = 1) {
    if (!(textHeight > 0.0f) || !std::isfinite(textHeight)) textHeight = 0.0f;
    return std::max(SpaceStep(minSteps, scale), std::ceil((SpaceStep(rowSteps, scale) - textHeight) * 0.5f));
}

/// The editor's spacing everywhere (the frame's padding, the gaps in every panel, the tab strips, the lists, the toolbars).
struct EditorSpacing {
    Pt framePadding;          // inside a field or button: rows are 32 px at 100%
    float rowHeight = 0;      // text + 2 x framePadding.y
    float themeSpacing = 0;   // OkayUI's spacing factor (its item gaps 9 x 8 times this, set at every window's start): 1.25 x the UI scale
    float windowPadding = 0;  // inside a panel, round its content: 16 px
    Pt tabPadding;            // a dock tab: the text's inset left and right (after the panel icon), and its vertical padding (the strip's height)
    float tabStripHeight = 0; // the tab strip: 40 px
    float tabGap = 0;         // between two tabs
    float tabInset = 0;       // before the first tab
    float tabTopGap = 0;      // strip above the tabs (the chosen tab runs from there into its panel)
    float tabIconInset = 0;   // the panel icon's left edge in a tab
    float tabIconGap = 0;     // between the icon and the title
    float tabRightPad = 0;    // after the title, before the close box
    float tabCloseWidth = 0;  // the close box (its cross is 7 px; the box is the click target)
    float listRowPadY = 0;    // a Hierarchy row's padding above and below its name: rows 30 px at 100%
    float listGap = 0;        // between list rows (they sit close, each one tall)
    float indent = 0;         // one level of a tree (16 px at 100%)
    float toolGap = 0;        // between two segments of a toolbar
    float toolInner = 0;      // between the buttons inside one segment
    float sectionGap = 0;     // between groups (a section header and what came before it)
    float popupRowHeight = 0; // a right-click menu's row (UI round 9, audit item 29): the text with one step above and below (26 px at 100%)
    float popupPadding = 0;   // round a right-click menu's or small popup's content (UI round 11, audit item 41): 6 px at 100%, 9 at 150%
};
inline EditorSpacing ComputeEditorSpacing(float scale, float textHeight) {
    if (!(scale > 0.0f) || !std::isfinite(scale)) scale = 1.0f;
    if (!(textHeight > 0.0f) || !std::isfinite(textHeight)) textHeight = 18.0f * scale;
    EditorSpacing e;
    e.framePadding = Pt{SpaceStep(3, scale), RowPadY(8, scale, textHeight)};
    e.rowHeight = textHeight + 2.0f * e.framePadding.y;
    e.themeSpacing = 1.25f * scale;
    e.windowPadding = std::max(SpaceStep(3, scale), std::round(12.0f + 4.0f * scale));   // 16 px at 100%, 18 at 150%: narrow panels keep their room
    e.tabStripHeight = SpaceStep(10, scale);
    e.tabPadding = Pt{SpaceStep(4, scale), RowPadY(10, scale, textHeight)};
    e.tabGap = SpaceStep(1, scale);
    e.tabInset = SpaceStep(2, scale);
    e.tabTopGap = SpaceStep(2, scale);
    e.tabIconInset = SpaceStep(3, scale);
    e.tabIconGap = SpaceStep(2, scale);
    e.tabRightPad = SpaceStep(2, scale);
    e.tabCloseWidth = SpaceStep(6, scale);
    e.listRowPadY = RowPadY(8, scale, textHeight, 1);
    e.listGap = std::round(2.0f * scale);
    e.indent = SpaceStep(4, scale);
    e.toolGap = SpaceStep(3, scale);
    e.toolInner = SpaceStep(1, scale);
    e.sectionGap = SpaceStep(4, scale);
    // Right-click menus (and every plain popup's MenuItem rows): roomier than one text line and the item spacing (18 px at 100%, 27 at
    // 150%), shorter than the menu bar's lists (a frame, 32 px) because these menus are long: the Hierarchy's has 25 rows, and at this
    // height it still fits a 800 px window at 100% and a 1080 px one at 150% (taller ones scroll, okay/UI/OkayUIPopupFit.hpp).
    e.popupRowHeight = std::round(textHeight + 2.0f * SpaceStep(1, scale));
    // Their padding (OkayUI's 6 px at every scale before): 6 px times the scale, so the text keeps the same room from the box's edges
    // as the menu bar's lists (about 9 px at 150%). Exactly 6 at 100%.
    e.popupPadding = std::max(1.0f, std::round(6.0f * scale));
    return e;
}

struct InspectorMetrics {
    Pt itemSpacing;        // between rows and between controls on a row
    Pt framePadding;       // inside a field: sets the row height
    Pt innerSpacing;       // between a control and its label, and between the X / Y / Z boxes of a row
    float sectionGap = 0;  // space above a component's header
    float rowHeight = 0;   // one row, text line + 2 x vertical padding
    float valueWidth = 0;  // width of the value column; the label goes left of it
    float labelWidth = 0;  // the label column
    bool stacked = false;  // too narrow for a value column and a label side by side: labels go above their boxes (UI round 21)
};

/// Spacing and the label / value split for the Inspector. `textHeight` is one line of text (font size x scale), `uiScale` the editor's
/// UI scale (the metrics are for 100% and scale with it), `contentWidth` the room inside the panel. Rows are 34 px at 100% with 10 px
/// between them; the label column is 36% of the width, never under 100 px or over 170 px (times the scale), and the value takes the rest,
/// so a wide Inspector gives its room to the fields. At narrow widths the label keeps its minimum and the value column gives way.
inline InspectorMetrics ComputeInspectorMetrics(float uiScale, float textHeight, float contentWidth) {
    InspectorMetrics m;
    const float s = uiScale > 0.25f && std::isfinite(uiScale) ? uiScale : 1.0f;
    m.itemSpacing  = Pt{SpaceStep(2, s), std::round(10.0f * s)};
    {   // 34 px rows at 100% (the text plus at least one step above and below)
        const float th = textHeight > 0.0f && std::isfinite(textHeight) ? textHeight : 0.0f;
        m.framePadding = Pt{SpaceStep(3, s), std::max(SpaceStep(1, s), std::ceil((std::round(34.0f * s) - th) * 0.5f))};
    }
    m.innerSpacing = Pt{SpaceStep(2, s), SpaceStep(1, s)};
    m.sectionGap   = SpaceStep(3, s);
    m.rowHeight    = textHeight + m.framePadding.y * 2;
    const float minLabel = std::round(100.0f * s), maxLabel = std::round(170.0f * s), minValue = std::round(120.0f * s);
    const float w = std::max(contentWidth, 1.0f);
    if (w < minLabel + minValue + m.innerSpacing.x) {
        // Too narrow for both side by side: the value takes the whole width and its label goes on a line of its own above it
        // (UI round 21, audit item 79: PushInspectorForm pushes OkayUI's labels-above mode; before, labels went after the boxes).
        m.stacked = true;
        m.valueWidth = w;
        return m;
    }
    const float label = std::min(maxLabel, std::max(minLabel, std::floor(w * 0.36f)));
    m.labelWidth = std::min(label, w - minValue - m.innerSpacing.x);
    m.valueWidth = w - m.labelWidth - m.innerSpacing.x;
    return m;
}

/// UI round 20 (audit item 75): a form whose labels are long gets a wider label column. `widestCol` is the column the widest label of
/// the window asked for on the frame before (OkayUI::LabelColumnWidestLabel: the label and the 8 px gap OkayUI keeps before the box);
/// the column is the label width plus `innerSpacing.x`. The label width grows to show that label whole, but never past half the
/// width, never past 240 px times the scale, and never so far that the box column drops under 120 px times the scale (the least the
/// metrics above keep). A form whose labels fit, a stacked form and bad numbers keep the metrics as they are. Still longer labels are
/// cut with "..." and show whole in a tooltip (OkayUI).
inline InspectorMetrics GrowLabelColumn(InspectorMetrics m, float uiScale, float contentWidth, float widestCol) {
    if (m.stacked || !std::isfinite(widestCol) || !std::isfinite(contentWidth) || !(widestCol > 0.0f)) return m;
    const float s = uiScale > 0.25f && std::isfinite(uiScale) ? uiScale : 1.0f;
    const float w = std::max(contentWidth, 1.0f);
    const float want = std::ceil(widestCol - m.innerSpacing.x);
    if (want <= m.labelWidth) return m;
    const float cap = std::min({std::floor(w * 0.5f), std::round(240.0f * s), w - std::round(120.0f * s) - m.innerSpacing.x});
    const float label = std::max(m.labelWidth, std::min(want, cap));
    m.labelWidth = label;
    m.valueWidth = w - label - m.innerSpacing.x;
    return m;
}

/// UI round 20 (audit item 74): a path (or any long word that cannot wrap) shortened in the middle to fit `room` px:
/// "C:/Users/me/.../Content/items.okayitems". A third of what is kept comes from the start, the rest from the end (the file's name).
/// `measure(std::string)` gives a width. Text that fits, or under 8 bytes, comes back unchanged; never cuts through a UTF-8 character.
/// When even three characters around "..." do not fit, the result is "..." and the last characters.
template <class Measure>
inline std::string ShortenMiddle(const std::string& s, float room, Measure measure) {
    if (s.size() < 8 || !(measure(s) > room)) return s;
    auto lead = [&](std::size_t i) { return i < s.size() && ((unsigned char)s[i] & 0xC0) == 0x80; };   // inside a character
    std::size_t keep = s.size();
    std::string t;
    while (keep > 6) {
        --keep;
        std::size_t head = keep / 3, tailStart = s.size() - (keep - head);
        while (head > 0 && lead(head)) --head;               // the start ends on a whole character
        while (tailStart < s.size() && lead(tailStart)) ++tailStart;   // the end starts on one
        t = s.substr(0, head) + "..." + s.substr(tailStart);
        if (measure(t) <= room) return t;
    }
    std::size_t tailStart = s.size() >= 3 ? s.size() - 3 : 0;
    while (tailStart < s.size() && lead(tailStart)) ++tailStart;
    return "..." + s.substr(tailStart);
}

/// UI round 20: the editor's top bar (menus on the left, the Play / Pause / Step group and Build in the middle, the Layout dropdown and the
/// state readout on the right). At 150% in a 960 x 720 window the centred Play group was drawn over "Plugins" and "Help", and the Layout
/// dropdown over Build. The plan keeps every part apart: the group stays centred when it fits (as before), else it moves just far enough
/// to clear the menus and the right side; when that is not enough, step by step, the readout keeps only the mode ("EDIT"; the version
/// and the frame rate are in the status bar at the bottom too), the three buttons get narrower, and Build shows only its icon. All
/// x values are from the bar's left edge. `rightFixed` is the right side without the readout's text (the dropdown, the dot, the gaps).
/// UI round 21 (audit item 80): the preview-language box (a project with languages) comes after Build and is part of the group, so it
/// never meets the Layout dropdown either; when even Build's icon alone leaves no room, the Layout dropdown shows only its arrow
/// (`layoutSave` is what that gives back; 0 skips these last steps), and then the readout keeps only its coloured dot.
struct TopBarIn {
    float barW = 0, menusRight = 0, gap = 8;
    float transportW = 0, transportNarrowW = 0;   // the three buttons: as before, narrower
    float buildW = 0, buildIconW = 0;              // Build with its word, its icon alone
    float rightFixed = 0, statusFullW = 0, statusModeW = 0;
    float langW = 0;   // UI round 21 (audit item 80): the preview-language box after Build (0: none, a project without languages)
    float layoutSave = 0;   // UI round 21: what the Layout dropdown gives back when it shows only its arrow (part of rightFixed)
};
struct TopBarPlan {
    float transportX = 0;      // where the group starts
    float rightStart = 0;      // where the right side (the Layout dropdown) starts
    bool narrowTransport = false, buildIconOnly = false, statusModeOnly = false;
    bool layoutCompact = false;   // UI round 21: the Layout dropdown shows only its arrow (its tooltip names the layout)
    bool statusDotOnly = false;   // UI round 21: the readout shows only its coloured dot (the mode is in the status bar too)
    bool fits = true;          // false: even the smallest plan does not fit (the group then starts right after the menus)
};
inline TopBarPlan PlanTopBar(const TopBarIn& in) {
    auto ok = [](float v) { return std::isfinite(v) && v >= 0.0f; };
    TopBarPlan p;
    if (!ok(in.barW) || !ok(in.menusRight) || !ok(in.gap) || !ok(in.transportW) || !ok(in.transportNarrowW) || !ok(in.buildW) ||
        !ok(in.buildIconW) || !ok(in.rightFixed) || !ok(in.statusFullW) || !ok(in.statusModeW) || !ok(in.langW) ||
        !ok(in.layoutSave) || in.layoutSave > in.rightFixed) {
        p.fits = false;
        return p;
    }
    const int last = in.layoutSave > 0.0f ? 5 : 3;
    for (int level = 0; level <= last; ++level) {
        p.statusModeOnly = level >= 1;
        p.narrowTransport = level >= 2;
        p.buildIconOnly = level >= 3;
        p.layoutCompact = level >= 4;   // (UI round 21: the last two steps, for a bar with the language box in a small window)
        p.statusDotOnly = level >= 5;
        const float t = p.narrowTransport ? in.transportNarrowW : in.transportW;
        const float b = p.buildIconOnly ? in.buildIconW : in.buildW;
        const float statusW = p.statusDotOnly ? 0.0f : p.statusModeOnly ? in.statusModeW : in.statusFullW;
        p.rightStart = in.barW - (in.rightFixed - (p.layoutCompact ? in.layoutSave : 0.0f)) - statusW;
        const float lang = in.langW > 0.0f ? in.gap + in.langW : 0.0f;   // the language box follows Build, `gap` after it
        const float lo = in.menusRight + in.gap, hi = p.rightStart - in.gap - (t + in.gap + b + lang);
        if (lo <= hi) {
            p.transportX = std::min(std::max(in.barW * 0.5f - t * 0.5f, lo), hi);
            p.fits = true;
            return p;
        }
        p.transportX = lo;
    }
    p.fits = false;
    return p;
}

// ---- Toolbar --------------------------------------------------------------------------------------

struct ToolbarItem {
    float iconW = 0;     // width as a bare icon
    float labelW = 0;    // width with its text beside the icon
    int group = 0;       // items of one group sit together; a divider goes between groups
};
struct ToolbarPlan {
    int labelCount = 0;                   // the first this-many items carry their text beside the icon
    std::vector<bool> shown;              // per item: on the bar (false = in the "..." menu)
    std::vector<bool> dividerBefore;      // per item: a divider goes before it
    float used = 0;
    int overflowed = 0;
    bool labels() const { return labelCount > 0; }
};

/// Lay the toolbar out in `avail` px. `wantLabels` asks for icon + text on every tool; when that does not fit,
/// the labels are kept for as many of the leading tools as fit (the rest stay bare icons, their tooltips still
/// name them), then none. Only when even bare icons do not fit do the last tools move into the overflow menu.
/// `gap` is the spacing between items, `divider` the width of a group divider, `reserve` what the overflow
/// button and the things beside it need.
inline ToolbarPlan PlanToolbar(const std::vector<ToolbarItem>& items, float avail, bool wantLabels,
                               float gap, float divider, float reserve) {
    ToolbarPlan p;
    p.shown.assign(items.size(), true);
    p.dividerBefore.assign(items.size(), false);
    auto widthOf = [&](int labelCount, std::size_t upTo, std::vector<bool>* div) {
        float w = 0; int prevGroup = -1; bool first = true;
        for (std::size_t i = 0; i < upTo; ++i) {
            if (!first && items[i].group != prevGroup) { w += divider; if (div) (*div)[i] = true; }
            else if (!first) w += gap;
            w += (int)i < labelCount ? items[i].labelW : items[i].iconW;
            first = false; prevGroup = items[i].group;
        }
        return w;
    };
    const float room = avail - reserve;
    if (wantLabels)
        for (int k = (int)items.size(); k >= 1; --k)
            if (widthOf(k, items.size(), nullptr) <= room) { p.labelCount = k; break; }
    std::size_t n = items.size();
    while (n > 0 && widthOf(p.labelCount, n, nullptr) > room) --n;
    for (std::size_t i = n; i < items.size(); ++i) { p.shown[i] = false; ++p.overflowed; }
    p.used = widthOf(p.labelCount, n, &p.dividerBefore);
    return p;
}

// ---- A tool row that starts with a search box --------------------------------------------------

/// The Console's top row: a search box that takes what the other tools leave of `avail`. `fixedW` is the tools that always stay on
/// the row (Clear, the category list, the "..." button) with their gaps; `movable` the tools that may move into the "..." menu (the
/// level pills, Collapse), in the order they sit, with `gap` between items of one group and `divider` between groups (as for
/// PlanToolbar); `divider` is also the space between the box and the first tool.
/// When the box would get less than `searchMin` it gets a row of its own, the full width, and the tools go on the row under it:
/// shrinking the box past its smallest width pushed the last tools (Collapse, the "..." menu) past the panel's right edge at
/// 125% and 150% (round 10 audit). When the tools do not fit that row either (a 400-pixel Console at 150%), the last movable ones go
/// into the "..." menu (`tools.shown` false), as PlanToolbar does for the Scene toolbar (round 10 review).
struct SearchRow { bool ownRow = false; float searchW = 0; ToolbarPlan tools; };
inline SearchRow PlanSearchRow(float avail, float fixedW, const std::vector<ToolbarItem>& movable, float gap, float divider, float searchMin) {
    SearchRow r;
    r.tools = PlanToolbar(movable, 1.0e9f, false, gap, divider, 0.0f);   // every tool on the row
    const float left = avail - fixedW - r.tools.used - divider;
    if (left >= searchMin) { r.searchW = left; return r; }
    r.ownRow = true; r.searchW = avail > 0.0f ? avail : 0.0f;
    r.tools = PlanToolbar(movable, avail, false, gap, divider, fixedW);
    return r;
}

// ---- The Default layout's bottom row --------------------------------------------------------------

/// How much of the dock's height (`dockH`) the Default layout gives its bottom row (Console, Problems, Project ...), as the split
/// ratio. It is `base` (22%) unless that leaves the Console less than `lines` frame heights (`frameH`: the tab bar, the Console's tool
/// row, the search row it gets at 125% and 150% (PlanSearchRow) and a few log lines): then the row grows to that, up to `cap` of the
/// dock. At 1280 x 800 and 125% or 150% the 22% row had no room left for a single log line (round 10 audit).
inline float DefaultBottomRatio(float dockH, float frameH, float base = 0.22f, float lines = 7.0f, float cap = 0.42f) {
    if (!(dockH > 0.0f) || !(frameH > 0.0f) || !std::isfinite(dockH) || !std::isfinite(frameH)) return base;
    const float need = frameH * lines / dockH;
    return std::min(cap, std::max(base, need));
}

// ---- Empty states ---------------------------------------------------------------------------------
// One look for a panel or list with nothing in it (oked::EmptyState, editor/EditorWidgets.cpp; editor UI audit item 10): a title,
// a hint wrapped to the width and centred line by line, and an optional button under them. These say where the lines break and
// how far down the block starts; the drawing code only measures text.

/// Break `text` at spaces into lines no wider than `maxW` (`measure(s)`: the drawn width of s). A word wider than `maxW` gets a
/// line of its own (it is not split). A '\n' in the text always ends a line. Empty text gives no lines.
template <class Measure>
inline std::vector<std::string> WrapWords(const std::string& text, float maxW, Measure measure) {
    std::vector<std::string> out;
    std::string line;
    bool any = false;   // something on this line (an empty paragraph still ends a line)
    std::size_t i = 0;
    auto flush = [&]() { out.push_back(line); line.clear(); any = false; };
    while (i <= text.size()) {
        const std::size_t sp = text.find_first_of(" \n", i);
        const std::size_t j = sp == std::string::npos ? text.size() : sp;
        const std::string word = text.substr(i, j - i);
        if (!word.empty()) {
            const std::string trial = line.empty() ? word : line + " " + word;
            if (!line.empty() && measure(trial) > maxW) { flush(); line = word; }
            else line = trial;
            any = true;
        }
        if (j >= text.size()) break;
        if (text[j] == '\n') flush();
        i = j + 1;
    }
    if (any || !line.empty()) flush();
    return out;
}

/// Where an empty state's block starts, measured down from the top of the area it fills (`availH` high, the block `blockH` high):
/// a third of the way down, as the Hierarchy's and Inspector's always were, but never so low that the block runs off the bottom,
/// and never above the top. With `fill` false (a list inside a panel, with more under it) it starts at the top.
inline float EmptyStateTop(float availH, float blockH, bool fill = true) {
    if (!fill || !(availH > 0.0f) || !std::isfinite(availH)) return 0.0f;
    if (!(blockH >= 0.0f) || !std::isfinite(blockH)) blockH = 0.0f;
    return std::max(0.0f, std::min(availH * 0.34f, availH - blockH));
}

/// A size written for 100% (`px`), at UI scale `scale` (the display's times Edit > Appearance > UI scale), in whole pixels: a fixed
/// width or height that grows with the text (editor UI audit item 6). 0 and negative sizes mean "automatic" or "up to the edge less
/// this" in the UI library and pass through unchanged; a bad scale counts as 1.
inline float ScalePx(float px, float scale) {
    if (!(px > 0.0f) || !std::isfinite(px)) return px;
    if (!(scale > 0.0f) || !std::isfinite(scale)) scale = 1.0f;
    return std::max(1.0f, std::round(px * scale));
}

/// "Up to the right edge less `room` px", with the room written for 100% and grown with the UI scale `scale` (editor UI audit item 6a).
/// The UI library reads a negative item width as "the edge less this much", and the room is usually kept for a label or a small
/// button after the field, which grows with the text; a fixed room cut that label at 150%. Returns the negative width to pass on:
/// at 100% exactly -room. A room of 0 or less (or not a number) means "to the edge": -1, as the editor writes it.
inline float EdgeLessPx(float room, float scale) {
    if (!(room > 0.0f) || !std::isfinite(room)) return -1.0f;
    return -ScalePx(room, scale);
}

/// Three columns side by side (the Timeline: track list, grid, settings): the two side columns keep their widths `left` and `right`
/// while the middle one still gets `minMiddle`; in a narrower window both side columns give up room by the same factor, never
/// below `minSide` each, so the middle (the part you work in) is not squeezed to a sliver at 150% (editor UI audit, round 6).
/// `total` is the whole width and `gaps` the room between the columns. Whole pixels; at 100% in the usual window nothing changes.
struct SideColumns { float left = 0.0f; float right = 0.0f; };
inline SideColumns FitSideColumns(float total, float left, float right, float minMiddle, float minSide, float gaps) {
    auto ok = [](float v) { return v > 0.0f && std::isfinite(v); };
    if (!ok(left) || !ok(right)) return SideColumns{ok(left) ? left : 0.0f, ok(right) ? right : 0.0f};
    if (!ok(total)) return SideColumns{left, right};
    if (!(minMiddle >= 0.0f) || !std::isfinite(minMiddle)) minMiddle = 0.0f;
    if (!(minSide >= 0.0f) || !std::isfinite(minSide)) minSide = 0.0f;
    if (!(gaps >= 0.0f) || !std::isfinite(gaps)) gaps = 0.0f;
    const float room = total - gaps - minMiddle;   // what the two side columns may have together
    if (left + right <= room) return SideColumns{left, right};
    const float k = std::max(0.0f, room) / (left + right);
    return SideColumns{std::floor(std::max(std::min(left, minSide), left * k)), std::floor(std::max(std::min(right, minSide), right * k))};
}

/// OKAY_UI_WINDOW_SIZE ("WxH", e.g. "1920x1080"; also "1920X1080" or "1920*1080"): the editor's main window size for screenshots.
/// True and the size, clamped to 640 x 480 .. 7680 x 4320, when the text is two whole numbers with one separator and nothing else;
/// false for anything else (no text, letters, a missing or zero side, a number too long), and the window keeps its usual size.
inline bool ParseWindowSize(const char* text, int& w, int& h) {
    if (!text) return false;
    long v[2] = {0, 0};
    int k = 0, digits = 0;
    for (const char* p = text; ; ++p) {
        const char c = *p;
        if (c >= '0' && c <= '9') {
            if (++digits > 6) return false;
            v[k] = v[k] * 10 + (c - '0');
        } else if ((c == 'x' || c == 'X' || c == '*') && k == 0 && digits > 0) {
            k = 1; digits = 0;
        } else if (c == '\0' && k == 1 && digits > 0) {
            break;
        } else {
            return false;
        }
    }
    if (v[0] <= 0 || v[1] <= 0) return false;
    w = (int)std::clamp(v[0], 640L, 7680L);
    h = (int)std::clamp(v[1], 480L, 4320L);
    return true;
}

/// True when text `textW` wide fits a box `boxW` wide that pads its text by `padX` on each side, with `air` more on each side
/// (UI round 8: the Inspector's "X 1.000" number boxes drop the "X" when it does not fit, rather than cut the number).
inline bool TextFitsBox(float textW, float boxW, float padX, float air) {
    if (!std::isfinite(textW) || !std::isfinite(boxW)) return true;   // nothing to measure against: as before
    padX = std::isfinite(padX) && padX > 0.0f ? padX : 0.0f;
    air = std::isfinite(air) && air > 0.0f ? air : 0.0f;
    return textW + 2.0f * (padX + air) <= boxW;
}

/// UI round 15 (audit item 61): how many decimals (3 down to 0) a number box `boxW` wide shows, so that its number fits it the way
/// TextFitsBox counts (`padX` the box's padding, `air` a little more). `widthAt(d)` is the width of the number written with d decimals
/// (for boxes in a row, the widest of them). With room, 3, as before; 0 when even no decimals fit (the box then cuts it as before).
template <class Measure>
inline int DecimalsThatFit(float boxW, float padX, float air, Measure widthAt) {
    for (int d = 3; d > 0; --d)
        if (TextFitsBox(widthAt(d), boxW, padX, air)) return d;
    return 0;
}

/// Build Settings' two page columns and the summary box under them (UI round 8, audit item 27). The dialog is as tall as the editor's
/// window allows; at 150% in a 1280 x 800 window the rows above the columns and the footer (summary, buttons) left the columns no room,
/// and a column asked for "all but the footer" with no room left fills everything, which pushed the Build buttons out of the dialog.
/// `avail` is the height left for the columns and the footer, `footer` the footer's height with the full summary box `summaryFull`
/// in it. While the columns get at least `paneLeast` nothing changes; otherwise the summary gives up room, down to `summaryLeast`
/// (its box then scrolls). The columns always get a positive height (at least 1 px), so they never fill the footer's room.
struct BuildPaneSplit { float pane = 0.0f; float summary = 0.0f; };
inline BuildPaneSplit SplitBuildPanes(float avail, float footer, float summaryFull, float summaryLeast, float paneLeast) {
    auto fin = [](float v, float d) { return std::isfinite(v) ? v : d; };
    summaryFull = std::max(0.0f, fin(summaryFull, 0.0f));
    summaryLeast = std::clamp(fin(summaryLeast, summaryFull), 0.0f, summaryFull);
    paneLeast = std::max(1.0f, fin(paneLeast, 1.0f));
    footer = std::max(0.0f, fin(footer, 0.0f));
    avail = fin(avail, 0.0f);
    BuildPaneSplit r{avail - footer, summaryFull};
    if (r.pane < paneLeast) {
        const float give = std::min(paneLeast - r.pane, summaryFull - summaryLeast);
        r.summary -= give; r.pane += give;
    }
    r.pane = std::max(1.0f, r.pane);   // (not rounded: at 100% the columns are exactly as tall as before)
    return r;
}

/// Build Settings' whole dialog (UI round 9, audit item 30): at 150% in a 1280 x 800 window the page columns were about two rows tall even
/// with the summary at its least, because the rows above them (the one-line description, profiles, Start from, Platform) and the footer
/// took the rest. `availShown` is the height the columns and the footer would have with the description line shown, `introH` that
/// line's height with its spacing. First the summary gives up room (SplitBuildPanes); when the columns would still get less than
/// `paneLeast`, the description line is left out (the dialog shows it as the Platform label's tooltip instead) and its room goes to the
/// columns. Worked out from the height with the line shown, so the choice does not flip from one frame to the next.
struct BuildDialogFit { float pane = 0.0f; float summary = 0.0f; bool introHidden = false; };
inline BuildDialogFit FitBuildDialog(float availShown, float introH, float footer, float summaryFull, float summaryLeast, float paneLeast) {
    const BuildPaneSplit shown = SplitBuildPanes(availShown, footer, summaryFull, summaryLeast, paneLeast);
    const float least = std::isfinite(paneLeast) ? std::max(1.0f, paneLeast) : 1.0f;
    const float line = std::isfinite(introH) ? std::max(0.0f, introH) : 0.0f;
    if (shown.pane >= least || line <= 0.0f) return BuildDialogFit{shown.pane, shown.summary, false};
    const BuildPaneSplit hidden = SplitBuildPanes((std::isfinite(availShown) ? availShown : 0.0f) + line, footer, summaryFull, summaryLeast, paneLeast);
    return BuildDialogFit{hidden.pane, hidden.summary, true};
}

/// A button or row that shows a drawn icon and then a word (the menu bar's Build button, UI round 9): the icon starts `padL` in, the
/// word `gap` after the icon's right edge, and the box ends `padR` after the word. Laid out by width, so the gap is the same at every
/// UI scale (before, the icon was placed from the button's height and the word centred after spaces, and at 150% they touched).
/// Negative or non-finite numbers count as 0.
struct IconLabelRow { float iconX = 0.0f; float labelX = 0.0f; float width = 0.0f; };
inline IconLabelRow LayIconLabel(float iconW, float labelW, float padL, float gap, float padR) {
    auto pos = [](float v) { return std::isfinite(v) && v > 0.0f ? v : 0.0f; };
    IconLabelRow r;
    r.iconX = pos(padL);
    r.labelX = std::round(r.iconX + pos(iconW) + pos(gap));
    r.width = std::ceil(r.labelX + pos(labelW) + pos(padR));
    return r;
}

/// How many spaces put a row's text at least `need` pixels from where the text starts (a drawn icon or dot sits in that room), never
/// fewer than `least`. `spaceW` is one space's width in the font as drawn. Used where a list row (a Selectable, a tree node) draws its
/// own mark in front of its label and the label is pushed right with spaces (the Console's level dot, the Hierarchy's type icon).
inline int LeadSpaces(float need, float spaceW, int least) {
    const int lo = std::max(0, least);
    if (!(spaceW > 0.0f) || !std::isfinite(spaceW) || !std::isfinite(need) || need <= 0.0f) return lo;
    return std::max(lo, std::min(64, (int)std::ceil(need / spaceW - 1e-3f)));
}

/// A list row that shows a name and then a dim one-line note (the New Project form's template list, UI round 10, audit item 36).
/// The rows were a fixed 22 px with the text 3 px down and the note at a fixed 196 px: at 150% the text was taller than the row,
/// and long names ("Driving World (open-world cars)") ran into their note even at 100%. Now the row is at least the text line and
/// 4 px (times `scale`) tall, the text sits 3 px (times the scale) down but never closer than 1 px (times the scale) to the row's
/// bottom, and a note starts at 196 px (times the scale) or 16 px (times the scale) after its own name, whichever is further.
/// At 100% with the editor's 18 px line the row, the text and a short name's note are where they were. Whole pixels.
struct TitleNoteRow { float h = 0.0f; float textY = 0.0f; float titleX = 0.0f; float noteX = 0.0f; };
inline TitleNoteRow LayTitleNoteRow(float lineH, float titleW, float scale) {
    const float s = std::isfinite(scale) && scale > 0.0f ? scale : 1.0f;
    lineH = std::isfinite(lineH) && lineH > 0.0f ? lineH : 0.0f;
    titleW = std::isfinite(titleW) && titleW > 0.0f ? titleW : 0.0f;
    TitleNoteRow r;
    r.h = std::max(std::round(22.0f * s), std::ceil(lineH + 4.0f * s));
    r.textY = std::floor(std::max(0.0f, std::min(3.0f * s, r.h - lineH - 1.0f * s)));
    r.titleX = std::round(8.0f * s);
    r.noteX = std::max(std::round(196.0f * s), std::ceil(r.titleX + titleW + 16.0f * s));
    return r;
}

/// A list row that must line up with a row `rowH` tall drawn beside it (the Timeline's track list and its grid, audit item 12b).
/// The UI library's list row (a Selectable) reaches half the item spacing past its box above and below, so consecutive rows touch.
/// The box therefore starts half a spacing under the row's top and is one spacing shorter: its highlight and click zone then cover
/// the row exactly, and the next row starts `rowH` lower. A spacing that would leave the box under 1 px is shrunk to fit.
struct RowBox { float y = 0.0f; float h = 0.0f; };
inline RowBox ListRowInGrid(float rowTop, float rowH, float spacingY) {
    if (!(rowH > 0.0f) || !std::isfinite(rowH)) rowH = 1.0f;
    if (!(spacingY >= 0.0f) || !std::isfinite(spacingY)) spacingY = 0.0f;
    spacingY = std::min(spacingY, std::max(0.0f, rowH - 1.0f));
    return RowBox{rowTop + spacingY * 0.5f, rowH - spacingY};
}

/// The Animator's state box (editor/AnimatorWindow.cpp): where its second line (the clip) starts, measured down from the box's top,
/// in screen pixels. `zoom` is the graph's zoom and `titleH` the height of the state's name as drawn (its font size). The box is
/// 52 graph units high with the name at 7 and the second line at 27, as written for the 100% font; a bigger UI scale makes the name
/// taller, so the line moves down to stay 1 unit under it (editor UI audit item 12a). The box and where boxes sit are unchanged, so
/// saved graphs keep their spacing. With the editor's 18 px font at 100% the name ends at 25.9, so the line stays at 27; it moves
/// only for bigger text, or far zoomed out (the name's size stops shrinking below a zoom of 0.55).
inline float AnimStateSubLineY(float zoom, float titleH) {
    if (!(zoom > 0.0f) || !std::isfinite(zoom)) zoom = 1.0f;
    if (!(titleH >= 0.0f) || !std::isfinite(titleH)) titleH = 0.0f;
    return std::max(27.0f * zoom, 7.0f * zoom + titleH + 1.0f * zoom);
}

/// UI round 13 (audit item 52): how much a table's give-way fixed columns (`flexW` px together) shrink so its stretch column keeps
/// `minStretch` px: 1 when there is room (`availW` holds them, the `keepW` px of columns that never shrink and the stretch column),
/// less when there is not, never under 0.5. Bad numbers: 1.
inline float FixedColumnsFit(float availW, float flexW, float keepW, float minStretch) {
    if (!std::isfinite(availW) || !std::isfinite(flexW) || !std::isfinite(keepW) || !std::isfinite(minStretch) || !(flexW > 0.0f)) return 1.0f;
    const float k = (availW - keepW - minStretch) / flexW;
    return std::clamp(k, 0.5f, 1.0f);
}

/// UI round 19 (audit item 73): FixedColumnsFit, and when even at half the give-way columns leave the stretch column under
/// `minStretch`, the table scrolls sideways: `innerW` is then the width its columns add up to (the stretch column keeps `minStretch`);
/// 0 when the table fits `availW` (no scrolling, exactly round 13's layout). Bad numbers: k 1, no scrolling.
struct ColumnsFit { float k = 1.0f; float innerW = 0.0f; };
inline ColumnsFit FitColumnsOrScroll(float availW, float flexW, float keepW, float minStretch) {
    ColumnsFit r;
    r.k = FixedColumnsFit(availW, flexW, keepW, minStretch);
    if (!std::isfinite(availW) || !std::isfinite(flexW) || !std::isfinite(keepW) || !std::isfinite(minStretch) || !(flexW > 0.0f)) return r;
    const float need = flexW * r.k + std::max(0.0f, keepW) + std::max(0.0f, minStretch);
    if (need > availW + 0.5f) r.innerW = std::ceil(need);
    return r;
}

/// UI round 19 (audit item 73): a list beside an editor (the Loot and Recipes file lists) `want` px wide, but never more than `share` of
/// the room `availW`, so a small window at 150% keeps room for the editor; never under `least` (nor over `want`). Where the room is
/// wide enough (a list of 260 px needs 867 px at 30%) the width is `want`, as before. Bad numbers: `want`.
inline float SideListWidth(float want, float availW, float least, float share) {
    if (!std::isfinite(want) || !std::isfinite(availW) || !std::isfinite(least) || !std::isfinite(share) || !(want > 0.0f)) return want;
    const float floorW = std::clamp(least, 0.0f, want);
    return std::round(std::clamp(availW * share, floorW, want));
}

/// UI round 19 (audit item 71): whether a check box in a form puts its words after its box instead of in the label column. OkayUI cuts a
/// column label `cut` px (8) before the column's edge; a label `labelW` px wide that would be cut there is a sentence ("Also create a
/// .zip next to the folder"): its box goes where the other boxes start and its words follow it whole. No column (`col` 0): false (a
/// plain check box). Bad numbers: false.
inline bool CheckWordsAfterBox(float labelW, float col, float cut = 8.0f) {
    if (!std::isfinite(labelW) || !std::isfinite(col) || !std::isfinite(cut) || !(col > 0.0f)) return false;
    return labelW > col - cut;
}

/// UI round 13 (audit item 52) and round 16: the height of the Loot tab's roll preview, under the entry list, in a panel `avail` px tall.
/// Round 13's rule: 340 px times the scale while the panel has room (half the panel at most), never under the 100% 340 px. Round 16,
/// above 100% only: the entry list keeps `rowH` x 5 (its header, three rows and the "+ Entry" row), so the preview gives way, down to
/// 200 px (it scrolls). At 100% and under: round 13's rule exactly (340 px at 100%). Bad numbers: 340.
inline float LootPreviewHeight(float avail, float scale, float rowH) {
    if (!std::isfinite(avail) || !std::isfinite(scale) || !std::isfinite(rowH)) return 340.0f;
    const float base = std::min(ScalePx(340.0f, scale), std::max(340.0f, avail * 0.5f));   // round 13's rule, as written then
    if (!(scale > 1.0f)) return base;
    const float least = std::min(base, 200.0f);
    return std::max(least, std::min(base, avail - std::max(0.0f, rowH) * 5.0f));
}

/// UI round 17 (audit item 66): one row of the Loot tab's roll preview, a bar with words on each side and never over it. `rowW` is the
/// row's room, `labelCol` the Inspector's label column (the item's name goes in it; 0 when the panel is too narrow for one), `noteW`
/// the numbers' width ("sample 0.40 / roll ..."), `gap` the room between the parts, `minBar` the shortest bar worth drawing. Wide: name,
/// bar, numbers on one line. Narrower: name and bar on the line, the numbers under the bar. No column: the name on a line of its own,
/// the bar across the row, the numbers under it. All x are from the row's left edge; the bar is at least 1 px wide.
struct LabelledBarRow {
    float barX = 0, barW = 1;
    float noteX = 0;
    bool labelAbove = false;   // the name on its own line above the bar (no column)
    bool noteBelow = false;    // the numbers on the line under the bar
};
inline LabelledBarRow LayoutLabelledBar(float rowW, float labelCol, float noteW, float gap, float minBar) {
    LabelledBarRow r;
    const auto ok = [](float v) { return std::isfinite(v) && v > 0.0f ? v : 0.0f; };
    rowW = ok(rowW); labelCol = ok(labelCol); noteW = ok(noteW); gap = ok(gap); minBar = ok(minBar);
    if (labelCol > 0.0f && rowW - labelCol >= minBar) {
        r.barX = labelCol;
        const float oneLine = rowW - labelCol - gap - noteW;
        if (oneLine >= minBar) { r.barW = std::floor(oneLine); r.noteX = std::floor(r.barX + r.barW + gap); return r; }
        r.barW = std::max(1.0f, std::floor(rowW - labelCol));
        r.noteBelow = true; r.noteX = r.barX;
        return r;
    }
    r.labelAbove = true; r.noteBelow = true;
    r.barX = 0.0f; r.barW = std::max(1.0f, std::floor(rowW)); r.noteX = 0.0f;
    return r;
}

/// UI round 13 (audit item 53): whether a Timeline key's label starting at `x` is drawn when the row's room ends at `xEnd`. A short
/// label (`whole`: a value such as "12%") is drawn only when all `textW` of it fits (it was cut to "10(" next to a close key); a longer
/// one (a clip's or an event's name) is drawn, cut at `xEnd`, when at least `minRoom` px of it shows (the old 12 px rule less the gap).
/// Bad numbers: not drawn.
inline bool KeyLabelFits(float x, float xEnd, float textW, bool whole, float minRoom) {
    if (!std::isfinite(x) || !std::isfinite(xEnd) || !std::isfinite(textW) || !std::isfinite(minRoom)) return false;
    if (whole) return x + textW <= xEnd + 0.5f;
    return xEnd > x + minRoom;
}

/// UI round 13 (audit item 48, the Animator) and round 15 (audit item 59, the Behavior Tree and Dialogue): a node canvas's help line
/// at its bottom, which must fit `maxW` pixels (left of the minimap). Its last hints, after the "  \xC2\xB7  " between them, are left
/// out, whole, until it fits; the first hint always stays. `measure(text)` gives a text's width. Nothing is left out when it fits.
template <class Measure>
inline std::string FitHintLine(std::string s, float maxW, Measure measure) {
    if (!std::isfinite(maxW)) return s;
    while (measure(s) > maxW) {
        const std::size_t cut = s.rfind("  \xC2\xB7  ");
        if (cut == std::string::npos || cut == 0) break;
        s.erase(cut);
    }
    return s;
}

/// UI round 13 (audit item 48): how much bigger a node canvas (the Animator's state graph) draws its graph than at 100%: the UI scale,
/// kept between 0.5 and 4 (a bad scale counts as 1). The canvas multiplies its zoom by it, so a node, its title and its clip line grow
/// together and the title is not cut at 150%. At 1 the canvas is exactly as before.
inline float CanvasUiScale(float uiScale) {
    if (!(uiScale > 0.0f) || !std::isfinite(uiScale)) return 1.0f;
    return std::clamp(uiScale, 0.5f, 4.0f);
}

/// UI round 13 (audit items 48, 50, 51) and round 14 (audit item 55): "Frame All" for a node canvas (Animator, Behavior Tree,
/// Dialogue). The graph's bounds (x0, y0)-(x1, y1) in graph units are fitted inside a canvas of cw x ch pixels, with 40 px times the
/// scale left round them, and centred. The canvas draws graph units at zoom x uiS pixels, so the zoom returned (0.25 to 1.25) is the
/// one the person sees. At uiS 1 this is the old formula exactly. Bad numbers give zoom 1 and no pan.
///
/// Round 14's rule (the round 13 trade-off): Frame All never draws the graph smaller on screen than Frame All at 100% did in the same
/// window. `cw100` is the canvas's width with the window's side panels at their 100% widths (0 or less: cw); the 100% fit (40 px
/// round it, zoom 0.25 to 1.25) of the graph in cw100 x ch is the smallest on-screen zoom (zoom x uiS) used. When the graph is then
/// bigger than the canvas, the view stays inside the graph and keeps the anchor (ax0, ay0)-(ax1, ay1) in view (the selected node, or
/// the entry node; `hasAnchor` false: the graph's centre), so the person pans to the rest instead of the nodes shrinking.
struct CanvasFrame { float zoom = 1.0f, panX = 0.0f, panY = 0.0f; };
/// The centre (graph units) of a view `view` units long on one axis of the graph [g0, g1]: the graph's centre, moved the least so
/// that [a0, a1] (with `m` units round it) is inside the view, while the view stays inside the graph (and `m`), when the graph with
/// its margins is longer than the view.
inline float FrameAxisCentre(float g0, float g1, float view, bool hasAnchor, float a0, float a1, float m) {
    const float c = (g0 + g1) * 0.5f;
    if (!hasAnchor || g1 - g0 + 2.0f * m <= view + 1e-3f) return c;
    const float lo = std::max(g0 + view * 0.5f - m, a1 + m - view * 0.5f);    // the anchor's far side and the graph's start in view
    const float hi = std::min(g1 - view * 0.5f + m, a0 - m + view * 0.5f);    // the anchor's near side and the graph's end in view
    if (lo <= hi) return std::clamp(c, lo, hi);
    return (a0 + a1) * 0.5f;   // the anchor is bigger than the view: centre it
}
/// The pan for a graph (x0, y0)-(x1, y1) shown at `zoom` (the zoom the person sees) in a cw x ch canvas drawn at scale `s`: centred, or
/// keeping the anchor in view when the graph is bigger than the canvas (FrameAxisCentre, 40 px times the scale round it).
inline CanvasFrame FrameCanvasAtZoom(float x0, float y0, float x1, float y1, float cw, float ch, float s, float zoom,
                                     bool hasAnchor, float ax0, float ay0, float ax1, float ay1) {
    CanvasFrame f;
    f.zoom = zoom;
    const float z = f.zoom * s;   // graph units to pixels
    const float m = 40.0f * s / z;   // the 40 px margin in graph units
    const float cx = FrameAxisCentre(x0, x1, cw / z, hasAnchor, ax0, ax1, m);
    const float cy = FrameAxisCentre(y0, y1, ch / z, hasAnchor, ay0, ay1, m);
    f.panX = cw * 0.5f - cx * z;
    f.panY = ch * 0.5f - cy * z;
    return f;
}
///
/// UI round 16 (audit item 62): `zMin` / `zMax` are the canvas's own zoom limits (the Visual Script canvas keeps 0.28 to 1.2); the
/// defaults are the node canvases' 0.25 to 1.25.
inline CanvasFrame FrameCanvasBounds(float x0, float y0, float x1, float y1, float cw, float ch, float uiS, float cw100 = 0.0f,
                                     bool hasAnchor = false, float ax0 = 0.0f, float ay0 = 0.0f, float ax1 = 0.0f, float ay1 = 0.0f,
                                     float zMin = 0.25f, float zMax = 1.25f) {
    CanvasFrame f;
    if (!std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) || !std::isfinite(y1) || !std::isfinite(cw) || !std::isfinite(ch))
        return f;
    if (!std::isfinite(cw100) || !(cw100 > 0.0f)) cw100 = cw;
    if (hasAnchor && (!std::isfinite(ax0) || !std::isfinite(ay0) || !std::isfinite(ax1) || !std::isfinite(ay1) || ax1 < ax0 || ay1 < ay0))
        hasAnchor = false;
    const float s = CanvasUiScale(uiS);
    const float gw = std::max(x1 - x0, 1.0f), gh = std::max(y1 - y0, 1.0f);
    if (!(zMin > 0.0f) || !std::isfinite(zMin) || !std::isfinite(zMax) || zMax < zMin) { zMin = 0.25f; zMax = 1.25f; }
    const float fit = std::clamp(std::min((cw - 80.0f * s) / gw, (ch - 80.0f * s) / gh) / s, zMin, zMax);
    const float onScreen100 = std::clamp(std::min((cw100 - 80.0f) / gw, (ch - 80.0f) / gh), zMin, zMax);
    return FrameCanvasAtZoom(x0, y0, x1, y1, cw, ch, s, std::clamp(std::max(fit, onScreen100 / s), zMin, zMax), hasAnchor, ax0, ay0, ax1, ay1);
}

/// UI round 15 (audit item 58): the corner a node canvas's minimap takes, which Frame All keeps the nodes off. The block is `w` x `h`
/// pixels in the canvas's bottom-right corner as drawn: the minimap, its margin to the canvas's right and bottom edges, and the same gap
/// on its left and top. A block with no width or height (the minimap is hidden, or the canvas is too small to draw it) keeps nothing off.
struct CanvasCorner { float w = 0.0f, h = 0.0f; };

/// Whether a box of `nodes` (graph units), drawn with frame `f` at zoom x uiS pixels per unit, lands on the corner block of a cw x ch
/// canvas (touching its edge is not landing on it). A block with no size, or a bad one, never hits.
inline bool FrameHitsCorner(const CanvasFrame& f, float uiS, const std::vector<Rc>& nodes, float cw, float ch, const CanvasCorner& k) {
    if (!(k.w > 0.0f) || !(k.h > 0.0f) || !std::isfinite(k.w) || !std::isfinite(k.h)) return false;
    const float z = f.zoom * CanvasUiScale(uiS);
    const Rc block{cw - k.w + 0.5f, ch - k.h + 0.5f, cw, ch};
    for (const Rc& n : nodes) {
        const Rc s{n.x0 * z + f.panX, n.y0 * z + f.panY, n.x1 * z + f.panX, n.y1 * z + f.panY};
        if (Overlaps(s, block)) return true;
    }
    return false;
}

/// UI round 15 (audit item 58): Frame All that keeps the nodes clear of the minimap. `nodes` are the node boxes in graph units; their
/// bounds are what is framed, and the rest is as FrameCanvasBounds (`anchor` is used when `hasAnchor`). First the plain Frame All: when
/// no box lands on the corner block, or there is no block (a hidden minimap), that is the answer, so nothing moves. Otherwise the graph
/// is framed again in the canvas left of the block and in the canvas above it. Those keep their 40 px margin but let it reach 40 px
/// into the block, so the nodes stop at the block's edge, the gap away from the minimap. In each, the biggest zoom up to the plain one
/// whose boxes all miss the block is found (first the plain zoom, moved only; then halving between it and the zoom at which the whole
/// graph fits that part, which always misses). When the plain frame showed the whole graph, the new one must too, 10 px times the
/// scale in from the canvas's edges. The bigger zoom of the two wins; on a tie, the one that moves the view less. When neither
/// can miss the block (a graph too big even at 25%), the plain Frame All stays.
/// `zMin` / `zMax`: the canvas's zoom limits, as FrameCanvasBounds (UI round 16).
inline CanvasFrame FrameCanvasClear(const std::vector<Rc>& nodes, float cw, float ch, float uiS, float cw100, bool hasAnchor, const Rc& anchor,
                                    const CanvasCorner& k, float zMin = 0.25f, float zMax = 1.25f) {
    if (!(zMin > 0.0f) || !std::isfinite(zMin) || !std::isfinite(zMax) || zMax < zMin) { zMin = 0.25f; zMax = 1.25f; }
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    for (const Rc& n : nodes) { x0 = std::min(x0, n.x0); y0 = std::min(y0, n.y0); x1 = std::max(x1, n.x1); y1 = std::max(y1, n.y1); }
    if (!(x1 >= x0) || !(y1 >= y0)) return CanvasFrame{};
    const CanvasFrame plain = FrameCanvasBounds(x0, y0, x1, y1, cw, ch, uiS, cw100, hasAnchor, anchor.x0, anchor.y0, anchor.x1, anchor.y1, zMin, zMax);
    if (!FrameHitsCorner(plain, uiS, nodes, cw, ch, k)) return plain;
    if (hasAnchor && (!std::isfinite(anchor.x0) || !std::isfinite(anchor.y0) || !std::isfinite(anchor.x1) || !std::isfinite(anchor.y1) ||
                      anchor.x1 < anchor.x0 || anchor.y1 < anchor.y0))
        hasAnchor = false;
    const float s = CanvasUiScale(uiS);
    const float gw = std::max(x1 - x0, 1.0f), gh = std::max(y1 - y0, 1.0f);
    // When the plain frame shows the whole graph, a frame that misses the block must too, at least 10 px times the scale in from the
    // canvas's edges (the minimap's own gap); otherwise only the anchor has to stay in view, as in the plain frame.
    auto inside = [&](const CanvasFrame& f, float edge) {
        const float z = f.zoom * s;
        return x0 * z + f.panX >= edge - 1e-3f && y0 * z + f.panY >= edge - 1e-3f && x1 * z + f.panX <= cw - edge + 1e-3f &&
               y1 * z + f.panY <= ch - edge + 1e-3f;
    };
    const bool whole = inside(plain, 0.0f);
    auto clear = [&](const CanvasFrame& f) { return !FrameHitsCorner(f, uiS, nodes, cw, ch, k) && (!whole || inside(f, 10.0f * s)); };
    CanvasFrame best = plain;
    bool found = false;
    float bestMove = 0.0f;
    for (int part = 0; part < 2; ++part) {   // 0: left of the block, 1: above it
        const float pw = part == 0 ? cw - k.w + 40.0f * s : cw, ph = part == 0 ? ch : ch - k.h + 40.0f * s;
        if (!(pw > 80.0f * s + 1.0f) || !(ph > 80.0f * s + 1.0f)) continue;
        auto at = [&](float zoom) { return FrameCanvasAtZoom(x0, y0, x1, y1, pw, ph, s, zoom, hasAnchor, anchor.x0, anchor.y0, anchor.x1, anchor.y1); };
        CanvasFrame f = at(plain.zoom);
        if (!clear(f)) {
            float lo = std::clamp(std::min((pw - 80.0f * s) / gw, (ph - 80.0f * s) / gh) / s, std::min(zMin, plain.zoom), plain.zoom), hi = plain.zoom;
            f = at(lo);
            if (!clear(f)) continue;   // not even the whole-graph fit misses it (25% is too big)
            for (int i = 0; i < 24 && hi - lo > 1e-4f; ++i) {
                const float mid = (lo + hi) * 0.5f;
                if (clear(at(mid))) lo = mid; else hi = mid;
            }
            f = at(lo);
        }
        const float move = std::fabs(f.panX - plain.panX) + std::fabs(f.panY - plain.panY);
        if (!found || f.zoom > best.zoom + 1e-6f || (std::fabs(f.zoom - best.zoom) <= 1e-6f && move < bestMove)) {
            best = f; bestMove = move; found = true;
        }
    }
    return best;
}

/// UI round 14 (audit item 57): the size a big tool window (Animator, Behavior Tree, Dialogue) takes the first time it opens. `w100` x
/// `h100` is its size at 100%; at a UI scale it is that times the scale, so the canvas keeps its room beside a side panel that grows
/// with the scale, but never wider or taller than the editor's window (`vpW` x `vpH`) less 48 x 72 px (the menu bar and a margin),
/// and never smaller than the 100% size (what it opened at before). At scale 1 the 100% size exactly. Bad numbers: the 100% size.
struct WinSize { float w = 0.0f, h = 0.0f; };
inline WinSize FirstUseWindowSize(float w100, float h100, float scale, float vpW, float vpH) {
    WinSize r{w100, h100};
    if (!std::isfinite(w100) || !std::isfinite(h100) || !std::isfinite(scale) || !(scale > 1.0f)) return r;
    const float roomW = std::isfinite(vpW) ? vpW - 48.0f : w100, roomH = std::isfinite(vpH) ? vpH - 72.0f : h100;
    r.w = std::round(std::max(w100, std::min(w100 * scale, roomW)));
    r.h = std::round(std::max(h100, std::min(h100 * scale, roomH)));
    return r;
}

/// UI round 14 (audit item 56): whether a node canvas's arrow labels are drawn. They are readable when their text on screen is at
/// least as big as the smallest label 100% showed (55% zoom). The canvas draws the graph `uiS` times bigger, so the size on screen is
/// zoom x uiS: at 100% the old 55% rule exactly, at 150% labels show down to about 37% zoom. Bad numbers: not drawn.
inline bool CanvasLabelsReadable(float zoom, float uiS) {
    if (!std::isfinite(zoom)) return false;
    return zoom * CanvasUiScale(uiS) >= 0.55f - 1e-4f;
}

/// UI round 13 (audit item 48): the Animator's side panel beside its canvas. `sideW100` is the panel's width written for 100% (what the
/// window keeps), `availW` the room for canvas, splitter and panel, `scale` the UI scale. The panel is `sideW100` times the scale, at
/// least 240 px times the scale and at most 60% of the room (but never under that least); the splitter is 8 px times the scale. The
/// width kept (sideW100) is the clamped one, back at 100%. At scale 1 this is the old 380 / 240 / 60% / 8 px layout exactly. Bad numbers:
/// the scale counts as 1, a bad width as 380, a bad room as 0.
struct SideSplit { float sidePx = 0.0f, splitW = 0.0f, sideW100 = 0.0f; };
/// The Behavior Tree window uses the same with its own numbers: 360 px, at least 240, at most 50% (`minW100`, `maxFrac`, `defW100`).
inline SideSplit LaySideSplit(float sideW100, float availW, float scale, float minW100 = 240.0f, float maxFrac = 0.6f, float defW100 = 380.0f) {
    if (!(scale > 0.0f) || !std::isfinite(scale)) scale = 1.0f;
    if (!(minW100 > 0.0f) || !std::isfinite(minW100)) minW100 = 240.0f;
    if (!(maxFrac > 0.0f) || !std::isfinite(maxFrac)) maxFrac = 0.6f;
    if (!(defW100 > 0.0f) || !std::isfinite(defW100)) defW100 = 380.0f;
    if (!(sideW100 > 0.0f) || !std::isfinite(sideW100)) sideW100 = defW100;
    if (!std::isfinite(availW)) availW = 0.0f;
    SideSplit r;
    const float minPx = minW100 * scale;
    const float px = std::clamp(sideW100 * scale, minPx, std::max(minPx, availW * maxFrac));
    r.sidePx = scale == 1.0f ? px : std::round(px);   // whole pixels when scaled; at 100% exactly the old width
    r.splitW = std::max(8.0f, std::round(8.0f * scale));
    r.sideW100 = r.sidePx / scale;
    return r;
}

/// The x of a line `w` wide centred in `availW` (from the area's left); a line wider than the area starts at its left.
// UI round 12 (audit item 46): a row of buttons that wraps instead of running off the window. True when an item `w` wide still fits
// on the current row: the last item ends at `usedRight`, `gap` comes before the new one, and the row ends at `rightEdge` (half a
// pixel of slack). The first item of a row always fits (usedRight <= 0 means nothing is on the row yet). Bad numbers: it fits.
inline bool FitsOnRow(float usedRight, float gap, float w, float rightEdge) {
    if (!std::isfinite(usedRight) || !std::isfinite(gap) || !std::isfinite(w) || !std::isfinite(rightEdge)) return true;
    if (usedRight <= 0.0f) return true;
    return usedRight + std::max(0.0f, gap) + std::max(0.0f, w) <= rightEdge + 0.5f;
}
inline float CentredX(float availW, float w) { return std::max(0.0f, (availW - w) * 0.5f); }

// ---- Maximize the viewport ------------------------------------------------------------------------

/// Shift+Space: the Scene fills the editor; pressing it again brings the previous panels back. This holds what
/// to bring back. `layoutIni` is the saved panel arrangement, `open` the panels that were open.
struct MaximizeState {
    bool on = false;
    std::string layoutIni;
    std::vector<std::string> open;
    std::string layoutName;
};
/// Enter: remember the current layout. Returns false (and changes nothing) if already maximized.
inline bool EnterMaximize(MaximizeState& s, const std::string& ini, const std::vector<std::string>& open, const std::string& name) {
    if (s.on) return false;
    s.on = true; s.layoutIni = ini; s.open = open; s.layoutName = name;
    return true;
}
/// Leave: hands back what was remembered and clears it. Returns false if not maximized.
inline bool LeaveMaximize(MaximizeState& s, std::string& ini, std::vector<std::string>& open, std::string& name) {
    if (!s.on) return false;
    ini = std::move(s.layoutIni); open = std::move(s.open); name = std::move(s.layoutName);
    s = MaximizeState{};
    return true;
}

// ---- View preferences (okay_settings.txt) ------------------------------------------------------

struct ViewPrefs {
    bool camHud = false;            // the camera readout overlay (off until switched on in the Scene view menu)
    bool camHudCollapsed = false;   // shrunk to its title line
    int camHudCorner = (int)Corner::TopRight;
    int camHudOpacityPct = 60;      // 20..100
    bool statsLine = true;          // the "3D | 5 objects | 25 FPS" line at the top left
    bool showNames = true;          // names beside the selected object, cameras and lights
    bool toolbarLabels = false;     // Scene view toolbar: icon + text
    int scriptDensity = 1;          // Visual Script + Script editor spacing: 0 Compact, 1 Comfortable, 2 Spacious (ScriptingDensity.hpp)
    bool modelingMirror = true;     // simple Modeling view: edits are mirrored left to right while editing (one switch)
    int modelingRecent[4] = {0, 0, 0, 0};   // simple Modeling view: the last four tools used (stable codes, see ModelingEasy.hpp)
    int modelingSidebar = 0;        // Modeling window page list: 0 = open (auto-fold when narrow), 1 = folded by choice, 2 = open by choice
    int projectColumns = 2;         // Project panel layout: 1 = one column (folders open in place), 2 = two columns (tree + contents); see ProjectLayout.hpp
    int layoutPreset = 0;           // the built-in layout on screen when the editor closed (-1 = a saved or custom arrangement)
    bool technicalNames = false;    // Inspector and Add Part show the engine's own names (Rigidbody3D) instead of the plain ones (okay/Scene/DisplayNames.hpp)

    /// One "key value" line of the settings file. False when the key is not one of these.
    bool Apply(const std::string& k, int v) {
        if (k == "showcamhud")         { camHud = v != 0; return true; }
        if (k == "camhudcollapsed")    { camHudCollapsed = v != 0; return true; }
        if (k == "camhudcorner")       { camHudCorner = ClampCorner(v); return true; }
        if (k == "camhudopacity")      { camHudOpacityPct = v < 20 ? 20 : (v > 100 ? 100 : v); return true; }
        if (k == "statsline")          { statsLine = v != 0; return true; }
        if (k == "shownames")          { showNames = v != 0; return true; }
        if (k == "toolbarlabels")      { toolbarLabels = v != 0; return true; }
        if (k == "density")            return true;   // old settings files: the Density choice is gone (one look); read and ignored
        if (k == "scriptdensity")      { scriptDensity = v <= 0 ? 0 : (v >= 2 ? 2 : v); return true; }
        if (k == "modelingmirror")     { modelingMirror = v != 0; return true; }
        if (k.size() == 15 && k.compare(0, 14, "modelingrecent") == 0 && k[14] >= '0' && k[14] <= '3') { modelingRecent[k[14] - '0'] = v < 0 ? 0 : v; return true; }
        if (k == "modelingsidebarfolded") { modelingSidebar = (v >= 0 && v <= 2) ? v : 0; return true; }
        if (k == "modelingadvanced")   return true;   // old settings files: the Advanced switch is gone; the value is read and ignored
        if (k == "projectcolumns")     { projectColumns = v == 1 ? 1 : 2; return true; }
        if (k == "layoutpreset")       { layoutPreset = v < -1 ? -1 : (v > 99 ? 99 : v); return true; }
        if (k == "technicalnames")     { technicalNames = v != 0; return true; }
        return false;
    }
    /// The settings lines for all of these.
    std::string Write() const {
        std::ostringstream o;
        o << "showcamhud " << (camHud ? 1 : 0) << "\n"
          << "camhudcollapsed " << (camHudCollapsed ? 1 : 0) << "\n"
          << "camhudcorner " << camHudCorner << "\n"
          << "camhudopacity " << camHudOpacityPct << "\n"
          << "statsline " << (statsLine ? 1 : 0) << "\n"
          << "shownames " << (showNames ? 1 : 0) << "\n"
          << "toolbarlabels " << (toolbarLabels ? 1 : 0) << "\n"
          << "scriptdensity " << scriptDensity << "\n"
          << "modelingmirror " << (modelingMirror ? 1 : 0) << "\n"
          << "modelingrecent0 " << modelingRecent[0] << "\nmodelingrecent1 " << modelingRecent[1] << "\nmodelingrecent2 " << modelingRecent[2] << "\nmodelingrecent3 " << modelingRecent[3] << "\n"
          << "modelingsidebarfolded " << modelingSidebar << "\n"
          << "projectcolumns " << projectColumns << "\n"
          << "layoutpreset " << layoutPreset << "\n"
          << "technicalnames " << (technicalNames ? 1 : 0) << "\n";
        return o.str();
    }
    /// Read a whole settings text, picking out the keys that are ours.
    static ViewPrefs Parse(const std::string& text) {
        ViewPrefs p; std::istringstream in(text); std::string k; int v;
        while (in >> k >> v) p.Apply(k, v);
        return p;
    }
};

} // namespace okay::edlayout
