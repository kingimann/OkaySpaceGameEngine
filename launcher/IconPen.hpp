#pragma once
// The pen the launcher's line icons are drawn with (NavIcons.cpp): it scales points and stroke widths together around the icon's centre,
// so an icon at a UI scale of 150% is a bigger icon, not a thinner one. Moved out of NavIcons.cpp so a test can draw with it.
#include "imgui.h"   // OkayUI's (okayui/probe)
#include <vector>

namespace okl {

// The icons below are written for a 15 px box and a 1.6 px pen, around their centre. The pen draws them at the UI scale (sizes and
// stroke widths grow together, so an icon at 150% is a bigger icon and not a thinner one), through the draw list's anti-aliased
// strokes and fills.
struct IconPen {
    ImDrawList* dl; ImVec2 c; float k;
    ImVec2 P(ImVec2 p) const { return ImVec2(c.x + (p.x - c.x) * k, c.y + (p.y - c.y) * k); }
    void AddRect(ImVec2 a, ImVec2 b, ImU32 col, float rounding, int flags, float t) const { dl->AddRect(P(a), P(b), col, rounding * k, flags, t * k); }
    void AddLine(ImVec2 a, ImVec2 b, ImU32 col, float t) const { dl->AddLine(P(a), P(b), col, t * k); }
    void AddCircle(ImVec2 o, float rad, ImU32 col, int segs, float t) const { dl->AddCircle(P(o), rad * k, col, segs, t * k); }
    void AddCircleFilled(ImVec2 o, float rad, ImU32 col, int segs) const { dl->AddCircleFilled(P(o), rad * k, col, segs); }
    void AddTriangleFilled(ImVec2 a, ImVec2 b, ImVec2 e, ImU32 col) const { dl->AddTriangleFilled(P(a), P(b), P(e), col); }
    void AddTriangle(ImVec2 a, ImVec2 b, ImVec2 e, ImU32 col, float t) const { dl->AddTriangle(P(a), P(b), P(e), col, t * k); }
    void AddPolyline(const ImVec2* pts, int n, ImU32 col, int flags, float t) const {
        std::vector<ImVec2> q(n > 0 ? (std::size_t)n : 0u);   // as long as the outline: no point is ever cut (16 were kept before)
        for (int i = 0; i < n; ++i) q[(std::size_t)i] = P(pts[i]);
        dl->AddPolyline(q.data(), n, col, flags, t * k);
    }
    void AddBezierCubic(ImVec2 a, ImVec2 b, ImVec2 e, ImVec2 f, ImU32 col, float t) const { dl->AddBezierCubic(P(a), P(b), P(e), P(f), col, t * k); }
    void PathArcTo(ImVec2 o, float rad, float a0, float a1, int segs) const { dl->PathArcTo(P(o), rad * k, a0, a1, segs); }
    void PathLineTo(ImVec2 p) const { dl->PathLineTo(P(p)); }
    void PathStroke(ImU32 col, int flags, float t) const { dl->PathStroke(col, flags, t * k); }
};

} // namespace okl
