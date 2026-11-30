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
#include "imgui.h"
#include "okay/Input/DeviceModel.hpp"
#include "okay/Input/PlatformGamepad.hpp"
#include "okay/UI/OkayUIGamepadNav.hpp"
#include <cmath>
#include <cstdint>
#include <string>

namespace okaycontrollers {

struct PageState {
    std::uint32_t selectedId = 0;   ///< the row the person clicked (0: follow the active pad)
};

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
