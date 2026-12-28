#include <algorithm>
#include "test_framework.hpp"
#include "EditorLayoutMath.hpp"
#include "HierarchyPanelModel.hpp"   // shared/: the Hierarchy row marks and their sizes at a UI scale
#include "InspectorPanelModel.hpp"   // shared/: AutoNumberFor, a number shown as "Auto" below 0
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

    {   // The Inspector's spacing (owner, 2026-12-14: "less compact like unity"): 22 px rows and 3 px gaps at 100%, scaled with the UI scale.
        const auto k = ComputeInspectorMetrics(1.0f, 16.0f, 560.0f);
        CHECK_NEAR(k.rowHeight, 22.0f, 1e-4);
        CHECK_NEAR(ComputeInspectorMetrics(1.0f, 17.0f, 560.0f).rowHeight, 22.0f, 1.01);   // 23 when the text's height is odd (whole-pixel padding)
        CHECK_NEAR(k.rowHeight, 16.0f + k.framePadding.y * 2, 1e-4);
        CHECK_NEAR(k.itemSpacing.y, 3.0f, 1e-4);
        CHECK(k.innerSpacing.x >= 4.0f);            // a clear gap between the X / Y / Z boxes
        CHECK(k.sectionGap >= 6.0f);
        // Tighter than round 5 (34 px rows, 10 px gaps), but the text always keeps 2 px above and below.
        CHECK(k.rowHeight < 34.0f && k.itemSpacing.y < 10.0f);
        CHECK(ComputeInspectorMetrics(1.0f, 40.0f, 560.0f).framePadding.y >= 2.0f);
        // Scaling follows the UI scale, in whole pixels.
        const auto k2 = ComputeInspectorMetrics(2.0f, 32.0f, 1120.0f);
        CHECK_NEAR(k2.itemSpacing.y, k.itemSpacing.y * 2, 1e-3);
        CHECK_NEAR(k2.rowHeight, 44.0f, 1.01);   // 22 px at 100%, doubled
        const auto k15 = ComputeInspectorMetrics(1.5f, 24.0f, 840.0f);
        CHECK(k15.framePadding.y == std::round(k15.framePadding.y) && k15.itemSpacing.y == std::round(k15.itemSpacing.y));
        // Label column: 36% of the width between 100 and 170 px; the value takes the rest.
        CHECK(!k.stacked && k.labelWidth >= 100.0f && k.labelWidth <= 170.0f);
        CHECK_NEAR(k.valueWidth + k.labelWidth + k.innerSpacing.x, 560.0f, 1e-2);
        const auto wide = ComputeInspectorMetrics(1.0f, 16.0f, 900.0f);
        CHECK_NEAR(wide.labelWidth, 170.0f, 1e-4);   // capped: a wide panel gives its room to the values
        CHECK(wide.valueWidth > 700.0f);
        // 440 px panel (content ~ 400): still two readable columns.
        const auto n = ComputeInspectorMetrics(1.0f, 16.0f, 400.0f);
        CHECK(!n.stacked && n.labelWidth >= 100.0f && n.valueWidth >= 120.0f);
        // Narrower than both minimums: the value gets everything.
        const auto t = ComputeInspectorMetrics(1.0f, 16.0f, 200.0f);
        CHECK(t.stacked && t.valueWidth == 200.0f);
        // Every width keeps value <= width, labels never negative, the two columns and the gap fill the width.
        for (float w = 50; w < 1500; w += 37) {
            auto m = ComputeInspectorMetrics(1.0f, 16.0f, w);
            CHECK(m.valueWidth <= w + 1e-3f && m.labelWidth >= 0.0f);
            if (!m.stacked) CHECK_NEAR(m.valueWidth + m.labelWidth + m.innerSpacing.x, w, 1e-2);
        }
        // a bad scale counts as 1
        CHECK_NEAR(ComputeInspectorMetrics(std::nanf(""), 16.0f, 560.0f).rowHeight, 22.0f, 1e-4);
    }
    {   // The editor's spacing (owner, 2026-12-14: "less compact like unity"): 22 px field rows, a 26 px tab strip, 20 px list rows,
        // 6 px panel padding at 100%, whole pixels times the UI scale.
        CHECK(SpaceStep(1, 1.0f) == 4.0f && SpaceStep(4, 1.0f) == 16.0f && SpaceStep(3, 1.5f) == 18.0f && SpaceStep(0, 1.0f) == 0.0f);
        CHECK(SpaceStep(2, -1.0f) == 8.0f && SpaceStep(1, 0.1f) == 1.0f);
        const auto e = ComputeEditorSpacing(1.0f, 16.0f);
        CHECK_NEAR(e.rowHeight, 22.0f, 1e-4);
        CHECK_NEAR(e.tabPadding.y * 2.0f + 16.0f, e.tabStripHeight, 1.01);   // the strip is 26 px
        CHECK(e.tabStripHeight == 26.0f && e.windowPadding == 6.0f && e.tabGap > 0.0f && e.tabInset > 0.0f);
        CHECK(e.themeSpacing > 0.0f);
        CHECK_NEAR(e.listRowPadY * 2.0f + 16.0f, 20.0f, 1e-4);
        // about half the room of round 5 (32 px rows, a 40 px strip, 16 px padding round 21 px text)
        CHECK(e.rowHeight < 32.0f && e.tabStripHeight < 40.0f && e.windowPadding < 16.0f);
        // a tab: room round the icon and the name; the close box fits inside the strip
        CHECK(e.tabIconInset >= 6.0f && e.tabIconGap >= 4.0f && e.tabRightPad >= 2.0f);
        CHECK(e.tabCloseWidth == 18.0f && e.tabCloseWidth <= e.tabStripHeight * 0.7f);
        const auto e15 = ComputeEditorSpacing(1.5f, 24.0f);
        CHECK(e15.tabStripHeight == 39.0f && e15.windowPadding == 9.0f);
        CHECK_NEAR(e15.themeSpacing, e.themeSpacing * 1.5f, 1e-4);
        CHECK(e15.framePadding.y >= e.framePadding.y);
        // big text never gets less than 2 px of padding (1 px in lists)
        const auto big = ComputeEditorSpacing(1.0f, 60.0f);
        CHECK(big.framePadding.y >= 2.0f && big.listRowPadY >= 1.0f && big.tabPadding.y >= 2.0f);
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
            const auto g = FitTabs(full, icon, 3.0f * (pad + close), 1);   // no room for any title: the chosen one goes too
            CHECK(g.iconOnly[0] && g.iconOnly[1] && g.iconOnly[2]);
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
        // a right-click menu row is one text line with 2 px above and below, at every scale
        for (float sc : {1.0f, 1.25f, 1.5f, 2.0f}) {
            const float text = 18.0f * sc;
            const auto e = ComputeEditorSpacing(sc, text);
            CHECK_NEAR(e.popupRowHeight, std::round(text + 4.0f * sc), 1e-4);
            CHECK(e.popupRowHeight >= text + 3.0f * sc);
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
    {   // The Inspector's "Save as Template" at the right of the Lock row (PlaceRightButton): at 1280x800 it was measured 12 px narrower
        // than it is drawn and ran past the panel's edge. At every row width it ends at the row's right edge, never left of what is
        // before it, and goes under when the row is full.
        using namespace okay::edlayout;
        const RightButtonSpot a = PlaceRightButton(120.0f, 8.0f, 130.0f, 10.0f, 400.0f);   // room on the Lock row: right-aligned there
        CHECK(a.sameLine && a.x == 270.0f);
        const RightButtonSpot b = PlaceRightButton(300.0f, 8.0f, 130.0f, 10.0f, 400.0f);   // no room: its own row, still right-aligned
        CHECK(!b.sameLine && b.x == 270.0f);
        const RightButtonSpot c = PlaceRightButton(0.0f, 8.0f, 130.0f, 10.0f, 400.0f);     // nothing before it
        CHECK(!c.sameLine && c.x == 270.0f);
        const RightButtonSpot d = PlaceRightButton(60.0f, 8.0f, 130.0f, 10.0f, 100.0f);    // wider than the row: starts at its left
        CHECK(!d.sameLine && d.x == 10.0f);
        const RightButtonSpot e = PlaceRightButton(std::nanf(""), 8.0f, 130.0f, 10.0f, 400.0f);
        CHECK(!e.sameLine && e.x == 10.0f);
        bool allIn = true;
        for (float row = 40.0f; row <= 900.0f; row += 1.0f) {        // every Inspector width, the Lock box ending a third of the way in
            const float left = 6.0f, right = left + row, used = left + row / 3.0f, w = 124.0f;
            const RightButtonSpot s = PlaceRightButton(used, 8.0f, w, left, right);
            if (s.sameLine && (s.x < used + 8.0f || s.x + w > right + 0.5f)) allIn = false;                  // on the row: inside it
            if (!s.sameLine && w <= row && (s.x < left || s.x + w > right + 0.5f)) allIn = false;            // own row: inside when it can be
            if (!s.sameLine && w > row && s.x != left) allIn = false;
        }
        CHECK(allIn);
    }
    {   // The quick-reset row and Uniform (PlanResetRow): Uniform was measured narrower than drawn and was cut off at the edge.
        using namespace okay::edlayout;
        const ResetRowPlan wide = PlanResetRow(400.0f, 3, 80.0f, 70.0f, 8.0f);   // all on one row: (400 - 16 - 78) / 3
        CHECK(!wide.toggleOwnLine && !wide.natural && wide.buttonW == 102.0f);
        const ResetRowPlan mid = PlanResetRow(300.0f, 3, 80.0f, 70.0f, 8.0f);    // (300 - 94) / 3 = 68 < 80: Uniform under them
        CHECK(mid.toggleOwnLine && !mid.natural && mid.buttonW == 94.0f);
        const ResetRowPlan narrow = PlanResetRow(200.0f, 3, 80.0f, 70.0f, 8.0f); // 61 < 80 even alone: each its own width, the row wraps
        CHECK(narrow.toggleOwnLine && narrow.natural);
        const ResetRowPlan cam = PlanResetRow(200.0f, 2, 80.0f, 0.0f, 8.0f);     // a camera: two buttons, no toggle
        CHECK(!cam.toggleOwnLine && !cam.natural && cam.buttonW == 96.0f);
        CHECK(PlanResetRow(std::nanf(""), 3, 80.0f, 70.0f, 8.0f).natural);
        bool fits = true;
        for (float avail = 60.0f; avail <= 900.0f; avail += 1.0f) {   // a sized row never runs past the panel
            const ResetRowPlan p = PlanResetRow(avail, 3, 80.0f, 70.0f, 8.0f);
            if (p.natural) continue;   // each button its own width, wrapping (SameLineIfFits)
            const float rowW = 3.0f * p.buttonW + 2.0f * 8.0f + (p.toggleOwnLine ? 0.0f : 8.0f + 70.0f);
            if (rowW > avail + 0.5f || p.buttonW < 80.0f) fits = false;
        }
        CHECK(fits);
    }
    {   // A number where below 0 means "worked out for you" (a Mesh Renderer's Roughness, -1): "Auto" instead of "-1.000"
        // (shared/InspectorPanelModel.hpp AutoNumberFor / AutoNumberWrite).
        const okaypanels::AutoNumberView a = okaypanels::AutoNumberFor(-1.0f, false, -1.0f, 1.0f);
        CHECK(a.isAuto && a.shown == 0.0f && a.min == 0.0f && a.max == 1.0f);   // the field starts at 0, so a drag gives a real value at once
        CHECK(okaypanels::AutoNumberWrite(0.05f, a) == 0.05f);
        CHECK(okaypanels::AutoNumberWrite(-0.5f, a) == 0.0f && okaypanels::AutoNumberWrite(3.0f, a) == 1.0f);   // never back to Auto by dragging
        CHECK(okaypanels::AutoNumberWrite(std::nanf(""), a) == 0.0f);
        const okaypanels::AutoNumberView r = okaypanels::AutoNumberFor(0.4f, false, -1.0f, 1.0f);
        CHECK(!r.isAuto && r.shown == 0.4f);
        CHECK(okaypanels::AutoNumberFor(0.0f, false, -1.0f, 1.0f).isAuto == false);   // 0 is a real value (a mirror)
        CHECK(okaypanels::AutoNumberFor(std::nanf(""), false, -1.0f, 1.0f).isAuto);
        CHECK(!okaypanels::AutoNumberFor(-1.0f, true, -1.0f, 1.0f).isAuto);            // a mixed selection shows "-", not Auto
        const okaypanels::AutoNumberView open = okaypanels::AutoNumberFor(-1.0f, false, 0.0f, 0.0f);   // no range: no upper limit
        CHECK(open.isAuto && open.min == 0.0f && open.max == 0.0f && okaypanels::AutoNumberWrite(25.0f, open) == 25.0f);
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
    {   // UI round 19: the tab strip of the Script Editor and the Visual Script editor (shared/ScriptIdeRows.hpp, FitTabStrip)
        using namespace okayscriptide;
        const float gap = 2.0f, minW = 96.0f, moreW = 60.0f;
        auto used = [&](const TabStripFit& f) { float t = 0.0f; for (int i = f.first; i < f.first + f.count; ++i) t += f.width[(std::size_t)i] + gap; return t; };
        {   // every tab fits whole: nothing changes, no button
            const std::vector<float> full = {120.0f, 150.0f, 90.0f};
            const TabStripFit f = FitTabStrip(full, minW, gap, 400.0f, moreW, 1);
            CHECK(!f.more && f.hidden == 0 && f.first == 0 && f.count == 3);
            CHECK(f.width[0] == 120.0f && f.width[1] == 150.0f && f.width[2] == 90.0f);   // 90: a short label stays under the minimum
        }
        {   // they fit when some are narrower: the open tab keeps its whole label, nothing is hidden, nothing passes the edge
            const std::vector<float> full = {200.0f, 200.0f, 200.0f, 200.0f};
            const TabStripFit f = FitTabStrip(full, minW, gap, 600.0f, moreW, 2);
            CHECK(!f.more && f.hidden == 0 && f.count == 4);
            CHECK(f.width[2] == 200.0f);
            CHECK(used(f) <= 600.0f + 1e-3f);
            for (float w : f.width) CHECK(w >= minW - 1e-3f && w <= 200.0f);
        }
        // 12 tabs in a narrow strip (a 600 px Script Editor leaves about 430 px for tabs): whichever is open is drawn, no tab passes
        // the edge, the count of hidden tabs is right, and the run does not move when a drawn tab is clicked
        const std::vector<float> many(12, 180.0f);
        const float room = 430.0f;
        int first = 0;
        for (int open = 0; open < 12; ++open) {
            const TabStripFit f = FitTabStrip(many, minW, gap, room, moreW, open, first);
            first = f.first;
            CHECK(f.more && f.count >= 1 && f.hidden == 12 - f.count && f.hidden > 0);
            CHECK(open >= f.first && open < f.first + f.count);
            CHECK(used(f) + moreW <= room + 1e-3f);
            for (int i = 0; i < 12; ++i) CHECK((f.width[(std::size_t)i] > 0.0f) == (i >= f.first && i < f.first + f.count));
        }
        CHECK(first == 12 - 3);   // 430 - 60 - 2 = 368 px hold three tabs of 96 + 2; the last run ends at the last tab
        {
            const TabStripFit at = FitTabStrip(many, minW, gap, room, moreW, 11, 9);
            const TabStripFit click = FitTabStrip(many, minW, gap, room, moreW, 10, at.first);   // a click on the tab before it
            CHECK(click.first == at.first && click.count == at.count);                              // the tabs stay under the pointer
            const TabStripFit back = FitTabStrip(many, minW, gap, room, moreW, 2, at.first);         // Ctrl+Tab to one left of the run
            CHECK(back.first == 2 && back.count == 3);
            const TabStripFit closed = FitTabStrip(std::vector<float>(5, 180.0f), minW, gap, room, moreW, 4, 9);   // tabs were closed
            CHECK(closed.first + closed.count == 5 && closed.first == 2);                            // no room left unused at the right
        }
        {   // a strip narrower than one tab: the open tab is cut to the room, never drawn past it
            const TabStripFit f = FitTabStrip(many, minW, gap, 120.0f, moreW, 5);
            CHECK(f.more && f.count == 1 && f.first == 5 && f.hidden == 11);
            CHECK(f.width[5] + gap <= 120.0f - moreW - gap + 1e-3f && f.width[5] > 0.0f);
        }
        {   // nothing open, no tabs, bad numbers
            CHECK(FitTabStrip({}, minW, gap, room, moreW, 0).count == 0 && !FitTabStrip({}, minW, gap, room, moreW, 0).more);
            const TabStripFit f = FitTabStrip(many, std::nanf(""), std::nanf(""), std::nanf(""), std::nanf(""), -7, 99);
            CHECK(f.count >= 1 && f.first >= 0 && f.first + f.count <= 12);
            for (float w : f.width) CHECK(std::isfinite(w) && w >= 0.0f);
        }
    }
    {   // UI round 19: the Script Editor's Run toolbar in a narrow row (FitRunToolbar)
        using namespace okayscriptide;
        const IdeSizes one = FitIdeSizes(1.0f, 15.0f);
        const float words = 318.0f, prefix = 50.0f, preview = 115.0f, extra = 44.0f;   // "Run as: " + "Auto: Game script" + arrow and padding
        const RunToolbarFit wide = FitRunToolbar(one, 1.0f, 900.0f, words, preview, prefix, extra);
        CHECK(wide.show && wide.runAs && wide.prefix);
        CHECK(wide.runAsW == 209.0f);                                     // its whole text (it was 170 px and cut "Game sc")
        CHECK(wide.width == 24.0f + 209.0f + 6.0f + 100.0f);
        CHECK(FitRunToolbar(one, 1.0f, 900.0f, words, 40.0f, prefix, extra).runAsW == 170.0f);   // a short name: the 170 px it always had
        const RunToolbarFit narrow = FitRunToolbar(one, 1.0f, 600.0f, words, preview, prefix, extra);   // a 600 px docked panel at 100%
        CHECK(narrow.show);                                               // Run and Stop are there (the whole toolbar used to vanish)
        CHECK(narrow.runAs && !narrow.prefix);                            // the list lost "Run as: " first
        CHECK(narrow.runAsW >= 110.0f && narrow.runAsW <= 159.0f);
        CHECK(narrow.width <= 600.0f - words);
        const RunToolbarFit tight = FitRunToolbar(one, 1.0f, 500.0f, words, preview, prefix, extra);
        CHECK(tight.show && !tight.runAs && tight.width == 108.0f);       // then only the list goes; Run and Stop stay
        CHECK(!FitRunToolbar(one, 1.0f, 420.0f, words, preview, prefix, extra).show);   // no room beside the menu's words at all
        float last = 0.0f;
        for (float w = 300.0f; w <= 1200.0f; w += 7.0f) {                 // never over the menu's words, never shrinking as the row grows
            const RunToolbarFit f = FitRunToolbar(one, 1.0f, w, words, preview, prefix, extra);
            CHECK(f.width <= std::max(0.0f, w - words) + 1e-3f);
            CHECK(f.width >= last);
            last = f.width;
        }
        const IdeSizes big = FitIdeSizes(1.5f, 15.0f);                    // the editor at 150%: the same steps at bigger sizes
        const RunToolbarFit b = FitRunToolbar(big, 1.5f, 900.0f, 470.0f, 172.0f, 75.0f, 66.0f);
        CHECK(b.show && b.runAs && !b.prefix && b.width <= 430.0f);
        const RunToolbarFit bad = FitRunToolbar(one, std::nanf(""), std::nanf(""), std::nanf(""), std::nanf(""), std::nanf(""), std::nanf(""));
        CHECK(!bad.show && bad.width == 0.0f);
    }
    {   // UI round 19: a box beside the caret stays inside the app (PlaceCaretPopup): the completion list, quick fixes, signature help
        using namespace okayscriptide;
        const float ax = 100.0f, ay = 50.0f, aw = 800.0f, ah = 600.0f, lineH = 20.0f;
        const CaretPopup mid = PlaceCaretPopup(300.0f, 200.0f, lineH, 220.0f, 180.0f, ax, ay, aw, ah);
        CHECK(!mid.above && mid.x == 300.0f && mid.y == 200.0f);          // room everywhere: at the caret, under its line, as before
        const CaretPopup lastLine = PlaceCaretPopup(300.0f, 640.0f, lineH, 220.0f, 180.0f, ax, ay, aw, ah);   // the caret on the last line
        CHECK(lastLine.above && lastLine.y == 640.0f - lineH - 180.0f);   // above the caret's line, touching it
        CHECK(lastLine.y + 180.0f <= ay + ah);
        const CaretPopup right = PlaceCaretPopup(880.0f, 200.0f, lineH, 520.0f, 180.0f, ax, ay, aw, ah);      // the caret at the right edge
        CHECK(right.x == ax + aw - 520.0f && right.x + 520.0f <= ax + aw && right.y == 200.0f);
        const CaretPopup wide = PlaceCaretPopup(300.0f, 200.0f, lineH, 2000.0f, 180.0f, ax, ay, aw, ah);      // wider than the app
        CHECK(wide.x == ax);
        const CaretPopup sig = PlaceCaretPopup(300.0f, 300.0f, lineH, 260.0f, 30.0f, ax, ay, aw, ah, true, 2.0f);   // signature help
        CHECK(sig.above && sig.y == 300.0f - lineH - 30.0f - 2.0f);       // above the line, 2 px clear of it, as before
        const CaretPopup sig1 = PlaceCaretPopup(300.0f, 90.0f, lineH, 260.0f, 30.0f, ax, ay, aw, ah, true, 2.0f);   // on line 1
        CHECK(!sig1.above && sig1.y == 92.0f);                            // no room above (it covered the tabs): under the line
        const CaretPopup none = PlaceCaretPopup(300.0f, 300.0f, lineH, 220.0f, 900.0f, ax, ay, aw, ah);       // taller than the app
        CHECK(none.y >= ay);
        const CaretPopup bad = PlaceCaretPopup(std::nanf(""), std::nanf(""), std::nanf(""), std::nanf(""), std::nanf(""), std::nanf(""),
                                               std::nanf(""), std::nanf(""), std::nanf(""));
        CHECK(std::isfinite(bad.x) && std::isfinite(bad.y));

        // An open list keeps its side of the line while it fits there. Near the bottom a 10-row list (180 px) opens above the
        // line; typed letters cut it to 2 rows (40 px), which would fit under: it stays above, its bottom still on the line.
        const CaretPopup tall = PlaceCaretPopup(300.0f, 600.0f, lineH, 220.0f, 180.0f, ax, ay, aw, ah);
        CHECK(tall.above);
        const CaretPopup fresh = PlaceCaretPopup(300.0f, 600.0f, lineH, 220.0f, 40.0f, ax, ay, aw, ah);
        CHECK(!fresh.above);                                              // newly opened, it goes under (there is room)
        const CaretPopup kept = PlaceCaretPopup(300.0f, 600.0f, lineH, 220.0f, 40.0f, ax, ay, aw, ah, false, 0.0f, CaretSide_Above);
        CHECK(kept.above && kept.y + 40.0f == 600.0f - lineH);
        // and the other way: open under the line near the top, it stays under when it grows, while it still fits there
        const CaretPopup keptUnder = PlaceCaretPopup(300.0f, 120.0f, lineH, 220.0f, 180.0f, ax, ay, aw, ah, false, 0.0f, CaretSide_Under);
        CHECK(!keptUnder.above && keptUnder.y == 120.0f);
        // a kept side that no longer fits is given up: the box must stay inside the app
        const CaretPopup gaveUp = PlaceCaretPopup(300.0f, 640.0f, lineH, 220.0f, 180.0f, ax, ay, aw, ah, false, 0.0f, CaretSide_Under);
        CHECK(gaveUp.above && gaveUp.y + 180.0f <= ay + ah);
        const CaretPopup gaveUp2 = PlaceCaretPopup(300.0f, 90.0f, lineH, 220.0f, 180.0f, ax, ay, aw, ah, false, 0.0f, CaretSide_Above);
        CHECK(!gaveUp2.above && gaveUp2.y >= ay);

        // Signature help with the completion list open at the same caret (PlaceCaretNote): the two never cover each other.
        auto apart = [](const CaretPopup& note, float noteH, const CaretPopup& list, float listH) {
            return note.y + noteH <= list.y || note.y >= list.y + listH;
        };
        {   // the usual place: the list under the line, the note above it, exactly where each was drawn before
            const CaretPopup list = PlaceCaretPopup(300.0f, 300.0f, lineH, 220.0f, 180.0f, ax, ay, aw, ah);
            const CaretPopup note = PlaceCaretNote(300.0f, 300.0f, lineH, 260.0f, 30.0f, ax, ay, aw, ah, 2.0f, list, 180.0f);
            CHECK(!list.above && note.shown && note.above && note.y == sig.y && apart(note, 30.0f, list, 180.0f));
        }
        {   // the last lines: the list went above the line, where the note was; the note goes under the line when it fits there
            const CaretPopup list = PlaceCaretPopup(300.0f, 600.0f, lineH, 220.0f, 180.0f, ax, ay, aw, ah);
            const CaretPopup note = PlaceCaretNote(300.0f, 600.0f, lineH, 260.0f, 30.0f, ax, ay, aw, ah, 2.0f, list, 180.0f);
            CHECK(list.above && note.shown && !note.above && note.y == 602.0f && note.y + 30.0f <= ay + ah);
            CHECK(apart(note, 30.0f, list, 180.0f));
        }
        {   // the very last line: no room under it, so the note sits on top of the list (the list's rows beside the caret stay clear)
            const CaretPopup list = PlaceCaretPopup(300.0f, 648.0f, lineH, 220.0f, 180.0f, ax, ay, aw, ah);
            const CaretPopup note = PlaceCaretNote(300.0f, 648.0f, lineH, 260.0f, 30.0f, ax, ay, aw, ah, 2.0f, list, 180.0f);
            CHECK(list.above && note.shown && note.above && note.y == list.y - 30.0f - 2.0f && apart(note, 30.0f, list, 180.0f));
        }
        {   // line 1: the note cannot go above (the tabs), the list is under the line: the note goes under the list
            const CaretPopup list = PlaceCaretPopup(300.0f, 70.0f, lineH, 220.0f, 180.0f, ax, ay, aw, ah);
            const CaretPopup note = PlaceCaretNote(300.0f, 70.0f, lineH, 260.0f, 30.0f, ax, ay, aw, ah, 2.0f, list, 180.0f);
            CHECK(!list.above && note.shown && !note.above && note.y == list.y + 180.0f + 2.0f && apart(note, 30.0f, list, 180.0f));
        }
        {   // a short app where the list fills what there is: the note is left out rather than drawn over the list
            const CaretPopup list = PlaceCaretPopup(300.0f, 70.0f, lineH, 220.0f, 180.0f, ax, ay, aw, 210.0f);
            const CaretPopup note = PlaceCaretNote(300.0f, 70.0f, lineH, 260.0f, 30.0f, ax, ay, aw, 210.0f, 2.0f, list, 180.0f);
            CHECK(!note.shown);
        }
        for (float by = 60.0f; by <= 660.0f; by += 7.0f)                 // every caret line, three list heights: never one on the other
            for (float lh2 : {40.0f, 180.0f, 400.0f}) {
                const CaretPopup list = PlaceCaretPopup(300.0f, by, lineH, 220.0f, lh2, ax, ay, aw, ah);
                const CaretPopup note = PlaceCaretNote(300.0f, by, lineH, 260.0f, 30.0f, ax, ay, aw, ah, 2.0f, list, lh2);
                CHECK(!note.shown || (apart(note, 30.0f, list, lh2) && note.y >= ay && note.y + 30.0f <= ay + ah));
            }
        const CaretPopup badNote = PlaceCaretNote(std::nanf(""), std::nanf(""), std::nanf(""), std::nanf(""), std::nanf(""), std::nanf(""),
                                                  std::nanf(""), std::nanf(""), std::nanf(""), std::nanf(""), bad, std::nanf(""));
        CHECK(std::isfinite(badNote.x) && std::isfinite(badNote.y));
    }
    {   // UI round 19: the mark for "more rows than shown" in the completion list and the pickers (FitMoreRowsMark)
        using namespace okayscriptide;
        CHECK(FitMoreRowsMark(0, 10, 10, 200.0f, 8.0f).len == 0.0f && FitMoreRowsMark(0, 10, 4, 200.0f, 8.0f).len == 0.0f);   // all shown
        const MoreRowsMark top = FitMoreRowsMark(0, 10, 40, 200.0f, 8.0f), end = FitMoreRowsMark(30, 10, 40, 200.0f, 8.0f);
        CHECK(top.y0 == 0.0f && top.len == 50.0f && end.y0 + end.len == 200.0f);
        const MoreRowsMark tiny = FitMoreRowsMark(500, 10, 5000, 200.0f, 8.0f);
        CHECK(tiny.len == 8.0f && tiny.y0 > 0.0f && tiny.y0 + tiny.len <= 200.0f);
        CHECK(FitMoreRowsMark(0, 10, 40, std::nanf(""), 8.0f).len == 0.0f && FitMoreRowsMark(99, 10, 40, 200.0f, 8.0f).y0 == 150.0f);
    }
    {   // UI round 20 (group 2): the Script Editor's bars and bottom panel (shared/ScriptIdeRows.hpp). The widths are the ones OkayUI
        // gives its controls, with 7.5 px a letter and an 18 px text line at 100%: a button is its text and 24 px, a small button its
        // text and 12, a check box its square (the line and 6), 8 px and its text.
        using namespace okayscriptide;
        auto text = [](const char* t, float sc) { return 7.5f * sc * (float)std::string(t).size(); };
        auto button = [&](const char* t, float sc) { return text(t, sc) + 24.0f; };
        auto small = [&](const char* t, float sc) { return text(t, sc) + 12.0f; };
        auto check = [&](const char* t, float sc) { return 18.0f * sc + 6.0f + 8.0f + text(t, sc); };
        // rows that wrap
        const FlowFit one = FitFlow({50.0f, 60.0f, 70.0f}, 10.0f, 0.0f, 200.0f);
        CHECK(one.lines == 1 && one.x[0] == 0.0f && one.x[1] == 60.0f && one.x[2] == 130.0f && one.right == 200.0f);
        const FlowFit two = FitFlow({50.0f, 60.0f, 70.0f}, 10.0f, 0.0f, 199.0f);
        CHECK(two.lines == 2 && two.line[2] == 1 && two.x[2] == 0.0f && two.right == 70.0f);
        const FlowFit after = FitFlow({50.0f, 60.0f}, 10.0f, 170.0f, 200.0f);     // 170 px are taken on the first line: nothing fits after it
        CHECK(after.lines == 2 && after.line[0] == 1 && after.x[0] == 0.0f && after.line[1] == 1 && after.x[1] == 60.0f);
        const FlowFit wide = FitFlow({500.0f, 20.0f}, 10.0f, 0.0f, 200.0f);       // wider than a line: a line of its own, at the left
        CHECK(wide.line[0] == 0 && wide.x[0] == 0.0f && wide.line[1] == 1 && wide.lines == 2);
        const FlowFit none = FitFlow({}, 10.0f, 0.0f, 200.0f), badFlow = FitFlow({std::nanf(""), 30.0f}, std::nanf(""), std::nanf(""), std::nanf(""));
        CHECK(none.lines == 1 && none.x.empty() && badFlow.x.size() == 2 && std::isfinite(badFlow.x[1]) && std::isfinite(badFlow.right));

        for (float sc : {1.0f, 1.5f}) {
            const float pad = 8.0f * sc, gap = 8.0f * sc, frameH = 32.0f * sc, lineH = 18.0f * sc;
            const float longW[3] = {check("Match case", sc), check("Whole word", sc), check("Pattern", sc)};
            const float shortW[3] = {check("Case", sc), check("Word", sc), check("Pattern", sc)};
            const float navW = button("Previous", sc) + gap + button("Next", sc) + gap + text("9999 of 9999", sc);
            const float toggleW = button("Hide Replace", sc), closeW = button("x", sc);
            // ---- the find bar: "x" and the Replace toggle are inside the row at every width, and nothing is under them ----
            for (float W : {1400.0f, 900.0f, 675.0f, 600.0f, 420.0f}) {
                const FindBarFit f = FitFindBarRow(W, pad, gap, 120.0f * sc, 480.0f * sc, longW, navW, toggleW, closeW);
                CHECK(f.closeX + closeW <= W - pad + 0.5f);
                CHECK(f.toggleX + toggleW + gap <= f.closeX + 0.5f && f.toggleX >= pad);
                CHECK(f.fieldX == pad && f.fieldW > 0.0f && f.fieldW <= 480.0f * sc && f.fieldX + f.fieldW + gap <= f.toggleX + 0.5f);
                if (W >= 600.0f) CHECK(f.fieldW >= 120.0f * sc);
                float lastRight[8] = {f.fieldX + f.fieldW, 0, 0, 0, 0, 0, 0, 0};
                auto placed = [&](float x, float w, int line) {   // after what is on its line, and inside its line's room
                    CHECK(line >= 0 && line < f.lines && line < 8);
                    CHECK(x >= pad && (lastRight[line] == 0.0f || x >= lastRight[line] + gap - 0.5f));
                    CHECK(x + w <= (line == 0 ? f.toggleX - gap : W - pad) + 0.5f);
                    lastRight[line] = x + w;
                };
                for (int i = 0; i < 3; ++i) placed(f.optX[i], longW[i], f.optLine[i]);
                placed(f.navX, navW, f.navLine);
                CHECK(f.navLine >= f.optLine[2] && f.lines == f.navLine + 1);
            }
            auto linesAt = [&](float W) { return FitFindBarRow(W, pad, gap, 120.0f * sc, 480.0f * sc, longW, navW, toggleW, closeW).lines; };
            if (sc == 1.0f) {   // 100%: one row at 900 px, Previous / Next / the count on a second row at 675 and 600
                CHECK(linesAt(1400.0f) == 1 && linesAt(900.0f) == 1 && linesAt(675.0f) == 2 && linesAt(600.0f) == 2);
                const FindBarFit f = FitFindBarRow(675.0f, pad, gap, 120.0f, 480.0f, longW, navW, toggleW, closeW);
                CHECK(f.optLine[0] == 0 && f.navLine == 1 && f.navX == pad);   // the options stay beside the field
            } else {            // 150%: two rows at 900 px; at 600 the options and Previous / Next each get a row
                CHECK(linesAt(1400.0f) == 1 && linesAt(900.0f) == 2 && linesAt(600.0f) == 3);
            }
            // A very narrow bar (review of batch 20): the field's width is never 0, which OkayUI reads as "to the right edge" (the
            // field was drawn across the pinned buttons under about 183 px at 100%). Beside the pinned buttons it keeps half its
            // least width; with less, it has the row under them and the options start on the row after.
            bool sawUnder = false, sawBeside = false;
            for (float W = 40.0f; W <= 420.0f; W += 10.0f) {
                const FindBarFit f = FitFindBarRow(W, pad, gap, 120.0f * sc, 480.0f * sc, longW, navW, toggleW, closeW);
                CHECK(f.fieldW >= 1.0f && f.fieldW <= 480.0f * sc);
                if (f.fieldLine == 0) { sawBeside = true; CHECK(f.fieldW >= 60.0f * sc - 0.5f && f.fieldX + f.fieldW + gap <= f.toggleX + 0.5f); }
                else {
                    sawUnder = true;
                    CHECK(f.fieldLine == 1 && f.optLine[0] == 2 && f.navLine >= 2 && f.lines == f.navLine + 1);
                    if (W >= pad * 2.0f + 1.0f) CHECK(f.fieldX + f.fieldW <= W - pad + 0.5f);
                }
            }
            CHECK(sawUnder && sawBeside);
            CHECK(FitFindBarRow(180.0f, pad, gap, 120.0f * sc, 480.0f * sc, longW, navW, toggleW, closeW).fieldLine == 1);   // the review's case
            // the Replace row: the field and the two buttons on one row while the field keeps 60 px; else the buttons under it
            const float replW = button("Replace", sc) + gap + button("Replace All", sc);
            for (float W = 40.0f; W <= 900.0f; W += 20.0f) {
                const ReplaceRowFit r = FitReplaceRow(W, pad, gap, 120.0f * sc, 60.0f * sc, replW);
                CHECK(r.fieldW >= 1.0f && r.fieldW <= 120.0f * sc);
                if (!r.below) CHECK(r.fieldW >= 60.0f * sc - 0.5f && pad + r.fieldW + gap + replW <= W - pad + 0.5f);
                else if (W >= pad * 2.0f + 1.0f) CHECK(pad + r.fieldW <= W - pad + 0.5f);
            }
            CHECK(!FitReplaceRow(900.0f, pad, gap, 300.0f * sc, 60.0f * sc, replW).below && FitReplaceRow(900.0f, pad, gap, 300.0f * sc, 60.0f * sc, replW).fieldW == 300.0f * sc);
            CHECK(FitReplaceRow(pad * 2.0f + gap + replW + 20.0f * sc, pad, gap, 120.0f * sc, 60.0f * sc, replW).below);
            // the bar's height counts those rows; one row with Replace is FitFindBar's "two" exactly, as before
            const FindBarRows rows = FitFindBar(frameH, sc);
            CHECK(FindBarHeight(rows, 1, false) == rows.one && FindBarHeight(rows, 1, true) == rows.two);
            CHECK(FindBarHeight(rows, 2, false) == rows.one + rows.step && FindBarHeight(rows, 3, true) == rows.one + 3.0f * rows.step);
            CHECK(rows.top + rows.step * 3.0f + frameH <= FindBarHeight(rows, 3, true) - 2.0f);   // the last row's field ends inside the bar
            CHECK(FindBarHeight(rows, 0, false) == rows.one && FindBarHeight(rows, -5, false) == rows.one);

            // ---- the three options by themselves (the sidebar's Search page) ----
            const FindOptionsFit sideWide = FitFindOptions(longW, shortW, gap, 0.0f, 600.0f);
            CHECK(!sideWide.shortWords && sideWide.flow.lines == 1);
            const FindOptionsFit sideNarrow = FitFindOptions(longW, shortW, gap, 0.0f, longW[1] + 2.0f);   // one whole word a line
            CHECK(!sideNarrow.shortWords && sideNarrow.flow.lines == 3 && sideNarrow.flow.x[2] == 0.0f);
            const FindOptionsFit sideTiny = FitFindOptions(longW, shortW, gap, 0.0f, longW[1] - 2.0f);     // a whole word does not fit: the short ones
            CHECK(sideTiny.shortWords);
            for (int i = 0; i < 3; ++i) CHECK(sideTiny.flow.x[(std::size_t)i] + shortW[i] <= longW[1] - 2.0f + 0.5f || sideTiny.flow.x[(std::size_t)i] == 0.0f);
            // the short words also when they save a line: on one line where the whole words need two (the sidebar had them on one)
            const float shortRow = shortW[0] + gap + shortW[1] + gap + shortW[2];
            const FindOptionsFit sideShort = FitFindOptions(longW, shortW, gap, 0.0f, shortRow + 1.0f);
            CHECK(sideShort.shortWords && sideShort.flow.lines == 1 && sideShort.flow.x[2] + shortW[2] <= shortRow + 1.5f);
            CHECK(!FitFindOptions(longW, shortW, gap, 0.0f, shortRow - 2.0f).shortWords);   // no line saved: the whole words, on two lines

            // ---- Find in Files: Search right after the field and inside the row; the options wrap ----
            const float labelW = text("Find in Files", sc), searchW = button("Search", sc);
            for (float W : {1400.0f, 900.0f, 675.0f, 600.0f}) {
                const float rowW = W - 16.0f * sc;
                const FindFilesFit ff = FitFindFilesRow(rowW, gap, labelW, 160.0f * sc, 360.0f * sc, searchW, longW, shortW);
                CHECK(ff.fieldX == labelW + gap && ff.fieldW >= 160.0f * sc && ff.fieldW <= 360.0f * sc);
                CHECK(ff.searchX == ff.fieldX + ff.fieldW + gap && ff.searchX + searchW <= rowW + 0.5f);
                CHECK(!ff.opts.shortWords && ff.lines == ff.opts.flow.lines);
                for (int i = 0; i < 3; ++i) {
                    const float x = ff.opts.flow.x[(std::size_t)i];
                    CHECK(x + longW[i] <= rowW + 0.5f);
                    if (ff.opts.flow.line[(std::size_t)i] == 0) CHECK(x >= ff.searchX + searchW + gap - 0.5f);
                }
            }
            CHECK(FitFindFilesRow(1400.0f, gap, labelW, 160.0f * sc, 360.0f * sc, searchW, longW, shortW).lines == 1);
            CHECK(FitFindFilesRow(600.0f - 16.0f * sc, gap, labelW, 160.0f * sc, 360.0f * sc, searchW, longW, shortW).lines == 2);
            // a very narrow panel (review of batch 20): the field's width is never 0; with under half its least width between the
            // label and Search, the field and Search go under the label
            bool filesUnder = false;
            for (float rowW = 40.0f; rowW <= 600.0f; rowW += 10.0f) {
                const FindFilesFit ff = FitFindFilesRow(rowW, gap, labelW, 160.0f * sc, 360.0f * sc, searchW, longW, shortW);
                CHECK(ff.fieldW >= 1.0f && ff.searchX == ff.fieldX + ff.fieldW + gap && ff.lines == ff.fieldLine + ff.opts.flow.lines);
                if (ff.fieldLine == 0) CHECK(ff.fieldX == labelW + gap && ff.fieldW >= 80.0f * sc - 0.5f && ff.searchX + searchW <= rowW + 0.5f);
                else {
                    filesUnder = true;
                    CHECK(ff.fieldLine == 1 && ff.fieldX == 0.0f);
                    if (rowW >= searchW + gap + 1.0f) CHECK(ff.searchX + searchW <= rowW + 0.5f);
                }
            }
            CHECK(filesUnder);

            // ---- the "changed on disk" bar: as tall as its buttons, the buttons inside it ----
            const float buttonsW = button("Load External", sc) + gap + button("Keep Mine", sc);
            const float sentence = text("player_controller.okay changed on disk, and this tab has edits.", sc);
            for (float W : {1400.0f, 900.0f, 600.0f, 400.0f, 300.0f}) {
                const NoticeBarFit n = FitNoticeBar(W, frameH, lineH, sentence, buttonsW, sc);
                CHECK(n.height >= frameH + 2.0f && n.height >= IdePx(34.0f, sc));
                CHECK(n.buttonsY >= 0.0f && n.buttonsY + frameH <= n.height);                     // the buttons' bottoms are not cut (they were)
                if (buttonsW <= W - IdePx(20.0f, sc)) CHECK(n.buttonsX >= 0.0f && n.buttonsX + buttonsW <= W - IdePx(10.0f, sc) + 0.5f);   // "Keep Mine" is inside the bar
                else CHECK(n.below && n.buttonsX == IdePx(10.0f, sc));   // narrower than the two buttons: they start at the left
                CHECK(n.textW > 0.0f && n.textX + n.textW <= W + 0.5f && n.textY + lineH <= n.height);
                if (!n.below) CHECK(n.textX + n.textW + IdePx(10.0f, sc) <= n.buttonsX + 0.5f);   // the sentence ends before the buttons
                else CHECK(n.textY + lineH <= n.buttonsY);                                        // or is above them
            }
            CHECK(!FitNoticeBar(1400.0f, frameH, lineH, sentence, buttonsW, sc).below && FitNoticeBar(300.0f, frameH, lineH, sentence, buttonsW, sc).below);
            CHECK(FitNoticeBar(1400.0f, frameH, lineH, sentence, buttonsW, sc).textW == sentence);   // not cut when there is room

            // ---- a loading bar's row: a field's height and 6 px, Cancel as wide as its text and inside the strip ----
            const float cancelW = button("Cancel", sc);
            for (float W : {1400.0f, 900.0f, 600.0f}) {
                const WorkRowFit r = FitWorkRow(W, frameH, cancelW, sc);
                CHECK(r.rowH >= frameH + 6.0f * sc - 0.5f && r.itemH >= frameH && r.rowH >= IdePx(28.0f, sc));
                CHECK(r.cancelX + cancelW <= W - IdePx(10.0f, sc) + 0.5f);
                CHECK(r.barX == r.labelW && r.labelW <= IdePx(260.0f, sc) && r.barW >= IdePx(40.0f, sc) && r.barX + r.barW < r.cancelX);
            }
            CHECK(FitWorkRow(0.0f, frameH, 0.0f, sc).rowH == FitWorkRow(900.0f, frameH, cancelW, sc).rowH);   // the height does not need the width
            if (sc == 1.0f) CHECK(FitWorkRow(900.0f, 20.0f, 70.0f, 1.0f).rowH == 28.0f && FitWorkRow(900.0f, 20.0f, 70.0f, 1.0f).barW == 900.0f - 80.0f - 14.0f - 260.0f);

            // ---- the Debugger: the step buttons are inside a 600 px panel, the boxes never under their least width ----
            const std::vector<float> steps = {small("Continue (F8)", sc), small("Step Over (F10)", sc), small("Step Into (F11)", sc), small("Step Out (Shift+F11)", sc)};
            const float room = 600.0f - 16.0f * sc;
            const FlowFit stepFit = FitFlow(steps, 6.0f * sc, 0.0f, room);
            for (std::size_t i = 0; i < steps.size(); ++i) CHECK(stepFit.x[i] >= 0.0f && stepFit.x[i] + steps[i] <= room + 0.5f);
            CHECK(stepFit.lines == (sc == 1.0f ? 1 : 2));
            const float minW = 180.0f * sc, minH = 96.0f * sc;
            for (float W = 200.0f; W <= 1600.0f; W += 25.0f) {
                const DebugColumnsFit c = FitDebugColumns(W, 150.0f, minW, minH);
                CHECK(c.colW >= minW && c.perRow >= 1 && c.perRow <= 3 && c.rows * c.perRow >= 3);
                if (W >= minW + 16.0f) CHECK(c.colW * (float)c.perRow + c.gap * (float)(c.perRow - 1) <= W - 16.0f + 0.5f);   // inside the panel
                if (c.rows == 1) CHECK(c.colH == 150.0f && !c.scroll && c.colW == (W - 24.0f) / 3.0f);                      // as before
                else CHECK(c.colH >= minH && c.scroll == (c.colH * (float)c.rows + c.gap * (float)(c.rows - 1) > 150.5f));
            }
            CHECK(FitDebugColumns(600.0f, 150.0f, minW, minH).perRow == (sc == 1.0f ? 3 : 2));
            CHECK(FitDebugColumns(1200.0f, 150.0f, minW, minH).perRow == 3 && FitDebugColumns(300.0f, 150.0f, minW, minH).perRow == 1);
        }
        const DebugColumnsFit badCols = FitDebugColumns(std::nanf(""), std::nanf(""), std::nanf(""), std::nanf(""));
        CHECK(std::isfinite(badCols.colW) && std::isfinite(badCols.colH) && badCols.perRow >= 1);
        const NoticeBarFit badBar = FitNoticeBar(std::nanf(""), std::nanf(""), std::nanf(""), std::nanf(""), std::nanf(""), -1.0f);
        CHECK(std::isfinite(badBar.height) && badBar.height >= 34.0f && std::isfinite(badBar.buttonsX));
        const float nanW[3] = {std::nanf(""), std::nanf(""), std::nanf("")};
        const FindBarFit badFind = FitFindBarRow(std::nanf(""), std::nanf(""), std::nanf(""), std::nanf(""), std::nanf(""), nanW, std::nanf(""), std::nanf(""), std::nanf(""));
        CHECK(std::isfinite(badFind.fieldW) && std::isfinite(badFind.closeX) && badFind.lines >= 1);

        // ---- the status line: the left text has the room that is there and no more; the block is left out before the file is cut ----
        CHECK(StatusLeftRoom(500.0f) == 470.0f && StatusLeftRoom(30.0f) == 0.0f && StatusLeftRoom(12.0f) == 0.0f && StatusLeftRoom(std::nanf("")) == 0.0f);
        // the right side's words: one is drawn only while the left text keeps its 40 px after it (it always had them, by drawing over)
        CHECK(StatusRightWordFits(500.0f, 100.0f, 40.0f) && StatusRightWordFits(170.0f, 100.0f, 40.0f) && !StatusRightWordFits(169.0f, 100.0f, 40.0f));
        CHECK(!StatusRightWordFits(60.0f, 100.0f, 40.0f) && !StatusRightWordFits(std::nanf(""), 10.0f, 40.0f) && !StatusRightWordFits(500.0f, std::nanf(""), 40.0f));
        CHECK(StatusLeftParts(470.0f, 300.0f) == 2 && StatusLeftParts(470.0f, 471.0f) == 1 && StatusLeftParts(0.0f, 10.0f) == 0);

        // ---- a long text in a tooltip: lines of at most 90 characters, broken at spaces, whole characters ----
        CHECK(TipLines("short") == "short" && TipLines("") == "");
        std::string sentenceText;
        for (int i = 0; i < 40; ++i) sentenceText += "word" + std::to_string(i) + " ";
        const std::string tip = TipLines(sentenceText, 30);
        std::size_t longest = 0, lineLen = 0, breaks = 0;
        for (char ch : tip) { if (ch == '\n') { longest = std::max(longest, lineLen); lineLen = 0; ++breaks; } else ++lineLen; }
        CHECK(std::max(longest, lineLen) <= 30 && breaks >= 5);
        std::string unbroken = tip;
        std::replace(unbroken.begin(), unbroken.end(), '\n', ' ');
        CHECK(unbroken == sentenceText);                                             // nothing lost, only spaces turned into line ends
        const std::string kanaLine(std::string("\xE3\x83\x97") + "\xE3\x83\xAC" + "\xE3\x82\xA4" + "\xE3\x83\xA4" + "\xE3\x83\xBC");   // five 3-byte letters
        CHECK(TipLines(kanaLine, 2) == std::string("\xE3\x83\x97\xE3\x83\xAC") + "\n" + "\xE3\x82\xA4\xE3\x83\xA4" + "\n" + "\xE3\x83\xBC");
        const std::string huge = TipLines(std::string(5000, 'x'), 90);
        CHECK(huge.size() <= 910 && huge.compare(huge.size() - 3, 3, "...") == 0);   // a tooltip holds 1 KB
        CHECK(TipLines("a\nb", 90) == "a\nb");
    }
    {   // UI round 19: a shortened label never ends in half a character (okaypanels::HierEllipsize, which the Script Editor's Fit now
        // uses with "..."; it cut one byte at a time). One pixel a byte here, so the cut is easy to see.
        auto w1 = [](const std::string& t) { return (float)t.size(); };
        auto validUtf8 = [](const std::string& t) {
            for (std::size_t i = 0; i < t.size();) {
                const unsigned char c = (unsigned char)t[i];
                const std::size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
                if (n == 0 || i + n > t.size()) return false;
                for (std::size_t k = 1; k < n; ++k) if (((unsigned char)t[i + k] & 0xC0) != 0x80) return false;
                i += n;
            }
            return true;
        };
        auto ends = [](const std::string& t) { return t.size() >= 3 && t.compare(t.size() - 3, 3, "...") == 0; };
        const std::string accented = "Jos\xC3\xA9" "Mu\xC3\xB1oz\xC3\x89t\xC3\xA9.okay";                 // JoséMuñozÉté.okay
        const std::string kana = "\xE3\x83\x97\xE3\x83\xAC\xE3\x82\xA4\xE3\x83\xA4\xE3\x83\xBC.okay";   // プレイヤー.okay
        const std::string emoji = "ship\xF0\x9F\x9A\x80\xF0\x9F\x9A\x80\xF0\x9F\x9A\x80.lua";            // four-byte characters
        for (const std::string& name : {accented, kana, emoji})
            for (float maxW = 0.0f; maxW <= (float)name.size() + 2.0f; maxW += 1.0f) {
                const std::string cut = okaypanels::HierEllipsize(name, maxW, w1, "...", -1.0e30f);
                CHECK(validUtf8(cut));
                if (maxW >= (float)name.size()) CHECK(cut == name);
                else { CHECK(ends(cut)); CHECK(w1(cut) <= std::max(maxW, 3.0f)); CHECK(name.compare(0, cut.size() - 3, cut, 0, cut.size() - 3) == 0); }
            }
        CHECK(okaypanels::HierEllipsize(accented, 7.0f, w1, "...", -1.0e30f) == "Jos...");                // one byte of room after "Jos": the two-byte letter is left out whole
        CHECK(okaypanels::HierEllipsize(accented, 8.0f, w1, "...", -1.0e30f) == "Jos\xC3\xA9...");
        CHECK(okaypanels::HierEllipsize("abcdefghij", 6.0f, w1, "...", -1.0e30f) == "abc...");            // the same cut as before for plain letters
        CHECK(okaypanels::HierEllipsize("abcdefghij", -5.0f, w1, "...", -1.0e30f) == "...");              // no room at all: the dots alone, as before
        // the same answers as dropping one character at a time (the old way), with far fewer measurements
        int measured = 0;
        auto counted = [&](const std::string& t) { ++measured; return (float)t.size(); };
        const std::string longName(4000, 'x');
        CHECK(okaypanels::HierEllipsize(longName, 103.0f, counted, "...", -1.0e30f) == std::string(100, 'x') + "...");
        CHECK(measured <= 16);
        CHECK(okaypanels::HierEllipsize("abcdefghijklmnopqrstuvwxyz", 15.0f, w1) == "abcdefghijkl\xE2\x80\xA6");   // the default "…" is unchanged
        CHECK(okaypanels::HierEllipsize("abcdefghijklmnopqrstuvwxyz", 8.0f, w1).size() == 26);                       // and so is "under 12 px: not cut"
    }
    {   // UI round 21 (the owner's "fix the UI for my visual script and script editor", group 3): the Script Editor's sidebar pages and
        // dialog boxes (shared/ScriptIdeRows.hpp)
        using namespace okayscriptide;
        // ---- New Script / New Program / New Module: a field and its label stay inside the box ----
        // the box is 460 px, or the app's width less 20; its padding is 14 px a side; the widest label ("Language") about 66 px
        for (float scale : {1.0f, 1.5f})
            for (float appW : {400.0f, 480.0f, 900.0f, 240.0f, 120.0f}) {
                const float inner = DialogInnerWidth(appW, IdePx(460.0f, scale), scale);
                CHECK(inner <= std::max(0.0f, appW - IdePx(20.0f, scale) - IdePx(28.0f, scale)) + 0.01f && inner <= IdePx(460.0f, scale) - IdePx(28.0f, scale) + 0.01f);
                const float labelW = 66.0f * scale, gap = IdePx(8.0f, scale);
                const float fieldW = LabelledFieldWidth(inner, labelW, gap, IdePx(300.0f, scale));
                CHECK(fieldW >= 1.0f && fieldW <= IdePx(300.0f, scale));
                if (inner >= labelW + gap + 1.0f) CHECK(fieldW + gap + labelW <= inner + 0.01f);   // the label ends inside the box
            }
        CHECK(DialogInnerWidth(900.0f, 460.0f, 1.0f) == 432.0f && LabelledFieldWidth(432.0f, 66.0f, 8.0f, 300.0f) == 300.0f);   // a wide app: as before
        CHECK(DialogInnerWidth(400.0f, 460.0f, 1.0f) == 352.0f && LabelledFieldWidth(352.0f, 66.0f, 8.0f, 300.0f) == 278.0f);   // 400 px: narrower, the label whole
        CHECK(LabelledFieldWidth(0.0f, 66.0f, 8.0f, 300.0f) == 1.0f && LabelledFieldWidth(std::nanf(""), 66.0f, 8.0f, 300.0f) == 1.0f);   // never 0: OkayUI reads 0 as "to the edge"
        // ---- New File / Rename / Delete: the field was a fixed 450 px in a box that is 430 px in a 450 px app ----
        CHECK(DialogInnerWidth(450.0f, 480.0f, 1.0f) == 402.0f);
        CHECK(std::min(450.0f, DialogInnerWidth(450.0f, 480.0f, 1.0f)) <= 430.0f - 28.0f);
        CHECK(std::min(450.0f, DialogInnerWidth(900.0f, 480.0f, 1.0f)) == 450.0f);   // a wide app: the old 450 px
        CHECK(DialogInnerWidth(0.0f, 480.0f, 1.0f) == 0.0f && DialogInnerWidth(std::nanf(""), 480.0f, 1.0f) == 0.0f);

        // ---- the empty code area's hints: one shortcut per line when the pair does not fit (7.5 px a letter here) ----
        auto w75 = [](const std::string& t) { return 7.5f * (float)t.size(); };
        const std::string pair = "Go to File: Ctrl+Shift+N    Find in Files: Ctrl+Shift+F", three = "Save: Ctrl+S    Close tab: Ctrl+W    Project tree: Alt+1";
        CHECK(SplitHintLine(pair, 700.0f, w75) == std::vector<std::string>{pair});                    // it fits: one line, as before
        const std::vector<std::string> split = SplitHintLine(pair, 430.0f - 32.0f, w75);              // a 430 px code area (a 600 px panel)
        CHECK(split == (std::vector<std::string>{"Go to File: Ctrl+Shift+N", "Find in Files: Ctrl+Shift+F"}));
        for (const std::string& part : split) CHECK(w75(part) <= 430.0f - 32.0f);
        CHECK(SplitHintLine(three, 300.0f, w75) == (std::vector<std::string>{"Save: Ctrl+S", "Close tab: Ctrl+W", "Project tree: Alt+1"}));
        CHECK(SplitHintLine("Pick a script in the tree", 50.0f, w75) == std::vector<std::string>{"Pick a script in the tree"});   // nothing to split at
        CHECK(SplitHintLine("", 50.0f, w75) == std::vector<std::string>{""} && SplitHintLine("a    ", 1.0f, w75) == std::vector<std::string>{"a"});

        // ---- one row of the Problems list, Find results and Uses ----
        const ListRowWords err = MakeProblemRow(0, 12, "expected an expression"), warn = MakeProblemRow(1, 7, "the variable 'speed' is never used");
        CHECK(err.main == "expected an expression" && err.right == "12" && err.rightShort == "12");   // the message is first; the line is at the right
        CHECK(err.tip == "Error on line 12:\nexpected an expression" && warn.tip == "Warning on line 7:\nthe variable 'speed' is never used");
        CHECK(err.mark == ListMark_Error && warn.mark == ListMark_Warning && err.mark != warn.mark);   // an error and a warning: different marks (kError, kWarn)
        CHECK(MakeProblemRow(2, 3, "a note").mark == ListMark_Warning && MakeProblemRow(2, 3, "a note").tip.find("Warning on line 3") == 0);   // as the status line counts it
        const ListRowWords other = MakeProblemRow(0, 4, "unknown name 'spped'", "Assets/Scripts/Enemy.lua");
        CHECK(other.main == "unknown name 'spped'" && other.right == "Enemy.lua:4" && other.rightShort == "4");
        CHECK(other.tip == "Error in Assets/Scripts/Enemy.lua, line 4:\nunknown name 'spped'");        // the whole path is in the tooltip
        const std::string longMsg(300, 'm');
        CHECK(MakeProblemRow(1, 1, longMsg).main == longMsg && MakeProblemRow(1, 1, longMsg).tip.find('\n', 20) != std::string::npos);   // the tooltip's lines are broken
        const ListRowWords found = MakePlaceRow("Assets/Scripts/Player.okay", 31, "\t    var speed = 6");
        CHECK(found.main == "var speed = 6" && found.right == "Player.okay:31" && found.rightShort == "31" && found.mark == ListMark_None);
        CHECK(found.tip == "Assets/Scripts/Player.okay, line 31\nvar speed = 6");
        CHECK(MakePlaceRow("a.lua", 2, "   ").main.empty() && MakePlaceRow("a.lua", 2, "   ").tip == "a.lua, line 2");
        CHECK(ListRowFileName("C:\\game\\Assets\\x.okay") == "x.okay" && ListRowFileName("x.okay") == "x.okay" && ListRowFileName("") == "");
        for (float scale : {1.0f, 1.5f})
            for (float rowW : {136.0f, 162.0f, 226.0f, 400.0f, 884.0f, 60.0f, 20.0f, 0.0f}) {   // the sidebar at its narrowest and widest, the bottom panel
                const float lineH = 18.0f * scale, mainW = 260.0f * scale, rightW = 96.0f * scale, shortW = 16.0f * scale;
                for (bool mark : {false, true}) {
                    const ListRowFit f = FitListRow(rowW, lineH, mark, mainW, rightW, shortW, scale);
                    const float shown = f.right == 2 ? rightW : f.right == 1 ? shortW : 0.0f;
                    CHECK(f.mainW >= 0.0f && f.mainX >= 0.0f);
                    if (mark) { CHECK(f.markR >= 2.0f && f.markX - f.markR >= 0.0f && f.markX + f.markR <= f.mainX); }   // the mark is before the text
                    else CHECK(f.markR == 0.0f);
                    if (f.right) {
                        CHECK(f.mainX + f.mainW <= f.rightX + 0.01f);                     // the message ends before the place
                        CHECK(f.rightX + shown <= rowW + 0.01f && f.rightX >= f.mainX);   // the place is inside the row
                    } else if (rowW > 0.0f) CHECK(f.mainX + f.mainW <= std::max(rowW, f.mainX) + 0.01f);
                }
            }
        {
            const ListRowFit wide = FitListRow(884.0f, 18.0f, true, 260.0f, 96.0f, 16.0f, 1.0f);
            CHECK(wide.right == 2 && wide.mainW >= 260.0f);                               // the bottom panel: nothing is cut
            const ListRowFit side = FitListRow(162.0f, 18.0f, true, 260.0f, 96.0f, 16.0f, 1.0f);
            CHECK(side.right == 1 && side.mainW >= 100.0f);                               // the sidebar: the message keeps the row, the line number alone at the right
            const ListRowFit sideOld = FitListRow(162.0f, 18.0f, true, 260.0f, 16.0f, 16.0f, 1.0f);
            CHECK(sideOld.right == 2 && sideOld.mainW >= 100.0f);                         // a problem of the shown file: its line number
            // "warning line 12: " took about 110 px of that row before; now the message has all but the mark and the number
            CHECK(sideOld.mainW > 162.0f - 60.0f);
            CHECK(FitListRow(30.0f, 18.0f, true, 260.0f, 96.0f, 16.0f, 1.0f).right == 0); // too narrow for a place: the tooltip has it
            CHECK(FitListRow(std::nanf(""), 18.0f, true, 10.0f, 10.0f, 10.0f, 1.0f).mainW == 0.0f);
        }

        // ---- a narrow list of places in several files names each file once, above its rows ----
        CHECK(ListGroupsByFile(136.0f, 1.0f) && ListGroupsByFile(226.0f, 1.0f) && !ListGroupsByFile(320.0f, 1.0f) && !ListGroupsByFile(884.0f, 1.0f));
        CHECK(ListGroupsByFile(400.0f, 1.5f) && !ListGroupsByFile(480.0f, 1.5f) && !ListGroupsByFile(std::nanf(""), 1.0f));
        // ---- a Local History row keeps the hour in a narrow list ----
        CHECK(HistoryRowText("2025-11-24 16:31:02", "saved", 400.0f, w75) == "2025-11-24 16:31:02  saved");
        CHECK(HistoryRowText("2025-11-24 16:31:02", "saved", 150.0f, w75) == "11-24 16:31  saved");
        CHECK(HistoryRowText("2025-11-24 16:31:02", "saved", 100.0f, w75) == "11-24 16:31" && HistoryRowText("2025-11-24 16:31:02", "", 100.0f, w75) == "11-24 16:31");
        CHECK(HistoryRowText("", "saved", 10.0f, w75) == "  saved" && HistoryRowText("16:31", "", 10.0f, w75) == "16:31");   // not a full time: as it is

        // ---- the Outline page's sizes follow the text line ----
        const OutlineRowFit o100 = FitOutlineRow(18.0f), o150 = FitOutlineRow(27.0f);
        CHECK(o100.box == 14.0f && o100.pad == 4.0f && o100.memberIndent == 14.0f && o100.nameX == 20.0f && o100.numberPad == 8.0f);   // the old numbers
        CHECK(FitOutlineRow(19.0f).box == 14.0f && FitOutlineRow(0.0f).box == 14.0f && FitOutlineRow(std::nanf("")).box == 14.0f);
        CHECK(o150.box >= 20.0f && o150.box <= 27.0f && o150.nameX > o150.box + 4.0f && o150.memberIndent == o150.box);   // 150%: a box the letter fits in, the name clear of it
        CHECK(OutlineNameRoom(o100, 162.0f, 24.0f, 8.0f) == 162.0f - 24.0f - 8.0f - 16.0f);   // the name ends 8 px before the number
        CHECK(OutlineNameRoom(o100, 20.0f, 24.0f, 8.0f) == 0.0f);

        // ---- a name in the Files tree is fitted to its row ----
        // a row 82 px wide in a sidebar at its narrowest: the name starts 6 + 24 px in; while the list does not scroll it may run
        // 15 px past the row (the room kept for the scroll bar), so "Enemy.lua" (64 px) shows whole as it did; while it scrolls,
        // 4 px, and the name is cut
        CHECK(TreeNameRoom(82.0f, 24.0f, 6.0f, 15.0f) == 67.0f && TreeNameRoom(82.0f, 24.0f, 6.0f, 4.0f) == 56.0f);
        CHECK(TreeNameRoom(10.0f, 24.0f, 6.0f, 4.0f) == 0.0f && TreeNameRoom(std::nanf(""), 24.0f, 6.0f, 4.0f) == 0.0f && TreeNameRoom(82.0f, 24.0f, 6.0f, -9.0f) == 52.0f);
        CHECK(TidyCutName("Enemy....") == "Enemy..." && TidyCutName("Player.o...") == "Player.o..." && TidyCutName("...") == "..." && TidyCutName("") == "");

        // ---- "is that file there?" is asked from the disk when the name changes, not on every frame ----
        AskOnce once;
        int asked = 0;
        auto ask = [&](const std::string& k) { ++asked; return k == "Assets/Scripts/Player.okay"; };
        for (int frame = 0; frame < 120; ++frame) CHECK(!once.Get("Assets/Scripts/NewScript.okay", ask));
        CHECK(asked == 1);                                           // 120 frames with the box open: one look at the disk (it was 240)
        CHECK(once.Get("Assets/Scripts/Player.okay", ask) && once.Get("Assets/Scripts/Player.okay", ask) && asked == 2);   // the name changed
        CHECK(!once.Get("Assets/Scripts/Player.lua", ask) && asked == 3);                                                  // the language changed
        once.Forget();                                               // the box was opened again
        CHECK(!once.Get("Assets/Scripts/Player.lua", ask) && asked == 4);
    }
    {   // Two fixes after the group 3 pictures: the Output panel wraps long lines (it cut them at its edge, "...or put oka"), and the
        // status line after Check All Scripts says one of each in the singular (it said "1 warnings").
        using namespace okayscriptide;
        auto w = [](const std::string& t) { return 10.0f * (float)t.size(); };   // 10 px a letter
        auto joined = [](const std::vector<std::string>& v) { std::string o; for (const auto& p : v) o += p; return o; };
        CHECK(BreakOutputLine("hello", 100.0f, w) == std::vector<std::string>{"hello"});            // it fits: one row, as before
        CHECK(BreakOutputLine("", 100.0f, w) == std::vector<std::string>{""});                      // an empty line keeps its row
        const std::string msg = "error: no compiler found, install it or put okayscript on the PATH";
        const std::vector<std::string> rows = BreakOutputLine(msg, 200.0f, w);
        CHECK(rows.size() > 1);
        bool fit = true; for (const auto& r : rows) fit = fit && w(r) <= 200.0f;
        CHECK(fit);                                                                                   // no row runs past the list
        CHECK(rows.front() == "error: no compiler" && rows.back() == "the PATH");                   // broken at spaces
        std::string back; for (std::size_t i = 0; i < rows.size(); ++i) back += (i ? " " : "") + rows[i];
        CHECK(back == msg);                                                                           // every character kept (the break spaces go)
        CHECK(BreakOutputLine("    indented line", 120.0f, w) == (std::vector<std::string>{"    indented", "line"}));   // the indent stays
        const std::vector<std::string> path = BreakOutputLine("/home/user/Assets/Scripts/Player.okay:12", 100.0f, w);  // no space in it
        CHECK(path.size() == 4 && joined(path) == "/home/user/Assets/Scripts/Player.okay:12" && path[0].size() == 10);
        const std::vector<std::string> utf = BreakOutputLine("\xc3\xa9\xc3\xa9\xc3\xa9", 25.0f, w);   // "eee" with accents: 2 bytes a letter
        CHECK(utf.size() == 3 && utf[0] == "\xc3\xa9");                                                   // a letter is never cut in half
        CHECK(BreakOutputLine("abc", 0.0f, w).size() == 3 && BreakOutputLine("abc", std::nanf(""), w).size() == 3);   // no room: one letter a row, and it ends

        CHECK(CheckAllNotice(3, 2, 1, 2) == "Checked 3 scripts: 2 errors, 1 warning in 2 files");
        CHECK(CheckAllNotice(1, 1, 0, 1) == "Checked 1 script: 1 error, 0 warnings in 1 file");
        CHECK(CheckAllNotice(0, 0, 0, 0) == "Checked 0 scripts: 0 errors, 0 warnings in 0 files");
    }
    TEST_MAIN_RESULT();
}
