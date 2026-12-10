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

// The rows in a form with a label column (the Lighting tab, UI round 18; the Graphics features window has none and is unchanged).
// A list: its name goes in the column and the box after it, as every other row of the form (FitCombo put the name after the box).
bool SwitchList(const char* label, int* value, const char* const* items, int count) {
    if (OkayUI::LabelColumnWidth() > 0.0f) return ImGui::Combo(label, value, items, count);
    return FitCombo(label, value, items, count);
}
// A tick box: these names are whole phrases ("Faster shadows with many objects") that a label column would cut short, so a tick box
// keeps its name after it, a row of its own.
bool SwitchBox(const char* label, bool* on) {
    OkayUI::PushStyleVar(OkayUI::StyleVar_LabelColumn, 0.0f);
    const bool hit = ImGui::Checkbox(label, on);
    OkayUI::PopStyleVar();
    return hit;
}

// One switch: a tick box (on / off) or a list; greyed out with the reason where the device cannot run it, or while the
// switch it is part of (`parent`: ray-traced shadows, volumetric clouds) is off, or (`parentNeeds` >= 0) not at that
// value (the render scale's rows need Smooth edges at "Over time").
bool DrawSwitch(RendererSwitch s, RendererSwitch parent = RendererSwitch::Count, int parentNeeds = -1) {
    const okay::RendererSwitchInfo& info = DisplaySettings::SwitchInfo(s);
    std::string reason;
    bool supported = DisplaySettings::RendererSupported(s, &reason);
    if (supported && parent != RendererSwitch::Count) {
        const okay::RendererSwitchInfo& p = DisplaySettings::SwitchInfo(parent);
        const int pv = DisplaySettings::RendererSwitchValue(parent);
        if (parentNeeds < 0 ? pv == 0 : pv != parentNeeds) {
            supported = false;
            reason = std::string("it works with \"") + p.label + "\" " +
                     (parentNeeds < 0 || !p.choices ? std::string("on.") : std::string("at \"") + p.choices[parentNeeds] + "\".");
        }
    }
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
        if (SwitchBox(label.c_str(), &on)) { DisplaySettings::SetRendererSwitch(s, on ? 1 : 0); changed = true; }
    } else if (SwitchList(label.c_str(), &value, info.choices, info.values)) {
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
    const bool inForm = OkayUI::LabelColumnWidth() > 0.0f;   // the list fills its row there: what follows it goes on the next line
    if (SwitchList("Quality level##rquality", &q, levels, DisplaySettings::kQualityLevels)) { DisplaySettings::SetQuality(q); changed = true; }
    Tip("Sets every switch below at once, and the shadow and post switches above. Low is the fastest, Ultra the best looking.");
    if (DisplaySettings::QualityForThisRun()) {
        if (!inForm) ImGui::SameLine();
        ImGui::TextDisabled("(automatic for this PC)");
        Tip("No level was chosen yet: the editor uses the level a built game picks for this PC on its first run. It is not "
            "saved. Pick a level to keep it; Ultra turns every feature on, ray tracing included.");
    } else if (!DisplaySettings::QualityChosen()) {
        if (!inForm) ImGui::SameLine();
        ImGui::TextDisabled("(not chosen: every feature on)");
        Tip("No level was chosen yet: the renderer draws every feature as it ships, ray tracing included, each camera effect as "
            "the scene sets it, at full render scale. Pick a level to set them all.");
    }
    if (DisplaySettings::QualityCustom()) {
        if (!inForm) ImGui::SameLine();
        ImGui::TextDisabled("(custom)");
        ImGui::SameLine();
        if (ImGui::SmallButton("Back to the level")) { DisplaySettings::ClearRendererChoices(); changed = true; }
        Tip("Forget the switches you set yourself: every switch takes the level's value again.");
    }
    ImGui::TextDisabled("Edges and surfaces");
    changed |= DrawSwitch(RendererSwitch::AntiAliasing);
    changed |= DrawSwitch(RendererSwitch::Reflections);
    changed |= DrawSwitch(RendererSwitch::AmbientOcclusion);
    changed |= DrawSwitch(RendererSwitch::Decals);
    ImGui::TextDisabled("Light and shadow");
    changed |= DrawSwitch(RendererSwitch::ShadowQuality);
    changed |= DrawSwitch(RendererSwitch::SoftShadows, RendererSwitch::ShadowQuality);
    const int detailed = 2;   // Shading in corners: "Detailed" (the contact rays ride on its horizon pass)
    changed |= DrawSwitch(RendererSwitch::ContactShadows, RendererSwitch::AmbientOcclusion, detailed);
    changed |= DrawSwitch(RendererSwitch::ShadowCache, RendererSwitch::ShadowQuality);
    changed |= DrawSwitch(RendererSwitch::SeeThroughShadows);
    changed |= DrawSwitch(RendererSwitch::ScreenGi);
    changed |= DrawSwitch(RendererSwitch::ManyLights);
    changed |= DrawSwitch(RendererSwitch::VolumetricFog);
    ImGui::TextDisabled("Speed and memory");
    changed |= DrawSwitch(RendererSwitch::GpuCulling);
    changed |= DrawSwitch(RendererSwitch::TextureMemory);
    ImGui::TextDisabled("Ray tracing (Ultra)");
    changed |= DrawSwitch(RendererSwitch::RayTracing);
    changed |= DrawSwitch(RendererSwitch::RayTracedOcclusion, RendererSwitch::RayTracing);
    changed |= DrawSwitch(RendererSwitch::RayTracedReflections, RendererSwitch::RayTracing);
    changed |= DrawSwitch(RendererSwitch::RayTracedGi, RendererSwitch::RayTracing);
    changed |= DrawSwitch(RendererSwitch::RayTracedDenoise, RendererSwitch::RayTracing);
    ImGui::TextDisabled("Sky");
    changed |= DrawSwitch(RendererSwitch::Atmosphere);
    changed |= DrawSwitch(RendererSwitch::Clouds);
    changed |= DrawSwitch(RendererSwitch::CloudShadows, RendererSwitch::Clouds);
    ImGui::TextDisabled("Camera");
    changed |= DrawSwitch(RendererSwitch::AutoExposure);
    changed |= DrawSwitch(RendererSwitch::Bloom);
    changed |= DrawSwitch(RendererSwitch::ColourGrading);
    changed |= DrawSwitch(RendererSwitch::DepthOfField);
    changed |= DrawSwitch(RendererSwitch::MotionBlur);
    changed |= DrawSwitch(RendererSwitch::FilmGrain);
    changed |= DrawSwitch(RendererSwitch::LensFlare);
    ImGui::TextDisabled("Surfaces");
    changed |= DrawSwitch(RendererSwitch::Relief);
    changed |= DrawSwitch(RendererSwitch::TerrainLayers);
    changed |= DrawSwitch(RendererSwitch::TerrainCliffs);
    changed |= DrawSwitch(RendererSwitch::SubsurfaceBlur);
    changed |= DrawSwitch(RendererSwitch::BlendedTransparency);
    ImGui::TextDisabled("Particles");
    changed |= DrawSwitch(RendererSwitch::ParticleLighting);
    changed |= DrawSwitch(RendererSwitch::SoftParticles);
    changed |= DrawSwitch(RendererSwitch::ParticleShadows);
    ImGui::TextDisabled("Resolution");
    const int overTime = 3;   // Smooth edges: "Over time" (TAA brings the smaller picture to full size)
    changed |= DrawSwitch(RendererSwitch::RenderScale, RendererSwitch::AntiAliasing, overTime);
    changed |= DrawSwitch(RendererSwitch::Sharpening, RendererSwitch::AntiAliasing, overTime);
    changed |= DrawSwitch(RendererSwitch::DynamicResolution, RendererSwitch::AntiAliasing, overTime);
    ImGui::TextDisabled("Water");
    changed |= DrawSwitch(RendererSwitch::OceanWaves);
    changed |= DrawSwitch(RendererSwitch::WaterRefraction);
    changed |= DrawSwitch(RendererSwitch::WaterReflections);
    changed |= DrawSwitch(RendererSwitch::WaterFoam);
    changed |= DrawSwitch(RendererSwitch::Caustics);
    changed |= DrawSwitch(RendererSwitch::Underwater);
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
