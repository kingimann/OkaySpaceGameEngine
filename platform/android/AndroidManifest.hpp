#pragma once
// The Android app's settings and its AndroidManifest.xml, as pure functions (tested on Linux).
//
// Written by us from Google's documentation of the app manifest (<manifest package versionCode versionName>, <uses-sdk>,
// <uses-permission>, <uses-feature android:glEsVersion>, <application android:hasCode>, <activity> with
// android.app.NativeActivity and its android.app.lib_name meta-data, android:screenOrientation, android:configChanges),
// of the application id rules (Configure the app module: "at least two segments, each starting with a letter, only
// letters, digits and underscores") and of versionCode (a positive integer, at most 2100000000).
//
// The project's values come from okay::mobile::Settings (okay/Platform/MobileSettings.hpp, Project Settings > Mobile);
// editor/AndroidBuildModel.hpp's AppSettingsFrom fills this struct from them. This struct is only what the manifest writer needs.
#include "okay/Core/StringUtil.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace okay::android {

enum class Orientation { Any, Landscape, Portrait, SensorLandscape, SensorPortrait, ReverseLandscape, ReversePortrait, FullSensor, Sensor };

inline const char* OrientationName(Orientation o) {   // the android:screenOrientation value
    switch (o) {
    case Orientation::Landscape: return "landscape";
    case Orientation::Portrait: return "portrait";
    case Orientation::SensorLandscape: return "sensorLandscape";
    case Orientation::SensorPortrait: return "sensorPortrait";
    case Orientation::ReverseLandscape: return "reverseLandscape";
    case Orientation::ReversePortrait: return "reversePortrait";
    case Orientation::FullSensor: return "fullSensor";
    case Orientation::Sensor: return "sensor";
    default: return "unspecified";
    }
}
inline bool ParseOrientation(const std::string& s, Orientation& o) {
    if (s == "any" || s == "unspecified" || s.empty()) { o = Orientation::Any; return true; }
    if (s == "landscape") { o = Orientation::Landscape; return true; }
    if (s == "portrait") { o = Orientation::Portrait; return true; }
    if (s == "sensorLandscape" || s == "sensor-landscape") { o = Orientation::SensorLandscape; return true; }
    if (s == "sensorPortrait" || s == "sensor-portrait") { o = Orientation::SensorPortrait; return true; }
    if (s == "reverseLandscape") { o = Orientation::ReverseLandscape; return true; }
    if (s == "reversePortrait") { o = Orientation::ReversePortrait; return true; }
    if (s == "fullSensor") { o = Orientation::FullSensor; return true; }
    if (s == "sensor") { o = Orientation::Sensor; return true; }
    return false;
}

/// The lowest API level the engine runs on: AAudio and the NDK's libaaudio came with Android 8.0 (API 26).
constexpr int kEngineMinSdk = 26;

struct AppSettings {
    std::string packageId = "com.example.game";   // the application id
    std::string label = "OkaySpace Game";          // the name under the icon
    std::string versionName = "1.0.0";
    int versionCode = 0;                            // 0 = worked out from versionName (VersionCodeFor)
    int minSdk = 26;                                // Android 8.0: AAudio and EGL 1.4 / GLES 3.0 everywhere
    int targetSdk = 34;
    Orientation orientation = Orientation::SensorLandscape;
    std::vector<std::string> permissions;           // short names ("VIBRATE") or full ones ("android.permission.VIBRATE")
    bool debuggable = false;
    std::string libName = "okayplayer";             // lib<libName>.so holds ANativeActivity_onCreate
    std::string iconResource;                       // "@mipmap/ic_launcher" when the package has an icon, else empty
};

/// The application id rules: two or more dot-separated parts, each starting with a letter and holding only letters,
/// digits and underscores; at most 255 characters. Returns "" when valid, else the reason in plain words.
inline std::string CheckPackageId(const std::string& id) {
    if (id.empty()) return "the package id is empty";
    if (id.size() > 255) return "the package id is longer than 255 characters";
    int parts = 0;
    size_t start = 0;
    for (;;) {
        const size_t dot = id.find('.', start);
        const std::string part = id.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
        if (part.empty()) return "the package id has an empty part (two dots, or a dot at the start or end)";
        const char c0 = part[0];
        if (!((c0 >= 'a' && c0 <= 'z') || (c0 >= 'A' && c0 <= 'Z')))
            return "each part of the package id must start with a letter (\"" + part + "\" does not)";
        for (char c : part)
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'))
                return "the package id may only hold letters, digits, underscores and dots (\"" + part + "\")";
        ++parts;
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    if (parts < 2) return "the package id needs at least two parts, like com.studio.game";
    return std::string();
}

constexpr int kMaxVersionCode = 2100000000;   // Google Play's limit

/// "major.minor.patch" to a versionCode: major * 10000 + minor * 100 + patch (each part clamped: minor and patch 0..99),
/// so 1.2.3 -> 10203 and every later version gets a larger code. A part that is not a number counts as 0. At least 1.
inline int VersionCodeFor(const std::string& versionName) {
    long long parts[3] = {0, 0, 0};
    int i = 0;
    long long cur = 0;
    bool any = false;
    for (size_t k = 0; k <= versionName.size() && i < 3; ++k) {
        const char c = k < versionName.size() ? versionName[k] : '.';
        if (c >= '0' && c <= '9') { if (cur < 1000000) cur = cur * 10 + (c - '0'); any = true; }
        else if (c == '.') { parts[i++] = cur; cur = 0; }
        else { parts[i++] = cur; cur = 0; while (k + 1 < versionName.size() && versionName[k + 1] != '.') ++k; ++k; }
    }
    if (parts[1] > 99) parts[1] = 99;
    if (parts[2] > 99) parts[2] = 99;
    long long code = parts[0] * 10000 + parts[1] * 100 + parts[2];
    if (code > kMaxVersionCode) code = kMaxVersionCode;
    if (code < 1 || !any) code = 1;
    return (int)code;
}

inline int EffectiveVersionCode(const AppSettings& s) { return s.versionCode > 0 ? s.versionCode : VersionCodeFor(s.versionName); }

/// "VIBRATE" -> "android.permission.VIBRATE"; a name with a dot is kept as it is.
inline std::string FullPermission(const std::string& p) {
    return p.find('.') == std::string::npos ? "android.permission." + p : p;
}

/// Every problem with the settings, in plain words (empty = fine).
inline std::vector<std::string> CheckSettings(const AppSettings& s) {
    std::vector<std::string> out;
    const std::string pid = CheckPackageId(s.packageId);
    if (!pid.empty()) out.push_back(pid);
    if (s.label.empty()) out.push_back("the app name is empty");
    if (s.versionCode < 0 || s.versionCode > kMaxVersionCode) out.push_back("the version code must be between 1 and 2100000000");
    if (s.minSdk < kEngineMinSdk) out.push_back("the lowest Android version must be API 26 (Android 8.0) or later: the engine needs AAudio and OpenGL ES 3");
    if (s.targetSdk < s.minSdk) out.push_back("the target Android version is lower than the lowest one");
    if (s.libName.empty()) out.push_back("the native library name is empty");
    for (const std::string& p : s.permissions)
        for (char c : p)
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.')) {
                out.push_back("the permission \"" + p + "\" has a character that is not allowed");
                break;
            }
    return out;
}

using okay::str::XmlEscape;   // okay/Core/StringUtil.hpp (shared with the Xbox manifest)

/// AndroidManifest.xml for a NativeActivity game with no Java code (android:hasCode="false").
inline std::string ManifestXml(const AppSettings& s) {
    std::string x;
    x += "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n";
    x += "<manifest xmlns:android=\"http://schemas.android.com/apk/res/android\"\n";
    x += "    package=\"" + XmlEscape(s.packageId) + "\"\n";
    x += "    android:versionCode=\"" + std::to_string(EffectiveVersionCode(s)) + "\"\n";
    x += "    android:versionName=\"" + XmlEscape(s.versionName) + "\">\n";
    x += "    <uses-sdk android:minSdkVersion=\"" + std::to_string(s.minSdk) + "\" android:targetSdkVersion=\"" + std::to_string(s.targetSdk) + "\" />\n";
    x += "    <uses-feature android:glEsVersion=\"0x00030000\" android:required=\"true\" />\n";
    x += "    <uses-feature android:name=\"android.hardware.touchscreen\" android:required=\"false\" />\n";
    x += "    <uses-feature android:name=\"android.hardware.gamepad\" android:required=\"false\" />\n";
    std::vector<std::string> seen;
    for (const std::string& p : s.permissions) {
        const std::string full = FullPermission(p);
        bool dup = false;
        for (const std::string& q : seen) if (q == full) dup = true;
        if (dup) continue;
        seen.push_back(full);
        x += "    <uses-permission android:name=\"" + XmlEscape(full) + "\" />\n";
    }
    x += "    <application android:label=\"" + XmlEscape(s.label) + "\" android:hasCode=\"false\"";
    if (!s.iconResource.empty()) x += " android:icon=\"" + XmlEscape(s.iconResource) + "\"";
    if (s.debuggable) x += " android:debuggable=\"true\"";
    x += " android:extractNativeLibs=\"true\">\n";
    x += "        <activity android:name=\"android.app.NativeActivity\"\n";
    x += "            android:label=\"" + XmlEscape(s.label) + "\"\n";
    x += "            android:exported=\"true\"\n";
    x += "            android:screenOrientation=\"" + std::string(OrientationName(s.orientation)) + "\"\n";
    x += "            android:configChanges=\"orientation|screenSize|screenLayout|keyboardHidden|keyboard|navigation|uiMode|density\"\n";
    x += "            android:theme=\"@android:style/Theme.NoTitleBar.Fullscreen\">\n";
    x += "            <meta-data android:name=\"android.app.lib_name\" android:value=\"" + XmlEscape(s.libName) + "\" />\n";
    x += "            <intent-filter>\n";
    x += "                <action android:name=\"android.intent.action.MAIN\" />\n";
    x += "                <category android:name=\"android.intent.category.LAUNCHER\" />\n";
    x += "            </intent-filter>\n";
    x += "        </activity>\n";
    x += "    </application>\n";
    x += "</manifest>\n";
    return x;
}

} // namespace okay::android
