// The iOS port's pure pieces, on Linux, wired into the engine's shared mobile layer: UIKit lifecycle -> the shared
// platform::Lifecycle and its events, touch ids, safe area / orientation -> UISafeInsets and the events, permission mapping,
// device status / power / probe facts, haptics, GameController pad mapping, Info.plist text from mobile::Settings, the bundle as
// Paths::AssetReader and PrefPath, the mobile::Services implementation, and the backend over a fake host. The Objective-C++ in
// platform/ios/app is NOT compiled here (no Mac): these tests cover only what the .mm files hand their work to.
#include "../../../tests/test_framework.hpp"
#include "IosBackend.hpp"
#include "IosInfoPlist.hpp"
#include "IosPackage.hpp"
#include "okay/Core/ImageDecode.hpp"
#include "okay/Platform/Mobile.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace okay;
using namespace okay::ios;
using ET = okay::platform::EventType;

namespace {

bool Has(const std::string& s, const std::string& p) { return s.find(p) != std::string::npos; }
template <class V, class T> bool Contains(const V& v, T x) { for (const auto& e : v) if (e == x) return true; return false; }

struct FakeAudio : platform::PullAudioHost {
    bool started = false, stopped = false;
    bool Format(platform::AudioOutputFormat& o) override { o = platform::AudioOutputFormat{48000, 2}; return true; }
    bool Start(platform::PullAudioDevice*, std::string&) override { started = true; return true; }
    void Stop(platform::PullAudioDevice*) override { stopped = true; }
};

struct FakeHost : IosHost {
    FakeAudio audio;
    std::string home, resources, clip;
    std::vector<HapticPlan> haptics;
    int hapticStops = 0;
    PermissionStatus status[(int)Permission::Count] = {};
    bool usageKeys[(int)Permission::Count] = {};
    int prompts = 0;
    bool keepAwake = false, keyboard = false;
    std::uint32_t orient = 0;
    std::string shared, sharedSubject;
    DeviceReport report;
    void* MetalLayer() override { return this; }
    platform::PullAudioHost* Audio() override { return &audio; }
    std::string Home() override { return home; }
    std::string ResourceRoot() override { return resources; }
    bool SetClipboard(const std::string& t) override { clip = t; return true; }
    std::string GetClipboard() override { return clip; }
    DeviceReport Device() override { return report; }
    // services
    void PlayHaptics(const std::vector<HapticPlan>& p) override { haptics.insert(haptics.end(), p.begin(), p.end()); }
    void StopHaptics() override { ++hapticStops; }
    PermissionStatus Permission(okay::ios::Permission p) override { return status[(int)p]; }
    bool HasUsageKey(okay::ios::Permission p) override { return usageKeys[(int)p]; }
    void RequestPermission(okay::ios::Permission p, std::function<void(PermissionStatus)> done) override {
        ++prompts; status[(int)p] = PermissionStatus::Granted; done(status[(int)p]);
    }
    bool SetOrientations(std::uint32_t b) override { orient = b; return true; }
    bool SetKeepAwake(bool on) override { keepAwake = on; return true; }
    bool OpenSettings() override { return true; }
    bool ShareText(const std::string& t, const std::string& subj) override { shared = t; sharedSubject = subj; return true; }
    bool ShowKeyboard(bool on) override { keyboard = on; return true; }
    std::vector<mobile::KeyboardKind> kinds;   // UITextInputTraits asked for, in order
    bool SetKeyboardKind(mobile::KeyboardKind k) override { kinds.push_back(k); return true; }
    std::vector<std::pair<mobile::Notification, int>> notes;
    std::vector<std::string> cancelled, urls;
    bool PostNotification(const mobile::Notification& n, int delay) override { notes.emplace_back(n, delay); return true; }
    bool CancelNotification(const std::string& id) override { cancelled.push_back(id); return true; }
    bool OpenUrl(const std::string& u) override { urls.push_back(u); return true; }
};

std::vector<platform::Event> Drain(IosBackend& b) {
    std::vector<platform::Event> v; platform::Event e;
    while (b.PollEvent(e)) v.push_back(e);
    return v;
}
int Count(const std::vector<platform::Event>& v, ET t) { int n = 0; for (const auto& e : v) n += e.type == t; return n; }
const platform::Event* Find(const std::vector<platform::Event>& v, ET t) { for (const auto& e : v) if (e.type == t) return &e; return nullptr; }

} // namespace

int main() {
    // ---- Lifecycle: UIKit callbacks through the shared platform::Lifecycle ---------------------------------------------
    {
        using V = std::vector<ET>;
        IosLifecycle l;
        CHECK(!l.ShouldRender() && !l.Started());
        CHECK(l.Feed(UiEvent::SceneWillConnect, 0).empty() && l.ShouldRender());
        CHECK(l.Feed(UiEvent::SceneDidBecomeActive, 1) == V{ET::WindowFocusGained} && l.Focused());
        CHECK(l.Feed(UiEvent::SceneDidBecomeActive, 2).empty());   // repeats are dropped
        CHECK(l.Feed(UiEvent::SceneWillResignActive, 3) == (V{ET::WindowFocusLost, ET::AppWillSuspend}) && l.ShouldRender());
        CHECK(l.Feed(UiEvent::SceneWillResignActive, 4).empty());
        CHECK(l.Feed(UiEvent::SceneDidEnterBackground, 5) == (V{ET::AppWillSuspend, ET::AppSuspended}) && !l.ShouldRender() && l.InBackground());
        CHECK(l.Shared().SuspendReady());   // no deferral on iOS: SaveDone follows at once
        CHECK(l.Feed(UiEvent::SceneWillEnterForeground, 6) == V{ET::AppWillResume} && !l.ShouldRender());
        CHECK(l.Feed(UiEvent::SceneDidBecomeActive, 7) == (V{ET::WindowFocusGained, ET::AppResumed}) && l.ShouldRender());
        // Straight from active to the background: focus lost, will-suspend, suspended.
        CHECK(l.Feed(UiEvent::SceneDidEnterBackground, 8) == (V{ET::WindowFocusLost, ET::AppWillSuspend, ET::AppSuspended}));
        CHECK(l.Feed(UiEvent::MemoryWarning, 9) == V{ET::AppLowMemory});
        CHECK(l.Feed(UiEvent::WillTerminate, 10) == (V{ET::AppTerminating, ET::Quit}));
        CHECK(l.Feed(UiEvent::WillTerminate, 11).empty());
        IosLifecycle d;
        d.Feed(UiEvent::SceneWillConnect, 0); d.Feed(UiEvent::SceneDidBecomeActive, 0);
        CHECK(Contains(d.Feed(UiEvent::SceneDidDisconnect, 1), ET::AppSuspended) && !d.ShouldRender());
        // The game loop's shared rules read these events the same way as on Android: pause, save, resume.
        platform::AppRunState run;
        CHECK(run.OnEvent(ET::AppWillSuspend).pauseChanged && run.Paused());
        CHECK(run.OnEvent(ET::AppSuspended).saveNow && !run.ShouldRender());
        CHECK(run.OnEvent(ET::AppResumed).pauseChanged && !run.Paused());
    }

    // ---- Touch ids -------------------------------------------------------------------------------------------------
    {
        TouchIds t; t.SetView(1170, 2532, 3.0f);
        std::vector<platform::Event> ev;
        t.Feed(0x1000, TouchPhase::Began, 100.0f, 200.0f, 5, ev);
        CHECK(ev.size() == 1 && ev[0].type == platform::EventType::FingerDown && ev[0].fingerId == 0 && ev[0].x == 300 && ev[0].y == 600);
        CHECK_NEAR(ev[0].fx, 300.0f / 1170.0f, 1e-6f);
        t.Feed(0x2000, TouchPhase::Began, 10.0f, 10.0f, 6, ev);
        CHECK(ev.back().fingerId == 1 && t.Active() == 2);
        ev.clear();
        t.Feed(0x1000, TouchPhase::Stationary, 100.0f, 200.0f, 7, ev);
        t.Feed(0x1000, TouchPhase::Moved, 100.0f, 200.0f, 7, ev);   // no pixel change: nothing
        CHECK(ev.empty());
        t.Feed(0x1000, TouchPhase::Moved, 101.0f, 200.0f, 8, ev);
        CHECK(ev.size() == 1 && ev[0].type == platform::EventType::FingerMotion && ev[0].x == 303);
        t.Feed(0x1000, TouchPhase::Ended, 101.0f, 200.0f, 9, ev);
        CHECK(ev.back().type == platform::EventType::FingerUp && ev.back().fingerId == 0 && t.IdOf(0x1000) == -1);
        // A reused address after the end is a new touch and takes the lowest free id again.
        t.Feed(0x1000, TouchPhase::Began, 1.0f, 1.0f, 10, ev);
        CHECK(ev.back().fingerId == 0);
        t.Feed(0x3000, TouchPhase::Moved, 1.0f, 1.0f, 11, ev);   // unknown touch: ignored
        CHECK(ev.back().type == platform::EventType::FingerDown);
        ev.clear();
        t.Feed(0x2000, TouchPhase::Cancelled, 10.0f, 10.0f, 12, ev);
        CHECK(ev.size() == 1 && ev[0].type == platform::EventType::FingerUp && ev[0].fingerId == 1);
        ev.clear();
        t.CancelAll(13, ev);
        CHECK(ev.size() == 1 && t.Active() == 0);
        for (int i = 0; i < TouchIds::kMaxTouches + 3; ++i) t.Feed(0x9000 + (std::uintptr_t)i, TouchPhase::Began, 0, 0, 14, ev);
        CHECK(t.Active() == TouchIds::kMaxTouches);
    }

    // ---- Display: scale, safe area, orientation -------------------------------------------------------------------------
    {
        InsetsPt notch; notch.top = 47; notch.bottom = 34;
        ViewMetrics m = ComputeMetrics(390, 844, 3.0f, notch, mobile::Orientation::Portrait);
        CHECK(m.widthPx == 1170 && m.heightPx == 2532);
        CHECK(m.safeX == 0 && m.safeY == 141 && m.safeW == 1170 && m.safeH == 2532 - 141 - 102);
        CHECK_NEAR(m.fracTop, 141.0f / 2532.0f, 1e-6f);
        CHECK_NEAR(m.fracBottom, 102.0f / 2532.0f, 1e-6f);
        CHECK(m.fracLeft == 0.0f && m.fracRight == 0.0f);
        InsetsPt land; land.left = 47; land.right = 47; land.bottom = 21;
        ViewMetrics l = ComputeMetrics(844, 390, 3.0f, land, mobile::Orientation::LandscapeRight);
        CHECK(l.safeX == 141 && l.safeW == 2532 - 282 && l.safeH == 1170 - 63);
        MetricsChange c = Compare(m, l);
        CHECK(c.size && c.safeArea && c.orientation);
        InsetsPt bad; bad.top = 1000;
        ViewMetrics b = ComputeMetrics(390, 844, 3.0f, bad, mobile::Orientation::Portrait);
        CHECK(b.safeY == 0 && b.safeH == b.heightPx && b.fracTop == 0.0f);   // nonsense insets fall back to the whole view
        CHECK(ComputeMetrics(0, 0, 0, InsetsPt(), mobile::Orientation::Portrait).widthPx == 1);
        // The fractions give the shared SafeArea the same pixels back.
        const mobile::SafeArea sa = mobile::SafeAreaFromFractions(1170, 2532, m.fracLeft, m.fracTop, m.fracRight, m.fracBottom);
        CHECK(std::lround(sa.y) == 141 && std::lround(sa.h) == m.safeH);
    }

    // ---- Permissions -----------------------------------------------------------------------------------------------------
    {
        using PS = PermissionStatus;
        CHECK(FromAv(AvStatus::Authorized) == PS::Granted && FromAv(AvStatus::NotDetermined) == PS::NotDetermined);
        CHECK(FromAv(AvStatus::Restricted) == PS::Restricted && FromAv(AvStatus::Denied) == PS::DeniedAlways);   // iOS asks once
        CHECK(FromCl(ClStatus::AuthorizedWhenInUse) == PS::Granted && FromCl(ClStatus::AuthorizedAlways) == PS::Granted);
        CHECK(FromUn(UnStatus::Provisional) == PS::Granted && FromUn(UnStatus::Denied) == PS::DeniedAlways);
        CHECK(FromPh(PhStatus::Limited) == PS::Granted && FromCm(CmStatus::Authorized) == PS::Granted);
        CHECK(FromCb(CbStatus::AllowedAlways) == PS::Granted && FromCb(CbStatus::NotDetermined) == PS::NotDetermined);
        CHECK(!CanRequest(Permission::Camera, PS::NotDetermined, false));   // no usage key: asking would end the app
        CHECK(CanRequest(Permission::Camera, PS::NotDetermined, true));
        CHECK(CanRequest(Permission::Notifications, PS::NotDetermined, false));   // needs no key
        CHECK(!CanRequest(Permission::Camera, PS::DeniedAlways, true));
    }

    // ---- Device status, power, probe facts, haptics ----------------------------------------------------------------------
    {
        DeviceReport r; r.battery = BatteryState::Unplugged; r.batteryLevel = 0.42f; r.net = NetPath::Cellular;
        r.languages = {"zh-Hans-CN", "en-US"}; r.thermal = hw::ThermalState::Serious; r.lowPower = true;
        device::Status s; s.appPaused = true;
        FillStatus(s, r);
        CHECK(s.fed && s.batteryLevel == 0.42f && !s.charging && s.connection == "cellular" && s.systemLanguage == "zh-Hans");
        CHECK(s.appPaused);   // left alone: mobile::OnPlatformEvent owns it
        r.battery = BatteryState::Unknown; FillStatus(s, r);
        CHECK(s.batteryLevel == -1.0f);
        r.battery = BatteryState::Full; r.batteryLevel = 1.0f; FillStatus(s, r);
        CHECK(s.charging && s.batteryLevel == 1.0f);
        const hw::PowerInfo pw = ToPower(r);
        CHECK(pw.thermal == hw::ThermalState::Serious && pw.lowPowerMode);
        CHECK(SystemLanguage({"pt-BR"}) == "pt-BR" && SystemLanguage({"de"}) == "de" && SystemLanguage({}).empty());
        CHECK(std::string(ConnectionName(NetPath::Wired)) == "wifi" && std::string(ConnectionName(NetPath::None)) == "none");
        DeviceFacts f; f.pad = false; f.machine = "iPhone16,1"; f.nativeW = 1179; f.nativeH = 2556; f.notch = true;
        f.gpuName = "Apple A17 Pro GPU"; f.ramBytes = 8ull << 30; f.cores = 6; f.osVersion = "18.1";
        hw::Snapshot snap; FillSnapshot(snap, f);
        CHECK(snap.device.form == hw::FormFactor::Phone && snap.device.manufacturer == "Apple" && snap.device.model == "iPhone16,1");
        CHECK(snap.device.screenW == 1179 && snap.device.screenH == 2556 && snap.device.notch);
        CHECK(snap.device.gpuClass == hw::GpuClass::High && snap.memory.totalBytes == (8ull << 30) && snap.cpu.logicalThreads == 6);
        CHECK(snap.os.family == "iOS" && snap.os.version == "18.1");
        f.pad = true; f.nativeW = 2732; f.nativeH = 2048; FillSnapshot(snap, f);
        CHECK(snap.device.form == hw::FormFactor::Tablet && snap.device.screenW == 2048);   // natural orientation
        HapticPlan h = PlanHaptic(0, 20, 0.9f);
        CHECK(!h.continuous && h.style == ImpactStyle::Heavy && h.intensity == 0.9f);
        CHECK(PlanHaptic(0, 20, 0.1f).style == ImpactStyle::Light && PlanHaptic(0, 20, 0.5f).style == ImpactStyle::Medium);
        h = PlanHaptic(0, 500, 2.0f);
        CHECK(h.continuous && h.intensity == 1.0f && h.seconds == 0.5f && h.sharpness > 0.69f);
        const std::vector<HapticPlan> pat = PlanVibration(mobile::MakeVibration("30,100,400", 0.5f));
        CHECK(pat.size() == 2 && pat[0].atMs == 0 && !pat[0].continuous && pat[1].atMs == 130 && pat[1].continuous && pat[1].seconds == 0.4f);
        CHECK(PlanVibration(mobile::MakeVibration("", 1.0f)).empty() && PlanVibration(mobile::MakeVibration(100, 0.0f)).empty());
    }

    // ---- GameController pads ---------------------------------------------------------------------------------------
    {
        CHECK(StickToAxis(1.0f, false) == 32767 && StickToAxis(-1.0f, false) == -32768 && StickToAxis(0.0f, false) == 0);
        CHECK(StickToAxis(1.0f, true) == -32768 && StickToAxis(-0.5f, true) == 16384);   // GameController +y up -> engine +y down
        CHECK(StickToAxis(2.0f, false) == 32767 && StickToAxis(0.0f / 0.0f, false) == 0);
        CHECK(TriggerToAxis(1.0f) == 32767 && TriggerToAxis(-0.1f) == 0 && TriggerToAxis(0.5f) == 16384);
        PadInfo info; info.vendorName = "DualSense Wireless Controller"; info.productCategory = "DualSense";
        info.hasBattery = true; info.batteryLevel = 0.5f; info.batteryState = PadBatteryState::Discharging; info.hasHaptics = true;
        IosGamepad g(7, info);
        CHECK(g.VendorId() == 0x054C && g.ProductId() == 0x0CE6 && std::string(g.Name()) == "DualSense Wireless Controller");
        CHECK(g.PowerLevel() == 2 && g.Bus() == 2 && g.InstanceId() == 7);
        PadSnapshot s; s.ly = 1.0f; s.rt = 1.0f; s.a = true; s.menu = true; s.options = true; s.left = true;
        g.SetState(s);
        CHECK(g.Axis(platform::GamepadAxis::LeftY) == -32768 && g.Axis(platform::GamepadAxis::TriggerRight) == 32767);
        CHECK(g.Button(platform::GamepadButton::A) && g.Button(platform::GamepadButton::Start) && g.Button(platform::GamepadButton::Back));
        CHECK(g.Button(platform::GamepadButton::DpadLeft) && !g.Button(platform::GamepadButton::B));
        CHECK(g.Rumble(100, 200, 50) && g.RumbleSerial() == 1 && g.RumbleHi() == 200);
        PadInfo clamp; clamp.attachedToDevice = true; clamp.productCategory = "MFi";
        IosGamepad c(8, clamp);
        CHECK(c.PowerLevel() == 4 && c.Bus() == 1 && c.VendorId() == 0 && !c.Rumble(1, 1, 1) && std::string(c.Name()) == "Game controller");
        PadInfo empty; empty.hasBattery = true; empty.batteryLevel = 0.01f; empty.batteryState = PadBatteryState::Discharging;
        CHECK(PowerFromBattery(empty) == 0);
        empty.batteryState = PadBatteryState::Full; CHECK(PowerFromBattery(empty) == 3);
    }

    // ---- Info.plist from the Mobile settings --------------------------------------------------------------------------------
    {
        mobile::Settings s;
        s.ios.bundleId = "com.okayspace.demo"; s.ios.version = "1.2.3"; s.ios.build = "45"; s.ios.launchColor = "#FF8000";
        s.orientations = mobile::kOrientLandscape;
        s.SetRequest(Permission::Camera, true); s.SetRequest(Permission::Microphone, true); s.SetRequest(Permission::Notifications, true);
        s.ios.usage[(int)Permission::Camera] = "Scan a QR code to join a friend's game.";
        s.ios.usage[(int)Permission::Microphone] = "Voice chat with your team.";
        s.ios.usage[(int)Permission::Location] = "Not asked for, so not written.";
        CHECK(!mobile::HasErrors(mobile::Validate(s, mobile::Target::Ios)));
        PlistApp app; app.displayName = "Rock & Roll <Demo>"; app.backgroundAudio = true;
        CHECK(CheckApp(app).empty());
        const std::string p = MakeInfoPlist(s, app);
        CHECK(Has(p, "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\""));
        CHECK(Has(p, "<key>CFBundleIdentifier</key>\n\t<string>com.okayspace.demo</string>"));
        CHECK(Has(p, "<key>CFBundleShortVersionString</key>\n\t<string>1.2.3</string>") && Has(p, "<string>15.0</string>"));
        CHECK(Has(p, "<string>Rock &amp; Roll &lt;Demo&gt;</string>"));
        CHECK(Has(p, "<key>NSCameraUsageDescription</key>\n\t<string>Scan a QR code to join a friend&apos;s game.</string>"));
        CHECK(Has(p, "NSMicrophoneUsageDescription") && !Has(p, "NSLocationWhenInUseUsageDescription"));
        CHECK(Has(p, "<key>UISupportedInterfaceOrientations</key>\n\t<array>\n\t\t<string>UIInterfaceOrientationLandscapeLeft</string>\n\t\t<string>UIInterfaceOrientationLandscapeRight</string>\n\t</array>"));
        CHECK(!Has(p, "UIInterfaceOrientationPortrait<"));
        CHECK(Has(p, "<string>OkaySceneDelegate</string>") && Has(p, "<string>LaunchBackground</string>"));
        CHECK(Has(p, "<key>UIBackgroundModes</key>\n\t<array>\n\t\t<string>audio</string>"));
        CHECK(Has(p, "<key>UIStatusBarHidden</key>\n\t<true/>") && Has(p, "<string>metal</string>") && Has(p, "<string>ExtendedGamepad</string>"));
        auto count = [&](const std::string& t) { std::size_t n = 0, at = 0; while ((at = p.find(t, at)) != std::string::npos) { ++n; at += t.size(); } return n; };
        CHECK(count("<dict>") == count("</dict>") && count("<array>") == count("</array>") && count("<key>") == count("</key>"));
        CHECK(MakeInfoPlist(s, app) == p);   // stable text
        const std::string j = LaunchColorSetJson(s);
        CHECK(Has(j, "\"red\" : \"1.000\"") && Has(j, "\"green\" : \"0.502\"") && Has(j, "\"blue\" : \"0.000\""));
        s.ios.launchColor = "not a colour";
        CHECK(Has(LaunchColorSetJson(s), "\"red\" : \"0.000\""));
        s.orientations = 0;
        CHECK(Has(MakeInfoPlist(s, app), "UIInterfaceOrientationPortrait</string>"));   // never an empty list
        PlistApp bad; bad.displayName = ""; bad.executable = "a/b";
        CHECK(CheckApp(bad).size() == 2);
        mobile::Settings noText; noText.ios.bundleId = "com.a.b"; noText.SetRequest(Permission::Camera, true);
        CHECK(mobile::HasErrors(mobile::Validate(noText, mobile::Target::Ios)));   // the shared check catches a missing usage text
    }

    // ---- Bundle reader, PrefPath, and the backend over a fake host ----------------------------------------------------------
    {
        const std::filesystem::path tmp = std::filesystem::temp_directory_path() / ("okay_ios_test_" + std::to_string((long long)std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(tmp / "bundle" / "Game" / "scenes");
        { std::ofstream f(tmp / "bundle" / "Game" / "scenes" / "main.okayscene"); f << "scene"; }
        { std::ofstream f(tmp / "secret.txt"); f << "no"; }
        BundleAssetReader r((tmp / "bundle").string(), "Game");
        CHECK(r.Exists("scenes/main.okayscene") && !r.Exists("scenes"));
        std::string data;
        CHECK(r.Read("scenes/main.okayscene", data) && data == "scene");
        CHECK(!r.Read("../../secret.txt", data) && !r.Read("scenes\\main.okayscene", data));
        CHECK(!r.Read("scenes//main.okayscene", data) && !r.Read("./scenes/main.okayscene", data) && !r.Read("", data));
        CHECK(r.Read((tmp / "secret.txt").string(), data) && data == "no");   // an absolute path is a plain file, as in every reader
        BundleAssetReader small((tmp / "bundle").string(), "Game", 2);
        CHECK(!small.Read("scenes/main.okayscene", data));   // over the size limit
        std::vector<std::string> names;
        CHECK(r.List("", names) && names == std::vector<std::string>{"scenes"});
        CHECK(r.List("scenes", names) && names == std::vector<std::string>{"main.okayscene"});
        CHECK(!r.List("..", names) && !r.List("nope", names));
        CHECK(CleanAssetPath("a/b/c.png") == "a/b/c.png" && CleanAssetPath("a/../b").empty());
        // Installed as the engine's asset reader, the engine's loaders read from the bundle.
        Paths::SetAssetReader(&r);
        CHECK(Paths::AssetExists("scenes/main.okayscene") && Paths::ReadAsset("scenes/main.okayscene", data) && data == "scene");
        CHECK(std::string(Paths::Assets().Name()) == "ios-bundle");
        Paths::SetAssetReader(nullptr);
        const std::string home = (tmp / "home").string();
        const std::string pref = okay::ios::PrefPath(home);
        CHECK(!pref.empty() && pref.back() == '/' && std::filesystem::is_directory(pref) && Has(pref, "Library/Application Support"));
        CHECK(okay::ios::PrefPath("").empty());
        // Paths gives '/' paths on every platform (a Windows temp folder's '\\' become '/'), so compare with that form.
        CHECK(Paths::CacheDirFor(Paths::Platform::IOS, SandboxEnv(home), "x") == std::filesystem::path(home).generic_string() + "/Library/Caches");
        CHECK(Paths::CacheDirFor(Paths::Platform::IOS, SandboxEnv("C:\\Users\\a\\home"), "x") == "C:/Users/a/home/Library/Caches");

        // ---- The backend over a fake host ------------------------------------------------------------------------------
        FakeHost host; host.home = home; host.resources = (tmp / "bundle").string();
        host.report.battery = BatteryState::Charging; host.report.batteryLevel = 0.5f; host.report.net = NetPath::Wifi;
        host.report.languages = {"fr-FR"}; host.report.thermal = hw::ThermalState::Critical;
        IosBackend b(&host);
        CHECK(b.Init(platform::InitFlags()) && b.Kind() == platform::BackendKind::Own);
        auto w = b.MakeWindow(platform::WindowDesc());
        CHECK(w && w->NativeHandle() == &host && !w->CreateGLContext(platform::GLAttributes()) && w->IsFullscreen());
        b.PushLifecycle(UiEvent::SceneWillConnect);
        InsetsPt in; in.top = 47; in.bottom = 34;
        CHECK(b.PushLayout(390, 844, 3.0f, in, mobile::Orientation::Portrait).size);
        b.PushLifecycle(UiEvent::SceneDidBecomeActive);
        auto ev = Drain(b);
        CHECK(Count(ev, ET::WindowResized) == 1 && Count(ev, ET::WindowFocusGained) == 1 && Count(ev, ET::SafeAreaChanged) == 1);
        CHECK(Find(ev, ET::OrientationChanged) && Find(ev, ET::OrientationChanged)->x == 0);
        CHECK_NEAR(UISafeInsets().top, 141.0f / 2532.0f, 1e-6f);
        int ww = 0, wh = 0; w->GetSize(ww, wh);
        CHECK(ww == 1170 && wh == 2532 && w->Dpi() == 288 && w->IsFocused());
        int wdw = 0, wdh = 0; w->GetDrawableSize(wdw, wdh);   // the player's window is in pixels: the frame is its size
        CHECK(wdw == 1170 && wdh == 2532);
        CHECK(b.Life().Shared().Size().w == 1170);
        CHECK(!b.PushLayout(390, 844, 3.0f, in, mobile::Orientation::Portrait).Any());   // same layout: nothing
        CHECK(Drain(b).empty());
        // Rotation: size, safe area and orientation events; OnPlatformEvent puts the orientation where the UI reads it.
        InsetsPt land; land.left = 47; land.right = 47; land.bottom = 21;
        b.PushLayout(844, 390, 3.0f, land, mobile::Orientation::LandscapeRight);
        ev = Drain(b);
        CHECK(Count(ev, ET::WindowResized) == 1 && Count(ev, ET::SafeAreaChanged) == 1 && Find(ev, ET::OrientationChanged)->x == 3);
        for (const auto& e : ev) mobile::OnPlatformEvent(e);
        CHECK(mobile::CurrentOrientation() == mobile::Orientation::LandscapeRight);
        // One finger: finger events and the mouse; a second finger does not move the mouse.
        b.PushTouch(0xA, TouchPhase::Began, 10, 20);
        b.PushTouch(0xB, TouchPhase::Began, 50, 50);
        b.PushTouch(0xB, TouchPhase::Moved, 60, 60);
        b.PushTouch(0xA, TouchPhase::Moved, 11, 20);
        b.PushTouch(0xA, TouchPhase::Ended, 11, 20);
        b.PushTouch(0xB, TouchPhase::Ended, 60, 60);
        ev = Drain(b);
        CHECK(Count(ev, ET::FingerDown) == 2 && Count(ev, ET::FingerUp) == 2 && Count(ev, ET::FingerMotion) == 2);
        CHECK(Count(ev, ET::MouseButtonDown) == 1 && Count(ev, ET::MouseButtonUp) == 1);
        int mx = 0, my = 0; CHECK(b.MouseState(&mx, &my) == 0 && mx == 33 && my == 60);
        // Resign active: live touches end, focus lost, AppWillSuspend; the shared rule pauses and posts the script event.
        device::Reset();
        b.PushTouch(0xC, TouchPhase::Began, 1, 1);
        b.PushLifecycle(UiEvent::SceneWillResignActive);
        ev = Drain(b);
        CHECK(Count(ev, ET::FingerUp) == 1 && Count(ev, ET::MouseButtonUp) == 1 && Count(ev, ET::WindowFocusLost) == 1 && Count(ev, ET::AppWillSuspend) == 1);
        for (const auto& e : ev) mobile::OnPlatformEvent(e);
        CHECK(device::Current().appPaused);
        std::vector<device::Event> posted = device::TakeEvents();
        CHECK(posted.size() == 1 && posted[0].name == "on_application_pause" && posted[0].arg == "true");
        b.PushLifecycle(UiEvent::SceneDidEnterBackground);
        ev = Drain(b);
        CHECK(Count(ev, ET::AppSuspended) == 1 && w->IsMinimized() && !w->PresentPixels(nullptr, 1, 1));
        b.PushLifecycle(UiEvent::MemoryWarning);
        ev = Drain(b);
        for (const auto& e : ev) mobile::OnPlatformEvent(e);
        posted = device::TakeEvents();
        CHECK(Count(ev, ET::AppLowMemory) == 1 && posted.size() == 1 && posted[0].name == "on_low_memory");
        b.PushLifecycle(UiEvent::SceneWillEnterForeground);
        b.PushLifecycle(UiEvent::SceneDidBecomeActive);
        ev = Drain(b);
        CHECK(Count(ev, ET::AppWillResume) == 1 && Count(ev, ET::AppResumed) == 1 && Count(ev, ET::WindowFocusGained) == 1);
        for (const auto& e : ev) mobile::OnPlatformEvent(e);
        CHECK(!device::Current().appPaused);
        device::TakeEvents();
        // Device status and power
        b.RefreshDevice();
        CHECK(device::Current().fed && device::Current().batteryLevel == 0.5f && device::Current().charging);
        CHECK(device::Current().connection == "wifi" && device::Current().systemLanguage == "fr-FR");
        CHECK(mobile::BatteryLevel() == 0.5f && mobile::Charging() && mobile::Thermal() == hw::ThermalState::Critical);
        // Pads
        PadInfo pi; pi.vendorName = "Xbox Wireless Controller"; pi.productCategory = "Xbox One";
        const int idx = b.PadConnected(pi);
        ev = Drain(b);
        CHECK(Count(ev, ET::GamepadAdded) == 1 && b.GamepadDeviceCount() == 1 && b.IsGamepad(idx));
        auto pad = b.OpenGamepad(idx);
        CHECK(pad && pad->VendorId() == 0x045E && pad->Bus() == 2);
        PadSnapshot ps; ps.b = true; b.PadState(idx, ps);
        CHECK(pad->Button(platform::GamepadButton::B));
        b.PadDisconnected(idx);
        ev = Drain(b);
        CHECK(Count(ev, ET::GamepadRemoved) == 1 && ev.back().deviceId == pad->InstanceId() && !b.IsGamepad(idx));
        CHECK(pad->Button(platform::GamepadButton::B));   // a view outlives the disconnect safely
        // Keys and text
        b.PushKey((int)platform::Key::W, true); b.PushKey((int)platform::Key::W, true);
        CHECK(b.IsKeyDown(platform::Key::W));
        b.PushText("ignored");   // text input is off
        b.StartTextInput(); CHECK(!host.keyboard);   // text input on, but no keyboard until the game asks (mobile::ShowKeyboard)
        b.PushText("héllo"); b.PushBackspace();
        ev = Drain(b);
        CHECK(Count(ev, ET::KeyDown) == 2 && Count(ev, ET::TextInput) == 1);
        b.StopTextInput(); CHECK(!host.keyboard);
        // The on-screen keyboard's height (app/IosViewController.mm: UIKeyboardWillChangeFrame / WillHide) -> UICanvas, in pixels
        // here (a view of 844 x 390 points at 3x): a docked keyboard covers from its top to the bottom; a floating one nothing.
        CHECK(KeyboardCoverPt(390, 390 - 216, 216) == 216.0f && KeyboardCoverPt(390, 100, 80) == 0.0f);
        CHECK(KeyboardCoverPt(390, -50, 500) == 390.0f && KeyboardCoverPt(390, 390, 0) == 0.0f && KeyboardCoverPt(0, 0, 100) == 0.0f);
        CHECK(KeyboardCoverPt(390, std::nanf(""), 216) == 0.0f && KeyboardCoverPt(390, 500, 216) == 0.0f);
        b.PushKeyboard(216.0f); CHECK(UICanvas::KeyboardHeight() == 648.0f);
        b.PushKeyboard(1.0e9f); CHECK(UICanvas::KeyboardHeight() == 1170.0f);   // never more than the view
        b.PushKeyboard(std::nanf("")); CHECK(UICanvas::KeyboardHeight() == 0.0f);
        b.PushKeyboard(216.0f); b.PushKeyboard(0.0f); CHECK(UICanvas::KeyboardHeight() == 0.0f);
        // The OkaySpace app (app/IosAppMain.mm): a window in points; its size, safe area, touches and mouse are in points.
        {
            IosBackend pb(&host);
            CHECK(!pb.WindowInPoints());
            pb.SetWindowInPoints(true);
            auto pw = pb.MakeWindow(platform::WindowDesc());
            InsetsPt pin; pin.top = 47; pin.bottom = 34;
            CHECK(pb.PushLayout(390, 844, 3.0f, pin, mobile::Orientation::Portrait).size);
            int pww = 0, pwh = 0; pw->GetSize(pww, pwh);
            CHECK(pww == 390 && pwh == 844 && pw->Dpi() == 96 && pb.Metrics().safeY == 47 && pb.Metrics().safeH == 844 - 47 - 34);
            // ...but its frame is drawn at the screen's real pixels (3x: 1170 x 2532), so text and edges are sharp, not stretched
            int pdw = 0, pdh = 0; pw->GetDrawableSize(pdw, pdh);
            CHECK(pdw == 1170 && pdh == 2532);
            pb.PushLayout(393, 852, 2.88f, pin, mobile::Orientation::Portrait);   // a zoomed display's nativeScale: rounded as drawableSize is
            pw->GetDrawableSize(pdw, pdh); pw->GetSize(pww, pwh);
            CHECK(pdw == 1132 && pdh == 2454 && pww == 393 && pwh == 852);
            pb.PushLayout(393, 852, 3.0f, pin, mobile::Orientation::Portrait);    // only the scale changed: the drawable follows it
            pw->GetDrawableSize(pdw, pdh);
            CHECK(pdw == 1179 && pdh == 2556);
            pb.PushLayout(390, 844, 3.0f, pin, mobile::Orientation::Portrait);
            pb.PushTouch(0xD, TouchPhase::Began, 100, 200);
            int pmx = 0, pmy = 0;
            CHECK(pb.MouseState(&pmx, &pmy) != 0 && pmx == 100 && pmy == 200);
            auto pev = Drain(pb);
            CHECK(Find(pev, ET::WindowResized) && Find(pev, ET::WindowResized)->width == 390 && Count(pev, ET::FingerDown) == 1);
            pb.PushKeyboard(291.0f); CHECK(UICanvas::KeyboardHeight() == 291.0f);   // points, as the app's OkayUI measures
            pb.PushKeyboard(0.0f); CHECK(UICanvas::KeyboardHeight() == 0.0f);
            // the app's text path: a field took the keyboard (StartTextInput from the frame loop), then UIKeyInput's insertText:
            // and deleteBackward reach the queue as TextInput and Backspace
            pb.StartTextInput(); pb.PushText("abc"); pb.PushBackspace();
            pev = Drain(pb);
            CHECK(Count(pev, ET::TextInput) == 1 && Find(pev, ET::TextInput)->text == "abc" && Find(pev, ET::KeyDown) && Find(pev, ET::KeyDown)->key == platform::Key::Backspace);
            pb.StopTextInput(); pb.PushText("x"); CHECK(Drain(pb).empty());
        }
        // The run loop pump (app/IosMain.mm): PollEvent runs it when the queue is empty, DelayMs runs it for the wait, never
        // inside itself; what the pump pushes (a touch, a lifecycle callback) is returned by the same PollEvent.
        {
            static IosBackend* s_b = nullptr;
            static double s_last = -1.0;
            static int s_innerPumps = -1;
            s_b = &b;
            b.SetPump([](double secs) {
                s_last = secs;
                const int before = s_b->PumpCalls();
                platform::Event inner;
                (void)s_b->PollEvent(inner);   // a UIKit callback that polls: the pump does not run inside itself
                s_innerPumps = s_b->PumpCalls() - before;
                s_b->PushKey((int)platform::Key::Q, true);
            });
            platform::Event pe;
            CHECK(b.PollEvent(pe) && pe.type == ET::KeyDown && pe.key == platform::Key::Q && s_last == 0.0 && b.PumpCalls() == 1);
            CHECK(s_innerPumps == 0);
            b.PushKey((int)platform::Key::Q, false);
            b.DelayMs(250); CHECK(s_last == 0.25 && b.PumpCalls() == 2);
            Drain(b);
            b.SetPump(nullptr);
            const int calls = b.PumpCalls();
            CHECK(!b.PollEvent(pe) && b.PumpCalls() == calls);
        }
        b.PushKey(9999, true);   // out of range: ignored
        // Paths, clipboard, locales, audio
        CHECK(b.BasePath() == host.resources + "/");
        CHECK(b.PrefPath("OkaySpace", "Demo") == pref);
        CHECK(b.SetClipboardText("copy") && b.GetClipboardText() == "copy");
        CHECK(b.PreferredLocales().size() == 1);
        platform::AudioSpec want; want.freq = 44100; want.channels = 2; want.format = platform::SampleFormat::F32;
        platform::AudioSpec got;
        {
            auto dev = b.OpenAudio(want, false, nullptr, &got);
            CHECK(dev && host.audio.started && got.freq == 44100);
            CHECK(!b.OpenAudio(want, true, nullptr, nullptr));
            auto* pull = static_cast<platform::PullAudioDevice*>(dev.get());
            dev->Pause(false);
            std::vector<float> samples(2 * 441, 0.25f);
            CHECK(dev->Queue(samples.data(), (std::uint32_t)(samples.size() * sizeof(float))));
            std::vector<float> out(2 * 256, 9.0f);
            pull->Render(out.data(), 256);   // what the RemoteIO render callback calls
            CHECK_NEAR(out[10], 0.25f, 1e-5f);
        }
        CHECK(host.audio.stopped);
        CHECK(b.AudioDeviceCount(false) == 1 && b.AudioDeviceCount(true) == 0);
        // The mobile services seam, installed the way app/IosHost.mm does it, called through the engine's API.
        mobile::ResetSession();
        mobile::SetServices(&b.Services());
        CHECK(std::string(mobile::ActiveServices().Name()) == "ios");
        CHECK(mobile::Vibrate(mobile::MakeVibration(30, 0.8f)) && host.haptics.size() == 1 && host.haptics[0].style == ImpactStyle::Heavy);
        CHECK(!mobile::Vibrate(mobile::MakeVibration("", 1.0f)));
        mobile::CancelVibration(); CHECK(host.hapticStops == 1);
        CHECK(!mobile::RequestPermission(Permission::Camera) && host.prompts == 0);   // no usage key: no prompt, and false
        host.usageKeys[(int)Permission::Camera] = true;
        CHECK(mobile::RequestPermission(Permission::Camera) && host.prompts == 1);
        CHECK(mobile::LastPermissionResult(Permission::Camera) == PermissionStatus::Granted && mobile::GetPermission(Permission::Camera) == PermissionStatus::Granted);
        posted = device::TakeEvents();
        CHECK(posted.size() == 1 && posted[0].name == "on_permission_result" && posted[0].arg == "camera:granted");
        CHECK(mobile::RequestPermission(Permission::Camera) && host.prompts == 1);   // decided: answered at once, no second prompt
        device::TakeEvents();
        {   // Notifications: never asked -> the first post asks and returns false; refused -> false; allowed -> the request is added
            mobile::Notification n; n.id = "lives"; n.title = "Lives"; n.body = "Full again"; n.payload = "p1";
            CHECK(!mobile::PostNotification(n) && host.prompts == 2 && host.notes.empty());   // asks (no usage key needed)
            device::TakeEvents();
            CHECK(mobile::PostNotification(n) && host.notes.size() == 1 && host.notes[0].second == 0 && host.notes[0].first.channel == "game");
            CHECK(mobile::ScheduleNotification(n, 90) && host.notes.size() == 2 && host.notes[1].second == 90);
            CHECK(mobile::CancelNotification("lives") && host.cancelled.size() == 1);
            host.status[(int)Permission::Notifications] = PermissionStatus::DeniedAlways;
            CHECK(!mobile::PostNotification(n) && host.notes.size() == 2 && host.prompts == 2);
            host.status[(int)Permission::Notifications] = PermissionStatus::Granted;
            CHECK(mobile::OpenUrl("https://okayspace.example/") && host.urls.size() == 1 && !mobile::OpenUrl("file:///x") && host.urls.size() == 1);
        }
        CHECK(!mobile::ShouldShowRationale(Permission::Camera));
        CHECK(mobile::SetAllowedOrientations(mobile::kOrientLandscape) && host.orient == mobile::kOrientLandscape);
        CHECK(mobile::LockOrientation(mobile::Orientation::Portrait) && host.orient == mobile::kOrientPortrait);
        CHECK(mobile::KeepScreenOn(true) && host.keepAwake);
        CHECK(mobile::OpenAppSettings());
        CHECK(mobile::ShareText("my score: 10", "OkaySpace") && host.shared == "my score: 10" && host.sharedSubject == "OkaySpace");
        CHECK(!mobile::ShareText(""));
        CHECK(mobile::ShowKeyboard() && host.keyboard && mobile::HideKeyboard() && !host.keyboard);
        // the keyboard's kind reaches the view controller before it becomes the first responder (secure entry for a password,
        // the email keyboard), and again for a field of another kind while it is up
        host.kinds.clear();
        CHECK(mobile::ShowKeyboard(mobile::KeyboardKind::Email) && host.keyboard && host.kinds.size() == 1 && host.kinds[0] == mobile::KeyboardKind::Email);
        CHECK(mobile::ShowKeyboard(mobile::KeyboardKind::Password) && host.keyboard && host.kinds.size() == 2 && host.kinds[1] == mobile::KeyboardKind::Password);
        CHECK(mobile::HideKeyboard() && !host.keyboard && host.kinds.size() == 2);
        CHECK(mobile::ShowKeyboard() && host.kinds.back() == mobile::KeyboardKind::Text && mobile::HideKeyboard());
        mobile::SetServices(nullptr);
        platform::DisplayInfo di; CHECK(b.DisplayAt(0, di) && di.w == 2532 && !b.DisplayAt(1, di));
        b.PushLifecycle(UiEvent::WillTerminate);
        ev = Drain(b);
        CHECK(Count(ev, ET::AppTerminating) == 1 && Count(ev, ET::Quit) == 1);
        std::error_code ec; std::filesystem::remove_all(tmp, ec);
    }

    // ---- The .app and the .ipa (IosPackage.hpp, what okay-ipa writes) ------------------------------------------------------
    {
        namespace fs = std::filesystem;
        const fs::path tmp = fs::temp_directory_path() / ("okay_ios_pack_" + std::to_string((long long)std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(tmp / "game" / "sub");
        auto put = [](const fs::path& p, const std::string& t) { std::ofstream o(p, std::ios::binary); o << t; };
        put(tmp / "OkaySpacePlayer", "\xcf\xfa\xed\xfe fake Mach-O");
        put(tmp / "game" / "game.okayscene", "scene");
        put(tmp / "game" / "game.okayconfig", "config");
        put(tmp / "game" / "sub" / "a.txt", "a");

        PackRequest r;
        r.settings.ios.bundleId = kTestBundleId;
        r.settings.ios.deploymentTarget = kPlayerMinOs;
        r.app.displayName = "OkaySpace Test";
        r.app.executable = "OkaySpacePlayer";
        CHECK(CheckRequest(r).size() == 2);   // no executable, no game folder
        r.executablePath = (tmp / "OkaySpacePlayer").string();
        r.gameDir = (tmp / "game").string();
        CHECK(CheckRequest(r).empty());
        PackRequest bad = r; bad.settings.ios.bundleId = "nodot"; bad.gameDir = tmp.string();
        CHECK(CheckRequest(bad).size() == 2);   // the bundle id, and a folder with no game.okayscene

        // The plist of a bundle packed without Xcode: icon files, the platform, both device families, the system launch screen.
        const std::string plist = MakeInfoPlist(r.settings, BundlePlistApp(r));
        CHECK(Has(plist, "<key>CFBundleIcons</key>") && Has(plist, "<key>CFBundleIcons~ipad</key>") && Has(plist, "<string>AppIcon60x60</string>"));
        CHECK(Has(plist, "<key>CFBundleSupportedPlatforms</key>\n\t<array>\n\t\t<string>iPhoneOS</string>"));
        CHECK(Has(plist, "<key>UIDeviceFamily</key>\n\t<array>\n\t\t<integer>1</integer>\n\t\t<integer>2</integer>"));
        CHECK(Has(plist, "<key>UILaunchScreen</key>\n\t<dict/>") && !Has(plist, "LaunchBackground"));
        CHECK(Has(plist, "<key>MinimumOSVersion</key>\n\t<string>17.0</string>") && Has(plist, "<string>com.okayspace.testgame</string>"));
        CHECK(Has(plist, "<key>CFBundleExecutable</key>\n\t<string>OkaySpacePlayer</string>"));
        PackRequest sim = r; sim.simulator = true; sim.app.ipad = false;
        const std::string simPlist = MakeInfoPlist(sim.settings, BundlePlistApp(sim));
        CHECK(Has(simPlist, "<string>iPhoneSimulator</string>") && !Has(simPlist, "CFBundleIcons~ipad") && !Has(simPlist, "<integer>2</integer>"));
        // The default plist (an Xcode build with an asset catalog) still names the launch colour and has no icon list.
        const std::string xcode = MakeInfoPlist(r.settings, r.app);
        CHECK(Has(xcode, "<string>LaunchBackground</string>") && !Has(xcode, "CFBundleIcons") && !Has(xcode, "CFBundleSupportedPlatforms"));

        // The plan: plist, PkgInfo, the executable (runnable), the icons, the game's files sorted under game/.
        const std::vector<BundleFile> files = PlanBundle(r);
        CHECK(files.size() == 3 + AppIcons().size() + 3);
        CHECK(files[0].path == "Info.plist" && files[1].path == "PkgInfo" && files[1].data == "APPL????");
        CHECK(files[2].path == "OkaySpacePlayer" && files[2].mode == 0755 && files[2].source == r.executablePath);
        CHECK(files[3].path == "AppIcon60x60@2x.png" && files[3].data.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0);
        const std::size_t g = 3 + AppIcons().size();
        CHECK(files[g].path == "game/game.okayconfig" && files[g + 1].path == "game/game.okayscene" && files[g + 2].path == "game/sub/a.txt");
        CHECK(files[g + 2].mode == 0644);
        // The OkaySpace app (okay-ios-app) ships no game: no game folder is needed or allowed, and nothing goes under game/.
        PackRequest noGame = r; noGame.noGame = true; noGame.gameDir.clear(); noGame.settings.ios.bundleId = "com.okayspace.app"; noGame.app.executable = "OkaySpace";
        CHECK(CheckRequest(noGame).empty());
        CHECK(PlanBundle(noGame).size() == 3 + AppIcons().size() && PlanBundle(noGame)[2].path == "OkaySpace");
        PackRequest both = noGame; both.gameDir = r.gameDir;
        CHECK(CheckRequest(both).size() == 1);
        // The OkaySpace app's icons are the app logo (shared/AppIcon.hpp AppIconRgba), drawn at every size Apple asks for, opaque
        // RGB PNGs (colour type 2: no alpha channel), named in the plist; its launch screen follows the dark interface style.
        {
            const std::vector<BundleFile> appFiles = PlanBundle(noGame);
            const int sizes[] = {120, 152, 167, 180, 1024};
            for (int px : sizes) {
                const BundleFile* f = nullptr;
                for (const BundleFile& b : appFiles) for (const AppIcon& ic : AppIcons()) if (ic.px == px && b.path == ic.file) f = &b;
                CHECK(f != nullptr);
                if (!f) continue;
                CHECK(f->source.empty() && f->data.size() > 33 && f->data.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0);
                const unsigned char* h = (const unsigned char*)f->data.data();
                const int w = (h[16] << 24) | (h[17] << 16) | (h[18] << 8) | h[19], ht = (h[20] << 24) | (h[21] << 16) | (h[22] << 8) | h[23];
                CHECK(w == px && ht == px && h[25] == 2);   // the asked size, RGB with no alpha
                DecodedImage img;
                CHECK(DecodeImage(h, f->data.size(), img) && img.width == px && img.height == px);
                if (img.width != px) continue;
                // Not the plain colour: the corner is the navy tile, the planet's middle is sky blue.
                const std::uint8_t* corner = &img.rgba[0];
                const std::uint8_t* mid = &img.rgba[(((std::size_t)px * 33 / 64) * (std::size_t)px + (std::size_t)px * 27 / 64) * 4u];
                CHECK(corner[2] > corner[0] && corner[2] < 90 && corner[3] == 255);
                CHECK(mid[2] > 200 && mid[1] > 160 && mid[0] < mid[2]);
                CHECK(img.rgba == AppIconRgba(px, true));   // the PNG holds exactly the drawing
                if (px == 1024)
                    if (const char* shots = std::getenv("OKAY_SHOT_DIR"); shots && *shots) {   // a picture for a person (never committed)
                        std::ofstream o(fs::path(shots) / "ios_app_icon_1024.png", std::ios::binary);
                        o.write(f->data.data(), (std::streamsize)f->data.size());
                    }
            }
            const std::string appPlist = MakeInfoPlist(noGame.settings, BundlePlistApp(noGame));
            CHECK(Has(appPlist, "<key>CFBundleIconFiles</key>") && Has(appPlist, "<string>AppIcon60x60</string>"));
            CHECK(Has(appPlist, "<string>AppIcon76x76</string>") && Has(appPlist, "<string>AppIcon83.5x83.5</string>"));
            CHECK(Has(appPlist, "<key>UIUserInterfaceStyle</key>\n\t<string>Dark</string>"));
            CHECK(!Has(plist, "UIUserInterfaceStyle"));   // a game keeps the system's light or dark choice
            // A game keeps its own icon: the developer's picture for every size, or the plain colour when it gave none.
            PackRequest own = r; own.iconPng = (tmp / "game" / "game.okayconfig").string();
            int ownIcons = 0;
            for (const BundleFile& b : PlanBundle(own)) if (b.path.compare(0, 7, "AppIcon") == 0) { ++ownIcons; CHECK(b.source == own.iconPng && b.data.empty()); }
            CHECK(ownIcons == (int)AppIcons().size() && AppIcons().size() == 5);
            for (const BundleFile& b : files)
                for (const AppIcon& ic : AppIcons())
                    if (b.path == ic.file) CHECK(b.data == PlainIconPng(ic.px, r.iconColor));
        }
        // A plain icon: an opaque RGB PNG of the asked size (IHDR width / height big-endian at bytes 16..23, colour type 2).
        const std::string icon = PlainIconPng(120, "#336699");
        CHECK(icon.size() > 33 && (unsigned char)icon[18] == 0 && (unsigned char)icon[19] == 120 && (unsigned char)icon[23] == 120 && icon[25] == 2);

        // The .ipa: Payload/<Name>.app/..., the executable 0755 (kept by unzip), everything else 0644.
        const std::string ipa = (tmp / "Test.ipa").string();
        std::string err;
        CHECK(WriteIpa(files, r.app, ipa, err));
        std::vector<buildpipe::ZipEntry> zl;
        CHECK(buildpipe::ReadZipDirectory(ipa, zl, &err) && zl.size() == files.size());
        CHECK(zl[0].name == "Payload/OkaySpacePlayer.app/Info.plist" && zl[0].unixMode == 0644);
        CHECK(zl[2].name == "Payload/OkaySpacePlayer.app/OkaySpacePlayer" && zl[2].unixMode == 0755);
        CHECK(zl.back().name == "Payload/OkaySpacePlayer.app/game/sub/a.txt");
        // The engine's other zips keep writing no Unix mode.
        CHECK(buildpipe::WriteZipEntries((tmp / "plain.zip").string(), {{"a.txt", "a", ""}}, false, nullptr, &err));
        CHECK(buildpipe::ReadZipDirectory((tmp / "plain.zip").string(), zl, &err) && zl.size() == 1 && zl[0].unixMode == 0);

        // The .app as a folder.
        const fs::path app = tmp / "out" / AppFolderName(r.app);
        CHECK(WriteBundleFolder(files, app.string(), err));
        CHECK(fs::is_regular_file(app / "Info.plist") && fs::is_regular_file(app / "game" / "sub" / "a.txt"));
#if !defined(_WIN32)   // Windows has no Unix permissions on disk (the .ipa above carries them)
        CHECK((fs::status(app / "OkaySpacePlayer").permissions() & fs::perms::owner_exec) != fs::perms::none);
        CHECK((fs::status(app / "PkgInfo").permissions() & fs::perms::owner_exec) == fs::perms::none);
#endif
        std::error_code ec; fs::remove_all(tmp, ec);
    }

    TEST_MAIN_RESULT();
}
