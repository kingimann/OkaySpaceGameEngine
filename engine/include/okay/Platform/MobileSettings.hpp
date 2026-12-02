#pragma once
// The project's Mobile settings (system "Mobile", feature map 37.10): orientation, safe area, default touch controls, battery
// behaviour, quality per tier, and what the Android and iOS builds need (ids, versions, permissions, icons, signing). Stored as
// "mobile_*" lines in the existing project file (project.okayproj, editor/ProjectState.hpp) and, for what the game needs at run time,
// in game.okayconfig (the player reads the same lines). A setting at its default writes no line, so a project that never touched
// them is byte for byte what it was before.
//
// Passwords are never stored: the signing settings name the environment variables the build reads them from (default
// OKAY_ANDROID_KEYSTORE_PASSWORD and OKAY_ANDROID_KEY_PASSWORD); a "password" line in a file is refused when read.
//
// Written for this engine from the platforms' public documentation: Android's applicationId rules (at least two segments, each
// starting with a letter; letters, digits and underscores), versionCode (a positive whole number, at most 2100000000 on Google Play),
// minSdkVersion / targetSdkVersion and the manifest permission names; Apple's Info.plist keys (CFBundleIdentifier: letters, digits,
// hyphens and periods; CFBundleShortVersionString / CFBundleVersion: up to three period-separated whole numbers; the
// NS...UsageDescription keys an app must have for each protected resource it asks for), the 10-character Team ID and Xcode's
// automatic / manual signing. Our own code. Pure: tested on Linux (tests/test_mobile.cpp).
#include "okay/Platform/Mobile.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace okay::mobile {

/// Fit: UI Safe Area containers keep clear of notches and bars (the default). Ignore: the safe area is the whole screen (a game that
/// handles its own edges).
enum class SafeAreaMode : int { Fit = 0, Ignore = 1 };
/// The on-screen controls a new mobile scene starts with (Components/TouchControls.hpp: VirtualJoystick, TouchDPad, TouchButton).
enum class TouchControlsDefault : int { None = 0, Joystick = 1, JoystickAndButtons = 2, DPad = 3 };
const char* TouchControlsName(TouchControlsDefault t);   ///< "none", "joystick", "joystick_buttons", "dpad"

/// How the game saves battery (the player's frame pacing reads it through DecidePower, okay/Platform/MobilePower.hpp).
struct PowerSettings {
    int fpsCap = 60;                    ///< 30, 60 or 0 (uncapped: the screen's rate)
    bool lowerQualityOnBattery = true;  ///< one quality step down while not charging and the battery is under lowBatteryLevel
    float lowBatteryLevel = 0.2f;       ///< 0..1
    bool lowerQualityWhenHot = true;    ///< one step down at Serious, Low and 30 fps at Critical
    bool pauseRenderingWhenIdle = true; ///< no input and nothing moving for idleSeconds: draw at 1 frame a second until a touch
    float idleSeconds = 30.0f;          ///< 5..600
    bool operator==(const PowerSettings& o) const {
        return fpsCap == o.fpsCap && lowerQualityOnBattery == o.lowerQualityOnBattery && lowBatteryLevel == o.lowBatteryLevel &&
               lowerQualityWhenHot == o.lowerQualityWhenHot && pauseRenderingWhenIdle == o.pauseRenderingWhenIdle && idleSeconds == o.idleSeconds;
    }
};

struct AndroidSettings {
    std::string packageId;              ///< "com.company.game" ("" = made from the company and product name at build time)
    int versionCode = 1;                ///< 1..2100000000, must grow with every upload to a store
    std::string versionName;            ///< what players see ("" = the project version)
    int minSdk = 24;                    ///< Android 7.0
    int targetSdk = 35;                 ///< Android 15
    std::string icon;                   ///< a square PNG in the project (at least 512 x 512); "" = the project icon
    std::string keystorePath;           ///< the release keystore file ("" = a debug build signed with the SDK's debug key)
    std::string keyAlias;
    std::string keystorePasswordEnv = "OKAY_ANDROID_KEYSTORE_PASSWORD";   ///< the environment variable the build reads it from
    std::string keyPasswordEnv = "OKAY_ANDROID_KEY_PASSWORD";
    /// The game talks to the network (accounts, the backend, downloads): the manifest gets android.permission.INTERNET. On by
    /// default, because the engine's sign-in and online services need it; an offline game can turn it off.
    bool internet = true;
    bool operator==(const AndroidSettings& o) const {
        return internet == o.internet && packageId == o.packageId && versionCode == o.versionCode && versionName == o.versionName && minSdk == o.minSdk &&
               targetSdk == o.targetSdk && icon == o.icon && keystorePath == o.keystorePath && keyAlias == o.keyAlias &&
               keystorePasswordEnv == o.keystorePasswordEnv && keyPasswordEnv == o.keyPasswordEnv;
    }
};

enum class IosSigning : int { Automatic = 0, Manual = 1 };

struct IosSettings {
    std::string bundleId;               ///< "com.company.game"
    std::string teamId;                 ///< the 10-character Apple Developer Team ID ("" = set in Xcode)
    std::string version = "1.0";        ///< CFBundleShortVersionString
    std::string build = "1";            ///< CFBundleVersion
    std::string deploymentTarget = "15.0";
    /// The NS...UsageDescription text for each permission, shown by iOS when the game asks (and by RationaleText on every platform).
    std::string usage[(int)Permission::Count];
    std::string icon;                   ///< a square PNG, 1024 x 1024 ("" = the project icon)
    std::string launchColor = "#000000";///< the launch screen's colour
    IosSigning signing = IosSigning::Automatic;
    std::string profileName;            ///< the provisioning profile (manual signing)
    bool operator==(const IosSettings& o) const {
        for (int i = 0; i < (int)Permission::Count; ++i) if (usage[i] != o.usage[i]) return false;
        return bundleId == o.bundleId && teamId == o.teamId && version == o.version && build == o.build &&
               deploymentTarget == o.deploymentTarget && icon == o.icon && launchColor == o.launchColor && signing == o.signing &&
               profileName == o.profileName;
    }
};

struct Settings {
    std::uint32_t orientations = kOrientSensor;          ///< the allow-list (OrientationBits)
    Orientation startOrientation = Orientation::Portrait;
    SafeAreaMode safeArea = SafeAreaMode::Fit;
    TouchControlsDefault touchControls = TouchControlsDefault::None;
    PowerSettings power;
    /// The quality level (0 Low, 1 Medium, 2 High; DisplaySettings' levels) the game uses on a device of each tier (hw::Profile).
    int tierQuality[3] = {0, 1, 2};
    /// The permissions the game asks for (bit = 1 << Permission): the Android manifest and the iOS usage keys come from it.
    std::uint32_t permissions = 0;
    AndroidSettings android;
    IosSettings ios;

    bool Requests(Permission p) const { return (permissions >> (int)p) & 1u; }
    void SetRequest(Permission p, bool on) { if (on) permissions |= 1u << (int)p; else permissions &= ~(1u << (int)p); }
    bool operator==(const Settings& o) const {
        return orientations == o.orientations && startOrientation == o.startOrientation && safeArea == o.safeArea &&
               touchControls == o.touchControls && power == o.power && tierQuality[0] == o.tierQuality[0] &&
               tierQuality[1] == o.tierQuality[1] && tierQuality[2] == o.tierQuality[2] && permissions == o.permissions &&
               android == o.android && ios == o.ios;
    }
    bool operator!=(const Settings& o) const { return !(*this == o); }
};

/// The "mobile_*" lines for `s`: only those that differ from the defaults ("" for a default Settings).
std::string WriteSettings(const Settings& s);
/// Only what the game needs while it runs (for game.okayconfig): orientation, safe area, touch controls, battery, tiers,
/// permissions and their usage texts. The build-only values (ids, versions, icons, signing, the keystore's path) stay out of the
/// shipped game.
std::string WriteRuntimeSettings(const Settings& s);
/// Apply one key=value line. False for a key that is not a Mobile setting. A value that is not usable keeps the old one and, like a
/// refused password line, sets `warning` (when given) to one plain sentence.
bool ApplySettingLine(Settings& s, const std::string& key, const std::string& value, std::string* warning = nullptr);

struct Issue {
    bool error = true;       ///< false = a warning (the build still goes ahead)
    std::string field;       ///< "android.packageId", "ios.usage.camera" ...
    std::string text;        ///< one plain sentence for the person: what is wrong and what to do
};
enum class Target : int { Any = 0, Android = 1, Ios = 2 };
/// Every problem with `s` for building `target` (Any: both platforms' rules). Empty = fine.
std::vector<Issue> Validate(const Settings& s, Target target);
bool HasErrors(const std::vector<Issue>& issues);

// Pure checks the validation uses (also for the build tools).
bool IsValidAndroidPackageId(const std::string& id);
bool IsValidIosBundleId(const std::string& id);
bool IsValidAppleTeamId(const std::string& id);
bool IsValidAppleVersion(const std::string& v);   ///< "1", "1.2", "1.2.3": whole numbers, no leading sign
bool IsValidEnvVarName(const std::string& n);

/// The Android manifest permissions for one (Camera -> "android.permission.CAMERA"; Location gives fine and coarse; Notifications
/// is POST_NOTIFICATIONS, API 33; Photos READ_MEDIA_IMAGES, API 33; Motion ACTIVITY_RECOGNITION; Bluetooth BLUETOOTH_CONNECT, API 31).
std::vector<std::string> AndroidManifestPermissions(Permission p);
/// The Info.plist key iOS needs before asking ("NSCameraUsageDescription"; "" for Notifications, which needs none).
const char* IosUsageKey(Permission p);

/// Put the run-time part into the engine: the orientation allow-list (SetAllowedOrientations), the rationale texts, and the safe
/// area mode (Ignore zeroes UISafeInsets). The player calls it once at start with what game.okayconfig said.
void ApplyAtStart(const Settings& s);

} // namespace okay::mobile
