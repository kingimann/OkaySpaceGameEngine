#pragma once
// Info.plist text from a game's iOS settings. A STRING GENERATOR ONLY: nothing here builds, signs, packages or exports an
// app (the owner, 2026-11-30: no iOS export). It gives a future Xcode build the exact plist the engine's iOS code expects
// (the scene delegate class names in app/, the usage strings each permission needs, the orientations the game allows).
// Pure C++ (no Apple headers), compiled and tested on Linux.
//
// Written from Apple's "Information Property List" key reference (CFBundle*, LSRequiresIPhoneOS, MinimumOSVersion,
// UIRequiredDeviceCapabilities, UISupportedInterfaceOrientations(~ipad), UIStatusBarHidden,
// UIViewControllerBasedStatusBarAppearance, UIRequiresFullScreen, UILaunchScreen (UIColorName), UIApplicationSceneManifest,
// UIBackgroundModes, GCSupportsControllerUserInteraction, GCSupportedGameControllers, NS*UsageDescription), the property list
// XML format (the PLIST 1.0 DTD), and the asset catalog "Contents.json" colour set format. No other project's code.
#include "IosDisplay.hpp"
#include "IosPermissions.hpp"

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace okay::ios {

/// The game's iOS settings (the project settings' iOS fields; the mobile settings on another helper's branch carry the same
/// values once merged). Team id is a signing setting, not an Info.plist key: it is kept for a future build and not written.
struct IosAppSettings {
    std::string bundleId = "com.example.game";
    std::string displayName = "Game";
    std::string executable = "OkayGame";
    std::string version = "1.0.0";        // CFBundleShortVersionString: up to three dot-separated numbers
    std::string build = "1";              // CFBundleVersion
    std::string minimumOS = "15.0";
    std::string developmentRegion = "en";
    std::string teamId;                   // ten characters from the developer account (signing only)
    std::uint8_t orientations = kAllowPortrait | kAllowLandscape;      // IosDisplay.hpp bits (iPhone)
    std::uint8_t orientationsIpad = kAllowAll;                         // iPad
    bool statusBarHidden = true;
    bool requiresFullScreen = true;       // no iPad split view (a game wants the whole screen)
    float launchColor[3] = {0.0f, 0.0f, 0.0f};   // the launch screen's background (0..1 sRGB)
    bool backgroundAudio = false;         // keep playing audio in the background (UIBackgroundModes audio)
    bool gamepads = true;                 // GCSupportedGameControllers: extended gamepad
    /// Usage strings shown in the system prompt, one per permission the game asks for (empty = the game never asks).
    std::string usage[(int)Permission::Count];
};

/// The names the app/ code uses (the scene delegate class, the launch colour in the asset catalog).
constexpr const char* kSceneDelegateClass = "OkaySceneDelegate";
constexpr const char* kLaunchColorName = "LaunchBackground";

/// Problems that would make the plist wrong or the app crash; empty when fine.
inline std::vector<std::string> CheckSettings(const IosAppSettings& s) {
    std::vector<std::string> err;
    auto okId = [](const std::string& id) {
        if (id.empty() || id.front() == '.' || id.back() == '.' || id.find('.') == std::string::npos) return false;
        for (char c : id) if (!(std::isalnum((unsigned char)c) || c == '-' || c == '.')) return false;
        return id.find("..") == std::string::npos;
    };
    auto okVersion = [](const std::string& v, int maxParts) {
        if (v.empty()) return false;
        int parts = 1; bool digit = false;
        for (char c : v) {
            if (c == '.') { if (!digit) return false; ++parts; digit = false; }
            else if (c >= '0' && c <= '9') digit = true;
            else return false;
        }
        return digit && parts <= maxParts;
    };
    if (!okId(s.bundleId)) err.push_back("bundle id '" + s.bundleId + "' is not reverse-DNS (letters, digits, '-' and '.', like com.studio.game)");
    if (s.displayName.empty()) err.push_back("the display name is empty");
    if (s.executable.empty() || s.executable.find('/') != std::string::npos) err.push_back("the executable name is empty or has a '/'");
    if (!okVersion(s.version, 3)) err.push_back("version '" + s.version + "' is not up to three dot-separated numbers");
    if (!okVersion(s.build, 3)) err.push_back("build '" + s.build + "' is not up to three dot-separated numbers");
    if (!okVersion(s.minimumOS, 3)) err.push_back("minimum iOS '" + s.minimumOS + "' is not a version number");
    if ((s.orientations & kAllowAll) == 0) err.push_back("no iPhone orientation is allowed");
    if ((s.orientationsIpad & kAllowAll) == 0) err.push_back("no iPad orientation is allowed");
    if (!s.teamId.empty() && s.teamId.size() != 10) err.push_back("team id should be 10 characters");
    if (!s.usage[(int)Permission::LocationAlways].empty() && s.usage[(int)Permission::Location].empty())
        err.push_back("Location Always needs the when-in-use usage string too");
    return err;
}

inline std::string PlistEscape(const std::string& s) {
    std::string o;
    for (char c : s) {
        switch (c) {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            case '"': o += "&quot;"; break;
            default:
                if ((unsigned char)c < 0x20 && c != '\n' && c != '\t') break;   // XML 1.0 forbids other control characters
                o += c;
        }
    }
    return o;
}

/// The orientation constants for the bits, in a fixed order.
inline std::vector<std::string> OrientationKeys(std::uint8_t bits) {
    std::vector<std::string> v;
    if (bits & kAllowPortrait) v.push_back("UIInterfaceOrientationPortrait");
    if (bits & kAllowPortraitUpsideDown) v.push_back("UIInterfaceOrientationPortraitUpsideDown");
    if (bits & kAllowLandscapeLeft) v.push_back("UIInterfaceOrientationLandscapeLeft");
    if (bits & kAllowLandscapeRight) v.push_back("UIInterfaceOrientationLandscapeRight");
    return v;
}

/// The Info.plist XML (UTF-8, tabs, keys in a fixed order so the text is stable).
inline std::string MakeInfoPlist(const IosAppSettings& s) {
    std::string o;
    auto key = [&](const std::string& k, int ind) { o += std::string((std::size_t)ind, '\t') + "<key>" + PlistEscape(k) + "</key>\n"; };
    auto str = [&](const std::string& k, const std::string& v, int ind) {
        key(k, ind); o += std::string((std::size_t)ind, '\t') + "<string>" + PlistEscape(v) + "</string>\n";
    };
    auto boolean = [&](const std::string& k, bool v, int ind) { key(k, ind); o += std::string((std::size_t)ind, '\t') + (v ? "<true/>\n" : "<false/>\n"); };
    auto strArray = [&](const std::string& k, const std::vector<std::string>& v, int ind) {
        key(k, ind);
        const std::string pad((std::size_t)ind, '\t');
        o += pad + "<array>\n";
        for (const std::string& e : v) o += pad + "\t<string>" + PlistEscape(e) + "</string>\n";
        o += pad + "</array>\n";
    };
    o += "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
         "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
         "<plist version=\"1.0\">\n<dict>\n";
    str("CFBundleDevelopmentRegion", s.developmentRegion, 1);
    str("CFBundleDisplayName", s.displayName, 1);
    str("CFBundleExecutable", s.executable, 1);
    str("CFBundleIdentifier", s.bundleId, 1);
    str("CFBundleInfoDictionaryVersion", "6.0", 1);
    str("CFBundleName", s.displayName, 1);
    str("CFBundlePackageType", "APPL", 1);
    str("CFBundleShortVersionString", s.version, 1);
    str("CFBundleVersion", s.build, 1);
    if (s.gamepads) {
        boolean("GCSupportsControllerUserInteraction", true, 1);
        key("GCSupportedGameControllers", 1);
        o += "\t<array>\n\t\t<dict>\n\t\t\t<key>ProfileName</key>\n\t\t\t<string>ExtendedGamepad</string>\n\t\t</dict>\n\t</array>\n";
    }
    boolean("LSRequiresIPhoneOS", true, 1);
    str("MinimumOSVersion", s.minimumOS, 1);
    for (int i = 0; i < (int)Permission::Count; ++i) {
        const char* k = UsageKey((Permission)i);
        if (k[0] && !s.usage[i].empty()) str(k, s.usage[i], 1);
    }
    // UIApplicationSceneManifest: one window scene whose delegate is app/IosAppDelegate.mm's OkaySceneDelegate.
    key("UIApplicationSceneManifest", 1);
    o += "\t<dict>\n";
    boolean("UIApplicationSupportsMultipleScenes", false, 2);
    key("UISceneConfigurations", 2);
    o += "\t\t<dict>\n";
    key("UIWindowSceneSessionRoleApplication", 3);
    o += "\t\t\t<array>\n\t\t\t\t<dict>\n";
    str("UISceneConfigurationName", "Default Configuration", 5);
    str("UISceneDelegateClassName", kSceneDelegateClass, 5);
    o += "\t\t\t\t</dict>\n\t\t\t</array>\n\t\t</dict>\n\t</dict>\n";
    if (s.backgroundAudio) strArray("UIBackgroundModes", {"audio"}, 1);
    key("UILaunchScreen", 1);
    o += "\t<dict>\n";
    str("UIColorName", kLaunchColorName, 2);
    o += "\t</dict>\n";
    strArray("UIRequiredDeviceCapabilities", {"arm64", "metal"}, 1);
    boolean("UIRequiresFullScreen", s.requiresFullScreen, 1);
    boolean("UIStatusBarHidden", s.statusBarHidden, 1);
    strArray("UISupportedInterfaceOrientations", OrientationKeys(s.orientations), 1);
    strArray("UISupportedInterfaceOrientations~ipad", OrientationKeys(s.orientationsIpad), 1);
    boolean("UIViewControllerBasedStatusBarAppearance", false, 1);
    o += "</dict>\n</plist>\n";
    return o;
}

/// The asset catalog colour set (LaunchBackground.colorset/Contents.json) the launch screen's UIColorName names.
inline std::string LaunchColorSetJson(const IosAppSettings& s) {
    auto c = [](float v) {
        if (!(v > 0.0f)) v = 0.0f;
        if (v > 1.0f) v = 1.0f;
        char b[16]; std::snprintf(b, sizeof b, "%.3f", (double)v); return std::string(b);
    };
    return "{\n"
           "  \"colors\" : [\n"
           "    {\n"
           "      \"color\" : {\n"
           "        \"color-space\" : \"srgb\",\n"
           "        \"components\" : {\n"
           "          \"alpha\" : \"1.000\",\n"
           "          \"blue\" : \"" + c(s.launchColor[2]) + "\",\n"
           "          \"green\" : \"" + c(s.launchColor[1]) + "\",\n"
           "          \"red\" : \"" + c(s.launchColor[0]) + "\"\n"
           "        }\n"
           "      },\n"
           "      \"idiom\" : \"universal\"\n"
           "    }\n"
           "  ],\n"
           "  \"info\" : {\n"
           "    \"author\" : \"xcode\",\n"
           "    \"version\" : 1\n"
           "  }\n"
           "}\n";
}

} // namespace okay::ios
