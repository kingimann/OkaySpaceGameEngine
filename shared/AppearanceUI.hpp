#pragma once
// The appearance controls of the Dear ImGui programs: the design picker (a card per design with a small live picture of it,
// painted from that design's own tokens) and the person's options on top (light or dark, accent, density, roundness, UI scale,
// text size, shadows, reduced motion). One copy, drawn by the launcher's Settings > Appearance page and the editor's
// Edit > Appearance menu. A change is applied at once (OkayUI::design::Set), saved to the per-user appearance.json and picked up
// by every other program that follows it (design::Poll). The designs themselves are okay/UI/OkayUIDesign.hpp.
// Written by us (it grew out of the launcher's theme cards); no code from another project.
#include "imgui.h"
#include "OkayTheme.hpp"
#include "AppearanceLayout.hpp"   // the cards' and the option rows' sizes at a UI scale (UI round 10, audit item 37)

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace okayappearance {

namespace D = OkayUI::design;

inline ImU32 U(const D::Rgba& c, float a = 1.0f) { return IM_COL32(c.r, c.g, c.b, (int)(c.a * a)); }

/// Make `o` the live choice and save it (when the program follows the per-user file).
inline void Commit(const D::Options& o) { D::Set(o); D::SaveUserFile(); }

/// A small picture of a design at `p` (w x h): its page, header rail, side list, a card with text lines, an accent button,
/// a switch and the tab shape it uses, all in that design's colours and corner radii.
inline void DrawPreview(ImDrawList* dl, ImVec2 p, float w, float h, const D::Tokens& t) {
    const D::Palette& c = t.c;
    const float R = std::min(t.shape.radiusLarge * 0.6f, 10.0f), r = std::min(t.shape.radius * 0.6f, 6.0f);
    const ImVec2 q(p.x + w, p.y + h);
    dl->AddRectFilled(p, q, U(c.base), R);
    dl->AddRectFilled(p, ImVec2(q.x, p.y + 14.0f), U(c.sunken), R, ImDrawFlags_RoundCornersTop);
    dl->AddLine(ImVec2(p.x, p.y + 14.0f), ImVec2(q.x, p.y + 14.0f), U(c.hairline));
    dl->AddCircleFilled(ImVec2(p.x + 9.0f, p.y + 7.0f), 2.5f, U(c.textFaint), 10);
    dl->AddRectFilled(ImVec2(p.x + 16.0f, p.y + 5.0f), ImVec2(p.x + 44.0f, p.y + 9.0f), U(c.textDim), 2.0f);
    // tabs in the design's shape
    const float ty = p.y + 18.0f;
    for (int i = 0; i < 3; ++i) {
        const float tx = p.x + 6.0f + i * 22.0f;
        const bool on = i == 0;
        if (t.shape.tabs == D::TabShape::Pill) { if (on) dl->AddRectFilled(ImVec2(tx, ty), ImVec2(tx + 20.0f, ty + 9.0f), U(c.accent), 4.5f); }
        else if (t.shape.tabs == D::TabShape::Segmented) {
            if (i == 0) dl->AddRectFilled(ImVec2(tx - 1.0f, ty - 1.0f), ImVec2(tx + 65.0f, ty + 10.0f), U(c.sunken), r);
            if (on) dl->AddRectFilled(ImVec2(tx, ty), ImVec2(tx + 20.0f, ty + 9.0f), U(c.base), r * 0.7f);
        } else if (on) dl->AddRectFilled(ImVec2(tx + 2.0f, ty + 8.0f), ImVec2(tx + 18.0f, ty + 10.0f), U(c.accent), 1.0f);
        dl->AddRectFilled(ImVec2(tx + 5.0f, ty + 3.0f), ImVec2(tx + 15.0f, ty + 5.5f),
                          on && t.shape.tabs == D::TabShape::Pill ? U(c.onAccent) : U(on ? c.text : c.textDim), 1.0f);
    }
    // side list with a selected row
    const float sy = p.y + 32.0f, sw = w * 0.30f;
    for (int i = 0; i < 4; ++i) {
        const float yy = sy + i * 9.0f;
        if (i == 1) dl->AddRectFilled(ImVec2(p.x + 4.0f, yy - 2.0f), ImVec2(p.x + sw, yy + 6.0f), U(D::WithAlpha(c.accent, 70)), 2.0f);
        dl->AddRectFilled(ImVec2(p.x + 8.0f, yy), ImVec2(p.x + sw - 6.0f - (i % 2) * 6.0f, yy + 3.0f), U(i == 1 ? c.text : c.textDim), 1.0f);
    }
    // a raised card: shadow (when the design has one), outline, text lines, a field, an accent button and a switch
    const ImVec2 a(p.x + sw + 6.0f, p.y + 30.0f), b(q.x - 6.0f, q.y - 6.0f);
    if (t.shape.shadow > 0) dl->AddRectFilled(ImVec2(a.x - 1.0f, a.y + 1.5f), ImVec2(b.x + 1.0f, b.y + 2.5f), IM_COL32(0, 0, 0, c.light ? 30 : 70), R * 0.8f);
    dl->AddRectFilled(a, b, U(c.raised), R * 0.8f);
    dl->AddRect(a, b, U(c.hairline), R * 0.8f, 0, t.shape.borderPx);
    dl->AddRectFilled(ImVec2(a.x + 6.0f, a.y + 6.0f), ImVec2(a.x + 40.0f, a.y + 9.0f), U(c.text), 1.0f);
    dl->AddRectFilled(ImVec2(a.x + 6.0f, a.y + 12.0f), ImVec2(b.x - 10.0f, a.y + 14.5f), U(c.textDim), 1.0f);
    const ImVec2 f0(a.x + 6.0f, a.y + 19.0f), f1(b.x - 6.0f, a.y + 29.0f);
    dl->AddRectFilled(f0, f1, U(c.field), r);
    if (t.shape.controlBorders) dl->AddRect(f0, f1, U(c.hairline), r, 0, t.shape.borderPx);
    const float by = b.y - 13.0f;
    dl->AddRectFilled(ImVec2(a.x + 6.0f, by), ImVec2(a.x + 34.0f, by + 9.0f), U(c.accent), r);
    dl->AddRectFilled(ImVec2(a.x + 12.0f, by + 3.5f), ImVec2(a.x + 28.0f, by + 5.5f), U(c.onAccent), 1.0f);
    const ImVec2 s0(b.x - 22.0f, by + 0.5f);
    dl->AddRectFilled(s0, ImVec2(s0.x + 16.0f, s0.y + 8.0f), U(c.accent), 4.0f);
    dl->AddCircleFilled(ImVec2(s0.x + 12.0f, s0.y + 4.0f), 3.0f, U(c.onAccent), 12);
}

/// The widest design name, as drawn.
inline float WidestDesignName() {
    float w = 0.0f;
    for (int i = 0; i < D::DesignCount(); ++i) w = std::max(w, ImGui::CalcTextSize(D::DesignAt(i).name).x);
    return w;
}

/// The cards' height at a width and scale, as DesignPicker draws them (FitDesignCardsToHeight with `maxH`; 0: no limit).
inline float DesignPickerHeight(float width, float scale = 1.0f, float maxH = 0.0f) {
    const int n = D::DesignCount();
    const float gapY = ImGui::GetStyle().ItemSpacing.y;
    return CardsHeight(FitDesignCardsToHeight(width, n, ImGui::GetTextLineHeight(), scale, maxH, gapY, WidestDesignName()), n, gapY);
}

/// The design cards. Returns true when the person picked another design (already applied and saved). `scale` is the UI scale the
/// sizes grow with (the editor passes its own; 1 keeps the sizes of 100%). The name strip is always tall enough for the text line.
/// `maxH` (above 0; the editor in a short window, UI round 11): the cards get smaller, more to a row, to fit that height, never so
/// small that a name leaves its card. The launcher passes none.
inline bool DesignPicker(float width, float scale = 1.0f, float maxH = 0.0f) {
    D::Options o = D::Current();
    const int cur = D::DesignIndexOf(o);
    const int n = D::DesignCount();
    const CardLayout L = maxH > 0.0f ? FitDesignCardsToHeight(width, n, ImGui::GetTextLineHeight(), scale, maxH, ImGui::GetStyle().ItemSpacing.y, WidestDesignName())
                                     : FitDesignCards(width, n, ImGui::GetTextLineHeight(), scale);
    const float s = std::isfinite(scale) && scale > 0.0f ? scale : 1.0f;
    const float gap = L.gap, cw = L.w, ch = L.h, in = 4.0f * s;
    const int perRow = L.perRow;
    bool changed = false;
    for (int i = 0; i < n; ++i) {
        if (i % perRow) ImGui::SameLine(0, gap);
        ImGui::PushID(i);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const bool clicked = ImGui::InvisibleButton("##design", ImVec2(cw, ch));
        const bool hov = ImGui::IsItemHovered(), on = i == cur;
        D::Options po = o; std::snprintf(po.design, sizeof po.design, "%s", D::DesignAt(i).name);
        const D::Tokens pt = D::Resolve(po);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        DrawPreview(dl, ImVec2(p.x + in, p.y + in), cw - 2.0f * in, ch - L.strip - in, pt);
        const char* name = D::DesignAt(i).name;
        const ImVec2 ts = ImGui::CalcTextSize(name);
        dl->AddText(ImVec2(p.x + (cw - ts.x) * 0.5f, p.y + ch - L.strip + L.nameY), on ? okaytheme::TextU32() : okaytheme::TextDimU32(), name);
        const ImVec4 acc = okaytheme::DesignAccent(D::CurrentTokens());
        dl->AddRect(p, ImVec2(p.x + cw, p.y + ch), on ? ImGui::GetColorU32(acc) : (hov ? ImGui::GetColorU32(ImVec4(acc.x, acc.y, acc.z, 0.6f)) : okaytheme::Ink(26)),
                    10.0f * s, 0, on ? 2.5f : 1.5f);
        if (hov) { ImGui::SetMouseCursor(ImGuiMouseCursor_Hand); ImGui::SetTooltip("%s", D::DesignAt(i).blurb); }
        if (clicked && !on) { Commit(po); changed = true; }
        ImGui::PopID();
    }
    return changed;
}

/// The accents offered besides the design's own (our own picks; one row of swatches).
struct AccentChoice { const char* name; D::Rgba c; };
inline const AccentChoice* AccentChoices(int* count) {
    static const AccentChoice k[] = {
        {"Iris", {110, 96, 240, 255}},   {"Blue", {58, 130, 246, 255}},  {"Teal", {20, 160, 150, 255}},  {"Green", {46, 160, 90, 255}},
        {"Amber", {214, 140, 20, 255}},  {"Coral", {230, 96, 80, 255}},  {"Rose", {214, 70, 130, 255}},  {"Slate blue", {66, 150, 250, 255}},
    };
    *count = (int)(sizeof k / sizeof k[0]);
    return k;
}

/// The person's options. `showScale`: the UI scale slider (the launcher; the editor sizes itself to the screen and multiplies).
/// Returns true when something changed (already applied and saved).
// `showDensity` false: no Density row (the editor has one look since UI round 5 and ignores the choice; the launcher still shows it).
// `scale`: the UI scale the sizes grow with (1: the sizes of 100%). The label column is never narrower than its widest label and a gap.
inline bool Customization(float width, bool showScale = true, bool showDensity = true, float scale = 1.0f) {
    D::Options o = D::Current();
    const D::Design& d = D::DesignAt(D::DesignIndexOf(o));
    bool ch = false;
    const float sc = std::isfinite(scale) && scale > 0.0f ? scale : 1.0f;
    float widest = 0.0f;
    for (const char* l : {"Light or dark", "Accent color", "Density", "Corner roundness", "UI scale", "Text size", "Shadows", "Reduce motion"})
        widest = std::max(widest, ImGui::CalcTextSize(l).x);
    const OptionColumns cols = FitOptionColumns(width, widest, sc);
    const float labelW = cols.labelW, ctrlW = cols.ctrlW;
    auto row = [&](const char* label) { ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(label); ImGui::SameLine(labelW); ImGui::SetNextItemWidth(ctrlW); };
    // Light or dark (only the schemes the design has).
    {
        row("Light or dark");
        const char* names[] = {"Design default", "Dark", "Light"};
        int v = (int)o.scheme;
        ImGui::BeginGroup();
        for (int i = 0; i < 3; ++i) {
            const bool can = i == 0 || (i == 1 ? d.hasDark : d.hasLight);
            if (i) ImGui::SameLine();
            ImGui::BeginDisabled(!can);
            if (ImGui::RadioButton(names[i], v == i) && v != i) { o.scheme = (D::Scheme)i; ch = true; }
            ImGui::EndDisabled();
        }
        ImGui::EndGroup();
    }
    // Accent: the design's own, a preset, or any colour.
    {
        row("Accent color");
        ImGui::BeginGroup();
        int na = 0; const AccentChoice* acc = AccentChoices(&na);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float sz = 22.0f * sc;
        for (int i = -1; i < na; ++i) {
            if (i >= 0) ImGui::SameLine(0, 6.0f * sc);
            ImGui::PushID(i + 100);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const D::Rgba col = i < 0 ? D::Resolve([&] { D::Options x = o; x.customAccent = false; return x; }()).c.accent : acc[i].c;
            const bool on = i < 0 ? !o.customAccent : (o.customAccent && o.accent.r == col.r && o.accent.g == col.g && o.accent.b == col.b);
            if (ImGui::InvisibleButton("##acc", ImVec2(sz, sz))) {
                if (i < 0) o.customAccent = false; else { o.customAccent = true; o.accent = col; }
                ch = true;
            }
            const bool hov = ImGui::IsItemHovered();
            const ImVec2 c(p.x + sz * 0.5f, p.y + sz * 0.5f);
            if (on) dl->AddCircle(c, sz * 0.5f, okaytheme::TextU32(0.9f), 24, 2.0f * sc);
            else if (hov) dl->AddCircle(c, sz * 0.5f, okaytheme::Ink(90), 24, 1.5f * sc);
            dl->AddCircleFilled(c, sz * 0.5f - 3.0f * sc, U(col), 24);
            if (i < 0) dl->AddLine(ImVec2(c.x - 4.0f * sc, c.y + 4.0f * sc), ImVec2(c.x + 4.0f * sc, c.y - 4.0f * sc), IM_COL32(255, 255, 255, 200), 1.5f * sc);   // "the design's"
            if (hov) ImGui::SetTooltip("%s", i < 0 ? "The design's own accent" : acc[i].name);
            ImGui::PopID();
        }
        ImGui::SameLine(0, 10.0f * sc);
        float rgb[3] = {o.accent.r / 255.0f, o.accent.g / 255.0f, o.accent.b / 255.0f};
        if (!o.customAccent) { const D::Rgba a = D::CurrentTokens().c.accent; rgb[0] = a.r / 255.0f; rgb[1] = a.g / 255.0f; rgb[2] = a.b / 255.0f; }
        if (ImGui::ColorEdit3("##accentpick", rgb, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel)) {
            o.customAccent = true;
            o.accent = D::Rgba{(unsigned char)std::lround(rgb[0] * 255.0f), (unsigned char)std::lround(rgb[1] * 255.0f), (unsigned char)std::lround(rgb[2] * 255.0f), 255};
            ch = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Any colour");
        ImGui::EndGroup();
    }
    if (showDensity) {
        row("Density");
        const char* names[] = {"Compact", "Comfortable", "Spacious"};
        int v = (int)o.density;
        if (ImGui::Combo("##density", &v, names, 3) && v != (int)o.density) { o.density = (D::Density)v; ch = true; }
    }
    {
        row("Corner roundness");
        float v = o.roundness;
        if (ImGui::SliderFloat("##round", &v, 0.0f, 2.0f, v < 0.05f ? "Square" : "%.1fx")) { o.roundness = v; ch = true; }
    }
    if (showScale) {
        row("UI scale");
        float v = o.uiScale;
        ImGui::SliderFloat("##uiscale", &v, 0.75f, 2.0f, "%.2fx");
        if (ImGui::IsItemDeactivatedAfterEdit()) { o.uiScale = v; ch = true; }   // applied on release: a live rescale under the pointer jumps
    }
    {
        row("Text size");
        float v = o.textSize;
        ImGui::SliderFloat("##textsize", &v, 0.85f, 1.3f, "%.2fx");
        if (ImGui::IsItemDeactivatedAfterEdit()) { o.textSize = v; ch = true; }
    }
    {
        row("Shadows");
        bool v = o.shadows;
        if (ImGui::Checkbox("##shadows", &v)) { o.shadows = v; ch = true; }
    }
    {
        row("Reduce motion");
        bool v = o.reduceMotion;
        if (ImGui::Checkbox("##motion", &v)) { o.reduceMotion = v; ch = true; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("No hover, press or open animations.");
    }
    ImGui::Dummy(ImVec2(0, 4.0f * sc));
    if (ImGui::Button("Reset to defaults")) { D::Options def; std::snprintf(def.design, sizeof def.design, "%s", o.design); o = def; ch = true; }
    if (ch) Commit(o);
    return ch;
}

} // namespace okayappearance
