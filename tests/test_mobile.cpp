// The shared Mobile layer (feature map 37.10), all on Linux: the app lifecycle (okay/Platform/Lifecycle.hpp) and the player's run
// state, the platform events feeding DeviceStatus and the script events, the services seam with the desktop defaults
// (okay/Platform/Mobile.hpp), orientation, permission, vibration and safe-area rules, the hardware tier for phones
// (okay/Platform/Hardware.hpp), the Mobile settings with their checks (MobileSettings.hpp), the battery rule (MobilePower.hpp), the
// phone folders and the asset reader seam (Core/Paths.hpp), the project file round trip, and the Device.* script calls from a
// real OkayScript.
#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Components/UIAnchor.hpp"
#include "okay/Components/UISafeArea.hpp"
#include "okay/Core/DeviceStatus.hpp"
#include "okay/Core/Paths.hpp"
#include "okay/Platform/Hardware.hpp"
#include "okay/Platform/Lifecycle.hpp"
#include "okay/Platform/Mobile.hpp"
#include "okay/Platform/MobilePower.hpp"
#include "okay/Platform/MobileSettings.hpp"
#include "okay/Platform/Platform.hpp"
#include "okay/Platform/SuspendSave.hpp"
#include "okay/Scene/SceneDeviceEvents.hpp"
#include "okay/Scripting/ScriptApiRegistry.hpp"
#include "../editor/ProjectState.hpp"
#include <filesystem>
#include <fstream>

using namespace okay;
namespace m = okay::mobile;
using ET = okay::platform::EventType;

static bool HasEvent(const std::vector<device::Event>& ev, const std::string& name, const std::string& arg) {
    for (const auto& e : ev) if (e.name == name && e.arg == arg) return true;
    return false;
}

static void LifecycleTests() {
    RUN_SUITE("lifecycle: Android / iOS order (pause, stop, start, resume)");
    platform::Lifecycle l;
    l.Launched();
    CHECK(l.Phase() == platform::AppPhase::Active && l.ShouldRender() && l.ShouldRunLogic());
    l.WillSuspend();   // onPause
    CHECK(l.Phase() == platform::AppPhase::Inactive && l.ShouldRender() && !l.ShouldRunLogic());
    { auto p = l.Take(); CHECK(p.willSuspend && !p.saveState); std::vector<ET> ev; platform::LifecycleEvents(p, ev); CHECK(ev.size() == 1 && ev[0] == ET::AppWillSuspend); }
    l.Resuming();      // a dialog closed: onResume without onStop
    CHECK(l.Phase() == platform::AppPhase::Active);
    { auto p = l.Take(); CHECK(p.resumed); std::vector<ET> ev; platform::LifecycleEvents(p, ev); CHECK(ev.size() == 1 && ev[0] == ET::AppResumed); }
    l.WillSuspend(); l.Suspending(100, 5000);   // onPause, onStop
    CHECK(l.Phase() == platform::AppPhase::Suspended && !l.ShouldRender() && !l.SuspendReady());
    { auto p = l.Take(); std::vector<ET> ev; platform::LifecycleEvents(p, ev);
      CHECK(ev.size() == 2 && ev[0] == ET::AppWillSuspend && ev[1] == ET::AppSuspended); }
    CHECK(!l.SuspendOverdue(4599) && l.SuspendOverdue(4600));
    l.SaveDone(); CHECK(l.SuspendReady());
    l.LowMemory(); CHECK(l.Take().lowMemory);
    l.Resuming(); CHECK(l.Phase() == platform::AppPhase::Active && l.Take().resumed);
    l.WillSuspend(); l.WindowClosed(); l.Take();
    l.LowMemory(); CHECK(!l.Take().lowMemory);   // closing: nothing more
    // A platform that skips "will suspend" (UWP) still gives the game both events.
    platform::Lifecycle u; u.Launched(); u.Suspending(0);
    { std::vector<ET> ev; platform::LifecycleEvents(u.Take(), ev); CHECK(ev.size() == 2 && ev[0] == ET::AppWillSuspend); }

    RUN_SUITE("lifecycle: the player's run state");
    platform::AppRunState rs;
    CHECK(!rs.Paused() && rs.ShouldRender());
    auto a = rs.OnEvent(ET::AppWillSuspend);
    CHECK(rs.Paused() && rs.ShouldRender() && a.pauseChanged && !a.saveNow);
    a = rs.OnEvent(ET::AppSuspended);
    CHECK(rs.Paused() && !rs.ShouldRender() && a.saveNow && !a.pauseChanged);
    a = rs.OnEvent(ET::AppWillResume);
    CHECK(rs.Paused() && !a.pauseChanged);   // still paused until AppResumed
    a = rs.OnEvent(ET::AppResumed);
    CHECK(!rs.Paused() && rs.ShouldRender() && a.pauseChanged && a.resetFrameClock);
    a = rs.OnEvent(ET::AppLowMemory);
    CHECK(a.freeMemory && !rs.Paused());
    a = rs.OnEvent(ET::AppResumed);   // a second resume: nothing
    CHECK(!a.pauseChanged && !a.resetFrameClock);
    a = rs.OnEvent(ET::AppTerminating);
    CHECK(a.saveNow);

    RUN_SUITE("suspend save: the shared budget and pending saves");
    CHECK(platform::SuspendRemainingMs(0, 123) == platform::kSuspendFallbackMs);   // Android / iOS: no deadline given -> 5 s
    CHECK(platform::FlushBudgetMs(platform::kSuspendFallbackMs) == 4000);
    platform::PendingSaves ps; int wrote = 0;
    ps.Request("prefs", [&](std::string&) { ++wrote; return true; });
    std::uint64_t t = 0;
    CHECK(ps.FlushForSuspend([&] { return t; }, 4000).AllSaved() && wrote == 1 && !ps.HasPending());
}

static void EventTests() {
    RUN_SUITE("platform events feed DeviceStatus and the script events");
    device::Reset(); m::ResetSession();
    platform::Event e;
    e.type = ET::AppWillSuspend; CHECK(m::OnPlatformEvent(e));
    e.type = ET::AppSuspended; CHECK(m::OnPlatformEvent(e));
    CHECK(device::Current().appPaused);
    auto ev = device::TakeEvents();
    CHECK(ev.size() == 1 && HasEvent(ev, "on_application_pause", "true"));   // once, not twice
    e.type = ET::AppResumed; m::OnPlatformEvent(e);
    e.type = ET::AppLowMemory; m::OnPlatformEvent(e);
    ev = device::TakeEvents();
    CHECK(!device::Current().appPaused && HasEvent(ev, "on_application_pause", "false") && HasEvent(ev, "on_low_memory", ""));
    e.type = ET::OrientationChanged; e.x = 3; m::OnPlatformEvent(e);
    CHECK(UICanvas::Orientation() == 3 && m::CurrentOrientation() == m::Orientation::LandscapeRight);
    e.x = 9; m::OnPlatformEvent(e); CHECK(UICanvas::Orientation() == 3);   // nonsense ignored
    e.type = ET::SafeAreaChanged; m::OnPlatformEvent(e);
    ev = device::TakeEvents();
    CHECK(ev.size() == 2 && HasEvent(ev, "on_orientation_changed", "landscape_right") && HasEvent(ev, "on_safe_area_changed", ""));
    UICanvas::Orientation() = -1;
    e.type = ET::KeyDown; CHECK(!m::OnPlatformEvent(e));
    device::Reset();
}

static void RuleTests() {
    RUN_SUITE("orientation rules");
    CHECK(m::ParseOrientationMask("portrait, landscape") == (m::kOrientPortrait | m::kOrientLandscape));
    CHECK(m::ParseOrientationMask("sensor") == m::kOrientSensor && m::ParseOrientationMask("all") == m::kOrientAll);
    CHECK(m::ParseOrientationMask("upside_down") == m::kOrientPortraitUpsideDown && m::ParseOrientationMask("nonsense") == 0);
    CHECK(m::OrientationMaskText(m::kOrientLandscape) == "landscape_left,landscape_right");
    CHECK(m::ParseOrientationMask(m::OrientationMaskText(m::kOrientAll)) == m::kOrientAll);
    using O = m::Orientation;
    CHECK(m::ChooseOrientation(O::LandscapeLeft, O::Portrait, m::kOrientSensor) == O::LandscapeLeft);   // held and allowed
    CHECK(m::ChooseOrientation(O::LandscapeLeft, O::Portrait, m::kOrientPortrait) == O::Portrait);      // locked
    CHECK(m::ChooseOrientation(O::PortraitUpsideDown, O::Portrait, m::kOrientLandscape) == O::LandscapeLeft);   // first allowed
    CHECK(m::ChooseOrientation(O::Portrait, O::Portrait, 0) == O::Portrait);

    RUN_SUITE("permission names and vibration patterns");
    for (int i = 0; i < (int)m::Permission::Count; ++i) { m::Permission p; CHECK(m::ParsePermission(m::PermissionName((m::Permission)i), p) && (int)p == i); }
    m::Permission p; CHECK(!m::ParsePermission("telepathy", p) && m::ParsePermission(" Camera ", p) && p == m::Permission::Camera);
    m::PermissionStatus ps; CHECK(m::ParsePermissionStatus("denied_always", ps) && ps == m::PermissionStatus::DeniedAlways);
    m::Vibration v = m::MakeVibration("100,50 100;x,-5", 2.0f);
    CHECK(v.pattern.size() == 3 && v.pattern[0] == 100 && v.pattern[2] == 100 && v.strength == 1.0f);
    v = m::MakeVibration("4000,2000,9000", 0.5f);
    CHECK(v.TotalMs() == m::kMaxVibrationMs && v.pattern.size() == 2 && v.strength == 0.5f);
    CHECK(m::MakeVibration(0, std::nanf("")).pattern[0] == 1 && m::MakeVibration(0, std::nanf("")).strength == 1.0f);
    CHECK(m::MakeVibration(99999, 0.0f).pattern[0] == m::kMaxVibrationMs);
    CHECK(m::MakeVibration("", 1.0f).pattern.empty());

    RUN_SUITE("safe area from fractions");
    m::SafeArea a = m::SafeAreaFromFractions(1000, 2000, 0.0f, 0.05f, 0.0f, 0.02f);
    CHECK(a.y == 100.0f && a.h == 2000.0f - 100.0f - 40.0f && a.w == 1000.0f && a.x == 0.0f);
    a = m::SafeAreaFromFractions(100, 100, 0.8f, std::nanf(""), 0.8f, -1.0f);   // nonsense never goes negative
    CHECK(a.w >= 0.0f && a.h == 100.0f && a.left + a.right <= 100.0001f);
}

static void ServiceTests() {
    RUN_SUITE("desktop services: sensible answers and a log the simulator reads");
    m::ResetSession(); m::SetServices(nullptr);
    CHECK(std::string(m::ActiveServices().Name()) == "desktop");
    CHECK(!m::Vibrate(m::MakeVibration(30, 1.0f)) && m::Desktop().vibrations.size() == 1);   // logged, no motor
    CHECK(m::GetPermission(m::Permission::Camera) == m::PermissionStatus::Granted);           // a desktop asks nobody
    device::Reset();
    CHECK(m::RequestPermission(m::Permission::Microphone));
    CHECK(HasEvent(device::TakeEvents(), "on_permission_result", "microphone:granted"));
    CHECK(!m::KeepScreenOn(true) && m::KeepScreenOnWanted() && m::Desktop().keepScreenOn);
    CHECK(!m::ShareText("hi", "subj") && m::Desktop().shares.size() == 1 && m::Desktop().shares[0].second == "subj");
    CHECK(!m::OpenAppSettings() && m::Desktop().settingsOpened == 1);
    CHECK(!m::ShowKeyboard() && m::KeyboardWanted() && m::Desktop().keyboardVisible && !m::HideKeyboard() && !m::KeyboardWanted());
    CHECK(m::AllowedOrientations() == m::kOrientSensor);
    CHECK(!m::LockOrientation(m::Orientation::LandscapeLeft) && m::AllowedOrientations() == m::kOrientLandscapeLeft);
    CHECK(!m::SetAllowedOrientations(0) && m::AllowedOrientations() == m::kOrientLandscapeLeft);   // empty refused

    RUN_SUITE("a simulator-style services: asks, answers, rationale");
    m::DesktopServices sim; sim.name = "simulator"; sim.asksPermissions = true; sim.canVibrate = true; sim.canRotate = true;
    sim.answers[(int)m::Permission::Camera] = m::PermissionStatus::Denied;
    m::SetServices(&sim);
    CHECK(m::GetPermission(m::Permission::Camera) == m::PermissionStatus::NotDetermined);
    CHECK(m::RequestPermission(m::Permission::Camera) && m::GetPermission(m::Permission::Camera) == m::PermissionStatus::Denied);
    CHECK(m::ShouldShowRationale(m::Permission::Camera) && m::LastPermissionResult(m::Permission::Camera) == m::PermissionStatus::Denied);
    CHECK(m::Vibrate(m::MakeVibration("10,10,10", 0.3f)) && sim.vibrations.back().pattern.size() == 3);
    CHECK(m::SetAllowedOrientations(m::kOrientAll) && sim.allowedOrientations == m::kOrientAll);
    m::SetServices(nullptr); m::ResetSession(); device::Reset();

    RUN_SUITE("battery comes from DeviceStatus, heat and tier from Hardware");
    device::Current().batteryLevel = 0.3f; device::Current().charging = true;
    CHECK(m::BatteryLevel() == 0.3f && m::Charging());
    device::Reset();
    hw::Snapshot keep = hw::Current();
    hw::PowerInfo pw; pw.thermal = hw::ThermalState::Serious; pw.lowPowerMode = true;
    hw::SetPower(pw);
    CHECK(m::Thermal() == hw::ThermalState::Serious && m::LowPowerMode());
    hw::SetCurrent(keep);
}

static void HardwareTests() {
    RUN_SUITE("hardware: GPU class from the name");
    CHECK(hw::GpuClassFromName("Adreno (TM) 740") == hw::GpuClass::High);
    CHECK(hw::GpuClassFromName("Adreno (TM) 619") == hw::GpuClass::Mid);
    CHECK(hw::GpuClassFromName("Adreno (TM) 506") == hw::GpuClass::Low);
    CHECK(hw::GpuClassFromName("Mali-G710 MC10") == hw::GpuClass::High);
    CHECK(hw::GpuClassFromName("Mali-G78") == hw::GpuClass::High);
    CHECK(hw::GpuClassFromName("Mali-G57 MC2") == hw::GpuClass::Mid);
    CHECK(hw::GpuClassFromName("Mali-G52") == hw::GpuClass::Mid);
    CHECK(hw::GpuClassFromName("Mali-T830") == hw::GpuClass::Low);
    CHECK(hw::GpuClassFromName("PowerVR Rogue GE8320") == hw::GpuClass::Low);
    CHECK(hw::GpuClassFromName("Apple A17 Pro GPU") == hw::GpuClass::High);
    CHECK(hw::GpuClassFromName("NVIDIA GeForce RTX 3060") == hw::GpuClass::Unknown);

    RUN_SUITE("hardware: the phone tier rule, and PickProfile uses it for phones");
    const std::uint64_t GB = 1024ull * 1024 * 1024;
    hw::Snapshot s; s.device.form = hw::FormFactor::Phone; s.cpu.logicalThreads = 8; s.memory.totalBytes = 8 * GB; s.device.gpuClass = hw::GpuClass::High;
    CHECK(hw::PickProfile(s).profile == hw::Profile::High);
    s.memory.totalBytes = 4 * GB; CHECK(hw::PickProfile(s).profile == hw::Profile::Medium);   // fast GPU, 4 GB
    s.memory.totalBytes = 2 * GB; CHECK(hw::PickProfile(s).profile == hw::Profile::Low);
    s.memory.totalBytes = 6 * GB; s.device.gpuClass = hw::GpuClass::Low; CHECK(hw::PickProfile(s).profile == hw::Profile::Low);
    s.device.gpuClass = hw::GpuClass::Unknown; CHECK(hw::PickProfile(s).profile == hw::Profile::Medium);
    s.cpu.logicalThreads = 2; CHECK(hw::PickProfile(s).profile == hw::Profile::Low);
    s.cpu.logicalThreads = 8; s.device.gpuClass = hw::GpuClass::High; s.renderer.backend = "Software"; s.renderer.gpu = false;
    CHECK(hw::PickProfile(s).profile == hw::Profile::Low);
    hw::Snapshot desk; desk.memory.totalBytes = 4 * GB;   // the same 4 GB on a desktop: the PC rule (Low under 6 GB) still holds
    CHECK(hw::PickProfile(desk).profile == hw::Profile::Low);
    CHECK(hw::Report(s).find("Device") != std::string::npos && hw::Report(desk).find("\nDevice\n") == std::string::npos);

    RUN_SUITE("hardware: the platform probe fills the snapshot");
    hw::SetPlatformProbe([](hw::Snapshot& sn) { sn.device.form = hw::FormFactor::Tablet; sn.device.model = "Probe Tab"; sn.power.lowPowerMode = true; });
    hw::DetectOptions o; o.gpus = false;
    const hw::Snapshot got = hw::Detect(o);
    CHECK(got.device.form == hw::FormFactor::Tablet && got.device.model == "Probe Tab" && got.power.lowPowerMode);
    hw::SetPlatformProbe(nullptr);
    CHECK(hw::Detect(o).device.form == hw::FormFactor::Desktop);
}

static void SettingsTests() {
    RUN_SUITE("mobile settings: defaults write nothing, every field round-trips");
    const m::Settings d;
    CHECK(m::WriteSettings(d).empty());
    m::Settings a;
    a.orientations = m::kOrientLandscape; a.startOrientation = m::Orientation::LandscapeRight; a.safeArea = m::SafeAreaMode::Ignore;
    a.touchControls = m::TouchControlsDefault::JoystickAndButtons;
    a.power.fpsCap = 30; a.power.lowerQualityOnBattery = false; a.power.lowBatteryLevel = 0.15f; a.power.lowerQualityWhenHot = false;
    a.power.pauseRenderingWhenIdle = false; a.power.idleSeconds = 45.5f;
    a.tierQuality[0] = 0; a.tierQuality[1] = 0; a.tierQuality[2] = 1;
    a.SetRequest(m::Permission::Camera, true); a.SetRequest(m::Permission::Bluetooth, true);
    a.android.packageId = "com.acme.game"; a.android.versionCode = 42; a.android.versionName = "1.4"; a.android.minSdk = 26; a.android.targetSdk = 36;
    a.android.icon = "Assets/icon.png"; a.android.keystorePath = "keys/release.jks"; a.android.keyAlias = "upload";
    a.android.keystorePasswordEnv = "MY_STORE_PASS"; a.android.keyPasswordEnv = "MY_KEY_PASS"; a.android.internet = false;
    a.ios.bundleId = "com.acme.game"; a.ios.teamId = "ABCDE12345"; a.ios.version = "1.4.0"; a.ios.build = "77"; a.ios.deploymentTarget = "16.0";
    a.ios.usage[(int)m::Permission::Camera] = "To scan = QR codes"; a.ios.usage[(int)m::Permission::Bluetooth] = "Pads";
    a.ios.icon = "Assets/ios.png"; a.ios.launchColor = "#112233"; a.ios.signing = m::IosSigning::Manual; a.ios.profileName = "Acme Dist";
    const std::string text = m::WriteSettings(a);
    m::Settings b;
    std::istringstream in(text); std::string line; int lines = 0;
    while (std::getline(in, line)) { const auto eq = line.find('='); std::string w; CHECK(m::ApplySettingLine(b, line.substr(0, eq), line.substr(eq + 1), &w)); CHECK(w.empty()); ++lines; }
    CHECK(b == a && lines >= 30);
    CHECK(m::WriteSettings(b) == text);
    {   // game.okayconfig gets only the run-time part: no keystore path, ids or versions in a shipped game
        const std::string rt = m::WriteRuntimeSettings(a);
        CHECK(rt.find("keystore") == std::string::npos && rt.find("android_package") == std::string::npos && rt.find("ios_team") == std::string::npos);
        CHECK(rt.find("mobile_orientations=") != std::string::npos && rt.find("mobile_ios_usage_camera=To scan") != std::string::npos);
        m::Settings back; std::istringstream rin(rt); std::string l;
        while (std::getline(rin, l)) { const auto eq = l.find('='); m::ApplySettingLine(back, l.substr(0, eq), l.substr(eq + 1)); }
        CHECK(back.power == a.power && back.orientations == a.orientations && back.permissions == a.permissions && back.android == m::AndroidSettings{});
        CHECK(m::WriteRuntimeSettings(d).empty());
    }

    RUN_SUITE("mobile settings: bad lines keep the old value and say why; passwords are refused");
    m::Settings c; std::string w;
    CHECK(m::ApplySettingLine(c, "mobile_fps_cap", "45", &w) && c.power.fpsCap == 60 && !w.empty());
    w.clear(); CHECK(m::ApplySettingLine(c, "mobile_android_version_code", "abc", &w) && c.android.versionCode == 1 && !w.empty());
    w.clear(); CHECK(m::ApplySettingLine(c, "mobile_android_keystore_password", "hunter2", &w) && w.find("not stored") != std::string::npos);
    CHECK(m::WriteSettings(c).find("hunter2") == std::string::npos);
    w.clear(); CHECK(m::ApplySettingLine(c, "mobile_tier_quality", "0,1", &w) && c.tierQuality[2] == 2 && !w.empty());
    CHECK(!m::ApplySettingLine(c, "company", "x") && !m::ApplySettingLine(c, "mobile_unknown_thing", "1"));

    RUN_SUITE("mobile settings: validation with plain error text");
    CHECK(m::IsValidAndroidPackageId("com.acme.game_2") && !m::IsValidAndroidPackageId("game") && !m::IsValidAndroidPackageId("com.1acme") &&
          !m::IsValidAndroidPackageId("com..acme") && !m::IsValidAndroidPackageId("com.ac-me"));
    CHECK(m::IsValidIosBundleId("com.acme-games.Game1") && !m::IsValidIosBundleId("com_acme.game") && !m::IsValidIosBundleId("game") && !m::IsValidIosBundleId(".com.a"));
    CHECK(m::IsValidAppleTeamId("ABCDE12345") && !m::IsValidAppleTeamId("abcde12345") && !m::IsValidAppleTeamId("ABC"));
    CHECK(m::IsValidAppleVersion("1") && m::IsValidAppleVersion("1.2.3") && !m::IsValidAppleVersion("1.2.3.4") && !m::IsValidAppleVersion("1.a") && !m::IsValidAppleVersion(""));
    CHECK(!m::HasErrors(m::Validate(d, m::Target::Any)));
    m::Settings bad;
    bad.android.packageId = "game"; bad.android.keystorePath = "k.jks"; bad.android.targetSdk = 23;
    bad.ios.bundleId = "bad_id"; bad.ios.signing = m::IosSigning::Manual; bad.ios.launchColor = "black";
    bad.SetRequest(m::Permission::Camera, true); bad.SetRequest(m::Permission::Notifications, true);
    const auto issues = m::Validate(bad, m::Target::Any);
    auto has = [&](const std::string& field, const std::string& words) {
        for (const auto& i : issues) if (i.field == field && i.text.find(words) != std::string::npos && i.error) return true;
        return false;
    };
    CHECK(has("android.packageId", "at least two parts"));
    CHECK(has("android.keyAlias", "key alias"));
    CHECK(has("android.targetSdk", "not be lower"));
    CHECK(has("ios.bundleId", "not valid"));
    CHECK(has("ios.usage.camera", "NSCameraUsageDescription"));
    CHECK(has("ios.profileName", "provisioning profile"));
    CHECK(has("ios.launchColor", "#RRGGBB"));
    bool notifUsage = false; for (const auto& i : issues) if (i.field == "ios.usage.notifications") notifUsage = true;
    CHECK(!notifUsage);   // iOS needs no text for notifications
    const auto androidOnly = m::Validate(bad, m::Target::Android);
    bool iosInAndroid = false; for (const auto& i : androidOnly) if (i.field.rfind("ios.", 0) == 0) iosInAndroid = true;
    CHECK(!iosInAndroid);
    m::Settings empty; empty.orientations = 0;
    CHECK(m::HasErrors(m::Validate(empty, m::Target::Any)));
    CHECK(m::AndroidManifestPermissions(m::Permission::Location).size() == 2 && std::string(m::IosUsageKey(m::Permission::Notifications)).empty());

    RUN_SUITE("mobile settings: applied at start");
    m::ResetSession();
    m::Settings run; run.orientations = m::kOrientPortrait; run.ios.usage[(int)m::Permission::Microphone] = "Voice chat"; run.safeArea = m::SafeAreaMode::Ignore;
    UISafeInsets().top = 0.1f;
    m::ApplyAtStart(run);
    CHECK(m::AllowedOrientations() == m::kOrientPortrait && m::RationaleText(m::Permission::Microphone) == "Voice chat" && UISafeInsets().top == 0.0f);
    m::ResetSession();

    RUN_SUITE("mobile settings travel in project.okayproj");
    oked::ProjectSettings ps; ps.mobile = a;
    oked::ProjectSettings back; oked::ParseProjectSettings(back, oked::WriteProjectSettings(ps));
    CHECK(back.mobile == a);
    oked::ProjectSettings plain; CHECK(oked::WriteProjectSettings(plain).find("mobile_") == std::string::npos);
}

static void PowerTests() {
    RUN_SUITE("battery rule");
    m::PowerSettings s; m::PowerInputs in; in.baseQuality = 2;
    m::PowerDecision dcs = m::DecidePower(in, s);
    CHECK(dcs.fpsCap == 60 && dcs.quality == 2 && !dcs.idle && dcs.reason == "normal");
    in.batteryLevel = 0.1f; dcs = m::DecidePower(in, s);
    CHECK(dcs.fpsCap == 30 && dcs.quality == 1);
    in.charging = true; dcs = m::DecidePower(in, s);
    CHECK(dcs.fpsCap == 60 && dcs.quality == 2);   // plugged in: no saving
    in.charging = false; in.batteryLevel = -1.0f; dcs = m::DecidePower(in, s);
    CHECK(dcs.fpsCap == 60);                       // unknown battery (a desktop): no saving
    in.lowPowerMode = true; dcs = m::DecidePower(in, s);
    CHECK(dcs.fpsCap == 30 && dcs.quality == 1);
    in.thermal = hw::ThermalState::Serious; dcs = m::DecidePower(in, s);
    CHECK(dcs.quality == 0 && dcs.reason.find("hot") != std::string::npos);   // the two add up
    in.lowPowerMode = false; in.thermal = hw::ThermalState::Critical; dcs = m::DecidePower(in, s);
    CHECK(dcs.quality == 0 && dcs.fpsCap == 30);
    in.thermal = hw::ThermalState::Nominal; in.secondsSinceInput = 31.0f; dcs = m::DecidePower(in, s);
    CHECK(dcs.idle && dcs.fpsCap == 1);
    in.keepDrawing = true; CHECK(!m::DecidePower(in, s).idle);
    s.fpsCap = 0; in.secondsSinceInput = 0; in.keepDrawing = false;
    CHECK(m::DecidePower(in, s).fpsCap == 0);       // uncapped
    in.lowPowerMode = true; CHECK(m::DecidePower(in, s).fpsCap == 30);   // uncapped still drops to 30
    s.lowerQualityWhenHot = false; in.lowPowerMode = false; in.thermal = hw::ThermalState::Critical; in.baseQuality = 2;
    CHECK(m::DecidePower(in, s).quality == 2);
}

static void PathTests() {
    RUN_SUITE("paths: phone folders");
    Paths::Env e; e.home = "/data/user/0/com.acme"; e.filesDir = "/data/user/0/com.acme/files/"; e.cacheDir = "/data/user/0/com.acme/cache";
    using PP = Paths::Platform;
    CHECK(Paths::UserDataDirFor(PP::Android, e, "Game") == "/data/user/0/com.acme/files");
    CHECK(Paths::ConfigDirFor(PP::Android, e, "Game") == "/data/user/0/com.acme/files/config");
    CHECK(Paths::CacheDirFor(PP::Android, e, "Game") == "/data/user/0/com.acme/cache");
    CHECK(Paths::LogDirFor(PP::Android, e, "Game") == "/data/user/0/com.acme/files/logs");
    Paths::Env e2; e2.home = "/data/user/0/com.acme";
    CHECK(Paths::UserDataDirFor(PP::Android, e2, "Game") == "/data/user/0/com.acme/files");
    Paths::Env i; i.home = "/var/mobile/Containers/Data/Application/ABC";
    CHECK(Paths::UserDataDirFor(PP::IOS, i, "Game") == "/var/mobile/Containers/Data/Application/ABC/Library/Application Support");
    CHECK(Paths::CacheDirFor(PP::IOS, i, "Game") == "/var/mobile/Containers/Data/Application/ABC/Library/Caches");
    CHECK(Paths::LogDirFor(PP::IOS, i, "Game") == "/var/mobile/Containers/Data/Application/ABC/Library/Caches/logs");
    Paths::Env l; l.home = "/home/u";
    CHECK(Paths::UserDataDirFor(PP::Linux, l, "Game") == "/home/u/.local/share/Game");   // desktop unchanged
    // The platform this test was built for (it also runs on the Windows test machine, where it is not Linux).
#if defined(_WIN32)
    CHECK(Paths::CurrentPlatform() == PP::Windows);
#elif defined(__APPLE__)
    CHECK(Paths::CurrentPlatform() == PP::MacOS);
#else
    CHECK(Paths::CurrentPlatform() == PP::Linux);
#endif

    RUN_SUITE("paths: the asset reader seam");
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "okay_test_mobile_assets";
    fs::remove_all(dir); fs::create_directories(dir / "sub");
    { std::ofstream f(dir / "sub" / "a.txt", std::ios::binary); f << "hello\0x"; }
    const std::string oldBase = Paths::AssetBaseDir();
    Paths::SetAssetBaseDir(dir.string());
    std::string bytes;
    CHECK(std::string(Paths::Assets().Name()) == "files");
    CHECK(Paths::AssetExists("sub/a.txt") && Paths::ReadAsset("sub/a.txt", bytes) && bytes == "hello");
    CHECK(!Paths::AssetExists("nope.txt") && !Paths::ReadAsset("nope.txt", bytes) && bytes.empty());
    std::vector<std::string> names; CHECK(Paths::Assets().List("sub", names) && names.size() == 1 && names[0] == "a.txt");
    struct Fake : Paths::AssetReader {
        const char* Name() const override { return "apk"; }
        bool Exists(const std::string& r) override { return r == "x"; }
        bool Read(const std::string& r, std::string& b) override { b = r == "x" ? "packed" : ""; return r == "x"; }
    } fake;
    Paths::SetAssetReader(&fake);
    CHECK(Paths::ReadAsset("x", bytes) && bytes == "packed" && !Paths::AssetExists("sub/a.txt"));
    Paths::SetAssetReader(nullptr);
    CHECK(Paths::AssetExists("sub/a.txt"));
    Paths::SetAssetBaseDir(oldBase);
    fs::remove_all(dir);
}

static void NotificationTests() {
    RUN_SUITE("notifications and links: the rules, the seam, the opened event");
    m::ResetSession(); m::SetServices(nullptr); device::Reset();
    m::Notification n; n.id = "daily.reward-1"; n.title = "Your reward is ready"; n.body = "Come back for it"; n.payload = "{\"screen\":\"shop\"}";
    CHECK(m::CheckNotification(n).empty());
    { m::Notification b = n; b.id = ""; CHECK(!m::CheckNotification(b).empty()); }
    { m::Notification b = n; b.id = "has space"; CHECK(!m::CheckNotification(b).empty()); }
    { m::Notification b = n; b.id = std::string(65, 'a'); CHECK(!m::CheckNotification(b).empty()); }
    { m::Notification b = n; b.channel = "bad/channel"; CHECK(!m::CheckNotification(b).empty()); }
    { m::Notification b = n; b.title = ""; b.body = ""; CHECK(!m::CheckNotification(b).empty()); }
    { m::Notification b = n; b.title = ""; CHECK(m::CheckNotification(b).empty()); }   // a text alone is enough
    { m::Notification b = n; b.payload = std::string(m::kMaxNotificationPayload, 'p'); CHECK(m::CheckNotification(b).empty());
      b.payload += "p"; CHECK(!m::CheckNotification(b).empty()); }
    { m::Notification b = n; b.body = std::string(m::kMaxNotificationText + 1, 'b'); CHECK(!m::CheckNotification(b).empty()); }
    { const m::Notification d = m::WithNotificationDefaults(n); CHECK(d.channel == "game" && d.channelName == "Game"); }
    { m::Notification c = n; c.channel = "events"; const m::Notification d = m::WithNotificationDefaults(c); CHECK(d.channel == "events" && d.channelName == "events"); }

    // The desktop logs every call and says it could not (no phone notifications there).
    CHECK(!m::PostNotification(n) && m::Desktop().notifications.size() == 1 && m::Desktop().notifications[0].channel == "game");
    CHECK(!m::ScheduleNotification(n, 60) && m::Desktop().scheduled.size() == 1 && m::Desktop().scheduled[0].second == 60);
    CHECK(!m::CancelNotification(n.id) && m::Desktop().cancelledNotifications.size() == 1);
    // Wrong input never reaches the platform.
    { m::Notification b = n; b.id = ""; CHECK(!m::PostNotification(b)); }
    CHECK(!m::ScheduleNotification(n, 0) && !m::ScheduleNotification(n, m::kMaxNotificationDelaySeconds + 1));
    CHECK(!m::CancelNotification("no spaces allowed"));
    CHECK(m::Desktop().notifications.size() == 1 && m::Desktop().scheduled.size() == 1 && m::Desktop().cancelledNotifications.size() == 1);

    // A simulator that can notify: true, and the payload comes back as on_notification_opened when the player taps it.
    m::DesktopServices sim; sim.name = "simulator"; sim.canNotify = true; sim.canOpenUrl = true;
    m::SetServices(&sim);
    CHECK(m::PostNotification(n) && sim.notifications.size() == 1 && sim.notifications[0].payload == n.payload);
    CHECK(m::ScheduleNotification(n, m::kMaxNotificationDelaySeconds) && sim.scheduled.back().second == m::kMaxNotificationDelaySeconds);
    CHECK(m::CancelNotification(n.id) && sim.cancelledNotifications.back() == n.id);
    device::Reset();
    m::PostNotificationOpened(n.id, n.payload);
    CHECK(HasEvent(device::TakeEvents(), "on_notification_opened", n.payload));
    CHECK(m::LastNotificationOpened().first == n.id && m::LastNotificationOpened().second == n.payload);

    // Links: web and mail only (RFC 3986 scheme syntax), no spaces or control characters.
    CHECK(m::CheckOpenUrl("https://okayspace.example/news?id=1").empty() && m::CheckOpenUrl("HTTP://host").empty());
    CHECK(m::CheckOpenUrl("mailto:help@example.com").empty());
    for (const char* bad : {"", "javascript:alert(1)", "file:///etc/passwd", "intent://x#Intent;end", "https://", "https:///path",
                            "https://host/a b", "mailto:", "://x", "1http://x", "ht tp://x", "content://media/1"})
        CHECK(!m::CheckOpenUrl(bad).empty());
    CHECK(!m::CheckOpenUrl(std::string("https://host/") + std::string(4096, 'a')).empty());
    CHECK(m::OpenUrl("https://okayspace.example/") && sim.openedUrls.size() == 1);
    CHECK(!m::OpenUrl("javascript:alert(1)") && sim.openedUrls.size() == 1);   // refused before the platform sees it
    m::SetServices(nullptr);
    CHECK(!m::OpenUrl("https://okayspace.example/") && m::Desktop().openedUrls.size() == 1);
    m::ResetSession(); device::Reset();
    CHECK(m::Desktop().notifications.empty() && m::LastNotificationOpened().first.empty());
}

static void ScriptTests() {
    RUN_SUITE("Device.* calls from OkayScript, and the permission event reaches a script");
    m::ResetSession(); device::Reset();
    for (const char* n : {"device_vibrate", "device_vibrate_pattern", "device_permission", "device_request_permission", "device_lock_orientation",
                          "device_allow_orientations", "device_keep_screen_on", "device_open_app_settings", "device_share_text", "thermal_state",
                          "low_power_mode", "device_tier", "device_model", "device_kind", "device_permission_rationale",
                          "device_show_keyboard", "device_hide_keyboard", "device_notify", "device_notify_later",
                          "device_cancel_notification", "device_open_url"}) {
        const ScriptApiEntry* e = FindScriptApi(n);
        CHECK(e != nullptr && e && e->typedType == "Device");
    }
    Scene s("Mobile"); s.physicsEnabled = false;
    GameObject* go = s.CreateGameObject("Logic");
    auto* sc = go->AddComponent<ScriptComponent>("okayscript");
    m::DesktopServices sim; sim.name = "simulator"; sim.asksPermissions = true; sim.canVibrate = true;
    m::SetServices(&sim);
    CHECK(sc->LoadSource(
        "var vib = 0\nvar status = \"\"\nvar kind = \"\"\nvar result = \"\"\nvar heat = \"\"\n"
        "function on_permission_result(r) { result = r }\n"
        "function on_start() {\n"
        "  if (device_vibrate(25, 0.5)) { vib = 1 }\n"
        "  status = device_permission(\"camera\")\n"
        "  device_request_permission(\"camera\")\n"
        "  device_lock_orientation(\"portrait\")\n"
        "  kind = device_kind()\n"
        "  heat = thermal_state()\n"
        "}\n"));
    s.Start();
    s.Update(1.0f / 60.0f);
    DispatchDeviceEvents(s, device::TakeEvents());
    auto* vm = sc->VM();
    CHECK(vm != nullptr);
    if (vm) {
        CHECK(vm->GetGlobal("vib").AsFloat() == 1.0f);
        CHECK(vm->GetGlobal("status").AsString() == "not_determined");
        CHECK(vm->GetGlobal("result").AsString() == "camera:granted");
        CHECK(vm->GetGlobal("kind").AsString() == "desktop" && vm->GetGlobal("heat").AsString() == "nominal");
    }
    CHECK(sim.vibrations.size() == 1 && sim.vibrations[0].pattern[0] == 25 && sim.allowedOrientations == m::kOrientPortrait);

    // The PascalCase handler names work too (like OnCollisionEnter beside on_collision_enter).
    CHECK(sc->LoadSource("var p = 0\nvar low = 0\nvar r = \"\"\nfunction on_application_pause(x) { if (x) { p = 1 } }\nfunction on_low_memory() { low = 1 }\n"
                         "function on_permission_result(s) { r = s }\n"));
    s.Start(); s.Update(1.0f / 60.0f);
    device::Post("on_application_pause", "true"); device::Post("on_low_memory"); m::PostPermissionResult(m::Permission::Photos, m::PermissionStatus::Denied);
    DispatchDeviceEvents(s, device::TakeEvents());
    vm = sc->VM();
    CHECK(vm && vm->GetGlobal("p").AsFloat() == 1.0f && vm->GetGlobal("low").AsFloat() == 1.0f && vm->GetGlobal("r").AsString() == "photos:denied");

    // Notifications and links from a script; the tap's payload reaches on_notification_opened / OnNotificationOpened.
    sim.canNotify = true; sim.canOpenUrl = true;
    Scene s2("MobileNotify"); s2.physicsEnabled = false;   // a fresh scene, so start() runs
    sc = s2.CreateGameObject("Logic")->AddComponent<ScriptComponent>("okayscript");
    CHECK(sc->LoadSource("var posted = 0\nvar later = 0\nvar opened = \"\"\nvar link = 0\n"
                         "function on_notification_opened(p) { opened = p }\n"
                         "function on_start() {\n"
                         "  if (device_notify(\"reward\", \"Reward\", \"Ready\", \"shop\")) { posted = 1 }\n"
                         "  if (device_notify_later(\"lives\", \"Lives\", \"Full again\", 600)) { later = 1 }\n"
                         "  device_cancel_notification(\"lives\")\n"
                         "  if (device_open_url(\"https://okayspace.example/help\")) { link = 1 }\n"
                         "}\n"));
    s2.Start(); s2.Update(1.0f / 60.0f);
    m::PostNotificationOpened("reward", "shop");
    DispatchDeviceEvents(s2, device::TakeEvents());
    vm = sc->VM();
    CHECK(vm && vm->GetGlobal("posted").AsFloat() == 1.0f && vm->GetGlobal("later").AsFloat() == 1.0f && vm->GetGlobal("link").AsFloat() == 1.0f);
    CHECK(vm && vm->GetGlobal("opened").AsString() == "shop");
    CHECK(sim.notifications.size() == 1 && sim.notifications[0].body == "Ready" && sim.scheduled.size() == 1 && sim.scheduled[0].second == 600);
    CHECK(sim.cancelledNotifications.size() == 1 && sim.openedUrls.size() == 1);
    CHECK(sc->LoadSource("var o = \"\"\nfunction on_notification_opened(p) { o = p }\n"));   // the event by its own name (OkayEngine API: no second spelling)
    s2.Start(); s2.Update(1.0f / 60.0f);
    m::PostNotificationOpened("reward", "inbox");
    DispatchDeviceEvents(s2, device::TakeEvents());
    vm = sc->VM();
    CHECK(vm && vm->GetGlobal("o").AsString() == "inbox");
    m::SetServices(nullptr); m::ResetSession(); device::Reset();
}

int main() {
    RUN_SUITE("mobile");
    LifecycleTests();
    EventTests();
    RuleTests();
    ServiceTests();
    NotificationTests();
    HardwareTests();
    SettingsTests();
    PowerTests();
    PathTests();
    ScriptTests();
    TEST_MAIN_RESULT();
}
