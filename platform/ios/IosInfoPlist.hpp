#pragma once
// Info.plist text from a game's Mobile settings (okay::mobile::Settings, Platform/MobileSettings.hpp: bundle id, version,
// build, deployment target, usage texts, launch colour, orientations, the permissions the game asks for). A string generator:
// the IPA packer (IosPackage.hpp, tool/okay_ipa.cpp) writes it into the .app it builds. It holds what the engine's iOS code
// expects (the scene delegate class in app/, a usage text for each permission asked for, the allowed orientations). Pure C++
// (no Apple headers), compiled and tested on Linux.
//
// The settings' own checks are mobile::Validate(s, Target::Ios); PlistApp holds the few plist facts that are not Mobile
// settings (the name shown under the icon, the executable, status bar, full screen, background audio, controllers).
//
// Written from Apple's "Information Property List" key reference (CFBundle*, LSRequiresIPhoneOS, MinimumOSVersion,
// UIRequiredDeviceCapabilities, UISupportedInterfaceOrientations(~ipad), UIStatusBarHidden,
// UIViewControllerBasedStatusBarAppearance, UIRequiresFullScreen, UILaunchScreen (UIColorName), UIUserInterfaceStyle, UIApplicationSceneManifest,
// CFBundleIcons (CFBundlePrimaryIcon, CFBundleIconFiles), CFBundleSupportedPlatforms, UIDeviceFamily,
// UIBackgroundModes, GCSupportsControllerUserInteraction, GCSupportedGameControllers, NS*UsageDescription), the property list
// XML format (the PLIST 1.0 DTD) and the asset catalog colour set format.
#include "okay/Core/StringUtil.hpp"   // okay::str::XmlEscape (shared with the Xbox and Android manifests)
#include "okay/Math/ColorSpace.hpp"
#include "okay/Platform/Mobile.hpp"
#include "okay/Platform/MobileSettings.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace okay::ios {

/// The plist facts that are not Mobile settings.
struct PlistApp {
    std::string displayName = "Game";     // CFBundleDisplayName / CFBundleName (the project's product name)
    std::string executable = "OkayGame";
    std::string developmentRegion = "en";
    bool statusBarHidden = true;
    bool requiresFullScreen = true;       // no iPad split view
    bool backgroundAudio = false;         // UIBackgroundModes audio
    bool gamepads = true;                 // GCSupportedGameControllers: extended gamepad
    // What a bundle built without Xcode's asset catalog compiler needs (the IPA packer, IosPackage.hpp):
    std::string platform;                 // CFBundleSupportedPlatforms: "iPhoneOS" or "iPhoneSimulator" ("" = left out)
    std::vector<std::string> iphoneIcons; // CFBundleIcons: icon file base names in the bundle root ("AppIcon60x60")
    std::vector<std::string> ipadIcons;   // CFBundleIcons~ipad
    bool launchColorAsset = true;         // UILaunchScreen names the asset catalog colour; false = the system background
    std::string interfaceStyle;           // UIUserInterfaceStyle "Dark" or "Light" ("" = left out: the person's own choice).
                                          // Dark makes the system launch background dark (the OkaySpace app's dark page).
    bool ipad = true;                     // UIDeviceFamily 1 (iPhone) and 2 (iPad); false = iPhone only
};

/// The names the app/ code uses (the scene delegate class, the launch colour in the asset catalog).
constexpr const char* kSceneDelegateClass = "OkaySceneDelegate";
constexpr const char* kLaunchColorName = "LaunchBackground";

/// Problems with the PlistApp part (the settings' are mobile::Validate's); empty when fine.
inline std::vector<std::string> CheckApp(const PlistApp& a) {
    std::vector<std::string> err;
    if (a.displayName.empty()) err.push_back("the display name is empty");
    if (a.executable.empty() || a.executable.find('/') != std::string::npos) err.push_back("the executable name is empty or has a '/'");
    return err;
}

/// The orientation constants for an allow-list (mobile::OrientationBits), in a fixed order; an empty list allows every one but
/// upside down (iOS refuses a plist with no orientation).
inline std::vector<std::string> OrientationKeys(std::uint32_t bits) {
    if ((bits & mobile::kOrientAll) == 0) bits = mobile::kOrientSensor;
    std::vector<std::string> v;
    if (bits & mobile::kOrientPortrait) v.push_back("UIInterfaceOrientationPortrait");
    if (bits & mobile::kOrientPortraitUpsideDown) v.push_back("UIInterfaceOrientationPortraitUpsideDown");
    if (bits & mobile::kOrientLandscapeLeft) v.push_back("UIInterfaceOrientationLandscapeLeft");
    if (bits & mobile::kOrientLandscapeRight) v.push_back("UIInterfaceOrientationLandscapeRight");
    return v;
}

/// The Info.plist XML (UTF-8, tabs, keys in a fixed order so the text is stable).
inline std::string MakeInfoPlist(const mobile::Settings& s, const PlistApp& a) {
    const mobile::IosSettings& ios = s.ios;
    std::string o;
    auto key = [&](const std::string& k, int ind) { o += std::string((std::size_t)ind, '\t') + "<key>" + str::XmlEscape(k) + "</key>\n"; };
    auto str = [&](const std::string& k, const std::string& v, int ind) {
        key(k, ind); o += std::string((std::size_t)ind, '\t') + "<string>" + str::XmlEscape(v) + "</string>\n";
    };
    auto boolean = [&](const std::string& k, bool v, int ind) { key(k, ind); o += std::string((std::size_t)ind, '\t') + (v ? "<true/>\n" : "<false/>\n"); };
    auto strArray = [&](const std::string& k, const std::vector<std::string>& v, int ind) {
        key(k, ind);
        const std::string pad((std::size_t)ind, '\t');
        o += pad + "<array>\n";
        for (const std::string& e : v) o += pad + "\t<string>" + str::XmlEscape(e) + "</string>\n";
        o += pad + "</array>\n";
    };
    o += "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
         "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
         "<plist version=\"1.0\">\n<dict>\n";
    str("CFBundleDevelopmentRegion", a.developmentRegion, 1);
    str("CFBundleDisplayName", a.displayName, 1);
    str("CFBundleExecutable", a.executable, 1);
    auto icons = [&](const char* k, const std::vector<std::string>& files) {
        if (files.empty()) return;
        key(k, 1);
        o += "\t<dict>\n";
        key("CFBundlePrimaryIcon", 2);
        o += "\t\t<dict>\n";
        strArray("CFBundleIconFiles", files, 3);
        o += "\t\t</dict>\n\t</dict>\n";
    };
    icons("CFBundleIcons", a.iphoneIcons);
    icons("CFBundleIcons~ipad", a.ipadIcons);
    str("CFBundleIdentifier", ios.bundleId, 1);
    str("CFBundleInfoDictionaryVersion", "6.0", 1);
    str("CFBundleName", a.displayName, 1);
    str("CFBundlePackageType", "APPL", 1);
    str("CFBundleShortVersionString", ios.version, 1);
    if (!a.platform.empty()) strArray("CFBundleSupportedPlatforms", {a.platform}, 1);
    str("CFBundleVersion", ios.build, 1);
    if (a.gamepads) {
        boolean("GCSupportsControllerUserInteraction", true, 1);
        key("GCSupportedGameControllers", 1);
        o += "\t<array>\n\t\t<dict>\n\t\t\t<key>ProfileName</key>\n\t\t\t<string>ExtendedGamepad</string>\n\t\t</dict>\n\t</array>\n";
    }
    boolean("LSRequiresIPhoneOS", true, 1);
    str("MinimumOSVersion", ios.deploymentTarget, 1);
    for (int i = 0; i < (int)mobile::Permission::Count; ++i) {
        const mobile::Permission p = (mobile::Permission)i;
        const char* k = mobile::IosUsageKey(p);
        if (s.Requests(p) && k && k[0] && !ios.usage[i].empty()) str(k, ios.usage[i], 1);
    }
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
    if (a.backgroundAudio) strArray("UIBackgroundModes", {"audio"}, 1);
    key("UIDeviceFamily", 1);
    o += a.ipad ? "\t<array>\n\t\t<integer>1</integer>\n\t\t<integer>2</integer>\n\t</array>\n" : "\t<array>\n\t\t<integer>1</integer>\n\t</array>\n";
    key("UILaunchScreen", 1);
    if (a.launchColorAsset) {
        o += "\t<dict>\n";
        str("UIColorName", kLaunchColorName, 2);
        o += "\t</dict>\n";
    } else {
        o += "\t<dict/>\n";
    }
    strArray("UIRequiredDeviceCapabilities", {"arm64", "metal"}, 1);
    boolean("UIRequiresFullScreen", a.requiresFullScreen, 1);
    boolean("UIStatusBarHidden", a.statusBarHidden, 1);
    strArray("UISupportedInterfaceOrientations", OrientationKeys(s.orientations), 1);
    strArray("UISupportedInterfaceOrientations~ipad", OrientationKeys(s.orientations), 1);
    if (!a.interfaceStyle.empty()) str("UIUserInterfaceStyle", a.interfaceStyle, 1);
    boolean("UIViewControllerBasedStatusBarAppearance", false, 1);
    o += "</dict>\n</plist>\n";
    return o;
}

/// The asset catalog colour set (LaunchBackground.colorset/Contents.json) for the launch screen colour (IosSettings::launchColor).
inline std::string LaunchColorSetJson(const mobile::Settings& s) {
    Color col(0, 0, 0, 1);
    ColorSpace::ParseHex(s.ios.launchColor, col);   // the engine's one colour parser; black when the text is not a colour
    const float rgb[3] = {col.r < 0 ? 0 : col.r > 1 ? 1 : col.r, col.g < 0 ? 0 : col.g > 1 ? 1 : col.g, col.b < 0 ? 0 : col.b > 1 ? 1 : col.b};
    auto c = [](float v) { char b[16]; std::snprintf(b, sizeof b, "%.3f", (double)v); return std::string(b); };
    return "{\n"
           "  \"colors\" : [\n"
           "    {\n"
           "      \"color\" : {\n"
           "        \"color-space\" : \"srgb\",\n"
           "        \"components\" : {\n"
           "          \"alpha\" : \"1.000\",\n"
           "          \"blue\" : \"" + c(rgb[2]) + "\",\n"
           "          \"green\" : \"" + c(rgb[1]) + "\",\n"
           "          \"red\" : \"" + c(rgb[0]) + "\"\n"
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
