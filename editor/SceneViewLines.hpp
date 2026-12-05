// World-to-screen drawing for the Scene view's tool overlays: project a point with the view-projection matrix, and draw
// a world segment clipped to the near plane (so a line that passes behind the camera still draws its visible part).
// LevelTools.cpp, SplineTools.cpp and NavigationWindow.cpp each had this same struct (dedup round 2, 2026-12-05).
// Written from the usual clip-space rules (a point is in front of the near plane when z + w > 0).
#pragma once

#include "okay/Math/Mat4.hpp"
#include "okay/Math/Vec4.hpp"
#include "imgui.h"

namespace oked {

// The 12 edges of a box whose 8 corners are numbered by bits (bit 0: +x, bit 1: +y, bit 2: +z), as index pairs:
// the -z face, the +z face, then the four edges between them.
// dup-allow on the next line: editor/main.cpp keeps its own copy until the renderer branches stop changing that file.
inline constexpr int kBoxEdges[12][2] = {{0, 1}, {1, 3}, {3, 2}, {2, 0}, {4, 5}, {5, 7}, {7, 6}, {6, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};   // dup-allow: main.cpp's copy is off limits this round

struct SceneViewLines {
    const okay::Mat4* vp; ImVec2 center, size;
    okay::Vec4 Clip(const okay::Vec3& p) const { return (*vp) * okay::Vec4{p, 1}; }
    ImVec2 Project(const okay::Vec4& c) const {
        return ImVec2(center.x + (c.x / c.w) * size.x * 0.5f, center.y - (c.y / c.w) * size.y * 0.5f);
    }
    bool ToScreen(const okay::Vec3& p, ImVec2& out) const {
        const okay::Vec4 c = Clip(p);
        if (c.z + c.w <= 0.0f || c.w <= 1e-5f) return false;
        out = Project(c);
        return true;
    }
    // A world segment clipped to the near plane.
    void Line(ImDrawList* dl, const okay::Vec3& wa, const okay::Vec3& wb, ImU32 col, float th) const {
        okay::Vec4 a = Clip(wa), b = Clip(wb);
        const float da = a.z + a.w, db = b.z + b.w;
        if (da <= 0.0f && db <= 0.0f) return;
        auto lerp = [](const okay::Vec4& p, const okay::Vec4& q, float t) {
            return okay::Vec4{p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t, p.z + (q.z - p.z) * t, p.w + (q.w - p.w) * t};
        };
        if (da <= 0.0f) a = lerp(a, b, (0.0f - da) / (db - da) + 1e-4f);
        else if (db <= 0.0f) b = lerp(b, a, (0.0f - db) / (da - db) + 1e-4f);
        if (a.w <= 1e-5f || b.w <= 1e-5f) return;
        dl->AddLine(Project(a), Project(b), col, th);
    }
};

}  // namespace oked
