// Tests for the Android port's pure pieces (platform/android/*.hpp): input mapping, the lifecycle, the manifest and version
// codes, signing checks, the tool command builders, adb device parsing, the asset index and the build plan and job.
// Linux, no SDK needed.
#include "AndroidAssets.hpp"
#include "AndroidCommands.hpp"
#include "AndroidDevice.hpp"
#include "AndroidInput.hpp"
#include "AndroidLifecycle.hpp"
#include "AndroidManifest.hpp"
#include "AndroidPackage.hpp"
#include "AndroidSigning.hpp"
#include "okay/Core/ImageDecode.hpp"
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <cstdio>
#include <cmath>
#include <map>
#include <set>

using namespace okay::android;
namespace P = okay::platform;

static int g_fail = 0, g_pass = 0;
#define CHECK(c) do { if (c) ++g_pass; else { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static bool Has(const std::string& s, const std::string& sub) { return s.find(sub) != std::string::npos; }
static bool HasArg(const Command& c, const std::string& a) { for (const auto& x : c) if (x == a) return true; return false; }
static bool AnyHas(const std::vector<std::string>& v, const std::string& sub) { for (const auto& x : v) if (Has(x, sub)) return true; return false; }

static void TestKeys() {
    CHECK(KeyFor(keycode::A) == P::Key::A);
    CHECK(KeyFor(keycode::Z) == P::Key::Z);
    CHECK(KeyFor(keycode::N0) == P::Key::N0);
    CHECK(KeyFor(keycode::N0 + 1) == P::Key::N1);
    CHECK(KeyFor(keycode::N9) == P::Key::N9);
    CHECK(KeyFor(keycode::Back) == P::Key::Escape);
    CHECK(KeyFor(keycode::Enter) == P::Key::Return);
    CHECK(KeyFor(keycode::Del) == P::Key::Backspace);
    CHECK(KeyFor(keycode::ForwardDel) == P::Key::Delete);
    CHECK(KeyFor(keycode::F1) == P::Key::F1);
    CHECK(KeyFor(keycode::F12) == P::Key::F12);
    CHECK(KeyFor(keycode::Numpad0) == P::Key::Kp0);
    CHECK(KeyFor(keycode::Numpad9) == P::Key::Kp9);
    CHECK(KeyFor(keycode::DpadLeft) == P::Key::Left);
    CHECK(KeyFor(keycode::ShiftRight) == P::Key::RShift);
    CHECK(KeyFor(keycode::ButtonA) == P::Key::Unknown);   // a pad button is not a key
    CHECK(KeyFor(9999) == P::Key::Unknown);
    // Every mapped key code gives a distinct engine key (no two Android keys collide except Back/Escape and Enter/DpadCenter).
    std::map<int, int> seen;
    int dup = 0;
    for (int c = 0; c < 300; ++c) {
        const P::Key k = KeyFor(c);
        if (k == P::Key::Unknown) continue;
        if (seen.count((int)k) && !(k == P::Key::Escape || k == P::Key::Return)) ++dup;
        seen[(int)k] = c;
    }
    CHECK(dup == 0);
    P::GamepadButton b;
    CHECK(GamepadButtonFor(keycode::ButtonA, b) && b == P::GamepadButton::A);
    CHECK(GamepadButtonFor(keycode::ButtonSelect, b) && b == P::GamepadButton::Back);
    CHECK(GamepadButtonFor(keycode::ButtonL1, b) && b == P::GamepadButton::LeftShoulder);
    CHECK(GamepadButtonFor(keycode::DpadUp, b) && b == P::GamepadButton::DpadUp);
    CHECK(!GamepadButtonFor(keycode::A, b));
    CHECK(ModsFor(meta::Shift | meta::Ctrl) == (P::ModShift | P::ModCtrl));
    CHECK(ModsFor(meta::CapsLock) == P::ModCaps);
    CHECK(ModsFor(0) == 0);
}

static void TestTouchAndPads() {
    TouchAction t = DecodeTouch(motion::Down);
    CHECK(t.kind == TouchAction::Down && t.pointerIndex == 0);
    t = DecodeTouch(motion::PointerDown | (2 << motion::PointerIndexShift));
    CHECK(t.kind == TouchAction::Down && t.pointerIndex == 2);
    t = DecodeTouch(motion::PointerUp | (1 << motion::PointerIndexShift));
    CHECK(t.kind == TouchAction::Up && t.pointerIndex == 1);
    CHECK(DecodeTouch(motion::Move).kind == TouchAction::Move);
    CHECK(DecodeTouch(motion::Cancel).kind == TouchAction::CancelAll);
    CHECK(DecodeTouch(motion::HoverMove).kind == TouchAction::None);
    CHECK(TouchFraction(0, 1080) == 0.0f);
    CHECK(TouchFraction(1079, 1080) == 1.0f);
    CHECK(TouchFraction(-5, 1080) == 0.0f && TouchFraction(5000, 1080) == 1.0f);
    CHECK(TouchFraction(3, 0) == 0.0f);
    const P::Event e = FingerEvent(P::EventType::FingerDown, 7, 540, 0, 1081, 100, 55);
    CHECK(e.type == P::EventType::FingerDown && e.fingerId == 7 && e.fx == 0.5f && e.fy == 0.0f && e.timestampMs == 55);
    CHECK(IsTouchSource(source::Touchscreen) && !IsTouchSource(source::Gamepad));
    CHECK(IsGamepadSource(source::Gamepad) && IsGamepadSource(source::Joystick) && !IsGamepadSource(source::Keyboard));
    CHECK(IsGamepadSource(source::Gamepad | source::Dpad));
    CHECK(IsMouseSource(source::Mouse) && !IsMouseSource(source::Touchscreen));
    PadState p;
    p.SetAxes(1.0f, -1.0f, 0.5f, 0.0f, 0.2f, 0.0f, 0.6f, 1.0f, -1.0f, 0.0f);
    CHECK(p.axes[(int)P::GamepadAxis::LeftX] == 32767 && p.axes[(int)P::GamepadAxis::LeftY] == -32768);
    CHECK(p.axes[(int)P::GamepadAxis::TriggerLeft] == PadState::Trigger(0.6f));   // brake wins over a smaller LTRIGGER
    CHECK(p.axes[(int)P::GamepadAxis::TriggerRight] == 32767);
    CHECK(p.Button(P::GamepadButton::DpadLeft) && !p.Button(P::GamepadButton::DpadRight));
    p.buttons[(int)P::GamepadButton::A] = true;
    CHECK(p.Button(P::GamepadButton::A));
    CHECK(PadState::Stick(3.0f) == 32767 && PadState::Trigger(-1.0f) == 0);
}

static bool HasEvent(const LifecycleActions& a, P::EventType e) { for (auto x : a.events) if (x == e) return true; return false; }

static void TestLifecycle() {
    using ET = P::EventType;
    AndroidLifecycle l;
    CHECK(!l.ShouldRender());
    LifecycleActions a = l.Apply(AppCommand::Start);
    CHECK(a.events.empty() && l.Engine().Phase() == P::AppPhase::Active);
    a = l.Apply(AppCommand::Resume);
    CHECK(a.resumeAudio && !a.createSurface && a.events.empty());   // first resume: no window yet, nothing to resume from
    a = l.Apply(AppCommand::WindowCreated);
    CHECK(a.createSurface && a.insetsMayChange && l.ShouldRender());
    l.Apply(AppCommand::FocusGained);
    CHECK(l.Focused());
    a = l.Apply(AppCommand::Pause);   // onPause -> platform::Lifecycle::WillSuspend -> AppWillSuspend
    CHECK(a.pauseAudio && HasEvent(a, ET::AppWillSuspend) && l.Engine().Phase() == P::AppPhase::Inactive);
    CHECK(l.ShouldRender());   // Inactive: still on screen behind a dialog
    a = l.Apply(AppCommand::Pause);   // a second pause changes nothing
    CHECK(a.events.empty());
    a = l.Apply(AppCommand::WindowDestroyed);
    CHECK(a.destroySurface && !l.HasWindow() && !l.ShouldRender());
    a = l.Apply(AppCommand::Stop);   // onStop -> Suspending -> AppSuspended (the player saves)
    CHECK(HasEvent(a, ET::AppSuspended) && l.Engine().Phase() == P::AppPhase::Suspended && l.Engine().SuspendReady());
    a = l.Apply(AppCommand::Start);
    CHECK(HasEvent(a, ET::AppWillResume));
    a = l.Apply(AppCommand::Resume);   // onResume -> Resuming -> AppResumed
    CHECK(HasEvent(a, ET::AppResumed) && a.resumeAudio && !a.createSurface && l.Engine().Phase() == P::AppPhase::Active);
    a = l.Apply(AppCommand::WindowCreated);
    CHECK(a.createSurface);
    a = l.Apply(AppCommand::ConfigChanged);
    CHECK(a.resized && a.configChanged && a.insetsMayChange && a.events.empty());
    a = l.Apply(AppCommand::LowMemory);   // onLowMemory -> LowMemory -> AppLowMemory
    CHECK(HasEvent(a, ET::AppLowMemory));
    l.Back();
    a = l.Apply(AppCommand::WindowRedraw);
    CHECK(a.events.empty());   // the back press is not an app event (it reaches the game as Escape)
    a = l.Apply(AppCommand::Destroy);
    CHECK(a.quit && a.destroySurface && HasEvent(a, ET::Quit) && l.Quitting());
    a = l.Apply(AppCommand::Resume);
    CHECK(!a.resumeAudio && a.events.empty());   // nothing after destroy
    CHECK(AndroidLifecycle::MustWait(AppCommand::WindowDestroyed) && AndroidLifecycle::MustWait(AppCommand::Pause) && !AndroidLifecycle::MustWait(AppCommand::FocusGained));
    // A paused app keeps its window (a dialog on top): resuming does not make the surface twice.
    AndroidLifecycle m;
    m.Apply(AppCommand::Start); m.Apply(AppCommand::Resume); m.Apply(AppCommand::WindowCreated);
    m.Apply(AppCommand::Pause);
    a = m.Apply(AppCommand::Resume);
    CHECK(!a.createSurface && HasEvent(a, ET::AppResumed) && m.ShouldRender());
}

// The OkaySpace app's window in dp (native/AndroidAppMain.cpp): laid out in density-independent pixels (160 per inch), drawn at the
// screen's own pixels, so the UI is the size it is on any phone and sharp.
static void TestDpWindow() {
    CHECK(DpScale(160) == 1.0f && DpScale(480) == 3.0f && std::abs(DpScale(420) - 2.625f) < 1e-6f);
    CHECK(DpScale(0) == 1.0f && DpScale(0xfffe) == 1.0f && DpScale(0xffff) == 1.0f && DpScale(-5) == 1.0f);   // default / any / none
    int w = 0, h = 0;
    DpWindowSize(1080, 2400, 420, w, h);   // a 6.4-inch 1080 x 2400 phone at 420 dpi: 411 x 914 dp, as Android reports it
    CHECK(w == 411 && h == 914);
    DpWindowSize(1440, 3200, 560, w, h);   // a 1440 x 3200 phone at 560 dpi (3.5x)
    CHECK(w == 411 && h == 914);
    DpWindowSize(1170, 2532, 480, w, h);   // 3x
    CHECK(w == 390 && h == 844);
    DpWindowSize(800, 1280, 0, w, h);      // no density: pixels
    CHECK(w == 800 && h == 1280);
    DpWindowSize(0, -3, 480, w, h);        // never 0 or less
    CHECK(w == 1 && h == 1);
}

static void TestDeviceFeed() {
    CHECK(std::string(ConnectionName(0)) == "none" && std::string(ConnectionName(1)) == "wifi" && std::string(ConnectionName(2)) == "cellular");
    CHECK(std::abs(BatteryFraction(50, 100) - 0.5f) < 1e-6f && BatteryFraction(-1, 100) < 0 && BatteryFraction(5, 0) < 0);
    SafeArea s = SafeAreaFractions(1080, 2400, 0, 90, 0, 60);
    CHECK(s.top > 0.0374f && s.top < 0.0376f && s.bottom == 0.025f && s.left == 0.0f);
    s = SafeAreaFractions(0, 0, 10, 10, 10, 10);
    CHECK(s.left == 0 && s.top == 0);
    s = SafeAreaFractions(100, 100, 80, 0, 80, 0);   // nonsense insets are clamped to half the screen
    CHECK(s.left == 0.5f && s.right == 0.5f);
    namespace mo = okay::mobile;
    CHECK(OrientationFromRotation(0, true) == mo::Orientation::Portrait && OrientationFromRotation(1, true) == mo::Orientation::LandscapeLeft &&
          OrientationFromRotation(2, true) == mo::Orientation::PortraitUpsideDown && OrientationFromRotation(3, true) == mo::Orientation::LandscapeRight);
    CHECK(OrientationFromRotation(0, false) == mo::Orientation::LandscapeLeft && OrientationFromRotation(3, false) == mo::Orientation::Portrait);
    CHECK(ThermalFromStatus(0) == okay::hw::ThermalState::Nominal && ThermalFromStatus(1) == okay::hw::ThermalState::Nominal &&
          ThermalFromStatus(2) == okay::hw::ThermalState::Fair && ThermalFromStatus(3) == okay::hw::ThermalState::Serious &&
          ThermalFromStatus(6) == okay::hw::ThermalState::Critical);
    CHECK(ScreenOrientationFor(mo::kOrientPortrait) == 1 && ScreenOrientationFor(mo::kOrientLandscape) == 6 && ScreenOrientationFor(mo::kOrientAll) == 10 &&
          ScreenOrientationFor(mo::kOrientSensor) == 2 && ScreenOrientationFor(mo::kOrientLandscapeRight) == 8 &&
          ScreenOrientationFor(mo::kOrientPortrait | mo::kOrientLandscapeLeft) == -1);
    CHECK(FormFactorFor(411) == okay::hw::FormFactor::Phone && FormFactorFor(600) == okay::hw::FormFactor::Tablet);
}

static void TestManifest() {
    CHECK(CheckPackageId("com.studio.game").empty());
    CHECK(CheckPackageId("com.Studio_2.game3").empty());
    CHECK(!CheckPackageId("game").empty());
    CHECK(!CheckPackageId("com..game").empty());
    CHECK(!CheckPackageId(".com.game").empty());
    CHECK(!CheckPackageId("com.2game").empty());
    CHECK(!CheckPackageId("com.my-game").empty());
    CHECK(!CheckPackageId("").empty());
    CHECK(VersionCodeFor("1.2.3") == 10203);
    CHECK(VersionCodeFor("2.0") == 20000);
    CHECK(VersionCodeFor("0.0.0") == 1);
    CHECK(VersionCodeFor("") == 1);
    CHECK(VersionCodeFor("1.150.7") == 19907);   // minor clamped to 99
    CHECK(VersionCodeFor("v3") == 1);            // not a number
    CHECK(VersionCodeFor("1.2.3-beta") == 10203);
    CHECK(VersionCodeFor("999999.0.0") == kMaxVersionCode);
    CHECK(VersionCodeFor("1.2.4") > VersionCodeFor("1.2.3") && VersionCodeFor("1.3.0") > VersionCodeFor("1.2.99"));
    AppSettings s;
    s.packageId = "com.okay.demo"; s.label = "Demo & <Friends>"; s.versionName = "1.4.2";
    s.permissions = {"VIBRATE", "android.permission.INTERNET", "VIBRATE"};
    s.orientation = Orientation::Portrait;
    CHECK(CheckSettings(s).empty());
    CHECK(EffectiveVersionCode(s) == 10402);
    s.versionCode = 77;
    CHECK(EffectiveVersionCode(s) == 77);
    const std::string x = ManifestXml(s);
    CHECK(Has(x, "package=\"com.okay.demo\""));
    CHECK(Has(x, "android:versionCode=\"77\""));
    CHECK(Has(x, "android:versionName=\"1.4.2\""));
    CHECK(Has(x, "android:minSdkVersion=\"26\" android:targetSdkVersion=\"34\""));
    CHECK(Has(x, "android:hasCode=\"false\""));
    CHECK(Has(x, "android.app.NativeActivity"));
    CHECK(Has(x, "android:name=\"android.app.lib_name\" android:value=\"okayplayer\""));
    CHECK(Has(x, "android:screenOrientation=\"portrait\""));
    CHECK(Has(x, "Demo &amp; &lt;Friends&gt;"));
    CHECK(Has(x, "android:glEsVersion=\"0x00030000\""));
    size_t n = 0, p = 0;
    while ((p = x.find("android.permission.VIBRATE", p)) != std::string::npos) { ++n; ++p; }
    CHECK(n == 1);   // the duplicate permission is written once
    CHECK(Has(x, "android.permission.INTERNET"));
    CHECK(!Has(x, "android:debuggable"));
    s.debuggable = true; s.iconResource = "@mipmap/ic_launcher";
    CHECK(Has(ManifestXml(s), "android:debuggable=\"true\"") && Has(ManifestXml(s), "android:icon=\"@mipmap/ic_launcher\""));
    AppSettings bad;
    bad.packageId = "x"; bad.minSdk = 21; bad.targetSdk = 20; bad.permissions = {"BAD PERM"}; bad.label = "";
    const auto probs = CheckSettings(bad);
    CHECK(probs.size() == 5);
    Orientation o;
    CHECK(ParseOrientation("landscape", o) && o == Orientation::Landscape);
    CHECK(ParseOrientation("sensor-portrait", o) && o == Orientation::SensorPortrait);
    CHECK(!ParseOrientation("sideways", o));
}

static void TestSigning() {
    std::map<std::string, std::string> env;
    std::set<std::string> files;
    auto getenv = [&](const char* n) -> const char* { auto it = env.find(n); return it == env.end() ? nullptr : it->second.c_str(); };
    auto exists = [&](const std::string& p) { return files.count(p) > 0; };
    SigningConfig dbg;
    CHECK(CheckSigning(dbg, getenv, exists).empty());
    SigningConfig rel; rel.release = true;
    auto pr = CheckSigning(rel, getenv, exists);
    CHECK(AnyHas(pr, "keystore file") && AnyHas(pr, "alias") && AnyHas(pr, "OKAY_ANDROID_KEYSTORE_PASSWORD"));
    rel.keystorePath = "/k/release.jks"; rel.keyAlias = "upload";
    pr = CheckSigning(rel, getenv, exists);
    CHECK(AnyHas(pr, "does not exist"));
    files.insert("/k/release.jks");
    env["OKAY_ANDROID_KEYSTORE_PASSWORD"] = "s3cret"; env["OKAY_ANDROID_KEY_PASSWORD"] = "k3y";
    CHECK(CheckSigning(rel, getenv, exists).empty());
    rel.keyPassEnv = "";
    CHECK(CheckSigning(rel, getenv, exists).empty());
    rel.storePassEnv = "1BAD-NAME";
    CHECK(AnyHas(CheckSigning(rel, getenv, exists), "not a valid environment variable name"));
    CHECK(ValidEnvName("MY_PASS_2") && !ValidEnvName("2X") && !ValidEnvName("A B") && !ValidEnvName(""));
    CHECK(DefaultDebugKeystore("/home/u/") == "/home/u/.okayspace/android/debug.keystore");
}

static void TestCommands() {
    SdkLayout s; s.root = "/sdk";
    CHECK(s.Aapt2() == "/sdk/build-tools/34.0.0/aapt2");
    CHECK(s.Adb() == "/sdk/platform-tools/adb");
    CHECK(s.AndroidJar() == "/sdk/platforms/android-34/android.jar");
    CHECK(s.NdkToolchainFile() == "/sdk/ndk/27.3.13750724/build/cmake/android.toolchain.cmake");
    SdkLayout w; w.root = "C:\\sdk\\"; w.host.windows = true;
    CHECK(w.Adb() == "C:\\sdk\\platform-tools/adb.exe" && w.Apksigner() == "C:\\sdk\\build-tools/34.0.0/lib/apksigner.jar");
    std::set<std::string> have{s.Aapt2(), s.Zipalign(), s.Apksigner(), s.AndroidJar(), s.Adb()};
    auto ex = [&](const std::string& p) { return have.count(p) > 0; };
    auto miss = MissingTools(s, ex);
    CHECK(miss.size() == 1 && Has(miss[0], "NDK"));
    have.insert(s.NdkToolchainFile());
    CHECK(MissingTools(s, ex).empty());
    SdkLayout none;
    CHECK(MissingTools(none, ex).size() == 1);
    const Command link = Aapt2Link(s, "/st/AndroidManifest.xml", "/ex/assets", "/w/u.apk", 26, 34, 10203, "1.2.3");
    CHECK(link[1] == "link" && HasArg(link, "-I") && HasArg(link, "/sdk/platforms/android-34/android.jar") && HasArg(link, "-A") && HasArg(link, "10203"));
    const Command za = ZipalignApk(s, "in.apk", "out.apk");
    CHECK(za[1] == "-p" && za[2] == "-f" && za[3] == "4" && za[4] == "in.apk");
    SigningConfig dbg; dbg.keystorePath = "/d.ks";
    const Command sd = ApksignerSign(s, dbg, "a.apk", "s.apk");
    CHECK(sd[0] == "java" && sd[1] == "-jar" && HasArg(sd, "androiddebugkey") && HasArg(sd, "pass:android") && sd.back() == "a.apk" && HasArg(sd, "s.apk"));
    SigningConfig rel; rel.release = true; rel.keystorePath = "/r.jks"; rel.keyAlias = "upload";
    const Command sr = ApksignerSign(s, rel, "a.apk", "s.apk");
    CHECK(HasArg(sr, "env:OKAY_ANDROID_KEYSTORE_PASSWORD") && HasArg(sr, "env:OKAY_ANDROID_KEY_PASSWORD") && HasArg(sr, "upload"));
    for (const auto& a : sr) CHECK(a.rfind("pass:", 0) != 0);   // a release password never appears on the command line
    rel.keyPassEnv = "";
    const Command sr2 = ApksignerSign(s, rel, "a.apk", "s.apk");
    size_t envs = 0; for (const auto& a : sr2) if (a == "env:OKAY_ANDROID_KEYSTORE_PASSWORD") ++envs;
    CHECK(envs == 2);
    const Command kt = KeytoolDebugKeystore("keytool", "/d.ks");
    CHECK(kt[1] == "-genkeypair" && HasArg(kt, "RSA") && HasArg(kt, "androiddebugkey"));
    CHECK(CommandLine(AdbInstall(s, "emulator-5554", "/w/my game.apk")) == "/sdk/platform-tools/adb -s emulator-5554 install -r \"/w/my game.apk\"");
    CHECK(CommandLine(AdbLaunch(s, "", "com.a.b")) == "/sdk/platform-tools/adb shell am start -n com.a.b/android.app.NativeActivity");
    CHECK(CommandLine(AdbLaunch(s, "X", "com.a.b", true)) == "/sdk/platform-tools/adb -s X shell am start -D -n com.a.b/android.app.NativeActivity");
    CHECK(CommandLine(AdbStop(s, "", "com.a.b")) == "/sdk/platform-tools/adb shell am force-stop com.a.b");
    CHECK(CommandLine(AdbLogcat(s, "", "1234")) == "/sdk/platform-tools/adb logcat --pid 1234");
    CHECK(HasArg(AdbLogcat(s, "", ""), "OkaySpace:V"));
    CHECK(CommandLine(AdbPidof(s, "", "com.a.b")) == "/sdk/platform-tools/adb shell pidof com.a.b");
    const auto steps = DebugSteps(s, "", "com.a.b", Abi::Arm64);
    CHECK(steps.size() == 9 && Has(steps[1], "aarch64/lldb-server") && Has(steps[7], "pidof com.a.b"));
    Abi abi;
    CHECK(ParseAbi("arm64-v8a", abi) && abi == Abi::Arm64 && ParseAbi("x86_64", abi) && abi == Abi::X86_64 && !ParseAbi("mips", abi));
}

static void TestDevices() {
    const std::string out = "List of devices attached\n"
                            "emulator-5554          device product:sdk_gphone64_x86_64 model:sdk_gphone64_x86_64 device:emu64xa transport_id:1\r\n"
                            "R58M12ABCDE            unauthorized usb:1-1 transport_id:2\n"
                            "\n";
    const auto devs = ParseDevices(out);
    CHECK(devs.size() == 2);
    CHECK(devs[0].serial == "emulator-5554" && devs[0].state == "device" && devs[0].emulator && devs[0].model == "sdk_gphone64_x86_64");
    CHECK(devs[1].state == "unauthorized" && !devs[1].emulator);
    std::string why;
    CHECK(PickDevice(devs, "", why) == "emulator-5554");
    CHECK(PickDevice(devs, "R58M12ABCDE", why).empty() && Has(why, "not authorised"));
    CHECK(PickDevice({}, "", why).empty() && Has(why, "no Android device"));
    CHECK(PickDevice({devs[1]}, "", why).empty() && Has(why, "allowed USB debugging"));
    std::vector<Device> two = {devs[0], devs[0]}; two[1].serial = "emulator-5556";
    CHECK(PickDevice(two, "", why).empty() && Has(why, "more than one"));
    CHECK(PickDevice(two, "emulator-5556", why) == "emulator-5556");
}

static void TestAssets() {
    CHECK(SafeAssetPath("Assets\\tex\\a.png") == "Assets/tex/a.png");
    CHECK(SafeAssetPath("game.okayscene") == "game.okayscene");
    CHECK(SafeAssetPath("../etc/passwd").empty());
    CHECK(SafeAssetPath("a/../b").empty());
    CHECK(SafeAssetPath("/abs").empty());
    CHECK(SafeAssetPath("C:/x").empty());
    CHECK(SafeAssetPath("a//b").empty());
    CHECK(SafeAssetPath("./a").empty());
    CHECK(SafeAssetPath("").empty());
    std::vector<std::pair<std::string, uint64_t>> files = {{"game.okayscene", 10}, {"Assets/a.png", 99}, {"../bad", 1}, {"okay_assets.txt", 5}};
    int refused = 0;
    const std::string idx = AssetIndexText(files, 10203, &refused);
    CHECK(refused == 2);
    AssetIndex ai;
    CHECK(ParseAssetIndex(idx, ai));
    CHECK(ai.files.size() == 2 && ai.files[0] == "game.okayscene" && ai.files[1] == "Assets/a.png" && ai.stamp.size() == 16);
    CHECK(!ParseAssetIndex("hello\nstamp x\n", ai));
    CHECK(!ParseAssetIndex(std::string(kAssetIndexMagic) + "\nnostamp\n", ai));
    const std::string s1 = AssetStamp({{"a", 1}}, 1), s2 = AssetStamp({{"a", 2}}, 1), s3 = AssetStamp({{"a", 1}}, 2);
    CHECK(s1 != s2 && s1 != s3 && s1 == AssetStamp({{"a", 1}}, 1));
    CHECK(NeedsExtract("abc", "") && NeedsExtract("abc", "abd") && !NeedsExtract("abc", "abc") && NeedsExtract("", ""));
    DeviceDirs d; d.files = "/data/user/0/com.a.b/files";
    CHECK(d.Game() == "/data/user/0/com.a.b/files/game/" && d.Saves() == "/data/user/0/com.a.b/files/save/");
}

struct FakeRunner : ProcessRunner {
    std::vector<Command> ran;
    int failAt = -1;
    int polls = 0;
    bool Start(const Command& c, const std::string&, std::string&) override { ran.push_back(c); polls = 0; return true; }
    bool Poll(std::string& out) override { if (polls++ == 0) { out += "working\n"; return true; } return false; }
    int ExitCode() const override { return (int)ran.size() - 1 == failAt ? 3 : 0; }
    void Stop() override {}
};

/// A request on a fake SDK at /sdk: every tool PlanBuild looks for is in `have`.
static BuildRequest FakeSdkRequest(std::set<std::string>& have) {
    BuildRequest r;
    r.sdk.root = "/sdk";
    for (const std::string& p : {r.sdk.Aapt2(), r.sdk.Zipalign(), r.sdk.Apksigner(), r.sdk.AndroidJar(), r.sdk.Adb(), r.sdk.NdkToolchainFile()}) have.insert(p);
    return r;
}

static void TestPlanAndJob() {
    std::set<std::string> have;
    BuildRequest r = FakeSdkRequest(have);
    auto ex = [&](const std::string& p) { return have.count(p) > 0; };
    r.app.packageId = "com.okay.demo";
    r.exportDir = "/ex"; r.workDir = "/w"; r.outApk = "/out/demo.apk";
    std::vector<std::string> probs;
    auto plan = PlanBuild(r, probs, ex);
    CHECK(plan.empty() && AnyHas(probs, "assets/game.okayscene") && AnyHas(probs, "no player library"));
    {   // The OkaySpace app (okay-android-app) ships no game: an export with no game is not a problem then.
        BuildRequest app = r; app.noGame = true;
        std::vector<std::string> ap;
        CHECK(PlanBuild(app, ap, ex).empty() && !AnyHas(ap, "assets/game.okayscene") && AnyHas(ap, "no player library"));
    }
    have.insert("/ex/assets/game.okayscene");
    r.engineSource = "/engine"; have.insert("/engine/CMakeLists.txt");
    r.abis = {Abi::Arm64, Abi::X86_64};
    probs.clear();
    plan = PlanBuild(r, probs, ex);
    CHECK(probs.empty());
    std::vector<std::string> labels; for (const auto& s : plan) labels.push_back(s.label);
    CHECK(AnyHas(labels, "Compiling the player library for arm64-v8a") && AnyHas(labels, "Compiling the player library for x86_64"));
    CHECK(AnyHas(labels, "debug keystore") && AnyHas(labels, "aapt2") && AnyHas(labels, "zipalign") && AnyHas(labels, "debug key"));
    const Step* conf = nullptr; const Step* add = nullptr;
    for (const auto& s : plan) { if (Has(s.label, "Configuring the engine for arm64")) conf = &s; if (Has(s.label, "Adding the native")) add = &s; }
    CHECK(conf && HasArg(conf->cmd, "-DANDROID_ABI=arm64-v8a") && HasArg(conf->cmd, "-DOKAY_BUILD_ANDROID=ON") && HasArg(conf->cmd, "-DANDROID_PLATFORM=android-26"));
    CHECK(!AnyHas(labels, "llvm-strip"));   // no strip tool in the fake SDK: the library is copied as it is
    have.insert(r.sdk.Strip());
    probs.clear();
    plan = PlanBuild(r, probs, ex);
    { std::vector<std::string> l2; const Step* st = nullptr;
      for (const auto& s2 : plan) { l2.push_back(s2.label); if (Has(s2.label, "llvm-strip")) st = &s2; }
      CHECK(st && st->cmd[1] == "--strip-debug" && st->cmd.back().find("libokayplayer.so") != std::string::npos); }
    for (const auto& s2 : plan) { if (Has(s2.label, "Adding the native")) add = &s2; }
    CHECK(add && add->cwd == "/w/stage" && HasArg(add->cmd, "lib/arm64-v8a/libokayplayer.so") && HasArg(add->cmd, "lib/x86_64/libokayplayer.so"));
    // A prebuilt library skips compiling.
    r.prebuiltLibs = {{Abi::Arm64, "/editor/android/arm64-v8a/libokayplayer.so"}, {Abi::X86_64, "/editor/android/x86_64/libokayplayer.so"}};
    have.insert(r.prebuiltLibs[0].second); have.insert(r.prebuiltLibs[1].second);
    probs.clear();
    plan = PlanBuild(r, probs, ex);
    labels.clear(); for (const auto& s : plan) labels.push_back(s.label);
    CHECK(probs.empty() && !AnyHas(labels, "Compiling"));
    // Release signing without the password variable refuses to start.
    r.signing.release = true; r.signing.keystorePath = "/k.jks"; r.signing.keyAlias = "a"; r.signing.storePassEnv = "OKAY_TEST_NO_SUCH_VAR_123";
    have.insert("/k.jks");
    probs.clear();
    CHECK(PlanBuild(r, probs, ex).empty() && AnyHas(probs, "OKAY_TEST_NO_SUCH_VAR_123"));
    // The job runs the command steps through the runner and stops at the first failure.
    std::vector<Step> steps;
    int internalRuns = 0;
    steps.push_back({"one", {"prog1"}, "", nullptr, false});
    steps.push_back({"two", {}, "", [&](std::string&) { ++internalRuns; return true; }, false});
    steps.push_back({"three", {"prog3"}, "", nullptr, true});
    steps.push_back({"four", {"prog4"}, "", nullptr, false});
    steps.push_back({"five", {"prog5"}, "", nullptr, false});
    FakeRunner fr; fr.failAt = 1;   // the second program run ("three", optional) fails
    Job job(steps, fr);
    int guard = 0;
    while (job.Poll() && guard++ < 100) {}
    CHECK(job.Done() && job.Ok() && internalRuns == 1 && fr.ran.size() == 4);
    const std::string log = job.TakeLog();
    CHECK(Has(log, "== one") && Has(log, "working") && Has(log, "going on") && Has(log, "Done."));
    FakeRunner fr2; fr2.failAt = 2;   // "four" fails: "five" never runs
    Job job2(steps, fr2);
    guard = 0;
    while (job2.Poll() && guard++ < 100) {}
    CHECK(job2.Done() && !job2.Ok() && fr2.ran.size() == 3 && Has(job2.Error(), "four failed (exit code 3)"));
    CHECK(job2.Progress() < 1.0f);
}

// The OkaySpace app (--no-game, no --icon) gets the app logo (shared/AppIcon.hpp AppIconRgba) as its launcher icon at every
// density (mdpi 48 .. xxxhdpi 192) and a 512 px store icon next to the APK; a game keeps its own icon (one PNG) or none.
static std::string ReadAll(const std::filesystem::path& p) { std::ifstream f(p, std::ios::binary); return std::string(std::istreambuf_iterator<char>(f), {}); }
static void TestAppIcons() {
    namespace fs = std::filesystem;
    const fs::path tmp = fs::temp_directory_path() / ("okay_android_icons_" + std::to_string((long long)std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(tmp / "ex" / "assets");
    std::set<std::string> have;
    BuildRequest r = FakeSdkRequest(have);
    r.prebuiltLibs = {{Abi::Arm64, "/prebuilt/libokayapp.so"}}; have.insert("/prebuilt/libokayapp.so");
    auto ex = [&](const std::string& p) { return have.count(p) > 0; };
    r.app.packageId = "com.okayspace.app";
    r.noGame = true;
    r.exportDir = (tmp / "ex").string(); r.workDir = (tmp / "w").string(); r.outApk = (tmp / "out" / "OkaySpace.apk").string();
    std::vector<std::string> probs;
    std::vector<Step> plan = PlanBuild(r, probs, ex);
    CHECK(probs.empty() && !plan.empty());
    const Step* draw = nullptr; const Step* comp = nullptr; const Step* man = nullptr; const Step* link = nullptr;
    for (const Step& s : plan) {
        if (Has(s.label, "Drawing the app's launcher icons")) draw = &s;
        if (Has(s.label, "Compiling the launcher icon")) comp = &s;
        if (Has(s.label, "Writing AndroidManifest.xml")) man = &s;
        if (Has(s.label, "Linking the manifest")) link = &s;
    }
    CHECK(draw && draw->internal && comp && man && link);
    if (draw && draw->internal && comp && man && link) {
        std::string err;
        CHECK(draw->internal(err) && err.empty());
        const fs::path res = tmp / "w" / "stage" / "res";
        const std::pair<const char*, int> dens[] = {{"mipmap-mdpi", 48}, {"mipmap-hdpi", 72}, {"mipmap-xhdpi", 96}, {"mipmap-xxhdpi", 144}, {"mipmap-xxxhdpi", 192}};
        CHECK(LauncherIcons().size() == 5);
        for (const auto& d : dens) {
            okay::DecodedImage img;
            const fs::path f = res / d.first / "ic_launcher.png";
            CHECK(okay::DecodeImageFile(f.string(), img) && img.width == d.second && img.height == d.second);
            CHECK(img.rgba == okay::AppIconRgba(d.second, false));   // the logo, rounded tile (Android shows it as drawn)
            const std::string b = ReadAll(f);
            CHECK(b.size() > 25 && b[25] == 6);   // RGBA: the rounded corners are see-through
        }
        const fs::path store = tmp / "out" / "OkaySpace-store-icon-512.png";
        CHECK(StoreIconPath(r.outApk) == store.string());
        okay::DecodedImage big;
        CHECK(okay::DecodeImageFile(store.string(), big) && big.width == 512 && big.height == 512 && big.rgba == okay::AppIconRgba(512, true));
        const std::string sb = ReadAll(store);
        CHECK(sb.size() > 25 && sb[25] == 2);   // the store icon is a full opaque square (RGB, no alpha)
        if (const char* shots = std::getenv("OKAY_SHOT_DIR"); shots && *shots) {   // a picture for a person (never committed)
            std::error_code ec;
            fs::copy_file(res / "mipmap-xxxhdpi" / "ic_launcher.png", fs::path(shots) / "android_ic_launcher_192.png", fs::copy_options::overwrite_existing, ec);
        }
        // One aapt2 compile of the whole res/ folder into a zip the link step takes.
        CHECK(HasArg(comp->cmd, "--dir") && HasArg(comp->cmd, res.string()) && Has(comp->cmd.back(), ".zip"));
        CHECK(link->cmd.back() == comp->cmd.back());
        CHECK(man->internal(err));
        CHECK(Has(ReadAll(tmp / "w" / "stage" / "AndroidManifest.xml"), "android:icon=\"@mipmap/ic_launcher\""));
    }
    // A game with its own icon: that picture, copied once and compiled as one file (no drawing, no store icon).
    BuildRequest g = r; g.noGame = false; have.insert(r.exportDir + "/assets/game.okayscene");
    g.iconPng = "/my/icon.png";
    plan = PlanBuild(g, probs, ex);
    std::vector<std::string> labels; for (const Step& s : plan) labels.push_back(s.label);
    CHECK(AnyHas(labels, "Copying the launcher icon") && !AnyHas(labels, "Drawing the app's launcher icons"));
    for (const Step& s : plan) if (Has(s.label, "Compiling the launcher icon")) CHECK(!HasArg(s.cmd, "--dir") && Has(s.cmd[2], "mipmap-xxxhdpi"));
    // A game with no icon: none (the system's default), as before.
    g.iconPng.clear();
    plan = PlanBuild(g, probs, ex);
    labels.clear(); for (const Step& s : plan) labels.push_back(s.label);
    CHECK(!AnyHas(labels, "launcher icon"));
    std::error_code ec; fs::remove_all(tmp, ec);
}

int main() {
    TestKeys();
    TestTouchAndPads();
    TestLifecycle();
    TestDeviceFeed();
    TestDpWindow();
    TestManifest();
    TestSigning();
    TestCommands();
    TestDevices();
    TestAssets();
    TestPlanAndJob();
    TestAppIcons();
    std::printf("android: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
