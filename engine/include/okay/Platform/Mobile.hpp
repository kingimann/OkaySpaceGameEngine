#pragma once
// okay::mobile - the shared, platform-independent part of phone and tablet games (system "Mobile", feature map 37.10). The Android
// backend (platform/android/) and the iOS platform code (platform/ios/) plug into it; the editor's device simulator drives it; the
// desktop gets sensible defaults. Every SDK is optional: nothing here includes or needs one.
//
// It builds on what exists and keeps ONE copy of each fact:
//   battery, charging, network, language, location, the app-paused flag   okay::device::Status   (Core/DeviceStatus.hpp)
//   the script events for pause, low memory, hardware buttons             okay::device::Post + SceneDeviceEvents (on_application_pause,
//                                                                         on_low_memory, on_device_button)
//   screen size, DPI, orientation                                         okay::UICanvas          (Components/UIAnchor.hpp)
//   safe-area insets                                                      okay::UISafeInsets()    (Components/UISafeArea.hpp)
//   device model, RAM, cores, GPU class, screen, notch, thermal, low power, okay::hw::Snapshot      (Platform/Hardware.hpp)
//   the Low / Medium / High tier                                          okay::hw::PickProfile   (one quality pick for every machine)
//   app lifecycle (suspend, resume, low memory)                           okay::platform::Lifecycle (Platform/Lifecycle.hpp)
// What is new here are the things the OS DOES when asked (vibrate, ask for a permission, lock the orientation, keep the screen on,
// open the app's settings page, share text), behind one seam, Services, and OnPlatformEvent, which turns the platform's lifecycle
// and screen events into those shared facts and script events.
//
// The seam: a platform backend (or the simulator) installs its Services with SetServices. With none installed, DesktopServices
// answers: no vibration motor, every permission granted (a desktop asks nobody), orientation fixed, and it keeps a log of every
// call, so the simulator and the tests can see what a game asked for. Main thread only (an Android or iOS callback posts to the game
// thread first).
//
// Written for this engine from the platforms' public API documentation: Android's Vibrator / VibrationEffect.createWaveform,
// ActivityCompat.requestPermissions and shouldShowRequestPermissionRationale, Activity.setRequestedOrientation,
// WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON, Settings.ACTION_APPLICATION_DETAILS_SETTINGS and Intent.ACTION_SEND; Apple's
// UIImpactFeedbackGenerator / Core Haptics, the AVCaptureDevice / CLLocationManager / UNUserNotificationCenter / PHPhotoLibrary /
// CMMotionActivityManager / CBManager authorization APIs, UIViewController.supportedInterfaceOrientations,
// UIApplication.isIdleTimerDisabled, UIApplication.openSettingsURLString and UIActivityViewController. Our own code; no SDK code.
// UNVERIFIED on a phone: only the desktop defaults and the pure rules have run (tests/test_mobile.cpp, on Linux).
#include "okay/Platform/Hardware.hpp"
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace okay::platform { struct Event; }

namespace okay::mobile {

// ---- Orientation (the numbers are UICanvas::Orientation's and the simulator's devemu::Orientation) --------------------------
enum class Orientation : int { Portrait = 0, LandscapeLeft = 1, PortraitUpsideDown = 2, LandscapeRight = 3 };
/// Bits of an allow-list: one per Orientation (1 << value).
enum OrientationBits : std::uint32_t {
    kOrientPortrait = 1u, kOrientLandscapeLeft = 2u, kOrientPortraitUpsideDown = 4u, kOrientLandscapeRight = 8u,
    kOrientLandscape = kOrientLandscapeLeft | kOrientLandscapeRight,
    kOrientSensor = kOrientPortrait | kOrientLandscape,          // what "sensor" means: every way but upside down (phones' default)
    kOrientAll = kOrientPortrait | kOrientLandscape | kOrientPortraitUpsideDown,
};
constexpr std::uint32_t OrientationBit(Orientation o) { return 1u << (int)o; }
/// "portrait", "landscape_left", "portrait_upside_down", "landscape_right" (the script names, Screen.orientation's).
const char* OrientationName(Orientation o);
/// Those names, any case; also "landscape" (left). False for anything else.
bool ParseOrientation(const std::string& text, Orientation& out);
/// An allow-list from text: names separated by commas or spaces, plus "portrait" (both portraits only when "upside_down" is also
/// given), "landscape" (both), "sensor" (portrait and both landscapes), "all". 0 when nothing in it is a name.
std::uint32_t ParseOrientationMask(const std::string& text);
/// The allow-list as text, in the order above ("portrait,landscape_left,landscape_right"); "" for 0.
std::string OrientationMaskText(std::uint32_t mask);
/// Which way the screen should be drawn (pure): the way the device is held when the allow-list has it; else the current one when
/// allowed; else the first allowed in Orientation order; Portrait for an empty list.
Orientation ChooseOrientation(Orientation held, Orientation current, std::uint32_t allowed);

// ---- Permissions ---------------------------------------------------------------------------------------------------------------
enum class Permission : int { Camera = 0, Microphone, Location, Notifications, Photos, Motion, Bluetooth, Count };
const char* PermissionName(Permission p);                    ///< "camera", "microphone", ... (the script names)
bool ParsePermission(const std::string& text, Permission& out);   ///< those names, any case
/// NotDetermined: never asked. Denied: refused, may be asked again. DeniedAlways: refused with "don't ask again" (Android) or
/// refused once on iOS: only the app's settings page can change it. Restricted: a parent or company policy blocks it (iOS).
enum class PermissionStatus : int { NotDetermined = 0, Granted, Denied, DeniedAlways, Restricted };
const char* PermissionStatusName(PermissionStatus s);         ///< "not_determined", "granted", "denied", "denied_always", "restricted"
bool ParsePermissionStatus(const std::string& text, PermissionStatus& out);

// ---- Vibration ------------------------------------------------------------------------------------------------------------------
/// A vibration: on / off times in milliseconds, starting with "on" (Android's createWaveform timings from its second entry; iOS
/// plays each "on" as a haptic event of that length), and a strength 0..1.
struct Vibration {
    std::vector<int> pattern;   ///< on, off, on, ... ms
    float strength = 1.0f;
    int TotalMs() const { int t = 0; for (int v : pattern) t += v; return t; }
};
constexpr int kMaxVibrationMs = 5000;      ///< longer patterns are cut (a game must not buzz forever)
constexpr int kMaxVibrationSteps = 64;
/// "100,50,100" (commas or spaces) into a clean vibration: each time 0..5000 ms, at most 64 steps, the whole cut at 5 s, strength
/// clamped to 0..1 (NaN -> 1). Words and negative numbers are skipped. An empty pattern stays empty (= nothing to play).
Vibration MakeVibration(const std::string& pattern, float strength);
/// One buzz of `ms` (clamped 1..5000).
Vibration MakeVibration(int ms, float strength);

// ---- Safe area -------------------------------------------------------------------------------------------------------------------
/// The part of the screen nothing covers (no notch, rounded corner, home bar or keyboard), in screen pixels.
struct SafeArea {
    float x = 0, y = 0, w = 0, h = 0;                    ///< the rectangle (top-left origin)
    float left = 0, top = 0, right = 0, bottom = 0;      ///< the insets from each edge
};
/// From inset fractions (UISafeInsets' kind) for a screen of `screenW` x `screenH` pixels (pure). Bad fractions (NaN, negative, a
/// pair over the whole screen) are clamped so the rect never has a negative size.
SafeArea SafeAreaFromFractions(float screenW, float screenH, float left, float top, float right, float bottom);

// ---- The seam -------------------------------------------------------------------------------------------------------------------
/// What the OS does when a game asks. A platform backend implements it (Android over JNI, iOS over UIKit) and installs it with
/// SetServices; the simulator may install its own (usually a DesktopServices with answers set). Every function has a desktop-like
/// default, so a backend only overrides what its OS can do.
class Services {
public:
    virtual ~Services() = default;
    /// "android", "ios", "desktop", "simulator": for logs.
    virtual const char* Name() const { return "none"; }
    /// Play a vibration (empty pattern: nothing). False when the device has no motor or it is turned off.
    virtual bool Vibrate(const Vibration& v) { (void)v; return false; }
    virtual void CancelVibration() {}
    virtual PermissionStatus GetPermission(Permission p) { (void)p; return PermissionStatus::Granted; }
    /// Start asking. True when the system dialog was shown (or the answer is already known); the answer comes back later through
    /// mobile::PostPermissionResult (the backend calls it on the game thread). False when this platform cannot ask.
    virtual bool RequestPermission(Permission p) { (void)p; return false; }
    /// Android's shouldShowRequestPermissionRationale: the player refused once, explain before asking again. iOS: always false.
    virtual bool ShouldShowRationale(Permission p) { (void)p; return false; }
    /// The orientations the screen may turn to (OrientationBits). False when it cannot be changed here.
    virtual bool SetAllowedOrientations(std::uint32_t mask) { (void)mask; return false; }
    /// Keep the screen from dimming and locking while the game runs. False when not supported here.
    virtual bool SetKeepScreenOn(bool on) { (void)on; return false; }
    /// Open this app's page in the system settings (where a DeniedAlways permission can be changed).
    virtual bool OpenAppSettings() { return false; }
    /// The system share sheet with `text` (and `subject` where the target uses one, such as e-mail).
    virtual bool ShareText(const std::string& text, const std::string& subject) { (void)text; (void)subject; return false; }
    /// Show (true) or hide (false) the on-screen keyboard for a text field (Android InputMethodManager.showSoftInput /
    /// hideSoftInputFromWindow, iOS becomeFirstResponder / resignFirstResponder). False when there is none (a desktop).
    virtual bool SetKeyboardVisible(bool visible) { (void)visible; return false; }
};

/// The default when no platform installed one: a desktop answers like a desktop and writes every request down. The simulator
/// sets `answers` (what a permission dialog would answer), `canVibrate` and the rest, and reads the logs to show the developer.
class DesktopServices : public Services {
public:
    const char* Name() const override { return name.c_str(); }
    bool Vibrate(const Vibration& v) override;
    void CancelVibration() override { ++cancelCount; }
    PermissionStatus GetPermission(Permission p) override;
    bool RequestPermission(Permission p) override;
    bool ShouldShowRationale(Permission p) override;
    bool SetAllowedOrientations(std::uint32_t mask) override;
    bool SetKeepScreenOn(bool on) override;
    bool OpenAppSettings() override { ++settingsOpened; return canOpenSettings; }
    bool ShareText(const std::string& text, const std::string& subject) override;
    bool SetKeyboardVisible(bool visible) override { keyboardVisible = visible; ++keyboardCalls; return hasKeyboard; }

    std::string name = "desktop";
    bool hasKeyboard = false;                   ///< an on-screen keyboard exists (the simulator: yes)
    bool keyboardVisible = false;
    int keyboardCalls = 0;
    // What the "device" can do. Desktop: no motor, the orientation does not turn, no screen lock to hold off, no share sheet.
    bool canVibrate = false, canRotate = false, canKeepScreenOn = false, canOpenSettings = false, canShare = false;
    /// False (a desktop): every permission reads Granted. True (the simulator): NotDetermined until asked, then `answers`.
    bool asksPermissions = false;
    /// The answer a permission dialog gives, per permission (used when asksPermissions).
    PermissionStatus answers[(int)Permission::Count] = {PermissionStatus::Granted, PermissionStatus::Granted, PermissionStatus::Granted,
        PermissionStatus::Granted, PermissionStatus::Granted, PermissionStatus::Granted, PermissionStatus::Granted};
    /// Where each permission stands now (starts NotDetermined; becomes the answer once requested).
    PermissionStatus status[(int)Permission::Count] = {};
    bool asked[(int)Permission::Count] = {};
    // What the game asked for (newest last).
    std::vector<Vibration> vibrations;
    int cancelCount = 0, settingsOpened = 0;
    std::uint32_t allowedOrientations = kOrientAll;
    bool keepScreenOn = false;
    std::vector<std::pair<std::string, std::string>> shares;   // text, subject
    /// Forget what was asked (the simulator's Play stopped).
    void ResetLogs();
};

/// Install the platform's Services (null = back to the built-in DesktopServices). The caller keeps it alive.
void SetServices(Services* s);
Services& ActiveServices();
/// The built-in desktop one (what ActiveServices is when nothing was installed).
DesktopServices& Desktop();

// ---- The API the engine and scripts call (all on the main thread) --------------------------------------------------------------
bool Vibrate(const Vibration& v);
void CancelVibration();
PermissionStatus GetPermission(Permission p);
bool RequestPermission(Permission p);
bool ShouldShowRationale(Permission p);
/// The text the game shows before asking (from the project's Mobile settings: the iOS usage description for that permission, which
/// the Android build reuses). "" when the project wrote none.
std::string RationaleText(Permission p);
void SetRationaleText(Permission p, const std::string& text);
/// A permission answer from the platform: stored, and posted to the scripts as on_permission_result("camera:granted").
void PostPermissionResult(Permission p, PermissionStatus s);
/// The answer last posted for `p` (NotDetermined when none came yet).
PermissionStatus LastPermissionResult(Permission p);

/// The allow-list in effect (starts as the project's, kOrientSensor when none) and changing it. LockOrientation(o) = only `o`.
std::uint32_t AllowedOrientations();
bool SetAllowedOrientations(std::uint32_t mask);
bool LockOrientation(Orientation o);
/// The orientation the screen is in now (UICanvas: the simulator or the platform sets it; a desktop window wider than tall is
/// LandscapeLeft, else Portrait).
Orientation CurrentOrientation();
/// The safe area of the screen now, in pixels (UISafeInsets times UICanvas; a desktop: the whole window).
SafeArea CurrentSafeArea();

/// The device facts (Hardware's snapshot) and the tier for this machine (Hardware's one quality pick: phones and tablets by
/// PickMobileProfile, a desktop by its PC rules).
const hw::DeviceInfo& Device();
hw::ProfilePick Tier();
hw::ThermalState Thermal();
bool LowPowerMode();
/// Battery 0..1 (-1 unknown) and charging: okay::device::Status (the simulator or the platform feeds it).
float BatteryLevel();
bool Charging();

bool KeepScreenOn(bool on);
bool KeepScreenOnWanted();   ///< what the game asked for last (whether or not the platform could)
bool OpenAppSettings();
bool ShareText(const std::string& text, const std::string& subject = std::string());
/// The on-screen keyboard for a text field (the UI's input fields call these). False when the platform has none (a desktop, where
/// the physical keyboard types).
bool ShowKeyboard();
bool HideKeyboard();
bool KeyboardWanted();   ///< what was asked last

/// Turn one platform event into the shared facts and script events: AppWillSuspend / AppSuspended set Status::appPaused and post
/// on_application_pause(true) once; AppResumed clears it and posts on_application_pause(false); AppLowMemory posts on_low_memory;
/// OrientationChanged sets UICanvas::Orientation (e.x) and posts on_orientation_changed("landscape_left"); SafeAreaChanged posts
/// on_safe_area_changed(). Other events are ignored. The player calls it for every event; the scripts
/// get the posted events through DispatchDeviceEvents. True when the event was one of these.
bool OnPlatformEvent(const platform::Event& e);

/// Everything back to the start (a new Play in the simulator, tests): the desktop services' logs, the allow-list, rationale texts,
/// permission results, keep-screen-on. Does not touch device::Status (device::Reset does).
void ResetSession();

} // namespace okay::mobile
