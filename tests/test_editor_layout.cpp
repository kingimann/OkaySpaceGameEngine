#include <algorithm>
#include "test_framework.hpp"
#include "EditorLayoutMath.hpp"
#include "HierarchyPanelModel.hpp"   // shared/: the Hierarchy row marks and their sizes at a UI scale
#include "okay/UI/OkayUITabFit.hpp"    // okayui/include: dock tabs that show their icon only when the title does not fit
#include "okay/UI/OkayUIWindowFit.hpp" // okayui/include: a window that opens is held inside the editor window (audit item 27)
#include "okay/UI/OkayUIPopupFit.hpp"  // okayui/include: right-click menu rows and a popup taller than the display (audit item 29)
#include "ScriptIdeRows.hpp"          // shared/: the Script Editor's menu row, tabs and status line (audit item 40)
#include "AppearanceLayout.hpp"        // shared/: Edit > Appearance's cards and option rows at a UI scale (audit item 37)
#include <cmath>
#include <string>
#include <vector>

// The editor's layout maths: overlay anchoring, label placement and fading, the editor's and the Inspector's spacing,
// toolbar planning, maximize bookkeeping and the view preferences file.
using namespace okay::edlayout;

int main() {
    RUN_SUITE("editor_layout");

    const Rc canvas = MakeRc(0, 0, 800, 600);

    {   // Overlays: each corner, margin respected.
        const Pt sz{180, 100};
        auto tl = PlaceOverlay(canvas, sz, Corner::TopLeft, 8, {});
        CHECK(tl.visible && !tl.moved);
        CHECK_NEAR(tl.rect.x0, 8, 1e-4); CHECK_NEAR(tl.rect.y0, 8, 1e-4);
        auto tr = PlaceOverlay(canvas, sz, Corner::TopRight, 8, {});
        CHECK_NEAR(tr.rect.x1, 792, 1e-4); CHECK_NEAR(tr.rect.y0, 8, 1e-4);
        auto bl = PlaceOverlay(canvas, sz, Corner::BottomLeft, 8, {});
        CHECK_NEAR(bl.rect.x0, 8, 1e-4); CHECK_NEAR(bl.rect.y1, 592, 1e-4);
        auto br = PlaceOverlay(canvas, sz, Corner::BottomRight, 8, {});
        CHECK_NEAR(br.rect.x1, 792, 1e-4); CHECK_NEAR(br.rect.y1, 592, 1e-4);
    }
    {   // The stats line keeps off the scene's own UI text: an example's instruction text at the top left sent it
        // to the bottom left (it used to be drawn straight over the instructions).
        const Pt line{260, 22};
        const Rc top = PlaceStatsLine(canvas, line, 4, 3, 6, {});
        CHECK_NEAR(top.x0, 4, 1e-4); CHECK_NEAR(top.y0, 3, 1e-4);                        // nothing there: top left
        const Rc instructions = MakeRc(18, 16, 420, 110);
        const Rc moved = PlaceStatsLine(canvas, line, 4, 3, 6, {instructions});
        CHECK_NEAR(moved.x0, 4, 1e-4); CHECK_NEAR(moved.y1, 594, 1e-4);                  // bottom left
        CHECK(!Overlaps(moved, instructions));
        const Rc fullScreen = MakeRc(0, 0, 800, 600);                                    // a panel over everything: no better spot
        const Rc stay = PlaceStatsLine(canvas, line, 4, 3, 6, {fullScreen});
        CHECK_NEAR(stay.y0, 3, 1e-4);
        const Rc footer = MakeRc(0, 560, 800, 40);                                       // text at both corners: the one covered less
        const Rc less = PlaceStatsLine(canvas, line, 4, 3, 6, {instructions, footer});
        CHECK_NEAR(less.y0, 3, 1e-4);                                                    // the footer covers all of the bottom spot
        const Rc tiny = PlaceStatsLine(MakeRc(0, 0, 400, 40), line, 4, 3, 6, {instructions});   // too short for a second spot
        CHECK_NEAR(tiny.y0, 3, 1e-4);
        const Rc unrelated = MakeRc(500, 300, 100, 50);                                  // UI elsewhere does not move it
        CHECK_NEAR(PlaceStatsLine(canvas, line, 4, 3, 6, {unrelated}).y0, 3, 1e-4);
    }
    {   // The Game view's readout block over examples/own_wav, as in the editor screenshots: a 560 x 454 view at 432,222,
        // the scene's instruction panel (dark background, text inside) across the top from 450,238 to the right edge,
        // 150 high. In edit mode ("560 x 454 px" + "Edit mode - press Play to run") and in play mode (the readout +
        // the PLAYING pill and the FPS label) the block goes to the bottom left, clear of the panel and of the cursor hint.
        const Rc view = MakeRc(432, 222, 560, 454);
        const Rc panel = MakeRc(450, 238, 542, 150);
        const float lh = 17.0f;
        for (const Pt block : {Pt{206, 2 * lh + 8}, Pt{210, 2 * lh + 15}}) {   // edit mode, play mode
            const float dy = GameViewLabelShift(view, block, 0, 0, lh, {panel});
            const Rc at = MakeRc(view.x0 + 3, view.y0 + 2 + dy, block.x, block.y);
            CHECK(dy > 0.0f);
            CHECK(!Overlaps(at, panel));
            CHECK(at.y1 <= view.y1 - (6 + lh + 16) + 1e-3f);                   // above the centred cursor hint
            CHECK(at.y0 >= view.y0);
            CHECK_NEAR(GameViewLabelShift(view, block, 0, 0, lh, {}), 0, 1e-4);   // nothing there: it stays at the top
        }
        // On an emulated phone (notch and rounded corners) both spots move in by the insets.
        const float dyDev = GameViewLabelShift(view, Pt{206, 2 * lh + 8}, 20, 30, lh, {panel});
        CHECK(dyDev > 0.0f);
        CHECK(view.y0 + 2 + 30 + dyDev + 2 * lh + 8 <= view.y1 - (6 + lh + 16 + 30) + 1e-3f);
    }
    {   // The stats line at the top left: the camera readout steps below it (the reported collision).
        const Rc statsLine = MakeRc(8, 6, 300, 18);
        auto p = PlaceOverlay(canvas, Pt{188, 100}, Corner::TopLeft, 8, {statsLine});
        CHECK(p.visible && p.moved);
        CHECK(!Overlaps(p.rect, statsLine));
        CHECK(p.rect.y0 >= statsLine.y1);
        // Bottom anchored overlays step UP past a rectangle instead.
        const Rc preview = MakeRc(500, 450, 290, 140);
        auto b = PlaceOverlay(canvas, Pt{188, 100}, Corner::BottomRight, 8, {preview});
        CHECK(b.moved && !Overlaps(b.rect, preview) && b.rect.y1 <= preview.y0);
        // Two rectangles stacked: still clear of both.
        const Rc second = MakeRc(8, 26, 400, 20);
        auto c = PlaceOverlay(canvas, Pt{188, 100}, Corner::TopLeft, 8, {statsLine, second});
        CHECK(c.visible && !Overlaps(c.rect, statsLine) && !Overlaps(c.rect, second));
        // No room left: hidden, never drawn over the thing to avoid.
        auto d = PlaceOverlay(MakeRc(0, 0, 200, 120), Pt{188, 100}, Corner::TopLeft, 8, {statsLine});
        CHECK(!d.visible);
        auto e = PlaceOverlay(MakeRc(0, 0, 100, 100), Pt{188, 100}, Corner::TopLeft, 8, {});
        CHECK(!e.visible);
        // A collapsed overlay (one line) fits where the full one did not.
        auto f = PlaceOverlay(MakeRc(0, 0, 200, 120), Pt{188, 20}, Corner::TopLeft, 8, {statsLine});
        CHECK(f.visible);
    }

    {   // Labels: one alone takes the nearest spot (right of the anchor) and clears the keep-out disc.
        LabelReq q; q.anchor = {400, 300}; q.size = {80, 14}; q.keepOut = 40; q.priority = 1;
        auto r = PlaceLabels({q}, canvas, {});
        CHECK(r.size() == 1 && r[0].visible && r[0].alpha == 1.0f && r[0].scale == 1.0f);
        CHECK(r[0].rect.x0 >= 400 + 40);
        CHECK(Inside(canvas, r[0].rect));
    }
    {   // Name label vs gizmo hint at the same anchor: they must not overlap each other, and stay out of the gizmo.
        LabelReq name; name.anchor = {400, 300}; name.size = {70, 14}; name.keepOut = 50; name.priority = 10;
        LabelReq hint = name; hint.size = {160, 14}; hint.priority = 5;
        auto r = PlaceLabels({hint, name}, canvas, {});    // deliberately out of priority order
        CHECK(r[0].visible && r[1].visible);
        CHECK(!Overlaps(r[0].rect, r[1].rect));
        const Rc disc = MakeRc(350, 250, 100, 100);
        CHECK(!Overlaps(r[0].rect, disc) && !Overlaps(r[1].rect, disc));
        // The higher priority one took the nearest (right-hand) spot.
        CHECK(r[1].rect.x0 >= 450 && r[1].rect.x0 < r[0].rect.x0 + 1e-3 + 400);
    }
    {   // An obstacle (the HUD box) where the label would go: it moves, never overlaps it.
        LabelReq q; q.anchor = {100, 20}; q.size = {90, 14}; q.keepOut = 12; q.priority = 1;
        const Rc hud = MakeRc(8, 6, 300, 18);
        auto r = PlaceLabels({q}, canvas, {hud});
        CHECK(r[0].visible && !Overlaps(r[0].rect, hud));
    }
    {   // Near the canvas edge: clamped inside.
        LabelReq q; q.anchor = {795, 595}; q.size = {90, 14}; q.keepOut = 10; q.priority = 1;
        auto r = PlaceLabels({q}, canvas, {});
        CHECK(r[0].visible && Inside(canvas, r[0].rect));
    }
    {   // Crowded: many labels on one spot. Some hide or fade, none that stay visible at full strength overlap.
        std::vector<LabelReq> qs;
        for (int i = 0; i < 12; ++i) { LabelReq q; q.anchor = {400.0f + i, 300.0f}; q.size = {90, 14}; q.keepOut = 6; q.priority = 12 - i; qs.push_back(q); }
        auto r = PlaceLabels(qs, canvas, {});
        int shown = 0, dimmed = 0, hidden = 0;
        for (auto& p : r) { if (!p.visible) ++hidden; else { ++shown; if (p.alpha < 1.0f || p.scale < 1.0f) ++dimmed; } }
        CHECK(shown >= 4);
        CHECK(hidden + dimmed > 0);
        for (std::size_t i = 0; i < r.size(); ++i)
            for (std::size_t j = i + 1; j < r.size(); ++j)
                if (r[i].visible && r[j].visible && r[i].alpha == 1.0f && r[j].alpha == 1.0f)
                    CHECK(!Overlaps(r[i].rect, r[j].rect));
        // The first (highest priority) got the nearest spot, at full strength.
        CHECK(r[0].visible && r[0].alpha == 1.0f);
    }
    {   // Determinism: the same input twice gives the same boxes.
        LabelReq q; q.anchor = {300, 200}; q.size = {60, 14}; q.keepOut = 20; q.priority = 3;
        auto a = PlaceLabels({q, q}, canvas, {}); auto b = PlaceLabels({q, q}, canvas, {});
        CHECK(a[1].rect.x0 == b[1].rect.x0 && a[1].rect.y0 == b[1].rect.y0);
    }
    {   // SegmentHitsRect: a line through the box, one that misses, one that only reaches it with the pad, a single
        // point, and a line lying wholly inside.
        const Rc b = MakeRc(100, 100, 50, 20);
        CHECK(SegmentHitsRect({50, 110}, {200, 110}, b));            // straight through
        CHECK(SegmentHitsRect({90, 90}, {160, 130}, b));             // diagonal through
        CHECK(!SegmentHitsRect({50, 90}, {200, 90}, b));             // passes above
        CHECK(!SegmentHitsRect({90, 140}, {160, 125}, b));           // passes below, sloping
        CHECK(!SegmentHitsRect({50, 50}, {95, 95}, b));              // stops short of the corner
        CHECK(SegmentHitsRect({50, 95}, {200, 95}, b, 6));           // 5 px above: inside a 6 px pad
        CHECK(!SegmentHitsRect({50, 93}, {200, 93}, b, 6));          // 7 px above: outside it
        CHECK(SegmentHitsRect({120, 110}, {120, 110}, b));           // a point inside
        CHECK(!SegmentHitsRect({170, 110}, {170, 110}, b, 4));       // a point 20 px to the right
        CHECK(SegmentHitsRect({110, 105}, {140, 115}, b));           // wholly inside
        CHECK(SegmentHitsRect({200, 110}, {50, 110}, b));            // direction does not matter
    }
    {   // The bug: the selected cube A's name was drawn about 155 px to its right, on the next cube B, because it was
        // placed outside the whole gizmo circle. The numbers are from that screenshot (1200 x 850 view): A's outline,
        // its move gizmo's arms (up, right, down-left), and B beside it.
        const Rc view = MakeRc(0, 0, 1200, 850);
        LabelReq q; q.anchor = {810, 510}; q.size = {16, 18}; q.keepOut = 126; q.priority = 100;
        q.hasBody = true; q.body = Rc{775, 478, 848, 548};
        q.avoid = {Seg{{810, 510}, {810, 510}}, Seg{{810, 510}, {805, 380}}, Seg{{810, 510}, {918, 535}}, Seg{{810, 510}, {716, 548}}};
        q.avoidPad = 11;
        const Rc cubeB = Rc{900, 500, 985, 580};
        auto r = PlaceLabels({q}, view, {});
        CHECK(r[0].visible && r[0].alpha == 1.0f && !r[0].leader);
        const Rc& L = r[0].rect;
        CHECK(L.y1 <= q.body.y0 + 1e-3);                              // just above A ...
        CHECK(q.body.y0 - L.y1 <= 4.0f);                              // ... touching distance, not floating away
        CHECK(L.x1 > q.body.x0 && L.x0 < q.body.x1);                  // over A, not beside it
        CHECK(!Overlaps(L, cubeB));                                   // and not on B
        for (const Seg& sg : q.avoid) CHECK(!SegmentHitsRect(sg.a, sg.b, L, q.avoidPad));   // off every handle
        // Without the outline (the old way) the same name lands a gizmo's length to the right: on B.
        LabelReq old = q; old.hasBody = false;
        CHECK(Overlaps(PlaceLabels({old}, view, {})[0].rect, cubeB));
    }
    {   // No gizmo (it is turned off, or mesh edit is on): the name goes straight above the middle of the object.
        LabelReq q; q.anchor = {400, 300}; q.size = {40, 14}; q.keepOut = 6; q.priority = 100;
        q.hasBody = true; q.body = Rc{360, 260, 440, 340};
        auto r = PlaceLabels({q}, canvas, {});
        const Rc& L = r[0].rect;
        CHECK_NEAR((L.x0 + L.x1) * 0.5f, 400, 1e-3);
        CHECK_NEAR(L.y1, 258, 1e-3);                                  // 2 px pad above the top edge
    }
    {   // An object at the top of the view: the name has no room above, so it sits on the object's top edge, inside
        // the view, not pushed off to the side.
        LabelReq q; q.anchor = {400, 40}; q.size = {40, 14}; q.keepOut = 6; q.priority = 100;
        q.hasBody = true; q.body = Rc{360, 2, 440, 80};
        auto r = PlaceLabels({q}, canvas, {});
        const Rc& L = r[0].rect;
        CHECK(Inside(canvas, L));
        CHECK(L.x1 > q.body.x0 && L.x0 < q.body.x1 && L.y0 < q.body.y1);
    }
    {   // Rotate gizmo: rings round the object. The name keeps off the ring lines and stays near the object.
        LabelReq q; q.anchor = {400, 300}; q.size = {40, 14}; q.keepOut = 96; q.priority = 100;
        q.hasBody = true; q.body = Rc{370, 270, 430, 330}; q.avoidPad = 8;
        for (float rad : {60.0f, 72.0f}) {
            Pt prev{400 + rad, 300};
            for (int k = 1; k <= 32; ++k) {
                const float a = k / 32.0f * 6.2831853f;
                const Pt cur{400 + rad * std::cos(a), 300 + rad * std::sin(a)};
                q.avoid.push_back(Seg{prev, cur}); prev = cur;
            }
        }
        auto r = PlaceLabels({q}, canvas, {});
        CHECK(r[0].visible && r[0].alpha == 1.0f);
        for (const Seg& sg : q.avoid) CHECK(!SegmentHitsRect(sg.a, sg.b, r[0].rect, q.avoidPad));
        CHECK(RectGap(r[0].rect, q.body) <= 4.0f);                    // inside the rings, by the object
    }
    {   // Rotate gizmo round a SMALL object (rings much wider than the object, no room for the name inside them): the
        // name goes up above the rings, still over its object, not off to the side onto whatever is next to it.
        LabelReq q; q.anchor = {400, 300}; q.size = {70, 14}; q.keepOut = 40; q.priority = 100;
        q.hasBody = true; q.body = Rc{392, 292, 408, 308}; q.avoidPad = 8;
        for (float rad : {34.0f, 41.0f}) {
            Pt prev{400 + rad, 300};
            for (int k = 1; k <= 32; ++k) {
                const float a = k / 32.0f * 6.2831853f;
                const Pt cur{400 + rad * std::cos(a), 300 + rad * std::sin(a)};
                q.avoid.push_back(Seg{prev, cur}); prev = cur;
            }
        }
        auto r = PlaceLabels({q}, canvas, {});
        const Rc& L = r[0].rect;
        CHECK(r[0].visible && r[0].alpha == 1.0f);
        for (const Seg& sg : q.avoid) CHECK(!SegmentHitsRect(sg.a, sg.b, L, q.avoidPad));
        CHECK(L.y1 <= 300 - 41);                                      // above the outer ring
        CHECK(L.x1 > q.body.x0 && L.x0 < q.body.x1);                  // straight above the object
    }
    {   // A name label still keeps off the stats line and the other names when it has an outline.
        LabelReq q; q.anchor = {100, 60}; q.size = {40, 14}; q.keepOut = 6; q.priority = 100;
        q.hasBody = true; q.body = Rc{80, 40, 120, 80};
        const Rc hud = MakeRc(0, 0, 300, 40);                         // covers every spot above the object
        auto r = PlaceLabels({q}, canvas, {hud});
        CHECK(r[0].visible && !Overlaps(r[0].rect, hud));
        CHECK(RectGap(r[0].rect, q.body) <= 4.0f);
    }
    {   // Crowd fade: 1 when roomy, 0.35 floor when packed, falling in between.
        CHECK(CrowdFade(1, 100) == 1.0f);
        CHECK(CrowdFade(5, 480000) == 1.0f);
        CHECK_NEAR(CrowdFade(500, 480000), 0.35f, 1e-4);
        const float mid = CrowdFade(100, 480000);
        CHECK(mid > 0.35f && mid < 1.0f);
        CHECK(CrowdFade(60, 480000) >= CrowdFade(100, 480000));
    }

    {   // The Inspector's spacing (one look, UI round 5): 34 px rows and 10 px gaps at 100%, scaled with the UI scale.
        const auto k = ComputeInspectorMetrics(1.0f, 21.0f, 560.0f);
        CHECK_NEAR(k.rowHeight, 34.0f, 1.01);   // 34, or 35 when the text's height is odd (whole-pixel padding)
        CHECK_NEAR(ComputeInspectorMetrics(1.0f, 20.0f, 560.0f).rowHeight, 34.0f, 1e-4);
        CHECK_NEAR(k.rowHeight, 21.0f + k.framePadding.y * 2, 1e-4);
        CHECK_NEAR(k.itemSpacing.y, 10.0f, 1e-4);
        CHECK(k.innerSpacing.x >= 8.0f);            // a clear gap between the X / Y / Z boxes
        CHECK(k.sectionGap >= 12.0f);
        // Roomier than the old Compact numbers it replaces (rows text + 8, 5 px gaps, 3 px between components).
        CHECK(k.rowHeight >= 21.0f + 8.0f + 4.0f && k.itemSpacing.y > 5.0f && k.sectionGap > 3.0f);
        // Scaling follows the UI scale, in whole pixels.
        const auto k2 = ComputeInspectorMetrics(2.0f, 42.0f, 1120.0f);
        CHECK_NEAR(k2.itemSpacing.y, k.itemSpacing.y * 2, 1e-3);
        CHECK_NEAR(k2.rowHeight, 68.0f, 1.01);   // 34 px at 100%, doubled (whole-pixel padding round any text height)
        const auto k15 = ComputeInspectorMetrics(1.5f, 31.5f, 840.0f);
        CHECK(k15.framePadding.y == std::round(k15.framePadding.y) && k15.itemSpacing.y == std::round(k15.itemSpacing.y));
        // Label column: 36% of the width between 100 and 170 px; the value takes the rest.
        CHECK(!k.stacked && k.labelWidth >= 100.0f && k.labelWidth <= 170.0f);
        CHECK_NEAR(k.valueWidth + k.labelWidth + k.innerSpacing.x, 560.0f, 1e-2);
        const auto wide = ComputeInspectorMetrics(1.0f, 21.0f, 900.0f);
        CHECK_NEAR(wide.labelWidth, 170.0f, 1e-4);   // capped: a wide panel gives its room to the values
        CHECK(wide.valueWidth > 700.0f);
        // 440 px panel (content ~ 400): still two readable columns.
        const auto n = ComputeInspectorMetrics(1.0f, 21.0f, 400.0f);
        CHECK(!n.stacked && n.labelWidth >= 100.0f && n.valueWidth >= 120.0f);
        // Narrower than both minimums: the value gets everything.
        const auto t = ComputeInspectorMetrics(1.0f, 21.0f, 200.0f);
        CHECK(t.stacked && t.valueWidth == 200.0f);
        // Every width keeps value <= width, labels never negative, the two columns and the gap fill the width.
        for (float w = 50; w < 1500; w += 37) {
            auto m = ComputeInspectorMetrics(1.0f, 21.0f, w);
            CHECK(m.valueWidth <= w + 1e-3f && m.labelWidth >= 0.0f);
            if (!m.stacked) CHECK_NEAR(m.valueWidth + m.labelWidth + m.innerSpacing.x, w, 1e-2);
        }
        // a bad scale counts as 1
        CHECK_NEAR(ComputeInspectorMetrics(std::nanf(""), 20.0f, 560.0f).rowHeight, 34.0f, 1e-4);
    }
    {   // The editor's spacing scale: 4 px steps times the UI scale, whole pixels; rows, tabs and lists sized round the text.
        CHECK(SpaceStep(1, 1.0f) == 4.0f && SpaceStep(4, 1.0f) == 16.0f && SpaceStep(3, 1.5f) == 18.0f && SpaceStep(0, 1.0f) == 0.0f);
        CHECK(SpaceStep(2, -1.0f) == 8.0f && SpaceStep(1, 0.1f) == 1.0f);
        const auto e = ComputeEditorSpacing(1.0f, 21.0f);
        CHECK_NEAR(e.rowHeight, 32.0f, 1.01);
        CHECK_NEAR(e.tabPadding.y * 2.0f + 21.0f, e.tabStripHeight, 1.01);   // the strip is 40 px
        CHECK(e.tabStripHeight == 40.0f && e.windowPadding == 16.0f && e.tabGap > 0.0f && e.tabInset > 0.0f);
        CHECK(e.themeSpacing > 1.0f);
        CHECK(e.listRowPadY * 2.0f + 21.0f >= 30.0f);
        // a tab: room round the icon and the name, a close box narrower than the old 0.7 x strip (28 px) so four tabs fit a 590 px strip
        CHECK(e.tabIconInset >= 8.0f && e.tabIconGap >= 8.0f && e.tabRightPad >= 8.0f);
        CHECK(e.tabCloseWidth == 24.0f && e.tabCloseWidth < e.tabStripHeight * 0.7f);
        const auto e15 = ComputeEditorSpacing(1.5f, 31.5f);
        CHECK(e15.tabStripHeight == 60.0f && e15.windowPadding == 18.0f);   // padding grows slower than the text: narrow panels keep room for names
        CHECK_NEAR(e15.themeSpacing, e.themeSpacing * 1.5f, 1e-4);
        CHECK(e15.framePadding.y >= e.framePadding.y);
        // big text never gets less than one step of padding
        const auto big = ComputeEditorSpacing(1.0f, 60.0f);
        CHECK(big.framePadding.y >= 4.0f && big.listRowPadY >= 4.0f && big.tabPadding.y >= 4.0f);
    }

    {   // Toolbar: three groups of icons. Wide: every label. Tighter: labels on the leading tools only. Tighter: none.
        // Narrowest: the last tools move into the overflow menu.
        std::vector<ToolbarItem> it = {
            {28, 90, 0}, {28, 100, 0}, {28, 80, 0},   // move rotate scale
            {28, 70, 1}, {28, 70, 1},                // space snap
            {28, 60, 2}};                            // frame
        auto wide = PlanToolbar(it, 900, true, 2, 10, 40);
        CHECK(wide.labels() && wide.labelCount == 6 && wide.overflowed == 0);
        CHECK(wide.dividerBefore[3] && wide.dividerBefore[5] && !wide.dividerBefore[1]);
        // All labels = 90+100+80+70+70+60 + 6 gaps/dividers (2+2+10+2+10) = 506; icons = 168 + 26 = 194.
        auto part = PlanToolbar(it, 400, true, 2, 10, 40);   // room 360: three labels fit (90+100+80+28*3+... ), not six
        CHECK(part.labels() && part.labelCount > 0 && part.labelCount < 6 && part.overflowed == 0);
        auto none = PlanToolbar(it, 240, true, 2, 10, 40);   // room 200: only bare icons (194) fit
        CHECK(!none.labels() && none.overflowed == 0);
        auto off = PlanToolbar(it, 150, false, 2, 10, 40);   // even the icons do not
        CHECK(off.overflowed > 0 && off.shown[0] && !off.shown.back());
        CHECK(off.used <= 150 - 40 + 1e-3);
        // The Game view toolbar (2.903.8.27 was cut off at the right): its switches and the play state are planned with
        // labels off; in a narrow view the last ones go into the "..." menu and the shown ones always fit the row.
        {
            std::vector<ToolbarItem> game = {{150, 150, 0}, {90, 90, 0}, {100, 100, 0}, {80, 80, 0}};   // capture, stats+..., physics, state
            for (float a : {120.0f, 260.0f, 400.0f, 520.0f, 900.0f}) {
                const ToolbarPlan gp = PlanToolbar(game, a, false, 8, 8, 30);
                CHECK(gp.used <= a - 30 + 1e-3f);
                CHECK(gp.overflowed == (int)std::count(gp.shown.begin(), gp.shown.end(), false));
                for (std::size_t k = 1; k < game.size(); ++k) if (gp.shown[k]) CHECK(gp.shown[k - 1]);   // only the tail moves
            }
            CHECK(PlanToolbar(game, 900, false, 8, 8, 30).overflowed == 0);
            CHECK(PlanToolbar(game, 260, false, 8, 8, 30).overflowed > 0);
        }
        // Labels switched off: never label.
        CHECK(!PlanToolbar(it, 900, false, 2, 10, 40).labels());
        // More room never means fewer labels.
        int prev = 0;
        for (float a = 100; a < 1000; a += 10) {
            auto pl = PlanToolbar(it, a, true, 2, 10, 40);
            CHECK(pl.labelCount >= prev);
            prev = pl.labelCount;
            CHECK(pl.used <= (a - 40) + 1e-3 || pl.overflowed == (int)it.size());
        }
        // Shown items always form a prefix (nothing disappears from the middle).
        bool seenHidden = false; for (bool s : off.shown) { if (!s) seenHidden = true; else CHECK(!seenHidden); }
        CHECK(PlanToolbar({}, 100, true, 2, 10, 40).overflowed == 0);
    }
    {   // the Console's search row (round 10 audit): at 150% in the default layout its tools ran past the panel
        // 150%: a 36 px frame, Clear 36, the category list 192, "..." 36 and their three gaps of 6 stay; three pills 47 each (3 apart)
        // and Collapse 100 may move into the "..." menu
        const float fixedW = 36 + 192 + 36 + 3 * 6, avail = 560, searchMin = 24 * 7;
        const std::vector<ToolbarItem> movable = {{47, 47, 0}, {47, 47, 0}, {47, 47, 0}, {100, 100, 1}};
        const float toolsW = fixedW + 3 * 47 + 2 * 3 + 6 + 100;
        const float oldSearch = std::max(avail - toolsW - 6, 36.0f * 3);   // the old rule: the box never under three frames
        CHECK(oldSearch + 6 + toolsW > avail);                              // ... so the row was wider than the panel
        const SearchRow r = PlanSearchRow(avail, fixedW, movable, 3, 6, searchMin);
        CHECK(r.ownRow && r.searchW == avail && r.tools.overflowed == 0);   // now the box has its own row and the tools fit under it
        CHECK(std::fabs(fixedW + r.tools.used - toolsW) < 0.01f && toolsW <= avail);
        const SearchRow wide = PlanSearchRow(1200, fixedW, movable, 3, 6, searchMin);   // a wide panel: one row, the box takes the rest
        CHECK(!wide.ownRow && wide.tools.overflowed == 0 && std::fabs(wide.searchW + 6 + toolsW - 1200) < 0.01f);
        CHECK(PlanSearchRow(0, fixedW, movable, 3, 6, searchMin).searchW == 0);   // a panel with no room: nothing negative
        // (review) a 400-px Console at 150%: the tools did not fit the row under the box either (535 px); the last ones (the error
        // pill, Collapse) go into the "..." menu and the row fits
        const SearchRow narrow = PlanSearchRow(400, fixedW, movable, 3, 6, searchMin);
        CHECK(narrow.ownRow && narrow.tools.overflowed == 2 && fixedW + narrow.tools.used <= 400);
        CHECK(narrow.tools.shown[0] && narrow.tools.shown[1] && !narrow.tools.shown[2] && !narrow.tools.shown[3]);
    }

    {   // Maximize: enter stores, leave returns it exactly, double enter / leave are refused.
        MaximizeState s;
        std::string ini; std::vector<std::string> open; std::string name;
        CHECK(!LeaveMaximize(s, ini, open, name));
        CHECK(EnterMaximize(s, "[Window][Scene]\nPos=0,0\n", {"Scene", "Inspector"}, "Wide"));
        CHECK(s.on && !EnterMaximize(s, "other", {}, "x"));
        CHECK(s.layoutIni.find("Pos=0,0") != std::string::npos);
        CHECK(LeaveMaximize(s, ini, open, name));
        CHECK(ini == "[Window][Scene]\nPos=0,0\n" && open.size() == 2 && open[1] == "Inspector" && name == "Wide");
        CHECK(!s.on && s.layoutIni.empty());
    }

    {   // Preferences: defaults, round-trip, clamps, unknown keys left alone.
        ViewPrefs d;
        CHECK(!d.camHud && d.statsLine && d.showNames && !d.toolbarLabels);
        ViewPrefs p;
        p.camHud = true; p.camHudCollapsed = true; p.camHudCorner = (int)Corner::BottomLeft; p.camHudOpacityPct = 35;
        p.statsLine = false; p.showNames = false; p.toolbarLabels = true;
        ViewPrefs q = ViewPrefs::Parse("settingsver 3\nvsync 1\n" + p.Write() + "theme 1\n");
        CHECK(q.camHud && q.camHudCollapsed && q.camHudCorner == (int)Corner::BottomLeft && q.camHudOpacityPct == 35);
        CHECK(!q.statsLine && !q.showNames && q.toolbarLabels);
        CHECK(p.Write().find("\ndensity ") == std::string::npos && p.Write().rfind("density ", 0) != 0);   // no Density line is written (scriptdensity is the Script Editor's own)
        // An old file's "density" line (the choice is gone) is read and ignored: the lines after it still load.
        ViewPrefs c = ViewPrefs::Parse("density 9\ncamhudcorner 77\ncamhudopacity 5\n");
        CHECK(c.camHudCorner == kCornerCount - 1 && c.camHudOpacityPct == 20);
        c = ViewPrefs::Parse("camhudcorner -3\ndensity -1\ncamhudopacity 900\ndensity 0\n");
        CHECK(c.camHudCorner == 0 && c.camHudOpacityPct == 100);
        CHECK(ViewPrefs().Apply("density", 1));
        // Modeling window: there is no Advanced switch any more. An old saved "modelingadvanced" line is read and ignored:
        // it does not break the lines around it and it is never written back.
        CHECK(ViewPrefs::Parse("modelingadvanced 1\nmodelingmirror 0\ndensity 0\n").modelingMirror == false);
        CHECK(ViewPrefs::Parse("modelingmirror 0\nmodelingadvanced 7\ndensity 0\n").modelingMirror == false);
        CHECK(ViewPrefs::Parse("modelingadvanced 1\n").Write().find("modelingadvanced") == std::string::npos);
        CHECK(d.Write().find("modelingadvanced") == std::string::npos);
        // Simple Modeling view: mirroring is on by default, the last four tools are remembered, junk is ignored.
        CHECK(d.modelingMirror && d.modelingRecent[0] == 0);
        { ViewPrefs m; m.modelingMirror = false; m.modelingRecent[0] = 123; m.modelingRecent[3] = 456;
          ViewPrefs r = ViewPrefs::Parse(m.Write());
          CHECK(!r.modelingMirror && r.modelingRecent[0] == 123 && r.modelingRecent[1] == 0 && r.modelingRecent[3] == 456);
          CHECK(ViewPrefs::Parse("modelingrecent9 5\nmodelingrecent2 -7\n").modelingRecent[2] == 0); }
        // The built-in layout that was on screen comes back; -1 (a custom arrangement) is kept; junk is clamped.
        CHECK(d.layoutPreset == 0);
        CHECK(ViewPrefs::Parse("layoutpreset 3\n").layoutPreset == 3 && ViewPrefs::Parse("layoutpreset -1\n").layoutPreset == -1);
        CHECK(ViewPrefs::Parse("layoutpreset -9\n").layoutPreset == -1 && ViewPrefs::Parse("layoutpreset 4000\n").layoutPreset == 99);
        { ViewPrefs w; w.layoutPreset = 4; CHECK(ViewPrefs::Parse(w.Write()).layoutPreset == 4); }
        ViewPrefs u; CHECK(!u.Apply("vsync", 1) && u.Apply("shownames", 0) && !u.showNames);
        CHECK(std::string(CornerName(1)) == "Top right" && CornerName(9)[0] == '\0');
    }

    {   // The Default layout's bottom row: 22% at 100%, enough for the Console's rows at 125% and 150% (it had no log line left at
        // 1280 x 800), never more than the cap.
        const float dockH = 740.0f;   // a 1280 x 800 window less the menu bar, toolbar and status bar
        CHECK_NEAR(DefaultBottomRatio(dockH, 22.0f), 0.22f, 1e-5);           // 100%: unchanged
        const float r125 = DefaultBottomRatio(dockH, 27.0f), r150 = DefaultBottomRatio(dockH, 33.0f);
        CHECK(r125 * dockH >= 27.0f * 7.0f - 0.01f);
        CHECK(r150 * dockH >= 33.0f * 7.0f - 0.01f);
        CHECK(r150 > r125 && r125 > 0.22f);
        CHECK_NEAR(DefaultBottomRatio(300.0f, 33.0f), 0.42f, 1e-5);          // a short window: capped, the Scene keeps most
        CHECK_NEAR(DefaultBottomRatio(1400.0f, 33.0f), 0.22f, 1e-5);         // a tall window: the usual share is plenty
        CHECK_NEAR(DefaultBottomRatio(0.0f, 22.0f), 0.22f, 1e-5);            // not measured yet
        CHECK_NEAR(DefaultBottomRatio(std::nanf(""), 22.0f), 0.22f, 1e-5);
    }
    {   // Hierarchy row marks: the sizes they always had at 100%, grown with the UI scale at 125% and 150% (they stayed 100% size)
        using namespace okaypanels;
        const HierRowMetrics m1 = HierMetrics(1.0f);
        CHECK(m1.eyeW == kHierEyeW && m1.badgeW == 13.0f && m1.badgeHalfH == 7.0f && m1.badgeGap == 3.0f);
        CHECK(m1.diagFromRight == 48.0f && m1.nameReserve() == 48.0f && m1.diagReserve() == 22.0f);
        const HierRowMetrics m15 = HierMetrics(1.5f);
        CHECK(m15.eyeW == 30.0f && m15.badgeW == 20.0f && m15.diagFromRight == 72.0f);
        CHECK(HierMetrics(1.25f).eyeW == 25.0f);
        CHECK(HierMetrics(std::nanf("")).eyeW == 20.0f && HierMetrics(100.0f).eyeW == 80.0f && HierMetrics(0.0f).eyeW == 10.0f);
        // What is drawn stays in its hot zone: the eye in the last eyeW, the padlock in the eyeW left of it, the problems marker left
        // of the padlock, and the letters left of all three, at every scale.
        struct Box { float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
                     void add(float ax, float ay, float bx, float by) { x0 = std::min({x0, ax, bx}); x1 = std::max({x1, ax, bx}); y0 = std::min({y0, ay, by}); y1 = std::max({y1, ay, by}); } };
        struct RecPen {
            Box b;
            void line(float x0, float y0, float x1, float y1, std::uint32_t, float t) { b.add(x0 - t * 0.5f, y0 - t * 0.5f, x1 + t * 0.5f, y1 + t * 0.5f); }
            void rect(float x0, float y0, float x1, float y1, std::uint32_t, float, float) { b.add(x0, y0, x1, y1); }
            void rectFilled(float x0, float y0, float x1, float y1, std::uint32_t, float) { b.add(x0, y0, x1, y1); }
            void circle(float cx, float cy, float r, std::uint32_t, int, float t) { b.add(cx - r - t * 0.5f, cy - r - t * 0.5f, cx + r + t * 0.5f, cy + r + t * 0.5f); }
            void circleFilled(float cx, float cy, float r, std::uint32_t, int) { b.add(cx - r, cy - r, cx + r, cy + r); }
            void text(float x, float y, std::uint32_t, const char*) { b.add(x, y, x, y); }
        };
        for (float sc : {1.0f, 1.25f, 1.5f, 2.0f}) {
            const HierRowMetrics m = HierMetrics(sc);
            const float x1 = 300.0f, y0 = 100.0f, y1 = 100.0f + 22.0f * sc;
            RecPen eye; HierDrawEye(eye, false, x1, y0, y1, m);
            CHECK(eye.b.x0 >= x1 - m.eyeW && eye.b.x1 <= x1 && eye.b.y0 >= y0 && eye.b.y1 <= y1);
            CHECK(eye.b.x1 - eye.b.x0 >= 10.0f * sc);                                   // it grew with the scale
            RecPen lock; HierDrawLock(lock, true, false, x1, y0, y1, m);
            CHECK(lock.b.x0 >= x1 - 2.0f * m.eyeW && lock.b.x1 <= x1 - m.eyeW && lock.b.y0 >= y0 && lock.b.y1 <= y1);
            RecPen diag; HierDrawDiag(diag, 2, x1 - m.diagFromRight, (y0 + y1) * 0.5f, 4.0f * sc, 16.0f * sc, m);
            CHECK(diag.b.x1 <= x1 - 2.0f * m.eyeW);                                       // clear of the padlock
            RecPen letters; HierDrawBadges(letters, HierBadgeScript | HierBadgeCollider | HierBadgeLight, x1 - 2.0f * m.eyeW, y0, y1, 0.0f, m);
            CHECK(letters.b.x1 <= x1 - 2.0f * m.eyeW && letters.b.y0 >= y0 && letters.b.y1 <= y1);
            CHECK(letters.b.x1 - letters.b.x0 >= 3.0f * m.badgeW + 2.0f * m.badgeGap - 0.01f);
            RecPen cut; HierDrawBadges(cut, HierBadgeScript | HierBadgeCollider | HierBadgeLight, x1 - 2.0f * m.eyeW, y0, y1, x1 - 2.0f * m.eyeW - m.badgeW * 1.5f, m);
            CHECK(cut.b.x0 >= x1 - 2.0f * m.eyeW - m.badgeW * 1.5f);                     // a long name wins: only the letters that fit
        }
    }
    {   // Dock tabs with icons (audit item 9): a strip too narrow for every whole title. Titles are dropped (icon only) until it fits,
        // the one that gives back the most room first; the others keep their whole titles, so no tab ever shows "...".
        using OkayUI::tabfit::FitTabs; using OkayUI::tabfit::TotalWidth;
        // Console, Problems, Project at 150%: padding with icon room 39, close box 25, titles 84 / 96 / 81.
        const float pad = 39.0f, close = 25.0f;
        const std::vector<float> full = {pad * 2 + 84 + close, pad * 2 + 96 + close, pad * 2 + 81 + close};
        const std::vector<float> icon = {pad + close, pad + close, pad + close};
        {   // room for every title: nothing changes
            const auto f = FitTabs(full, icon, 1000.0f);
            CHECK(f.width.size() == 3 && !f.iconOnly[0] && !f.iconOnly[1] && !f.iconOnly[2]);
            CHECK_NEAR(f.width[1], full[1], 1e-4);
        }
        {   // a little short: only the longest title (Problems) goes, the other two stay whole
            const float room = full[0] + full[1] + full[2] - 20.0f;
            const auto f = FitTabs(full, icon, room);
            CHECK(!f.iconOnly[0] && f.iconOnly[1] && !f.iconOnly[2]);
            CHECK_NEAR(f.width[0], full[0], 1e-4); CHECK_NEAR(f.width[2], full[2], 1e-4);
            CHECK_NEAR(f.width[1], pad + close, 1e-4);
            CHECK(TotalWidth(f) <= room + 1e-3f);
        }
        {   // shorter: two go (Problems, then Console, which gives back more than Project); Project keeps its whole title, not cut
            const float room = full[0] + 2 * (pad + close) + 1.0f;
            const auto f = FitTabs(full, icon, room);
            CHECK(f.iconOnly[0] && f.iconOnly[1] && !f.iconOnly[2]);
            CHECK_NEAR(f.width[2], full[2], 1e-4);
            CHECK(TotalWidth(f) <= room + 1e-3f);
        }
        {   // the chosen tab keeps its title (UI round 5): with Problems chosen, Console and Project go instead
            const float room = full[1] + 2 * (pad + close) + 1.0f;
            const auto f = FitTabs(full, icon, room, 1);
            CHECK(f.iconOnly[0] && !f.iconOnly[1] && f.iconOnly[2]);
            CHECK_NEAR(f.width[1], full[1], 1e-4);
            CHECK(TotalWidth(f) <= room + 1e-3f);
            const auto g = FitTabs(full, icon, 3.0f * (pad + close), 1);   // no room for its title beside the icons: round 22, the others
            CHECK(g.iconOnly[0] && !g.iconOnly[1] && g.iconOnly[2]);         // leave the strip and the chosen one shows its name, cut
            CHECK(g.width[0] == 0.0f && g.width[2] == 0.0f); CHECK_NEAR(g.width[1], 3.0f * (pad + close), 1e-3);
        }
        {   // icons only still too wide: every tab is narrower by the same factor and the strip exactly fills the room
            const float room = 2.0f * (pad + close);
            const auto f = FitTabs(full, icon, room);
            CHECK(f.iconOnly[0] && f.iconOnly[1] && f.iconOnly[2]);
            CHECK_NEAR(TotalWidth(f), room, 1e-3);
            CHECK_NEAR(f.width[0], f.width[1], 1e-4);
        }
        {   // equal titles: the one further right goes first (the left of a strip keeps its names)
            const std::vector<float> same = {200.0f, 200.0f};
            const auto f = FitTabs(same, {64.0f, 64.0f}, 300.0f);
            CHECK(!f.iconOnly[0] && f.iconOnly[1]);
        }
        {   // a tab not drawn (width 0) is left alone; a short title that is no wider than its icon is never dropped
            const auto f = FitTabs({0.0f, 150.0f, 60.0f}, {0.0f, 64.0f, 64.0f}, 140.0f);
            CHECK(!f.iconOnly[0] && f.width[0] == 0.0f);
            CHECK(f.iconOnly[1] && !f.iconOnly[2]);
            CHECK(TotalWidth(f) <= 140.0f + 1e-3f);
        }
        {   // the order of the call does not matter to which tab the person clicked: same widths in, same answer out
            const auto a = FitTabs(full, icon, 300.0f), b = FitTabs(full, icon, 300.0f);
            CHECK(a.iconOnly == b.iconOnly);
        }
        {   // UI round 22: icons only still too wide with a chosen tab (the Tall layout's Project strip at 150%, about 175 px): the other
            // tabs leave the strip (width 0) and the chosen one keeps its name, cut to the room (before: three 58 px tabs, too narrow for
            // their icons, so nothing but a close cross showed)
            const auto f = FitTabs(full, icon, 175.0f, 2);
            CHECK(f.width[0] == 0.0f && f.width[1] == 0.0f && f.iconOnly[0] && f.iconOnly[1]);
            CHECK(!f.iconOnly[2]); CHECK_NEAR(f.width[2], 175.0f, 1e-3);
            const auto g = FitTabs(full, icon, full[2] + 64.0f - 1.0f, 2);   // room for the chosen title and almost one icon: the icon goes
            CHECK(!g.iconOnly[2]); CHECK_NEAR(g.width[2], full[2], 1e-3); CHECK(g.width[0] == 0.0f && g.width[1] == 0.0f);
            const auto h = FitTabs(full, icon, full[2] + 64.0f + 1.0f, 2);   // ... and with a little more, Console's icon stays
            CHECK(!h.iconOnly[2] && h.iconOnly[0] && h.width[0] == 64.0f && h.width[1] == 0.0f);
            CHECK(TotalWidth(h) <= full[2] + 65.0f + 1e-3f);
            const auto k = FitTabs(full, icon, 40.0f, 0);   // narrower than one icon: the chosen tab alone, made to fit
            CHECK(k.width[1] == 0.0f && k.width[2] == 0.0f); CHECK_NEAR(TotalWidth(k), 40.0f, 1e-3);
            for (float room = 0.0f; room < 700.0f; room += 7.0f)
                for (std::size_t keep = 0; keep < 3; ++keep) {
                    const auto r = FitTabs(full, icon, room, keep);
                    CHECK(TotalWidth(r) <= room + 1e-3f);
                    CHECK(r.width[keep] > 0.0f || room == 0.0f);   // the chosen tab is always in the strip
                }
        }
        {   // safe with nothing, or no room
            CHECK(FitTabs({}, {}, 100.0f).width.empty());
            const auto f = FitTabs(full, icon, 0.0f);
            CHECK_NEAR(TotalWidth(f), 0.0f, 1e-4);
            const auto g = FitTabs(full, {}, 100.0f);   // no icon widths given: a dropped title leaves a tab of 0, then scaled to the room
            CHECK(TotalWidth(g) <= 100.0f + 1e-3f);
        }
    }
    {   // Empty states (audit item 10): the hint's line breaks, where the block sits, and centring.
        auto mono = [](const std::string& t) { return 7.0f * (float)t.size(); };   // 7 px a letter
        const auto one = WrapWords("No plugins yet", 400.0f, mono);
        CHECK(one.size() == 1 && one[0] == "No plugins yet");
        const auto two = WrapWords("Create one to start or open a scene", 140.0f, mono);   // 20 letters a line at most
        CHECK(two.size() >= 2);
        for (const auto& l : two) CHECK(mono(l) <= 140.0f);
        std::string joined; for (const auto& l : two) joined += (joined.empty() ? "" : " ") + l;
        CHECK(joined == "Create one to start or open a scene");                      // nothing lost, nothing added
        const auto longWord = WrapWords("see okay_settings_for_the_editor.txt now", 70.0f, mono);
        CHECK(longWord.size() == 3 && longWord[1] == "okay_settings_for_the_editor.txt");   // a long word gets its own line, unsplit
        const auto nl = WrapWords("Add one below.\nThen double-click it.", 1000.0f, mono);
        CHECK(nl.size() == 2 && nl[0] == "Add one below." && nl[1] == "Then double-click it.");
        CHECK(WrapWords("", 100.0f, mono).empty());
        CHECK(WrapWords("   ", 100.0f, mono).empty());
        const auto sp = WrapWords("a  b", 1000.0f, mono);                             // double spaces collapse
        CHECK(sp.size() == 1 && sp[0] == "a b");
        // Where the block starts: a third of the way down, but it never runs off the bottom or above the top.
        CHECK_NEAR(EmptyStateTop(600.0f, 100.0f), 204.0f, 1e-3);
        CHECK_NEAR(EmptyStateTop(150.0f, 120.0f), 30.0f, 1e-3);                        // pulled up to fit
        CHECK_NEAR(EmptyStateTop(80.0f, 120.0f), 0.0f, 1e-3);                          // taller than the area: at the top
        CHECK_NEAR(EmptyStateTop(600.0f, 100.0f, false), 0.0f, 1e-3);                  // a list with more under it: at the top
        CHECK_NEAR(EmptyStateTop(-1.0f, 10.0f), 0.0f, 1e-3);
        CHECK_NEAR(EmptyStateTop(std::nanf(""), 10.0f), 0.0f, 1e-3);
        for (float sc : {1.0f, 1.25f, 1.5f, 2.0f}) {                                   // the block always fits a panel that can hold it
            const float h = 400.0f, block = 5.0f * 18.0f * sc;
            const float top = EmptyStateTop(h, block);
            CHECK(top >= 0.0f && top + block <= h + 1e-3f);
        }
        CHECK_NEAR(CentredX(300.0f, 100.0f), 100.0f, 1e-4);
        // Fixed sizes at a UI scale (audit item 6): unchanged at 100%, whole pixels, "automatic" sizes untouched.
        CHECK_NEAR(ScalePx(220.0f, 1.0f), 220.0f, 1e-4);
        CHECK_NEAR(ScalePx(220.0f, 1.25f), 275.0f, 1e-4);
        CHECK_NEAR(ScalePx(220.0f, 1.5f), 330.0f, 1e-4);
        CHECK_NEAR(ScalePx(75.0f, 1.25f), 94.0f, 1e-4);                                // 93.75 rounds to a whole pixel
        CHECK_NEAR(ScalePx(0.0f, 1.5f), 0.0f, 1e-4);                                   // automatic
        CHECK_NEAR(ScalePx(-1.0f, 1.5f), -1.0f, 1e-4);                                 // to the right edge
        CHECK_NEAR(ScalePx(-60.0f, 2.0f), -60.0f, 1e-4);
        CHECK_NEAR(ScalePx(100.0f, 0.0f), 100.0f, 1e-4);                               // no scale yet: as written
        CHECK_NEAR(ScalePx(100.0f, std::nanf("")), 100.0f, 1e-4);
        CHECK_NEAR(ScalePx(0.3f, 1.0f), 1.0f, 1e-4);                                   // never rounds to nothing
        CHECK_NEAR(CentredX(100.0f, 300.0f), 0.0f, 1e-4);                             // wider than the area: from the left
        // The Animator state box's second line (audit item 12a): at 27 for the 100% font, under the name when the name is taller.
        for (float fsz : {13.0f, 15.0f, 18.0f})                                        // 100% fonts (the editor's is 18): 7 + name + 1 <= 27
            CHECK_NEAR(AnimStateSubLineY(1.0f, fsz * 1.05f), 27.0f, 1e-4);
        for (float sc : {1.25f, 1.5f, 2.0f}) {
            for (float z : {0.6f, 1.0f, 1.3f}) {
                const float name = 18.0f * sc * std::clamp(z, 0.55f, 1.3f) * 1.05f;    // as AnimatorWindow.cpp draws it
                const float y = AnimStateSubLineY(z, name);
                CHECK(y >= 7.0f * z + name + 1.0f * z - 1e-3f);                         // never touches the name
                CHECK(y >= 27.0f * z - 1e-3f);                                          // never above where it was
            }
        }
        CHECK_NEAR(AnimStateSubLineY(1.5f, 10.0f), 40.5f, 1e-4);                       // zoomed in: 27 x 1.5
        CHECK_NEAR(AnimStateSubLineY(1.0f, 30.0f), 38.0f, 1e-4);                       // 7 + 30 + 1
        CHECK_NEAR(AnimStateSubLineY(0.0f, 10.0f), 27.0f, 1e-4);                       // a bad zoom counts as 1
        CHECK_NEAR(AnimStateSubLineY(1.0f, std::nanf("")), 27.0f, 1e-4);
        // "To the edge less a room" (audit item 6a): exactly as written at 100%, the room grows with the scale, whole pixels.
        CHECK_NEAR(EdgeLessPx(78.0f, 1.0f), -78.0f, 1e-4);
        CHECK_NEAR(EdgeLessPx(78.0f, 1.25f), -98.0f, 1e-4);                             // 97.5 rounds to a whole pixel
        CHECK_NEAR(EdgeLessPx(78.0f, 1.5f), -117.0f, 1e-4);
        CHECK_NEAR(EdgeLessPx(28.0f, 1.5f), -42.0f, 1e-4);
        CHECK_NEAR(EdgeLessPx(0.0f, 1.5f), -1.0f, 1e-4);                                // no room: to the edge
        CHECK_NEAR(EdgeLessPx(-5.0f, 1.5f), -1.0f, 1e-4);
        CHECK_NEAR(EdgeLessPx(std::nanf(""), 1.5f), -1.0f, 1e-4);
        CHECK_NEAR(EdgeLessPx(40.0f, 0.0f), -40.0f, 1e-4);                             // no scale yet: as written
        for (float sc : {1.0f, 1.25f, 1.5f, 2.0f})                                     // always a negative width (never "automatic")
            for (float room : {12.0f, 28.0f, 90.0f}) CHECK(EdgeLessPx(room, sc) <= -room + 1e-3f);
        // A list row beside a grid row (audit item 12b, the Timeline): its highlight (the box plus half a spacing above and below) is
        // the grid row exactly, at the Timeline's 100%, 125% and 150% row heights and the editor's spacing at each.
        {
            const float rowH[3] = {26.0f, 33.0f, 39.0f}, sp[3] = {8.0f, 10.0f, 12.0f};
            for (int k = 0; k < 3; ++k) {
                const float top = 140.0f;
                for (int i = 0; i < 12; ++i) {
                    const float gridTop = top + (float)i * rowH[k];
                    const RowBox b = ListRowInGrid(gridTop, rowH[k], sp[k]);
                    CHECK_NEAR(b.y - sp[k] * 0.5f, gridTop, 1e-3);                      // the highlight starts at the grid row's top
                    CHECK_NEAR(b.y + b.h + sp[k] * 0.5f, gridTop + rowH[k], 1e-3);     // and ends at its bottom
                    CHECK(b.h >= 1.0f);
                }
            }
            const RowBox tight = ListRowInGrid(0.0f, 6.0f, 20.0f);                       // spacing bigger than the row: shrunk to fit
            CHECK_NEAR(tight.h, 1.0f, 1e-4);
            CHECK_NEAR(tight.y, 2.5f, 1e-4);
            // The Timeline's side columns (round 6): unchanged when the grid keeps its room, shared out evenly when it would not.
            const SideColumns same = FitSideColumns(1216.0f, 268.0f, 400.0f, 405.0f, 180.0f, 16.0f);       // 100% in the usual window
            CHECK_NEAR(same.left, 268.0f, 1e-4); CHECK_NEAR(same.right, 400.0f, 1e-4);
            const SideColumns big = FitSideColumns(1216.0f, 402.0f, 600.0f, 405.0f, 270.0f, 24.0f);        // 150%: 1002 px of sides
            CHECK(big.left < 402.0f && big.right < 600.0f);
            CHECK(1216.0f - 24.0f - big.left - big.right >= 405.0f - 1e-3f);                              // the grid keeps its room
            CHECK_NEAR(big.left / big.right, 402.0f / 600.0f, 0.01);                                        // both give up the same share
            CHECK(big.left == std::floor(big.left) && big.right == std::floor(big.right));
            const SideColumns tiny = FitSideColumns(500.0f, 402.0f, 600.0f, 405.0f, 270.0f, 24.0f);        // never below the floor
            CHECK_NEAR(tiny.left, 270.0f, 1e-4); CHECK_NEAR(tiny.right, 270.0f, 1e-4);
            const SideColumns small = FitSideColumns(500.0f, 100.0f, 120.0f, 405.0f, 270.0f, 24.0f);       // a column under the floor keeps its width
            CHECK_NEAR(small.left, 100.0f, 1e-4); CHECK_NEAR(small.right, 120.0f, 1e-4);
            const SideColumns nan = FitSideColumns(std::nanf(""), 268.0f, 400.0f, 405.0f, 180.0f, 16.0f);
            CHECK_NEAR(nan.left, 268.0f, 1e-4); CHECK_NEAR(nan.right, 400.0f, 1e-4);
            const RowBox bad = ListRowInGrid(10.0f, std::nanf(""), std::nanf(""));
            CHECK(bad.h >= 1.0f && std::isfinite(bad.y));
        }
    }
    {   // OKAY_UI_WINDOW_SIZE (screenshots at 1920 x 1080; EditorLayoutMath.hpp ParseWindowSize)
        using namespace okay::edlayout;
        int w = 0, h = 0;
        CHECK(ParseWindowSize("1920x1080", w, h) && w == 1920 && h == 1080);
        CHECK(ParseWindowSize("1280X800", w, h) && w == 1280 && h == 800);
        CHECK(ParseWindowSize("2560*1440", w, h) && w == 2560 && h == 1440);
        CHECK(ParseWindowSize("100x100", w, h) && w == 640 && h == 480);        // clamped up
        CHECK(ParseWindowSize("99999x99999", w, h) && w == 7680 && h == 4320);  // clamped down
        w = h = 7;
        for (const char* bad : {"", "x", "1920", "1920x", "x1080", "0x1080", "1920x0", "-1920x1080", "1920 x 1080", "1920x1080x2",
                                "abc", "1920x1080 ", "12345678x1080", "1e3x1080"})
            CHECK(!ParseWindowSize(bad, w, h));
        CHECK(!ParseWindowSize(nullptr, w, h));
        CHECK(w == 7 && h == 7);                                                  // a bad value leaves the size alone
    }
    {   // An axis tag in a number box (UI round 8; EditorLayoutMath.hpp TextFitsBox)
        using namespace okay::edlayout;
        CHECK(TextFitsBox(45.0f, 75.0f, 6.0f, 3.0f));            // 100%: "X 1.000" in a 75 px box keeps its tag
        CHECK(!TextFitsBox(68.0f, 66.0f, 9.0f, 4.5f));           // 150%: it does not fit, the tag goes
        CHECK(TextFitsBox(63.0f, 81.0f, 6.0f, 3.0f));            // exactly the room: fits
        CHECK(!TextFitsBox(63.1f, 81.0f, 6.0f, 3.0f));
        CHECK(TextFitsBox(std::nanf(""), 10.0f, 6.0f, 3.0f));   // nothing to measure: kept as before
        CHECK(TextFitsBox(10.0f, 10.0f, std::nanf(""), -4.0f));
    }
    {   // Build Settings' columns and summary (UI round 8, audit item 27; EditorLayoutMath.hpp SplitBuildPanes)
        using namespace okay::edlayout;
        const BuildPaneSplit roomy = SplitBuildPanes(560.0f, 240.0f, 140.0f, 50.0f, 120.0f);    // 100%: the columns keep all but the footer
        CHECK_NEAR(roomy.pane, 320.0f, 1e-4); CHECK_NEAR(roomy.summary, 140.0f, 1e-4);
        const BuildPaneSplit tight = SplitBuildPanes(377.0f, 380.0f, 210.0f, 98.0f, 208.0f);    // 150% in 1280 x 800: no room left
        CHECK_NEAR(tight.summary, 98.0f, 1e-4);                                                  // the summary gave all it could
        CHECK_NEAR(tight.pane, 377.0f - (380.0f - 112.0f), 1e-4);                               // and the columns took it
        CHECK(tight.pane + (380.0f - 210.0f + tight.summary) <= 377.0f + 1e-3f);               // the footer still fits under them
        const BuildPaneSplit some = SplitBuildPanes(500.0f, 400.0f, 140.0f, 50.0f, 120.0f);     // a little short: only what is needed
        CHECK_NEAR(some.pane, 120.0f, 1e-4); CHECK_NEAR(some.summary, 120.0f, 1e-4);
        const BuildPaneSplit none = SplitBuildPanes(100.0f, 400.0f, 140.0f, 50.0f, 120.0f);     // never 0 or negative ("fill everything")
        CHECK(none.pane >= 1.0f); CHECK_NEAR(none.summary, 50.0f, 1e-4);
        const BuildPaneSplit bad = SplitBuildPanes(std::nanf(""), std::nanf(""), 140.0f, std::nanf(""), std::nanf(""));
        CHECK(bad.pane >= 1.0f && std::isfinite(bad.summary));
    }
    {   // A window that opens is held inside the editor window (UI round 8, audit item 27; okay/UI/OkayUIWindowFit.hpp).
        using OkayUI::winfit::Rect;
        using OkayUI::winfit::FitRectInside;
        const Rect disp{0.0f, 0.0f, 1280.0f, 800.0f};
        auto inside = [&](const Rect& r, float m) {
            return r.x >= disp.x + m - 1e-3f && r.y >= disp.y + m - 1e-3f && r.x + r.w <= disp.x + disp.w - m + 1e-3f && r.y + r.h <= disp.y + disp.h - m + 1e-3f;
        };
        // already on screen: not moved, not resized (also a window that fills the display, like the dock host: the margin is not forced on it)
        const Rect fits = FitRectInside(Rect{60.0f, 60.0f, 1100.0f, 640.0f}, disp, 12.0f);
        CHECK(fits.x == 60.0f && fits.y == 60.0f && fits.w == 1100.0f && fits.h == 640.0f);
        const Rect full = FitRectInside(disp, disp, 12.0f);
        CHECK(full.x == 0.0f && full.y == 0.0f && full.w == 1280.0f && full.h == 800.0f);
        // the Animator's screenshot size at 150% (1280 x 780 at 24, 48): made as big as the room and moved in, its close box on screen
        const Rect anim = FitRectInside(Rect{24.0f, 48.0f, 1280.0f, 780.0f}, disp, 12.0f);
        CHECK(inside(anim, 12.0f));
        CHECK_NEAR(anim.w, 1256.0f, 1e-4); CHECK_NEAR(anim.h, 776.0f, 1e-4);
        CHECK_NEAR(anim.x, 12.0f, 1e-4); CHECK_NEAR(anim.y, 12.0f, 1e-4);
        // small enough but hanging off the right and bottom: moved back, size kept
        const Rect off = FitRectInside(Rect{900.0f, 500.0f, 600.0f, 400.0f}, disp, 12.0f);
        CHECK(inside(off, 12.0f));
        CHECK_NEAR(off.w, 600.0f, 1e-4); CHECK_NEAR(off.h, 400.0f, 1e-4);
        CHECK_NEAR(off.x, 1280.0f - 12.0f - 600.0f, 1e-4); CHECK_NEAR(off.y, 800.0f - 12.0f - 400.0f, 1e-4);
        // above and left of the display: moved down and right (the title bar and close box come back)
        const Rect neg = FitRectInside(Rect{-300.0f, -50.0f, 400.0f, 300.0f}, disp, 12.0f);
        CHECK_NEAR(neg.x, 12.0f, 1e-4); CHECK_NEAR(neg.y, 12.0f, 1e-4); CHECK_NEAR(neg.w, 400.0f, 1e-4);
        // an area that is not at 0, 0 (a viewport with an offset)
        const Rect area{100.0f, 50.0f, 800.0f, 600.0f};
        const Rect o = FitRectInside(Rect{850.0f, 40.0f, 200.0f, 100.0f}, area, 8.0f);
        CHECK_NEAR(o.x, 100.0f + 800.0f - 8.0f - 200.0f, 1e-4); CHECK_NEAR(o.y, 58.0f, 1e-4);
        // every place and size on a grid ends inside the room, and a window that fit is unchanged
        for (float x = -900.0f; x <= 1500.0f; x += 150.0f)
            for (float y = -600.0f; y <= 1000.0f; y += 125.0f)
                for (float w : {50.0f, 640.0f, 1270.0f, 2000.0f})
                    for (float h : {40.0f, 500.0f, 790.0f, 1600.0f}) {
                        const Rect in{x, y, w, h};
                        const Rect r = FitRectInside(in, disp, 12.0f);
                        const bool was = x >= 0.0f && y >= 0.0f && x + w <= 1280.0f && y + h <= 800.0f;
                        if (was) CHECK(r.x == x && r.y == y && r.w == w && r.h == h);
                        else { CHECK(inside(r, 12.0f)); CHECK(r.w <= w && r.h <= h); }
                    }
        // a margin bigger than half the area: no margin; tiny or bad numbers do not break it
        const Rect tinyArea = FitRectInside(Rect{0.0f, 0.0f, 100.0f, 100.0f}, Rect{0.0f, 0.0f, 20.0f, 20.0f}, 12.0f);
        CHECK_NEAR(tinyArea.w, 20.0f, 1e-4); CHECK_NEAR(tinyArea.h, 20.0f, 1e-4); CHECK_NEAR(tinyArea.x, 0.0f, 1e-4);
        const Rect nanWin = FitRectInside(Rect{std::nanf(""), 0.0f, 100.0f, 100.0f}, disp, 12.0f);
        CHECK(std::isnan(nanWin.x) && nanWin.w == 100.0f);
        const Rect noArea = FitRectInside(Rect{-50.0f, 0.0f, 100.0f, 100.0f}, Rect{0.0f, 0.0f, 0.0f, 0.0f}, 12.0f);
        CHECK(noArea.x == -50.0f && noArea.w == 100.0f);
        const Rect negMargin = FitRectInside(Rect{1250.0f, 0.0f, 100.0f, 100.0f}, disp, -5.0f);
        CHECK_NEAR(negMargin.x, 1180.0f, 1e-4);
        const Rect zero = FitRectInside(Rect{1300.0f, 900.0f, 0.0f, 0.0f}, disp, 12.0f);
        CHECK(zero.w >= 1.0f && zero.h >= 1.0f && inside(zero, 12.0f));
    }
    {   // Right-click menus' rows and a popup taller than the display (UI round 9, audit item 29; okay/UI/OkayUIPopupFit.hpp)
        using OkayUI::popfit::RowHeight;
        using OkayUI::popfit::FitTallPopup;
        CHECK_NEAR(RowHeight(0.0f, 14.0f, 4.0f), 18.0f, 1e-4);                 // nothing asked: a text line and the spacing, as before
        CHECK_NEAR(RowHeight(26.0f, 14.0f, 4.0f), 26.0f, 1e-4);                // asked: that tall
        CHECK_NEAR(RowHeight(10.0f, 14.0f, 4.0f), 18.0f, 1e-4);                // never shorter than before
        CHECK_NEAR(RowHeight(std::nanf(""), 14.0f, 4.0f), 18.0f, 1e-4);
        CHECK_NEAR(RowHeight(1e9f, 14.0f, 4.0f), 4096.0f, 1e-4);
        CHECK_NEAR(RowHeight(30.0f, std::nanf(""), -3.0f), 30.0f, 1e-4);
        // The Hierarchy's menu at 150% (25 rows and its separators) in a 800 px window: as tall as the window less 8 px above and
        // below, from 8 px down, and it scrolls.
        const auto tall = FitTallPopup(300.0f, 1050.0f, 6.0f, 800.0f, 8.0f);
        CHECK(tall.scrolls);
        CHECK_NEAR(tall.y, 8.0f, 1e-4);
        CHECK_NEAR(tall.contentH, 800.0f - 16.0f - 12.0f, 1e-4);
        CHECK(tall.y + tall.contentH + 12.0f <= 800.0f - 8.0f + 1e-3f);
        const auto fits = FitTallPopup(300.0f, 600.0f, 6.0f, 800.0f, 8.0f);   // it fits: where it was, not scrolled
        CHECK(!fits.scrolls && fits.y == 300.0f && fits.contentH == 600.0f);
        const auto edge = FitTallPopup(0.0f, 772.0f, 6.0f, 800.0f, 8.0f);     // exactly the room: still fits
        CHECK(!edge.scrolls);
        CHECK(FitTallPopup(0.0f, 773.0f, 6.0f, 800.0f, 8.0f).scrolls);
        CHECK(!FitTallPopup(0.0f, 5000.0f, 6.0f, 60.0f, 8.0f).scrolls);           // a display too short: old behaviour
        CHECK(!FitTallPopup(std::nanf(""), 5000.0f, 6.0f, 800.0f, 8.0f).scrolls);
        const auto badPad = FitTallPopup(10.0f, 5000.0f, std::nanf(""), 800.0f, -4.0f);
        CHECK(badPad.scrolls && badPad.y == 0.0f && badPad.contentH == 800.0f);
        for (float h = 100.0f; h <= 3000.0f; h += 37.0f)                          // never past the display's bottom
            for (float y = 0.0f; y <= 800.0f; y += 50.0f) {
                const auto b = FitTallPopup(y, h, 6.0f, 800.0f, 8.0f);
                if (b.scrolls) CHECK(b.y + b.contentH + 12.0f <= 800.0f + 1e-3f && b.contentH > 0.0f && b.contentH < h);
            }
        // the editor asks for a text line with one spacing step above and below: roomier than before, at every scale
        for (float sc : {1.0f, 1.25f, 1.5f, 2.0f}) {
            const float text = 18.0f * sc;
            const auto e = ComputeEditorSpacing(sc, text);
            CHECK_NEAR(e.popupRowHeight, std::round(text + 2.0f * SpaceStep(1, sc)), 1e-4);
            CHECK(e.popupRowHeight > text + 4.0f * sc);
            CHECK(e.popupRowHeight < e.rowHeight + 1.0f);   // no taller than the menu bar's rows (a frame)
        }
    }
    {   // Build Settings: the description line gives its room when the columns are short (UI round 9, audit item 30; FitBuildDialog)
        // 100% in the usual window: plenty of room, nothing changes (the line stays, the summary keeps its 140 px)
        const BuildDialogFit roomy = FitBuildDialog(560.0f, 30.0f, 240.0f, 140.0f, 40.0f, 160.0f);
        CHECK(!roomy.introHidden); CHECK_NEAR(roomy.pane, 320.0f, 1e-4); CHECK_NEAR(roomy.summary, 140.0f, 1e-4);
        // a little short: the summary gives up room and that is enough; the line stays
        const BuildDialogFit some = FitBuildDialog(420.0f, 30.0f, 300.0f, 140.0f, 40.0f, 160.0f);
        CHECK(!some.introHidden); CHECK_NEAR(some.pane, 160.0f, 1e-4); CHECK_NEAR(some.summary, 100.0f, 1e-4);
        // 150% in 1280 x 800: the summary at its least is not enough, so the line goes and its room joins the columns
        const BuildDialogFit tight = FitBuildDialog(377.0f, 63.0f, 380.0f, 210.0f, 58.0f, 232.0f);
        CHECK(tight.introHidden);
        CHECK_NEAR(tight.summary, 58.0f, 1e-4);
        CHECK_NEAR(tight.pane, 377.0f + 63.0f - (380.0f - 210.0f + 58.0f), 1e-4);
        CHECK(tight.pane > SplitBuildPanes(377.0f, 380.0f, 210.0f, 58.0f, 232.0f).pane + 62.0f);
        // the choice depends only on the room with the line shown, so the same numbers give the same answer every frame
        const BuildDialogFit again = FitBuildDialog(377.0f, 63.0f, 380.0f, 210.0f, 58.0f, 232.0f);
        CHECK(again.introHidden == tight.introHidden && again.pane == tight.pane);
        // no line measured yet (first frame): nothing to hide; bad numbers stay positive and finite
        CHECK(!FitBuildDialog(100.0f, 0.0f, 380.0f, 210.0f, 58.0f, 232.0f).introHidden);
        const BuildDialogFit bad = FitBuildDialog(std::nanf(""), std::nanf(""), std::nanf(""), 140.0f, std::nanf(""), std::nanf(""));
        CHECK(bad.pane >= 1.0f && std::isfinite(bad.summary));
    }
    {   // A drawn icon, then a word (the menu bar's Build button; UI round 9): the gap is the same at every scale
        for (float sc : {1.0f, 1.5f, 2.0f}) {
            const float tb = 32.0f * sc, iconW = tb * 0.34f, wordW = 40.0f * sc;
            const IconLabelRow r = LayIconLabel(iconW, wordW, 10.0f * sc, 8.0f * sc, 12.0f * sc);
            CHECK(r.labelX - (r.iconX + iconW) >= 8.0f * sc - 0.5f);      // the word starts 8 px (times the scale) after the icon
            CHECK(r.width >= r.labelX + wordW + 12.0f * sc - 1e-3f);       // and the box ends 12 px after the word
            CHECK_NEAR(r.iconX, 10.0f * sc, 1e-4);
        }
        const IconLabelRow bad = LayIconLabel(std::nanf(""), -5.0f, -1.0f, std::nanf(""), 4.0f);
        CHECK(bad.iconX == 0.0f && bad.labelX == 0.0f && bad.width == 4.0f);
    }
    {   // Room for a mark drawn in front of a row's label (the Console's dot, the Hierarchy's icon; UI round 9)
        CHECK(LeadSpaces(10.0f, 3.5f, 5) == 5);            // already enough: never fewer than before
        CHECK(LeadSpaces(31.7f, 5.3f, 5) == 6);            // the Hierarchy at 150%: one more space
        CHECK(LeadSpaces(21.0f, 3.5f, 5) == 6);            // 21 / 3.5 is exactly 6
        CHECK(LeadSpaces(21.1f, 3.5f, 5) == 7);
        CHECK(LeadSpaces(1e9f, 1.0f, 5) == 64);            // capped
        CHECK(LeadSpaces(20.0f, 0.0f, 5) == 5 && LeadSpaces(std::nanf(""), 3.0f, 2) == 2 && LeadSpaces(20.0f, 3.0f, -4) == 7);
        for (float sp = 2.0f; sp < 9.0f; sp += 0.37f)       // the spaces always reach the room asked for
            for (float need = 1.0f; need < 80.0f; need += 3.1f) CHECK(LeadSpaces(need, sp, 0) * sp >= need - 1e-2f);
    }
    {   // A name and a dim note in one list row (the New Project form's templates; UI round 10, audit item 36)
        const TitleNoteRow a = LayTitleNoteRow(18.0f, 60.0f, 1.0f);   // 100%, a short name: as before
        CHECK(a.h == 22.0f && a.textY == 3.0f && a.titleX == 8.0f && a.noteX == 196.0f);
        for (float sc : {1.0f, 1.25f, 1.5f, 2.0f}) {
            const float lineH = 18.0f * sc;
            const TitleNoteRow r = LayTitleNoteRow(lineH, 60.0f * sc, sc);
            CHECK(r.h >= lineH + 4.0f * sc - 1e-3f);                  // the text fits the row with room
            CHECK(r.textY + lineH <= r.h - 1.0f * sc + 1e-3f);        // and never touches its bottom
            CHECK(r.textY >= 1.0f);
            CHECK(r.noteX >= 196.0f * sc - 0.5f);
            const TitleNoteRow longName = LayTitleNoteRow(lineH, 250.0f * sc, sc);   // "Driving World (open-world cars)"
            CHECK(longName.noteX >= longName.titleX + 250.0f * sc + 16.0f * sc - 1e-3f);
            CHECK(longName.h == r.h && longName.textY == r.textY);
        }
        const TitleNoteRow bad = LayTitleNoteRow(std::nanf(""), -4.0f, std::nanf(""));
        CHECK(bad.h == 22.0f && bad.noteX == 196.0f && std::isfinite(bad.textY));
    }
    {   // Edit > Appearance's design cards and option rows (UI round 10, audit item 37; shared/AppearanceLayout.hpp)
        using namespace okayappearance;
        const CardLayout c1 = FitDesignCards(560.0f, 11, 18.0f, 1.0f);   // 100%: as before (3 a row, 180 x 133, the name 2 px into a 22 px strip)
        CHECK(c1.perRow == 3 && c1.w == 180.0f && c1.h == 133.0f && c1.strip == 22.0f && c1.nameY == 2.0f);
        for (float sc : {1.0f, 1.25f, 1.5f, 2.0f}) {
            const float lineH = 18.0f * sc;
            const CardLayout c = FitDesignCards(560.0f * sc, 11, lineH, sc);
            CHECK(c.perRow == 3);                                          // the same cards a row at every scale
            CHECK(c.nameY + lineH <= c.strip - 1.0f);                      // the name stays inside its card
            CHECK(c.w * (float)c.perRow + c.gap * (float)(c.perRow - 1) <= 560.0f * sc + 1e-3f);
            const OptionColumns o = FitOptionColumns(560.0f * sc, 130.0f * sc, sc);   // "Corner roundness"
            CHECK(o.labelW >= 130.0f * sc + 12.0f * sc - 1e-3f);           // the widest label has its gap before the control
            CHECK(o.ctrlW >= 120.0f * sc - 1e-3f && o.labelW + o.ctrlW <= 560.0f * sc);
        }
        const OptionColumns o1 = FitOptionColumns(560.0f, 125.0f, 1.0f);   // 100%: the old 170 px column and 320 px controls
        CHECK(o1.labelW == 170.0f && o1.ctrlW == 320.0f);
        const OptionColumns wide = FitOptionColumns(560.0f, 190.0f, 1.0f);  // a label wider than the column widens it
        CHECK(wide.labelW == 202.0f);
        const CardLayout bad = FitDesignCards(std::nanf(""), 0, -1.0f, std::nanf(""));
        CHECK(bad.perRow == 1 && std::isfinite(bad.h) && bad.strip == 22.0f);
        const OptionColumns badO = FitOptionColumns(std::nanf(""), std::nanf(""), -2.0f);
        CHECK(std::isfinite(badO.labelW) && badO.ctrlW == 120.0f);
    }
    {   // The Script Editor's fixed rows grow only when their text would be cut (UI round 10, audit item 40; shared/ScriptIdeRows.hpp)
        using namespace okayscriptide;
        const FixedRows e100 = FitFixedRows(18.0f, 32.0f);                // the editor at 100%: as before
        CHECK(e100.menu == 26.0f && e100.tabs == 30.0f && e100.status == 24.0f);
        const FixedRows small = FitFixedRows(15.0f, 24.0f);               // smaller text (the standalone program): as before
        CHECK(small.menu == 26.0f && small.tabs == 30.0f && small.status == 24.0f);
        const FixedRows e150 = FitFixedRows(27.0f, 48.0f);                // the editor at 150%: the whole bar, roomier tabs and status
        CHECK(e150.menu == 48.0f && e150.tabs == 39.0f && e150.status == 33.0f);
        for (float sc = 1.0f; sc <= 2.01f; sc += 0.25f) {                  // the text always fits each row
            const float lh = 18.0f * sc, bh = 32.0f * sc;
            const FixedRows r = FitFixedRows(lh, bh);
            CHECK((bh + lh) * 0.5f <= r.menu + 0.5f && lh + 8.0f <= r.tabs + 1e-3f && lh + 4.0f <= r.status + 1e-3f);
        }
        const FixedRows bad = FitFixedRows(std::nanf(""), -3.0f);
        CHECK(bad.menu == 26.0f && bad.tabs == 30.0f && bad.status == 24.0f);
    }
    {   // The Game view's Device and Screen dropdowns leave room for the "..." button (UI round 10, audit item 39; FitSideColumns)
        const float sp = 12.0f, fh = 39.0f, least = 144.0f;                 // 150%: item spacing, button, 96 px least
        const SideColumns roomy = FitSideColumns(1200.0f, 255.0f, 268.0f, fh + sp, least, 2.0f * sp);
        CHECK(roomy.left == 255.0f && roomy.right == 268.0f);             // a wide view: unchanged
        const SideColumns narrow = FitSideColumns(553.0f, 255.0f, 268.0f, fh + sp, least, 2.0f * sp);
        CHECK(narrow.left + narrow.right + 2.0f * sp + fh + sp <= 553.0f);  // the "..." button fits after them
        CHECK(narrow.left >= least && narrow.right >= least);
        CHECK(std::fabs(narrow.left / narrow.right - 255.0f / 268.0f) < 0.02f);   // both give up room by the same factor
    }
    {   // UI round 11, audit item 41: a plain popup's padding follows the UI scale (okay/UI/OkayUIPopupFit.hpp Padding; the editor's
        // EditorSpacing::popupPadding, set with OkayUI::SetPopupPadding)
        using namespace OkayUI::popfit;
        CHECK(Padding(0.0f) == 6.0f && Padding(-3.0f) == 6.0f && Padding(std::nanf("")) == 6.0f);   // nothing asked: the old 6 px
        CHECK(Padding(9.0f) == 9.0f && Padding(500.0f) == 40.0f);
        CHECK(ComputeEditorSpacing(1.0f, 18.0f).popupPadding == 6.0f);   // 100%: exactly as before
        CHECK(ComputeEditorSpacing(1.5f, 27.0f).popupPadding == 9.0f);   // 150%: as the menu bar's lists inset their text
        CHECK(ComputeEditorSpacing(2.0f, 36.0f).popupPadding == 12.0f);
        float last = 0.0f;
        for (float sc = 0.75f; sc <= 2.01f; sc += 0.25f) {               // grows with the scale, never under 1
            const float p = ComputeEditorSpacing(sc, 18.0f * sc).popupPadding;
            CHECK(p >= last && p >= 1.0f && std::fabs(p - 6.0f * sc) <= 0.5f);
            last = p;
        }
        CHECK(ComputeEditorSpacing(std::nanf(""), -1.0f).popupPadding == 6.0f);   // a bad scale counts as 100%
    }
    {   // UI round 11, audit item 42: the Script Editor's other fixed sizes follow the host's UI scale (shared/ScriptIdeRows.hpp)
        using namespace okayscriptide;
        CHECK(IdePx(34.0f, 1.0f) == 34.0f && IdePx(2.5f, 1.0f) == 2.5f);  // 1: the number itself, not rounded
        CHECK(IdePx(34.0f, 1.5f) == 51.0f && IdePx(5.0f, 1.5f) == 8.0f);  // whole pixels
        CHECK(IdePx(34.0f, std::nanf("")) == 34.0f && IdePx(34.0f, -2.0f) == 34.0f && IdePx(std::nanf(""), 1.5f) == 0.0f);
        const IdeSizes one = FitIdeSizes(1.0f, 15.0f);                     // the standalone program and the editor at 100%: as before
        CHECK(one.railW == 34.0f && one.railButtonH == 34.0f && one.iconScale == 1.0f && one.headButtonW == 22.0f);
        CHECK(one.sideMin == 170.0f && one.sideMax == 260.0f && one.runToolbarW == 300.0f && one.runAsW == 170.0f);
        CHECK(one.runW == 62.0f && one.stopW == 26.0f && one.menuRunMinW == 680.0f && one.panelMin == 120.0f && one.panelMax == 240.0f);
        CHECK(one.treeIndent == 12.0f && one.codeFontPx == 15.0f);
        CHECK(FitIdeSizes(1.0f, 21.0f).codeFontPx == 21.0f);              // View > Larger Code Text is kept as it is at 100%
        const IdeSizes big = FitIdeSizes(1.5f, 15.0f);                     // the editor at 150%
        CHECK(big.railW == 51.0f && big.railButtonH == 51.0f && big.iconScale == 1.5f && big.sideMin == 255.0f && big.sideMax == 390.0f);
        CHECK(big.runToolbarW == 450.0f && big.runAsW == 255.0f && big.panelMax == 360.0f && big.codeFontPx == 23.0f);
        CHECK(big.runAsW + big.runW + big.stopW + 6.0f * 1.5f + 4.0f * 1.5f + 8.0f * 1.5f <= big.runToolbarW);   // the toolbar holds them
        for (float sc = 0.75f; sc <= 2.01f; sc += 0.25f) {
            const IdeSizes z = FitIdeSizes(sc, 15.0f);
            CHECK(std::fabs(z.railW - 34.0f * sc) <= 0.5f && std::fabs(z.panelMax - 240.0f * sc) <= 0.5f);
            CHECK(z.panelMin < z.panelMax && z.sideMin < z.sideMax && z.codeFontPx >= 10.0f);
        }
        const IdeSizes bad = FitIdeSizes(std::nanf(""), std::nanf(""));
        CHECK(bad.railW == 34.0f && bad.codeFontPx == 15.0f);
        CHECK(FitIdeSizes(1.0f, 99.0f).codeFontPx == 32.0f && FitIdeSizes(2.0f, 32.0f).codeFontPx == 64.0f);
        // the find bar: the standalone program's 26 px fields keep 5 px down, a 30 px step, 36 / 66 px bars
        const FindBarRows f26 = FitFindBar(26.0f, 1.0f);
        CHECK(f26.top == 5.0f && f26.step == 30.0f && f26.one == 36.0f && f26.two == 66.0f);
        CHECK(FitFindBar(22.0f, 1.0f).one == 36.0f && FitFindBar(22.0f, 1.0f).two == 66.0f);
        // the editor's fields (32 px at 100%, 48 at 150%) ran past the bar: now each row holds its field with room to spare
        for (float sc : {1.0f, 1.25f, 1.5f, 2.0f}) {
            const float fh = 32.0f * sc;
            const FindBarRows f = FitFindBar(fh, sc);
            CHECK(f.top + fh <= f.one - 2.0f);                              // the Find field ends inside the bar, above its line
            CHECK(f.step >= fh + 2.0f);                                     // the Replace row does not overlap the Find row
            CHECK(f.top + f.step + fh <= f.two - 2.0f);                     // the Replace field ends inside the bar
            CHECK(f.one >= IdePx(36.0f, sc) && f.two >= IdePx(66.0f, sc));
        }
        const FindBarRows fbad = FitFindBar(std::nanf(""), -1.0f);
        CHECK(fbad.one == 36.0f && fbad.two == 66.0f);
    }
    {   // UI round 11, audit item 43: Edit > Appearance in a short window (shared/AppearanceLayout.hpp)
        using namespace okayappearance;
        const CardLayout c3 = FitDesignCards(840.0f, 11, 27.0f, 1.5f);   // 150%: 3 a row, 4 rows
        CHECK(CardsHeight(c3, 11, 12.0f) == 4.0f * c3.h + 3.0f * 12.0f);
        CHECK(CardsHeight(c3, 0, 12.0f) == 0.0f && CardsHeight(c3, 3, 12.0f) == c3.h);
        // no limit, or room enough: exactly FitDesignCards
        const CardLayout same = FitDesignCardsToHeight(840.0f, 11, 27.0f, 1.5f, 0.0f, 12.0f, 150.0f);
        CHECK(same.perRow == c3.perRow && same.w == c3.w && same.h == c3.h);
        const CardLayout roomy = FitDesignCardsToHeight(840.0f, 11, 27.0f, 1.5f, 5000.0f, 12.0f, 150.0f);
        CHECK(roomy.perRow == 3 && roomy.w == c3.w);
        // 150% in an 800 px window: about 590 px for the cards: 4 a row, 3 rows, every name inside its card
        const CardLayout fit = FitDesignCardsToHeight(840.0f, 11, 27.0f, 1.5f, 590.0f, 12.0f, 150.0f);
        CHECK(fit.perRow == 4 && CardsHeight(fit, 11, 12.0f) <= 590.0f);
        CHECK(fit.w >= 150.0f + 16.0f * 1.5f && fit.strip == c3.strip && fit.nameY + 27.0f <= fit.strip - 1.0f);
        CHECK(fit.w * 4.0f + fit.gap * 3.0f <= 840.0f + 1e-3f);
        // too little room: the narrowest cards that still hold the widest name (the list scrolls the rest)
        const CardLayout tight = FitDesignCardsToHeight(840.0f, 11, 27.0f, 1.5f, 100.0f, 12.0f, 150.0f);
        CHECK(tight.w >= 174.0f && tight.w >= 150.0f && tight.perRow >= 4);
        const CardLayout wideName = FitDesignCardsToHeight(840.0f, 11, 27.0f, 1.5f, 100.0f, 12.0f, 400.0f);   // a name too wide: as before
        CHECK(wideName.perRow == c3.perRow && wideName.w == c3.w);
        // the sections: only when everything is taller than the room
        CHECK(!AppearanceNeedsSections(1000.0f, 30.0f, 560.0f, 300.0f));
        CHECK(AppearanceNeedsSections(752.0f, 39.0f, 4.0f * c3.h + 48.0f, 540.0f));   // 150%, 800 px window
        CHECK(!AppearanceNeedsSections(std::nanf(""), 30.0f, 5000.0f, 300.0f) && !AppearanceNeedsSections(-5.0f, 30.0f, 5000.0f, 300.0f));
        CHECK(!AppearanceNeedsSections(800.0f, std::nanf(""), 400.0f, std::nanf("")));
    }
    {   // UI round 12, audit item 45: the Script Editor's dialogs at a UI scale (shared/ScriptIdeRows.hpp)
        using namespace okayscriptide;
        // at 1 the box is exactly the old one: at most the app's width less 20, 20 to 60 px down, content 14 in and 12 down
        const DialogBox d1 = FitDialogBox(10.0f, 20.0f, 1000.0f, 700.0f, 460.0f, 300.0f, 1.0f);
        CHECK(d1.w == 460.0f && d1.h == 300.0f && d1.x0 == 10.0f + 270.0f && d1.y0 == 20.0f + 60.0f);
        CHECK(d1.padX == 14.0f && d1.padY == 12.0f && d1.round == 6.0f);
        const DialogBox dn = FitDialogBox(0.0f, 0.0f, 300.0f, 200.0f, 460.0f, 300.0f, 1.0f);   // narrow app, short app
        CHECK(dn.w == 280.0f && dn.y0 == 20.0f);
        // at 1.5 the margins and padding are half again as big (whole pixels); the box keeps inside the app's width
        const DialogBox d15 = FitDialogBox(0.0f, 0.0f, 1200.0f, 900.0f, 690.0f, 450.0f, 1.5f);
        CHECK(d15.padX == 21.0f && d15.padY == 18.0f && d15.w == 690.0f && d15.y0 == 90.0f);
        CHECK(FitDialogBox(0.0f, 0.0f, 600.0f, 900.0f, 690.0f, 450.0f, 1.5f).w == 570.0f);
        const DialogBox dbad = FitDialogBox(std::nanf(""), 0.0f, -5.0f, std::nanf(""), 100.0f, 100.0f, -2.0f);
        CHECK(dbad.w == 0.0f && dbad.padX == 14.0f);
        // New Script: 300 (340 with the attach box) at 100% for the standalone program's and the editor's rows
        CHECK(NewScriptDialogHeight(17.0f, 31.0f, 4.0f, false, false, 1.0f) == 300.0f);
        CHECK(NewScriptDialogHeight(17.0f, 32.0f, 8.0f, true, true, 1.0f) == 340.0f);
        // at 150% and 200% every row fits inside the box, with the box's padding below the buttons
        for (float sc : {1.5f, 2.0f}) {
            const float lh = 18.0f * sc, fh = 32.0f * sc, sy = 8.0f * sc;
            const float h = NewScriptDialogHeight(lh, fh, sy, true, true, sc);
            const float rows = 3.0f * (lh + sy) + 4.0f * (fh + sy) + fh + 2.0f * IdePx(6.0f, sc);
            CHECK(h >= IdePx(340.0f, sc) && h >= rows + 2.0f * IdePx(12.0f, sc));
        }
        CHECK(NewScriptDialogHeight(std::nanf(""), -1.0f, std::nanf(""), false, false, std::nanf("")) == 300.0f);
    }
    {   // UI round 12, audit item 46: rows of buttons that wrap (editor/EditorLayoutMath.hpp FitsOnRow)
        using namespace okay::edlayout;
        CHECK(FitsOnRow(0.0f, 8.0f, 5000.0f, 100.0f));             // the first item of a row always fits
        CHECK(FitsOnRow(100.0f, 8.0f, 92.0f, 200.0f));             // ends exactly at the edge
        CHECK(FitsOnRow(100.0f, 8.0f, 92.4f, 200.0f));             // half a pixel of slack
        CHECK(!FitsOnRow(100.0f, 8.0f, 93.0f, 200.0f));            // past it: a new row
        CHECK(FitsOnRow(std::nanf(""), 8.0f, 10.0f, 20.0f) && FitsOnRow(10.0f, -50.0f, 10.0f, 20.0f));
    }
    {   // UI round 13, audit item 48: the Animator's canvas and side panel at a UI scale (editor/EditorLayoutMath.hpp)
        using namespace okay::edlayout;
        CHECK(CanvasUiScale(1.0f) == 1.0f && CanvasUiScale(1.5f) == 1.5f && CanvasUiScale(2.0f) == 2.0f);
        CHECK(CanvasUiScale(0.1f) == 0.5f && CanvasUiScale(9.0f) == 4.0f);
        CHECK(CanvasUiScale(std::nanf("")) == 1.0f && CanvasUiScale(-1.0f) == 1.0f && CanvasUiScale(0.0f) == 1.0f);
        // at 100% the old layout exactly: 380 px, at least 240, at most 60% of the room, an 8 px splitter
        const SideSplit a = LaySideSplit(380.0f, 1200.0f, 1.0f);
        CHECK(a.sidePx == 380.0f && a.splitW == 8.0f && a.sideW100 == 380.0f);
        CHECK(LaySideSplit(100.0f, 1200.0f, 1.0f).sidePx == 240.0f);              // never under 240
        CHECK(LaySideSplit(900.0f, 1000.0f, 1.0f).sidePx == 600.0f);              // 60% of the room at most
        CHECK(LaySideSplit(380.0f, 300.0f, 1.0f).sidePx == 240.0f);               // a narrow window: still 240
        CHECK(LaySideSplit(381.3f, 1200.0f, 1.0f).sidePx == 381.3f);              // a dragged width is kept as it is at 100%
        // at 150% everything is half again as big, in whole pixels; the width kept is the 100% one
        const SideSplit b = LaySideSplit(380.0f, 1200.0f, 1.5f);
        CHECK(b.sidePx == 570.0f && b.splitW == 12.0f && b.sideW100 == 380.0f);
        CHECK(LaySideSplit(100.0f, 1200.0f, 1.5f).sidePx == 360.0f);
        const SideSplit c = LaySideSplit(380.0f, 800.0f, 1.5f);                   // 60% of 800 = 480 < 570
        CHECK(c.sidePx == 480.0f && c.sideW100 == 320.0f);
        const SideSplit bad = LaySideSplit(std::nanf(""), std::nanf(""), std::nanf(""));
        CHECK(bad.sidePx == 240.0f && bad.splitW == 8.0f);
        CHECK(LaySideSplit(-5.0f, 1200.0f, 1.0f).sidePx == 380.0f);
        // Frame All on a node canvas (items 48, 50, 51): at 100% the old formula exactly
        {
            const CanvasFrame f = FrameCanvasBounds(20.0f, 10.0f, 500.0f, 210.0f, 800.0f, 500.0f, 1.0f);
            const float z = std::clamp(std::min((800.0f - 80.0f) / 480.0f, (500.0f - 80.0f) / 200.0f), 0.25f, 1.25f);
            CHECK(f.zoom == z && f.zoom == 1.25f);
            CHECK(f.panX == 800.0f * 0.5f - 520.0f * 0.5f * z && f.panY == 500.0f * 0.5f - 220.0f * 0.5f * z);
            // at 150% the zoom shown is smaller, and the drawn graph (zoom x 1.5) fits with 60 px round it, centred
            const CanvasFrame g = FrameCanvasBounds(20.0f, 10.0f, 500.0f, 210.0f, 800.0f, 500.0f, 1.5f);
            CHECK(std::fabs(g.zoom - 680.0f / 480.0f / 1.5f) < 1e-5f);
            CHECK(480.0f * g.zoom * 1.5f <= 800.0f - 120.0f + 0.01f && 200.0f * g.zoom * 1.5f <= 500.0f - 120.0f + 0.01f);
            CHECK(std::fabs(g.panX + 260.0f * g.zoom * 1.5f - 400.0f) < 1e-3f);   // the graph's centre is the canvas's centre
            CHECK(FrameCanvasBounds(0.0f, 0.0f, 5000.0f, 5000.0f, 800.0f, 500.0f, 1.0f).zoom == 0.25f);   // never under 25%
            const CanvasFrame bad = FrameCanvasBounds(std::nanf(""), 0.0f, 1.0f, 1.0f, 800.0f, 500.0f, 1.0f);
            CHECK(bad.zoom == 1.0f && bad.panX == 0.0f && bad.panY == 0.0f);
            CHECK(FrameCanvasBounds(0.0f, 0.0f, 100.0f, 100.0f, 800.0f, 500.0f, std::nanf("")).zoom == 1.25f);   // a bad scale counts as 1
        }
        {   // UI round 14, audit item 55: at 150% Frame All never draws the graph smaller on screen than Frame All at 100% did
            // A 900 x 400 graph; the canvas is 690 px wide at 150% (a 570 px side panel) and 880 px with the panel at 100%.
            const CanvasFrame old100 = FrameCanvasBounds(0.0f, 0.0f, 900.0f, 400.0f, 880.0f, 640.0f, 1.0f);
            const float z100 = std::clamp(std::min(800.0f / 900.0f, 560.0f / 400.0f), 0.25f, 1.25f);
            CHECK(old100.zoom == z100);                                                     // 100%: the old formula, nothing moves
            const CanvasFrame a = FrameCanvasBounds(0.0f, 0.0f, 900.0f, 400.0f, 690.0f, 640.0f, 1.5f, 880.0f);
            const float fitOnly = (690.0f - 120.0f) / 900.0f / 1.5f;                        // round 13: 42% shown, 63% on screen
            CHECK(a.zoom > fitOnly + 0.1f);
            CHECK(std::fabs(a.zoom * 1.5f - z100) < 1e-5f);                                 // on screen: exactly the 100% size
            CHECK(std::fabs(a.panX + 450.0f * a.zoom * 1.5f - 345.0f) < 1e-3f);             // no anchor: the graph's centre
            // with an anchor (a node at the left end) the view keeps it in, with the 40 px x 1.5 margin, and stays inside the graph
            const CanvasFrame b = FrameCanvasBounds(0.0f, 0.0f, 900.0f, 400.0f, 690.0f, 640.0f, 1.5f, 880.0f, true, 0.0f, 100.0f, 160.0f, 160.0f);
            CHECK(b.zoom == a.zoom);
            const float zb = b.zoom * 1.5f;
            CHECK(std::fabs(b.panX - 60.0f) < 1e-3f);                                       // the graph's left edge 60 px in
            CHECK(b.panX + 160.0f * zb <= 690.0f - 60.0f + 1e-3f);                          // the anchor's right edge in view
            CHECK(std::fabs(b.panY - a.panY) < 1e-3f);                                      // it fits up and down: centred
            // an anchor at the right end: the view's right edge is the graph's, 60 px in
            const CanvasFrame r = FrameCanvasBounds(0.0f, 0.0f, 900.0f, 400.0f, 690.0f, 640.0f, 1.5f, 880.0f, true, 740.0f, 100.0f, 900.0f, 160.0f);
            CHECK(std::fabs(r.panX + 900.0f * zb - (690.0f - 60.0f)) < 1e-3f);
            // an anchor in the middle that is already in view: the graph's centre is kept
            const CanvasFrame mid = FrameCanvasBounds(0.0f, 0.0f, 900.0f, 400.0f, 690.0f, 640.0f, 1.5f, 880.0f, true, 400.0f, 100.0f, 500.0f, 160.0f);
            CHECK(std::fabs(mid.panX - a.panX) < 1e-3f);
            // a graph that fits at 150% keeps round 13's fit (bigger than the floor) and is centred, whatever the anchor
            const CanvasFrame small = FrameCanvasBounds(20.0f, 10.0f, 500.0f, 210.0f, 800.0f, 500.0f, 1.5f, 900.0f, true, 20.0f, 10.0f, 180.0f, 70.0f);
            CHECK(std::fabs(small.zoom - 680.0f / 480.0f / 1.5f) < 1e-5f);
            CHECK(std::fabs(small.panX + 260.0f * small.zoom * 1.5f - 400.0f) < 1e-3f);
            // no canvasW100 (0): the floor is the 100% fit in the same canvas; a bad anchor is ignored; at 100% an anchor only
            // matters when even 25% does not fit
            const CanvasFrame d = FrameCanvasBounds(0.0f, 0.0f, 900.0f, 400.0f, 690.0f, 640.0f, 1.5f);
            CHECK(std::fabs(d.zoom * 1.5f - (690.0f - 80.0f) / 900.0f) < 1e-5f);
            const CanvasFrame nanA = FrameCanvasBounds(0.0f, 0.0f, 900.0f, 400.0f, 690.0f, 640.0f, 1.5f, 880.0f, true, std::nanf(""), 0.0f, 1.0f, 1.0f);
            CHECK(nanA.panX == a.panX && nanA.panY == a.panY);
            CHECK(FrameCanvasBounds(0.0f, 0.0f, 900.0f, 400.0f, 880.0f, 640.0f, 1.0f, 0.0f, true, 0.0f, 0.0f, 100.0f, 60.0f).panX == old100.panX);
            const CanvasFrame huge = FrameCanvasBounds(0.0f, 0.0f, 8000.0f, 400.0f, 800.0f, 500.0f, 1.0f, 0.0f, true, 0.0f, 0.0f, 160.0f, 60.0f);
            CHECK(huge.zoom == 0.25f && std::fabs(huge.panX - 40.0f) < 1e-3f);             // the anchor's end of the graph, 40 px in
            // the shown zoom never passes 125%, even when the 100% fit is bigger than 150%'s
            CHECK(FrameCanvasBounds(0.0f, 0.0f, 100.0f, 100.0f, 800.0f, 500.0f, 0.5f, 800.0f).zoom == 1.25f);
        }
        {   // UI round 15, audit item 61: a number box shows fewer decimals when its number does not fit
            auto w = [](int d) { return 8.0f * (float)(2 + d); };   // "0." and d digits, 8 px a character
            CHECK(DecimalsThatFit(200.0f, 6.0f, 3.0f, w) == 3);                               // room: 3, as before
            CHECK(DecimalsThatFit(40.0f + 18.0f, 6.0f, 3.0f, w) == 3);                        // an exact fit of "0.000"
            CHECK(DecimalsThatFit(57.0f, 6.0f, 3.0f, w) == 2);                                // one pixel short: "0.00"
            CHECK(DecimalsThatFit(42.0f, 6.0f, 3.0f, w) == 1);
            CHECK(DecimalsThatFit(10.0f, 6.0f, 3.0f, w) == 0);                                // nothing fits: no decimals
            CHECK(DecimalsThatFit(std::nanf(""), 6.0f, 3.0f, w) == 3);                        // nothing to measure: as before
        }
        {   // UI round 15, audit item 59: a canvas's help line leaves out its last hints, whole, to fit left of the minimap
            const std::string dot = "  \xC2\xB7  ";
            const std::string line = "drag: move" + dot + "wheel: zoom" + dot + "double-click: add";
            auto w = [](const std::string& t) { return (float)t.size() * 7.0f; };   // 7 px a byte
            CHECK(FitHintLine(line, 1000.0f, w) == line);                                     // it fits: nothing left out
            CHECK(FitHintLine(line, w(line), w) == line);                                     // an exact fit
            CHECK(FitHintLine(line, w(line) - 1.0f, w) == "drag: move" + dot + "wheel: zoom");
            CHECK(FitHintLine(line, 80.0f, w) == "drag: move");                               // the first hint always stays
            CHECK(FitHintLine("one long hint with no dots", 10.0f, w) == "one long hint with no dots");
            CHECK(FitHintLine(line, std::nanf(""), w) == line);
        }
        {   // UI round 15, audit item 58: Frame All keeps the nodes off the minimap's corner
            // three 160 x 60 nodes down a diagonal (bounds 800 x 460) in an 800 x 500 canvas; the minimap's block is 190 x 130
            const std::vector<Rc> diag = {MakeRc(0, 0, 160, 60), MakeRc(320, 200, 160, 60), MakeRc(640, 400, 160, 60)};
            const Rc none{};
            const CanvasCorner hidden{}, map{190.0f, 130.0f};
            // the minimap hidden: exactly FrameCanvasBounds, at 100% and 150%
            for (float sc : {1.0f, 1.5f}) {
                const CanvasFrame p = FrameCanvasBounds(0.0f, 0.0f, 800.0f, 460.0f, 800.0f, 500.0f, sc);
                const CanvasFrame q = FrameCanvasClear(diag, 800.0f, 500.0f, sc, 0.0f, false, none, hidden);
                CHECK(q.zoom == p.zoom && q.panX == p.panX && q.panY == p.panY);
            }
            // the plain frame puts the last node on the minimap ...
            const CanvasFrame plain = FrameCanvasBounds(0.0f, 0.0f, 800.0f, 460.0f, 800.0f, 500.0f, 1.0f);
            CHECK(FrameHitsCorner(plain, 1.0f, diag, 800.0f, 500.0f, map));
            // ... Frame All with the minimap keeps every node off it, as big as it can (here a little smaller), inside the canvas
            const CanvasFrame c = FrameCanvasClear(diag, 800.0f, 500.0f, 1.0f, 0.0f, false, none, map);
            CHECK(!FrameHitsCorner(c, 1.0f, diag, 800.0f, 500.0f, map));
            CHECK(c.zoom < plain.zoom && c.zoom > 0.7f);
            CHECK(c.panX >= 10.0f - 1e-3f && c.panY >= 10.0f - 1e-3f);                     // the whole graph still shows
            CHECK(c.panX + 800.0f * c.zoom <= 800.0f - 10.0f + 1e-3f && c.panY + 460.0f * c.zoom <= 500.0f - 10.0f + 1e-3f);
            // a graph that does not reach the corner: nothing moves
            const std::vector<Rc> away = {MakeRc(0, 0, 160, 60), MakeRc(0, 400, 160, 60), MakeRc(640, 0, 160, 60)};
            const CanvasFrame ac = FrameCanvasClear(away, 800.0f, 500.0f, 1.0f, 0.0f, false, none, map);
            CHECK(ac.zoom == plain.zoom && ac.panX == plain.panX && ac.panY == plain.panY);
            // a flat graph that has room above the minimap keeps its zoom and only moves up
            const std::vector<Rc> flat = {MakeRc(0, 0, 160, 60), MakeRc(640, 80, 160, 60)};
            const CanvasFrame fp = FrameCanvasBounds(0.0f, 0.0f, 800.0f, 140.0f, 900.0f, 600.0f, 1.0f);
            const CanvasCorner tall{190.0f, 400.0f};
            CHECK(FrameHitsCorner(fp, 1.0f, flat, 900.0f, 600.0f, tall));
            const CanvasFrame fc = FrameCanvasClear(flat, 900.0f, 600.0f, 1.0f, 0.0f, false, none, tall);
            CHECK(fc.zoom == fp.zoom && fc.panX == fp.panX && fc.panY < fp.panY);
            CHECK(!FrameHitsCorner(fc, 1.0f, flat, 900.0f, 600.0f, tall));
            // at 150% (the Animator in a 1280 x 800 editor: a 612 x 515 canvas, a 285 x 195 block) the graph keeps the zoom the
            // 100% floor gave it and moves up, clear of the minimap
            const std::vector<Rc> ag = {MakeRc(0, 120, 150, 40), MakeRc(370, 120, 160, 52), MakeRc(160, 240, 190, 52), MakeRc(370, 240, 160, 52)};
            const Rc idle = MakeRc(160, 240, 190, 52);
            const CanvasFrame ap = FrameCanvasBounds(0.0f, 120.0f, 530.0f, 292.0f, 612.0f, 515.0f, 1.5f, 802.0f, true, idle.x0, idle.y0, idle.x1, idle.y1);
            const CanvasCorner map15{285.0f, 195.0f};
            const CanvasFrame a15 = FrameCanvasClear(ag, 612.0f, 515.0f, 1.5f, 802.0f, true, idle, map15);
            CHECK(!FrameHitsCorner(a15, 1.5f, ag, 612.0f, 515.0f, map15));
            if (FrameHitsCorner(ap, 1.5f, ag, 612.0f, 515.0f, map15)) CHECK(a15.zoom == ap.zoom && a15.panX == ap.panX);
            // a graph far too big to clear the block even at 25%: the plain frame stays, its anchor in view
            std::vector<Rc> huge;
            for (int i = 0; i < 40; ++i) huge.push_back(MakeRc(i * 200.0f, (i % 5) * 120.0f, 160.0f, 60.0f));
            const Rc an = MakeRc(0, 0, 160, 60);
            const CanvasFrame hp = FrameCanvasBounds(0.0f, 0.0f, 7960.0f, 540.0f, 800.0f, 500.0f, 1.0f, 0.0f, true, an.x0, an.y0, an.x1, an.y1);
            const CanvasFrame hc = FrameCanvasClear(huge, 800.0f, 500.0f, 1.0f, 0.0f, true, an, map);
            CHECK(hc.zoom == 0.25f);
            CHECK(hc.panX + an.x0 * 0.25f >= 0.0f && hc.panX + an.x1 * 0.25f <= 800.0f);
            if (FrameHitsCorner(hc, 1.0f, huge, 800.0f, 500.0f, map)) CHECK(hc.panX == hp.panX && hc.panY == hp.panY);
            // bad numbers: no nodes give the default frame; a bad block keeps nothing off
            const CanvasFrame e = FrameCanvasClear({}, 800.0f, 500.0f, 1.0f, 0.0f, false, none, map);
            CHECK(e.zoom == 1.0f && e.panX == 0.0f && e.panY == 0.0f);
            const CanvasFrame nk = FrameCanvasClear(diag, 800.0f, 500.0f, 1.0f, 0.0f, false, none, CanvasCorner{std::nanf(""), 130.0f});
            CHECK(nk.zoom == plain.zoom && nk.panX == plain.panX && nk.panY == plain.panY);
            CHECK(!FrameHitsCorner(plain, 1.0f, diag, 800.0f, 500.0f, CanvasCorner{-5.0f, 130.0f}));
        }
        {   // UI round 16, audit item 62: the Visual Script canvas's Frame All uses these rules with its own zoom limits (0.28 to 1.2)
            // the default limits are the old ones
            const CanvasFrame d0 = FrameCanvasBounds(0.0f, 0.0f, 800.0f, 460.0f, 900.0f, 600.0f, 1.5f, 1000.0f);
            const CanvasFrame d1 = FrameCanvasBounds(0.0f, 0.0f, 800.0f, 460.0f, 900.0f, 600.0f, 1.5f, 1000.0f, false, 0, 0, 0, 0, 0.25f, 1.25f);
            CHECK(d0.zoom == d1.zoom && d0.panX == d1.panX && d0.panY == d1.panY);
            // a tiny graph stops at 1.2, a huge one at 0.28 (the defaults: 1.25 and 0.25)
            CHECK(FrameCanvasBounds(0.0f, 0.0f, 10.0f, 10.0f, 800.0f, 500.0f, 1.0f).zoom == 1.25f);
            CHECK(FrameCanvasBounds(0.0f, 0.0f, 10.0f, 10.0f, 800.0f, 500.0f, 1.0f, 0.0f, false, 0, 0, 0, 0, 0.28f, 1.2f).zoom == 1.2f);
            CHECK(FrameCanvasBounds(0.0f, 0.0f, 8000.0f, 5000.0f, 800.0f, 500.0f, 1.0f, 0.0f, false, 0, 0, 0, 0, 0.28f, 1.2f).zoom == 0.28f);
            // bad limits count as the defaults
            CHECK(FrameCanvasBounds(0.0f, 0.0f, 10.0f, 10.0f, 800.0f, 500.0f, 1.0f, 0.0f, false, 0, 0, 0, 0, std::nanf(""), 1.2f).zoom == 1.25f);
            CHECK(FrameCanvasBounds(0.0f, 0.0f, 10.0f, 10.0f, 800.0f, 500.0f, 1.0f, 0.0f, false, 0, 0, 0, 0, 2.0f, 1.0f).zoom == 1.25f);
            // 100%: the Visual Script's old formula (40 px round the graph, centred)
            const CanvasFrame v1 = FrameCanvasBounds(0.0f, 0.0f, 1500.0f, 700.0f, 1180.0f, 800.0f, 1.0f, 1180.0f, false, 0, 0, 0, 0, 0.28f, 1.2f);
            CHECK_NEAR(v1.zoom, std::clamp(std::min(1100.0f / 1500.0f, 720.0f / 700.0f), 0.28f, 1.2f), 1e-6);
            CHECK_NEAR(v1.panX, 590.0f - 750.0f * v1.zoom, 1e-3); CHECK_NEAR(v1.panY, 400.0f - 350.0f * v1.zoom, 1e-3);
            // 150% in a 1920 x 1080 editor: a 1180 px canvas that would be 1300 px with the Details pane at its 100% width. Without the
            // floor the graph would be drawn as at 100% in the narrower canvas (zoom 0.47); with it, as at 100% in the wider one (0.54),
            // and the first block (the anchor, the graph's left end) stays in view with its 60 px margin
            const Rc first = MakeRc(0, 0, 200, 80);
            const CanvasFrame v15 = FrameCanvasBounds(0.0f, 0.0f, 1500.0f, 700.0f, 1180.0f, 800.0f, 1.5f, 1300.0f, true, first.x0, first.y0,
                                                      first.x1, first.y1, 0.28f, 1.2f);
            CHECK_NEAR(v15.zoom, (1220.0f / 1500.0f) / 1.5f, 1e-4);
            CHECK(v15.zoom > (1060.0f / 1500.0f) / 1.5f + 0.05f);
            CHECK_NEAR(v15.panX, 60.0f, 1e-2);
            // with the minimap's corner hidden, FrameCanvasClear is FrameCanvasBounds with the same limits
            const std::vector<Rc> vs = {MakeRc(0, 0, 200, 80), MakeRc(640, 300, 200, 80), MakeRc(1300, 620, 200, 80)};
            const CanvasFrame vc = FrameCanvasClear(vs, 1180.0f, 800.0f, 1.5f, 1300.0f, true, first, CanvasCorner{}, 0.28f, 1.2f);
            CHECK(vc.zoom == v15.zoom && vc.panX == v15.panX && vc.panY == v15.panY);
            // with it, the last block (bottom right) is moved off the minimap's 270 x 180 px corner; the zoom stays inside the limits
            const CanvasCorner vmap{270.0f, 180.0f};
            CHECK(FrameHitsCorner(v15, 1.5f, vs, 1180.0f, 800.0f, vmap));
            const CanvasFrame vm = FrameCanvasClear(vs, 1180.0f, 800.0f, 1.5f, 1300.0f, true, first, vmap, 0.28f, 1.2f);
            CHECK(!FrameHitsCorner(vm, 1.5f, vs, 1180.0f, 800.0f, vmap));
            CHECK(vm.zoom >= 0.28f && vm.zoom <= v15.zoom);
        }
        {   // UI round 14, audit item 57: a big tool window's first size grows with the UI scale, inside the editor's window
            const WinSize a = FirstUseWindowSize(1100.0f, 640.0f, 1.0f, 1920.0f, 1080.0f);
            CHECK(a.w == 1100.0f && a.h == 640.0f);                                         // 100%: exactly as before
            const WinSize b = FirstUseWindowSize(1100.0f, 640.0f, 1.5f, 1920.0f, 1080.0f);
            CHECK(b.w == 1650.0f && b.h == 960.0f);                                         // 150% in 1920 x 1080: room for it
            const WinSize c = FirstUseWindowSize(1100.0f, 640.0f, 1.5f, 1280.0f, 800.0f);
            CHECK(c.w == 1232.0f && c.h == 728.0f);                                         // a small window: inside it
            const WinSize d = FirstUseWindowSize(1100.0f, 640.0f, 1.5f, 900.0f, 600.0f);
            CHECK(d.w == 1100.0f && d.h == 640.0f);                                         // never under the 100% size
            const WinSize e = FirstUseWindowSize(1100.0f, 640.0f, std::nanf(""), 1920.0f, 1080.0f);
            CHECK(e.w == 1100.0f && e.h == 640.0f);                                         // bad numbers: the 100% size
            const WinSize f = FirstUseWindowSize(1100.0f, 640.0f, 1.5f, std::nanf(""), std::nanf(""));
            CHECK(f.w == 1100.0f && f.h == 640.0f);
            CHECK(FirstUseWindowSize(1100.0f, 640.0f, 0.75f, 1920.0f, 1080.0f).w == 1100.0f);   // a scale under 1: unchanged
        }
        {   // UI round 18, audit item 69: UV Editor, Modeling and Simulator first sizes; the Project Upgrade dialogs' widths (height 0:
            // the dialog fits its content, so the height must stay 0)
            CHECK(FirstUseWindowSize(620.0f, 680.0f, 1.0f, 1280.0f, 800.0f).w == 620.0f && FirstUseWindowSize(620.0f, 680.0f, 1.0f, 1280.0f, 800.0f).h == 680.0f);
            const WinSize uv = FirstUseWindowSize(620.0f, 680.0f, 1.5f, 1280.0f, 800.0f);
            CHECK(uv.w == 930.0f && uv.h == 728.0f);                                        // 150% in 1280 x 800: wider, as tall as there is room
            const WinSize mdl = FirstUseWindowSize(900.0f, 640.0f, 1.5f, 1920.0f, 1080.0f);
            CHECK(mdl.w == 1350.0f && mdl.h == 960.0f);
            const WinSize sim = FirstUseWindowSize(820.0f, 860.0f, 1.5f, 1280.0f, 800.0f);
            CHECK(sim.w == 1230.0f && sim.h == 860.0f);                                     // never under the 100% height (it was 860 already)
            for (float w100 : {560.0f, 580.0f, 620.0f, 660.0f}) {
                const WinSize d100 = FirstUseWindowSize(w100, 0.0f, 1.0f, 1280.0f, 800.0f);
                CHECK(d100.w == w100 && d100.h == 0.0f);                                    // 100%: exactly as before
                const WinSize d150 = FirstUseWindowSize(w100, 0.0f, 1.5f, 1920.0f, 1080.0f);
                CHECK(d150.w == std::round(w100 * 1.5f) && d150.h == 0.0f);
                const WinSize dSmall = FirstUseWindowSize(w100, 0.0f, 1.5f, 1000.0f, 700.0f);
                CHECK(dSmall.w == std::min(std::round(w100 * 1.5f), 952.0f) && dSmall.h == 0.0f);   // inside the editor window less 48 px (660: 952)
            }
            CHECK(FirstUseWindowSize(660.0f, 0.0f, 1.5f, 600.0f, 400.0f).w == 660.0f);     // never under the 100% width
        }
        {   // UI round 14, audit item 56: arrow labels show when their text is as big on screen as the smallest at 100% (55%)
            CHECK(CanvasLabelsReadable(0.55f, 1.0f) && !CanvasLabelsReadable(0.54f, 1.0f));   // 100%: the old rule exactly
            CHECK(CanvasLabelsReadable(0.48f, 1.5f) && CanvasLabelsReadable(0.37f, 1.5f) && !CanvasLabelsReadable(0.36f, 1.5f));
            CHECK(CanvasLabelsReadable(0.28f, 2.0f) && !CanvasLabelsReadable(0.27f, 2.0f));
            CHECK(!CanvasLabelsReadable(std::nanf(""), 1.0f) && CanvasLabelsReadable(0.6f, std::nanf("")));   // a bad scale counts as 1
        }
        // audit item 50: the Behavior Tree's own numbers (360 px, at least 240, at most 50%)
        CHECK(LaySideSplit(360.0f, 1200.0f, 1.0f, 240.0f, 0.5f, 360.0f).sidePx == 360.0f);
        CHECK(LaySideSplit(360.0f, 1200.0f, 1.5f, 240.0f, 0.5f, 360.0f).sidePx == 540.0f);
        CHECK(LaySideSplit(360.0f, 900.0f, 1.5f, 240.0f, 0.5f, 360.0f).sidePx == 450.0f);   // 50% of 900
        CHECK(LaySideSplit(std::nanf(""), 1200.0f, 1.0f, 240.0f, 0.5f, 360.0f).sidePx == 360.0f);
    }
    {   // UI round 13, audit item 52: the loot table's number columns give way to its Item column (editor/EditorLayoutMath.hpp)
        using namespace okay::edlayout;
        CHECK(FixedColumnsFit(1000.0f, 360.0f, 150.0f, 160.0f) == 1.0f);           // room enough: as before
        CHECK(FixedColumnsFit(670.0f, 360.0f, 150.0f, 160.0f) == 1.0f);            // exactly enough
        CHECK(std::fabs(FixedColumnsFit(850.0f, 540.0f, 225.0f, 240.0f) - 0.7130f) < 1e-3f);   // 150% in a narrow window: they shrink
        CHECK(FixedColumnsFit(100.0f, 540.0f, 225.0f, 240.0f) == 0.5f);            // never under half
        CHECK(FixedColumnsFit(std::nanf(""), 1.0f, 1.0f, 1.0f) == 1.0f && FixedColumnsFit(500.0f, 0.0f, 1.0f, 1.0f) == 1.0f);
    }
    {   // UI round 16: the Loot tab's roll preview gives the entry list room for three rows above 100% (EditorLayoutMath.hpp LootPreviewHeight)
        using namespace okay::edlayout;
        CHECK(LootPreviewHeight(1000.0f, 1.0f, 30.0f) == 340.0f && LootPreviewHeight(300.0f, 1.0f, 30.0f) == 340.0f);   // 100%: as before
        CHECK(LootPreviewHeight(1000.0f, 0.75f, 30.0f) == 255.0f);                             // under 100%: round 13's rule as it was
        CHECK(LootPreviewHeight(1200.0f, 1.5f, 48.0f) == 510.0f);                              // 150% with room: round 13's 510 px
        CHECK(LootPreviewHeight(454.0f, 1.5f, 48.0f) == 214.0f);                               // a short panel: 5 rows of 48 px stay for the list
        CHECK(LootPreviewHeight(300.0f, 1.5f, 48.0f) == 200.0f);                               // never under 200 px
        CHECK(LootPreviewHeight(620.0f, 1.5f, 48.0f) == 340.0f);                               // enough room: unchanged
        CHECK(LootPreviewHeight(std::nanf(""), 1.5f, 48.0f) == 340.0f);
    }
    {   // UI round 19, audit item 73: the Loot table scrolls sideways when its Item column would be a sliver (FitColumnsOrScroll)
        using namespace okay::edlayout;
        CHECK(FitColumnsOrScroll(1000.0f, 360.0f, 150.0f, 160.0f).k == 1.0f && FitColumnsOrScroll(1000.0f, 360.0f, 150.0f, 160.0f).innerW == 0.0f);   // room: as before
        CHECK(FitColumnsOrScroll(670.0f, 360.0f, 150.0f, 160.0f).innerW == 0.0f);   // exactly enough: no scrolling
        {   // 150% in a narrow window: the columns shrink and the table still fits (round 13's case)
            const ColumnsFit f = FitColumnsOrScroll(850.0f, 540.0f, 225.0f, 240.0f);
            CHECK(std::fabs(f.k - 0.7130f) < 1e-3f && f.innerW == 0.0f);
        }
        {   // 150% in a 960 x 720 editor (the entry list about 590 px): half-width columns, the Item column keeps 240 px, the table scrolls
            const ColumnsFit f = FitColumnsOrScroll(590.0f, 540.0f, 225.0f, 240.0f);
            CHECK(f.k == 0.5f && f.innerW == 735.0f);
        }
        CHECK(FitColumnsOrScroll(735.0f, 540.0f, 225.0f, 240.0f).innerW == 0.0f);    // exactly the least: fits
        CHECK(FitColumnsOrScroll(734.0f, 540.0f, 225.0f, 240.0f).innerW == 735.0f);  // a pixel short: scrolls
        CHECK(FitColumnsOrScroll(400.0f, 360.0f, 150.0f, 160.0f).innerW == 490.0f);  // 100% in a tiny window scrolls too
        CHECK(FitColumnsOrScroll(std::nanf(""), 1.0f, 1.0f, 1.0f).k == 1.0f && FitColumnsOrScroll(std::nanf(""), 1.0f, 1.0f, 1.0f).innerW == 0.0f);
        CHECK(FitColumnsOrScroll(500.0f, 0.0f, 1.0f, 1.0f).innerW == 0.0f);
    }
    {   // UI round 19, audit item 73: a tab's side list never takes more than its share of a small window (SideListWidth)
        using namespace okay::edlayout;
        CHECK(SideListWidth(260.0f, 1140.0f, 160.0f, 0.3f) == 260.0f);   // 100% in the usual 1180 px window: as before
        CHECK(SideListWidth(390.0f, 1800.0f, 240.0f, 0.3f) == 390.0f);   // 150% with room: the scaled width
        CHECK(SideListWidth(390.0f, 900.0f, 240.0f, 0.3f) == 270.0f);    // 150% in a 960 x 720 editor: 30% of the room
        CHECK(SideListWidth(390.0f, 500.0f, 240.0f, 0.3f) == 240.0f);    // never under the least
        CHECK(SideListWidth(200.0f, 100.0f, 300.0f, 0.3f) == 200.0f);    // a least above the width: the width
        CHECK(SideListWidth(345.0f, 1500.0f, 240.0f, 0.22f) == 330.0f);  // the Recipes tab's two lists: 22% each
        CHECK(SideListWidth(260.0f, std::nanf(""), 160.0f, 0.3f) == 260.0f && std::isnan(SideListWidth(std::nanf(""), 900.0f, 160.0f, 0.3f)));
    }
    {   // UI round 20, audit item 75: a form whose labels are long gets a wider label column, capped (GrowLabelColumn)
        using namespace okay::edlayout;
        const InspectorMetrics a = ComputeInspectorMetrics(1.0f, 16.0f, 600.0f);
        const float in1 = a.innerSpacing.x;
        CHECK(a.labelWidth == 170.0f);
        const InspectorMetrics a0 = GrowLabelColumn(a, 1.0f, 600.0f, 170.0f + in1);   // the widest label fits: as before
        CHECK(a0.labelWidth == a.labelWidth && a0.valueWidth == a.valueWidth);
        const InspectorMetrics a1 = GrowLabelColumn(a, 1.0f, 600.0f, 190.0f + in1);   // 20 px more: exactly that much more
        CHECK(a1.labelWidth == 190.0f && a1.valueWidth == 600.0f - 190.0f - in1);
        CHECK(GrowLabelColumn(a, 1.0f, 600.0f, 400.0f).labelWidth == 240.0f);        // never past 240 px at 100%
        // the Simulator's side panel at 100% (about 320 px): never past half the width
        const InspectorMetrics b = ComputeInspectorMetrics(1.0f, 16.0f, 320.0f);
        const InspectorMetrics b1 = GrowLabelColumn(b, 1.0f, 320.0f, 170.0f);
        CHECK(b.labelWidth == 115.0f && b1.labelWidth == 160.0f && b1.valueWidth == 320.0f - 160.0f - b.innerSpacing.x);
        // 150% in a 480 px panel: "Bottom inset (portrait)" (about 225 px) shows whole
        const InspectorMetrics c = ComputeInspectorMetrics(1.5f, 24.0f, 480.0f);
        const InspectorMetrics c1 = GrowLabelColumn(c, 1.5f, 480.0f, 233.0f);
        CHECK(c.labelWidth == 172.0f && c1.labelWidth == std::ceil(233.0f - c.innerSpacing.x));
        CHECK(GrowLabelColumn(c, 1.5f, 480.0f, 900.0f).labelWidth == 240.0f);       // half of 480
        // the box column never drops under 120 px times the scale
        const InspectorMetrics d = ComputeInspectorMetrics(1.5f, 24.0f, 360.0f);
        const InspectorMetrics d1 = GrowLabelColumn(d, 1.5f, 360.0f, 900.0f);
        CHECK(!d.stacked && d1.valueWidth >= 180.0f && d1.labelWidth >= d.labelWidth);
        // never narrower than before; a stacked form and bad numbers keep the metrics
        CHECK(GrowLabelColumn(a, 1.0f, 600.0f, 50.0f).labelWidth == a.labelWidth);
        const InspectorMetrics st = ComputeInspectorMetrics(1.0f, 16.0f, 150.0f);
        CHECK(st.stacked && GrowLabelColumn(st, 1.0f, 150.0f, 400.0f).labelWidth == st.labelWidth);
        CHECK(GrowLabelColumn(a, 1.0f, 600.0f, std::nanf("")).labelWidth == a.labelWidth);
        CHECK(GrowLabelColumn(a, 1.0f, std::nanf(""), 300.0f).labelWidth == a.labelWidth);
    }
    {   // UI round 20: the editor's top bar keeps its parts apart (PlanTopBar)
        using namespace okay::edlayout;
        TopBarIn in;
        in.barW = 1280.0f; in.menusRight = 425.0f; in.gap = 8.0f; in.transportW = 230.0f; in.transportNarrowW = 162.0f;
        in.buildW = 107.0f; in.buildIconW = 45.0f; in.rightFixed = 184.0f; in.statusFullW = 210.0f; in.statusModeW = 45.0f;
        const TopBarPlan a = PlanTopBar(in);   // 1280 px at 150%: as before (centred, everything shown)
        CHECK(a.fits && a.transportX == 640.0f - 115.0f && !a.statusModeOnly && !a.narrowTransport && !a.buildIconOnly);
        CHECK(a.rightStart == 1280.0f - 184.0f - 210.0f);
        in.barW = 960.0f;                       // 960 px at 150%: the readout keeps the mode, the buttons get narrower
        const TopBarPlan b = PlanTopBar(in);
        CHECK(b.fits && b.statusModeOnly && b.narrowTransport && !b.buildIconOnly && b.transportX == 433.0f);
        CHECK(b.transportX >= in.menusRight + in.gap && b.transportX + 162.0f + 8.0f + 107.0f <= b.rightStart - 8.0f);
        in.barW = 900.0f;                       // narrower still: Build shows only its icon
        const TopBarPlan c = PlanTopBar(in);
        CHECK(c.fits && c.buildIconOnly && c.transportX + 162.0f + 8.0f + 45.0f <= c.rightStart - 8.0f);
        in.barW = 600.0f;                       // no plan fits: the group starts right after the menus
        const TopBarPlan d = PlanTopBar(in);
        CHECK(!d.fits && d.transportX == 433.0f && d.buildIconOnly);
        in.barW = 1400.0f; in.menusRight = 600.0f;   // long menus: the group moves right just enough to clear them
        const TopBarPlan e = PlanTopBar(in);
        CHECK(e.fits && !e.statusModeOnly && e.transportX == 608.0f);
        in.barW = std::nanf("");
        CHECK(!PlanTopBar(in).fits);
    }
    {   // UI round 21, audit item 80: the preview-language box after Build is in the plan, so it never meets the Layout dropdown
        using namespace okay::edlayout;
        TopBarIn in;
        in.barW = 1280.0f; in.menusRight = 425.0f; in.gap = 8.0f; in.transportW = 230.0f; in.transportNarrowW = 162.0f;
        in.buildW = 107.0f; in.buildIconW = 45.0f; in.rightFixed = 184.0f; in.statusFullW = 210.0f; in.statusModeW = 45.0f;
        const TopBarPlan none = PlanTopBar(in);
        in.langW = 0.0f;
        CHECK(PlanTopBar(in).transportX == none.transportX);   // no languages: exactly round 20's plan
        in.langW = 120.0f;                                       // "PSEUDO" at 150%
        in.layoutSave = 80.0f;                                   // "Default" leaves, its arrow stays
        auto groupEnd = [&](const TopBarPlan& p) {
            return p.transportX + (p.narrowTransport ? in.transportNarrowW : in.transportW) + in.gap +
                   (p.buildIconOnly ? in.buildIconW : in.buildW) + in.gap + in.langW;
        };
        for (float w : {1920.0f, 1280.0f, 1100.0f, 960.0f}) {   // every width down to 960 px fits
            in.barW = w;
            const TopBarPlan p = PlanTopBar(in);
            CHECK(p.fits);
            CHECK(groupEnd(p) <= p.rightStart - in.gap + 0.01f);      // the box ends before the right side starts
            CHECK(p.transportX >= in.menusRight + in.gap - 0.01f);   // and the group clears the menus
        }
        in.barW = 1280.0f;   // at 1280 px at 150% the language box needs the readout's room: the bar keeps only the mode
        CHECK(PlanTopBar(in).statusModeOnly && !PlanTopBar(in).layoutCompact);
        in.barW = 960.0f;    // at 960 px only the Layout dropdown's arrow is left
        CHECK(PlanTopBar(in).layoutCompact && PlanTopBar(in).buildIconOnly && !PlanTopBar(in).statusDotOnly);
        in.barW = 920.0f;    // narrower: the readout keeps only its dot
        CHECK(PlanTopBar(in).fits && PlanTopBar(in).statusDotOnly);
        in.statusModeW = 85.0f; in.barW = 960.0f;   // a wider mode word ("PLAYING" in the real font): the dot alone at 960 px
        CHECK(PlanTopBar(in).fits && PlanTopBar(in).statusDotOnly && groupEnd(PlanTopBar(in)) <= PlanTopBar(in).rightStart - in.gap);
        in.statusModeW = 45.0f;
        in.barW = 700.0f;    // no plan fits
        CHECK(!PlanTopBar(in).fits);
        in.layoutSave = 0.0f; in.barW = 960.0f;   // without the arrow-only step the 960 px bar does not fit
        CHECK(!PlanTopBar(in).fits);
        in.layoutSave = 500.0f;                  // a saving bigger than the right side itself is a bad number
        CHECK(!PlanTopBar(in).fits);
        in.layoutSave = 80.0f;
        in.barW = 1920.0f;   // a wide bar: centred as before
        CHECK(PlanTopBar(in).transportX == 960.0f - 115.0f && !PlanTopBar(in).statusModeOnly);
        in.langW = -5.0f;
        CHECK(!PlanTopBar(in).fits);   // a bad width: no plan
    }
    {   // UI round 21, audit item 79: a form too narrow for a label column puts its labels above the boxes (stacked); wide forms keep
        // the column
        using namespace okay::edlayout;
        const InspectorMetrics n15 = ComputeInspectorMetrics(1.5f, 31.5f, 300.0f);   // the Inspector at 150% in a 960 x 720 window
        CHECK(n15.stacked && n15.valueWidth == 300.0f && n15.labelWidth == 0.0f);
        const InspectorMetrics n10 = ComputeInspectorMetrics(1.0f, 21.0f, 300.0f);   // the same width at 100%: a column, as before
        CHECK(!n10.stacked && n10.labelWidth == 108.0f);
        CHECK(!ComputeInspectorMetrics(1.5f, 31.5f, 343.0f).stacked);                 // 150 + 180 + 12 = 342 px is the least for a column
        CHECK(ComputeInspectorMetrics(1.5f, 31.5f, 341.0f).stacked);
        CHECK(ComputeInspectorMetrics(1.0f, 21.0f, 227.0f).stacked && !ComputeInspectorMetrics(1.0f, 21.0f, 229.0f).stacked);
    }
    {   // UI round 20, audit item 74: a path shortened in the middle to fit (ShortenMiddle)
        using namespace okay::edlayout;
        auto m = [](const std::string& t) { return 7.0f * (float)t.size(); };   // 7 px a byte
        const std::string p = "C:/Users/someone/Documents/MyGame/Content/items.okayitems";
        CHECK(ShortenMiddle(p, 1000.0f, m) == p);                                  // fits: unchanged
        const std::string s = ShortenMiddle(p, 140.0f, m);
        CHECK(m(s) <= 140.0f && s.find("...") != std::string::npos && s.size() >= 15);   // as much as fits
        CHECK(s.rfind("C:/", 0) == 0 && s.size() > 9 && s.compare(s.size() - 9, 9, "okayitems") == 0);   // the start and the file name
        CHECK(ShortenMiddle("abcdefg", 7.0f, m) == "abcdefg");                     // under 8 bytes: unchanged
        CHECK(ShortenMiddle(p, 1.0f, m) == "...ems");                              // no room: "..." and the last three
        // never through a UTF-8 character ("ü" is two bytes)
        const std::string u = "C:/Benutzer/\xc3\xbc\xc3\xbc\xc3\xbc\xc3\xbc/\xc3\xbc\xc3\xbc\xc3\xbc/datei.okayitems";
        bool whole = true;
        for (float room = 30.0f; room < 300.0f; room += 7.0f) {
            const std::string t = ShortenMiddle(u, room, m);
            const std::size_t d = t.find("...");
            if (d == std::string::npos) continue;
            if (d > 0 && ((unsigned char)t[d - 1] & 0xC0) == 0xC0) whole = false;            // a lead byte left without its second
            if (d + 3 < t.size() && ((unsigned char)t[d + 3] & 0xC0) == 0x80) whole = false;   // a second byte without its lead
        }
        CHECK(whole);
    }
    {   // UI round 19, audit item 71: a form's check box whose words would be cut by the label column puts them after its box
        using namespace okay::edlayout;
        CHECK(!CheckWordsAfterBox(120.0f, 200.0f));     // fits the column (8 px short of its edge): words in the column
        CHECK(!CheckWordsAfterBox(192.0f, 200.0f));     // exactly fits
        CHECK(CheckWordsAfterBox(192.5f, 200.0f));      // would be cut: after the box, whole
        CHECK(CheckWordsAfterBox(350.0f, 255.0f));      // "Only signed-in OkaySpace players" at 150%
        CHECK(!CheckWordsAfterBox(500.0f, 0.0f));       // no column: a plain check box
        CHECK(!CheckWordsAfterBox(std::nanf(""), 200.0f) && !CheckWordsAfterBox(10.0f, std::nanf("")));
    }
    {   // UI round 13, audit item 53: a Timeline key's label is drawn whole or not at all (editor/EditorLayoutMath.hpp KeyLabelFits)
        using namespace okay::edlayout;
        CHECK(KeyLabelFits(100.0f, 140.0f, 40.0f, true, 3.0f));      // a value label that fits exactly
        CHECK(KeyLabelFits(100.0f, 140.0f, 40.4f, true, 3.0f));      // half a pixel of slack
        CHECK(!KeyLabelFits(100.0f, 140.0f, 41.0f, true, 3.0f));     // "100%" next to a close key: left out, not cut to "10("
        CHECK(KeyLabelFits(100.0f, 104.0f, 400.0f, false, 3.0f));    // a name is cut at the next key, as before (more than 3 px shows)
        CHECK(!KeyLabelFits(100.0f, 103.0f, 400.0f, false, 3.0f));   // the old rule: nothing when 3 px or less would show
        CHECK(!KeyLabelFits(std::nanf(""), 140.0f, 10.0f, true, 3.0f) && !KeyLabelFits(0.0f, 140.0f, std::nanf(""), false, 3.0f));
    }
    {   // UI round 13, audit item 49: the Visual Script editor's plain dialogs and lists at a UI scale (shared/ScriptIdeRows.hpp)
        using namespace okayscriptide;
        // at 100% the old heights: Save As 120, the Comment name 104, "Save changes?" 104 (their rows fit with room to spare)
        CHECK(SimpleDialogHeight(17.0f, 23.0f, 4.0f, 1, 6.0f, 120.0f, 1.0f) == 120.0f);
        CHECK(SimpleDialogHeight(17.0f, 23.0f, 4.0f, 1, 6.0f, 104.0f, 1.0f) == 104.0f);
        CHECK(SimpleDialogHeight(17.0f, 23.0f, 4.0f, 0, 10.0f, 104.0f, 1.0f) == 104.0f);
        // at 150% and 200% at least the old size times the scale, and every row plus the padding fits
        for (float sc : {1.5f, 2.0f}) {
            const float lh = 20.0f * sc, fh = 30.0f * sc, sy = 6.0f * sc;
            const float h1 = SimpleDialogHeight(lh, fh, sy, 1, 6.0f, 104.0f, sc);
            CHECK(h1 >= IdePx(104.0f, sc));
            CHECK(h1 >= lh + sy + IdePx(4.0f, sc) + fh + sy + IdePx(6.0f, sc) + fh + IdePx(12.0f, sc) + IdePx(8.0f, sc));
            CHECK(h1 == std::ceil(h1));
        }
        // a font much bigger than the box: the box grows with it, even at 100%
        CHECK(SimpleDialogHeight(40.0f, 50.0f, 8.0f, 1, 6.0f, 104.0f, 1.0f) == 40.0f + 8.0f + 4.0f + 50.0f + 8.0f + 6.0f + 50.0f + 12.0f + 8.0f);
        CHECK(SimpleDialogHeight(std::nanf(""), -1.0f, std::nanf(""), -3, std::nanf(""), 104.0f, std::nanf("")) == 104.0f);
        // a dialog's list: the old height (box less `below`) while the buttons fit under it ...
        CHECK(DialogListHeight(360.0f, 110.0f, 100.0f, 160.0f, 23.0f, 4.0f, 1.0f) == 250.0f);
        // ... and shorter when they would not: the buttons' row and the box's padding stay inside the box
        const float lh = DialogListHeight(540.0f, 120.0f, 100.0f, 260.0f, 36.0f, 12.0f, 1.5f);
        CHECK(lh == 100.0f + 540.0f - 260.0f - 12.0f - 9.0f - 36.0f - 18.0f);
        CHECK(260.0f + lh + 12.0f + 9.0f + 36.0f + 18.0f <= 100.0f + 540.0f + 0.01f);
        CHECK(DialogListHeight(100.0f, 400.0f, 0.0f, 90.0f, 20.0f, 4.0f, 1.0f) == 40.0f);   // never under two rows
        CHECK(DialogListHeight(std::nanf(""), std::nanf(""), std::nanf(""), std::nanf(""), std::nanf(""), std::nanf(""), std::nanf("")) == 0.0f);
    }
    {   // UI round 17, audit item 66: a roll preview row keeps its words off its bar (EditorLayoutMath.hpp LayoutLabelledBar)
        // wide: name in the column, bar, numbers after it, nothing overlapping and all inside the row
        const LabelledBarRow a = LayoutLabelledBar(900.0f, 170.0f, 300.0f, 8.0f, 60.0f);
        CHECK(!a.labelAbove && !a.noteBelow);
        CHECK(a.barX == 170.0f && a.barX + a.barW <= a.noteX - 8.0f + 0.01f && a.noteX + 300.0f <= 900.0f + 0.01f);
        CHECK(a.barW == 900.0f - 170.0f - 8.0f - 300.0f);
        // 150%: a bigger column and longer numbers, the same rules
        const LabelledBarRow b = LayoutLabelledBar(1300.0f, 255.0f, 450.0f, 12.0f, 90.0f);
        CHECK(!b.noteBelow && b.barX >= 255.0f && b.barX + b.barW + 12.0f <= b.noteX + 0.01f && b.noteX + 450.0f <= 1300.0f + 0.01f);
        // narrower: the numbers go under the bar; the bar starts after the column
        const LabelledBarRow c = LayoutLabelledBar(400.0f, 150.0f, 300.0f, 8.0f, 60.0f);
        CHECK(!c.labelAbove && c.noteBelow && c.barX == 150.0f && c.barW == 250.0f && c.noteX == 150.0f);
        // no column (a narrow panel): the name on its own line, the bar across the row
        const LabelledBarRow d = LayoutLabelledBar(200.0f, 0.0f, 300.0f, 8.0f, 60.0f);
        CHECK(d.labelAbove && d.noteBelow && d.barX == 0.0f && d.barW == 200.0f);
        const LabelledBarRow e = LayoutLabelledBar(180.0f, 150.0f, 300.0f, 8.0f, 60.0f);   // a column with no room for a bar after it
        CHECK(e.labelAbove && e.barX == 0.0f);
        // bad numbers: a 1 px bar on its own lines, never NaN
        const LabelledBarRow f = LayoutLabelledBar(std::nanf(""), std::nanf(""), -5.0f, std::nanf(""), std::nanf(""));
        CHECK(f.labelAbove && f.noteBelow && f.barW == 1.0f && f.barX == 0.0f && f.noteX == 0.0f);
    }
    TEST_MAIN_RESULT();
}
