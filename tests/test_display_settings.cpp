// Display settings: window modes, resolutions, vsync and the quality preset, as plain data
// that needs no window (docs/engine/display_settings.md).
#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Core/DisplaySettings.hpp"
#include "okay/VisualScript/VsBuiltins.hpp"
#include "okay/Render/ShadowSetup.hpp"
#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

using namespace okay;
namespace fs = std::filesystem;

namespace {

bool Listed(const std::vector<DisplayResolution>& list, int w, int h) {
    return std::find(list.begin(), list.end(), DisplayResolution{w, h}) != list.end();
}
bool Sorted(const std::vector<DisplayResolution>& list) {
    for (std::size_t i = 1; i < list.size(); ++i) {
        const long long a = (long long)list[i - 1].width * list[i - 1].height, b = (long long)list[i].width * list[i].height;
        if (a > b || (a == b && list[i - 1].width >= list[i].width)) return false;   // strictly increasing: sorted, no repeats
    }
    return true;
}
void ResetRenderer() {
    ShadowsEnabled() = true; PerPixelLighting() = false; BloomEnabled() = false; SSAOEnabled() = false; FXAAEnabled() = true;
    ShadowMapResolution() = 2048; ShadowDistance() = 80.0f; ShadowCascades() = 3; ShadowSoftness() = 2.5f;
}

} // namespace

int main() {
    RUN_SUITE("display_settings");
    Prefs::Clear();
    DisplaySettings::ResetToDefaults();
    ResetRenderer();

    // ---- Defaults ----
    {
        CHECK(DisplaySettings::Mode() == WindowMode::Windowed && !DisplaySettings::Fullscreen());
        CHECK(DisplaySettings::VSync() && DisplaySettings::Quality() == 2 && !DisplaySettings::QualityChosen());
        CHECK(!DisplaySettings::HasResolution() && DisplaySettings::Width() == 0 && DisplaySettings::Height() == 0);
        CHECK(DisplaySettings::ResolutionIndex() == -1 && !DisplaySettings::EffectiveResolution().Valid());
        CHECK(DisplaySettings::Summary() == "default size, windowed, vsync on, quality High");
    }

    // ---- Window modes ----
    {
        const auto modes = DisplaySettings::Modes();
        CHECK(modes.size() == 3 && modes[0] == WindowMode::Windowed && modes[1] == WindowMode::Borderless && modes[2] == WindowMode::Fullscreen);
        CHECK(std::string(DisplaySettings::ModeName(WindowMode::Windowed)) == "windowed");
        CHECK(std::string(DisplaySettings::ModeName(WindowMode::Borderless)) == "borderless");
        CHECK(std::string(DisplaySettings::ModeName(WindowMode::Fullscreen)) == "fullscreen");
        WindowMode m = WindowMode::Windowed;
        CHECK(DisplaySettings::ParseMode("Borderless", m) && m == WindowMode::Borderless);
        CHECK(DisplaySettings::ParseMode("  FULLSCREEN ", m) && m == WindowMode::Fullscreen);
        CHECK(DisplaySettings::ParseMode("window", m) && m == WindowMode::Windowed);
        CHECK(DisplaySettings::ParseMode("fullscreen_desktop", m) && m == WindowMode::Borderless);
        CHECK(DisplaySettings::ParseMode("2", m) && m == WindowMode::Fullscreen);
        m = WindowMode::Borderless;
        CHECK(!DisplaySettings::ParseMode("", m) && !DisplaySettings::ParseMode("wide", m) && !DisplaySettings::ParseMode("3", m) && m == WindowMode::Borderless);

        int gen = DisplaySettings::Generation();
        DisplaySettings::SetMode(WindowMode::Windowed);                       // no change: no bump
        CHECK(DisplaySettings::Generation() == gen);
        DisplaySettings::SetMode(WindowMode::Fullscreen);
        CHECK(DisplaySettings::Mode() == WindowMode::Fullscreen && DisplaySettings::Fullscreen() && DisplaySettings::Generation() == gen + 1);
        DisplaySettings::SetFullscreen(true);                                 // already full screen: the mode stays
        CHECK(DisplaySettings::Mode() == WindowMode::Fullscreen && DisplaySettings::Generation() == gen + 1);
        DisplaySettings::SetFullscreen(false);
        CHECK(DisplaySettings::Mode() == WindowMode::Windowed && !DisplaySettings::Fullscreen());
        DisplaySettings::SetFullscreen(true);                                 // the old on/off switch: a borderless window
        CHECK(DisplaySettings::Mode() == WindowMode::Borderless && DisplaySettings::Fullscreen());
        DisplaySettings::SetMode((WindowMode)99);                             // not a mode: windowed
        CHECK(DisplaySettings::Mode() == WindowMode::Windowed);
    }

    // ---- Resolution: clamping and any size in range ----
    {
        int gen = DisplaySettings::Generation();
        DisplaySettings::SetResolution(1234, 777);
        CHECK(DisplaySettings::HasResolution() && DisplaySettings::Width() == 1234 && DisplaySettings::Height() == 777);
        CHECK(DisplaySettings::Resolution() == DisplayResolution({1234, 777}) && DisplaySettings::Generation() == gen + 1);
        DisplaySettings::SetResolution(1234, 777);                            // the same: no bump
        CHECK(DisplaySettings::Generation() == gen + 1);
        DisplaySettings::SetResolution(100, 100);
        CHECK(DisplaySettings::Width() == DisplaySettings::kMinWidth && DisplaySettings::Height() == DisplaySettings::kMinHeight);
        DisplaySettings::SetResolution(-5, 0);
        CHECK(DisplaySettings::Width() == DisplaySettings::kMinWidth && DisplaySettings::Height() == DisplaySettings::kMinHeight);
        DisplaySettings::SetResolution(1 << 30, 1 << 30);
        CHECK(DisplaySettings::Width() == DisplaySettings::kMaxWidth && DisplaySettings::Height() == DisplaySettings::kMaxHeight);
        CHECK(DisplaySettings::ClampResolution(1920, 1080) == DisplayResolution({1920, 1080}));
        CHECK(DisplaySettings::ClampResolution(0, 5000) == DisplayResolution({DisplaySettings::kMinWidth, 5000}));
        CHECK(DisplayResolution({1920, 1080}).Label() == "1920 x 1080" && DisplayResolution({1920, 1080}).Aspect() > 1.77f);
        DisplaySettings::ClearResolution();
        CHECK(!DisplaySettings::HasResolution() && DisplaySettings::Width() == 0);
    }

    // ---- The list a settings screen offers ----
    {
        DisplaySettings::ResetToDefaults();
        const auto std1 = DisplaySettings::Resolutions();
        CHECK(std1.size() >= 10 && Sorted(std1) && Listed(std1, 1920, 1080) && Listed(std1, 1280, 720) && Listed(std1, 3840, 2160));
        for (const auto& r : std1)
            CHECK(r.width >= DisplaySettings::kMinWidth && r.height >= DisplaySettings::kMinHeight && r.width <= DisplaySettings::kMaxWidth);
        // The desktop's size cuts the list and is in it.
        DisplaySettings::SetDesktopResolution(1920, 1080);
        auto d1 = DisplaySettings::Resolutions();
        CHECK(Sorted(d1) && d1.back() == DisplayResolution({1920, 1080}) && !Listed(d1, 2560, 1440) && Listed(d1, 1280, 720));
        CHECK(DisplaySettings::DesktopResolution() == DisplayResolution({1920, 1080}));
        DisplaySettings::SetDesktopResolution(2000, 1000);                   // an odd size: kept, and nothing taller or wider
        auto d2 = DisplaySettings::Resolutions();
        CHECK(Sorted(d2) && Listed(d2, 2000, 1000) && !Listed(d2, 1920, 1080 + 120) && Listed(d2, 1280, 720));
        for (const auto& r : d2) CHECK(r.width <= 2000 && r.height <= 1000);
        DisplaySettings::SetDesktopResolution(0, 0);
        CHECK(DisplaySettings::Resolutions() == std1 && !DisplaySettings::DesktopResolution().Valid());

        // The host's own modes: out-of-range and repeated entries dropped, sorted.
        DisplaySettings::SetSupportedResolutions({{1920, 1080}, {1280, 720}, {1280, 720}, {100, 100}, {0, 0}, {800, 600}, {99999, 99999}, {-1, 600}});
        const auto host = DisplaySettings::Resolutions();
        CHECK(host.size() == 3 && host[0] == DisplayResolution({800, 600}) && host[1] == DisplayResolution({1280, 720}) && host[2] == DisplayResolution({1920, 1080}));
        CHECK(DisplaySettings::NearestResolution(1900, 1000) == DisplayResolution({1920, 1080}));
        CHECK(DisplaySettings::NearestResolution(1280, 720) == DisplayResolution({1280, 720}));
        CHECK(DisplaySettings::NearestResolution(1, 1) == DisplayResolution({800, 600}));
        CHECK(DisplaySettings::NearestResolution(8000, 8000) == DisplayResolution({1920, 1080}));
        CHECK(DisplaySettings::NearestResolution(1600, 900) == DisplayResolution({1280, 720}) || DisplaySettings::NearestResolution(1600, 900) == DisplayResolution({1920, 1080}));
        // Choosing by index.
        DisplaySettings::ClearResolution();
        DisplaySettings::SetResolutionIndex(1);
        CHECK(DisplaySettings::Resolution() == DisplayResolution({1280, 720}) && DisplaySettings::ResolutionIndex() == 1);
        DisplaySettings::SetResolutionIndex(-5);
        CHECK(DisplaySettings::ResolutionIndex() == 0);
        DisplaySettings::SetResolutionIndex(99);
        CHECK(DisplaySettings::ResolutionIndex() == 2 && DisplaySettings::Resolution() == DisplayResolution({1920, 1080}));
        DisplaySettings::SetResolution(1000, 700);                            // not in the list
        CHECK(DisplaySettings::ResolutionIndex() == -1);
        // An empty list goes back to the standard one.
        DisplaySettings::SetSupportedResolutions({});
        CHECK(DisplaySettings::Resolutions() == std1);
        DisplaySettings::SetSupportedResolutions({{1, 1}});                    // nothing usable left
        CHECK(DisplaySettings::Resolutions() == std1);
    }

    // ---- What a host applies ----
    {
        DisplaySettings::ResetToDefaults();
        CHECK(!DisplaySettings::EffectiveResolution().Valid());              // nothing chosen, desktop unknown: keep the host's size
        DisplaySettings::SetSupportedResolutions({{800, 600}, {1280, 720}, {1920, 1080}});
        DisplaySettings::SetResolution(1300, 700);
        CHECK(DisplaySettings::EffectiveResolution() == DisplayResolution({1300, 700}));        // windowed: any size
        DisplaySettings::SetMode(WindowMode::Fullscreen);
        CHECK(DisplaySettings::EffectiveResolution() == DisplayResolution({1280, 720}));        // full screen: a listed mode
        DisplaySettings::SetMode(WindowMode::Borderless);
        CHECK(DisplaySettings::EffectiveResolution() == DisplayResolution({1300, 700}));        // desktop unknown: the chosen size
        DisplaySettings::SetDesktopResolution(2560, 1440);
        CHECK(DisplaySettings::EffectiveResolution() == DisplayResolution({2560, 1440}));       // borderless covers the desktop
        DisplaySettings::ClearResolution();
        DisplaySettings::SetMode(WindowMode::Fullscreen);
        CHECK(DisplaySettings::EffectiveResolution() == DisplayResolution({2560, 1440}));       // none chosen: the desktop
        DisplaySettings::SetMode(WindowMode::Windowed);
        CHECK(!DisplaySettings::EffectiveResolution().Valid());
    }

    // ---- Quality: the preset drives shadow resolution and distance, and the switches ----
    {
        DisplaySettings::ResetToDefaults();
        ResetRenderer();
        // Nothing chosen yet: a game's own render settings (Build Settings) are left alone.
        ShadowDistance() = 55.0f; ShadowMapResolution() = 512; BloomEnabled() = true;
        DisplaySettings::SetVSync(false);                                     // another setting changed ...
        DisplaySettings::ApplyQuality();                                      // ... and the host re-applies: no overwrite
        CHECK(ShadowDistance() == 55.0f && ShadowMapResolution() == 512 && BloomEnabled());
        // Choosing High (the value it already has) still applies it.
        DisplaySettings::SetQuality(2);
        CHECK(DisplaySettings::QualityChosen());
        CHECK(ShadowMapResolution() == 4096 && ShadowDistance() == 120.0f && ShadowCascades() == 4 && ShadowSoftness() == 3.0f);
        CHECK(ShadowsEnabled() && PerPixelLighting() && BloomEnabled() && SSAOEnabled() && FXAAEnabled());
        DisplaySettings::SetQuality(1);
        CHECK(ShadowMapResolution() == 2048 && ShadowDistance() == 80.0f && ShadowCascades() == 3 && ShadowSoftness() == 2.5f);
        CHECK(ShadowsEnabled() && !PerPixelLighting() && !BloomEnabled() && !SSAOEnabled() && FXAAEnabled());
        DisplaySettings::SetQuality(0);
        CHECK(ShadowMapResolution() == 1024 && ShadowDistance() == 40.0f && ShadowCascades() == 1 && ShadowSoftness() == 1.0f);
        CHECK(!ShadowsEnabled() && !PerPixelLighting() && !BloomEnabled() && !SSAOEnabled() && !FXAAEnabled());
        // The table grows with the level, and fits the renderers' limits.
        for (int q = 1; q < DisplaySettings::kQualityLevels; ++q) {
            CHECK(DisplaySettings::Preset(q).shadowResolution >= DisplaySettings::Preset(q - 1).shadowResolution);
            CHECK(DisplaySettings::Preset(q).shadowDistance >= DisplaySettings::Preset(q - 1).shadowDistance);
            CHECK(DisplaySettings::Preset(q).shadowCascades >= DisplaySettings::Preset(q - 1).shadowCascades);
        }
        for (int q = 0; q < DisplaySettings::kQualityLevels; ++q) {
            const QualityPreset& p = DisplaySettings::Preset(q);
            CHECK(p.shadowCascades >= 1 && p.shadowCascades <= ShadowPlan::kMaxCascades);
            CHECK(p.shadowResolution >= 256 && p.shadowResolution <= 4096 && p.shadowDistance > 0.0f);
        }
        // Out of range levels clamp; names.
        DisplaySettings::SetQuality(-3);
        CHECK(DisplaySettings::Quality() == 0);
        DisplaySettings::SetQuality(99);
        CHECK(DisplaySettings::Quality() == 3);
        CHECK(std::string(DisplaySettings::QualityName(0)) == "Low" && std::string(DisplaySettings::QualityName(1)) == "Medium" &&
              std::string(DisplaySettings::QualityName(2)) == "High" && std::string(DisplaySettings::QualityName(3)) == "Ultra");
        CHECK(&DisplaySettings::Preset(-1) == &DisplaySettings::Preset(0) && &DisplaySettings::Preset(7) == &DisplaySettings::Preset(3));
        // ApplyQuality applies the chosen level; ApplyPreset any level.
        ShadowDistance() = 1.0f;
        DisplaySettings::ApplyQuality();
        CHECK(ShadowDistance() == 200.0f);
        DisplaySettings::ApplyPreset(0);
        CHECK(ShadowDistance() == 40.0f && DisplaySettings::Quality() == 3);
    }

    // ---- OkayRenderer's switches: the levels set them, own choices make the level "custom", saved and loaded ----
    {
        using RS = RendererSwitch;
        Prefs::Clear();
        DisplaySettings::ResetToDefaults();
        ResetRenderer();
        for (int i = 0; i < kRendererSwitches; ++i)   // as a device that runs everything (no renderer reported here)
            DisplaySettings::SetRendererSupport((RS)i, true);
        // Every switch has a key, a label, a tooltip and in-range values at every level.
        for (int i = 0; i < kRendererSwitches; ++i) {
            const RendererSwitchInfo& info = DisplaySettings::SwitchInfo((RS)i);
            CHECK(info.key && *info.key && info.label && *info.label && info.tooltip && *info.tooltip && info.values >= 2);
            CHECK((info.values == 2) == (info.choices == nullptr));
            for (int q = 0; q < DisplaySettings::kQualityLevels; ++q)
                CHECK(DisplaySettings::Preset(q).features[i] >= 0 && DisplaySettings::Preset(q).features[i] < info.values);
        }
        // The keys stay stable (saved files rely on them; the round-3 ones were kept from before round 3 merged).
        CHECK(std::string(DisplaySettings::SwitchInfo(RS::AntiAliasing).key) == "aa" &&
              std::string(DisplaySettings::SwitchInfo(RS::ManyLights).key) == "many_lights" &&
              std::string(DisplaySettings::SwitchInfo(RS::RayTracing).key) == "ray_tracing" &&
              std::string(DisplaySettings::SwitchInfo(RS::RayTracedGi).key) == "rt_gi" &&
              std::string(DisplaySettings::SwitchInfo(RS::Atmosphere).key) == "atmosphere" &&
              std::string(DisplaySettings::SwitchInfo(RS::Clouds).key) == "clouds" &&
              std::string(DisplaySettings::SwitchInfo(RS::RayTracedReflections).key) == "rt_reflections" &&
              std::string(DisplaySettings::SwitchInfo(RS::RayTracedDenoise).key) == "rt_denoise" &&
              std::string(DisplaySettings::SwitchInfo(RS::Decals).key) == "decals" &&
              std::string(DisplaySettings::SwitchInfo(RS::CloudShadows).key) == "cloud_shadows");
        // The camera effects and the render scale: appended after the round-3 switches, with their keys and variables.
        CHECK((int)RS::AutoExposure == 17 && (int)RS::DynamicResolution == 25);
        // The shadow switches, appended after the render scale: soft shadows by distance from Medium, contact shadows from
        // High (with the detailed corner shading they ride on, also from High), the shadow cache at every level.
        CHECK((int)RS::SoftShadows == 26 && (int)RS::ContactShadows == 27 && (int)RS::ShadowCache == 28 && kRendererSwitches == 49);
        {
            const RS sh[] = {RS::SoftShadows, RS::ContactShadows, RS::ShadowCache};
            const char* keys[] = {"soft_shadows", "contact_shadows", "shadow_cache"};
            const char* envs[] = {"OKAY_SOFT_SHADOWS", "OKAY_CONTACT_SHADOWS", "OKAY_SHADOW_CACHE"};
            for (int k = 0; k < 3; ++k) {
                const RendererSwitchInfo& info = DisplaySettings::SwitchInfo(sh[k]);
                CHECK(std::string(info.key) == keys[k] && info.env && std::string(info.env) == envs[k] && info.values == 2);
            }
            for (int q = 0; q < DisplaySettings::kQualityLevels; ++q) {
                const int* f = DisplaySettings::Preset(q).features;
                CHECK(f[(int)RS::SoftShadows] == (q >= 1 ? 1 : 0) && f[(int)RS::ContactShadows] == (q >= 2 ? 1 : 0) &&
                      f[(int)RS::ShadowCache] == 1);
                CHECK(f[(int)RS::ContactShadows] == 0 || f[(int)RS::AmbientOcclusion] == 2);   // they need the detailed pass
            }
            CHECK(DisplaySettings::EnvOverride(RS::SoftShadows, "0") == 0 && DisplaySettings::EnvOverride(RS::ContactShadows, "on") == 1);
        }
        // The water's switches: appended after the shadow switches, with their keys and variables.
        CHECK((int)RS::OceanWaves == 29 && (int)RS::Underwater == 34 && kRendererSwitches == 49);
        // Round 9: the lens flare, appended after the water's switches, on at every level (the scene's setting decides).
        {
            const RendererSwitchInfo& info = DisplaySettings::SwitchInfo(RS::LensFlare);
            CHECK((int)RS::LensFlare == 35 && std::string(info.key) == "lens_flare" && info.env &&
                  std::string(info.env) == "OKAY_LENS_FLARE" && info.values == 2 && std::string(info.label) == "Lens flare");
            for (int q = 0; q < DisplaySettings::kQualityLevels; ++q) CHECK(DisplaySettings::Preset(q).features[(int)RS::LensFlare] == 1);
            CHECK(DisplaySettings::EnvOverride(RS::LensFlare, "0") == 0 && DisplaySettings::EnvOverride(RS::LensFlare, "1") == 1);
        }
        // Round 10: the particles' two switches, appended, on at every level (each effect's own settings decide).
        {
            const RendererSwitchInfo& lit = DisplaySettings::SwitchInfo(RS::ParticleLighting);
            const RendererSwitchInfo& soft = DisplaySettings::SwitchInfo(RS::SoftParticles);
            CHECK((int)RS::ParticleLighting == 36 && std::string(lit.key) == "particle_lighting" && lit.env &&
                  std::string(lit.env) == "OKAY_PARTICLE_LIGHTING" && lit.values == 2 &&
                  std::string(lit.label) == "Light and shadow on particles");
            CHECK((int)RS::SoftParticles == 37 && std::string(soft.key) == "soft_particles" && soft.env &&
                  std::string(soft.env) == "OKAY_SOFT_PARTICLES" && soft.values == 2 && std::string(soft.label) == "Soft particle edges");
            for (int q = 0; q < DisplaySettings::kQualityLevels; ++q)
                CHECK(DisplaySettings::Preset(q).features[(int)RS::ParticleLighting] == 1 &&
                      DisplaySettings::Preset(q).features[(int)RS::SoftParticles] == 1);
            CHECK(DisplaySettings::EnvOverride(RS::ParticleLighting, "0") == 0 && DisplaySettings::EnvOverride(RS::SoftParticles, "off") == 0);
        }
        // Round 12: shadows from particles, appended, on at every level.
        {
            const RendererSwitchInfo& ps = DisplaySettings::SwitchInfo(RS::ParticleShadows);
            CHECK((int)RS::ParticleShadows == 40 && std::string(ps.key) == "particle_shadows" && ps.env &&
                  std::string(ps.env) == "OKAY_PARTICLE_SHADOWS" && ps.values == 2 && std::string(ps.label) == "Shadows from particles");
            for (int q = 0; q < DisplaySettings::kQualityLevels; ++q) CHECK(DisplaySettings::Preset(q).features[(int)RS::ParticleShadows] == 1);
            CHECK(DisplaySettings::EnvOverride(RS::ParticleShadows, "0") == 0 && DisplaySettings::EnvOverride(RS::ParticleShadows, "1") == 1);
        }
        // Round 11: shadows from see-through objects and depth in flat surfaces, appended, on at every level.
        {
            const RendererSwitchInfo& tint = DisplaySettings::SwitchInfo(RS::SeeThroughShadows);
            const RendererSwitchInfo& relief = DisplaySettings::SwitchInfo(RS::Relief);
            CHECK((int)RS::SeeThroughShadows == 38 && std::string(tint.key) == "seethrough_shadows" && tint.env &&
                  std::string(tint.env) == "OKAY_SEETHROUGH_SHADOWS" && tint.values == 2 &&
                  std::string(tint.label) == "Shadows from see-through objects");
            CHECK((int)RS::Relief == 39 && std::string(relief.key) == "relief" && relief.env &&
                  std::string(relief.env) == "OKAY_RELIEF" && relief.values == 2 && std::string(relief.label) == "Depth in flat surfaces");
            for (int q = 0; q < DisplaySettings::kQualityLevels; ++q)
                CHECK(DisplaySettings::Preset(q).features[(int)RS::SeeThroughShadows] == 1 && DisplaySettings::Preset(q).features[(int)RS::Relief] == 1);
            CHECK(DisplaySettings::EnvOverride(RS::SeeThroughShadows, "0") == 0 && DisplaySettings::EnvOverride(RS::Relief, "off") == 0);
        }
        {   // round 13's switches: place, key, variable, label, and the first quality level that has it
            auto round13 = [](RS sw, int place, const char* key, const char* env, const char* label, int fromLevel) {
                const RendererSwitchInfo& info = DisplaySettings::SwitchInfo(sw);
                CHECK((int)sw == place && std::string(info.key) == key && info.env && std::string(info.env) == env &&
                      info.values == 2 && std::string(info.label) == label);
                for (int q = 0; q < DisplaySettings::kQualityLevels; ++q)
                    CHECK(DisplaySettings::Preset(q).features[(int)sw] == (q >= fromLevel ? 1 : 0));
                CHECK(DisplaySettings::EnvOverride(sw, "0") == 0);
            };
            round13(RS::TerrainLayers, 41, "terrain_layers", "OKAY_TERRAIN_LAYERS", "Sharp painted ground", 0);
            round13(RS::SubsurfaceBlur, 42, "subsurface_blur", "OKAY_SUBSURFACE_BLUR", "Soft light in skin", 1);
            round13(RS::ScreenGi, 43, "screen_gi", "OKAY_SCREEN_GI", "Bounced light on screen", 2);
            round13(RS::BlendedTransparency, 44, "blended_transparency", "OKAY_BLENDED_TRANSPARENCY", "See-through in any order", 0);
            round13(RS::TerrainCliffs, 45, "terrain_cliffs", "OKAY_TERRAIN_CLIFFS", "Pictures on cliffs", 1);   // round 14
        }
        // Detail of far objects (LOD), appended after rounds 9 to 14: Low keeps each level half as far, Ultra twice as far.
        CHECK((int)RS::ObjectDetail == 46 && std::string(DisplaySettings::SwitchInfo(RS::ObjectDetail).key) == "object_detail" &&
              DisplaySettings::SwitchInfo(RS::ObjectDetail).values == 4);
        for (int q = 0; q < DisplaySettings::kQualityLevels; ++q) CHECK(DisplaySettings::Preset(q).features[(int)RS::ObjectDetail] == q);
        CHECK(DisplaySettings::RendererSwitchValue(RS::ObjectDetail) == 2);   // nobody chose: the groups' own thresholds
        CHECK(DisplaySettings::LodBiasOf(0) == 0.5f && DisplaySettings::LodBiasOf(1) == 0.75f && DisplaySettings::LodBiasOf(2) == 1.0f &&
              DisplaySettings::LodBiasOf(3) == 2.0f && DisplaySettings::LodBiasOf(-4) == 0.5f && DisplaySettings::LodBiasOf(9) == 2.0f);
        // Smooth detail changes (the LOD cross-fade) and Mesh memory, appended after it: the fade on at every level
        // and as shipped, the mesh budget as the texture budget (256 MB at Low, 512 MB, 1 GB at Ultra).
        CHECK((int)RS::LodCrossFade == 47 && (int)RS::MeshMemory == 48 &&
              std::string(DisplaySettings::SwitchInfo(RS::LodCrossFade).key) == "lod_cross_fade" &&
              std::string(DisplaySettings::SwitchInfo(RS::LodCrossFade).env) == "OKAY_LOD_CROSS_FADE" &&
              std::string(DisplaySettings::SwitchInfo(RS::MeshMemory).key) == "mesh_memory" &&
              DisplaySettings::SwitchInfo(RS::MeshMemory).values == 4);
        for (int q = 0; q < DisplaySettings::kQualityLevels; ++q) {
            const int* f = DisplaySettings::Preset(q).features;
            CHECK(f[(int)RS::LodCrossFade] == 1 && f[(int)RS::MeshMemory] == f[(int)RS::TextureMemory]);
        }
        CHECK(DisplaySettings::RendererSwitchValue(RS::LodCrossFade) == 1 && DisplaySettings::RendererSwitchValue(RS::MeshMemory) == 1);
        CHECK(DisplaySettings::MeshBudgetBytes(1) == 512.0f * 1024.0f * 1024.0f && DisplaySettings::MeshBudgetBytes(3) == 2048.0f * 1024.0f * 1024.0f);
        CHECK(DisplaySettings::EnvOverride(RS::LodCrossFade, "0") == 0 && DisplaySettings::EnvOverride(RS::LodCrossFade, "on") == 1);
        // The settings lists' table (the editor's Graphics features window and the game's Settings screen both draw
        // from it): every switch has exactly one row, the groups come in order with a heading each, a row's label is
        // there, and the switch a row works with is a real one with a value it can have. A switch added to the enum
        // without a row (or a row listed twice) fails here.
        {
            int rowsOf[kRendererSwitches] = {};
            int group = 0;
            bool ordered = true, parents = true, labels = true;
            for (int i = 0; i < kRendererSwitches; ++i) {
                const RendererSwitchRow& row = DisplaySettings::SwitchRow(i);
                const int s = (int)row.s;
                if (s < 0 || s >= kRendererSwitches) { ordered = false; continue; }
                ++rowsOf[s];
                ordered = ordered && row.group >= group && row.group <= group + 1 && row.group < kRendererSwitchGroups;
                group = row.group;
                const RendererSwitchInfo& info = DisplaySettings::SwitchInfo(row.s);
                labels = labels && info.label && *info.label && info.key && *info.key;
                if (row.parent != RS::Count) {
                    const int p = (int)row.parent;
                    parents = parents && p >= 0 && p < kRendererSwitches && p != s &&
                              row.parentNeeds < DisplaySettings::SwitchInfo(row.parent).values;
                } else {
                    parents = parents && row.parentNeeds == -1;
                }
            }
            int missing = 0, twice = 0;
            for (int i = 0; i < kRendererSwitches; ++i) { missing += rowsOf[i] == 0; twice += rowsOf[i] > 1; }
            if (missing || twice)
                for (int i = 0; i < kRendererSwitches; ++i)
                    if (rowsOf[i] != 1) std::printf("  switch %d has %d settings rows\n", i, rowsOf[i]);
            CHECK(missing == 0 && twice == 0);
            CHECK(ordered && group == kRendererSwitchGroups - 1 && parents && labels);
            for (int g = 0; g < kRendererSwitchGroups; ++g) {
                const char* name = DisplaySettings::SwitchGroupName(g);
                CHECK(name && *name);
            }
            // A row that works with another switch is usable only while that one allows it, and says why not.
            const RendererSwitchRow* soft = nullptr;
            const RendererSwitchRow* scale = nullptr;
            for (int i = 0; i < kRendererSwitches; ++i) {
                if (DisplaySettings::SwitchRow(i).s == RS::SoftShadows) soft = &DisplaySettings::SwitchRow(i);
                if (DisplaySettings::SwitchRow(i).s == RS::RenderScale) scale = &DisplaySettings::SwitchRow(i);
            }
            CHECK(soft && scale && soft->parent == RS::ShadowQuality && scale->parent == RS::AntiAliasing && scale->parentNeeds == 3);
            if (soft && scale) {
                std::string why;
                CHECK(DisplaySettings::SwitchRowUsable(*soft) && DisplaySettings::SwitchRowUsable(*scale));
                DisplaySettings::SetRendererSwitch(RS::ShadowQuality, 0);
                DisplaySettings::SetRendererSwitch(RS::AntiAliasing, 1);
                CHECK(!DisplaySettings::SwitchRowUsable(*soft, &why) && why == "it works with \"Shadow quality\" on.");
                CHECK(!DisplaySettings::SwitchRowUsable(*scale, &why) && why == "it works with \"Smooth edges\" at \"Over time\".");
                DisplaySettings::ClearRendererChoices();
            }
        }
        {
            const RS water[] = {RS::OceanWaves, RS::WaterRefraction, RS::WaterReflections, RS::WaterFoam, RS::Caustics, RS::Underwater};
            const char* keys[] = {"ocean_waves", "water_refraction", "water_reflections", "water_foam", "caustics", "underwater"};
            const char* envs[] = {"OKAY_OCEAN_FFT", "OKAY_WATER_REFRACTION", "OKAY_WATER_SSR", "OKAY_WATER_FOAM", "OKAY_CAUSTICS", "OKAY_UNDERWATER"};
            for (int k = 0; k < 6; ++k) {
                const RendererSwitchInfo& info = DisplaySettings::SwitchInfo(water[k]);
                CHECK(std::string(info.key) == keys[k] && info.env && std::string(info.env) == envs[k] && info.values == 2);
            }
            // In the levels: the FFT ocean and the caustics from High (Gerstner waves below), the water's reflections from
            // Medium, refraction, foam and the underwater view at every level.
            for (int q = 0; q < DisplaySettings::kQualityLevels; ++q) {
                const int* f = DisplaySettings::Preset(q).features;
                CHECK(f[(int)RS::OceanWaves] == (q >= 2 ? 1 : 0) && f[(int)RS::Caustics] == (q >= 2 ? 1 : 0));
                CHECK(f[(int)RS::WaterReflections] == (q >= 1 ? 1 : 0));
                CHECK(f[(int)RS::WaterRefraction] == 1 && f[(int)RS::WaterFoam] == 1 && f[(int)RS::Underwater] == 1);
            }
        }
        {
            const RS camUp[] = {RS::AutoExposure, RS::Bloom, RS::ColourGrading, RS::DepthOfField, RS::MotionBlur, RS::FilmGrain,
                                RS::RenderScale, RS::Sharpening, RS::DynamicResolution};
            const char* keys[] = {"auto_exposure", "bloom", "colour_grading", "depth_of_field", "motion_blur", "film_grain",
                                  "render_scale", "sharpening", "dynamic_resolution"};
            const char* envs[] = {"OKAY_AUTO_EXPOSURE", "OKAY_PHYSICAL_BLOOM", "OKAY_LUT", "OKAY_BOKEH", "OKAY_MOTION_BLUR",
                                  "OKAY_FILM_GRAIN", "OKAY_RENDER_SCALE", "OKAY_SHARPEN", "OKAY_DYNAMIC_RESOLUTION"};
            for (int k = 0; k < 9; ++k) {
                const RendererSwitchInfo& info = DisplaySettings::SwitchInfo(camUp[k]);
                CHECK(std::string(info.key) == keys[k] && info.env && std::string(info.env) == envs[k]);
            }
        }
        // In the levels: exposure, bloom, the look-up table and grain (the scene's choice) at every level; depth of field
        // and motion blur from Medium; Low at 67 % with sharpening, Medium 85 %, High and Ultra 100 %; dynamic resolution off.
        for (int q = 0; q < DisplaySettings::kQualityLevels; ++q) {
            const int* f = DisplaySettings::Preset(q).features;
            CHECK(f[(int)RS::AutoExposure] == 1 && f[(int)RS::Bloom] == 1 && f[(int)RS::ColourGrading] == 1 && f[(int)RS::FilmGrain] == 1);
            CHECK(f[(int)RS::DepthOfField] == (q >= 1 ? 1 : 0) && f[(int)RS::MotionBlur] == (q >= 1 ? 1 : 0));
            CHECK(f[(int)RS::RenderScale] == (q == 0 ? 2 : q == 1 ? 1 : 0) && f[(int)RS::Sharpening] == 1 && f[(int)RS::DynamicResolution] == 0);
        }
        CHECK(DisplaySettings::RenderScaleOf(0) == 1.0f && DisplaySettings::RenderScaleOf(1) == 0.85f &&
              DisplaySettings::RenderScaleOf(2) == 0.67f && DisplaySettings::RenderScaleOf(3) == 0.5f && DisplaySettings::RenderScaleOf(9) == 0.5f);
        CHECK(DisplaySettings::DynamicResolutionTargetMs(0) == 0.0f && std::fabs(DisplaySettings::DynamicResolutionTargetMs(2) - 16.667f) < 0.01f &&
              std::fabs(DisplaySettings::DynamicResolutionTargetMs(1) - 33.333f) < 0.01f);
        CHECK(std::string(DisplaySettings::SwitchInfo(RS::RenderScale).choices[2]) == "67 %" &&
              std::string(DisplaySettings::SwitchInfo(RS::DynamicResolution).choices[2]) == "60 fps");
        // Round 3 in the levels: ray tracing and its parts only at Ultra; decals at every level; the realistic sky from
        // Medium, the clouds and their shadows from High.
        for (RS r : {RS::RayTracing, RS::RayTracedOcclusion, RS::RayTracedGi, RS::RayTracedReflections, RS::RayTracedDenoise})
            for (int q = 0; q < DisplaySettings::kQualityLevels; ++q)
                CHECK(DisplaySettings::Preset(q).features[(int)r] == (q == 3 ? 1 : 0));
        for (int q = 0; q < DisplaySettings::kQualityLevels; ++q) {
            CHECK(DisplaySettings::Preset(q).features[(int)RS::Decals] == 1);
            CHECK(DisplaySettings::Preset(q).features[(int)RS::Atmosphere] == (q >= 1 ? 1 : 0));
            CHECK(DisplaySettings::Preset(q).features[(int)RS::Clouds] == (q >= 2 ? 1 : 0));
            CHECK(DisplaySettings::Preset(q).features[(int)RS::CloudShadows] == (q >= 2 ? 1 : 0));
        }
        // Nothing chosen: every feature as it ships (on), ray tracing included; the shadows and textures at High's.
        CHECK(DisplaySettings::RendererSwitchValue(RS::AntiAliasing) == 3 && DisplaySettings::RendererSwitchValue(RS::Reflections) == 1 &&
              DisplaySettings::RendererSwitchValue(RS::VolumetricFog) == 1 && DisplaySettings::RendererSwitchValue(RS::AmbientOcclusion) == 2 &&
              DisplaySettings::RendererSwitchValue(RS::ManyLights) == 1 && DisplaySettings::RendererSwitchValue(RS::GpuCulling) == 1);
        for (int i = 0; i < kRendererSwitches; ++i)
            if (i != (int)RS::ShadowQuality && i != (int)RS::TextureMemory && i != (int)RS::RenderScale && i != (int)RS::DynamicResolution)
                CHECK(DisplaySettings::RendererSwitchValue((RS)i) >= 1);
        // ... each camera effect as the scene sets it, full render scale with the sharpening as shipped, no dynamic resolution.
        CHECK(DisplaySettings::RendererSwitchValue(RS::RenderScale) == 0 && DisplaySettings::RendererSwitchValue(RS::DynamicResolution) == 0 &&
              DisplaySettings::RendererSwitchValue(RS::Sharpening) == 1 && DisplaySettings::RendererSwitchValue(RS::FilmGrain) == 1);
        CHECK(DisplaySettings::RayTracingLevel() == 2 && !DisplaySettings::QualityChosen() && !DisplaySettings::QualityCustom());
        // The presets set them all.
        DisplaySettings::SetQuality(0);   // (smooth edges over time: TAA brings Low's 67 % render scale to full size)
        CHECK(DisplaySettings::RendererSwitchValue(RS::AntiAliasing) == 3 && DisplaySettings::RendererSwitchValue(RS::RenderScale) == 2 &&
              DisplaySettings::RendererSwitchValue(RS::DepthOfField) == 0 && DisplaySettings::RendererSwitchValue(RS::MotionBlur) == 0 && DisplaySettings::RendererSwitchValue(RS::Reflections) == 0 &&
              DisplaySettings::RendererSwitchValue(RS::VolumetricFog) == 0 && DisplaySettings::RendererSwitchValue(RS::AmbientOcclusion) == 0 &&
              DisplaySettings::RendererSwitchValue(RS::ManyLights) == 0 && DisplaySettings::RendererSwitchValue(RS::ShadowQuality) == 0);
        DisplaySettings::SetQuality(1);
        CHECK(DisplaySettings::RendererSwitchValue(RS::AmbientOcclusion) == 1 && DisplaySettings::RendererSwitchValue(RS::ShadowQuality) == 2 &&
              DisplaySettings::RendererSwitchValue(RS::ManyLights) == 1 && DisplaySettings::RendererSwitchValue(RS::Reflections) == 0);
        DisplaySettings::SetQuality(3);
        CHECK(DisplaySettings::RendererSwitchValue(RS::ShadowQuality) == 4 && DisplaySettings::RendererSwitchValue(RS::TextureMemory) == 2 &&
              DisplaySettings::RendererSwitchValue(RS::RayTracing) == 1);
        CHECK(!DisplaySettings::QualityCustom() && DisplaySettings::QualityLabel() == "Ultra");
        // An own choice: the level shows as custom, the choice is saved, the shadow switches follow at once.
        int gen = DisplaySettings::Generation();
        CHECK(DisplaySettings::SetRendererSwitch(RS::Reflections, 0));
        CHECK(DisplaySettings::Generation() == gen + 1 && DisplaySettings::RendererSwitchChosen(RS::Reflections));
        CHECK(DisplaySettings::QualityCustom() && DisplaySettings::QualityLabel() == "Ultra (custom)");
        CHECK(Prefs::GetInt("video.r.reflections", -1) == 0 && !Prefs::Has("video.r.aa"));
        CHECK(DisplaySettings::SetRendererSwitch(RS::ShadowQuality, 1));
        CHECK(ShadowsEnabled() && ShadowMapResolution() == 1024 && ShadowCascades() == 1);
        CHECK(DisplaySettings::SetRendererSwitch(RS::ShadowQuality, 0) && !ShadowsEnabled());
        CHECK(DisplaySettings::SetRendererSwitch(RS::AntiAliasing, 9) && DisplaySettings::RendererSwitchValue(RS::AntiAliasing) == 3);   // clamped
        // Saved and loaded: the round trip keeps the level and the own choices.
        DisplaySettings::Save();
        DisplaySettings::ResetToDefaults();
        CHECK(!DisplaySettings::RendererSwitchChosen(RS::Reflections) && DisplaySettings::RendererSwitchValue(RS::Reflections) == 1);
        DisplaySettings::Load();
        CHECK(DisplaySettings::Quality() == 3 && DisplaySettings::RendererSwitchChosen(RS::Reflections));
        CHECK(DisplaySettings::RendererSwitchValue(RS::Reflections) == 0 && DisplaySettings::RendererSwitchValue(RS::ShadowQuality) == 0);
        CHECK(DisplaySettings::QualityLabel() == "Ultra (custom)" && !DisplaySettings::RendererSwitchChosen(RS::VolumetricFog));
        Prefs::SetInt("video.r.ao", 77);   // a bad saved value is clamped
        DisplaySettings::Load();
        CHECK(DisplaySettings::RendererSwitchValue(RS::AmbientOcclusion) == 2);
        // Choosing a level again clears the own choices.
        DisplaySettings::SetQuality(2);
        CHECK(!DisplaySettings::QualityCustom() && !DisplaySettings::RendererSwitchChosen(RS::Reflections) && !Prefs::Has("video.r.reflections"));
        CHECK(ShadowsEnabled() && ShadowMapResolution() == 4096);
        // ClearRendererChoices too, without changing the level.
        DisplaySettings::SetRendererSwitch(RS::VolumetricFog, 0);
        DisplaySettings::ClearRendererChoices();
        CHECK(DisplaySettings::Quality() == 2 && DisplaySettings::RendererSwitchValue(RS::VolumetricFog) == 1 && !Prefs::Has("video.r.volumetric_fog"));
        // A switch the device cannot run is refused, with the reason; off is always allowed; the renderer reads 0.
        DisplaySettings::SetRendererSupport(RS::ManyLights, false, "This graphics device has no compute shaders (OpenGL).");
        std::string why;
        gen = DisplaySettings::Generation();
        CHECK(!DisplaySettings::SetRendererSwitch(RS::ManyLights, 1, &why) && why.find("no compute shaders") != std::string::npos);
        CHECK(DisplaySettings::Generation() == gen && !DisplaySettings::RendererSwitchChosen(RS::ManyLights));
        CHECK(DisplaySettings::RendererSwitchValue(RS::ManyLights) == 1 && DisplaySettings::EffectiveRendererSwitch(RS::ManyLights) == 0);
        CHECK(DisplaySettings::SetRendererSwitch(RS::ManyLights, 0));
        std::string reason;
        CHECK(!DisplaySettings::RendererSupported(RS::ManyLights, &reason) && reason.find("OpenGL") != std::string::npos);
        DisplaySettings::SetRendererSupport(RS::ManyLights, true);
        // The game screen's combined rows: Ray tracing Off / Shadows / Full, Realistic sky.
        DisplaySettings::SetQuality(2);
        CHECK(DisplaySettings::RayTracingLevel() == 0 && DisplaySettings::RealisticSky());
        CHECK(DisplaySettings::SetRayTracingLevel(1) && DisplaySettings::RayTracingLevel() == 1);
        CHECK(DisplaySettings::RendererSwitchValue(RS::RayTracing) == 1 && DisplaySettings::RendererSwitchValue(RS::RayTracedOcclusion) == 1 &&
              DisplaySettings::RendererSwitchValue(RS::RayTracedDenoise) == 1 && DisplaySettings::RendererSwitchValue(RS::RayTracedGi) == 0 &&
              DisplaySettings::RendererSwitchValue(RS::RayTracedReflections) == 0);
        CHECK(DisplaySettings::SetRayTracingLevel(2) && DisplaySettings::RayTracingLevel() == 2 && DisplaySettings::QualityLabel() == "High (custom)");
        CHECK(DisplaySettings::SetRayTracingLevel(0) && DisplaySettings::RayTracingLevel() == 0);
        CHECK(DisplaySettings::SetRealisticSky(false) && !DisplaySettings::RealisticSky());
        CHECK(DisplaySettings::RendererSwitchValue(RS::Clouds) == 0 && DisplaySettings::RendererSwitchValue(RS::CloudShadows) == 0);
        CHECK(DisplaySettings::SetRealisticSky(true) && DisplaySettings::RendererSwitchValue(RS::CloudShadows) == 1);
        // Ray tracing where the device has no compute: refused with the reason, also through the combined row.
        DisplaySettings::SetRendererSupport(RS::RayTracing, false, "This graphics device has no compute shaders (test).");
        CHECK(!DisplaySettings::SetRayTracingLevel(2, &why) && why.find("compute") != std::string::npos);
        CHECK(DisplaySettings::RayTracingLevel() == 0 && DisplaySettings::EffectiveRendererSwitch(RS::RayTracing) == 0);
        DisplaySettings::SetRendererSupport(RS::RayTracing, true);
        CHECK(DisplaySettings::EnvOverride(RS::RayTracing, "0") == 0 && DisplaySettings::EnvOverride(RS::Atmosphere, "off") == 0 &&
              std::string(DisplaySettings::SwitchInfo(RS::RayTracedGi).env) == "OKAY_RAYTRACED_GI");
        // The environment variables override (the parsing, without changing the environment).
        CHECK(DisplaySettings::EnvOverride(RS::Reflections, "0") == 0 && DisplaySettings::EnvOverride(RS::Reflections, "off") == 0 &&
              DisplaySettings::EnvOverride(RS::Reflections, "on") == 1 && DisplaySettings::EnvOverride(RS::Reflections, "") == -1 &&
              DisplaySettings::EnvOverride(RS::Reflections, nullptr) == -1 && DisplaySettings::EnvOverride(RS::Reflections, "maybe") == -1);
        CHECK(DisplaySettings::EnvOverride(RS::AntiAliasing, "MSAA") == 2 && DisplaySettings::EnvOverride(RS::AntiAliasing, "taa") == 3 &&
              DisplaySettings::EnvOverride(RS::AntiAliasing, "edge") == 1 && DisplaySettings::EnvOverride(RS::AntiAliasing, "off") == 0 &&
              DisplaySettings::EnvOverride(RS::AntiAliasing, "host") == -1);
        CHECK(DisplaySettings::EnvOverride(RS::AmbientOcclusion, "legacy") == 1 && DisplaySettings::EnvOverride(RS::AmbientOcclusion, "none") == 0 &&
              DisplaySettings::EnvOverride(RS::AmbientOcclusion, "gtao") == 2);
        CHECK(DisplaySettings::EnvOverride(RS::ShadowQuality, "ultra") == 4 && DisplaySettings::EnvOverride(RS::ShadowQuality, "1") == 1);
        CHECK(DisplaySettings::EnvOverride(RS::ManyLights, "0") == 0);
        // The render scale's variables give numbers: the nearest choice is shown (the renderer uses the exact value).
        CHECK(DisplaySettings::EnvOverride(RS::RenderScale, "0.5") == 3 && DisplaySettings::EnvOverride(RS::RenderScale, "85") == 1 &&
              DisplaySettings::EnvOverride(RS::RenderScale, "0.7") == 2 && DisplaySettings::EnvOverride(RS::RenderScale, "1") == 0 &&
              DisplaySettings::EnvOverride(RS::RenderScale, "abc") == -1);
        CHECK(DisplaySettings::EnvOverride(RS::Sharpening, "0") == 0 && DisplaySettings::EnvOverride(RS::Sharpening, "0.5") == 1 &&
              DisplaySettings::EnvOverride(RS::Sharpening, "off") == 0);
        CHECK(DisplaySettings::EnvOverride(RS::DynamicResolution, "16.7") == 2 && DisplaySettings::EnvOverride(RS::DynamicResolution, "33") == 1 &&
              DisplaySettings::EnvOverride(RS::DynamicResolution, "8") == 3 && DisplaySettings::EnvOverride(RS::DynamicResolution, "0") == 0 &&
              DisplaySettings::EnvOverride(RS::DynamicResolution, "x") == -1);
        CHECK(DisplaySettings::EnvOverride(RS::MotionBlur, "0") == 0 && DisplaySettings::EnvOverride(RS::AutoExposure, "on") == 1);
        CHECK(std::string(DisplaySettings::SwitchInfo(RS::Reflections).env) == "OKAY_SSR" &&
              std::string(DisplaySettings::SwitchInfo(RS::ManyLights).env) == "OKAY_RENDERER_CLUSTERS");
        CHECK(DisplaySettings::TextureBudgetBytes(0) == 256.0f * 1024 * 1024 && DisplaySettings::TextureBudgetBytes(9) == 2048.0f * 1024 * 1024);
        Prefs::Clear();
        DisplaySettings::ResetToDefaults();
        ResetRenderer();
    }

    // ---- Persistence through Prefs ----
    {
        Prefs::Clear();
        DisplaySettings::ResetToDefaults();
        DisplaySettings::SetMode(WindowMode::Fullscreen);
        DisplaySettings::SetResolution(2560, 1440);
        DisplaySettings::SetVSync(false);
        CHECK(Prefs::GetString("video.windowmode") == "fullscreen" && Prefs::GetInt("video.fullscreen", -1) == 1);   // older readers still see "on"
        CHECK(Prefs::GetInt("video.width") == 2560 && Prefs::GetInt("video.height") == 1440 && Prefs::GetInt("video.vsync", -1) == 0);
        CHECK(!Prefs::Has("video.quality"));                                  // a level nobody chose is not saved
        DisplaySettings::SetQuality(1);
        CHECK(Prefs::GetInt("video.quality", -1) == 1);

        // Through a real prefs file.
        const fs::path dir = fs::temp_directory_path() / "okay_test_display_settings";
        fs::remove_all(dir);
        fs::create_directories(dir);
        const std::string file = (dir / "game.okayprefs").string();
        CHECK(Prefs::Save(file));
        Prefs::Clear();
        DisplaySettings::ResetToDefaults();
        ResetRenderer();
        CHECK(Prefs::Load(file));
        int gen = DisplaySettings::Generation();
        DisplaySettings::Load();                                              // values back, generation unchanged
        CHECK(DisplaySettings::Generation() == gen);
        CHECK(DisplaySettings::Mode() == WindowMode::Fullscreen && DisplaySettings::Resolution() == DisplayResolution({2560, 1440}));
        CHECK(!DisplaySettings::VSync() && DisplaySettings::Quality() == 1 && DisplaySettings::QualityChosen());
        // Restore bumps the generation, so a host that watches it applies the saved values on its first frame.
        DisplaySettings::ResetToDefaults();
        gen = DisplaySettings::Generation();
        DisplaySettings::Restore();
        CHECK(DisplaySettings::Generation() == gen + 1 && DisplaySettings::Mode() == WindowMode::Fullscreen);
        ShadowMapResolution() = 512;
        DisplaySettings::ApplyQuality();                                      // the saved level is applied
        CHECK(ShadowMapResolution() == 2048);
        fs::remove_all(dir);

        // No saved values: Restore leaves everything, and the generation, alone.
        Prefs::Clear();
        DisplaySettings::ResetToDefaults();
        gen = DisplaySettings::Generation();
        DisplaySettings::Restore();
        CHECK(DisplaySettings::Generation() == gen && DisplaySettings::Mode() == WindowMode::Windowed && !DisplaySettings::QualityChosen());

        // Older files: only video.fullscreen (it drew a borderless full screen).
        Prefs::Clear();
        Prefs::SetInt("video.fullscreen", 1);
        Prefs::SetInt("video.quality", 0);
        DisplaySettings::ResetToDefaults();
        DisplaySettings::Load();
        CHECK(DisplaySettings::Mode() == WindowMode::Borderless && DisplaySettings::Quality() == 0 && DisplaySettings::QualityChosen());
        // Bad values are ignored or clamped, never trusted.
        Prefs::Clear();
        Prefs::SetString("video.windowmode", "sideways");
        Prefs::SetInt("video.fullscreen", 0);
        Prefs::SetInt("video.width", -5);
        Prefs::SetString("video.height", "tall");
        Prefs::SetInt("video.quality", 9);
        DisplaySettings::ResetToDefaults();
        DisplaySettings::Load();
        CHECK(DisplaySettings::Mode() == WindowMode::Windowed && !DisplaySettings::HasResolution() && DisplaySettings::Quality() == 3);
        Prefs::Clear();
        Prefs::SetString("video.windowmode", "Borderless");
        Prefs::SetInt("video.width", 100);
        Prefs::SetInt("video.height", 100000);
        DisplaySettings::ResetToDefaults();
        DisplaySettings::Load();
        CHECK(DisplaySettings::Mode() == WindowMode::Borderless);
        CHECK(DisplaySettings::Width() == DisplaySettings::kMinWidth && DisplaySettings::Height() == DisplaySettings::kMaxHeight);
        // Clearing the size also clears it from the prefs.
        DisplaySettings::ClearResolution();
        CHECK(!Prefs::Has("video.width") && !Prefs::Has("video.height"));
    }

    // ---- Monitors, refresh, fallback, the confirm clock, and the saved text ----
    {
        DisplayMode dropped = NearestDisplayMode({{100, 100, 60}, {1920, 1080, 60}, {1920, 1080, 60}, {800, 600, -1}, {1280, 720, 144}, {99999, 99999, 60}}, 1900, 1000, 50);
        const auto filtered = FilterDisplayModes({{100, 100, 60}, {1920, 1080, 60}, {1920, 1080, 60}, {800, 600, -1}, {1280, 720, 144}, {99999, 99999, 60}, {1280, 720, 60}});
        CHECK(filtered.size() == 3);
        CHECK(filtered[0] == DisplayMode({1280, 720, 60}) && filtered[1] == DisplayMode({1280, 720, 144}) && filtered[2] == DisplayMode({1920, 1080, 60}));
        const auto sizes = ResolutionsFromModes(filtered);
        CHECK(sizes.size() == 2 && sizes[0] == DisplayResolution({1280, 720}) && sizes[1] == DisplayResolution({1920, 1080}));
        const auto rates = RefreshRatesFor(filtered, 1280, 720);
        CHECK(rates.size() == 2 && rates[0] == 60 && rates[1] == 144);
        CHECK(NearestRefresh(rates, 100) == 60);                 // 40 away from 60, 44 away from 144
        CHECK(NearestRefresh(rates, 120) == 144);
        CHECK(NearestRefresh(rates, 102) == 60);                 // a tie keeps the lower rate (42 either way: 60 and 144 are not tied here)
        CHECK(NearestRefresh({}, 60) == 0);
        CHECK(dropped == DisplayMode({1920, 1080, 60}));
        CHECK(NearestDisplayMode(filtered, 1280, 720, 0).refreshHz == 0);   // no rate asked: leave it unset
        CHECK(!NearestDisplayMode({}, 100, 100, 60).Valid());
        CHECK(NearestDisplayMode({}, 1280, 720, 60) == DisplayMode({1280, 720, 60}));

        DisplayMonitor office;
        office.index = 0; office.name = "Office"; office.width = 1920; office.height = 1080;
        office.modes = filtered;
        DisplayMonitor room;
        room.index = 1; room.name = "Living room"; room.x = 1920; room.width = 2560; room.height = 1440;
        room.modes = {{1920, 1080, 60}, {2560, 1440, 60}, {2560, 1440, 120}};
        const std::vector<DisplayMonitor> mons = {office, room};

        bool replaced = true;
        CHECK(ChooseMonitorIndex(mons, "living room", 0, replaced) == 1 && !replaced);
        CHECK(ChooseMonitorIndex(mons, "Gone", 1, replaced) == 0 && replaced);
        replaced = true;
        CHECK(ChooseMonitorIndex(mons, "", 1, replaced) == 1 && !replaced);
        CHECK(ChooseMonitorIndex(mons, "", 9, replaced) == 0 && replaced);
        replaced = true;
        CHECK(ChooseMonitorIndex(mons, "", -1, replaced) == -1 && !replaced);
        CHECK(ChooseMonitorIndex({}, "Office", 0, replaced) == -1);

        DisplaySaved saved;
        saved.mode = "fullscreen"; saved.width = 2560; saved.height = 1440; saved.refreshHz = 120;
        saved.monitorName = "Living room"; saved.monitorIndex = 1;
        DisplayPick pick = ResolveDisplay(saved, mons);
        CHECK(!pick.monitorReplaced && !pick.modeReplaced && pick.monitorName == "Living room");
        CHECK(pick.mode == WindowMode::Fullscreen && pick.width == 2560 && pick.height == 1440 && pick.refreshHz == 120);
        saved.monitorName = "Old TV"; saved.refreshHz = 90; saved.width = 2000; saved.height = 1000;
        pick = ResolveDisplay(saved, mons);
        CHECK(pick.monitorReplaced && pick.monitorIndex == 0 && pick.modeReplaced);
        CHECK(pick.width == 1920 && pick.height == 1080 && pick.refreshHz == 60);
        saved.mode = "windowed"; saved.width = 1300; saved.height = 700; saved.refreshHz = 60; saved.monitorName = "Office";
        pick = ResolveDisplay(saved, mons);
        CHECK(!pick.modeReplaced && pick.mode == WindowMode::Windowed && pick.width == 1300 && pick.height == 700);
        saved = DisplaySaved{};
        saved.pending = true; saved.hasPrevious = true;
        saved.mode = "fullscreen"; saved.width = 2560; saved.height = 1440; saved.monitorName = "Living room";
        saved.prevMode = "windowed"; saved.prevWidth = 1280; saved.prevHeight = 720; saved.prevRefresh = 144;
        saved.prevMonitorName = "Office"; saved.prevMonitorIndex = 0;
        const DisplaySaved kept = ConfirmedOrPrevious(saved);
        CHECK(!kept.pending && kept.mode == "windowed" && kept.width == 1280 && kept.monitorName == "Office");
        pick = ResolveDisplay(saved, mons);
        CHECK(pick.mode == WindowMode::Windowed && pick.width == 1280 && pick.height == 720 && pick.refreshHz == 144);
        CHECK(pick.monitorName == "Office" && !pick.monitorReplaced);

        const std::string text = SerializeDisplay(saved);
        DisplaySaved back;
        CHECK(ParseDisplay(text, back));
        CHECK(back.pending && back.hasPrevious && back.mode == "fullscreen" && back.prevMode == "windowed");
        CHECK(back.width == 2560 && back.prevWidth == 1280 && back.prevRefresh == 144 && back.prevMonitorName == "Office");
        CHECK(ParseDisplay("note without a key\nunknown=1\n", back) == false);
        DisplayTrial trial;
        CHECK(!trial.Tick(1.f));
        trial.Start(10.f);
        trial.Start(1.f);                                         // the deadline stays
        CHECK(trial.active && trial.secondsLeft == 10.f);
        CHECK(!trial.Tick(9.5f) && trial.secondsLeft > 0.4f && trial.secondsLeft < 0.6f);
        CHECK(trial.Tick(1.f) && !trial.active);

        // The stored settings use the same rules, and a crashed confirm comes back as the previous choice.
        Prefs::Clear();
        DisplaySettings::ResetToDefaults();
        DisplaySettings::SetMonitors(mons);
        CHECK(DisplaySettings::Monitors().size() == 2);
        CHECK(DisplaySettings::Resolutions().size() == 2);        // Office, the first monitor, until one is chosen
        DisplaySettings::SetMonitorName("living room");
        CHECK(DisplaySettings::MonitorIndex() == 1 && DisplaySettings::MonitorName() == "Living room");
        CHECK(!DisplaySettings::SetMonitorName("nowhere"));
        CHECK(DisplaySettings::RefreshRatesForResolution(2560, 1440).size() == 2);
        DisplaySettings::SetMode(WindowMode::Windowed);
        DisplaySettings::SetResolution(1280, 720);
        DisplaySettings::SetRefreshHz(60);
        DisplaySettings::BeginTrial(10.f);
        DisplaySettings::SetMode(WindowMode::Fullscreen);
        DisplaySettings::SetResolution(1920, 1080);
        DisplaySettings::SetRefreshHz(144);
        CHECK(DisplaySettings::TrialActive() && Prefs::GetInt("video.pending", 0) == 1);
        CHECK(Prefs::GetString("video.prev.windowmode") == "windowed" && Prefs::GetInt("video.prev.width") == 1280);
        DisplaySettings::TickTrial(3.f);
        CHECK(DisplaySettings::TrialSecondsLeft() > 6.f && DisplaySettings::TrialSecondsLeft() < 8.f);
        DisplaySettings::KeepTrial();
        CHECK(!DisplaySettings::TrialActive() && Prefs::GetInt("video.pending", 0) == 0);
        CHECK(DisplaySettings::Mode() == WindowMode::Fullscreen && DisplaySettings::RefreshHz() == 144);

        DisplaySettings::BeginTrial(10.f);
        DisplaySettings::SetMode(WindowMode::Borderless);
        CHECK(Prefs::GetInt("video.pending", 0) == 1);
        DisplaySettings::ResetToDefaults();                       // memory only; the prefs still hold the unfinished confirm
        DisplaySettings::Restore();
        CHECK(DisplaySettings::Mode() == WindowMode::Fullscreen); // the accepted choice, not the unconfirmed borderless one
        CHECK(Prefs::GetInt("video.pending", 0) == 0);
        DisplaySettings::SetMonitors(mons);
        DisplaySettings::ResolveSaved();
        CHECK(DisplaySettings::MonitorName() == "Living room" || DisplaySettings::MonitorIndex() == 1);

        // A saved monitor that is gone falls back to the first one, and a missing size to the nearest.
        Prefs::Clear();
        DisplaySettings::ResetToDefaults();
        Prefs::SetString("video.windowmode", "fullscreen");
        Prefs::SetString("video.monitor", "Unplugged");
        Prefs::SetInt("video.monitorindex", 1);
        Prefs::SetInt("video.width", 8000);
        Prefs::SetInt("video.height", 1000);
        Prefs::SetInt("video.refresh", 50);
        DisplaySettings::Restore();
        DisplaySettings::SetMonitors(mons);
        DisplaySettings::ResolveSaved();
        CHECK(DisplaySettings::MonitorIndex() == 0 && DisplaySettings::MonitorName() == "Office");
        CHECK(DisplaySettings::Width() == 1920 && DisplaySettings::Height() == 1080);
        CHECK(DisplaySettings::RefreshHz() == 60);
        CHECK(DisplaySettings::Mode() == WindowMode::Fullscreen);
        const DisplayApply apply = DisplaySettings::CurrentApply();
        CHECK(apply.hasMonitor && apply.monitorIndex == 0 && apply.hasSize && apply.width == 1920 && apply.mode == WindowMode::Fullscreen);
    }

    // ---- Scripts, visual-script nodes and action-list steps read and set the same choice ----
    {
        Prefs::Clear();
        DisplaySettings::ResetToDefaults();
        DisplayMonitor office;
        office.index = 0; office.name = "Office"; office.width = 1920; office.height = 1080;
        office.modes = {{1280, 720, 60}, {1920, 1080, 60}, {1920, 1080, 144}};
        DisplayMonitor room;
        room.index = 1; room.name = "Living room"; room.width = 2560; room.height = 1440;
        room.modes = {{2560, 1440, 60}, {2560, 1440, 120}};
        DisplaySettings::SetMonitors({office, room});

        Scene scene("Script");
        scene.physicsEnabled = false;
        GameObject* host = scene.CreateGameObject("Host");
        std::string err;
        CHECK(host->AddComponent<ScriptComponent>("okayscript")->LoadSource(
            "function on_start() {\n"
            "  begin_display_confirm();\n"
            "  set_display_mode(\"full screen\");\n"
            "  set_monitor(\"living room\");\n"
            "  set_display_resolution(2560, 1440);\n"
            "  set_refresh_rate(120);\n"
            "  mode = get_display_mode();\n"
            "  mon = get_monitor();\n"
            "  w = get_display_width();\n"
            "  hz = get_refresh_rate();\n"
            "  left = get_display_confirm_seconds();\n"
            "}\n", &err));
        scene.Start();
        scene.Update(0.016f);
        auto* vm = host->GetComponent<ScriptComponent>()->VM();
        CHECK(vm && vm->GetGlobal("mode").AsString() == "fullscreen");
        CHECK(vm->GetGlobal("mon").AsString() == "Living room");
        CHECK(vm->GetGlobal("w").AsFloat() == 2560.f && vm->GetGlobal("hz").AsFloat() == 120.f);
        CHECK(vm->GetGlobal("left").AsFloat() > 9.f);
        CHECK(DisplaySettings::TrialActive());
        DisplaySettings::TickTrial(10.f);
        CHECK(!DisplaySettings::TrialActive() && DisplaySettings::Mode() == WindowMode::Windowed);

        CHECK(vs::IsBuiltinNode("Fn.set_display_mode") && vs::IsBuiltinNode("Fn.get_monitor") &&
              vs::IsBuiltinNode("Fn.set_display_resolution") && vs::IsBuiltinNode("Fn.keep_display_settings") &&
              vs::IsBuiltinNode("Fn.revert_display_settings") && vs::IsBuiltinNode("Fn.begin_display_confirm") &&
              vs::IsBuiltinNode("Fn.get_refresh_rate") && vs::IsBuiltinNode("Fn.get_display_confirm_seconds"));
        Scene graph("Graph");
        graph.physicsEnabled = false;
        auto* vc = graph.CreateGameObject("Graph")->AddComponent<VisualScriptComponent>();
        CHECK(vc->LoadFromText("node 1 OnStart\nentry OnStart 1\nnode 2 Fn.set_display_mode\n"
                               "default 2 0 \"borderless\"\nexec 1 0 2\n", &err));
        graph.Start();
        graph.Update(0.016f);
        CHECK(DisplaySettings::Mode() == WindowMode::Borderless);

        Scene actions("Actions");
        actions.physicsEnabled = false;
        auto* al = actions.CreateGameObject("A")->AddComponent<ActionList>();
        al->trigger = ActionList::Trigger::OnStart;
        al->instructions = {{"set_display_mode", {"fullscreen"}}, {"set_refresh_rate", {"60"}}, {"get_display_mode", {"shown"}}};
        actions.Start();
        actions.Update(0.016f);
        ActionList::UseScene(&actions);
        CHECK(DisplaySettings::Mode() == WindowMode::Fullscreen && DisplaySettings::RefreshHz() == 60);
        CHECK(ActionList::StrVars()["shown"] == "fullscreen");
    }

    {   // Round H3: the automatic pick saved as the starting level, marked as Auto (docs/engine/hardware_detection.md).
        Prefs::Clear();
        DisplaySettings::ResetToDefaults();
        ResetRenderer();
        CHECK(!DisplaySettings::QualityChosen() && !DisplaySettings::QualityAuto() && DisplaySettings::PlayerQuality() == -1);
        const int g0 = DisplaySettings::Generation();
        DisplaySettings::SetQualityAuto(0);                  // first run on a weak PC
        CHECK(DisplaySettings::Quality() == 0 && DisplaySettings::QualityChosen() && DisplaySettings::QualityAuto());
        CHECK(DisplaySettings::PlayerQuality() == -1);       // not the player's choice
        CHECK(DisplaySettings::Generation() != g0 && !ShadowsEnabled());   // applied: Low has no shadows
        CHECK(Prefs::GetInt("video.quality", -1) == 0 && Prefs::GetInt("video.quality.auto", 0) == 1);
        const int g1 = DisplaySettings::Generation();
        DisplaySettings::SetQualityAuto(0);                  // the same pick again: nothing to do
        CHECK(DisplaySettings::Generation() == g1);
        // The next start: the mark is read back.
        DisplaySettings::ResetToDefaults();
        DisplaySettings::Restore();
        CHECK(DisplaySettings::Quality() == 0 && DisplaySettings::QualityAuto() && DisplaySettings::QualityChosen());
        // The player picks a level: their choice from now on, the mark is gone.
        DisplaySettings::SetQuality(0);                      // even the same level counts as a choice
        CHECK(!DisplaySettings::QualityAuto() && DisplaySettings::PlayerQuality() == 0 && !Prefs::Has("video.quality.auto"));
        DisplaySettings::SetQuality(2);
        CHECK(DisplaySettings::PlayerQuality() == 2 && Prefs::GetInt("video.quality", -1) == 2 && !Prefs::Has("video.quality.auto"));
        DisplaySettings::ResetToDefaults();
        DisplaySettings::Restore();
        CHECK(DisplaySettings::Quality() == 2 && !DisplaySettings::QualityAuto() && DisplaySettings::PlayerQuality() == 2);
        // Back to Auto (the Settings screen's "Auto" row): the detected level, applied and saved with the mark.
        DisplaySettings::SetDetectedQuality(1);
        CHECK(DisplaySettings::AutoQualityLabel() == "Auto (Medium)");
        DisplaySettings::UseAutoQuality();
        CHECK(DisplaySettings::Quality() == 1 && DisplaySettings::QualityAuto() && DisplaySettings::PlayerQuality() == -1);
        CHECK(Prefs::GetInt("video.quality", -1) == 1 && Prefs::GetInt("video.quality.auto", 0) == 1);
        // A settings file from before H3: a saved level with no mark is the player's choice.
        Prefs::Clear();
        Prefs::SetInt("video.quality", 1);
        DisplaySettings::ResetToDefaults();
        DisplaySettings::Restore();
        CHECK(DisplaySettings::QualityChosen() && !DisplaySettings::QualityAuto() && DisplaySettings::PlayerQuality() == 1);
        DisplaySettings::Save();
        CHECK(!Prefs::Has("video.quality.auto") && Prefs::GetInt("video.quality", -1) == 1);   // and it stays that way
        // A run-only level on top of a saved Auto level: Save keeps the Auto level and its mark; back to Auto ends it.
        Prefs::Clear();
        DisplaySettings::ResetToDefaults();
        DisplaySettings::SetQualityAuto(2);
        DisplaySettings::SetQualityForThisRun(0);
        CHECK(DisplaySettings::Quality() == 0 && DisplaySettings::QualityAuto() && DisplaySettings::PlayerQuality() == -1);
        DisplaySettings::Save();
        CHECK(Prefs::GetInt("video.quality", -1) == 2 && Prefs::GetInt("video.quality.auto", 0) == 1);
        DisplaySettings::SetQualityAuto(1);                  // a new pick while the run-only level stays: only the saved level moves
        CHECK(DisplaySettings::Quality() == 0 && DisplaySettings::QualityForThisRun() && Prefs::GetInt("video.quality", -1) == 1);
        DisplaySettings::SetDetectedQuality(2);
        DisplaySettings::UseAutoQuality();
        CHECK(!DisplaySettings::QualityForThisRun() && DisplaySettings::Quality() == 2 && DisplaySettings::QualityAuto() && ShadowsEnabled());
        // The game's switch: off by default here (hwstartup::Begin turns it on for the player).
        DisplaySettings::ResetToDefaults();
        CHECK(!DisplaySettings::AutoQualityEnabled());
        DisplaySettings::SetAutoQualityEnabled(true);
        CHECK(DisplaySettings::AutoQualityEnabled());
        DisplaySettings::ResetToDefaults();
        CHECK(!DisplaySettings::AutoQualityEnabled() && !DisplaySettings::QualityAuto());
        Prefs::Clear();
    }

    DisplaySettings::ResetToDefaults();
    ResetRenderer();
    Prefs::Clear();
    TEST_MAIN_RESULT();
}
