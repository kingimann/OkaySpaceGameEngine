#pragma once
#include "okay/Scene/Component.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Components/UISlider.hpp"
#include "okay/Components/UIToggle.hpp"
#include "okay/Components/UIDropdown.hpp"
#include "okay/Components/UIButton.hpp"
#include "okay/Components/UIPanel.hpp"
#include "okay/Components/TextRenderer.hpp"
#include "okay/Components/UIElement.hpp"
#include "okay/Audio/AudioMixer.hpp"
#include "okay/Core/DisplaySettings.hpp"
#include "okay/Core/DisplayModes.hpp"
#include "okay/Core/AccessibilitySettings.hpp"
#include "okay/Components/TextRenderer.hpp"
#include "okay/Input/Cursor.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace okay {

/// Binds the prebuilt Settings screen (Music / Effects, Monitor, Display mode,
/// Resolution, Refresh rate, VSync, Quality, the Accessibility rows, Apply and Done)
/// to the audio mixer, the window and the render quality preset and to Accessibility
/// (text size, colour filter, high contrast, reduced motion and flashing, subtitles,
/// sound captions, hold-to-toggle and aim assist).
/// Monitor, display mode, resolution and refresh wait for Apply, then ask
/// "Keep these settings?" for 10 seconds and revert on their own if nobody keeps them.
/// VSync, quality, volume and the accessibility rows apply as they change (saved to
/// Prefs when Done is pressed). A scene saved before a row existed simply has no control
/// for it, and that row is skipped, so an older Settings object still loads.
/// Done hides the screen (and keeps a pending display change) and, when a Pause Menu
/// is in the scene, shows that again. While the screen is active the cursor is free
/// and GameInputBlocked reports a modal.
class SettingsScreen : public Behaviour {
public:
    static bool AnyOpen(const Scene* scene) {
        if (!scene) return false;
        for (auto* s : scene->FindObjectsOfType<SettingsScreen>())
            if (s && s->enabled && s->gameObject && s->gameObject->active) return true;
        return false;
    }

    /// The template panel is named "Settings". Play on a scene saved before this
    /// component existed still gets the bindings.
    /// The Text size dropdown's choices and the scale each stands for.
    static constexpr int kTextSizes = 5;
    static float TextSizeScale(int i) {
        static const float v[kTextSizes] = {0.75f, 1.0f, 1.25f, 1.5f, 2.0f};
        return v[i < 0 ? 0 : i >= kTextSizes ? kTextSizes - 1 : i];
    }
    static int TextSizeIndex(float scale) {   // the nearest choice
        int best = 0;
        for (int i = 1; i < kTextSizes; ++i)
            if (std::fabs(TextSizeScale(i) - scale) < std::fabs(TextSizeScale(best) - scale)) best = i;
        return best;
    }
    /// The Colour filter dropdown's choices (Off, Protanopia, Deuteranopia, Tritanopia).
    static constexpr int kColorFilters = 4;
    static ColorblindMode ColorFilterMode(int i) {
        static const ColorblindMode v[kColorFilters] = {ColorblindMode::None, ColorblindMode::Protanopia,
                                                        ColorblindMode::Deuteranopia, ColorblindMode::Tritanopia};
        return v[i < 0 ? 0 : i >= kColorFilters ? kColorFilters - 1 : i];
    }
    static int ColorFilterIndex(ColorblindMode m) {
        for (int i = 0; i < kColorFilters; ++i) if (ColorFilterMode(i) == m) return i;
        return 0;   // Achromatopsia has no correction to apply: shown as Off
    }
    /// Aim assist dropdown: Off, Low, Medium, High. Medium is the saved default.
    static constexpr int kAimLevels = 4;
    static AimAssist AimLevel(int i) {
        static const AimAssist v[kAimLevels] = {AimAssist::Off, AimAssist::Low, AimAssist::Medium, AimAssist::High};
        return v[i < 0 ? 0 : i >= kAimLevels ? kAimLevels - 1 : i];
    }
    static int AimIndex(AimAssist level) {
        for (int i = 0; i < kAimLevels; ++i) if (AimLevel(i) == level) return i;
        return 2;
    }

    static void Ensure(Scene& scene) {
        GameObject* root = scene.Find("Settings");
        if (!root) return;
        if (!root->GetComponent<SettingsScreen>()) root->AddComponent<SettingsScreen>();
        EnsureFocusRows(root);
    }

    /// High-visibility focus and thickness, added under the last row when a saved
    /// Settings screen does not have them yet. Grows the panel so Done stays clear.
    static void EnsureFocusRows(GameObject* root) {
        if (!root || !root->scene() || !root->transform) return;
        auto named = [&](const char* name) -> GameObject* {
            for (Transform* c : root->transform->Children())
                if (c && c->gameObject && c->gameObject->name == name) return c->gameObject;
            return nullptr;
        };
        if (named("FocusHighVisToggle") && named("FocusThicknessSlider")) return;
        const float bottom = LowestRow(root);
        const float yToggle = bottom + 12.0f;
        const float ySlider = yToggle + 36.0f;
        Scene& scene = *root->scene();
        auto add = [&](const char* name) {
            GameObject* g = scene.CreateGameObject(name);
            if (g->transform) g->transform->SetParent(root->transform, false);
            return g;
        };
        if (!named("FocusHighVisLabel")) {
            auto* t = add("FocusHighVisLabel")->AddComponent<TextRenderer>();
            t->text = "High-vis focus"; t->screenSpace = true; t->anchor = UIAnchor::TopLeft;
            t->screenPos = {32.0f, yToggle}; t->size = {300.0f, 24.0f}; t->pixelSize = 2.0f;
        }
        if (!named("FocusHighVisToggle")) {
            auto* tg = add("FocusHighVisToggle")->AddComponent<UIToggle>();
            tg->anchor = UIAnchor::TopLeft; tg->position = {364.0f, yToggle}; tg->size = {44.0f, 24.0f};
            tg->style = UIToggle::Style::Switch; tg->label = ""; tg->on = false;
        }
        if (!named("FocusThicknessLabel")) {
            auto* t = add("FocusThicknessLabel")->AddComponent<TextRenderer>();
            t->text = "Thickness"; t->screenSpace = true; t->anchor = UIAnchor::TopLeft;
            t->screenPos = {32.0f, ySlider}; t->size = {140.0f, 24.0f}; t->pixelSize = 2.0f;
        }
        if (!named("FocusThicknessSlider")) {
            auto* sl = add("FocusThicknessSlider")->AddComponent<UISlider>();
            sl->anchor = UIAnchor::TopLeft; sl->position = {180.0f, ySlider + 6.0f}; sl->size = {220.0f, 12.0f};
            sl->minValue = 0.5f; sl->maxValue = 3.0f; sl->value = 1.0f; sl->step = 0.25f;
        }
        GrowToFit(root, ySlider + 28.0f + 8.0f);
    }

    /// The bottom of the lowest row placed from the top (Done not counted): where rows added later go.
    static float LowestRow(GameObject* root) {
        float bottom = 0.0f;
        for (Transform* c : root->transform->Children()) {
            if (!c || !c->gameObject || c->gameObject->name == "BackButton") continue;
            UIRect r = GetUIRect(c->gameObject);
            if (!r.valid || !r.position || !r.sizePtr) continue;
            if (r.anchor != UIAnchor::TopLeft && r.anchor != UIAnchor::TopCenter && r.anchor != UIAnchor::TopRight) continue;
            bottom = std::max(bottom, r.position->y + r.sizePtr->y);
        }
        return bottom;
    }

    /// The Done button's top kept below `needTop` (rows added under the last row): the panel grows by the difference, and
    /// a Done button placed from the top moves down with it.
    static void GrowToFit(GameObject* root, float needTop) {
        auto* panel = root ? root->GetComponent<UIPanel>() : nullptr;
        if (!panel || !root->transform) return;
        float parentH = panel->size.y;
        float buttonTop = parentH - 76.0f;
        UIButton* fromTop = nullptr;
        for (Transform* c : root->transform->Children()) {
            if (!c || !c->gameObject || c->gameObject->name != "BackButton") continue;
            if (auto* b = c->gameObject->GetComponent<UIButton>()) {
                if (b->anchor == UIAnchor::BottomLeft || b->anchor == UIAnchor::BottomCenter || b->anchor == UIAnchor::BottomRight)
                    buttonTop = b->position.y + parentH - b->size.y;
                else { buttonTop = b->position.y; fromTop = b; }
            }
        }
        if (buttonTop >= needTop) return;
        panel->size.y = parentH + (needTop - buttonTop);
        if (fromTop) fromTop->position.y = needTop;
    }

    /// The graphics rows (OkayRenderer's main switches, okay/Core/DisplaySettings.hpp "Renderer features"): three lists on
    /// the left (smooth edges, shadows, shading in corners), three switches on the right (reflections, light beams in fog,
    /// many lights), under a GRAPHICS caption below the last row; added when a saved Settings screen does not have them.
    static constexpr int kGraphicsLists = 4, kGraphicsToggles = 4;
    // Lists: smooth edges, shadow quality, shading in corners (one switch each) and Ray tracing (Off / Shadows / Full:
    // DisplaySettings::RayTracingLevel, several switches). Switches: reflections, light beams in fog, many lights (one
    // switch each) and Realistic sky (the atmosphere, the clouds and their shadows: DisplaySettings::RealisticSky).
    static constexpr int kGraphicsGroup = 3;   // the last list and the last switch are the combined rows
    static RendererSwitch GraphicsList(int i) {
        static const RendererSwitch v[kGraphicsLists] = {RendererSwitch::AntiAliasing, RendererSwitch::ShadowQuality,
                                                         RendererSwitch::AmbientOcclusion, RendererSwitch::RayTracing};
        return v[i];
    }
    static RendererSwitch GraphicsToggle(int i) {
        static const RendererSwitch v[kGraphicsToggles] = {RendererSwitch::Reflections, RendererSwitch::VolumetricFog,
                                                           RendererSwitch::ManyLights, RendererSwitch::Atmosphere};
        return v[i];
    }
    static const char* GraphicsToggleLabel(int i) {   // short: four fit across the panel (the tooltips are in the editor)
        static const char* const v[kGraphicsToggles] = {"Reflections", "Light beams in fog", "Many lights", "Realistic sky"};
        return v[i];
    }
    static int ListValue(int i) {
        return i == kGraphicsGroup ? DisplaySettings::RayTracingLevel() : DisplaySettings::RendererSwitchValue(GraphicsList(i));
    }
    static bool SetListValue(int i, int v) {
        return i == kGraphicsGroup ? DisplaySettings::SetRayTracingLevel(v) : DisplaySettings::SetRendererSwitch(GraphicsList(i), v);
    }
    static bool ToggleValue(int i) {
        return i == kGraphicsGroup ? DisplaySettings::RealisticSky() : DisplaySettings::RendererSwitchValue(GraphicsToggle(i)) != 0;
    }
    static bool SetToggleValue(int i, bool on) {
        return i == kGraphicsGroup ? DisplaySettings::SetRealisticSky(on) : DisplaySettings::SetRendererSwitch(GraphicsToggle(i), on ? 1 : 0);
    }
    static std::string GraphicsName(RendererSwitch s) {   // "GraphicsAa", "GraphicsShadows", ... (the saved key, in words)
        std::string out = "Graphics";
        bool up = true;
        for (const char* k = DisplaySettings::SwitchInfo(s).key; *k; ++k) {
            if (*k == '_') { up = true; continue; }
            out += up ? (char)std::toupper((unsigned char)*k) : *k;
            up = false;
        }
        return out;
    }
    static void EnsureGraphicsRows(GameObject* root) {
        if (!root || !root->scene() || !root->transform) return;
        auto named = [&](const std::string& name) -> GameObject* {
            for (Transform* c : root->transform->Children())
                if (c && c->gameObject && c->gameObject->name == name) return c->gameObject;
            return nullptr;
        };
        if (named("GraphicsCaption")) return;
        const float bottom = LowestRow(root);
        Scene& scene = *root->scene();
        auto add = [&](const std::string& name) {
            GameObject* g = scene.CreateGameObject(name);
            if (g->transform) g->transform->SetParent(root->transform, false);
            return g;
        };
        auto label = [&](const std::string& name, const std::string& text, float x, float y, float w) {
            auto* t = add(name)->AddComponent<TextRenderer>();
            t->text = text; t->screenSpace = true; t->anchor = UIAnchor::TopLeft;
            t->screenPos = {x, y}; t->size = {w, 24.0f}; t->pixelSize = 2.0f;
        };
        // Two rows across the whole panel (four lists, then four switches), so the screen still fits a 720-pixel-high window.
        const float y0 = bottom + 6.0f, rowA = y0 + 20.0f, rowB = rowA + 34.0f;
        label("GraphicsCaption", "GRAPHICS", 28.0f, y0, 300.0f);
        if (GameObject* cap = named("GraphicsCaption"))   // the other section headers' look (UITemplates' Caption)
            if (auto* t = cap->GetComponent<TextRenderer>()) {
                t->pixelSize = 1.5f; t->size = {300.0f, 18.0f}; t->color = Color::FromBytes(66, 150, 250);
                t->uppercase = true; t->letterSpacing = 1.0f;
            }
        for (int i = 0; i < kGraphicsLists; ++i) {
            const RendererSwitch s = GraphicsList(i);
            const RendererSwitchInfo& info = DisplaySettings::SwitchInfo(s);
            const float x = 28.0f + 228.0f * (float)i;
            label(GraphicsName(s) + "Label", i == kGraphicsGroup ? "Ray tracing" : info.label, x, rowA + 4.0f, 118.0f);
            auto* dd = add(GraphicsName(s) + "Dropdown")->AddComponent<UIDropdown>();
            dd->anchor = UIAnchor::TopLeft; dd->position = {x + 118.0f, rowA}; dd->size = {104.0f, 32.0f};
            if (i == kGraphicsGroup) dd->options = {"Off", "Shadows", "Full"};
            else dd->options.assign(info.choices, info.choices + info.values);
            dd->value = ListValue(i);
        }
        for (int i = 0; i < kGraphicsToggles; ++i) {
            const RendererSwitch s = GraphicsToggle(i);
            const float x = 28.0f + 228.0f * (float)i;
            label(GraphicsName(s) + "Label", GraphicsToggleLabel(i), x, rowB, 176.0f);
            auto* tg = add(GraphicsName(s) + "Toggle")->AddComponent<UIToggle>();
            tg->anchor = UIAnchor::TopLeft; tg->position = {x + 178.0f, rowB}; tg->size = {44.0f, 24.0f};
            tg->style = UIToggle::Style::Switch; tg->label = ""; tg->on = ToggleValue(i);
        }
        GrowToFit(root, rowB + 24.0f + 10.0f);
    }

    void Start() override {
        EnsureFocusRows(gameObject);
        EnsureGraphicsRows(gameObject);
        Bind();
        BindFocusRows();
        BindGraphicsRows();
        Pull();
        PullFocusRows();
        PullGraphicsRows();
        Scene* s = GetScene();
        if (!s || !gameObject) return;
        // A pause menu in the same scene is the screen the player sees first.
        if (GameObject* pause = s->Find("Pause Menu")) {
            m_returnTo = pause;
            gameObject->active = false;
        }
    }

    void Update(float) override {
        if (!gameObject || !gameObject->active) { m_open = false; return; }
        EnsureFocusRows(gameObject);
        EnsureGraphicsRows(gameObject);
        if (!m_open) {
            Bind();
            BindFocusRows();
            BindGraphicsRows();
            const bool dragging = (m_music && m_music->IsDragging()) || (m_effects && m_effects->IsDragging());
            if (!dragging) { Pull(); PullFocusRows(); PullGraphicsRows(); }
            m_open = true;
        }
        Cursor::Capture(false);
        const bool picking = (m_monitor && m_monitor->open) || (m_mode && m_mode->open) ||
                             (m_resolution && m_resolution->open) || (m_refresh && m_refresh->open);
        if (!picking && DisplaySettings::Generation() != m_seenGen) PullDisplay();
        else FillDisplayChoices();
        Push();
        RefreshConfirm();
        PushFocusRows();
        PushGraphicsRows();
    }

    void LateUpdate(float) override {
        if (!m_open) return;
        if (m_apply && m_apply->WasClicked()) ApplyDraft();
        if (m_keep && m_keep->WasClicked()) { DisplaySettings::KeepTrial(); RefreshConfirm(); }
        if (m_revert && m_revert->WasClicked()) { DisplaySettings::RevertTrial(); PullDisplay(); RefreshConfirm(); }
        if (m_done && m_done->WasClicked()) {
            if (DisplaySettings::TrialActive()) DisplaySettings::KeepTrial();
            Close();
        }
    }

private:
    UISlider*   m_music = nullptr;
    UISlider*   m_effects = nullptr;
    UIToggle*   m_full = nullptr;
    UIDropdown* m_monitor = nullptr;
    UIDropdown* m_mode = nullptr;
    UIDropdown* m_resolution = nullptr;
    UIDropdown* m_refresh = nullptr;
    UIButton*   m_apply = nullptr;
    UIButton*   m_keep = nullptr;
    UIButton*   m_revert = nullptr;
    GameObject* m_confirm = nullptr;
    GameObject* m_keepGo = nullptr;
    GameObject* m_revertGo = nullptr;
    TextRenderer* m_confirmText = nullptr;
    UIToggle*   m_vsync = nullptr;
    UIDropdown* m_quality = nullptr;
    int         m_seenGen = -1;
    UIDropdown* m_textSize = nullptr;
    UIDropdown* m_colorFilter = nullptr;
    UIToggle*   m_contrast = nullptr;
    UIToggle*   m_motion = nullptr;
    UIToggle*   m_flashing = nullptr;
    UIToggle*   m_subtitles = nullptr;
    UIToggle*   m_soundCaptions = nullptr;
    UIToggle*   m_holdToggle = nullptr;
    UIDropdown* m_aim = nullptr;
    UIButton*   m_done = nullptr;
    GameObject* m_returnTo = nullptr;
    bool        m_open = false;
    bool        m_bound = false;
    UIToggle*   m_focusHigh = nullptr;
    UISlider*   m_focusThick = nullptr;
    UIDropdown* m_gList[kGraphicsLists] = {};
    UIToggle*   m_gToggle[kGraphicsToggles] = {};
    TextRenderer* m_gListLabel[kGraphicsLists] = {};
    TextRenderer* m_gToggleLabel[kGraphicsToggles] = {};

    GameObject* Child(const char* name) const {
        if (!gameObject || !gameObject->transform) return nullptr;
        for (Transform* c : gameObject->transform->Children())
            if (c && c->gameObject && c->gameObject->name == name) return c->gameObject;
        return gameObject->scene() ? gameObject->scene()->Find(name) : nullptr;
    }

    void Bind() {
        if (m_bound) return;
        auto slider = [&](const char* n) -> UISlider* {
            GameObject* g = Child(n);
            return g ? g->GetComponent<UISlider>() : nullptr;
        };
        auto toggle = [&](const char* n) -> UIToggle* {
            GameObject* g = Child(n);
            return g ? g->GetComponent<UIToggle>() : nullptr;
        };
        m_music = slider("MusicSlider");
        m_effects = slider("SfxSlider");
        m_full = toggle("FullscreenToggle");
        if (GameObject* g = Child("MonitorDropdown")) m_monitor = g->GetComponent<UIDropdown>();
        if (GameObject* g = Child("DisplayModeDropdown")) m_mode = g->GetComponent<UIDropdown>();
        if (GameObject* g = Child("ResolutionDropdown")) m_resolution = g->GetComponent<UIDropdown>();
        if (GameObject* g = Child("RefreshDropdown")) m_refresh = g->GetComponent<UIDropdown>();
        if (GameObject* g = Child("ApplyButton")) m_apply = g->GetComponent<UIButton>();
        if (GameObject* g = Child("KeepButton")) { m_keepGo = g; m_keep = g->GetComponent<UIButton>(); }
        if (GameObject* g = Child("RevertButton")) { m_revertGo = g; m_revert = g->GetComponent<UIButton>(); }
        if (GameObject* g = Child("ConfirmLabel")) { m_confirm = g; m_confirmText = g->GetComponent<TextRenderer>(); }
        m_vsync = toggle("VsyncToggle");
        if (GameObject* g = Child("QualityDropdown")) m_quality = g->GetComponent<UIDropdown>();
        if (GameObject* g = Child("TextSizeDropdown")) m_textSize = g->GetComponent<UIDropdown>();
        if (GameObject* g = Child("ColorFilterDropdown")) m_colorFilter = g->GetComponent<UIDropdown>();
        m_contrast = toggle("HighContrastToggle");
        m_motion = toggle("ReduceMotionToggle");
        m_flashing = toggle("ReduceFlashingToggle");
        m_subtitles = toggle("SubtitlesToggle");
        m_soundCaptions = toggle("SoundCaptionsToggle");
        m_holdToggle = toggle("HoldToggleToggle");
        if (GameObject* g = Child("AimAssistDropdown")) m_aim = g->GetComponent<UIDropdown>();
        if (GameObject* g = Child("BackButton")) m_done = g->GetComponent<UIButton>();
        m_bound = m_music || m_effects || m_full || m_vsync || m_quality || m_done || m_monitor || m_mode ||
                  m_resolution || m_refresh || m_apply ||
                  m_textSize || m_colorFilter || m_contrast || m_motion || m_flashing ||
                  m_subtitles || m_soundCaptions || m_holdToggle || m_aim;
    }

    void FillDisplayChoices() {
        if (m_monitor) {
            std::vector<std::string> names;
            const auto& mons = DisplaySettings::Monitors();
            if (mons.empty()) names.push_back("This display");
            else for (const DisplayMonitor& m : mons)
                names.push_back(m.name.empty() ? "Display " + std::to_string(m.index + 1) : m.name);
            if (m_monitor->options != names) m_monitor->options = std::move(names);
            if (m_monitor->value >= (int)m_monitor->options.size()) m_monitor->value = (int)m_monitor->options.size() - 1;
            if (m_monitor->value < 0) m_monitor->value = 0;
        }
        if (m_mode) {
            const std::vector<std::string> modes = {"Windowed", "Borderless", "Fullscreen"};
            if (m_mode->options != modes) m_mode->options = modes;
            if (m_mode->value < 0) m_mode->value = 0;
            if (m_mode->value > 2) m_mode->value = 2;
        }
        const int mon = m_monitor ? m_monitor->value : 0;
        const bool haveMons = !DisplaySettings::Monitors().empty();
        const std::vector<DisplayMode> modeList = haveMons ? DisplaySettings::MonitorModes(mon) : std::vector<DisplayMode>{};
        const std::vector<DisplayResolution> sizes = modeList.empty() ? DisplaySettings::Resolutions() : ResolutionsFromModes(modeList);
        if (m_resolution) {
            std::vector<std::string> labels;
            for (const DisplayResolution& r : sizes) labels.push_back(r.Label());
            if (labels.empty()) labels.push_back("Default");
            if (m_resolution->options != labels) m_resolution->options = std::move(labels);
            if (m_resolution->value >= (int)m_resolution->options.size()) m_resolution->value = (int)m_resolution->options.size() - 1;
            if (m_resolution->value < 0) m_resolution->value = 0;
        }
        int rw = 0, rh = 0;
        if (m_resolution && !sizes.empty()) {
            int i = m_resolution->value;
            if (i < 0) i = 0;
            if (i >= (int)sizes.size()) i = (int)sizes.size() - 1;
            rw = sizes[(std::size_t)i].width;
            rh = sizes[(std::size_t)i].height;
        }
        if (m_refresh) {
            const std::vector<int> rates = modeList.empty() ? std::vector<int>{} : RefreshRatesFor(modeList, rw, rh);
            std::vector<std::string> labels;
            if (rates.empty()) labels.push_back("Default");
            else for (int hz : rates) labels.push_back(std::to_string(hz) + " Hz");
            if (m_refresh->options != labels) m_refresh->options = std::move(labels);
            if (m_refresh->value >= (int)m_refresh->options.size()) m_refresh->value = (int)m_refresh->options.size() - 1;
            if (m_refresh->value < 0) m_refresh->value = 0;
        }
    }

    void PullDisplay() {
        FillDisplayChoices();
        if (m_mode) m_mode->value = (int)DisplaySettings::Mode();
        if (m_monitor) {
            int idx = DisplaySettings::MonitorIndex();
            if (idx < 0 || idx >= (int)m_monitor->options.size()) idx = 0;
            m_monitor->value = idx;
        }
        FillDisplayChoices();
        if (m_resolution && DisplaySettings::HasResolution()) {
            const std::string label = DisplaySettings::Resolution().Label();
            for (int i = 0; i < (int)m_resolution->options.size(); ++i)
                if (m_resolution->options[(std::size_t)i] == label) m_resolution->value = i;
        }
        if (m_refresh) {
            m_refresh->value = 0;
            if (DisplaySettings::RefreshHz() > 0) {
                const std::string label = std::to_string(DisplaySettings::RefreshHz()) + " Hz";
                for (int i = 0; i < (int)m_refresh->options.size(); ++i)
                    if (m_refresh->options[(std::size_t)i] == label) m_refresh->value = i;
            }
        }
        m_seenGen = DisplaySettings::Generation();
    }

    void RefreshConfirm() {
        const bool on = DisplaySettings::TrialActive();
        if (m_confirm) m_confirm->active = on;
        if (on && m_confirmText) {
            int secs = (int)(DisplaySettings::TrialSecondsLeft() + 0.999f);
            if (secs < 1) secs = 1;
            m_confirmText->text = "Keep these settings? " + std::to_string(secs);
        }
        if (m_keepGo) m_keepGo->active = on;
        if (m_revertGo) m_revertGo->active = on;
    }

    void ApplyDraft() {
        WindowMode mode = m_mode ? (WindowMode)std::clamp(m_mode->value, 0, 2) : DisplaySettings::Mode();
        int w = 0, h = 0;
        if (m_resolution && m_resolution->value >= 0 && m_resolution->value < (int)m_resolution->options.size()) {
            const std::string& label = m_resolution->options[(std::size_t)m_resolution->value];
            if (std::sscanf(label.c_str(), "%d x %d", &w, &h) != 2) { w = 0; h = 0; }
        }
        int hz = 0;
        if (m_refresh && m_refresh->value >= 0 && m_refresh->value < (int)m_refresh->options.size()) {
            const std::string& label = m_refresh->options[(std::size_t)m_refresh->value];
            if (label != "Default") hz = std::atoi(label.c_str());
        }
        const int mon = m_monitor ? m_monitor->value : -1;
        const bool monitorChange = !DisplaySettings::Monitors().empty() && mon >= 0 &&
            mon != DisplaySettings::MonitorIndex() && !(DisplaySettings::MonitorIndex() < 0 && mon == 0);
        const bool modeChange = mode != DisplaySettings::Mode();
        const bool sizeChange = w > 0 && (w != DisplaySettings::Width() || h != DisplaySettings::Height());
        const bool rateChange = hz != DisplaySettings::RefreshHz();
        if (!monitorChange && !modeChange && !sizeChange && !rateChange) return;
        if (!DisplaySettings::TrialActive()) DisplaySettings::BeginTrial(10.f);
        if (monitorChange) DisplaySettings::SetMonitorIndex(mon);
        if (modeChange) DisplaySettings::SetMode(mode);
        if (sizeChange) DisplaySettings::SetResolution(w, h);
        if (rateChange) DisplaySettings::SetRefreshHz(hz);
        m_seenGen = DisplaySettings::Generation();
        RefreshConfirm();
    }

    /// The Quality list has the "Auto (High)" row (index kQualityLevels, after Low / Medium / High) when the game allows
    /// the automatic pick or the saved level already is the automatic one (round H3).
    bool QualityHasAutoRow() const {
        return m_quality && m_quality->options.size() == (std::size_t)DisplaySettings::kQualityLevels + 1;
    }
    int QualityShown() const {
        return QualityHasAutoRow() && DisplaySettings::QualityAuto() ? DisplaySettings::kQualityLevels : DisplaySettings::Quality();
    }

    void Pull() {
        // Load re-reads what is saved; a level in force for this run only (OKAY_QUALITY, the software renderer) stays.
        const bool runOnly = DisplaySettings::QualityForThisRun();
        const int runLevel = DisplaySettings::Quality();
        DisplaySettings::Load();
        if (runOnly) DisplaySettings::SetQualityForThisRun(runLevel);
        AudioMixer::LoadSettings();
        if (m_music) m_music->value = AudioMixer::groupVolume[(int)AudioGroup::Music];
        if (m_effects) m_effects->value = AudioMixer::groupVolume[(int)AudioGroup::SFX];
        if (m_full) m_full->on = DisplaySettings::Fullscreen();
        PullDisplay();
        if (m_vsync) m_vsync->on = DisplaySettings::VSync();
        if (m_quality) {
            const std::size_t n = (std::size_t)DisplaySettings::kQualityLevels;
            // Our own list: this one, or one saved before Ultra (three levels, perhaps with Auto); a custom list is left alone.
            const std::size_t have = m_quality->options.size();
            if (have + 1 >= n && have <= n + 1) FillQualityLabels();
            m_quality->value = QualityShown();
        }
        const AccessibilitySettings& a = Accessibility::Get();
        if (m_textSize) m_textSize->value = TextSizeIndex(a.textScale);
        if (m_colorFilter) m_colorFilter->value = ColorFilterIndex(a.colorblind);
        if (m_contrast) m_contrast->on = a.highContrast;
        if (m_motion) m_motion->on = a.reduceMotion;
        if (m_flashing) m_flashing->on = a.reduceFlashing;
        if (m_subtitles) m_subtitles->on = a.subtitles.enabled;
        if (m_soundCaptions) m_soundCaptions->on = a.subtitles.soundCaptions;
        if (m_holdToggle) m_holdToggle->on = a.toggleAllHolds;
        if (m_aim) m_aim->value = AimIndex(a.aimAssist);
    }

    void Push() {
        bool audio = false;
        if (m_music && m_music->value != AudioMixer::groupVolume[(int)AudioGroup::Music]) {
            AudioMixer::groupVolume[(int)AudioGroup::Music] = m_music->value;
            audio = true;
        }
        if (m_effects && m_effects->value != AudioMixer::groupVolume[(int)AudioGroup::SFX]) {
            AudioMixer::groupVolume[(int)AudioGroup::SFX] = m_effects->value;
            AudioMixer::groupVolume[(int)AudioGroup::UI] = m_effects->value;
            audio = true;
        }
        if (audio) AudioMixer::SaveSettings();
        if (m_full && m_full->on != DisplaySettings::Fullscreen()) DisplaySettings::SetFullscreen(m_full->on);
        if (m_vsync && m_vsync->on != DisplaySettings::VSync()) DisplaySettings::SetVSync(m_vsync->on);
        if (m_quality && m_quality->value != QualityShown()) {
            if (QualityHasAutoRow() && m_quality->value == DisplaySettings::kQualityLevels) DisplaySettings::UseAutoQuality();   // back to Auto
            else DisplaySettings::SetQuality(m_quality->value);   // the player's own choice from now on
        }
        // Accessibility: each row changes its setting the moment it changes, so the screen redraws at the new size.
        const AccessibilitySettings& a = Accessibility::Get();
        if (m_textSize && m_textSize->value != TextSizeIndex(a.textScale)) Accessibility::SetTextScale(TextSizeScale(m_textSize->value));
        if (m_colorFilter && m_colorFilter->value != ColorFilterIndex(a.colorblind))
            Accessibility::SetColorblind(ColorFilterMode(m_colorFilter->value), 1.0f);
        if (m_contrast && m_contrast->on != a.highContrast) Accessibility::SetHighContrast(m_contrast->on);
        if (m_motion && m_motion->on != a.reduceMotion) Accessibility::SetReduceMotion(m_motion->on);
        if (m_flashing && m_flashing->on != a.reduceFlashing) Accessibility::SetReduceFlashing(m_flashing->on);
        if (m_subtitles && m_subtitles->on != a.subtitles.enabled) {
            SubtitleSettings sub = a.subtitles;
            sub.enabled = m_subtitles->on;
            Accessibility::SetSubtitles(sub);
        }
        if (m_soundCaptions && m_soundCaptions->on != a.subtitles.soundCaptions) {
            SubtitleSettings sub = Accessibility::Get().subtitles;
            sub.soundCaptions = m_soundCaptions->on;
            Accessibility::SetSubtitles(sub);
        }
        if (m_holdToggle && m_holdToggle->on != a.toggleAllHolds) Accessibility::SetToggleAllHolds(m_holdToggle->on);
        if (m_aim && m_aim->value != AimIndex(a.aimAssist)) Accessibility::SetAimAssist(AimLevel(m_aim->value));
    }

    /// Low / Medium / High / Ultra ("High (recommended)", "High (custom)"), then "Auto (High)" when the game offers it.
    void FillQualityLabels() {
        if (!m_quality) return;
        std::vector<std::string> labels;
        for (int i = 0; i < DisplaySettings::kQualityLevels; ++i) {
            std::string l = DisplaySettings::QualityOptionLabel(i);
            if (i == DisplaySettings::Quality() && DisplaySettings::QualityCustom()) l += " (custom)";
            labels.push_back(l);
        }
        if (DisplaySettings::AutoQualityEnabled() || DisplaySettings::QualityAuto()) labels.push_back(DisplaySettings::AutoQualityLabel());
        if (m_quality->options != labels) m_quality->options = std::move(labels);
    }

    void BindGraphicsRows() {
        for (int i = 0; i < kGraphicsLists; ++i) {
            const std::string n = GraphicsName(GraphicsList(i));
            m_gList[i] = nullptr; m_gListLabel[i] = nullptr;
            if (GameObject* g = Child((n + "Dropdown").c_str())) m_gList[i] = g->GetComponent<UIDropdown>();
            if (GameObject* g = Child((n + "Label").c_str())) m_gListLabel[i] = g->GetComponent<TextRenderer>();
        }
        for (int i = 0; i < kGraphicsToggles; ++i) {
            const std::string n = GraphicsName(GraphicsToggle(i));
            m_gToggle[i] = nullptr; m_gToggleLabel[i] = nullptr;
            if (GameObject* g = Child((n + "Toggle").c_str())) m_gToggle[i] = g->GetComponent<UIToggle>();
            if (GameObject* g = Child((n + "Label").c_str())) m_gToggleLabel[i] = g->GetComponent<TextRenderer>();
        }
    }
    /// The switches' values, and greyed out (with "not on this device" in the label) where the device cannot run them.
    void PullGraphicsRows() {
        // A row the device cannot run: greyed out, its label dimmed (the game screen has no tooltips; the editor names the reason).
        auto mark = [](TextRenderer* t, bool ok) {
            if (t) t->color = ok ? Color::FromBytes(232, 235, 240) : Color::FromBytes(110, 116, 128);
        };
        for (int i = 0; i < kGraphicsLists; ++i) {
            const bool ok = DisplaySettings::RendererSupported(GraphicsList(i));
            if (m_gList[i]) { m_gList[i]->value = ok ? ListValue(i) : 0; m_gList[i]->interactable = ok; m_gListSeen[i] = m_gList[i]->value; }
            mark(m_gListLabel[i], ok);
        }
        for (int i = 0; i < kGraphicsToggles; ++i) {
            const bool ok = DisplaySettings::RendererSupported(GraphicsToggle(i));
            if (m_gToggle[i]) { m_gToggle[i]->on = ok && ToggleValue(i); m_gToggle[i]->interactable = ok; m_gToggleSeen[i] = m_gToggle[i]->on; }
            mark(m_gToggleLabel[i], ok);
        }
    }
    /// A row the player changed (its value is not the one last shown) is their own choice (the level then shows as
    /// custom); a refused one goes back. Rows nobody touched follow a new level.
    void PushGraphicsRows() {
        bool changed = false;
        for (int i = 0; i < kGraphicsLists; ++i) {
            if (!m_gList[i] || m_gList[i]->open || m_gList[i]->value == m_gListSeen[i]) continue;
            if (!SetListValue(i, m_gList[i]->value)) m_gList[i]->value = ListValue(i);
            m_gListSeen[i] = m_gList[i]->value;
            changed = true;
        }
        for (int i = 0; i < kGraphicsToggles; ++i) {
            if (!m_gToggle[i] || m_gToggle[i]->on == m_gToggleSeen[i]) continue;
            if (!SetToggleValue(i, m_gToggle[i]->on)) m_gToggle[i]->on = ToggleValue(i);
            m_gToggleSeen[i] = m_gToggle[i]->on;
            changed = true;
        }
        if (changed || m_graphicsGen != DisplaySettings::Generation()) {
            PullGraphicsRows();
            FillQualityLabels();
            m_graphicsGen = DisplaySettings::Generation();
        }
    }
    int m_graphicsGen = -1;
    int  m_gListSeen[kGraphicsLists] = {};
    bool m_gToggleSeen[kGraphicsToggles] = {};

    void BindFocusRows() {
        m_focusHigh = nullptr;
        m_focusThick = nullptr;
        if (GameObject* g = Child("FocusHighVisToggle")) m_focusHigh = g->GetComponent<UIToggle>();
        if (GameObject* g = Child("FocusThicknessSlider")) m_focusThick = g->GetComponent<UISlider>();
    }
    void PullFocusRows() {
        const AccessibilitySettings& a = Accessibility::Get();
        if (m_focusHigh) m_focusHigh->on = a.focusHighVisibility;
        if (m_focusThick) m_focusThick->value = a.focusThicknessScale;
    }
    void PushFocusRows() {
        const AccessibilitySettings& a = Accessibility::Get();
        if (m_focusHigh && m_focusHigh->on != a.focusHighVisibility)
            Accessibility::SetFocusHighVisibility(m_focusHigh->on);
        const AccessibilitySettings& now = Accessibility::Get();
        if (m_focusThick && std::fabs(m_focusThick->value - now.focusThicknessScale) > 1e-4f)
            Accessibility::SetFocusThicknessScale(m_focusThick->value);
    }

    void Close() {
        AudioMixer::SaveSettings();
        DisplaySettings::Save();
        Accessibility::Save();
        m_open = false;
        if (gameObject) gameObject->active = false;
        if (m_returnTo) m_returnTo->active = true;
        else if (Scene* s = GetScene())
            if (GameObject* pause = s->Find("Pause Menu")) pause->active = true;
    }
};

} // namespace okay
