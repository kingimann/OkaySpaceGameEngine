// Shared editor widgets: the accent colour, component category tints, the drawn
// toolbar icons and the icon / search / toggle buttons every panel uses.
#include "EditorCommon.hpp"
#include "EditorWidgets.hpp"
#include "ImGuiDropdown.hpp"   // the dropdown look shared with the launcher
#include "okay/UI/OkayUIDesign.hpp"   // the accent of the design in force

namespace oked {

// The current accent colour, for panels that want to tint their own widgets to
// match the theme (component headers, the Add Component button, ...).
ImVec4 AccentCol(float alpha) {
    const OkayUI::design::Rgba a = OkayUI::design::CurrentTokens().c.accent;   // the design's (or the person's) accent
    return ImVec4(a.r / 255.0f, a.g / 255.0f, a.b / 255.0f, alpha);
}
// A tasteful category tint for a component header, derived from its label — so the
// Inspector groups visually by system (physics/render/audio/UI/animation/script)
// while staying cohesive. Falls back to the theme accent.
ImVec4 CategoryColor(const char* label) {
    auto has = [&](const char* k) { return std::strstr(label, k) != nullptr; };
    if (has("Collider") || has("Rigidbody") || has("Joint"))          return ImVec4(0.42f, 0.80f, 0.50f, 1.0f); // physics — green
    if (has("Audio"))                                                 return ImVec4(0.95f, 0.62f, 0.30f, 1.0f); // audio — orange
    if (has("Animat") || has("Clip Player") || has("IK") || has("Root Motion"))            return ImVec4(0.30f, 0.78f, 0.80f, 1.0f); // animation — teal
    if (has("Script") || has("Visual Script"))                       return ImVec4(0.90f, 0.80f, 0.35f, 1.0f); // scripting — yellow
    if (has("UI ") || has("Canvas") || has("Button") || has("Panel") || has("Slider") ||
        has("Toggle") || has("Tabs") || has("Dropdown") || has("Scroll") || has("Layout") ||
        has("Progress") || has("Rating") || has("Stepper") || has("Input Field") || has("Tooltip"))
                                                                       return ImVec4(0.66f, 0.52f, 0.96f, 1.0f); // UI — violet
    if (has("Renderer") || has("Sprite") || has("Mesh") || has("Text") || has("Particle") ||
        has("Light") || has("Camera") || has("Tilemap") || has("Terrain") || has("Water"))
                                                                       return ImVec4(0.42f, 0.66f, 0.98f, 1.0f); // rendering — blue
    return AccentCol(1.0f);
}
// Icon family for a component header, matching CategoryColor's keywords:
// 0 dot (default), 1 square (rendering), 2 circle (physics), 3 triangle
// (animation), 4 diamond (scripts), 5 speaker (audio), 6 ring (UI).
int CategoryGlyph(const char* label) {
    auto has = [&](const char* k) { return std::strstr(label, k) != nullptr; };
    if (has("Collider") || has("Rigidbody") || has("Joint"))          return 2;
    if (has("Audio"))                                                 return 5;
    if (has("Animat") || has("Clip Player") || has("IK") || has("Root Motion"))             return 3;
    if (has("Script") || has("Visual Script"))                        return 4;
    if (has("UI ") || has("Canvas") || has("Button") || has("Panel") || has("Slider") ||
        has("Toggle") || has("Tabs") || has("Dropdown") || has("Scroll") || has("Layout") ||
        has("Progress") || has("Rating") || has("Stepper") || has("Input Field") || has("Tooltip"))
                                                                       return 6;
    if (has("Renderer") || has("Sprite") || has("Mesh") || has("Text") || has("Particle") ||
        has("Light") || has("Camera") || has("Tilemap") || has("Terrain") || has("Water"))
                                                                       return 1;
    return 0;
}

// A button that shows an accent "pressed" look while `active` — for toolbar
// toggles (transform tools, Local/Global, Snap, edit modes) so the active state
// reads consistently in the theme colour instead of ad-hoc blues.
bool AccentToggleButton(const char* label, bool active, const ImVec2& size) {
    if (active) {
        ImGui::PushStyleColor(ImGuiCol_Button,        AccentCol(0.90f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, AccentCol(1.00f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,  AccentCol(0.80f));
        ImGui::PushStyleColor(ImGuiCol_Text,          ImVec4(1, 1, 1, 1));
    }
    bool clicked = ImGui::Button(label, size);
    if (active) ImGui::PopStyleColor(4);
    return clicked;
}

// The Pen of shared/EditorIcons.hpp on a Dear ImGui draw list: the editor's icons are drawn once, in that header, for both toolkits.
namespace {
struct ImPen {
    ImDrawList* dl;
    void line(float x0, float y0, float x1, float y1, ImU32 c, float t) { dl->AddLine(ImVec2(x0, y0), ImVec2(x1, y1), c, t); }
    void rect(float x0, float y0, float x1, float y1, ImU32 c, float r, float t) { dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), c, r, 0, t); }
    void rectFilled(float x0, float y0, float x1, float y1, ImU32 c, float r) { dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), c, r); }
    void circle(float cx, float cy, float r, ImU32 c, int seg, float t) { dl->AddCircle(ImVec2(cx, cy), r, c, seg, t); }
    void circleFilled(float cx, float cy, float r, ImU32 c, int seg) { dl->AddCircleFilled(ImVec2(cx, cy), r, c, seg); }
    void triangleFilled(float ax, float ay, float bx, float by, float cx, float cy, ImU32 c) {
        dl->AddTriangleFilled(ImVec2(ax, ay), ImVec2(bx, by), ImVec2(cx, cy), c);
    }
    void polyline(const float* xy, int n, ImU32 c, bool closed, float t) {
        dl->AddPolyline(reinterpret_cast<const ImVec2*>(xy), n, c, closed ? ImDrawFlags_Closed : 0, t);
    }
    void arc(float cx, float cy, float r, float a0, float a1, int seg, ImU32 c, float t) {
        dl->PathArcTo(ImVec2(cx, cy), r, a0, a1, seg); dl->PathStroke(c, 0, t);
    }
};
} // namespace

void DrawIcon(ImDrawList* dl, Icon ic, ImVec2 c, float s, ImU32 col) {
    ImPen pen{dl};
    okaypanels::DrawIcon(pen, ic, c.x, c.y, s, col);
}
// Square icon button (frame-height); accent-tinted while `active`. `tip` shows on hover.
bool IconButton(const char* id, Icon ic, const char* tip, bool active) {
    float h = ImGui::GetFrameHeight();
    bool clicked = AccentToggleButton(id, active, ImVec2(h, h));
    ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
    ImU32 col = ImGui::GetColorU32(active ? ImVec4(1, 1, 1, 1)
                                          : ImGui::GetStyleColorVec4(ImGuiCol_Text));
    if (!active && !ImGui::IsItemHovered()) col = ImGui::GetColorU32(ImGuiCol_Text, 0.8f);
    DrawIcon(ImGui::GetWindowDrawList(), ic, ImVec2((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f),
               h * 0.5f, col);
    if (tip && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
    return clicked;
}
// Icon + text button: the icon at the left, the name after it. The width is the icon plus the text.
bool IconLabelButton(const char* id, Icon ic, const char* label, const char* tip, bool active) {
    const float h = ImGui::GetFrameHeight();
    const float textW = ImGui::CalcTextSize(label).x;
    bool clicked = AccentToggleButton(id, active, ImVec2(h + textW + ImGui::GetStyle().FramePadding.x * 1.4f, h));
    const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
    const bool hot = ImGui::IsItemHovered();
    ImU32 col = ImGui::GetColorU32(active ? ImVec4(1, 1, 1, 1) : ImGui::GetStyleColorVec4(ImGuiCol_Text));
    if (!active && !hot) col = ImGui::GetColorU32(ImGuiCol_Text, 0.8f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DrawIcon(dl, ic, ImVec2(mn.x + h * 0.5f, (mn.y + mx.y) * 0.5f), h * 0.5f, col);
    dl->AddText(ImVec2(mn.x + h, mn.y + (mx.y - mn.y - ImGui::GetTextLineHeight()) * 0.5f), col, label);
    if (tip && hot) ImGui::SetTooltip("%s", tip);
    return clicked;
}
bool TipButton(const char* tip, const char* label, const ImVec2& size) {
    const bool c = ImGui::Button(label, size);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
    return c;
}
bool TipSmallButton(const char* tip, const char* label) {
    const bool c = ImGui::SmallButton(label);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
    return c;
}
bool TipArrowButton(const char* tip, const char* id, ImGuiDir dir) {
    const bool c = ImGui::ArrowButton(id, dir);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
    return c;
}
// A search field with a drawn magnifier inside and a clear (x) affordance when it
// has text. `width` <= 0 fills the remaining width minus |width|.
bool SearchField(const char* id, char* buf, std::size_t bufSize, const char* hint, float width) {
    ImGuiStyle& st = ImGui::GetStyle();
    float h = ImGui::GetFrameHeight();
    float w = width > 0.0f ? width : ImGui::GetContentRegionAvail().x + width;
    if (w < h * 3.0f) w = h * 3.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(h * 0.95f, st.FramePadding.y));
    ImGui::SetNextItemWidth(w);
    bool changed = ImGui::InputTextWithHint(id, hint, buf, bufSize);
    ImGui::PopStyleVar();
    ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DrawIcon(dl, Icon::Search, ImVec2(mn.x + h * 0.5f, (mn.y + mx.y) * 0.5f), h * 0.42f,
               ImGui::GetColorU32(ImGuiCol_TextDisabled));
    if (buf[0]) {   // clear button drawn over the right edge of the field
        ImVec2 xc(mx.x - h * 0.5f, (mn.y + mx.y) * 0.5f);
        ImVec2 mp = ImGui::GetIO().MousePos;
        bool hot = std::fabs(mp.x - xc.x) < h * 0.45f && std::fabs(mp.y - xc.y) < h * 0.45f &&
                   ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        float r = h * 0.17f;
        ImU32 xcCol = ImGui::GetColorU32(hot ? ImGuiCol_Text : ImGuiCol_TextDisabled);
        dl->AddLine(ImVec2(xc.x - r, xc.y - r), ImVec2(xc.x + r, xc.y + r), xcCol, 1.6f);
        dl->AddLine(ImVec2(xc.x - r, xc.y + r), ImVec2(xc.x + r, xc.y - r), xcCol, 1.6f);
        if (hot && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            buf[0] = '\0'; changed = true;
            ImGui::ClearActiveID();
        }
    }
    return changed;
}
// ---- Controls with a state you can see ---------------------------------------------------------------------------
namespace {
// The label as drawn: the text before "##" (Dear ImGui's id suffix).
const char* ChipLabelEnd(const char* label) { const char* e = std::strstr(label, "##"); return e ? e : label + std::strlen(label); }
}
float ToggleChipWidth(const char* label) {
    const float h = ImGui::GetFrameHeight(), padX = ImGui::GetStyle().FramePadding.x;
    return padX + h * 0.5f + padX * 0.6f + ImGui::CalcTextSize(label, ChipLabelEnd(label)).x + padX;
}
bool ToggleChip(const char* label, bool* v, const char* tip) {
    const ImGuiStyle& st = ImGui::GetStyle();
    const float h = ImGui::GetFrameHeight(), padX = st.FramePadding.x, w = ToggleChipWidth(label);
    const bool hit = ImGui::InvisibleButton(label, ImVec2(w, h));
    if (hit) *v = !*v;
    const bool hot = ImGui::IsItemHovered(), held = ImGui::IsItemActive(), on = *v;
    const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(mn, mx, ImGui::GetColorU32(held ? ImGuiCol_ButtonActive : hot ? ImGuiCol_ButtonHovered : ImGuiCol_Button), st.FrameRounding);
    if (on) dl->AddRect(mn, mx, ImGui::GetColorU32(AccentCol(0.9f)), st.FrameRounding, 0, 1.5f);
    // The box: outlined and empty when off, accent with a white tick when on.
    const float b = h * 0.5f, by = mn.y + (h - b) * 0.5f;
    const ImVec2 b0(mn.x + padX, by), b1(mn.x + padX + b, by + b);
    if (on) {
        dl->AddRectFilled(b0, b1, ImGui::GetColorU32(AccentCol(1.0f)), 3.0f);
        const ImU32 white = IM_COL32(255, 255, 255, 255);
        dl->AddLine(ImVec2(b0.x + b * 0.2f, b0.y + b * 0.52f), ImVec2(b0.x + b * 0.42f, b0.y + b * 0.74f), white, 2.0f);
        dl->AddLine(ImVec2(b0.x + b * 0.42f, b0.y + b * 0.74f), ImVec2(b0.x + b * 0.8f, b0.y + b * 0.26f), white, 2.0f);
    } else {
        dl->AddRect(b0, b1, ImGui::GetColorU32(ImGuiCol_Text, hot ? 0.9f : 0.6f), 3.0f, 0, 1.5f);
    }
    dl->AddText(ImVec2(b1.x + padX * 0.6f, mn.y + (h - ImGui::GetTextLineHeight()) * 0.5f),
                ImGui::GetColorU32(ImGuiCol_Text, on || hot ? 1.0f : 0.85f), label, ChipLabelEnd(label));
    if (tip && hot) ImGui::SetTooltip("%s", tip);
    return hit;
}
bool StateButton(const char* label, bool enabled, const ImVec2& size, const char* tip, const char* whyNot) {
    if (!enabled) {   // no fill, a faint outline, dimmed text: plainly not available
        ImGui::PushStyleColor(ImGuiCol_Button, AccentCol(0.0f));   // fully clear
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, AccentCol(0.0f));   // fully clear
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, AccentCol(0.0f));   // fully clear
        ImGui::PushStyleColor(ImGuiCol_Border, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        ImGui::BeginDisabled(true);
        ImGui::Button(label, size);
        ImGui::EndDisabled();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(5);
        if (whyNot && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", whyNot);
        return false;
    }
    // Usable: the normal filled button with an accent outline, so it never reads as greyed out.
    ImGui::PushStyleColor(ImGuiCol_Border, AccentCol(0.75f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    const bool clicked = ImGui::Button(label, size);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    if (tip && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
    return clicked;
}
bool BeginDropdown(const char* label, const char* preview, int flags) {
    return okayshared::BeginChevronCombo(label, preview, flags, ImGui::GetStyle().FrameRounding);
}
// (OkayUI's compatibility header in window mode has no overline / dimmed tab colours: only the three it knows are set there.)
#if IMGUI_VERSION_NUM > 0
static constexpr int kClearTabColorCount = 6;
#else
static constexpr int kClearTabColorCount = 3;
#endif
void PushClearTabColors() {
    ImGui::PushStyleColor(ImGuiCol_Tab, ImGui::GetStyleColorVec4(ImGuiCol_Button));
    ImGui::PushStyleColor(ImGuiCol_TabHovered, ImGui::GetStyleColorVec4(ImGuiCol_ButtonHovered));
    ImGui::PushStyleColor(ImGuiCol_TabSelected, AccentCol(1.0f));
#if IMGUI_VERSION_NUM > 0
    ImGui::PushStyleColor(ImGuiCol_TabSelectedOverline, ImVec4(1, 1, 1, 0.9f));
    ImGui::PushStyleColor(ImGuiCol_TabDimmed, ImGui::GetStyleColorVec4(ImGuiCol_Button));
    ImGui::PushStyleColor(ImGuiCol_TabDimmedSelected, AccentCol(0.85f));
#endif
}
void PopClearTabColors() { ImGui::PopStyleColor(kClearTabColorCount); }
// Right-align the next `w` pixels of items on the current line.
void SameLineRight(float w) {
    ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - w);
}

} // namespace oked
