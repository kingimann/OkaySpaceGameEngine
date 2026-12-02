// The project's Mobile settings: reading, writing and checking them (okay/Platform/MobileSettings.hpp). Written for this engine from
// the Android and Apple documentation listed in the header; no SDK code.
#include "okay/Platform/MobileSettings.hpp"
#include "okay/Components/UISafeArea.hpp"
#include "okay/Core/StringUtil.hpp"
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <sstream>

namespace okay::mobile {

const char* TouchControlsName(TouchControlsDefault t) {
    switch (t) {
        case TouchControlsDefault::Joystick: return "joystick";
        case TouchControlsDefault::JoystickAndButtons: return "joystick_buttons";
        case TouchControlsDefault::DPad: return "dpad";
        default: return "none";
    }
}

namespace {

// A float written so it reads back exactly.
std::string F(float v) { std::ostringstream o; o.precision(9); o << v; return o.str(); }

bool WholeNumber(const std::string& v, long long& out) {
    const std::string t = str::Trim(v);
    if (t.empty()) return false;
    char* end = nullptr;
    errno = 0;
    const long long x = std::strtoll(t.c_str(), &end, 10);
    if (errno == ERANGE || !end || *end != '\0') return false;
    out = x;
    return true;
}
bool Number(const std::string& v, float& out) {
    const std::string t = str::Trim(v);
    char* end = nullptr;
    const float x = std::strtof(t.c_str(), &end);
    if (t.empty() || !end || *end != '\0' || !std::isfinite(x)) return false;
    out = x;
    return true;
}
bool Flag(const std::string& v) { const std::string t = str::LowerAscii(str::Trim(v)); return t == "1" || t == "true" || t == "on" || t == "yes"; }
// One line: keep the text on one line (a newline in a value would start a new key).
std::string OneLine(const std::string& v) { std::string o; for (char c : v) o.push_back(c == '\n' || c == '\r' ? ' ' : c); return o; }

bool AllDigits(const std::string& s) { if (s.empty()) return false; for (char c : s) if (c < '0' || c > '9') return false; return true; }

} // namespace

bool IsValidAndroidPackageId(const std::string& id) {
    if (id.empty() || id.size() > 255) return false;
    int segments = 0;
    std::size_t start = 0;
    while (start <= id.size()) {
        std::size_t dot = id.find('.', start);
        if (dot == std::string::npos) dot = id.size();
        const std::string seg = id.substr(start, dot - start);
        if (seg.empty() || !std::isalpha((unsigned char)seg[0])) return false;
        for (char c : seg) if (!(std::isalnum((unsigned char)c) || c == '_')) return false;
        ++segments;
        start = dot + 1;
        if (dot == id.size()) break;
    }
    return segments >= 2;
}

bool IsValidIosBundleId(const std::string& id) {
    if (id.empty() || id.size() > 155 || id.front() == '.' || id.back() == '.') return false;
    for (std::size_t i = 0; i < id.size(); ++i) {
        const char c = id[i];
        if (!(std::isalnum((unsigned char)c) || c == '-' || c == '.')) return false;
        if (c == '.' && i + 1 < id.size() && id[i + 1] == '.') return false;
    }
    return id.find('.') != std::string::npos;
}

bool IsValidAppleTeamId(const std::string& id) {
    if (id.size() != 10) return false;
    for (char c : id) if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return false;
    return true;
}

bool IsValidAppleVersion(const std::string& v) {
    if (v.empty() || v.size() > 32) return false;
    int parts = 0;
    std::size_t start = 0;
    while (true) {
        std::size_t dot = v.find('.', start);
        const std::string p = v.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
        if (!AllDigits(p) || p.size() > 9) return false;
        ++parts;
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    return parts <= 3;
}

bool IsValidEnvVarName(const std::string& n) {
    if (n.empty() || n.size() > 64 || !(std::isalpha((unsigned char)n[0]) || n[0] == '_')) return false;
    for (char c : n) if (!(std::isalnum((unsigned char)c) || c == '_')) return false;
    return true;
}

std::vector<std::string> AndroidManifestPermissions(Permission p) {
    switch (p) {
        case Permission::Camera: return {"android.permission.CAMERA"};
        case Permission::Microphone: return {"android.permission.RECORD_AUDIO"};
        case Permission::Location: return {"android.permission.ACCESS_FINE_LOCATION", "android.permission.ACCESS_COARSE_LOCATION"};
        case Permission::Notifications: return {"android.permission.POST_NOTIFICATIONS"};
        case Permission::Photos: return {"android.permission.READ_MEDIA_IMAGES"};
        case Permission::Motion: return {"android.permission.ACTIVITY_RECOGNITION"};
        case Permission::Bluetooth: return {"android.permission.BLUETOOTH_CONNECT"};
        default: return {};
    }
}

const char* IosUsageKey(Permission p) {
    switch (p) {
        case Permission::Camera: return "NSCameraUsageDescription";
        case Permission::Microphone: return "NSMicrophoneUsageDescription";
        case Permission::Location: return "NSLocationWhenInUseUsageDescription";
        case Permission::Photos: return "NSPhotoLibraryUsageDescription";
        case Permission::Motion: return "NSMotionUsageDescription";
        case Permission::Bluetooth: return "NSBluetoothAlwaysUsageDescription";
        default: return "";   // Notifications: iOS asks without an Info.plist text
    }
}

// ---- writing and reading --------------------------------------------------------------------------------------------------------
std::string WriteSettings(const Settings& s) {
    std::ostringstream o;
    const Settings d;
    auto line = [&](const char* k, const std::string& v) { o << "mobile_" << k << "=" << OneLine(v) << "\n"; };
    if (s.orientations != d.orientations) line("orientations", OrientationMaskText(s.orientations));
    if (s.startOrientation != d.startOrientation) line("start_orientation", OrientationName(s.startOrientation));
    if (s.safeArea != d.safeArea) line("safe_area", s.safeArea == SafeAreaMode::Ignore ? "ignore" : "fit");
    if (s.touchControls != d.touchControls) line("touch_controls", TouchControlsName(s.touchControls));
    const PowerSettings& p = s.power; const PowerSettings& dp = d.power;
    if (p.fpsCap != dp.fpsCap) line("fps_cap", std::to_string(p.fpsCap));
    if (p.lowerQualityOnBattery != dp.lowerQualityOnBattery) line("battery_lower_quality", p.lowerQualityOnBattery ? "1" : "0");
    if (p.lowBatteryLevel != dp.lowBatteryLevel) line("battery_low_level", F(p.lowBatteryLevel));
    if (p.lowerQualityWhenHot != dp.lowerQualityWhenHot) line("hot_lower_quality", p.lowerQualityWhenHot ? "1" : "0");
    if (p.pauseRenderingWhenIdle != dp.pauseRenderingWhenIdle) line("idle_pause", p.pauseRenderingWhenIdle ? "1" : "0");
    if (p.idleSeconds != dp.idleSeconds) line("idle_seconds", F(p.idleSeconds));
    if (s.tierQuality[0] != d.tierQuality[0] || s.tierQuality[1] != d.tierQuality[1] || s.tierQuality[2] != d.tierQuality[2])
        line("tier_quality", std::to_string(s.tierQuality[0]) + "," + std::to_string(s.tierQuality[1]) + "," + std::to_string(s.tierQuality[2]));
    if (s.permissions != d.permissions) {
        std::string list;
        for (int i = 0; i < (int)Permission::Count; ++i) if (s.Requests((Permission)i)) { if (!list.empty()) list += ','; list += PermissionName((Permission)i); }
        line("permissions", list);
    }
    const AndroidSettings& a = s.android; const AndroidSettings& da = d.android;
    if (a.packageId != da.packageId) line("android_package", a.packageId);
    if (a.versionCode != da.versionCode) line("android_version_code", std::to_string(a.versionCode));
    if (a.versionName != da.versionName) line("android_version_name", a.versionName);
    if (a.minSdk != da.minSdk) line("android_min_sdk", std::to_string(a.minSdk));
    if (a.targetSdk != da.targetSdk) line("android_target_sdk", std::to_string(a.targetSdk));
    if (a.icon != da.icon) line("android_icon", a.icon);
    if (a.keystorePath != da.keystorePath) line("android_keystore", a.keystorePath);
    if (a.keyAlias != da.keyAlias) line("android_key_alias", a.keyAlias);
    if (a.keystorePasswordEnv != da.keystorePasswordEnv) line("android_keystore_pass_env", a.keystorePasswordEnv);
    if (a.keyPasswordEnv != da.keyPasswordEnv) line("android_key_pass_env", a.keyPasswordEnv);
    if (a.internet != da.internet) line("android_internet", a.internet ? "1" : "0");
    const IosSettings& i = s.ios; const IosSettings& di = d.ios;
    if (i.bundleId != di.bundleId) line("ios_bundle", i.bundleId);
    if (i.teamId != di.teamId) line("ios_team", i.teamId);
    if (i.version != di.version) line("ios_version", i.version);
    if (i.build != di.build) line("ios_build", i.build);
    if (i.deploymentTarget != di.deploymentTarget) line("ios_target", i.deploymentTarget);
    for (int k = 0; k < (int)Permission::Count; ++k)
        if (i.usage[k] != di.usage[k]) line((std::string("ios_usage_") + PermissionName((Permission)k)).c_str(), i.usage[k]);
    if (i.icon != di.icon) line("ios_icon", i.icon);
    if (i.launchColor != di.launchColor) line("ios_launch_color", i.launchColor);
    if (i.signing != di.signing) line("ios_signing", i.signing == IosSigning::Manual ? "manual" : "automatic");
    if (i.profileName != di.profileName) line("ios_profile", i.profileName);
    return o.str();
}

std::string WriteRuntimeSettings(const Settings& s) {
    Settings r = s;
    r.android = AndroidSettings{};
    IosSettings ios;
    for (int k = 0; k < (int)Permission::Count; ++k) ios.usage[k] = s.ios.usage[k];
    r.ios = ios;
    return WriteSettings(r);
}

bool ApplySettingLine(Settings& s, const std::string& key, const std::string& value, std::string* warning) {
    if (key.compare(0, 7, "mobile_") != 0) return false;
    const std::string k = key.substr(7);
    const std::string v = str::Trim(value);
    auto warn = [&](const std::string& what) { if (warning) *warning = key + "=" + value + ": " + what; };
    auto whole = [&](int& dst, long long lo, long long hi) {
        long long x = 0;
        if (!WholeNumber(v, x)) { warn("not a whole number, kept " + std::to_string(dst)); return; }
        if (x < lo || x > hi) { x = x < lo ? lo : hi; warn("out of range " + std::to_string(lo) + ".." + std::to_string(hi) + ", clamped"); }
        dst = (int)x;
    };
    auto real = [&](float& dst, float lo, float hi) {
        float x = 0;
        if (!Number(v, x)) { warn("not a number, kept the old value"); return; }
        if (x < lo || x > hi) { x = x < lo ? lo : hi; warn("out of range, clamped"); }
        dst = x;
    };
    // A password never belongs in a project or a game file (CLAUDE.md rule 15): refuse it and say where it goes instead.
    if (str::LowerAscii(k).find("password") != std::string::npos) {
        warn("passwords are not stored in project files; set the environment variable the signing settings name instead");
        return true;
    }
    if (k == "orientations") {
        const std::uint32_t m = ParseOrientationMask(v);
        if (m) s.orientations = m; else warn("no orientation names in it, kept " + OrientationMaskText(s.orientations));
    } else if (k == "start_orientation") {
        Orientation o; if (ParseOrientation(v, o)) s.startOrientation = o; else warn("not an orientation");
    } else if (k == "safe_area") {
        const std::string t = str::LowerAscii(v);
        if (t == "fit") s.safeArea = SafeAreaMode::Fit; else if (t == "ignore") s.safeArea = SafeAreaMode::Ignore; else warn("use fit or ignore");
    } else if (k == "touch_controls") {
        const std::string t = str::LowerAscii(v);
        bool ok = false;
        for (int i = 0; i <= 3; ++i) if (t == TouchControlsName((TouchControlsDefault)i)) { s.touchControls = (TouchControlsDefault)i; ok = true; }
        if (!ok) warn("use none, joystick, joystick_buttons or dpad");
    } else if (k == "fps_cap") {
        long long x = 0;
        if (WholeNumber(v, x) && (x == 0 || x == 30 || x == 60)) s.power.fpsCap = (int)x; else warn("use 30, 60 or 0 (uncapped)");
    } else if (k == "battery_lower_quality") s.power.lowerQualityOnBattery = Flag(v);
    else if (k == "battery_low_level") real(s.power.lowBatteryLevel, 0.0f, 1.0f);
    else if (k == "hot_lower_quality") s.power.lowerQualityWhenHot = Flag(v);
    else if (k == "idle_pause") s.power.pauseRenderingWhenIdle = Flag(v);
    else if (k == "idle_seconds") real(s.power.idleSeconds, 5.0f, 600.0f);
    else if (k == "tier_quality") {
        int q[3]; int n = 0; bool ok = true;
        for (const std::string& part : str::SplitTrimmed(v, ',')) {
            long long x = 0;
            if (n >= 3 || !WholeNumber(part, x) || x < 0 || x > 2) { ok = false; break; }
            q[n++] = (int)x;
        }
        if (ok && n == 3) { s.tierQuality[0] = q[0]; s.tierQuality[1] = q[1]; s.tierQuality[2] = q[2]; }
        else warn("three levels 0..2 for Low, Medium and High, like 0,1,2");
    } else if (k == "permissions") {
        s.permissions = 0;
        for (const std::string& part : str::SplitTrimmed(v, ',')) {
            Permission p; if (ParsePermission(part, p)) s.SetRequest(p, true); else warn("\"" + part + "\" is not a permission, skipped");
        }
    }
    else if (k == "android_package") s.android.packageId = v;
    else if (k == "android_version_code") whole(s.android.versionCode, 1, 2100000000);
    else if (k == "android_version_name") s.android.versionName = v;
    else if (k == "android_min_sdk") whole(s.android.minSdk, 21, 99);
    else if (k == "android_target_sdk") whole(s.android.targetSdk, 21, 99);
    else if (k == "android_icon") s.android.icon = v;
    else if (k == "android_keystore") s.android.keystorePath = v;
    else if (k == "android_key_alias") s.android.keyAlias = v;
    else if (k == "android_keystore_pass_env") { if (IsValidEnvVarName(v)) s.android.keystorePasswordEnv = v; else warn("not an environment variable name"); }
    else if (k == "android_internet") s.android.internet = Flag(v);
    else if (k == "android_key_pass_env") { if (IsValidEnvVarName(v)) s.android.keyPasswordEnv = v; else warn("not an environment variable name"); }
    else if (k == "ios_bundle") s.ios.bundleId = v;
    else if (k == "ios_team") s.ios.teamId = v;
    else if (k == "ios_version") s.ios.version = v;
    else if (k == "ios_build") s.ios.build = v;
    else if (k == "ios_target") s.ios.deploymentTarget = v;
    else if (k.compare(0, 10, "ios_usage_") == 0) {
        Permission p; if (ParsePermission(k.substr(10), p)) s.ios.usage[(int)p] = value; else return false;
    }
    else if (k == "ios_icon") s.ios.icon = v;
    else if (k == "ios_launch_color") s.ios.launchColor = v;
    else if (k == "ios_signing") {
        const std::string t = str::LowerAscii(v);
        if (t == "manual") s.ios.signing = IosSigning::Manual; else if (t == "automatic") s.ios.signing = IosSigning::Automatic; else warn("use automatic or manual");
    }
    else if (k == "ios_profile") s.ios.profileName = v;
    else return false;
    return true;
}

// ---- checking -------------------------------------------------------------------------------------------------------------------
std::vector<Issue> Validate(const Settings& s, Target target) {
    std::vector<Issue> out;
    auto err = [&](const std::string& f, const std::string& t) { out.push_back(Issue{true, f, t}); };
    auto warnI = [&](const std::string& f, const std::string& t) { out.push_back(Issue{false, f, t}); };

    if (!(s.orientations & kOrientAll)) err("orientations", "Allow at least one screen orientation.");
    else if (!(s.orientations & OrientationBit(s.startOrientation)))
        warnI("startOrientation", std::string("The game starts in ") + OrientationName(s.startOrientation) + ", which is not in the allowed orientations; it will start in the first allowed one.");
    for (int t = 0; t < 3; ++t)
        if (s.tierQuality[t] < 0 || s.tierQuality[t] > 2) err("tierQuality", "Each tier's quality must be 0 (Low), 1 (Medium) or 2 (High).");
    if (s.tierQuality[0] > s.tierQuality[1] || s.tierQuality[1] > s.tierQuality[2])
        warnI("tierQuality", "A slower tier has a higher quality than a faster one; phones in it may run slowly.");
    if (s.power.fpsCap != 0 && s.power.fpsCap != 30 && s.power.fpsCap != 60) err("power.fpsCap", "The frame cap must be 30, 60 or 0 (uncapped).");

    const bool android = target == Target::Any || target == Target::Android;
    const bool ios = target == Target::Any || target == Target::Ios;
    if (android) {
        const AndroidSettings& a = s.android;
        if (!a.packageId.empty() && !IsValidAndroidPackageId(a.packageId))
            err("android.packageId", "The Android package id \"" + a.packageId + "\" is not valid: use at least two parts separated by dots, each starting with a letter and using only letters, digits and underscores (like com.company.game).");
        if (a.versionCode < 1 || a.versionCode > 2100000000) err("android.versionCode", "The Android version code must be a whole number from 1 to 2100000000.");
        if (a.minSdk < 21) err("android.minSdk", "The lowest Android version must be API level 21 or newer (the engine needs OpenGL ES 3.0).");
        if (a.targetSdk < a.minSdk) err("android.targetSdk", "The target Android version must not be lower than the minimum one.");
        else if (a.targetSdk < 35) warnI("android.targetSdk", "Google Play asks new apps and updates to target Android 15 (API level 35) or newer.");
        if (!a.keystorePath.empty() && a.keyAlias.empty()) err("android.keyAlias", "A release keystore is set but the key alias is empty: name the key to sign with.");
        if (!IsValidEnvVarName(a.keystorePasswordEnv) || !IsValidEnvVarName(a.keyPasswordEnv))
            err("android.passwordEnv", "The signing password variables must be environment variable names (letters, digits and underscores).");
        if (s.Requests(Permission::Notifications) && a.minSdk < 33)
            warnI("android.permissions", "Android asks for notifications only on Android 13 (API 33) and newer; older phones allow them without asking.");
    }
    if (ios) {
        const IosSettings& i = s.ios;
        if (!i.bundleId.empty() && !IsValidIosBundleId(i.bundleId))
            err("ios.bundleId", "The iOS bundle id \"" + i.bundleId + "\" is not valid: use letters, digits, hyphens and dots, with at least one dot (like com.company.game).");
        if (!i.teamId.empty() && !IsValidAppleTeamId(i.teamId)) err("ios.teamId", "The Apple Team ID must be 10 capital letters and digits (it is on the Apple Developer membership page).");
        if (!IsValidAppleVersion(i.version)) err("ios.version", "The iOS version must be up to three whole numbers separated by dots, like 1.2.3.");
        if (!IsValidAppleVersion(i.build)) err("ios.build", "The iOS build number must be up to three whole numbers separated by dots, like 42.");
        if (!IsValidAppleVersion(i.deploymentTarget)) err("ios.deploymentTarget", "The lowest iOS version must look like 15.0.");
        else if (std::atoi(i.deploymentTarget.c_str()) < 13) warnI("ios.deploymentTarget", "iOS versions before 13 are not tested with the engine.");
        for (int k = 0; k < (int)Permission::Count; ++k) {
            const Permission p = (Permission)k;
            if (!s.Requests(p) || IosUsageKey(p)[0] == '\0') continue;
            if (str::Trim(i.usage[k]).empty())
                err(std::string("ios.usage.") + PermissionName(p),
                    std::string("The game asks for ") + PermissionName(p) + " but has no text saying why (" + IosUsageKey(p) +
                    "): iOS ends an app that asks without one, and the App Store refuses it. Write one sentence for the player.");
        }
        const std::string& c = i.launchColor;
        bool hex = c.size() == 7 && c[0] == '#';
        for (std::size_t n = 1; hex && n < c.size(); ++n) hex = std::isxdigit((unsigned char)c[n]) != 0;
        if (!hex) err("ios.launchColor", "The launch screen colour must be #RRGGBB, like #000000.");
        if (i.signing == IosSigning::Manual && str::Trim(i.profileName).empty())
            err("ios.profileName", "Manual signing needs the name of a provisioning profile.");
    }
    return out;
}

bool HasErrors(const std::vector<Issue>& issues) { for (const Issue& i : issues) if (i.error) return true; return false; }

void ApplyAtStart(const Settings& s) {
    SetAllowedOrientations(s.orientations);
    for (int k = 0; k < (int)Permission::Count; ++k) SetRationaleText((Permission)k, s.ios.usage[k]);
    if (s.safeArea == SafeAreaMode::Ignore) UISafeInsets() = UISafeInsetFractions{};
}

} // namespace okay::mobile
