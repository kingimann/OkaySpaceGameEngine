#pragma once
// Build Settings > Android: the decisions, with no UI and no editor globals (tests/test_build_settings.cpp runs them).
// The page (AndroidBuildPage.cpp) draws them; the build (AndroidBuild.cpp) runs platform/android's plan.
//
//   settings   the project's okay::mobile::Settings (Project Settings > Mobile: package id, versions, API levels, icon, orientations,
//              runtime permissions, signing) plus the Android build choices in BuildSettings (ABIs, extra permissions, SDK folder,
//              device) -> the app settings, signing and ABIs platform/android wants
//   tools      where the Android SDK is (the project's folder, ANDROID_SDK_ROOT, ANDROID_HOME, the download cache) and what is missing
//   buttons    whether Build / Build and Run / Debug can be pressed, and why not (in plain words)
//   download   the "Get the Android tools" command (tools/get_android_sdk.sh, or .ps1 on Windows)
#include "ProjectState.hpp"
#include "okay/Platform/MobileSettings.hpp"
#include "../platform/android/AndroidPackage.hpp"
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace oked::andr {

namespace oa = okay::android;

/// "VIBRATE; INTERNET ,CAMERA" -> {"VIBRATE", "INTERNET", "CAMERA"} (';' ',' and spaces separate; empty parts dropped).
inline std::vector<std::string> PermissionList(const char* text) {
    std::vector<std::string> out;
    std::string cur;
    for (const char* p = text;; ++p) {
        const char c = *p;
        if (c == 0 || c == ';' || c == ',' || c == ' ' || c == '\t' || c == '\n') {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
            if (c == 0) break;
        } else cur += c;
    }
    return out;
}

/// The project's orientation allow-list (okay::mobile::OrientationBits) as android:screenOrientation.
inline oa::Orientation OrientationFrom(std::uint32_t mask) {
    namespace m = okay::mobile;
    mask &= m::kOrientAll;
    if (mask == m::kOrientPortrait) return oa::Orientation::Portrait;
    if (mask == m::kOrientLandscapeLeft) return oa::Orientation::Landscape;
    if (mask == m::kOrientLandscapeRight) return oa::Orientation::ReverseLandscape;
    if (mask == m::kOrientPortraitUpsideDown) return oa::Orientation::ReversePortrait;
    if (mask == m::kOrientLandscape) return oa::Orientation::SensorLandscape;
    if (mask == (m::kOrientPortrait | m::kOrientPortraitUpsideDown)) return oa::Orientation::SensorPortrait;
    if (mask == m::kOrientAll) return oa::Orientation::FullSensor;
    if (mask == m::kOrientSensor) return oa::Orientation::Sensor;
    return oa::Orientation::Any;   // another mix: the game narrows it at run time (mobile::SetAllowedOrientations)
}

/// A valid package id from the company and the game's name: "com.<company>.<game>", lower case, only letters, digits and
/// underscores, each part starting with a letter.
inline std::string SuggestPackageId(const std::string& company, const std::string& product) {
    auto part = [](const std::string& s, const char* fallback) {
        std::string o;
        for (char c : s) {
            if (c >= 'A' && c <= 'Z') o += (char)(c - 'A' + 'a');
            else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) o += c;
            else if ((c == ' ' || c == '_' || c == '-') && !o.empty() && o.back() != '_') o += '_';
        }
        while (!o.empty() && o.back() == '_') o.pop_back();
        while (!o.empty() && !(o[0] >= 'a' && o[0] <= 'z')) o.erase(0, 1);
        return o.empty() ? std::string(fallback) : o;
    };
    return "com." + part(company, "studio") + "." + part(product, "game");
}

/// The package id the APK gets: the project's (mobile.android.packageId); when that is empty, the Player page's Identifier if
/// it is a valid Android id, else one made from the company and the game's name (what MobileSettings.hpp promises for "").
inline std::string EffectivePackageId(const BuildSettings& b, const okay::mobile::Settings& m, const std::string& productName) {
    if (!m.android.packageId.empty()) return m.android.packageId;
    if (oa::CheckPackageId(b.bundleId).empty()) return b.bundleId;
    return SuggestPackageId(b.company, productName);
}

inline oa::AppSettings AppSettingsFrom(const BuildSettings& b, const okay::mobile::Settings& m, const std::string& productName) {
    oa::AppSettings a;
    a.packageId = EffectivePackageId(b, m, productName);
    a.label = productName.empty() ? "OkaySpace Game" : productName;
    a.versionName = !m.android.versionName.empty() ? m.android.versionName : (b.version[0] ? b.version : "1.0.0");
    a.versionCode = m.android.versionCode;
    a.minSdk = std::max(m.android.minSdk, oa::kEngineMinSdk);   // the engine needs API 26 (AAudio); a lower project value is raised
    a.targetSdk = std::max(m.android.targetSdk, a.minSdk);
    a.orientation = OrientationFrom(m.orientations);
    for (int i = 0; i < (int)okay::mobile::Permission::Count; ++i)
        if (m.Requests((okay::mobile::Permission)i))
            for (const std::string& p : okay::mobile::AndroidManifestPermissions((okay::mobile::Permission)i)) a.permissions.push_back(p);
    if (m.android.internet) a.permissions.push_back("android.permission.INTERNET");   // the HTTPS seam (HttpURLConnection) needs it
    for (const std::string& p : PermissionList(b.androidPermissions)) a.permissions.push_back(p);   // the install-time extras
    a.debuggable = b.developmentBuild;   // a development build can have a debugger attached (run-as needs it)
    return a;
}

/// Release signing when the project names a keystore (MobileSettings: "" = a debug build signed with the debug key).
inline bool ReleaseSigning(const okay::mobile::Settings& m) { return !m.android.keystorePath.empty(); }

inline oa::SigningConfig SigningFrom(const okay::mobile::Settings& m, const std::string& home) {
    oa::SigningConfig s;
    s.release = ReleaseSigning(m);
    if (s.release) {
        s.keystorePath = m.android.keystorePath;
        s.keyAlias = m.android.keyAlias;
        s.storePassEnv = m.android.keystorePasswordEnv;
        s.keyPassEnv = m.android.keyPasswordEnv;
    } else {
        s.keystorePath = oa::DefaultDebugKeystore(home);
    }
    return s;
}

/// The launcher icon: the project's Android icon, else the Player page's icon ("" = none).
inline std::string IconFrom(const BuildSettings& b, const okay::mobile::Settings& m) { return !m.android.icon.empty() ? m.android.icon : std::string(b.icon); }

inline std::vector<oa::Abi> AbisFrom(const BuildSettings& b) {
    std::vector<oa::Abi> v;
    if (b.androidArm64) v.push_back(oa::Abi::Arm64);
    if (b.androidX86_64) v.push_back(oa::Abi::X86_64);
    return v;
}

/// Where the download script puts the SDK by default: <home>/android-sdk-cache (outside every project).
inline std::string DefaultSdkCache(const std::string& home) { return oa::JoinPath(home, "android-sdk-cache"); }

struct ToolsInput {
    std::string projectSdk;      // BuildSettings::androidSdk
    std::string envSdkRoot;      // ANDROID_SDK_ROOT
    std::string envAndroidHome;  // ANDROID_HOME
    std::string home;            // the person's home folder
    bool windows = false;
};
struct ToolsStatus {
    std::string root;                    // the SDK folder in use ("" = none found)
    std::string from;                    // where it came from, in words
    std::vector<std::string> missing;    // what is not there (plain words)
    bool Ready() const { return !root.empty() && missing.empty(); }
};
/// The first SDK folder that has the tools: the project's own, ANDROID_SDK_ROOT, ANDROID_HOME, then the download cache.
/// When none is complete, the first one that exists at all is reported with what it lacks.
template <class FileExists>
ToolsStatus FindTools(const ToolsInput& in, FileExists exists) {
    const std::string cache = in.home.empty() ? std::string() : oa::JoinPath(DefaultSdkCache(in.home), "sdk");
    const std::pair<std::string, const char*> places[] = {
        {in.projectSdk, "this project's Android SDK folder"}, {in.envSdkRoot, "ANDROID_SDK_ROOT"},
        {in.envAndroidHome, "ANDROID_HOME"}, {cache, "the tools downloaded by Get the Android tools"}};
    ToolsStatus first;
    for (const auto& p : places) {
        if (p.first.empty() || !exists(p.first)) continue;
        oa::SdkLayout s; s.root = p.first; s.host.windows = in.windows;
        ToolsStatus t; t.root = p.first; t.from = p.second; t.missing = oa::MissingTools(s, exists);
        if (t.missing.empty()) return t;
        if (first.root.empty()) first = t;
    }
    if (first.root.empty()) first.missing.push_back("no Android SDK was found: press Get the Android tools (about 2.5 GB), or set the SDK folder");
    return first;
}

/// The "Get the Android tools" command: the download script. `accepted`: the person pressed "I accept" under Google's
/// licence on the page (the script has no terminal there for sdkmanager's own prompt); without it the script stops at the licence.
inline oa::Command GetToolsCommand(const std::string& scriptDir, const std::string& cache, bool windows, bool accepted) {
    oa::Command c;
    if (windows) c = {"powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", oa::JoinPath(scriptDir, "get_android_sdk.ps1"), cache};
    else c = {"bash", oa::JoinPath(scriptDir, "get_android_sdk.sh"), cache};
    if (accepted) c.push_back(windows ? "-AcceptLicense" : "--accept-license");
    return c;
}

/// The prebuilt player libraries the editor ships: <editor>/android/<abi>/libokayplayer.so.
inline std::vector<std::pair<oa::Abi, std::string>> PrebuiltLibs(const std::string& editorDir, const std::vector<oa::Abi>& abis) {
    std::vector<std::pair<oa::Abi, std::string>> v;
    for (oa::Abi a : abis) v.push_back({a, oa::JoinPath(oa::JoinPath(oa::JoinPath(editorDir, "android"), oa::AbiName(a)), "libokayplayer.so")});
    return v;
}

/// What the page's buttons may do now.
struct Buttons {
    bool build = false, run = false, debug = false;
    std::string why;   // why Build is off ("" when it is on)
};
inline Buttons DecideButtons(const ToolsStatus& tools, const std::vector<std::string>& settingsProblems, bool jobRunning, bool havePlayerLib) {
    Buttons b;
    if (jobRunning) { b.why = "an Android build is running (see the log below)"; return b; }
    if (!tools.Ready()) { b.why = tools.missing.empty() ? "the Android tools are not ready" : tools.missing.front(); return b; }
    if (!settingsProblems.empty()) { b.why = settingsProblems.front(); return b; }
    if (!havePlayerLib) { b.why = "this editor has no Android player library and no engine source folder is known (set OKAY_ENGINE_SOURCE)"; return b; }
    b.build = b.run = b.debug = true;
    return b;
}

/// Every problem with the Android settings, in plain words: the project's mobile settings for Android (MobileSettings.hpp's
/// own checks), the manifest values, the ABIs and the signing (the password variables must be set on this computer).
template <class GetEnv, class FileExists>
std::vector<std::string> SettingsProblems(const BuildSettings& b, const okay::mobile::Settings& m, const std::string& productName,
                                          const std::string& home, GetEnv getenv, FileExists exists) {
    std::vector<std::string> v;
    for (const okay::mobile::Issue& i : okay::mobile::Validate(m, okay::mobile::Target::Android)) if (i.error) v.push_back(i.text);
    for (const std::string& p : oa::CheckSettings(AppSettingsFrom(b, m, productName))) v.push_back(p);
    if (AbisFrom(b).empty()) v.push_back("tick at least one kind of device: phones and tablets (arm64-v8a) or the emulator (x86_64)");
    for (const std::string& s : oa::CheckSigning(SigningFrom(m, home), getenv, exists)) v.push_back(s);
    return v;
}

} // namespace oked::andr
