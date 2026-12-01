#pragma once
// The Pen of shared/HierarchyPanelModel.hpp (HierDrawIcon and friends) on an OkayUI draw list: the editor's OkayUI Hierarchy
// (okayui/screens/OkayUIEditorPanels.cpp) and the Engine C interface's okay_ui_icon (engine/src/CApi/Ui.cpp) draw the shared
// icons through it. One copy (rule 19c); moved out of OkayUIEditorPanels.cpp. Written for this project from the OkayUI interface.
#include "okay/UI/OkayUI.hpp"

#include <algorithm>
#include <cstdint>

namespace okaypanels {

struct OkayUIPen {
    const OkayUI::DrawList& dl;
    void line(float x0, float y0, float x1, float y1, std::uint32_t c, float t) { dl.AddLine(OkayUI::Vec2{x0, y0}, OkayUI::Vec2{x1, y1}, c, t); }
    void rect(float x0, float y0, float x1, float y1, std::uint32_t c, float r, float t) { dl.AddRect(OkayUI::Vec2{x0, y0}, OkayUI::Vec2{x1, y1}, c, r, t); }
    void rectFilled(float x0, float y0, float x1, float y1, std::uint32_t c, float r) { dl.AddRectFilled(OkayUI::Vec2{x0, y0}, OkayUI::Vec2{x1, y1}, c, r); }
    void circle(float cx, float cy, float r, std::uint32_t c, int seg, float t) { dl.AddCircle(OkayUI::Vec2{cx, cy}, r, c, seg, t); }
    void circleFilled(float cx, float cy, float r, std::uint32_t c, int seg) { dl.AddCircleFilled(OkayUI::Vec2{cx, cy}, r, c, seg); }
    void triangleFilled(float ax, float ay, float bx, float by, float cx, float cy, std::uint32_t c) {
        dl.AddTriangleFilled(OkayUI::Vec2{ax, ay}, OkayUI::Vec2{bx, by}, OkayUI::Vec2{cx, cy}, c);
    }
    void polyline(const float* xy, int n, std::uint32_t c, bool closed, float t) {
        OkayUI::Vec2 pts[16];
        n = std::min(n, 16);
        for (int i = 0; i < n; ++i) pts[i] = OkayUI::Vec2{xy[i * 2], xy[i * 2 + 1]};
        dl.AddPolyline(pts, n, c, closed, t);
    }
    void arc(float cx, float cy, float r, float a0, float a1, int seg, std::uint32_t c, float t) {
        dl.PathClear(); dl.PathArcTo(OkayUI::Vec2{cx, cy}, r, a0, a1, seg); dl.PathStroke(c, false, t);
    }
    void text(float x, float y, std::uint32_t c, const char* s) { dl.AddText(OkayUI::Vec2{x, y}, c, s); }
};

} // namespace okaypanels
