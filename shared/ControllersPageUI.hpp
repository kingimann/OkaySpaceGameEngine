#pragma once
// The Controllers page, shared by the launcher (Settings > Controllers) and the editor (Project Settings > Input >
// Controllers): every connected controller with its name, type, connection, battery and player slot, a live test view of
// the chosen one (buttons light up, sticks and triggers move), the "navigate menus with a controller" switch, and button
// prompts that follow the device used last. OkayInput stage 2 (docs/engine/input_plan.md). Header-only, drawn with OkayUI
// through Dear ImGui's names (include OkayUI's imgui.h first, as both programs do).
//
// Everything it shows comes from okay::BuildControllerPage (okay/Input/DeviceModel.hpp); the host keeps the device model
// current with a PadSet (Feed or Watch every frame). The pictures (the prompt badges, the PlayStation shapes, the pad
// outline) are drawn here with lines and circles: our own drawings, no maker logos.
//
// The remapping editor (OkayInput stage 5, docs/engine/input_plan.md section 13.3) sits under the test view when the host
// gives PageState a file (remapPath): the launcher the player's profile for every game (padremap::SharedUserFile), the
// editor the game's own Assets/input.okayremap. Its model is okay::PadRemapEditor (okay/Input/PadRemapEditor.hpp); this
// file only draws it and passes on presses and typed keys.
#include "imgui.h"
#include "okay/Input/DeviceModel.hpp"
#include "okay/Input/PadRemapEditor.hpp"
#include "okay/Input/PlatformGamepad.hpp"
#include "okay/UI/OkayUIGamepadNav.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace okaycontrollers {

struct PageState {
    std::uint32_t selectedId = 0;   ///< the row the person clicked (0: follow the active pad)
    // The remapping editor. The host sets remapPath (and remapWhere, one line on what the file is for); empty: no editor.
    okay::PadRemapEditor remap;
    std::string remapPath, remapWhere;
    std::uint32_t remapFor = 0;     ///< the controller the editor was last given
    int remapListenFrame = -1;      ///< the frame listening started (a key pressed in that frame does not count)
    bool remapOpen = false;         ///< open the editor's section on the next frame (tests, screenshots)
    int remapSaves = 0;             ///< how many times the editor saved the file (OkayInput.exe loads the profile again)
};

namespace detail {
/// The frame the remapping editor last waited for a press: while it does, controller presses do not move the menus.
inline int& ListenStamp() { static int f = -100; return f; }
inline bool& NavHeldBack() { static bool b = false; return b; }
} // namespace detail

inline ImU32 Col(OkayUI::Col c, float a = 1.0f) { return ImGui::GetColorU32(c, a); }

/// One prompt glyph centred on `c`, `size` across: a round badge with the letter (Xbox, Nintendo, generic, keys) or one of
/// the four PlayStation shapes drawn as strokes. `lit` fills it with the accent colour (a held button in the test view).
inline void DrawPromptGlyph(ImDrawList* dl, ImVec2 c, float size, const okay::PromptGlyph& g, bool lit) {
    const float r = size * 0.5f;
    const ImU32 fill = lit ? Col(ImGuiCol_CheckMark) : Col(ImGuiCol_FrameBg);
    const ImU32 ink = lit ? Col(ImGuiCol_Text) : Col(ImGuiCol_Text, 0.85f);
    dl->AddCircleFilled(c, r, fill, 20);
    dl->AddCircle(c, r, Col(ImGuiCol_Border, 2.0f), 20, 1.0f);
    const float k = r * 0.48f, t = std::max(1.5f, size * 0.09f);
    switch (g.shape) {
        case okay::PromptShape::Cross:
            dl->AddLine(ImVec2(c.x - k, c.y - k), ImVec2(c.x + k, c.y + k), ink, t);
            dl->AddLine(ImVec2(c.x - k, c.y + k), ImVec2(c.x + k, c.y - k), ink, t);
            break;
        case okay::PromptShape::Circle: dl->AddCircle(c, k, ink, 16, t); break;
        case okay::PromptShape::Square: dl->AddRect(ImVec2(c.x - k * 0.9f, c.y - k * 0.9f), ImVec2(c.x + k * 0.9f, c.y + k * 0.9f), ink, 0.0f, t); break;
        case okay::PromptShape::Triangle:
            dl->AddTriangle(ImVec2(c.x, c.y - k), ImVec2(c.x + k, c.y + k * 0.75f), ImVec2(c.x - k, c.y + k * 0.75f), ink, t);
            break;
        default: {
            const char* txt = g.text.c_str();
            const ImVec2 ts = ImGui::CalcTextSize(txt);
            if (ts.x <= size * 1.05f) dl->AddText(ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), ink, txt);
            else {   // a long name ("Options", "D-pad Up"): a pill as wide as the text
                dl->AddRectFilled(ImVec2(c.x - ts.x * 0.5f - 6, c.y - r), ImVec2(c.x + ts.x * 0.5f + 6, c.y + r), fill, r);
                dl->AddText(ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), ink, txt);
            }
        }
    }
}

/// A keyboard key as a prompt: a rounded key cap with its name.
inline void DrawKeyCap(ImDrawList* dl, ImVec2 c, float h, const char* name) {
    const ImVec2 ts = ImGui::CalcTextSize(name);
    const float w = std::max(h, ts.x + 12.0f);
    dl->AddRectFilled(ImVec2(c.x - w * 0.5f, c.y - h * 0.5f), ImVec2(c.x + w * 0.5f, c.y + h * 0.5f), Col(ImGuiCol_FrameBg), 4.0f);
    dl->AddRect(ImVec2(c.x - w * 0.5f, c.y - h * 0.5f), ImVec2(c.x + w * 0.5f, c.y + h * 0.5f), Col(ImGuiCol_Border, 2.0f), 4.0f, 1.0f);
    dl->AddText(ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), Col(ImGuiCol_Text), name);
}

/// A row of prompts for the device used last: "[A] Select  [B] Back  [LB][RB] Switch" with a pad, "[Enter] Select
/// [Esc] Back  [Tab] Next" with the keyboard. `withTabs`: also the page-switch prompt.
inline void DrawPromptRow(bool withTabs) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float h = ImGui::GetTextLineHeight() + 6.0f;
    ImVec2 p = ImGui::GetCursorScreenPos();
    float x = p.x;
    const float cy = p.y + h * 0.5f;
    auto label = [&](const char* s) {
        dl->AddText(ImVec2(x, cy - ImGui::GetTextLineHeight() * 0.5f), Col(ImGuiCol_TextDisabled), s);
        x += ImGui::CalcTextSize(s).x + 16.0f;
    };
    const okay::DeviceIdentity a = okay::DeviceRegistry::Active();
    if (a.kind == okay::DeviceKind::Gamepad) {
        auto glyph = [&](int b) { const okay::PromptGlyph g = okay::PromptGlyphFor(a.style, b);
            const float w = g.shape == okay::PromptShape::Letter ? std::max(h, ImGui::CalcTextSize(g.text.c_str()).x + 12.0f) : h;
            DrawPromptGlyph(dl, ImVec2(x + w * 0.5f, cy), h, g, false); x += w + 5.0f; };
        glyph(okay::Input::PadA); label("Select");
        glyph(okay::Input::PadB); label("Back");
        if (withTabs) { glyph(okay::Input::PadLB); glyph(okay::Input::PadRB); label("Switch"); }
    } else {
        auto key = [&](const char* k) { const float w = std::max(h, ImGui::CalcTextSize(k).x + 12.0f); DrawKeyCap(dl, ImVec2(x + w * 0.5f, cy), h, k); x += w + 5.0f; };
        key("Enter"); label("Select");
        key("Esc"); label("Back");
        key("Tab"); label("Next");
    }
    ImGui::Dummy(ImVec2(std::max(1.0f, x - p.x), h));
}

/// The live picture of a pad: shoulders and triggers on top, d-pad left, face buttons right, both sticks below, the
/// middle buttons between. `m` is the page model (its live state and the pad's button names).
inline void DrawPadTestView(const okay::ControllerPageModel& m, okay::GlyphStyle style, float width) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float w = std::max(260.0f, width), h = w * 0.52f;
    const ImVec2 o = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(w, h));
    const okay::LivePad& l = m.live;
    const ImU32 line = Col(ImGuiCol_Border, 3.0f), dim = Col(ImGuiCol_FrameBg), acc = Col(ImGuiCol_CheckMark);
    // body: a rounded outline
    dl->AddRect(ImVec2(o.x + w * 0.06f, o.y + h * 0.22f), ImVec2(o.x + w * 0.94f, o.y + h * 0.98f), line, h * 0.28f, 1.5f);
    const float bs = std::max(18.0f, w * 0.07f);   // button size
    auto btn = [&](int b, ImVec2 c) { DrawPromptGlyph(dl, c, bs, okay::PromptGlyphFor(style, b), l.Down(b)); };
    // triggers (bars that fill) and shoulders
    auto bar = [&](float x0, float v, int b) {
        const ImVec2 a(o.x + x0, o.y + 2), z(o.x + x0 + w * 0.16f, o.y + h * 0.08f);
        dl->AddRectFilled(a, z, dim, 4.0f);
        if (v > 0.001f) dl->AddRectFilled(a, ImVec2(a.x + (z.x - a.x) * v, z.y), acc, 4.0f);
        const okay::PromptGlyph g = okay::PromptGlyphFor(style, b);
        dl->AddText(ImVec2(a.x + 4, a.y + 1), Col(ImGuiCol_Text, 0.9f), g.text.c_str());
    };
    bar(w * 0.10f, l.lt, okay::Input::PadLT);
    bar(w * 0.74f, l.rt, okay::Input::PadRT);
    btn(okay::Input::PadLB, ImVec2(o.x + w * 0.18f, o.y + h * 0.16f));
    btn(okay::Input::PadRB, ImVec2(o.x + w * 0.82f, o.y + h * 0.16f));
    // d-pad
    const ImVec2 dp(o.x + w * 0.24f, o.y + h * 0.48f);
    const float ds = bs * 0.85f;
    auto dkey = [&](int b, float dx, float dy) {
        const ImVec2 a(dp.x + dx * ds - ds * 0.5f, dp.y + dy * ds - ds * 0.5f);
        dl->AddRectFilled(a, ImVec2(a.x + ds, a.y + ds), l.Down(b) ? acc : dim, 3.0f);
    };
    dkey(okay::Input::PadUp, 0, -1); dkey(okay::Input::PadDown, 0, 1); dkey(okay::Input::PadLeft, -1, 0); dkey(okay::Input::PadRight, 1, 0);
    // face buttons: bottom = PadA, right = PadB, left = PadX, top = PadY (positions, whatever their letters say)
    const ImVec2 fc(o.x + w * 0.76f, o.y + h * 0.48f);
    const float gap = bs * 1.2f;
    btn(okay::Input::PadA, ImVec2(fc.x, fc.y + gap)); btn(okay::Input::PadB, ImVec2(fc.x + gap, fc.y));
    btn(okay::Input::PadX, ImVec2(fc.x - gap, fc.y)); btn(okay::Input::PadY, ImVec2(fc.x, fc.y - gap));
    // middle: back, guide, start
    btn(okay::Input::PadBack, ImVec2(o.x + w * 0.38f, o.y + h * 0.36f));
    btn(okay::Input::PadStart, ImVec2(o.x + w * 0.60f, o.y + h * 0.36f));
    for (const okay::ControllerTestButton& b : m.buttons)
        if (b.padButton == okay::Input::PadGuide) btn(okay::Input::PadGuide, ImVec2(o.x + w * 0.50f, o.y + h * 0.55f));
    // sticks: a ring, a dot where the stick is, filled while clicked
    auto stick = [&](ImVec2 c, float x, float y, int click) {
        const float R = w * 0.075f;
        dl->AddCircle(c, R, line, 24, 1.5f);
        dl->AddCircleFilled(ImVec2(c.x + x * R * 0.8f, c.y - y * R * 0.8f), R * 0.38f, l.Down(click) ? acc : Col(ImGuiCol_Text, 0.8f), 16);
    };
    stick(ImVec2(o.x + w * 0.37f, o.y + h * 0.75f), l.lx, l.ly, okay::Input::PadLeftStick);
    stick(ImVec2(o.x + w * 0.63f, o.y + h * 0.75f), l.rx, l.ry, okay::Input::PadRightStick);
}

// ---- The remapping editor ------------------------------------------------------------------------------------------------

/// The keyboard key pressed this frame as an Input key code (0: none), for "press a key".
inline char PressedGameKey() {
    using namespace OkayUI;
    struct K { KeyId id; char key; };
    static const K kKeys[] = {
        {KeyId_Space, ' '}, {KeyId_Enter, '\r'}, {KeyId_Escape, (char)27}, {KeyId_Tab, '\t'}, {KeyId_Backspace, (char)8},
        {KeyId_Up, okay::Input::KeyUp}, {KeyId_Down, okay::Input::KeyDown}, {KeyId_Left, okay::Input::KeyLeft}, {KeyId_Right, okay::Input::KeyRight},
        {KeyId_LeftShift, okay::Input::KeyLShift}, {KeyId_RightShift, okay::Input::KeyRShift}, {KeyId_LeftCtrl, okay::Input::KeyLCtrl},
        {KeyId_RightCtrl, okay::Input::KeyRCtrl}, {KeyId_LeftAlt, okay::Input::KeyLAlt}, {KeyId_RightAlt, okay::Input::KeyRAlt},
        {KeyId_Insert, okay::Input::KeyInsert}, {KeyId_Delete, okay::Input::KeyDelete}, {KeyId_Home, okay::Input::KeyHome},
        {KeyId_End, okay::Input::KeyEnd}, {KeyId_PageUp, okay::Input::KeyPageUp}, {KeyId_PageDown, okay::Input::KeyPageDown},
        {KeyId_Minus, '-'}, {KeyId_Equal, '='}, {KeyId_Slash, '/'}, {KeyId_Backslash, '\\'}, {KeyId_Period, '.'}, {KeyId_Comma, ','},
        {KeyId_LeftBracket, '['}, {KeyId_RightBracket, ']'}, {KeyId_Semicolon, ';'}, {KeyId_Apostrophe, '\''}, {KeyId_GraveAccent, '`'},
        {KeyId_KeypadAdd, okay::Input::KeyKpPlus}, {KeyId_KeypadSubtract, okay::Input::KeyKpMinus},
        {KeyId_KeypadMultiply, okay::Input::KeyKpMultiply}, {KeyId_KeypadDivide, okay::Input::KeyKpDivide}, {KeyId_KeypadDecimal, okay::Input::KeyKpPeriod},
    };
    for (const K& k : kKeys) if (IsKeyPressed(k.id, false)) return k.key;
    for (int i = 0; i < 26; ++i) if (IsKeyPressed((KeyId)(KeyId_A + i), false)) return (char)('a' + i);
    for (int i = 0; i < 10; ++i) if (IsKeyPressed((KeyId)(KeyId_0 + i), false)) return (char)('0' + i);
    for (int i = 0; i < 10; ++i) if (IsKeyPressed((KeyId)(KeyId_Keypad0 + i), false)) return okay::Input::KeyKp(i);
    for (int i = 0; i < 12; ++i) if (IsKeyPressed((KeyId)(KeyId_F1 + i), false)) return okay::Input::KeyF(i + 1);
    return 0;
}

/// The keys offered in the list (for a controller or a mouse: no typing needed).
inline const char* RemapKeyChoices() { return " \r\x1b\t\x08wasdqerfgcvzxb1234567890"; }

/// How the buttons are listed: face buttons, shoulders and triggers, the middle ones, the sticks' clicks, the d-pad.
inline const int* RemapButtonOrder(int& n) {
    static const int kOrder[] = {okay::Input::PadA, okay::Input::PadB, okay::Input::PadX, okay::Input::PadY, okay::Input::PadLB,
        okay::Input::PadRB, okay::Input::PadLT, okay::Input::PadRT, okay::Input::PadBack, okay::Input::PadStart,
        okay::Input::PadLeftStick, okay::Input::PadRightStick, okay::Input::PadUp, okay::Input::PadDown, okay::Input::PadLeft,
        okay::Input::PadRight, okay::Input::PadGuide};
    n = (int)(sizeof(kOrder) / sizeof(kOrder[0]));
    return kOrder;
}

/// A stick's response: input push (0..1, across) against what the game gets (up), with a dot where the stick is now.
inline void DrawCurveGraph(const okay::Input::StickSettings& s, float sensitivity, float liveRaw, float size) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(size, size));
    dl->AddRectFilled(o, ImVec2(o.x + size, o.y + size), Col(ImGuiCol_FrameBg), 4.0f);
    dl->AddLine(ImVec2(o.x, o.y + size), ImVec2(o.x + size, o.y), Col(ImGuiCol_Border, 2.0f), 1.0f);   // straight, for comparison
    auto out = [&](float x) {
        okay::Input::StickSettings t = s;
        t.shape = okay::Input::StickSettings::Shape::Radial;
        const float v = okay::Input::ProcessStick(okay::Vec2{x, 0.0f}, t).x * sensitivity;
        return v > 1.0f ? 1.0f : v;
    };
    ImVec2 prev(o.x, o.y + size);
    for (int i = 1; i <= 32; ++i) {
        const float x = i / 32.0f;
        const ImVec2 p(o.x + x * size, o.y + size - out(x) * size);
        dl->AddLine(prev, p, Col(ImGuiCol_CheckMark), 2.0f);
        prev = p;
    }
    const float r = liveRaw < 0.0f ? 0.0f : liveRaw > 1.0f ? 1.0f : liveRaw;
    dl->AddCircleFilled(ImVec2(o.x + r * size, o.y + size - out(r) * size), 4.0f, Col(ImGuiCol_Text), 12);
}

/// One slider with its value as text after it (the OkayUI slider shows no number by itself).
inline bool RemapSlider(const char* id, const char* label, float* v, float lo, float hi, const char* fmt) {
    ImGui::PushID(id);
    ImGui::SetNextItemWidth(180.0f);
    const bool changed = ImGui::SliderFloat("##s", v, lo, hi);
    ImGui::SameLine(0, 8);
    char b[64];
    std::snprintf(b, sizeof b, fmt, *v);
    ImGui::Text("%s  %s", label, b);
    ImGui::PopID();
    return changed;
}

/// The editor for the controller in `r` (its live state in `m`). Returns true when the file was saved.
inline bool DrawRemapEditor(PageState& st, const okay::ControllerPageModel& m, const okay::ControllerRow& r) {
    okay::PadRemapEditor& ed = st.remap;
    if (ed.Path() != st.remapPath) ed.Open(st.remapPath);
    const okay::DeviceIdentity* dev = okay::DeviceRegistry::Gamepad(r.slot);
    if (!dev) return false;
    if (st.remapFor != r.id || !ed.HasDevice()) { ed.Select(*dev); st.remapFor = r.id; }
    const okay::GlyphStyle style = r.style;
    const okay::LivePad& live = m.live;
    bool saved = false;
    // Presses and keys go to the editor first, so a press that answers "press a button" is not also a click.
    bool tookKey = false;
    if (ed.Listening() == okay::PadRemapEditor::Listen::Key && ImGui::GetFrameCount() > st.remapListenFrame) {
        const char k = PressedGameKey();
        if (k) tookKey = ed.FeedKey(k);
    }
    ed.FeedPad(live);   // answers a "press a button", and keeps the list of held buttons current
    if (ed.Listening() != okay::PadRemapEditor::Listen::None) detail::ListenStamp() = ImGui::GetFrameCount();
    auto listen = [&](okay::PadRemapEditor::Listen what, int b) {
        if (tookKey) return;   // the Space or Enter just taken as the answer does not press a focused button again
        ed.StartListen(what, b, &live);
        st.remapListenFrame = ImGui::GetFrameCount();
        detail::ListenStamp() = ImGui::GetFrameCount();
    };
    auto glyphName = [&](int b) { return okay::PromptGlyphFor(style, b).text; };

    ImGui::Dummy(ImVec2(0, 6));
    if (st.remapOpen) { ImGui::SetNextItemOpen(true); st.remapOpen = false; }
    if (!ImGui::CollapsingHeader("Remap this controller")) return false;
    ImGui::PushID("remap");
    ImGui::PushTextWrapPos(0.0f);
    if (!st.remapWhere.empty()) ImGui::TextDisabled("%s", st.remapWhere.c_str());
    ImGui::TextDisabled("Only this program reads it: nothing is sent to Windows or to other programs.");
    ImGui::PopTextWrapPos();

    // Who the changes are for.
    const okay::RemapMatch scopes[] = {okay::RemapMatch::Id, okay::RemapMatch::Usb, okay::RemapMatch::Name, okay::RemapMatch::Type, okay::RemapMatch::Any};
    ImGui::SetNextItemWidth(320.0f);
    if (ImGui::BeginCombo("Applies to", okay::PadRemapEditor::ScopeLabel(ed.Scope(), *dev).c_str())) {
        for (okay::RemapMatch sc : scopes) {
            if (sc == okay::RemapMatch::Usb && dev->vendor == 0 && dev->product == 0) continue;
            if (ImGui::Selectable(okay::PadRemapEditor::ScopeLabel(sc, *dev).c_str(), sc == ed.Scope())) { ed.SetScope(sc); ImGui::CloseCurrentPopup(); }
        }
        ImGui::EndCombo();
    }
    if (ed.Shadowed()) ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "A more exact setting in this file wins for this controller.");

    // Layers: tabs as buttons.
    {
        const int layers = ed.LayerCount();
        if (ImGui::RadioButton("Normal", ed.Layer() == 0)) ed.SetLayer(0);
        for (int l = 1; l <= layers; ++l) {
            ImGui::SameLine(0, 10);
            char lab[64];
            std::snprintf(lab, sizeof lab, "Layer %d (hold %s)", l, glyphName(ed.Block().layers[(size_t)l - 1].hold).c_str());
            if (ImGui::RadioButton(lab, ed.Layer() == l)) ed.SetLayer(l);
        }
        ImGui::SameLine(0, 14);
        if (layers < okay::padremap::kMaxLayers && ImGui::SmallButton("Add a layer...")) listen(okay::PadRemapEditor::Listen::LayerHold, -1);
        if (ed.Layer() > 0) { ImGui::SameLine(0, 8); if (ImGui::SmallButton("Remove this layer")) ed.RemoveLayer(ed.Layer()); }
        if (ed.Layer() > 0)
            ImGui::TextDisabled("While the hold button is held, the buttons you change here replace the normal ones; the others stay as they are.");
    }

    // Waiting for a press.
    if (ed.Listening() != okay::PadRemapEditor::Listen::None) {
        ImGui::TextColored(ImVec4(0.55f, 0.85f, 1.0f, 1.0f), "%s", ed.ListenPrompt(style).c_str());
        ImGui::SameLine(0, 10);
        if (ImGui::SmallButton("Cancel")) ed.CancelListen();
    } else if (ImGui::Button("Press a controller button to change it")) listen(okay::PadRemapEditor::Listen::Pick, -1);

    // The buttons.
    int n = 0;
    const int* order = RemapButtonOrder(n);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float gh = ImGui::GetTextLineHeight() + 6.0f;
    for (int i = 0; i < n; ++i) {
        const int b = order[i];
        if (b == okay::Input::PadGuide && !dev->Has(okay::CapGuide)) continue;
        ImGui::PushID(b);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const okay::PromptGlyph g = okay::PromptGlyphFor(style, b);
        const float colW = std::max(gh, ImGui::CalcTextSize("D-pad Right").x + 14.0f);   // one column for every glyph (long names are pills)
        DrawPromptGlyph(dl, ImVec2(p.x + colW * 0.5f, p.y + gh * 0.5f), gh, g, live.Down(b));
        ImGui::Dummy(ImVec2(colW + 8.0f, gh));
        ImGui::SameLine(0, 0);
        std::string text = glyphName(b) + "   ->   " + ed.Describe(b, style) + (ed.Changed(b) ? "   (changed)" : "");
        if (ImGui::Selectable(text.c_str(), ed.Picked() == b)) ed.Pick(ed.Picked() == b ? -1 : b);
        if (ed.Picked() == b && !ed.HoldsLayer(b)) {
            ImGui::Indent(colW + 8.0f);
            ImGui::SetNextItemWidth(160.0f);
            const okay::PadOutput o = ed.Output(b);
            const int t = ed.Target(b);
            const std::string cur = o.Any() ? std::string("(a key or mouse)") : t < 0 ? std::string("Off") : glyphName(t);
            if (ImGui::BeginCombo("Acts as", cur.c_str())) {
                for (int j = 0; j < n; ++j)
                    if (ImGui::Selectable(glyphName(order[j]).c_str(), !o.Any() && t == order[j])) { ed.Rebind(b, order[j]); ImGui::CloseCurrentPopup(); }
                if (ImGui::Selectable("Off", !o.Any() && t < 0)) { ed.Disable(b); ImGui::CloseCurrentPopup(); }
                ImGui::EndCombo();
            }
            ImGui::SameLine(0, 8);
            if (ImGui::SmallButton("Swap with...")) listen(okay::PadRemapEditor::Listen::SwapWith, b);
            ImGui::SameLine(0, 8);
            if (ImGui::SmallButton("Give to...")) listen(okay::PadRemapEditor::Listen::Assign, b);
            ImGui::SameLine(0, 8);
            if (ImGui::SmallButton("Turn off")) ed.Disable(b);
            ImGui::SameLine(0, 8);
            if (ImGui::SmallButton("Reset")) ed.ResetButton(b);
            // A key or a mouse button of the game instead.
            ImGui::SetNextItemWidth(160.0f);
            const std::string keyNow = o.kind == okay::PadOutKind::Key ? okay::Input::KeyName(o.key) : std::string("(none)");
            if (ImGui::BeginCombo("Game key", keyNow.c_str())) {
                for (const char* k = RemapKeyChoices(); *k; ++k)
                    if (ImGui::Selectable(okay::Input::KeyName(*k).c_str(), o.kind == okay::PadOutKind::Key && o.key == *k)) { ed.SetKey(b, *k); ImGui::CloseCurrentPopup(); }
                ImGui::EndCombo();
            }
            ImGui::SameLine(0, 8);
            if (ImGui::SmallButton("Press a key...")) listen(okay::PadRemapEditor::Listen::Key, b);
            ImGui::SameLine(0, 8);
            ImGui::SetNextItemWidth(130.0f);
            if (ImGui::BeginCombo("Mouse", o.kind == okay::PadOutKind::Mouse ? okay::MouseButtonName(o.mouse) : "(none)")) {
                for (int mb = 0; mb < 5; ++mb)
                    if (ImGui::Selectable(okay::MouseButtonName(mb), o.kind == okay::PadOutKind::Mouse && o.mouse == mb)) { ed.SetMouse(b, mb); ImGui::CloseCurrentPopup(); }
                ImGui::EndCombo();
            }
            ImGui::Unindent(colW + 8.0f);
        }
        ImGui::PopID();
    }

    // Sticks and triggers.
    const okay::Input::PadSettings& player = okay::Input::GamepadSettings(r.slot >= 0 ? r.slot : 0);
    ImGui::Dummy(ImVec2(0, 4));
    if (ed.Layer() == 0) {
        bool swap = ed.Block().swapSticks;
        if (ImGui::Checkbox("Swap the sticks", &swap)) ed.SetSwapSticks(swap);
    }
    static const char* kStickNames[2] = {"Left stick", "Right stick"};
    for (int stIdx = 0; stIdx < 2; ++stIdx) {
        ImGui::PushID(100 + stIdx);
        ImGui::SeparatorText(kStickNames[stIdx]);
        const okay::StickOutput so = ed.StickOut(stIdx);
        const char* sends = so.kind == okay::StickOutKind::Mouse ? "The mouse" : so.kind == okay::StickOutKind::Keys ? "Four keys" : "A stick (normal)";
        ImGui::SetNextItemWidth(200.0f);
        if (ImGui::BeginCombo("Sends", sends)) {
            if (ImGui::Selectable("A stick (normal)", so.kind == okay::StickOutKind::Pad)) { ed.SetStickPad(stIdx); ImGui::CloseCurrentPopup(); }
            if (ImGui::Selectable("Keys W A S D", false)) { ed.SetStickKeys(stIdx, 'w', 'a', 's', 'd'); ImGui::CloseCurrentPopup(); }
            if (ImGui::Selectable("Arrow keys", false)) { ed.SetStickKeys(stIdx, okay::Input::KeyUp, okay::Input::KeyLeft, okay::Input::KeyDown, okay::Input::KeyRight); ImGui::CloseCurrentPopup(); }
            if (ImGui::Selectable("Keys I J K L", false)) { ed.SetStickKeys(stIdx, 'i', 'j', 'k', 'l'); ImGui::CloseCurrentPopup(); }
            if (ImGui::Selectable("The mouse", so.kind == okay::StickOutKind::Mouse)) { ed.SetStickMouse(stIdx, so.speed > 0 ? so.speed : 900.0f); ImGui::CloseCurrentPopup(); }
            ImGui::EndCombo();
        }
        if (so.kind == okay::StickOutKind::Keys) {
            ImGui::SameLine(0, 8);
            ImGui::TextDisabled("%s %s %s %s", okay::Input::KeyName(so.keys[0]).c_str(), okay::Input::KeyName(so.keys[1]).c_str(),
                                okay::Input::KeyName(so.keys[2]).c_str(), okay::Input::KeyName(so.keys[3]).c_str());
        }
        if (so.kind == okay::StickOutKind::Mouse) {
            float speed = so.speed;
            if (RemapSlider("speed", "Pointer speed", &speed, 50.0f, 3000.0f, "%.0f px/s")) ed.SetStickMouse(stIdx, speed);
        }
        if (ed.Layer() == 0) {
            const okay::Input::StickSettings ss = ed.StickFor(stIdx, player);
            const float raw = stIdx == 0 ? std::sqrt(live.lx * live.lx + live.ly * live.ly) : std::sqrt(live.rx * live.rx + live.ry * live.ry);
            ImGui::BeginGroup();
            DrawCurveGraph(ss, ed.SensitivityOf(stIdx), raw, 110.0f);
            ImGui::EndGroup();
            ImGui::SameLine(0, 14);
            ImGui::BeginGroup();
            bool ix = ed.Block().invert[stIdx * 2], iy = ed.Block().invert[stIdx * 2 + 1];
            if (ImGui::Checkbox("Invert left / right", &ix)) ed.SetInvert(stIdx * 2, ix);
            ImGui::SameLine(0, 10);
            if (ImGui::Checkbox("Invert up / down", &iy)) ed.SetInvert(stIdx * 2 + 1, iy);
            float dz = ss.deadZone, oz = ss.outerZone, cv = ss.curve, sens = ed.SensitivityOf(stIdx);
            if (RemapSlider("dz", "Dead zone", &dz, 0.0f, 0.5f, "%.2f")) ed.SetDeadZone(stIdx, dz);
            if (RemapSlider("oz", "Outer zone", &oz, 0.5f, 1.0f, "%.2f")) ed.SetOuterZone(stIdx, oz);
            if (RemapSlider("cv", "Curve", &cv, 0.2f, 3.0f, "%.2f")) ed.SetCurve(stIdx, cv);
            if (RemapSlider("se", "Sensitivity", &sens, 0.1f, 3.0f, "%.2f")) ed.SetSensitivity(stIdx, sens);
            if (ImGui::SmallButton("Reset this stick")) ed.ResetShape(stIdx);
            ImGui::EndGroup();
        }
        ImGui::PopID();
    }
    if (ed.Layer() == 0) {
        ImGui::SeparatorText("Triggers");
        for (int tIdx = 0; tIdx < 2; ++tIdx) {
            ImGui::PushID(200 + tIdx);
            const okay::RemapAxisShape& a = ed.Block().trigger[tIdx];
            float dz = a.hasInner ? a.inner : player.triggers.deadZone, oz = a.hasOuter ? a.outer : 1.0f;
            float cv = a.hasCurve ? a.curve : player.triggers.curve, sens = a.sensitivity;
            ImGui::Text("%s", glyphName(tIdx == 0 ? okay::Input::PadLT : okay::Input::PadRT).c_str());
            if (RemapSlider("dz", "Dead zone", &dz, 0.0f, 0.5f, "%.2f")) ed.SetDeadZone(2 + tIdx, dz);
            if (RemapSlider("oz", "Full pull at", &oz, 0.5f, 1.0f, "%.2f")) ed.SetOuterZone(2 + tIdx, oz);
            if (RemapSlider("cv", "Curve", &cv, 0.2f, 3.0f, "%.2f")) ed.SetCurve(2 + tIdx, cv);
            if (RemapSlider("se", "Sensitivity", &sens, 0.1f, 3.0f, "%.2f")) ed.SetSensitivity(2 + tIdx, sens);
            ImGui::PopID();
        }
    }

    // What the game gets, live.
    ImGui::SeparatorText("What the game gets now");
    const okay::PadEmitFrame pv = ed.Preview(live, player, 1.0f);   // dt 1: the pointer movement reads as pixels per second
    okay::ControllerPageModel shown = m;
    shown.live = okay::PadRemapEditor::LiveOf(pv.fed);
    DrawPadTestView(shown, style, std::min(ImGui::GetContentRegionAvail().x, 420.0f));
    {
        std::string keys;
        for (char k : pv.keys) { if (!keys.empty()) keys += ", "; keys += okay::Input::KeyName(k); }
        std::string mouse;
        for (int mb = 0; mb < 5; ++mb) if (pv.mouse & (1u << mb)) { if (!mouse.empty()) mouse += ", "; mouse += okay::MouseButtonName(mb); }
        ImGui::Text("Keys: %s    Mouse buttons: %s", keys.empty() ? "none" : keys.c_str(), mouse.empty() ? "none" : mouse.c_str());
        ImGui::Text("Pointer: %+.0f, %+.0f px/s    Layer: %s", pv.mouseMove.x, pv.mouseMove.y,
                    pv.layer ? std::to_string(pv.layer).c_str() : "normal");
    }

    // Saving.
    ImGui::Dummy(ImVec2(0, 4));
    ImGui::BeginDisabled(!ed.Dirty());
    if (ImGui::Button("Save")) saved = ed.Save();
    ImGui::SameLine(0, 8);
    if (ImGui::Button("Undo changes")) { ed.Open(ed.Path()); st.remapFor = 0; }
    ImGui::EndDisabled();
    ImGui::SameLine(0, 8);
    ImGui::BeginDisabled(!ed.HasBlock());
    if (ImGui::Button("Reset this controller")) ed.RemoveBlock();
    ImGui::EndDisabled();
    if (!ed.Status().empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("%s%s", ed.Dirty() ? "Not saved yet.  " : "", ed.Status().c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::PopID();
    return saved;
}

/// The whole page. `gamepadNav` (may be null): the "navigate menus with a controller" switch; `navNote` is shown under it.
/// Returns true when the switch was changed.
inline bool DrawControllersPage(PageState& st, bool* gamepadNav, const char* navNote) {
    bool changed = false;
    const okay::ControllerPageModel m = okay::BuildControllerPage(st.selectedId);
    ImGui::TextDisabled("%s", m.activeText.c_str());
    DrawPromptRow(true);
    ImGui::Dummy(ImVec2(0, 4));
    if (m.rows.empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(m.emptyText.c_str());
        ImGui::PopTextWrapPos();
    }
    for (int i = 0; i < (int)m.rows.size(); ++i) {
        const okay::ControllerRow& r = m.rows[(size_t)i];
        ImGui::PushID((int)r.id);
        if (ImGui::Selectable(r.name.c_str(), i == m.selected)) st.selectedId = r.id;   // (the label stays the same: it is the row's id)
        ImGui::TextDisabled("%s  |  %s  |  %s  |  Battery: %s  |  %s  |  %s%s", r.player.c_str(), r.type.c_str(), r.connection.c_str(),
                            r.battery.c_str(), r.maker.c_str(), r.usbId.c_str(), r.active ? "  |  last used" : "");
        ImGui::PopID();
    }
    if (m.test && m.selected >= 0) {
        const okay::ControllerRow& r = m.rows[(size_t)m.selected];
        ImGui::Dummy(ImVec2(0, 6));
        ImGui::Text("Test: %s", r.name.c_str());
        ImGui::TextDisabled("Press buttons and move the sticks: they light up and move here. Select is %s, back is %s.",
                            m.confirmPrompt.c_str(), m.backPrompt.c_str());
        DrawPadTestView(m, r.style, std::min(ImGui::GetContentRegionAvail().x, 420.0f));
        if (!m.notes.empty()) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextDisabled("%s", m.notes.c_str());
            ImGui::PopTextWrapPos();
        }
        if (!st.remapPath.empty() && DrawRemapEditor(st, m, r)) ++st.remapSaves;
    }
    if (gamepadNav) {
        ImGui::Dummy(ImVec2(0, 6));
        if (ImGui::Checkbox("Navigate menus with a controller", gamepadNav)) changed = true;
        if (navNote && *navNote) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextDisabled("%s", navNote);
            ImGui::PopTextWrapPos();
        }
    }
    return changed;
}

/// Which navigation inputs any connected controller holds now (the device model's live snapshots): D-pad or left stick
/// to move, the bottom face button to select, the right one to go back, the shoulder buttons to switch tabs.
inline OkayUI::GamepadNavHeld HeldFromPads() {
    OkayUI::GamepadNavHeld h;
    const bool listening = ImGui::GetFrameCount() - detail::ListenStamp() <= 2;   // the remapping editor waits for a press
    for (const okay::DeviceIdentity& d : okay::DeviceRegistry::Gamepads()) {
        const okay::LivePad& l = okay::DeviceRegistry::Live(d.slot);
        h.up = h.up || l.Down(okay::Input::PadUp) || l.ly > 0.6f;
        h.down = h.down || l.Down(okay::Input::PadDown) || l.ly < -0.6f;
        h.left = h.left || l.Down(okay::Input::PadLeft) || l.lx < -0.6f;
        h.right = h.right || l.Down(okay::Input::PadRight) || l.lx > 0.6f;
        h.accept = h.accept || l.Down(okay::Input::PadA);
        h.back = h.back || l.Down(okay::Input::PadB);
        h.prevTab = h.prevTab || l.Down(okay::Input::PadLB);
        h.nextTab = h.nextTab || l.Down(okay::Input::PadRB);
    }
    // While the remapping editor waits for a press, and until every button is let go after it, the pad moves no menu.
    const bool any = h.up || h.down || h.left || h.right || h.accept || h.back || h.prevTab || h.nextTab;
    if (listening) { detail::NavHeldBack() = true; return OkayUI::GamepadNavHeld(); }
    if (detail::NavHeldBack()) { if (any) return OkayUI::GamepadNavHeld(); detail::NavHeldBack() = false; }
    return h;
}

/// The connect / disconnect toast text of the next device event (and true), skipping active-device changes.
inline bool NextToast(std::string& text) {
    okay::DeviceEvent e;
    while (okay::DeviceRegistry::PopEvent(e))
        if (e.type != okay::DeviceEventType::ActiveChanged) { text = e.text; return true; }
    return false;
}

} // namespace okaycontrollers
