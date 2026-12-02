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
// open the app's settings page, share text, show a local notification, open a link), behind one seam, Services, and OnPlatformEvent, which turns the platform's lifecycle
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
// UIApplication.isIdleTimerDisabled, UIApplication.openSettingsURLString and UIActivityViewController; for notifications and links
// Android's NotificationManager / NotificationChannel / Notification.Builder / PendingIntent and Intent.ACTION_VIEW, Apple's
// UNUserNotificationCenter / UNTimeIntervalNotificationTrigger and UIApplication openURL:options:completionHandler:. The link rule
// (CheckOpenUrl) follows RFC 3986's scheme syntax. Our own code; no SDK code.
// UNVERIFIED on a phone: only the desktop defaults and the pure rules have run (tests/test_mobile.cpp, on Linux).
#include "okay/Platform/Hardware.hpp"
#include <cstddef>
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

// ---- Local notifications and links -------------------------------------------------------------------------------------------
/// A notification the game shows on this device (no server involved). Android: a NotificationChannel (API 26+) and
/// Notification.Builder; iOS: a UNNotificationRequest. Tapping it opens the game, which gets `payload` back as the script event
/// on_notification_opened(payload).
struct Notification {
    std::string id;            ///< the game's name for it: posting the same id again replaces it; CancelNotification takes it
    std::string channel;       ///< Android's channel id, iOS's thread (group); "" = "game"
    std::string channelName;   ///< what Android's notification settings call the channel; "" = "Game"
    std::string title, body;
    std::string payload;       ///< small text handed back on a tap (at most kMaxNotificationPayload bytes)
};
constexpr std::size_t kMaxNotificationPayload = 1024;
constexpr std::size_t kMaxNotificationText = 4096;            ///< title and body each
constexpr int kMaxNotificationDelaySeconds = 30 * 24 * 3600;   ///< a schedule is 1 second to 30 days ahead
/// "" when `n` can be shown, else the reason in plain words: an id of 1..64 letters, digits, '_', '-' or '.'; the same for a
/// channel that is set; a title or a body; each at most 4096 bytes; a payload of at most 1024 bytes.
std::string CheckNotification(const Notification& n);
/// `n` with the defaults filled in ("game" / "Game" for an empty channel and its name).
Notification WithNotificationDefaults(Notification n);
/// "" when `url` may be handed to the system to open, else why not: http, https and mailto only (no file:, javascript:,
/// intent: or app-internal schemes), no spaces or control characters, at most 4096 bytes.
std::string CheckOpenUrl(const std::string& url);

// ---- The on-screen keyboard (the kind a text field wants) ----
/// The keyboard a text field wants: letters, an email address (an @ key, no autocapital), a password (secure entry: nothing
/// remembered or suggested), numbers.
enum class KeyboardKind : int { Text = 0, Email = 1, Password = 2, Number = 3 };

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
    /// Which on-screen keyboard the next SetKeyboardVisible(true) shows (iOS UITextInputTraits keyboardType / secureTextEntry;
    /// set before it, and again when the focus moves to a field of another kind while the keyboard is up). False when ignored.
    virtual bool SetKeyboardKind(KeyboardKind kind) { (void)kind; return false; }
    /// Show a notification now (already checked with CheckNotification). False when it could not be shown (no permission, none
    /// on this platform).
    virtual bool PostNotification(const Notification& n) { (void)n; return false; }
    /// Show it `delaySeconds` from now (1..kMaxNotificationDelaySeconds), also when the game is closed by then. False when
    /// this platform cannot schedule one (Android without Java code of ours: see AndroidBackend.cpp).
    virtual bool ScheduleNotification(const Notification& n, int delaySeconds) { (void)n; (void)delaySeconds; return false; }
    /// Take a shown or scheduled notification away. False when this platform has none.
    virtual bool CancelNotification(const std::string& id) { (void)id; return false; }
    /// Open a link (already checked with CheckOpenUrl) in the system's browser or mail app. False when nothing could open it.
    virtual bool OpenUrl(const std::string& url) { (void)url; return false; }
    /// Hand an app package that was downloaded and checked (its SHA-256 against the signed app versions list) to the system
    /// installer, which asks the person before anything is installed (Android: the .apk through MediaStore and ACTION_VIEW,
    /// AndroidJni.cpp InstallApk). False where the OS has no such thing (iOS never installs a downloaded program: Apple's rules;
    /// a desktop) or it did not work; the caller then offers the download link instead.
    virtual bool InstallPackage(const std::string& path) { (void)path; return false; }
    /// Show the system's photo picker (iOS PHPickerViewController, Android's photo picker, ACTION_PICK_IMAGES). True when it was
    /// shown; the photo comes back later through mobile::PostPickedPhoto (a file the app may read, "" when the person cancelled).
    /// False when this platform has no picker the app can reach (the default: nothing here asks for one yet).
    virtual bool PickPhoto() { return false; }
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
    bool SetKeyboardKind(KeyboardKind kind) override { keyboardKind = kind; return hasKeyboard; }
    bool PostNotification(const Notification& n) override { notifications.push_back(n); return canNotify; }
    bool ScheduleNotification(const Notification& n, int delaySeconds) override { scheduled.emplace_back(n, delaySeconds); return canNotify; }
    bool CancelNotification(const std::string& id) override { cancelledNotifications.push_back(id); return canNotify; }
    bool OpenUrl(const std::string& url) override { openedUrls.push_back(url); return canOpenUrl; }
    bool InstallPackage(const std::string& path) override { installedPackages.push_back(path); return canInstallPackages; }
    /// The picker "opens" and at once answers `photoAnswer` (the simulator and tests set it) when canPickPhoto.
    bool PickPhoto() override;

    std::string name = "desktop";
    bool hasKeyboard = false;                   ///< an on-screen keyboard exists (the simulator: yes)
    bool keyboardVisible = false;
    KeyboardKind keyboardKind = KeyboardKind::Text;
    int keyboardCalls = 0;
    // What the "device" can do. Desktop: no motor, the orientation does not turn, no screen lock to hold off, no share sheet.
    bool canVibrate = false, canRotate = false, canKeepScreenOn = false, canOpenSettings = false, canShare = false;
    /// A desktop shows no phone notifications and opens no links through this seam (the simulator may say yes).
    bool canNotify = false, canOpenUrl = false;
    /// A desktop hands no app package to an installer through this seam (tests set it).
    bool canInstallPackages = false;
    /// A photo picker: none on a desktop (a file path is typed there instead); the simulator and tests may say yes and pick
    /// `photoAnswer` ("" = the person cancelled).
    bool canPickPhoto = false;
    std::string photoAnswer;
    int photoPicks = 0;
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
    std::vector<Notification> notifications;                   // posted now
    std::vector<std::pair<Notification, int>> scheduled;       // and the delay in seconds
    std::vector<std::string> cancelledNotifications, openedUrls, installedPackages;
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
/// The same for a field of `kind` (Services::SetKeyboardKind first). Calling it again while the keyboard is up changes its kind.
bool ShowKeyboard(KeyboardKind kind);
bool HideKeyboard();
bool KeyboardWanted();   ///< what was asked last

/// Show a notification now / `delaySeconds` from now / take one away. Each checks its input first (CheckNotification, the
/// delay's range, the id) and returns false without calling the platform when it is wrong. On Android 13+ without the
/// notification permission, posting asks for it (RequestPermission(Notifications)) and returns false.
bool PostNotification(const Notification& n);
bool ScheduleNotification(const Notification& n, int delaySeconds);
bool CancelNotification(const std::string& id);
/// The platform says the player opened the game from notification `id`: remembered, and posted to the scripts as
/// on_notification_opened(payload). The backends call it on the game thread.
void PostNotificationOpened(const std::string& id, const std::string& payload);
/// The last notification the game was opened from (id and payload; both "" when none yet).
std::pair<std::string, std::string> LastNotificationOpened();
/// Open a link in the system's browser or mail app (CheckOpenUrl first). False when it is refused or nothing opened it.
bool OpenUrl(const std::string& url);
/// Hand a downloaded and checked app package (a regular file ending in ".apk") to the system installer (Services::InstallPackage).
/// False when it is refused or the platform cannot.
bool InstallPackage(const std::string& path);
/// Ask for a photo from the phone's library (Services::PickPhoto). False when there is no picker here; else the answer comes
/// later: TakePickedPhoto gives it once.
bool PickPhoto();
/// The platform's answer to PickPhoto: the picked photo as a file the app can read ("" = cancelled). Called on the game thread.
void PostPickedPhoto(const std::string& path);
/// The answer once (true and `path` set, "" when cancelled); false while none came since the last take.
bool TakePickedPhoto(std::string& path);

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
