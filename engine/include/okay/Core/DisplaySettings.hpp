#pragma once
#include "okay/Core/DisplayModes.hpp"
#include <string>
#include <vector>

namespace okay {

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
    static constexpr int kQualityLevels = 3;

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
    static int  Quality();          ///< 0 low, 1 medium, 2 high
    static void SetQuality(int q);  ///< clamped to 0..2; applies the preset and bumps Generation()
    static bool QualityChosen();    ///< true once a level was chosen (the player, a saved setting, or the auto pick)
    static const QualityPreset& Preset(int quality);   ///< the table row for a level (clamped)
    static const char* QualityName(int quality);       ///< "Low", "Medium", "High"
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
