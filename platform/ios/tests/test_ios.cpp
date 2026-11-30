// The iOS port's pure pieces, on Linux: lifecycle mapping, touch ids, safe area / orientation, permissions, device status
// and haptics, GameController pad mapping, Info.plist text, the bundle reader and PrefPath, and the backend over a fake
// host. The Objective-C++ in platform/ios/app is NOT compiled here (no Mac): these tests cover only what the .mm files
// hand their work to.
#include "../../../tests/test_framework.hpp"
#include "IosBackend.hpp"
#include "IosInfoPlist.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace okay;
using namespace okay::ios;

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
    ContainerRoots roots;
    std::string resources;
    std::string clip;
    std::vector<HapticPlan> haptics;
    PermissionStatus status[(int)Permission::Count] = {};
    bool usageKeys[(int)Permission::Count] = {};
    int prompts = 0, frameRate = -1;
    bool keepAwake = false, keyboard = false;
    std::uint8_t orient = 0;
    std::string shared;
    void* MetalLayer() override { return this; }
    platform::PullAudioHost* Audio() override { return &audio; }
    ContainerRoots Roots() override { return roots; }
    std::string ResourceRoot() override { return resources; }
    bool SetClipboard(const std::string& t) override { clip = t; return true; }
    std::string GetClipboard() override { return clip; }
    void ShowKeyboard(bool on) override { keyboard = on; }
    void SetFrameRate(int fps) override { frameRate = fps; }
    void PlayHaptic(const HapticPlan& p) override { haptics.push_back(p); }
    PermissionStatus Permission(okay::ios::Permission p) override { return status[(int)p]; }
    bool HasUsageKey(okay::ios::Permission p) override { return usageKeys[(int)p]; }
    void RequestPermission(okay::ios::Permission p, std::function<void(PermissionStatus)> done) override {
        ++prompts; status[(int)p] = PermissionStatus::Granted; done(status[(int)p]);
    }
    DeviceReport Device() override { DeviceReport r; r.battery = BatteryState::Charging; r.batteryLevel = 0.5f; r.net = NetPath::Wifi; r.languages = {"fr-FR"}; return r; }
    void SetKeepAwake(bool on) override { keepAwake = on; }
    void SetOrientations(std::uint8_t b) override { orient = b; }
    bool ShareText(const std::string& t) override { shared = t; return true; }
};

std::vector<platform::Event> Drain(IosBackend& b) {
    std::vector<platform::Event> v; platform::Event e;
    while (b.PollEvent(e)) v.push_back(e);
    return v;
}
int Count(const std::vector<platform::Event>& v, platform::EventType t) { int n = 0; for (const auto& e : v) n += e.type == t; return n; }

// The fields of okay::device::Status (okay/Core/DeviceStatus.hpp, PR #1465) that FillStatus writes.
struct StatusStandIn { bool fed = false; float batteryLevel = -1; bool charging = false; std::string connection = "unknown"; std::string systemLanguage; bool appPaused = false; };

} // namespace

int main() {
    // ---- Lifecycle -------------------------------------------------------------------------------------------------
    {
        Lifecycle l;
        CHECK(l.State() == LifeState::NotRunning && l.Paused() && !l.FramesRunning());
        auto a = l.Feed(UiEvent::SceneWillConnect);
        CHECK(a.size() == 1 && a[0] == LifeAction::StartFrames && l.State() == LifeState::Inactive);
        a = l.Feed(UiEvent::SceneDidBecomeActive);
        CHECK(a.size() == 2 && a[0] == LifeAction::FocusGained && a[1] == LifeAction::Resumed && !l.Paused());
        CHECK(l.Feed(UiEvent::SceneDidBecomeActive).empty());   // repeats are dropped
        a = l.Feed(UiEvent::SceneWillResignActive);
        CHECK(a.size() == 2 && a[0] == LifeAction::FocusLost && a[1] == LifeAction::Paused && l.FramesRunning());
        CHECK(l.Feed(UiEvent::SceneWillResignActive).empty());
        a = l.Feed(UiEvent::SceneDidEnterBackground);
        CHECK(a.size() == 2 && a[0] == LifeAction::StopFrames && a[1] == LifeAction::SaveNow && l.State() == LifeState::Background);
        a = l.Feed(UiEvent::SceneWillEnterForeground);
        CHECK(a.size() == 1 && a[0] == LifeAction::StartFrames && l.Paused());
        a = l.Feed(UiEvent::SceneDidBecomeActive);
        CHECK(Contains(a, LifeAction::Resumed) && Contains(a, LifeAction::FocusGained));
        // Straight from active to background: pause first, then stop and save.
        a = l.Feed(UiEvent::SceneDidEnterBackground);
        CHECK(a.size() == 4 && a[0] == LifeAction::FocusLost && a[1] == LifeAction::Paused && a[2] == LifeAction::StopFrames && a[3] == LifeAction::SaveNow);
        CHECK(l.Feed(UiEvent::MemoryWarning) == std::vector<LifeAction>{LifeAction::LowMemory});
        a = l.Feed(UiEvent::WillTerminate);   // already saved in the background
        CHECK(a.size() == 1 && a[0] == LifeAction::Quit && l.State() == LifeState::NotRunning);
        CHECK(l.Feed(UiEvent::WillTerminate).empty());
        Lifecycle k;
        k.Feed(UiEvent::SceneWillConnect); k.Feed(UiEvent::SceneDidBecomeActive);
        a = k.Feed(UiEvent::WillTerminate);
        CHECK(a.size() == 5 && a[2] == LifeAction::StopFrames && a[3] == LifeAction::SaveNow && a[4] == LifeAction::Quit);
        Lifecycle d;
        d.Feed(UiEvent::SceneWillConnect); d.Feed(UiEvent::SceneDidBecomeActive);
        a = d.Feed(UiEvent::SceneDidDisconnect);
        CHECK(Contains(a, LifeAction::Paused) && Contains(a, LifeAction::SaveNow) && !d.FramesRunning());
        a = d.Feed(UiEvent::SceneWillConnect);   // a new scene for the same app
        CHECK(a.size() == 1 && a[0] == LifeAction::StartFrames);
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

    // ---- Display: scale, safe area, orientation --------------------------------------------------------------------
    {
        InsetsPt notch; notch.top = 47; notch.bottom = 34;
        ViewMetrics m = ComputeMetrics(390, 844, 3.0f, notch, Orientation::Portrait);
        CHECK(m.widthPx == 1170 && m.heightPx == 2532);
        CHECK(m.safeX == 0 && m.safeY == 141 && m.safeW == 1170 && m.safeH == 2532 - 141 - 102);
        InsetsPt land; land.left = 47; land.right = 47; land.bottom = 21;
        ViewMetrics l = ComputeMetrics(844, 390, 3.0f, land, Orientation::LandscapeRight);
        CHECK(l.safeX == 141 && l.safeW == 2532 - 282 && l.safeH == 1170 - 63);
        MetricsChange c = Compare(m, l);
        CHECK(c.size && c.safeArea && c.orientation);
        InsetsPt bad; bad.top = 1000;
        ViewMetrics b = ComputeMetrics(390, 844, 3.0f, bad, Orientation::Portrait);
        CHECK(b.safeX == 0 && b.safeY == 0 && b.safeH == b.heightPx);   // nonsense insets fall back to the whole view
        CHECK(ComputeMetrics(0, 0, 0, InsetsPt(), Orientation::Unknown).widthPx == 1);
        CHECK(ParseOrientationSetting("landscape") == kAllowLandscape);
        CHECK(ParseOrientationSetting("portrait") == kAllowPortrait);
        CHECK(ParseOrientationSetting("any") == kAllowAll);
        CHECK(ParseOrientationSetting("???") == (kAllowPortrait | kAllowLandscape));
        CHECK(Allowed(kAllowLandscape, Orientation::LandscapeLeft) && !Allowed(kAllowLandscape, Orientation::Portrait));
        CHECK(Allowed(kAllowPortrait, Orientation::Unknown));
        CHECK(std::string(OrientationName(Orientation::LandscapeLeft)) == "landscape_left" && IsLandscape(Orientation::LandscapeRight));
    }

    // ---- Permissions -----------------------------------------------------------------------------------------------
    {
        CHECK(FromAv(AvStatus::Authorized) == PermissionStatus::Granted && FromAv(AvStatus::NotDetermined) == PermissionStatus::NotAsked);
        CHECK(FromAv(AvStatus::Restricted) == PermissionStatus::Restricted && FromAv(AvStatus::Denied) == PermissionStatus::Denied);
        CHECK(FromCl(ClStatus::AuthorizedWhenInUse, false) == PermissionStatus::Granted);
        CHECK(FromCl(ClStatus::AuthorizedWhenInUse, true) == PermissionStatus::Limited);
        CHECK(FromCl(ClStatus::AuthorizedAlways, true) == PermissionStatus::Granted);
        CHECK(FromUn(UnStatus::Provisional) == PermissionStatus::Granted && FromUn(UnStatus::Denied) == PermissionStatus::Denied);
        CHECK(FromPh(PhStatus::Limited) == PermissionStatus::Limited && FromCm(CmStatus::Authorized) == PermissionStatus::Granted);
        CHECK(std::string(StatusName(PermissionStatus::NotAsked)) == "not_asked");
        Permission p;
        CHECK(ParsePermission("microphone", p) && p == Permission::Microphone && !ParsePermission("telepathy", p));
        CHECK(std::string(UsageKey(Permission::Camera)) == "NSCameraUsageDescription");
        CHECK(std::string(UsageKey(Permission::Notifications)).empty());
        CHECK(!CanRequest(Permission::Camera, PermissionStatus::NotAsked, false));   // no usage key: asking would end the app
        CHECK(CanRequest(Permission::Camera, PermissionStatus::NotAsked, true));
        CHECK(CanRequest(Permission::Notifications, PermissionStatus::NotAsked, false));
        CHECK(!CanRequest(Permission::Camera, PermissionStatus::Denied, true));
        CHECK(ShouldOfferSettings(PermissionStatus::Denied) && !ShouldOfferSettings(PermissionStatus::Restricted));
        for (int i = 0; i < (int)Permission::Count; ++i) {   // every name parses back
            Permission q; CHECK(ParsePermission(PermissionName((Permission)i), q) && (int)q == i);
        }
    }

    // ---- Device status and haptics ---------------------------------------------------------------------------------
    {
        DeviceReport r; r.battery = BatteryState::Unplugged; r.batteryLevel = 0.42f; r.net = NetPath::Cellular;
        r.languages = {"zh-Hans-CN", "en-US"}; r.paused = true;
        StatusStandIn s; FillStatus(s, r);
        CHECK(s.fed && s.batteryLevel == 0.42f && !s.charging && s.connection == "cellular" && s.systemLanguage == "zh-Hans" && s.appPaused);
        r.battery = BatteryState::Unknown; FillStatus(s, r);
        CHECK(s.batteryLevel == -1.0f);
        r.battery = BatteryState::Full; r.batteryLevel = 1.0f; FillStatus(s, r);
        CHECK(s.charging && s.batteryLevel == 1.0f);
        CHECK(SystemLanguage({"pt-BR"}) == "pt-BR" && SystemLanguage({"de"}) == "de" && SystemLanguage({}).empty());
        CHECK(std::string(ConnectionName(NetPath::Wired)) == "wifi" && std::string(ConnectionName(NetPath::None)) == "none");
        CHECK(FrameCapForThermal(Thermal::Nominal) == 0 && FrameCapForThermal(Thermal::Serious) == 30 && FrameCapForThermal(Thermal::Critical) == 20);
        CHECK(std::string(ThermalName(Thermal::Fair)) == "fair");
        HapticPlan h = PlanHaptic(20, 0.9f);
        CHECK(!h.continuous && h.style == ImpactStyle::Heavy && h.intensity == 0.9f);
        CHECK(PlanHaptic(20, 0.1f).style == ImpactStyle::Light && PlanHaptic(20, 0.5f).style == ImpactStyle::Medium);
        h = PlanHaptic(500, 2.0f);
        CHECK(h.continuous && h.intensity == 1.0f && h.seconds == 0.5f && h.sharpness > 0.69f);
        CHECK(PlanHaptic(100000, 0.5f).seconds == 30.0f);
        CHECK(PlanHaptic(0, 1.0f).intensity == 0.0f && PlanHaptic(100, -1.0f).intensity == 0.0f);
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

    // ---- Info.plist --------------------------------------------------------------------------------------------------
    {
        IosAppSettings s;
        s.bundleId = "com.okayspace.demo"; s.displayName = "Rock & Roll <Demo>"; s.version = "1.2.3"; s.build = "45";
        s.orientations = kAllowLandscape; s.backgroundAudio = true;
        s.usage[(int)Permission::Camera] = "Scan a QR code to join a friend's game.";
        s.usage[(int)Permission::Microphone] = "Voice chat with your team.";
        CHECK(CheckSettings(s).empty());
        const std::string p = MakeInfoPlist(s);
        CHECK(Has(p, "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\""));
        CHECK(Has(p, "<key>CFBundleIdentifier</key>\n\t<string>com.okayspace.demo</string>"));
        CHECK(Has(p, "<string>Rock &amp; Roll &lt;Demo&gt;</string>"));
        CHECK(Has(p, "<key>NSCameraUsageDescription</key>\n\t<string>Scan a QR code to join a friend&apos;s game.</string>") ||
              Has(p, "<key>NSCameraUsageDescription</key>\n\t<string>Scan a QR code to join a friend's game.</string>"));
        CHECK(Has(p, "NSMicrophoneUsageDescription") && !Has(p, "NSLocationWhenInUseUsageDescription"));
        CHECK(Has(p, "<key>UISupportedInterfaceOrientations</key>\n\t<array>\n\t\t<string>UIInterfaceOrientationLandscapeLeft</string>\n\t\t<string>UIInterfaceOrientationLandscapeRight</string>\n\t</array>"));
        CHECK(!Has(p.substr(0, p.find("UISupportedInterfaceOrientations~ipad")), "UIInterfaceOrientationPortrait<"));
        CHECK(Has(p, "<string>OkaySceneDelegate</string>") && Has(p, "<string>LaunchBackground</string>"));
        CHECK(Has(p, "<key>UIBackgroundModes</key>\n\t<array>\n\t\t<string>audio</string>"));
        CHECK(Has(p, "<key>UIStatusBarHidden</key>\n\t<true/>") && Has(p, "<string>metal</string>"));
        CHECK(Has(p, "<string>ExtendedGamepad</string>"));
        // balanced tags
        auto count = [&](const std::string& t) { std::size_t n = 0, at = 0; while ((at = p.find(t, at)) != std::string::npos) { ++n; at += t.size(); } return n; };
        CHECK(count("<dict>") == count("</dict>") && count("<array>") == count("</array>") && count("<key>") == count("</key>"));
        CHECK(MakeInfoPlist(s) == p);   // stable text
        s.launchColor[0] = 1.0f; s.launchColor[1] = 0.5f; s.launchColor[2] = 2.0f;
        const std::string j = LaunchColorSetJson(s);
        CHECK(Has(j, "\"red\" : \"1.000\"") && Has(j, "\"green\" : \"0.500\"") && Has(j, "\"blue\" : \"1.000\""));
        IosAppSettings bad; bad.bundleId = "nodots"; bad.version = "1.2.3.4"; bad.build = "x"; bad.orientations = 0; bad.teamId = "ABC";
        bad.usage[(int)Permission::LocationAlways] = "always";
        const auto errs = CheckSettings(bad);
        CHECK(errs.size() == 6);
        IosAppSettings bad2; bad2.bundleId = "com..x"; bad2.executable = "a/b"; bad2.displayName = "";
        CHECK(CheckSettings(bad2).size() == 3);
        CHECK(PlistEscape(std::string("a\x01" "b")) == "ab");
    }

    // ---- Bundle reader and PrefPath ----------------------------------------------------------------------------------
    {
        const std::filesystem::path tmp = std::filesystem::temp_directory_path() / ("okay_ios_test_" + std::to_string((long long)std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(tmp / "bundle" / "Game" / "scenes");
        { std::ofstream f(tmp / "bundle" / "Game" / "scenes" / "main.okayscene"); f << "scene"; }
        { std::ofstream f(tmp / "secret.txt"); f << "no"; }
        BundleReader r((tmp / "bundle").string(), "Game");
        CHECK(r.Exists("scenes/main.okayscene") && !r.Exists("scenes"));
        std::vector<std::uint8_t> data;
        CHECK(r.Read("scenes/main.okayscene", data) && std::string(data.begin(), data.end()) == "scene");
        CHECK(!r.Read("../../secret.txt", data) && !r.Read("/etc/passwd", data) && !r.Read("scenes\\main.okayscene", data));
        CHECK(!r.Read("scenes//main.okayscene", data) && !r.Read("./scenes/main.okayscene", data) && !r.Read("", data));
        CHECK(!r.Read("scenes/main.okayscene", data, 2));   // over the size limit
        CHECK(r.List("") == std::vector<std::string>{"scenes/"} && r.List("scenes") == std::vector<std::string>{"main.okayscene"});
        CHECK(r.List("..").empty() && !r.Write("x", "a", 1));
        CHECK(CleanAssetPath("a/b/c.png") == "a/b/c.png" && CleanAssetPath("a/../b").empty());
        ContainerRoots roots; roots.applicationSupport = (tmp / "Library" / "Application Support").string();
        const std::string pref = okay::ios::PrefPath(roots, "OkaySpace", "Demo");
        CHECK(!pref.empty() && pref.back() == '/' && std::filesystem::is_directory(pref));
        CHECK(okay::ios::PrefPath(roots, "..", "x").empty() && okay::ios::PrefPath(roots, "a/b", "x").empty());
        CHECK(okay::ios::PrefPath(ContainerRoots(), "a", "b").empty());

        // ---- The backend over a fake host ------------------------------------------------------------------------------
        FakeHost host; host.roots = roots; host.resources = (tmp / "bundle").string();
        IosBackend b(&host);
        CHECK(b.Init(platform::InitFlags()) && b.Kind() == platform::BackendKind::Own);
        int pauses = 0, saves = 0, lows = 0, safe = 0; bool lastPause = false;
        b.onPause = [&](bool p) { ++pauses; lastPause = p; };
        b.onSave = [&]() { ++saves; };
        b.onLowMemory = [&]() { ++lows; };
        b.onSafeArea = [&](const ViewMetrics&) { ++safe; };
        auto w = b.MakeWindow(platform::WindowDesc());
        CHECK(w && w->NativeHandle() == &host && !w->CreateGLContext(platform::GLAttributes()) && w->IsFullscreen());
        b.PushLifecycle(UiEvent::SceneWillConnect);
        InsetsPt in; in.top = 47; in.bottom = 34;
        CHECK(b.PushLayout(390, 844, 3.0f, in, Orientation::Portrait).size);
        b.PushLifecycle(UiEvent::SceneDidBecomeActive);
        auto ev = Drain(b);
        CHECK(Count(ev, platform::EventType::WindowResized) == 1 && Count(ev, platform::EventType::WindowFocusGained) == 1);
        int ww = 0, wh = 0; w->GetSize(ww, wh);
        CHECK(ww == 1170 && wh == 2532 && w->Dpi() == 288 && w->IsFocused() && pauses == 1 && !lastPause && safe == 1);
        CHECK(!b.PushLayout(390, 844, 3.0f, in, Orientation::Portrait).Any());   // same layout: nothing
        // One finger: finger events and the mouse; a second finger does not move the mouse.
        b.PushTouch(0xA, TouchPhase::Began, 10, 20);
        b.PushTouch(0xB, TouchPhase::Began, 50, 50);
        b.PushTouch(0xB, TouchPhase::Moved, 60, 60);
        b.PushTouch(0xA, TouchPhase::Moved, 11, 20);
        b.PushTouch(0xA, TouchPhase::Ended, 11, 20);
        b.PushTouch(0xB, TouchPhase::Ended, 60, 60);
        ev = Drain(b);
        CHECK(Count(ev, platform::EventType::FingerDown) == 2 && Count(ev, platform::EventType::FingerUp) == 2 && Count(ev, platform::EventType::FingerMotion) == 2);
        CHECK(Count(ev, platform::EventType::MouseButtonDown) == 1 && Count(ev, platform::EventType::MouseButtonUp) == 1);
        int mx = 0, my = 0; CHECK(b.MouseState(&mx, &my) == 0 && mx == 33 && my == 60);
        // Resign active: live touches end, focus lost, paused.
        b.PushTouch(0xC, TouchPhase::Began, 1, 1);
        b.PushLifecycle(UiEvent::SceneWillResignActive);
        ev = Drain(b);
        CHECK(Count(ev, platform::EventType::FingerUp) == 1 && Count(ev, platform::EventType::MouseButtonUp) == 1 && Count(ev, platform::EventType::WindowFocusLost) == 1);
        CHECK(pauses == 2 && lastPause);
        b.PushLifecycle(UiEvent::SceneDidEnterBackground);
        CHECK(saves == 1 && w->IsMinimized() && !w->PresentPixels(nullptr, 1, 1));
        b.PushLifecycle(UiEvent::MemoryWarning);
        CHECK(lows == 1);
        // Pads
        PadInfo pi; pi.vendorName = "Xbox Wireless Controller"; pi.productCategory = "Xbox One";
        const int idx = b.PadConnected(pi);
        ev = Drain(b);
        CHECK(Count(ev, platform::EventType::GamepadAdded) == 1 && b.GamepadDeviceCount() == 1 && b.IsGamepad(idx));
        auto pad = b.OpenGamepad(idx);
        CHECK(pad && pad->VendorId() == 0x045E);
        PadSnapshot ps; ps.b = true; b.PadState(idx, ps);
        CHECK(pad->Button(platform::GamepadButton::B));
        b.PadDisconnected(idx);
        ev = Drain(b);
        CHECK(Count(ev, platform::EventType::GamepadRemoved) == 1 && ev.back().deviceId == pad->InstanceId() && !b.IsGamepad(idx));
        CHECK(pad->Button(platform::GamepadButton::B));   // a view outlives the disconnect safely
        // Keys and text
        b.PushKey((int)platform::Key::W, true); b.PushKey((int)platform::Key::W, true);
        CHECK(b.IsKeyDown(platform::Key::W));
        b.PushText("ignored");   // text input is off
        b.StartTextInput(); CHECK(host.keyboard);
        b.PushText("héllo"); b.PushBackspace();
        ev = Drain(b);
        CHECK(Count(ev, platform::EventType::KeyDown) == 2 && Count(ev, platform::EventType::TextInput) == 1);
        b.StopTextInput(); CHECK(!host.keyboard);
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
            std::vector<float> in(2 * 441, 0.25f);
            CHECK(dev->Queue(in.data(), (std::uint32_t)(in.size() * sizeof(float))));
            std::vector<float> out(2 * 256, 9.0f);
            pull->Render(out.data(), 256);   // what the RemoteIO render callback calls
            CHECK_NEAR(out[10], 0.25f, 1e-5f);
        }
        CHECK(host.audio.stopped);
        CHECK(b.AudioDeviceCount(false) == 1 && b.AudioDeviceCount(true) == 0);
        // Services
        b.Vibrate(30, 0.8f); b.Vibrate(0, 1.0f);
        CHECK(host.haptics.size() == 1 && host.haptics[0].style == ImpactStyle::Heavy);
        PermissionStatus answer = PermissionStatus::Unavailable;
        b.RequestPermission(Permission::Camera, [&](PermissionStatus s) { answer = s; });
        CHECK(host.prompts == 0 && answer == PermissionStatus::NotAsked);   // no usage key: no prompt
        host.usageKeys[(int)Permission::Camera] = true;
        b.RequestPermission(Permission::Camera, [&](PermissionStatus s) { answer = s; });
        CHECK(host.prompts == 1 && answer == PermissionStatus::Granted && b.PermissionOf(Permission::Camera) == PermissionStatus::Granted);
        b.RequestPermission(Permission::Camera, [&](PermissionStatus s) { answer = s; });
        CHECK(host.prompts == 1);   // decided: no second prompt
        DeviceReport dr = b.DeviceInfo();
        CHECK(dr.paused && dr.battery == BatteryState::Charging);
        CHECK(b.ApplyThermal(Thermal::Critical) == 20 && host.frameRate == 20);
        b.KeepScreenOn(true); CHECK(host.keepAwake);
        b.LockOrientation(kAllowLandscape); CHECK(host.orient == kAllowLandscape);
        b.LockOrientation(0); CHECK(host.orient == kAllowAll);
        CHECK(b.ShareText("my score: 10") && host.shared == "my score: 10" && !b.ShareText(""));
        CHECK(b.Assets("Game").Exists("scenes/main.okayscene"));
        platform::DisplayInfo di; CHECK(b.DisplayAt(0, di) && di.w == 1170 && di.uy == 141 && !b.DisplayAt(1, di));
        b.PushLifecycle(UiEvent::WillTerminate);
        ev = Drain(b);
        CHECK(Count(ev, platform::EventType::Quit) == 1);
        std::error_code ec; std::filesystem::remove_all(tmp, ec);
    }

    TEST_MAIN_RESULT();
}
