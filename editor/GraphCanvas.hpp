#pragma once
// The pieces the editor's node-graph canvases share: the Animator (AnimatorWindow.cpp), the Behavior Tree
// (BehaviorTreeWindow.cpp) and the Dialogue (DialogueWindow.cpp) windows. Each window keeps its own nodes and
// selection; this file only holds what they draw and handle the same way: zoom about the mouse, "frame all",
// the background grid, the minimap, box select, panning, arrow-key nudges, the status line, the side-panel
// splitter, the inline rename field and the warning glyph. Written for this editor (docs/engine/shared_code.md).
#ifndef IMGUI_DEFINE_MATH_OPERATORS
#define IMGUI_DEFINE_MATH_OPERATORS
#endif
#include "EditorWidgets.hpp"   // AccentCol
#include "imgui.h"
#include "imgui_internal.h"    // ImRect, ImMin / ImMax

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>

namespace oked::graphcanvas {

inline ImU32 Col(float r, float g, float b, float a = 1.0f) { return ImGui::GetColorU32(ImVec4(r, g, b, a)); }
inline ImU32 WarnCol(float a = 1.0f) { return Col(0.95f, 0.75f, 0.25f, a); }
inline ImU32 ErrCol(float a = 1.0f) { return Col(0.95f, 0.38f, 0.35f, a); }
inline ImU32 PlayCol(float a = 1.0f) { return Col(0.95f, 0.70f, 0.20f, a); }

// A small warning / error triangle with "!" in it, centred on c.
inline void DrawWarnGlyph(ImDrawList* dl, ImVec2 c, float r, ImU32 col) {
    dl->AddTriangleFilled(ImVec2(c.x, c.y - r), ImVec2(c.x + r * 0.95f, c.y + r * 0.75f), ImVec2(c.x - r * 0.95f, c.y + r * 0.75f), col);
    const ImU32 ink = Col(0.1f, 0.1f, 0.1f);
    dl->AddLine(ImVec2(c.x, c.y - r * 0.35f), ImVec2(c.x, c.y + r * 0.2f), ink, std::max(1.0f, r * 0.22f));
    dl->AddCircleFilled(ImVec2(c.x, c.y + r * 0.45f), std::max(1.0f, r * 0.14f), ink);
}

// The mouse wheel zooms (0.25x to 2.5x) about the point under the mouse, while the canvas is hovered and Ctrl is up.
inline void WheelZoom(bool canvasHovered, ImVec2 org, ImVec2& pan, float& zoom) {
    const ImGuiIO& io = ImGui::GetIO();
    if (!canvasHovered || io.MouseWheel == 0.0f || io.KeyCtrl) return;
    const ImVec2 g = (io.MousePos - org - pan) / zoom;
    zoom = std::clamp(zoom * (io.MouseWheel > 0.0f ? 1.12f : 1.0f / 1.12f), 0.25f, 2.5f);
    pan = io.MousePos - org - g * zoom;
}

// "Frame all": fit the graph box [x0, x1] x [y0, y1] into a canvas csz big, with a 40 px margin, zoom 0.25x to 1.25x.
inline void FrameBox(float x0, float y0, float x1, float y1, ImVec2 csz, ImVec2& pan, float& zoom) {
    zoom = std::clamp(std::min((csz.x - 80.0f) / std::max(x1 - x0, 1.0f), (csz.y - 80.0f) / std::max(y1 - y0, 1.0f)), 0.25f, 1.25f);
    pan = ImVec2(csz.x * 0.5f - (x0 + x1) * 0.5f * zoom, csz.y * 0.5f - (y0 + y1) * 0.5f * zoom);
}

// The background grid: a line every 25 graph units, every fourth one stronger; none once lines are under 6 px apart.
inline void DrawGrid(ImDrawList* dl, ImVec2 org, ImVec2 csz, ImVec2 pan, float zoom) {
    const ImU32 minor = ImGui::GetColorU32(ImGuiCol_Border, 0.18f), major = ImGui::GetColorU32(ImGuiCol_Border, 0.45f);
    const float step = 25.0f * zoom;
    if (step < 6.0f) return;
    int k = (int)std::floor(-pan.x / step);
    for (float gx = pan.x + (float)k * step; gx < csz.x; gx += step, ++k)
        dl->AddLine(ImVec2(org.x + gx, org.y), ImVec2(org.x + gx, org.y + csz.y), (k % 4 == 0) ? major : minor);
    k = (int)std::floor(-pan.y / step);
    for (float gy = pan.y + (float)k * step; gy < csz.y; gy += step, ++k)
        dl->AddLine(ImVec2(org.x, org.y + gy), ImVec2(org.x + csz.x, org.y + gy), (k % 4 == 0) ? major : minor);
}

// The minimap in the canvas's bottom-right corner (170 x 110). BeginMinimap draws its background and handles a click
// or drag on it (`dragging`, with the graph point to centre on in `dragTo`); the caller then draws its nodes with
// ToMap, and EndMinimap draws the view rectangle and the tooltip.
struct Minimap {
    float x0 = 0.0f, y0 = 0.0f, s = 1.0f;
    ImVec2 off, v0, v1, dragTo;
    bool hovered = false, dragging = false;
    ImVec2 ToMap(ImVec2 g) const { return ImVec2(off.x + (g.x - x0) * s, off.y + (g.y - y0) * s); }
};
// x0..y1: the graph's bounds; v0, v1: the view's corners in graph units (they count too, so the map never loses the view).
inline Minimap BeginMinimap(ImDrawList* dl, const char* id, ImVec2 org, ImVec2 csz, float x0, float y0, float x1, float y1,
                            ImVec2 v0, ImVec2 v1) {
    Minimap m;
    const ImVec2 msz(170.0f, 110.0f);
    const ImVec2 m0(org.x + csz.x - msz.x - 10.0f, org.y + csz.y - msz.y - 10.0f);
    x0 = std::min(x0, v0.x); y0 = std::min(y0, v0.y); x1 = std::max(x1, v1.x); y1 = std::max(y1, v1.y);
    m.x0 = x0; m.y0 = y0; m.v0 = v0; m.v1 = v1;
    m.s = std::min((msz.x - 10.0f) / std::max(x1 - x0, 1.0f), (msz.y - 10.0f) / std::max(y1 - y0, 1.0f));
    m.off = ImVec2(m0.x + (msz.x - (x1 - x0) * m.s) * 0.5f, m0.y + (msz.y - (y1 - y0) * m.s) * 0.5f);
    ImGui::SetCursorScreenPos(m0);
    ImGui::InvisibleButton(id, msz);
    m.hovered = ImGui::IsItemHovered();
    if (ImGui::IsItemActive()) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        m.dragging = true;
        m.dragTo = ImVec2((mouse.x - m.off.x) / m.s + x0, (mouse.y - m.off.y) / m.s + y0);
    }
    dl->AddRectFilled(m0, m0 + msz, ImGui::GetColorU32(ImGuiCol_PopupBg, m.hovered ? 0.95f : 0.8f), 4.0f);
    dl->AddRect(m0, m0 + msz, ImGui::GetColorU32(ImGuiCol_Border), 4.0f);
    return m;
}
inline void EndMinimap(ImDrawList* dl, const Minimap& m) {
    dl->AddRect(m.ToMap(m.v0), m.ToMap(m.v1), ImGui::GetColorU32(ImGuiCol_Text, 0.8f), 1.0f);
    if (m.hovered) ImGui::SetTooltip("Minimap: click or drag to move the view");
}

// Box select, while `boxing`: the box is drawn while the left button is down (once it is over 3 px); on release it
// ends. A real box clears the selection (unless `add`: Shift or Ctrl) and calls selectIn(box); a mere click only clears.
template <class Clear, class SelectIn>
inline void BoxSelect(ImDrawList* dl, bool& boxing, ImVec2 boxStart, ImVec2 mouse, Clear clear, SelectIn selectIn) {
    const ImRect box(ImMin(boxStart, mouse), ImMax(boxStart, mouse));
    const bool real = box.GetWidth() > 3.0f || box.GetHeight() > 3.0f;
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        if (real) {
            dl->AddRectFilled(box.Min, box.Max, ImGui::GetColorU32(AccentCol(0.15f)));
            dl->AddRect(box.Min, box.Max, ImGui::GetColorU32(AccentCol(0.9f)));
        }
        return;
    }
    const ImGuiIO& io = ImGui::GetIO();
    const bool add = io.KeyShift || io.KeyCtrl;
    if (real) {
        if (!add) clear();
        selectIn(box);
    } else if (!add) clear();
    boxing = false;
}

// Panning: a middle drag, a right drag, or Space + left drag on the canvas, kept up while any of those buttons stays
// down. True while it pans (the caller stops a box select).
inline bool PanDrag(bool canvasHovered, bool spaceHeld, bool& panning, ImVec2& pan) {
    const bool panDrag = canvasHovered && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 1.0f) ||
                                           ImGui::IsMouseDragging(ImGuiMouseButton_Right, 4.0f) ||
                                           (spaceHeld && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0f)));
    if (panDrag || (panning && (ImGui::IsMouseDown(ImGuiMouseButton_Middle) || ImGui::IsMouseDown(ImGuiMouseButton_Right) || ImGui::IsMouseDown(ImGuiMouseButton_Left)))) {
        pan = pan + ImGui::GetIO().MouseDelta;
        panning = true;
    } else panning = false;
    return panning;
}

// The arrow keys pressed this frame as a move: 1 unit a press, a grid step (25) with Shift. (0, 0) for none.
inline ImVec2 ArrowNudge() {
    const float step = ImGui::GetIO().KeyShift ? 25.0f : 1.0f;
    ImVec2 nudge(0, 0);
    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) nudge.x -= step;
    if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) nudge.x += step;
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) nudge.y -= step;
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) nudge.y += step;
    return nudge;
}

// The status line in the canvas's bottom-left corner (`text` in `col` on a dim backing) and the zoom percentage in
// its top-right corner.
inline void StatusLine(ImDrawList* dl, ImFont* font, ImVec2 org, ImVec2 csz, const std::string& text, ImU32 col, float zoom) {
    const float ofs = ImGui::GetFontSize() * 0.92f;
    const ImVec2 ts = font->CalcTextSizeA(ofs, FLT_MAX, 0.0f, text.c_str());
    const ImVec2 at(org.x + 8.0f, org.y + csz.y - ts.y - 6.0f);
    dl->AddRectFilled(at - ImVec2(4, 2), at + ts + ImVec2(4, 2), ImGui::GetColorU32(ImGuiCol_WindowBg, 0.75f), 3.0f);
    dl->AddText(font, ofs, at, col, text.c_str());
    const std::string zs = std::to_string((int)std::lround(zoom * 100.0f)) + "%";
    const ImVec2 zts = font->CalcTextSizeA(ofs, FLT_MAX, 0.0f, zs.c_str());
    dl->AddText(font, ofs, ImVec2(org.x + csz.x - zts.x - 10.0f, org.y + 6.0f), ImGui::GetColorU32(ImGuiCol_TextDisabled), zs.c_str());
}

// The 8 px splitter between the canvas and the side panel, on the current line: dragging it sets sideW (240 px up to
// maxFrac of the available width).
inline void SideSplitter(const char* id, ImVec2 avail, float& sideW, float maxFrac) {
    ImGui::InvisibleButton(id, ImVec2(8.0f, avail.y));
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if (ImGui::IsItemActive()) sideW = std::clamp(sideW - ImGui::GetIO().MouseDelta.x, 240.0f, std::max(240.0f, avail.x * maxFrac));
    const ImRect r(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    ImGui::GetWindowDrawList()->AddLine(ImVec2(r.Min.x + 4, r.Min.y + 8), ImVec2(r.Min.x + 4, r.Max.y - 8),
                                        ImGui::GetColorU32(ImGui::IsItemActive() ? ImGuiCol_SeparatorActive : ImGui::IsItemHovered() ? ImGuiCol_SeparatorHovered : ImGuiCol_Separator), 2.0f);
}

// The inline rename field over a node at `at`, `width` wide (focused on its first frame). True when it is done
// (Enter, or it lost focus); the caller checks Escape and applies buf. `hovered` gains the field's hover.
inline bool RenameField(int id, ImVec2 at, float width, char* buf, std::size_t bufSize, bool& focus, bool& hovered) {
    ImGui::SetCursorScreenPos(at);
    ImGui::SetNextItemWidth(width);
    if (focus) { ImGui::SetKeyboardFocusHere(); focus = false; }
    ImGui::PushID(id);
    const bool enter = ImGui::InputText("##rename", buf, bufSize, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    const bool done = ImGui::IsItemDeactivated();
    ImGui::PopID();
    hovered |= ImGui::IsItemHovered();
    return enter || done;
}

}  // namespace oked::graphcanvas
