#pragma once
#include "okay/Core/DisplayModes.hpp"
#include <string>
#include <vector>

namespace okay {

/// OkayRenderer's feature switches, part of the quality level (docs/engine/display_settings.md, "Renderer features").
/// The keys (saved as `video.r.<key>`) stay the same from release to release; a new switch is added at the end.
enum class RendererSwitch : int {
    AntiAliasing = 0,     ///< 0 off, 1 edge smoothing (quick), 2 multisample (MSAA x4), 3 temporal (TAA)
    Reflections,          ///< screen-space reflections (SSR): 0 / 1
    VolumetricFog,        ///< light in the fog (froxels, compute): 0 / 1
    AmbientOcclusion,     ///< 0 off, 1 simple (depth-only SSAO), 2 detailed (horizons with normals, GTAO)
    ManyLights,           ///< clustered lighting (compute): 0 the first 16 lights by importance / 1 up to 1,024
    GpuCulling,           ///< shadow casters culled on the GPU (compute + indirect draws): 0 / 1
    ShadowQuality,        ///< 0 off, 1 low, 2 medium, 3 high, 4 ultra (size, reach and cascades of the sun's shadow)
    TextureMemory,        ///< texture streaming budget: 0 256 MB, 1 512 MB, 2 1 GB, 3 2 GB
    RayTracing,           ///< ray-traced sun and lamp shadows on the GPU (compute; OKAY_RAYTRACING)
    RayTracedOcclusion,   ///< ray-traced ambient occlusion, with RayTracing (SceneRenderer::RayTracedOcclusion > 0)
    RayTracedGi,          ///< ray-traced global illumination (DDGI probes), with RayTracing (OKAY_RAYTRACED_GI)
    Atmosphere,           ///< the physically based sky from precomputed tables (LUTs) and aerial perspective (OKAY_ATMOSPHERE)
    Clouds,               ///< volumetric clouds (OKAY_CLOUDS)
    RayTracedReflections, ///< ray-traced mirror reflections of smooth surfaces, with RayTracing
    RayTracedDenoise,     ///< the temporal denoiser of the traced shadows, occlusion and reflections (RayTracedHistory)
    Decals,               ///< projected decals (SceneRenderer::DecalBudget; with the light clusters up to 256)
    CloudShadows,         ///< the volumetric clouds' shadows on the ground and in the fog, with Clouds
    // The camera effects (SceneRenderer::ScreenSettings::camera): each allows what the scene's post settings ask for.
    AutoExposure,         ///< brightness measured from the picture, with eye adaptation (compute; OKAY_AUTO_EXPOSURE)
    Bloom,                ///< physically based bloom (halvings and tents); 0: the older glow (OKAY_PHYSICAL_BLOOM)
    ColourGrading,        ///< colour grading through the scene's 3D look-up table (OKAY_LUT)
    DepthOfField,         ///< depth of field from the lens with round bokeh; 0: the older blur by focus range (OKAY_BOKEH)
    MotionBlur,           ///< blur of moving objects from the motion picture (OKAY_MOTION_BLUR)
    FilmGrain,            ///< film grain where the scene sets it (OKAY_FILM_GRAIN)
    // The render scale (SceneRenderer::ScreenSettings::upscale), with temporal anti-aliasing only.
    RenderScale,          ///< 0 100 %, 1 85 %, 2 67 %, 3 50 % of the width and height drawn (OKAY_RENDER_SCALE)
    Sharpening,           ///< the adaptive sharpening after the upscale, below full scale (OKAY_SHARPEN)
    DynamicResolution,    ///< 0 off, 1 keep 30, 2 keep 60, 3 keep 120 frames a second (OKAY_DYNAMIC_RESOLUTION)
    // Shadows (SceneRenderer::ScreenSettings): softness by distance, small contact shadows, still shadows kept.
    SoftShadows,          ///< soft shadows whose edge widens with the gap to the caster (blocker search; OKAY_SOFT_SHADOWS)
    ContactShadows,       ///< screen-space contact shadows from the sun, with detailed corner shading (OKAY_CONTACT_SHADOWS)
    ShadowCache,          ///< shadow cascades and lamp faces drawn again only when something in them moved (OKAY_SHADOW_CACHE)
    // The water (SceneRenderer::ScreenSettings::water; Render/OkayRenderer/Water.hpp).
    OceanWaves,           ///< 0 Gerstner waves summed per pixel, 1 the FFT ocean in compute (OKAY_OCEAN_FFT)
    WaterRefraction,      ///< what is under the water bent by its surface (else straight through) (OKAY_WATER_REFRACTION)
    WaterReflections,     ///< screen-space reflections on the water (else the sky or a probe) (OKAY_WATER_SSR)
    WaterFoam,            ///< foam on wave crests and along the shore (OKAY_WATER_FOAM)
    Caustics,             ///< light patterns on the bottom under the waves (OKAY_CAUSTICS)
    Underwater,           ///< the view from under the surface: absorption and the water's colour (OKAY_UNDERWATER)
    // Round 9: a camera effect added at the end (the keys and their order stay).
    LensFlare,            ///< lens flare: ghosts and a halo of the brightest light, the sun's star (OKAY_LENS_FLARE)
    // Round 10: the particles (ParticleSystem::lighting / softness choose per system; these allow it).
    ParticleLighting,     ///< particles take the scene's light and the sun's shadow (OKAY_PARTICLE_LIGHTING)
    SoftParticles,        ///< particles fade where they meet a surface instead of a hard line (OKAY_SOFT_PARTICLES)
    // Round 11: shadows from see-through objects, and depth in flat surfaces (MeshRenderer::heightMap).
    SeeThroughShadows,    ///< see-through and glass objects cast partial, tinted shadows (OKAY_SEETHROUGH_SHADOWS)
    Relief,               ///< surfaces with a height picture show real depth (parallax occlusion mapping) (OKAY_RELIEF)
    // Round 12: particles cast shadows (ParticleSystem::castShadows chooses per system; this allows it).
    ParticleShadows,      ///< smoke and dust cast soft, partial shadows (OKAY_PARTICLE_SHADOWS)
    // Round 13: a terrain's painted layers blended per pixel (Terrain::layers).
    TerrainLayers,        ///< painted ground layers sharp up close, with height blending (OKAY_TERRAIN_LAYERS)
    SubsurfaceBlur,       ///< light spreads under skin, wax and leaves, blurred across the screen (OKAY_SUBSURFACE_BLUR)
    ScreenGi,             ///< light bounced off nearby surfaces, found on the screen (OKAY_SCREEN_GI)
    BlendedTransparency,  ///< see-through surfaces mixed in any order (weighted blended; OKAY_BLENDED_TRANSPARENCY)
    // Round 14: a terrain's painted layers on cliffs read along the world's axes (triplanar; lit.okayshader matLayers.w).
    TerrainCliffs,        ///< painted ground layers on cliffs keep their size instead of stretching (OKAY_TERRAIN_CLIFFS)
    // Level of detail (visibility::LodBias, read by every renderer's LOD Group choice).
    ObjectDetail,         ///< how far objects keep their detailed meshes: 0 low (half), 1 medium, 2 high, 3 ultra (twice)
    LodCrossFade,         ///< a change of LOD level fades over a few frames with a dither (visibility::LodFadeFrames)
    MeshMemory,           ///< mesh streaming budget: 0 256 MB, 1 512 MB, 2 1 GB, 3 2 GB (SceneRenderer::MeshBudgetBytes)
    Count
};
constexpr int kRendererSwitches = (int)RendererSwitch::Count;

/// One switch's fixed facts: its saved key, how many values it has, the label people see (rule 19f: what it does, in
/// plain words), the accurate name for the tooltip, the names of its values, and the environment variable that overrides
/// it for tests and comparisons (nullptr: none). Which ones the device can run, the renderer reports (SetRendererSupport).
struct RendererSwitchInfo {
    const char* key;
    int values;                   ///< 2 = off / on; more = the choices in `choices`
    const char* label;
    const char* tooltip;
    const char* const* choices;   ///< `values` names; nullptr for off / on
    const char* env;
};

/// Where a switch stands in a settings list: its group (DisplaySettings::SwitchGroupName) and the switch it works
/// with, if any (`parent`, RendererSwitch::Count: none): greyed out while the parent is off (`parentNeeds` < 0) or not
/// at the value `parentNeeds`. DisplaySettings::SwitchRow lists every switch once, in the order the lists show them:
/// the editor's Graphics features window and the game's Settings screen both draw from it, so a new switch cannot be
/// in one and missing from the other.
struct RendererSwitchRow {
    RendererSwitch s;
    int group;
    RendererSwitch parent;
    int parentNeeds;
};
constexpr int kRendererSwitchGroups = 11;

/// What a quality level sets in the renderer's shared switches (declared in
/// Render/SoftwareRenderer.hpp, read by the software path and by the OpenGL and Direct3D
/// backends).
struct QualityPreset {
    const char* name;
    bool  shadows;
    bool  perPixelLighting;
    bool  bloom;
    bool  ssao;
    bool  fxaa;
    int   shadowResolution;   ///< texels per cascade (ShadowMapResolution())
    float shadowDistance;     ///< world units the cascades reach (ShadowDistance())
    int   shadowCascades;     ///< ShadowCascades()
    float shadowSoftness;     ///< ShadowSoftness(), in texels
    int   features[kRendererSwitches];   ///< OkayRenderer's switches at this level (RendererSwitch order)
};

/// The values the Settings screen drives: window mode, resolution, vsync and the
/// Low/Medium/High quality preset. All of it is plain data (no window is needed), kept in
/// Prefs under `video.*` next to the audio mixer settings, and applied by the host when
/// Generation() moves. Use from the main thread.
///
/// Rules a host can rely on:
///  * a resolution is clamped into [kMinWidth x kMinHeight, kMaxWidth x kMaxHeight];
///  * `Resolutions()` lists what a settings screen offers (the display's modes when the host
///    gives them, else a standard list), sorted small to large, with no repeats;
///  * `EffectiveResolution()` is the size to apply for the current mode;
///  * the quality preset is applied only once a level was chosen (SetQuality, a saved `video.quality`, or
///    the automatic first-run pick, SetQualityAuto), so a game's own render settings (Build Settings) stay in
///    force until then.
struct DisplaySettings {
    static constexpr int kMinWidth = kDisplayMinWidth, kMinHeight = kDisplayMinHeight;
    static constexpr int kMaxWidth = kDisplayMaxWidth, kMaxHeight = kDisplayMaxHeight;
    static constexpr int kQualityLevels = 4;   ///< Low, Medium, High, Ultra

    // ---- Window mode ----
    static WindowMode Mode();
    /// True in Borderless and Fullscreen (what the older Fullscreen setting meant).
    static bool Fullscreen();
    static void SetMode(WindowMode mode);
    /// On = Borderless (or the mode already in use when it is not windowed); off = Windowed.
    static void SetFullscreen(bool on);
    static std::vector<WindowMode> Modes();                       ///< Windowed, Borderless, Fullscreen
    static const char* ModeName(WindowMode mode);                 ///< "windowed", "borderless", "fullscreen"
    /// Read a mode's name (any case; "window", "fullscreen_desktop" and "0/1/2" are accepted too).
    static bool ParseMode(const std::string& text, WindowMode& out);

    // ---- Resolution ----
    /// False until a resolution was set or loaded: the host keeps its own default size.
    static bool HasResolution();
    static int  Width();                                          ///< 0 while none is set
    static int  Height();
    static DisplayResolution Resolution();
    /// Set the size (clamped into the allowed range; any size in range is kept, a window may be
    /// any size). Bumps Generation().
    static void SetResolution(int width, int height);
    /// Choose from `Resolutions()` by index (out of range = clamped to the ends).
    static void SetResolutionIndex(int index);
    /// Forget the chosen size: the host's default applies again.
    static void ClearResolution();
    /// What a settings screen offers. Set by SetSupportedResolutions, else a standard list
    /// (800x600 ... 3840x2160) cut at SetDesktopResolution() when the host gave it.
    static const std::vector<DisplayResolution>& Resolutions();
    /// The display's own mode list. Entries outside the allowed range and repeats are dropped,
    /// the rest sorted small to large. An empty list goes back to the standard one.
    static void SetSupportedResolutions(const std::vector<DisplayResolution>& modes);
    /// The desktop's current size: the standard list stops there (and includes it), and
    /// Borderless uses it. 0 x 0 = unknown.
    static void SetDesktopResolution(int width, int height);
    static DisplayResolution DesktopResolution();
    /// `width` x `height` forced into the allowed range.
    static DisplayResolution ClampResolution(int width, int height);
    /// The entry of `Resolutions()` closest to the size (same size wins; else the smallest
    /// distance in width and height, the smaller size on a tie). Invalid when the list is empty.
    static DisplayResolution NearestResolution(int width, int height);
    /// Position of the current resolution in `Resolutions()`, or -1 when none is set or it is not listed.
    static int ResolutionIndex();
    /// The size to apply for the current mode: Windowed = the chosen size (clamped); Fullscreen =
    /// the listed size nearest to it; Borderless = the desktop's size when known, else the chosen
    /// size. Invalid (0 x 0) when nothing is chosen and the desktop is unknown: keep the host's size.
    static DisplayResolution EffectiveResolution();

    // ---- Monitors and refresh ----
    /// The list a host supplied (the player's SDL helper). Empty until then.
    static const std::vector<DisplayMonitor>& Monitors();
    /// Replace the list. Each monitor's modes are filtered and sorted. Does not change the
    /// chosen mode and does not bump Generation(); call ResolveSaved() to match a save.
    static void SetMonitors(const std::vector<DisplayMonitor>& monitors);
    /// -1 when no monitor was chosen. Otherwise an index into Monitors().
    static int MonitorIndex();
    static const std::string& MonitorName();
    static void SetMonitorIndex(int index);
    /// Choose by name (any case, surrounding spaces ignored). False when no monitor has that name.
    static bool SetMonitorName(const std::string& name);
    /// Modes of one monitor, or an empty list. `index` is into Monitors().
    static const std::vector<DisplayMode>& MonitorModes(int index);
    /// 0 when no rate was chosen.
    static int RefreshHz();
    static void SetRefreshHz(int hz);
    /// Rates for the chosen size on the chosen monitor (the first monitor when none is chosen).
    static std::vector<int> RefreshRates();
    static std::vector<int> RefreshRatesForResolution(int width, int height);
    /// After the monitors are known: if the saved monitor or mode is gone, pick a connected
    /// one (see ResolveDisplay). An unconfirmed "keep these settings?" from last time is
    /// discarded. Bumps Generation() when the applied choice changes.
    static void ResolveSaved();
    /// The size, monitor and mode a host should put on the window right now.
    static DisplayApply CurrentApply();

    // ---- "Keep these settings?" ----
    static bool TrialActive();
    static float TrialSecondsLeft();
    /// Remember the current choice as the one to restore, and start the clock (10 seconds
    /// when `seconds` is not positive). A clock that is already running is left as it is.
    static void BeginTrial(float seconds = 10.f);
    static void KeepTrial();
    static void RevertTrial();
    /// Count down. When the time runs out the previous choice is restored and Generation() bumps.
    static void TickTrial(float dt);

    // ---- VSync ----
    static bool VSync();
    static void SetVSync(bool on);
    /// VSync for this run only (the r.vsync cvar, `--cvar r.vsync=0`): applied (Generation bumps) but not saved; Save keeps
    /// writing the player's own choice until SetVSync or Load.
    static void SetVSyncForThisRun(bool on);

    // ---- Quality ----
    static int  Quality();          ///< 0 low, 1 medium, 2 high, 3 ultra
    static void SetQuality(int q);  ///< clamped to 0..3; applies the preset (and its renderer switches) and bumps Generation()
    static bool QualityChosen();    ///< true once a level was chosen (the player, a saved setting, or the auto pick)
    static const QualityPreset& Preset(int quality);   ///< the table row for a level (clamped)
    static const char* QualityName(int quality);       ///< "Low", "Medium", "High", "Ultra"
    /// Set the renderer's shadow, lighting and post switches from level `quality`, chosen or not.
    static void ApplyPreset(int quality);
    /// Apply the player's chosen quality: a host calls this when Generation() moves. Does
    /// nothing until a level was chosen, so Build Settings values are not overwritten.
    static void ApplyQuality();
    /// A level for this run only (OKAY_QUALITY, docs/engine/hardware_detection.md): applied at once (Generation bumps),
    /// ApplyQuality keeps applying it, but Save keeps writing the player's own saved level (or none). SetQuality or
    /// Load ends it.
    static void SetQualityForThisRun(int q);
    static bool QualityForThisRun();
    /// The automatic pick for this PC (okay::hw::PickProfile; 0..2, -1 = none). Shown only: the Settings screen
    /// labels that level "(recommended)"; nothing is applied by setting it.
    static void SetDetectedQuality(int q);
    static int  DetectedQuality();
    /// "High", or "High (recommended)" for the detected level. What the Settings screen's Quality list shows.
    static std::string QualityOptionLabel(int quality);

    // ---- The automatic pick on a game's first run (round H3, docs/engine/hardware_detection.md) ----
    // Saved as video.quality plus video.quality.auto=1. A saved level without the mark (every file written before H3)
    // is the player's own choice. hwstartup::Begin does the deciding; these are the storage and the Settings screen's
    // "Auto (High)" row.
    /// Set `q` as the automatic pick: applied (preset, Generation bumps) and saved, marked as auto. While a run-only
    /// level is in force only the saved level changes. SetQuality (the player's choice) clears the mark.
    static void SetQualityAuto(int q);
    /// True when the saved level is the automatic pick (not the player's choice).
    static bool QualityAuto();
    /// The level the player chose and saved; -1 when there is none, or the saved level is the automatic pick.
    static int  PlayerQuality();
    /// "Auto" in Settings: back to the automatic pick (DetectedQuality(), else the level in force). Ends a run-only
    /// level, applies and saves like SetQuality, marked as auto.
    static void UseAutoQuality();
    /// Whether the game allows the automatic pick (Build Settings > Graphics > "Pick quality for this PC on first
    /// run", on by default). Off until hwstartup::Begin turns it on; the Settings screen offers "Auto" only when on.
    static void SetAutoQualityEnabled(bool on);
    static bool AutoQualityEnabled();
    /// "Auto (High)": the Settings screen's Auto row (DetectedQuality(), else the level in force).
    static std::string AutoQualityLabel();

    // ---- OkayRenderer's feature switches (Renderer features) ----
    // Each switch's value comes from the quality level, unless the player chose it on its own (then the level shows as
    // "custom" and the choice is saved under video.r.<key>). Choosing a level again clears the own choices. The
    // renderer reads EffectiveRendererSwitch: the value, overridden by the switch's environment variable when it is set
    // (tests, comparisons), and 0 where the device cannot run the feature. SetRendererSupport is the renderer's report of
    // what the device can run.
    static const RendererSwitchInfo& SwitchInfo(RendererSwitch s);
    /// The settings lists' rows: row `i` of kRendererSwitches (every switch exactly once, grouped), and a group's
    /// heading ("Light and shadow"; group in 0 .. kRendererSwitchGroups - 1).
    static const RendererSwitchRow& SwitchRow(int i);
    static const char* SwitchGroupName(int group);
    /// False, with the reason in `why`, while the switch `row` works with is off or not at the value it needs.
    static bool SwitchRowUsable(const RendererSwitchRow& row, std::string* why = nullptr);
    static int  RendererSwitchValue(RendererSwitch s);
    /// Set a switch (clamped to its values). False, with the reason in `why`, when the device cannot run a value other
    /// than off; nothing changes then. Saves the choice and bumps Generation() when it changes.
    static bool SetRendererSwitch(RendererSwitch s, int value, std::string* why = nullptr);
    /// True when the player chose this switch on its own (not from the level).
    static bool RendererSwitchChosen(RendererSwitch s);
    /// True when any own choice differs from the level's value: the level shows as "High (custom)".
    static bool QualityCustom();
    /// "High", or "High (custom)" when QualityCustom().
    static std::string QualityLabel();
    /// Forget the own choices: every switch back to the level's value (bumps Generation() when one changes).
    static void ClearRendererChoices();
    /// The renderer reports what the device can run (OkayRenderer at start: compute, indirect draws, the ray-tracing
    /// programs). `reason` is shown in the tooltip of a greyed-out switch.
    static void SetRendererSupport(RendererSwitch s, bool supported, const std::string& reason = std::string());
    static bool RendererSupported(RendererSwitch s, std::string* reason = nullptr);
    /// The value the renderer uses: the environment override (EnvOverride), else the value; 0 when not supported.
    static int  EffectiveRendererSwitch(RendererSwitch s);
    /// The value `envValue` (the text of the switch's environment variable) asks for, or -1 when it says nothing
    /// (null, empty or not understood). Exposed so tests check the parsing without changing the environment.
    static int  EnvOverride(RendererSwitch s, const char* envValue);
    /// The game Settings screen's combined rows. Ray tracing: 0 Off (ray-traced shadows off), 1 Shadows (the shadows,
    /// the corner shading and the denoiser; no reflections or bounced light), 2 Full (every ray-traced part); reading
    /// gives 2 when every part is on, 1 when the shadows are, else 0. Realistic sky: the atmosphere, the volumetric clouds
    /// and their shadows together (reads the atmosphere). Each sets the switches as own choices; false (nothing changed)
    /// when the device cannot run them.
    static int  RayTracingLevel();
    static bool SetRayTracingLevel(int level, std::string* why = nullptr);
    static bool RealisticSky();
    static bool SetRealisticSky(bool on, std::string* why = nullptr);
    /// The shadow switches (ShadowsEnabled, ShadowMapResolution, ShadowDistance, ShadowCascades, ShadowSoftness) for
    /// ShadowQuality level `level` (0 off .. 4 ultra).
    static void ApplyShadowQuality(int level);
    /// Texture streaming budget in bytes for TextureMemory level `level`.
    static float TextureBudgetBytes(int level);
    /// Mesh streaming budget in bytes for MeshMemory level `level` (the same four sizes).
    static float MeshBudgetBytes(int level) { return TextureBudgetBytes(level); }
    /// visibility::LodBias() for ObjectDetail value `value` (0.5, 0.75, 1, 2): how many times farther than its own
    /// thresholds an LOD Group keeps each level.
    static float LodBiasOf(int value);
    /// The share of the width and height drawn for RenderScale value `value` (1, 0.85, 0.67, 0.5).
    static float RenderScaleOf(int value);
    /// The frame time in milliseconds DynamicResolution value `value` aims for (0 when off: 33.3, 16.7, 8.3).
    static float DynamicResolutionTargetMs(int value);

    // ---- Persistence ----
    static int  Generation();       ///< bumps on every Set*, not on Load
    static void Load();             ///< prefs -> the values, generation unchanged; bad values are ignored or clamped
    static void Save();             ///< values -> prefs (the host still writes the file)
    /// Load the saved values and bump Generation() when there are any, so a host that watches
    /// it applies them on its first frame. Call once after Prefs::Load at start-up.
    static void Restore();
    /// A short summary: "1920 x 1080, borderless, vsync on, quality High".
    static std::string Summary();
    /// Back to the defaults (windowed, vsync on, quality High not chosen, no resolution, the
    /// standard resolution list); bumps Generation(). For tools and tests.
    static void ResetToDefaults();
};

} // namespace okay
