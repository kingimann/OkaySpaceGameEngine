#pragma once
// The Build Settings window's logic, with no ImGui and no editor globals, so the tests run it as it is
// (docs/editor/build_settings_upgrade.md). Written from our own design.
//
//   pages        the plain-word pages in the left list, and which are shown for which platform
//   registry     every setting: its page, its plain label, search words, "changed from default?" and "reset"
//   search       the box above the page list: which settings (and so which pages) match some words
//   presets      Debug / Release (what a test build and a shipping build usually want) and Low..Ultra graphics
//   summary      "what will happen" in plain sentences
//   validation   problems with a Fix action where one exists
//   history      the list of finished builds (time, size, version), stored in <project>/.okay/build_history.txt
//   commands     pre-build / post-build commands: {name} style words filled in, run only when allowed
//   gitignore    the lines a project keeps out of version control, merged into an existing .gitignore
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>
#if !defined(_WIN32)
#include <sys/wait.h>
#endif
#include "okay/Core/BuildConfigExtra.hpp"
#include "ProjectState.hpp"
#include "AndroidBuildModel.hpp"   // Build Settings > Android (platform/android)

namespace oked::bsm {

// ---- pages -------------------------------------------------------------------------------------------------
// The ids are the ones the window already used (kBuildSecs in main.cpp), plus two new pages at the end.
enum Page { kScenes = 0, kPlayer = 1, kDisplay = 2, kGraphics = 3, kAudioInput = 4, kOutput = 5, kServer = 6, kXbox = 7, kGame = 8, kAdvanced = 9, kAndroid = 10, kPageCount = 11 };

inline const char* PageName(int p) {
    static const char* n[kPageCount] = {"Scenes", "Player", "Display", "Graphics", "Audio & Input", "Output", "Server", "Xbox", "Game", "Advanced", "Android"};
    return p >= 0 && p < kPageCount ? n[p] : "";
}
inline const char* PageTip(int p) {
    static const char* t[kPageCount] = {
        "Which scenes ship, in what order (the first one starts the game).",
        "Name, company, version, identifier, icon and splash.",
        "Resolution, window mode, frame rate, focus behaviour.",
        "Renderer and quality: shadows, bloom, ambient occlusion, anti-aliasing.",
        "Volume, cursor and keyboard behaviour.",
        "Output folder layout, encryption and what happens after the build.",
        "Name, port, players, password, public listing and anti-cheat (written to server.cfg).",
        "Xbox One Developer Mode package (experimental).",
        "How the game runs: speed, starting language and volumes, logging, environment variables.",
        "Commands before and after the build, version control file, build history.",
        "The Android app, its signing, the Android tools and devices."};
    return p >= 0 && p < kPageCount ? t[p] : "";
}
/// platform: 0 Desktop, 1 Web, 2 Android, 3 Server, 4 Xbox. The order is the order of the left list.
constexpr int kPlatformCount = 5;
/// The platform's name as Build Settings and the build history show it (an index out of range is clamped).
inline const char* PlatformName(int platform) {
    static const char* n[kPlatformCount] = {"Desktop", "Web", "Android", "Server", "Xbox"};
    return n[platform < 0 ? 0 : platform >= kPlatformCount ? kPlatformCount - 1 : platform];
}
inline std::vector<int> PagesFor(int platform) {
    switch (platform) {
        case 3: return {kScenes, kServer, kOutput};
        case 4: return {kScenes, kPlayer, kXbox};
        case 2: return {kScenes, kPlayer, kAndroid};   // the Android export writes the scenes, the Player values and these (not the desktop pages yet)
        case 0: return {kScenes, kPlayer, kDisplay, kGraphics, kAudioInput, kGame, kOutput, kAdvanced};
        default: return {kScenes, kPlayer, kDisplay, kGraphics, kAudioInput, kOutput};
    }
}
inline bool PageShown(int page, int platform) {
    const std::vector<int> v = PagesFor(platform);
    return std::find(v.begin(), v.end(), page) != v.end();
}

// ---- the registry of settings ------------------------------------------------------------------------------
template <std::size_t N> bool SameField(const char (&a)[N], const char (&b)[N]) { return std::strcmp(a, b) == 0; }
template <std::size_t N> bool SameField(const float (&a)[N], const float (&b)[N]) { for (std::size_t i = 0; i < N; ++i) if (a[i] != b[i]) return false; return true; }
template <class T> bool SameField(const T& a, const T& b) { return a == b; }
template <std::size_t N> void CopyField(char (&a)[N], const char (&b)[N]) { std::memcpy(a, b, N); }
template <std::size_t N> void CopyField(float (&a)[N], const float (&b)[N]) { for (std::size_t i = 0; i < N; ++i) a[i] = b[i]; }
template <class T> void CopyField(T& a, const T& b) { a = b; }

struct SettingInfo {
    const char* label;     // plain words, as the window shows it
    int         page;
    const char* words;     // extra search words ("fps", "frame rate" ...)
    const char* member;    // the BuildSettings member it stands for (the test checks every member is covered)
    bool (*differs)(const BuildSettings& now, const BuildSettings& defaults);
    void (*reset)(BuildSettings& now, const BuildSettings& defaults);
};

#define OKAY_BS_FIELD(label, page, words, member)                                                         \
    SettingInfo{label, page, words, #member,                                                               \
                [](const BuildSettings& a, const BuildSettings& d) { return !SameField(a.member, d.member); }, \
                [](BuildSettings& a, const BuildSettings& d) { CopyField(a.member, d.member); }}

/// Every setting the window can show, once. (The scene list and the build counter are not "options", so a page
/// reset leaves them alone.) The test checks that every BuildSettings member is listed here or named in
/// `UnlistedMembers`.
inline const std::vector<SettingInfo>& Registry() {
    static const std::vector<SettingInfo> r = {
        OKAY_BS_FIELD("Include all project scenes", kScenes, "scene list levels every", includeAllProjectScenes),
        OKAY_BS_FIELD("Company", kPlayer, "publisher studio author", company),
        OKAY_BS_FIELD("Version", kPlayer, "number release", version),
        OKAY_BS_FIELD("Identifier", kPlayer, "bundle id package", bundleId),
        OKAY_BS_FIELD("Icon", kPlayer, "picture taskbar png", icon),
        OKAY_BS_FIELD("Splash screen", kPlayer, "logo start loading", splash),
        OKAY_BS_FIELD("Splash time", kPlayer, "seconds logo", splashTime),
        OKAY_BS_FIELD("Splash background colour", kPlayer, "color", splashBg),
        OKAY_BS_FIELD("Development build", kPlayer, "debug test panel", developmentBuild),
        OKAY_BS_FIELD("Show FPS counter", kPlayer, "frame rate speed overlay", showFps),
        OKAY_BS_FIELD("Save to user folder", kPlayer, "saves documents appdata", saveToUserDir),
        OKAY_BS_FIELD("Window width", kDisplay, "resolution size", width),
        OKAY_BS_FIELD("Window height", kDisplay, "resolution size", height),
        OKAY_BS_FIELD("Full screen", kDisplay, "window mode", fullscreen),
        OKAY_BS_FIELD("Borderless window", kDisplay, "window mode", borderless),
        OKAY_BS_FIELD("Resizable window", kDisplay, "drag size", resizable),
        OKAY_BS_FIELD("VSync", kDisplay, "tearing monitor refresh", vsync),
        OKAY_BS_FIELD("Smooth frame time", kDisplay, "even steps stutter", smoothDt),
        OKAY_BS_FIELD("Start maximized", kDisplay, "window", startMaximized),
        OKAY_BS_FIELD("Alt+Enter / F11 fullscreen", kDisplay, "toggle keyboard", fullscreenToggle),
        OKAY_BS_FIELD("Frame rate cap", kDisplay, "fps limit", fpsCap),
        OKAY_BS_FIELD("Minimum window width", kDisplay, "size", minWidth),
        OKAY_BS_FIELD("Minimum window height", kDisplay, "size", minHeight),
        OKAY_BS_FIELD("Keep running when not focused", kDisplay, "background pause focus", runInBackground),
        OKAY_BS_FIELD("Mute audio when not focused", kDisplay, "background focus sound", muteOnFocusLoss),
        OKAY_BS_FIELD("Per-pixel lighting", kGraphics, "smooth shading quality", perPixelLighting),
        OKAY_BS_FIELD("Shadows", kGraphics, "quality", shadows),
        OKAY_BS_FIELD("Shadow distance", kGraphics, "reach far", shadowDistance),
        OKAY_BS_FIELD("Shadow softness", kGraphics, "blur edge", shadowSoftness),
        OKAY_BS_FIELD("Shadow cascades", kGraphics, "layers", shadowCascades),
        OKAY_BS_FIELD("Shadow resolution", kGraphics, "texture size sharp", shadowResolution),
        OKAY_BS_FIELD("Bloom", kGraphics, "glow", bloom),
        OKAY_BS_FIELD("Ambient occlusion", kGraphics, "ssao dark corners", ssao),
        OKAY_BS_FIELD("FXAA", kGraphics, "anti-aliasing smooth edges", fxaa),
        OKAY_BS_FIELD("Supersampling", kGraphics, "anti-aliasing smooth edges antialias", antialias),
        OKAY_BS_FIELD("GPU renderer", kGraphics, "direct3d opengl software", gpuRenderer),
        OKAY_BS_FIELD("Prefer Direct3D 12", kGraphics, "dx12 renderer", preferD3D12),
        OKAY_BS_FIELD("3D renderer", kGraphics, "direct3d directx opengl software fallback gpu", renderer),
        OKAY_BS_FIELD("Particle limit", kGraphics, "particles cap effects fewer", particleCap),
        OKAY_BS_FIELD("Pick quality for this PC on first run", kGraphics, "auto automatic hardware low medium high preset detect", autoQuality),
        OKAY_BS_FIELD("Gamepad dead zone", kAudioInput, "controller stick drift", gamepadDeadzone),
        OKAY_BS_FIELD("Sound quality (sample rate)", kAudioInput, "audio hz khz output", sampleRate),
        OKAY_BS_FIELD("Files left out of the build", kOutput, "exclude skip ignore assets", excludeList),
        OKAY_BS_FIELD("Master volume", kAudioInput, "sound loudness", masterVolume),
        OKAY_BS_FIELD("Quit on Escape", kAudioInput, "key exit", quitOnEscape),
        OKAY_BS_FIELD("Hide cursor", kAudioInput, "mouse pointer", hideCursor),
        OKAY_BS_FIELD("Lock cursor on launch", kAudioInput, "mouse capture", lockCursor),
        OKAY_BS_FIELD("Cursor mode", kAudioInput, "mouse locked confined", cursorLockMode),
        OKAY_BS_FIELD("Game speed", kGame, "time scale slow motion", timeScale),
        OKAY_BS_FIELD("Most physics steps per frame", kGame, "fixed update catch up", maxFixedSteps),
        OKAY_BS_FIELD("Music volume", kGame, "sound loudness audio", musicVolume),
        OKAY_BS_FIELD("Sound effects volume", kGame, "sfx loudness audio", sfxVolume),
        OKAY_BS_FIELD("Starting language", kGame, "locale translation default", defaultLanguage),
        OKAY_BS_FIELD("Log detail", kGame, "logging level messages", logLevel),
        OKAY_BS_FIELD("Write a log file", kGame, "logging game.log", logToFile),
        OKAY_BS_FIELD("Description", kGame, "about text", description),
        OKAY_BS_FIELD("Environment variables", kGame, "env settings", envVars),
        OKAY_BS_FIELD("Live Updates address", kGame, "live content updates download storage url server", liveUrl),
        OKAY_BS_FIELD("Live Updates game id", kGame, "live content updates manifest", liveGame),
        OKAY_BS_FIELD("Live Updates public key", kGame, "live content updates signature signed", liveKeys),
        OKAY_BS_FIELD("Live Updates apply", kGame, "live content updates when immediately loading screen matches launch", liveApply),
        OKAY_BS_FIELD("Live Updates check every (minutes)", kGame, "live content updates background", liveCheckMinutes),
        OKAY_BS_FIELD("Build mode (folder, compact, zip)", kOutput, "layout archive", layout),
        OKAY_BS_FIELD("Clean the output folder first", kOutput, "wipe stale", cleanOutput),
        OKAY_BS_FIELD("Tidy layout (Data folder)", kOutput, "files root", dataFolder),
        OKAY_BS_FIELD("Encrypt game data", kOutput, "protect scrambled", encryptData),
        OKAY_BS_FIELD("Anti-cheat", kOutput, "cheating protection", antiCheat),
        OKAY_BS_FIELD("Strip unused assets", kOutput, "size smaller leave out", stripAssets),
        OKAY_BS_FIELD("Compress the archive", kOutput, "zip size smaller", compress),
        OKAY_BS_FIELD("Count the build number up", kOutput, "auto increment", autoBuildNumber),
        OKAY_BS_FIELD("Archive name", kOutput, "zip file pattern", archiveName),
        OKAY_BS_FIELD("Open the output folder after", kOutput, "reveal explorer", openFolderAfter),
        OKAY_BS_FIELD("Also create a .zip", kOutput, "archive share", zipAfter),
        OKAY_BS_FIELD("Server platform", kServer, "linux windows", srvTarget),
        OKAY_BS_FIELD("Server name", kServer, "title", srvName),
        OKAY_BS_FIELD("Server port", kServer, "udp network", srvPort),
        OKAY_BS_FIELD("Server max players", kServer, "slots", srvMaxPlayers),
        OKAY_BS_FIELD("Server tick rate", kServer, "hz updates", srvTick),
        OKAY_BS_FIELD("Server password", kServer, "secret", srvPassword),
        OKAY_BS_FIELD("Only signed-in players", kServer, "accounts auth", srvAuth),
        OKAY_BS_FIELD("List in server browsers", kServer, "advertise public", srvAdvertise),
        OKAY_BS_FIELD("Server public address", kServer, "ip host", srvPublicAddr),
        OKAY_BS_FIELD("Server region", kServer, "location", srvRegion),
        OKAY_BS_FIELD("Server max speed", kServer, "anti-cheat movement", srvMaxSpeed),
        OKAY_BS_FIELD("Server message limit", kServer, "rate flood", srvRateLimit),
        OKAY_BS_FIELD("Server kick after", kServer, "rejected moves", srvKickAfter),
        OKAY_BS_FIELD("Android version code", kAndroid, "versioncode play store number", androidVersionCode),
        OKAY_BS_FIELD("Lowest Android version", kAndroid, "minsdk api level old phones", androidMinSdk),
        OKAY_BS_FIELD("Target Android version", kAndroid, "targetsdk api level", androidTargetSdk),
        OKAY_BS_FIELD("Screen orientation", kAndroid, "landscape portrait rotate turn", androidOrientation),
        OKAY_BS_FIELD("Android permissions", kAndroid, "vibrate internet camera microphone location", androidPermissions),
        OKAY_BS_FIELD("Phones and tablets (arm64-v8a)", kAndroid, "abi arm device", androidArm64),
        OKAY_BS_FIELD("Emulator (x86_64)", kAndroid, "abi intel avd", androidX86_64),
        OKAY_BS_FIELD("Sign with your release key", kAndroid, "keystore play store upload signing", androidRelease),
        OKAY_BS_FIELD("Keystore file", kAndroid, "jks signing release", androidKeystore),
        OKAY_BS_FIELD("Key alias", kAndroid, "signing release name", androidKeyAlias),
        OKAY_BS_FIELD("Keystore password variable", kAndroid, "environment signing secret", androidStorePassEnv),
        OKAY_BS_FIELD("Key password variable", kAndroid, "environment signing secret", androidKeyPassEnv),
        OKAY_BS_FIELD("Android SDK folder", kAndroid, "ndk tools adb path", androidSdk),
        OKAY_BS_FIELD("Android device", kAndroid, "phone emulator adb serial run", androidDevice),
        OKAY_BS_FIELD("Allow build commands", kAdvanced, "safety scripts run", allowBuildCommands),
        OKAY_BS_FIELD("Command before the build", kAdvanced, "pre-build script", preBuildCommand),
        OKAY_BS_FIELD("Command after the build", kAdvanced, "post-build script upload", postBuildCommand),
    };
    return r;
}
#undef OKAY_BS_FIELD

/// BuildSettings members that are not in the registry on purpose (they are not options a page reset should touch).
inline const std::vector<std::string>& UnlistedMembers() {
    static const std::vector<std::string> v = {"scenes", "buildNumber"};
    return v;
}

inline int ChangedCount(int page, const BuildSettings& now, const BuildSettings& defaults = BuildSettings{}) {
    int n = 0;
    for (const SettingInfo& s : Registry()) if (s.page == page && s.differs(now, defaults)) ++n;
    return n;
}
/// The dot beside a page in the left list.
inline bool PageChanged(int page, const BuildSettings& now) { return ChangedCount(page, now) > 0; }
inline std::vector<std::string> ChangedLabels(int page, const BuildSettings& now) {
    std::vector<std::string> out;
    const BuildSettings d;
    for (const SettingInfo& s : Registry()) if (s.page == page && s.differs(now, d)) out.push_back(s.label);
    return out;
}
/// "Reset page to defaults": every setting on the page back to the default. Returns how many changed.
inline int ResetPage(int page, BuildSettings& now) {
    const BuildSettings d;
    int n = 0;
    for (const SettingInfo& s : Registry()) if (s.page == page && s.differs(now, d)) { s.reset(now, d); ++n; }
    return n;
}

// ---- search ------------------------------------------------------------------------------------------------
inline std::string Lower(const std::string& s) { std::string o = s; for (char& c : o) c = (char)std::tolower((unsigned char)c); return o; }

/// Registry indexes whose label, search words or page name contain EVERY word of `query` (any case).
/// An empty query matches nothing (the window then shows the page, not results). Pages not shown for
/// `platform` are skipped.
inline std::vector<int> Search(const std::string& query, int platform) {
    std::vector<std::string> words;
    std::istringstream in(Lower(query));
    for (std::string w; in >> w;) words.push_back(w);
    std::vector<int> out;
    if (words.empty()) return out;
    const auto& reg = Registry();
    for (int i = 0; i < (int)reg.size(); ++i) {
        if (!PageShown(reg[i].page, platform)) continue;
        const std::string hay = Lower(std::string(reg[i].label) + " " + reg[i].words + " " + PageName(reg[i].page));
        bool all = true;
        for (const std::string& w : words) if (hay.find(w) == std::string::npos) { all = false; break; }
        if (all) out.push_back(i);
    }
    return out;
}

// ---- presets -----------------------------------------------------------------------------------------------
enum class BuildPreset { Debug, Release };
inline const char* PresetName(BuildPreset p) { return p == BuildPreset::Debug ? "Debug" : "Release"; }
inline const char* PresetTip(BuildPreset p) {
    return p == BuildPreset::Debug
        ? "For testing: the developer panel and FPS counter on, every asset shipped, no encryption, a log file written."
        : "For shipping: no developer panel, only the assets the scenes use, compressed archive, no FPS counter.";
}
/// Only the settings a test build or a shipping build usually differ in change; the window, graphics and name stay.
inline void ApplyBuildPreset(BuildSettings& b, BuildPreset p) {
    if (p == BuildPreset::Debug) {
        b.developmentBuild = true; b.showFps = true; b.stripAssets = false; b.encryptData = false; b.compress = false;
        b.logToFile = true; std::snprintf(b.logLevel, sizeof(b.logLevel), "%s", "info"); b.autoBuildNumber = true;
    } else {
        b.developmentBuild = false; b.showFps = false; b.stripAssets = true; b.compress = true;
        b.logToFile = false; b.logLevel[0] = '\0'; b.autoBuildNumber = true;
    }
}
/// 0 Low, 1 Medium, 2 High, 3 Ultra: the graphics options only. (The window already has a "Quality preset" row with the
/// same four names; this is the same table, kept here so it is tested.)
inline void ApplyQuality(BuildSettings& b, int level) {
    level = std::max(0, std::min(3, level));
    b.shadows = level >= 1;
    b.shadowDistance = level == 0 ? 0.0f : level == 1 ? 40.0f : level == 2 ? 80.0f : 150.0f;
    b.shadowResolution = level <= 1 ? 1024 : level == 2 ? 2048 : 4096;
    b.shadowCascades = level <= 1 ? 2 : level == 2 ? 3 : 4;
    b.shadowSoftness = level <= 1 ? 1.5f : level == 2 ? 2.5f : 4.0f;
    b.perPixelLighting = level >= 2;
    b.fxaa = level >= 1;
    b.antialias = level == 3 ? 2 : 1;
    b.ssao = level >= 3;
    b.bloom = level >= 2;
    b.particleCap = level == 0 ? 100 : level == 1 ? 300 : 0;   // High and Ultra: no extra limit
}

/// Move the item at `from` so it sits at index `to` (the others shift). False if either index is outside the list.
template <class T> bool MoveItem(std::vector<T>& v, int from, int to) {
    if (from < 0 || to < 0 || from >= (int)v.size() || to >= (int)v.size()) return false;
    if (from == to) return true;
    T x = std::move(v[from]);
    v.erase(v.begin() + from);
    v.insert(v.begin() + to, std::move(x));
    return true;
}

// ---- files left out of the build ---------------------------------------------------------------------------------
inline std::vector<std::string> ExcludeEntries(const std::string& list) {
    std::vector<std::string> v; std::size_t pos = 0;
    while (pos <= list.size()) {
        std::size_t e = list.find(';', pos); if (e == std::string::npos) e = list.size();
        std::string it = list.substr(pos, e - pos); pos = e + 1;
        for (char& c : it) if (c == '\\') c = '/';
        const std::size_t a = it.find_first_not_of(' '), z = it.find_last_not_of(' ');
        if (a == std::string::npos) continue;
        v.push_back(it.substr(a, z - a + 1));
    }
    return v;
}
/// Is the project-relative path `rel` ("Assets/Textures/a.png") on the list? An entry ending in / covers a whole folder. Not case sensitive.
inline bool IsExcluded(const std::string& rel, const std::string& list) {
    std::string r = Lower(rel); for (char& c : r) if (c == '\\') c = '/';
    for (const std::string& e0 : ExcludeEntries(list)) {
        const std::string e = Lower(e0);
        if (e.back() == '/') { if (r.compare(0, e.size(), e) == 0) return true; }
        else if (r == e) return true;
    }
    return false;
}
/// Add `rel` to the list, or take it off when it is already there. Returns the new list text (cut at `cap` - 1 characters; "" - and `ok` false - if it would not fit).
inline std::string ToggleExcluded(const std::string& list, const std::string& rel, std::size_t cap, bool* ok = nullptr) {
    std::vector<std::string> es = ExcludeEntries(list);
    std::string r = rel; for (char& c : r) if (c == '\\') c = '/';
    const auto it = std::find_if(es.begin(), es.end(), [&](const std::string& e) { return Lower(e) == Lower(r); });
    if (it != es.end()) es.erase(it); else es.push_back(r);
    std::string out;
    for (const std::string& e : es) out += (out.empty() ? "" : ";") + e;
    const bool fits = out.size() < cap;
    if (ok) *ok = fits;
    return fits ? out : list;
}

// ---- summary: what will happen, in plain words -------------------------------------------------------------
struct SummaryInput {
    BuildSettings s;
    std::string productName, outputDir;
    int platform = 0;
    int enabledScenes = 0;        // scenes ticked in the list (0 = only the open scene)
    std::uintmax_t lastBytes = 0; // size of the last build (0 = never built), from the history
    std::uintmax_t estimateBytes = 0; // size a Dry Run of these settings reported (0 = no dry run yet)
};
inline std::string HumanSize(std::uintmax_t b) {
    char t[40]; double v = (double)b;
    if (v >= 1024.0 * 1024 * 1024) std::snprintf(t, sizeof t, "%.1f GB", v / (1024.0 * 1024 * 1024));
    else if (v >= 1024.0 * 1024)   std::snprintf(t, sizeof t, "%.1f MB", v / (1024.0 * 1024));
    else if (v >= 1024.0)          std::snprintf(t, sizeof t, "%.0f KB", v / 1024.0);
    else std::snprintf(t, sizeof t, "%.0f bytes", v);
    return t;
}
inline std::vector<std::string> BuildSummary(const SummaryInput& in) {
    const BuildSettings& s = in.s;
    std::vector<std::string> L;
    const std::string name = in.productName.empty() ? "(no name yet)" : in.productName;
    if (in.platform == 3) {
        L.push_back("Makes a game server for " + std::string(s.srvTarget == 0 ? "Linux" : "Windows") + " called " + (s.srvName[0] ? std::string(s.srvName) : name + " Server") +
                    ", on port " + std::to_string(s.srvPort) + " for up to " + std::to_string(s.srvMaxPlayers) + " players.");
    } else if (in.platform == 2) {
        const okay::android::AppSettings a = andr::AppSettingsFrom(s, in.productName);
        std::string abis;
        for (okay::android::Abi ab : andr::AbisFrom(s)) abis += std::string(abis.empty() ? "" : " and ") + okay::android::AbiName(ab);
        L.push_back("Makes " + name + ".apk for Android " + std::to_string(a.minSdk) + "+ (API level), package " + a.packageId + ", version " + a.versionName +
                    " (code " + std::to_string(okay::android::EffectiveVersionCode(a)) + "), for " + (abis.empty() ? std::string("no device yet") : abis) + ".");
        L.push_back(s.androidRelease ? "It is signed with your release key; the passwords come from the environment variables you named."
                                     : "It is signed with the debug key, which is fine for testing but not for Google Play.");
        L.push_back("Build and Run installs it on the connected phone or emulator, starts it and shows its log in the Console.");
    } else if (in.platform != 0) {
        L.push_back(std::string("Exports the game data and a project for ") + (in.platform == 1 ? "the web" : "Xbox") + ". You finish the build with that platform's own tools.");
    } else {
        L.push_back("Makes " + name + " version " + (s.version[0] ? s.version : "1.0.0") + " (build " + std::to_string(s.buildNumber) + ") for Windows.");
        const char* mode = s.fullscreen ? "full screen" : s.borderless ? "a borderless window" : "a window";
        L.push_back("The game opens in " + std::string(mode) + " at " + std::to_string(s.width) + " x " + std::to_string(s.height) + (s.resizable ? ", and the player can resize it." : "."));
    }
    if (in.enabledScenes > 0) L.push_back(std::to_string(in.enabledScenes) + (in.enabledScenes == 1 ? " scene is" : " scenes are") + " included; the first one starts the game.");
    else if (s.includeAllProjectScenes) L.push_back("Every scene in the project is included.");
    else L.push_back("Only the scene you have open is included.");
    if (in.platform == 0) {
        L.push_back(s.stripAssets ? "Only the files the scenes use are copied, which keeps the game small." : "Every project file is copied, even ones no scene uses.");
        const char* lay[] = {"a folder", "a compact folder", "one zip file"};
        L.push_back(std::string("The result is ") + lay[std::max(0, std::min(2, s.layout))] + (s.zipAfter && s.layout != 2 ? " and a .zip beside it" : "") +
                    (s.encryptData ? ", with the game data scrambled so it cannot be read or edited." : "."));
        if (s.developmentBuild) L.push_back("This is a development build: it shows a developer badge and has the F1 test panel.");
        if (s.timeScale != 1.0f) L.push_back("The game runs at " + FloatText(s.timeScale) + " times normal speed.");
        if (s.defaultLanguage[0]) L.push_back(std::string("The first time it runs, the game uses the language \"") + s.defaultLanguage + "\".");
        if (s.logToFile || s.logLevel[0]) L.push_back(std::string("The game writes ") + (s.logToFile ? "a log file (game.log) in its save folder" : "log messages") + (s.logLevel[0] ? std::string(" with detail level ") + s.logLevel : std::string()) + ".");
        if (s.envVars[0]) L.push_back("It sets environment variables before it starts.");
        if (s.allowBuildCommands && (s.preBuildCommand[0] || s.postBuildCommand[0])) {
            if (s.preBuildCommand[0]) L.push_back("Before building it runs your command: " + std::string(s.preBuildCommand));
            if (s.postBuildCommand[0]) L.push_back("After a good build it runs your command: " + std::string(s.postBuildCommand));
        }
    }
    L.push_back(in.outputDir.empty() ? "No output folder is chosen yet." : "It is written to " + in.outputDir + ".");
    if (in.estimateBytes) L.push_back("The last Dry Run said this build would be " + HumanSize(in.estimateBytes) + ".");
    if (!ExcludeEntries(s.excludeList).empty()) L.push_back(std::to_string(ExcludeEntries(s.excludeList).size()) + " file or folder entries are left out of the build (Output page).");
    if (in.lastBytes) L.push_back("The last build was " + HumanSize(in.lastBytes) + ". Use Dry Run to see the size of this one without writing it.");
    return L;
}

// ---- validation --------------------------------------------------------------------------------------------
enum class Severity { Info, Warning, Error };
enum class Fix { None, CleanName, DefaultVersion, DropBorderless, RaiseMinSize, ClearIcon, ClearSplash, ResetTimeScale, ClearZipAlso, ClearLogLevel, DropBadEnv, RaiseSize,
                 AndroidPackageId, AndroidArm64, AndroidMinSdk };
struct Issue { Severity sev = Severity::Warning; std::string text; Fix fix = Fix::None; const char* fixLabel = ""; int page = -1; };
struct ValidateInput {
    BuildSettings s;
    std::string productName, outputDir;
    int platform = 0;
    int enabledScenes = 0;
    bool openSceneSaved = true;     // the open scene has a file (else "only the open scene" has nothing to ship)
    bool iconMissing = false;       // an icon is set but the file is not there
    bool splashMissing = false;
};
inline bool NameHasBadChars(const std::string& n) {
    for (char c : n) if (c == '<' || c == '>' || c == ':' || c == '"' || c == '/' || c == '\\' || c == '|' || c == '?' || c == '*' || (unsigned char)c < 32) return true;
    return false;
}
inline std::string CleanName(const std::string& n) {
    std::string o;
    for (char c : n) o.push_back(NameHasBadChars(std::string(1, c)) ? '_' : c);
    while (!o.empty() && (o.back() == ' ' || o.back() == '.')) o.pop_back();
    return o;
}
inline bool LooksLikeVersion(const char* v) {
    int dots = 0; bool digit = false;
    for (const char* p = v; *p; ++p) {
        if (*p == '.') { if (!digit) return false; ++dots; digit = false; }
        else if (*p >= '0' && *p <= '9') digit = true;
        else return false;
    }
    return digit && dots >= 1 && dots <= 3;
}
inline std::vector<Issue> Validate(const ValidateInput& in) {
    const BuildSettings& s = in.s;
    std::vector<Issue> v;
    auto add = [&](Severity sev, int page, const std::string& t, Fix f = Fix::None, const char* fl = "") { v.push_back(Issue{sev, t, f, fl, page}); };
    if (in.productName.empty()) add(Severity::Error, kPlayer, "The game has no name. Type one on the Player page.");
    else if (NameHasBadChars(in.productName)) add(Severity::Error, kPlayer, "The name has characters Windows files cannot have ( < > : \" / \\ | ? * ). They are replaced by _ in file names.", Fix::CleanName, "Clean the name");
    if (in.outputDir.empty()) add(Severity::Error, kOutput, "No output folder is chosen. Pick one on the Output page.");
    if (in.platform == 3 || in.platform == 4) return v;
    if (in.platform == 2) {   // Android: the package id, the API levels, the devices and the signing details (the passwords' variables are checked on the page)
        namespace oa = okay::android;
        const std::string pid = oa::CheckPackageId(s.bundleId);
        if (!pid.empty()) add(Severity::Error, kAndroid, "Android: " + pid + ".", Fix::AndroidPackageId, "Make one from the name");
        if (s.androidMinSdk < 26) add(Severity::Error, kAndroid, "Android: the lowest Android version must be API 26 (Android 8.0) or later.", Fix::AndroidMinSdk, "Use API 26");
        if (s.androidTargetSdk < s.androidMinSdk) add(Severity::Error, kAndroid, "Android: the target Android version is lower than the lowest one.");
        if (andr::AbisFrom(s).empty()) add(Severity::Error, kAndroid, "Android: no kind of device is ticked.", Fix::AndroidArm64, "Build for phones");
        if (s.androidRelease && (!s.androidKeystore[0] || !s.androidKeyAlias[0])) add(Severity::Error, kAndroid, "Android: release signing needs the keystore file and the key alias.");
        if (!s.androidRelease) add(Severity::Info, kAndroid, "Android: the APK is signed with the debug key (fine for testing; Google Play needs your release key).");
    }
    if (in.enabledScenes == 0 && !s.includeAllProjectScenes && !in.openSceneSaved)
        add(Severity::Error, kScenes, "There are no scenes to ship. Save the open scene, or tick scenes on the Scenes page.");
    if (!s.version[0] || !LooksLikeVersion(s.version)) add(Severity::Warning, kPlayer, "The version is not in the form 1.2.3.", Fix::DefaultVersion, "Use 1.0.0");
    if (in.iconMissing) add(Severity::Warning, kPlayer, "The icon file cannot be found, so the game gets the default icon.", Fix::ClearIcon, "Forget the icon");
    else if (!s.icon[0] && in.platform == 0) add(Severity::Info, kPlayer, "No icon is set, so the game gets the default icon.");
    if (in.splashMissing) add(Severity::Warning, kPlayer, "The splash image cannot be found.", Fix::ClearSplash, "Forget the splash");
    if (s.width < 640 || s.height < 360) add(Severity::Warning, kDisplay, "The window is very small (" + std::to_string(s.width) + " x " + std::to_string(s.height) + "). Most games need at least 640 x 360.", Fix::RaiseSize, "Use 1280 x 720");
    if (s.fullscreen && s.borderless) add(Severity::Warning, kDisplay, "Full screen and borderless window are both on. Full screen wins.", Fix::DropBorderless, "Turn borderless off");
    if ((s.minWidth > s.width || s.minHeight > s.height) && s.minWidth > 0) add(Severity::Warning, kDisplay, "The smallest window size is bigger than the window itself.", Fix::RaiseMinSize, "Lower the minimum");
    if (s.timeScale <= 0.0f) add(Severity::Warning, kGame, "Game speed is 0, so the game starts frozen.", Fix::ResetTimeScale, "Use normal speed");
    if (s.masterVolume <= 0.0f) add(Severity::Info, kAudioInput, "Master volume is 0, so the game starts silent.");
    if (s.logLevel[0] && okay::buildpipe::NormalizeLogLevel(s.logLevel).empty()) add(Severity::Warning, kGame, "The log detail is not one of trace, info, warn, error, so it is ignored.", Fix::ClearLogLevel, "Clear it");
    if (s.envVars[0]) {
        std::vector<std::string> bad; okay::buildpipe::ParseEnvList(s.envVars, &bad);
        if (!bad.empty()) add(Severity::Warning, kGame, "These environment variables are not allowed or not written NAME=VALUE and are skipped: " + bad.front() + (bad.size() > 1 ? " and others." : "."), Fix::DropBadEnv, "Remove them");
    }
    if (s.layout == 2 && s.zipAfter) add(Severity::Info, kOutput, "The Zip layout already makes a .zip, so \"Also create a .zip\" does nothing.", Fix::ClearZipAlso, "Turn it off");
    if ((s.preBuildCommand[0] || s.postBuildCommand[0]) && !s.allowBuildCommands)
        add(Severity::Info, kAdvanced, "You wrote build commands but \"Allow build commands\" is off, so they will not run.");
    if (s.developmentBuild && s.encryptData) add(Severity::Info, kOutput, "A development build with encrypted data is hard to debug. Consider turning one off.");
    return v;
}
/// Apply one Fix. Returns false if there was nothing to fix.
inline bool ApplyFix(Fix f, BuildSettings& s, std::string& productName) {
    switch (f) {
        case Fix::None: return false;
        case Fix::CleanName: productName = CleanName(productName); return true;
        case Fix::DefaultVersion: std::snprintf(s.version, sizeof s.version, "%s", "1.0.0"); return true;
        case Fix::DropBorderless: s.borderless = false; return true;
        case Fix::RaiseMinSize: s.minWidth = std::min(s.minWidth, s.width); s.minHeight = std::min(s.minHeight, s.height); return true;
        case Fix::ClearIcon: s.icon[0] = '\0'; return true;
        case Fix::ClearSplash: s.splash[0] = '\0'; return true;
        case Fix::ResetTimeScale: s.timeScale = 1.0f; return true;
        case Fix::ClearZipAlso: s.zipAfter = false; return true;
        case Fix::ClearLogLevel: s.logLevel[0] = '\0'; return true;
        case Fix::RaiseSize: s.width = 1280; s.height = 720; return true;
        case Fix::AndroidPackageId: std::snprintf(s.bundleId, sizeof s.bundleId, "%s", andr::SuggestPackageId(s.company, productName).c_str()); return true;
        case Fix::AndroidArm64: s.androidArm64 = true; return true;
        case Fix::AndroidMinSdk: s.androidMinSdk = 26; if (s.androidTargetSdk < 26) s.androidTargetSdk = 34; return true;
        case Fix::DropBadEnv: {
            std::string keep;
            for (const auto& kv : okay::buildpipe::ParseEnvList(s.envVars)) keep += (keep.empty() ? "" : ";") + kv.first + "=" + kv.second;
            std::snprintf(s.envVars, sizeof s.envVars, "%s", keep.c_str());
            return true;
        }
    }
    return false;
}
inline bool HasErrors(const std::vector<Issue>& v) { for (const Issue& i : v) if (i.sev == Severity::Error) return true; return false; }

// ---- the settings as the game.okayconfig extra lines --------------------------------------------------------
inline okay::buildpipe::ExtraConfig ExtraFrom(const BuildSettings& s) {
    okay::buildpipe::ExtraConfig c;
    c.timeScale = s.timeScale; c.maxFixedSteps = s.maxFixedSteps; c.musicVolume = s.musicVolume; c.sfxVolume = s.sfxVolume;
    c.defaultLanguage = s.defaultLanguage;
    c.logLevel = okay::buildpipe::NormalizeLogLevel(s.logLevel);
    c.logFile = s.logToFile ? "game.log" : "";
    for (const char* p = s.description; *p; ++p) c.description.push_back(*p == '\n' || *p == '\r' ? ' ' : *p);
    c.env = okay::buildpipe::ParseEnvList(s.envVars);
    c.renderer = s.renderer; c.particleCap = s.particleCap; c.gamepadDeadzone = s.gamepadDeadzone; c.sampleRate = s.sampleRate;
    c.autoQuality = s.autoQuality;
    return c;
}

// ---- build history -----------------------------------------------------------------------------------------
struct HistoryEntry {
    std::string time;        // "2026-11-19 14:03" (the caller's clock)
    std::string version;
    int         buildNumber = 0;
    std::string platform;    // "Desktop" ...
    std::uintmax_t bytes = 0;
    std::string output;
    bool        ok = true;
};
inline std::string HistoryClean(std::string s) { for (char& c : s) if (c == '|' || c == '\n' || c == '\r') c = ' '; return s; }
inline std::string WriteHistory(const std::vector<HistoryEntry>& h) {
    std::ostringstream o;
    o << "# OkaySpace build history (newest last)\n";
    for (const HistoryEntry& e : h)
        o << HistoryClean(e.time) << "|" << HistoryClean(e.version) << "|" << e.buildNumber << "|" << HistoryClean(e.platform) << "|" << e.bytes << "|" << (e.ok ? 1 : 0) << "|" << HistoryClean(e.output) << "\n";
    return o.str();
}
inline std::vector<HistoryEntry> ParseHistory(const std::string& text) {
    std::vector<HistoryEntry> out;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        while (!line.empty() && (line.back() == '\r')) line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> f; std::size_t pos = 0;
        while (f.size() < 6) { const std::size_t e = line.find('|', pos); if (e == std::string::npos) break; f.push_back(line.substr(pos, e - pos)); pos = e + 1; }
        if (f.size() < 6) continue;
        HistoryEntry e;
        e.time = f[0]; e.version = f[1]; e.buildNumber = std::atoi(f[2].c_str()); e.platform = f[3];
        e.bytes = (std::uintmax_t)std::strtoull(f[4].c_str(), nullptr, 10); e.ok = f[5] == "1"; e.output = line.substr(pos);
        out.push_back(e);
    }
    return out;
}
/// Add one finished build and keep only the newest `keep`.
inline std::vector<HistoryEntry> AddToHistory(std::vector<HistoryEntry> h, const HistoryEntry& e, std::size_t keep = 30) {
    h.push_back(e);
    if (h.size() > keep) h.erase(h.begin(), h.begin() + (std::ptrdiff_t)(h.size() - keep));
    return h;
}
inline std::uintmax_t LastGoodSize(const std::vector<HistoryEntry>& h) {
    for (auto it = h.rbegin(); it != h.rend(); ++it) if (it->ok && it->bytes) return it->bytes;
    return 0;
}

// ---- the build log: which lines are errors --------------------------------------------------------------------
enum class LogKind { Normal, Good, Warning, Error };
inline LogKind ClassifyLogLine(const std::string& line) {
    const std::string l = Lower(line);
    auto has = [&](const char* w) { return l.find(w) != std::string::npos; };
    if (has("failed") || has("error") || has("refusing") || has("couldn't") || has("could not") || has("cannot") || has("nothing was built") || has("stopped")) return LogKind::Error;
    if (has("warning") || has("not found") || has("left out of the build but") || has("missing")) return LogKind::Warning;
    if (has("built '") || has("ran your command") || has("dry run for")) return LogKind::Good;
    return LogKind::Normal;
}
/// The lines of the last build's log: the one-paragraph result split at its two-space separators, then each warning.
inline std::vector<std::string> BuildLogLines(const std::string& status, const std::vector<std::string>& warnings) {
    std::vector<std::string> out;
    std::size_t pos = 0;
    while (pos < status.size()) {
        std::size_t e = status.find("  ", pos);
        if (e == std::string::npos) e = status.size();
        std::string part = status.substr(pos, e - pos);
        pos = e + 2;
        const std::size_t a = part.find_first_not_of(' ');
        if (a != std::string::npos) out.push_back(part.substr(a));
    }
    for (const std::string& w : warnings) out.push_back("Warning: " + w);
    return out;
}

// ---- build commands ----------------------------------------------------------------------------------------
struct CommandVars { std::string output, name, version, build, project; };
/// Fill {output} {name} {version} {build} {project} into the command text. Unknown {words} stay as they are.
inline std::string ExpandCommand(const std::string& cmd, const CommandVars& v) {
    std::string out;
    for (std::size_t i = 0; i < cmd.size();) {
        if (cmd[i] == '{') {
            const std::size_t e = cmd.find('}', i);
            if (e != std::string::npos) {
                const std::string k = cmd.substr(i + 1, e - i - 1);
                const std::string* val = k == "output" ? &v.output : k == "name" ? &v.name : k == "version" ? &v.version : k == "build" ? &v.build : k == "project" ? &v.project : nullptr;
                if (val) { out += *val; i = e + 1; continue; }
            }
        }
        out.push_back(cmd[i++]);
    }
    return out;
}
/// Run a command line through the shell, in `workDir` when given. Returns the program's exit code (-1 if it could not start).
inline int RunCommandLine(const std::string& cmd, const std::string& workDir) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path old = fs::current_path(ec);
    bool moved = false;
    if (!workDir.empty()) { fs::current_path(fs::path(workDir), ec); moved = !ec; }
    const int raw = std::system(cmd.c_str());
    if (moved) { std::error_code e2; fs::current_path(old, e2); }
    if (raw == -1) return -1;
#if defined(_WIN32)
    return raw;
#else
    return WIFEXITED(raw) ? WEXITSTATUS(raw) : -1;
#endif
}
enum class CommandStage { Before, After };
/// What the build step does with a command: "" = nothing to do (off, empty, or a dry run); else the expanded text.
inline std::string CommandToRun(const std::string& cmd, bool allowed, bool dryRun, const CommandVars& v) {
    if (!allowed || dryRun || cmd.empty()) return "";
    std::size_t a = cmd.find_first_not_of(" \t");
    if (a == std::string::npos) return "";
    return ExpandCommand(cmd, v);
}

// ---- version control file ----------------------------------------------------------------------------------
/// The paths a project keeps out of version control (relative to the project folder): editor scratch files and, when the
/// output folder is inside the project, the build output.
/// Lines for files at a fixed place start with "/" so they only match at the project's top, never a folder of the
/// same name deeper in Assets (git matches an unanchored "build/" at any depth, and without case on Windows).
inline std::vector<std::string> IgnoreLines(const std::string& outputDirRelativeToProject) {
    std::vector<std::string> v = {"/.okay/build_live.cfg", "/.okay/build_history.txt", "*.autosave", "Thumbs.db", ".DS_Store"};
    std::string o = outputDirRelativeToProject;
    for (char& c : o) if (c == '\\') c = '/';
    while (!o.empty() && o.back() == '/') o.pop_back();
    while (o.rfind("./", 0) == 0) o.erase(0, 2);
    if (!o.empty() && o != "." && o.rfind("..", 0) != 0 && o.find(':') == std::string::npos && o[0] != '/') v.push_back("/" + o + "/");
    return v;
}
/// `existing` plus the wanted lines that it does not have yet (nothing is removed or reordered). `added` = how many were added.
/// `heading` is the comment line written above the added lines (the okay CLI uses this for .gitignore and .gitattributes too).
inline std::string MergeIgnore(const std::string& existing, const std::vector<std::string>& wanted, int* added = nullptr,
                               const std::string& heading = "# added by OkaySpace Build Settings") {
    std::vector<std::string> have;
    std::istringstream in(existing);
    for (std::string l; std::getline(in, l);) { while (!l.empty() && l.back() == '\r') l.pop_back(); have.push_back(l); }
    std::string out = existing;
    // A file with Windows line ends (git's autocrlf on checkout, or a Windows editor) gets its new lines with them too.
    const std::string eol = existing.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    int n = 0;
    for (const std::string& w : wanted) {
        if (std::find(have.begin(), have.end(), w) != have.end()) continue;
        if (n == 0) { if (!out.empty() && out.back() != '\n') out += eol; out += heading + eol; }
        out += w + eol; ++n;
    }
    if (added) *added = n;
    return out;
}

// ---- profiles as .okaybuild files ----------------------------------------------------------------------------
/// A file name for a profile: letters, digits, space, dash, underscore, dot; "profile" if nothing is left.
inline std::string ProfileFileStem(const std::string& name) {
    std::string o;
    for (char c : name) if (std::isalnum((unsigned char)c) || c == ' ' || c == '-' || c == '_' || c == '.') o.push_back(c);
    while (!o.empty() && (o.back() == ' ' || o.back() == '.')) o.pop_back();
    while (!o.empty() && (o.front() == ' ' || o.front() == '.')) o.erase(o.begin());
    return o.empty() ? "profile" : o;
}
/// "Name copy", "Name copy 2", ... the first one no profile has.
inline std::string UniqueCopyName(const std::vector<BuildProfile>& list, const std::string& base) {
    auto taken = [&](const std::string& n) { for (const auto& p : list) if (p.name == n) return true; return false; };
    std::string n = SanitizeProfileName(base) + " copy";
    for (int i = 2; taken(n); ++i) n = SanitizeProfileName(base) + " copy " + std::to_string(i);
    return n;
}
/// Duplicate profile `idx` at the end of the list. Returns the new index, or -1.
inline int DuplicateProfile(std::vector<BuildProfile>& list, int idx) {
    if (idx < 0 || idx >= (int)list.size()) return -1;
    BuildProfile p = list[idx];
    p.name = UniqueCopyName(list, list[idx].name);
    list.push_back(p);
    return (int)list.size() - 1;
}
/// The text of one .okaybuild file (the same text the project's profile list uses, with one profile in it).
inline std::string WriteProfileFile(const BuildProfile& p) { return WriteBuildProfiles({p}); }
/// The first profile in a .okaybuild file; false if there is none.
inline bool ReadProfileFile(const std::string& text, BuildProfile& out) {
    const std::vector<BuildProfile> v = ParseBuildProfiles(text);
    if (v.empty()) return false;
    out = v.front();
    return true;
}

// ---- the history file and the profile folder in a project --------------------------------------------------------
inline std::string HistoryFile(const std::string& projectDir) { return (std::filesystem::path(projectDir) / ".okay" / "build_history.txt").string(); }
inline std::string ProfileFolder(const std::string& projectDir) { return (std::filesystem::path(projectDir) / "BuildProfiles").string(); }
inline std::vector<HistoryEntry> LoadHistory(const std::string& projectDir) {
    std::string text;
    if (projectDir.empty() || !okayproj::ReadText(HistoryFile(projectDir), text)) return {};
    return ParseHistory(text);
}
/// Add one build to the project's history file. Returns false (and says why) if the file could not be written.
inline bool RecordBuild(const std::string& projectDir, const HistoryEntry& e, std::string* error = nullptr) {
    if (projectDir.empty()) { if (error) *error = "no project is open"; return false; }
    return okayproj::WriteTextAtomic(HistoryFile(projectDir), WriteHistory(AddToHistory(LoadHistory(projectDir), e)), error);
}
/// "2026-11-19 14:03" in the computer's local time.
inline std::string NowText() {
    const std::time_t t = std::time(nullptr);
    std::tm tmv{};
#if defined(_WIN32)
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M", &tmv);
    return buf;
}
/// The *.okaybuild files in the project's BuildProfiles folder (file names only, sorted).
inline std::vector<std::string> ListProfileFiles(const std::string& projectDir) {
    namespace fs = std::filesystem;
    std::vector<std::string> out;
    std::error_code ec;
    if (projectDir.empty()) return out;
    for (const auto& e : fs::directory_iterator(fs::path(ProfileFolder(projectDir)), ec))
        if (e.is_regular_file(ec) && e.path().extension() == ".okaybuild") out.push_back(e.path().filename().string());
    std::sort(out.begin(), out.end());
    return out;
}
inline bool SaveProfileFile(const std::string& projectDir, const BuildProfile& p, std::string* error = nullptr) {
    namespace fs = std::filesystem;
    if (projectDir.empty()) { if (error) *error = "no project is open"; return false; }
    std::error_code ec;
    fs::create_directories(fs::path(ProfileFolder(projectDir)), ec);
    return okayproj::WriteTextAtomic((fs::path(ProfileFolder(projectDir)) / (ProfileFileStem(p.name) + ".okaybuild")).string(), WriteProfileFile(p), error);
}
inline bool LoadProfileFile(const std::string& projectDir, const std::string& fileName, BuildProfile& out) {
    namespace fs = std::filesystem;
    if (projectDir.empty() || fileName.find('/') != std::string::npos || fileName.find('\\') != std::string::npos || fileName.find("..") != std::string::npos) return false;
    std::string text;
    return okayproj::ReadText((fs::path(ProfileFolder(projectDir)) / fs::path(fileName)).string(), text) && ReadProfileFile(text, out);
}

}  // namespace oked::bsm
