// Lighting > Graphics features: the quality level (Low / Medium / High / Ultra) and OkayRenderer's switches under it, each
// with a plain label (rule 19f) and the accurate name in its tooltip. A switch this device cannot run is greyed out with the
// reason; one an environment variable sets says so. Drawn with OkayUI through the editor's Dear-ImGui-named API.
// Written for this engine; no outside code.
#include "RendererSettingsPanel.hpp"
#include "imgui.h"
#include "EditorWidgets.hpp"   // FitCombo
#include "okay/Core/DisplaySettings.hpp"
#include <cstdlib>
#include <string>

namespace oked {

namespace {
using okay::DisplaySettings;
using okay::RendererSwitch;

void Tip(const std::string& text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", text.c_str());
}

// One switch (a row of DisplaySettings::SwitchRow): a tick box (on / off) or a list; greyed out with the reason where the
// device cannot run it, or while the switch it works with is off or not at the value it needs (SwitchRowUsable).
bool DrawSwitch(const okay::RendererSwitchRow& row) {
    const RendererSwitch s = row.s;
    const okay::RendererSwitchInfo& info = DisplaySettings::SwitchInfo(s);
    std::string reason;
    bool supported = DisplaySettings::RendererSupported(s, &reason);
    if (supported) supported = DisplaySettings::SwitchRowUsable(row, &reason);
    const char* env = info.env ? std::getenv(info.env) : nullptr;
    const bool overridden = env && DisplaySettings::EnvOverride(s, env) >= 0;
    std::string tip = info.tooltip;
    if (!supported) tip += "\n\nNot available: " + reason;
    if (overridden) tip += std::string("\n\nSet by ") + info.env + "=" + env + " for this run; the choice here is saved for later.";
    const std::string label = std::string(info.label) + (overridden ? "  (set for this run)" : "") + "##r_" + info.key;
    int value = supported ? DisplaySettings::RendererSwitchValue(s) : 0;
    bool changed = false;
    ImGui::BeginDisabled(!supported);
    if (info.values == 2) {
        bool on = value != 0;
        if (ImGui::Checkbox(label.c_str(), &on)) { DisplaySettings::SetRendererSwitch(s, on ? 1 : 0); changed = true; }
    } else if (FitCombo(label.c_str(), &value, info.choices, info.values)) {
        DisplaySettings::SetRendererSwitch(s, value);
        changed = true;
    }
    ImGui::EndDisabled();
    Tip(tip);
    return changed;
}
} // namespace

bool DrawRendererSwitches() {
    bool changed = false;
    // The level: choosing one sets every switch below (and clears the own choices).
    const char* levels[okay::DisplaySettings::kQualityLevels];
    for (int q = 0; q < DisplaySettings::kQualityLevels; ++q) levels[q] = DisplaySettings::QualityName(q);
    int q = DisplaySettings::Quality();
    if (FitCombo("Quality level##rquality", &q, levels, DisplaySettings::kQualityLevels)) { DisplaySettings::SetQuality(q); changed = true; }
    Tip("Sets every switch below at once, and the shadow and post switches above. Low is the fastest, Ultra the best looking.");
    if (!DisplaySettings::QualityChosen()) {
        ImGui::SameLine();
        ImGui::TextDisabled("(not chosen: every feature on)");
        Tip("No level was chosen yet: the renderer draws every feature as it ships, ray tracing included, each camera effect as "
            "the scene sets it, at full render scale. Pick a level to set them all.");
    }
    if (DisplaySettings::QualityCustom()) {
        ImGui::SameLine();
        ImGui::TextDisabled("(custom)");
        ImGui::SameLine();
        if (ImGui::SmallButton("Back to the level")) { DisplaySettings::ClearRendererChoices(); changed = true; }
        Tip("Forget the switches you set yourself: every switch takes the level's value again.");
    }
    // Every switch, by group, from the one table the game's Settings screen reads too (DisplaySettings::SwitchRow).
    int group = -1;
    for (int i = 0; i < okay::kRendererSwitches; ++i) {
        const okay::RendererSwitchRow& row = DisplaySettings::SwitchRow(i);
        if (row.group != group) {
            group = row.group;
            const std::string heading = std::string(DisplaySettings::SwitchGroupName(group)) + (group == 3 ? " (Ultra)" : "");
            ImGui::TextDisabled("%s", heading.c_str());
        }
        changed |= DrawSwitch(row);
    }
    return changed;
}

bool DrawRendererWindow(bool* open) {
    if (!open || !*open) return false;
    ImGui::SetNextWindowSize(ImVec2(440.0f, 720.0f), ImGuiCond_FirstUseEver);
    bool changed = false;
    if (ImGui::Begin("Graphics features", open)) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("What the 3D renderer draws. The Scene and Game views change at once; a game's Settings screen offers the same to its players.");
        ImGui::PopTextWrapPos();
        changed = DrawRendererSwitches();
    }
    ImGui::End();
    return changed;
}

std::string RendererSettingLines() {
    std::string out;
    if (DisplaySettings::QualityChosen()) out += "rquality " + std::to_string(DisplaySettings::Quality()) + "\n";
    for (int i = 0; i < okay::kRendererSwitches; ++i) {
        const RendererSwitch s = (RendererSwitch)i;
        if (DisplaySettings::RendererSwitchChosen(s))
            out += std::string("r_") + DisplaySettings::SwitchInfo(s).key + " " + std::to_string(DisplaySettings::RendererSwitchValue(s)) + "\n";
    }
    return out;
}

bool ApplyRendererSetting(const std::string& key, int value) {
    if (key == "rquality") { DisplaySettings::SetQuality(value); return true; }
    if (key.compare(0, 2, "r_") != 0) return false;
    for (int i = 0; i < okay::kRendererSwitches; ++i) {
        const RendererSwitch s = (RendererSwitch)i;
        if (key.compare(2, std::string::npos, DisplaySettings::SwitchInfo(s).key) == 0) {
            DisplaySettings::SetRendererSwitch(s, value);   // refused (left at the level) where this device cannot run it
            return true;
        }
    }
    return false;
}

} // namespace oked
