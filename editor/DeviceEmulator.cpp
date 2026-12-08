// The device simulator, the UI part (DeviceEmulator.hpp): the Game view's Device controls, the Simulator window's
// toolbar and sensors / environment panel, the keyboard, touch points, the app screens, screenshots, screen recording,
// and what the frame loop hands the game. The numbers, geometry, touch, keyboard, sensors, lifecycle and settings logic
// are in DeviceEmulatorModel.cpp; the device pictures in DeviceFrameDraw.cpp. Drawn with OkayUI through the editor's
// Dear-ImGui-named API (okayui/probe/imgui.h), like the rest of the editor.
// Written for this engine from the model's numbers; no simulator or SDK frames, pictures or code.
#include "DeviceEmulator.hpp"
#include "DeviceFrameDraw.hpp"
#include "ConsolePanel.hpp"     // ConsoleLog
#include "EditorWidgets.hpp"    // BeginDropdown, IconButton
#include "MainShared.hpp"       // SaveSettings
#include "ProjectCreate.hpp"    // okayproj::layout (ProjectSettings/, Logs/), WriteTextAtomic, ReadText
#include "okay/Audio/AudioMixer.hpp"
#include "okay/Core/DeviceStatus.hpp"
#include "okay/Core/DisplaySettings.hpp"
#include "okay/Core/Prefs.hpp"
#include "okay/Platform/Hardware.hpp"
#include "okay/Platform/Lifecycle.hpp"
#include "okay/Platform/Mobile.hpp"
#include "okay/Platform/MobilePower.hpp"
#include "okay/Platform/MobileSettings.hpp"
#include "okay/Platform/SuspendSave.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Core/Localization.hpp"
#include "okay/Core/Memory.hpp"
#include "okay/Core/Paths.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Net/NetSim.hpp"
#include "okay/Components/UIAnchor.hpp"
#include "okay/Components/UISafeArea.hpp"
#include "okay/Scene/SceneDeviceEvents.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <vector>

namespace oked {

namespace dm = okay::devemu;
namespace df = oked::devframe;

namespace {

constexpr const char* kPauseReason = "device";   // okay::Game's pause reason while the simulated app is not running
constexpr int kRecordFps = 15;

dm::Settings s_set;
std::string s_projectDir;
dm::Placement s_place;                 // the main device's screen in the view (last drawn)
bool s_placed = false;
dm::RotateAnimation s_rot;
dm::TouchEmulator s_touch;
dm::Pt s_lastTouch{-1.0f, -1.0f};
dm::Pt s_pan;
// The keyboard: its layout in game pixels (last drawn), its state, and what it typed.
dm::KeyboardLayout s_kb;
bool s_kbShown = false, s_kbShift = false, s_kbSymbols = false, s_kbHidden = false, s_kbPinned = false;
std::string s_typed;
int s_backspaces = 0;
bool s_enter = false, s_back = false;
// The network condition: the simulator's own values are kept while ours are applied, and put back after.
bool s_netOn = false;
okay::net::SimSettings s_netSaved;
// A screenshot asked for (taken two frames later, once the menu that asked has closed).
std::string s_shotPath;
int s_shotArm = 0;
bool s_wasActive = false;
// The Simulator window.
bool s_simShown = false;
int s_simDrawnFrame = -100;
// OKAY_UI_SIM developer keys for screenshots (UI round 18): "yours=1" opens the "Your devices" section, "menu=1" opens the Game
// view's "..." device options once. They change nothing a person sees.
bool s_devYours = false, s_devMenu = false;
// Sensors, the app's life, recording.
dm::MotionSim s_motion;
dm::MotionFrame s_motionNow;
dm::Lifecycle s_life;
double s_volumeShownAt = -10.0;
dm::AviWriter s_rec;
std::string s_recPath;
double s_recStart = 0.0, s_recNext = 0.0;
int s_recDue = 0;
// The game's memory: the process's private bytes when Play started, and now (read twice a second).
double s_memAt = -10.0;
double s_memNowMB = 0.0, s_memPlayStartMB = -1.0;
std::string s_appliedLanguage;
int s_editCustom = 0;
bool s_playingNow = false, s_wasPlaying = false;
// The device being drawn now: the main one, or an extra one (DevEmuBeginExtra).
struct Drawing { const dm::DeviceSpec* dev = nullptr; dm::Orientation o = dm::Orientation::Portrait; dm::Placement place; int slot = 1; };
Drawing s_draw;
Drawing s_mainDraw;
okay::UISafeInsetFractions s_mainInsets;
float s_mainCanvasW = 0.0f, s_mainCanvasH = 0.0f, s_mainResScale = 1.0f;
int s_rotVtx = -1;

const dm::DeviceSpec* Device() { return dm::FindDevice(s_set.device, s_set); }
double Now();

// ---- the simulator as the phone's system for the Mobile layer (okay/Platform/Mobile.hpp) ----------------------------------
namespace mo = okay::mobile;
std::vector<std::string> s_log;                 // the Simulator window's event log, newest last
double s_vibStart = -10.0, s_vibLen = 0.0;      // the frame shakes while a vibration plays
float s_vibStrength = 0.0f;
int s_promptPerm = -1;                          // a permission dialog on the screen (a Permission), -1 = none
mo::Settings s_projMobile;                      // the project's Mobile settings (project.okayproj mobile_* lines)
okay::hw::ThermalState s_thermal = okay::hw::ThermalState::Nominal;
bool s_lowPower = false;
bool s_hwSwapped = false;                       // hw::Current() holds the simulated device (the PC's own facts kept in s_realHw)
okay::hw::Snapshot s_realHw;
std::string s_hwFor;                            // the device id the simulated facts are for
okay::platform::AppRunState s_run;              // what the game loop does with the lifecycle events
mo::PowerDecision s_power;                      // the battery rule's answer this frame
double s_lastInputAt = 0.0;
int s_appliedQuality = -1;
int s_generation = 0;                           // DevEmuGeneration: device, orientation or insets changed
okay::UISafeInsetFractions s_lastInsets;

void LogEvent(const std::string& line) {
    s_log.push_back(line);
    if (s_log.size() > 60) s_log.erase(s_log.begin());
    ConsoleLog("Simulator: " + line);
}

std::string PatternText(const mo::Vibration& v) {
    std::string t;
    for (int ms : v.pattern) { if (!t.empty()) t += ','; t += std::to_string(ms); }
    return t;
}

// The simulated phone's answers: everything is possible, and every request shows in the event log.
struct SimServices : mo::DesktopServices {
    SimServices() { name = "simulator"; asksPermissions = true; hasKeyboard = true; canVibrate = canRotate = canKeepScreenOn = canOpenSettings = canShare = true; }
    // The game's Show / HideKeyboard: the simulated keyboard opens or closes (as if a text field had the focus).
    bool SetKeyboardVisible(bool visible) override {
        mo::DesktopServices::SetKeyboardVisible(visible);
        s_kbPinned = visible;
        if (visible) s_kbHidden = false;
        LogEvent(visible ? "show the on-screen keyboard" : "hide the on-screen keyboard");
        return true;
    }
    bool Vibrate(const mo::Vibration& v) override {
        mo::DesktopServices::Vibrate(v);
        if (v.pattern.empty()) return false;
        s_vibStart = Now(); s_vibLen = v.TotalMs() / 1000.0; s_vibStrength = v.strength;
        char b[64]; std::snprintf(b, sizeof b, " at strength %.2f", v.strength);
        LogEvent("vibrate " + PatternText(v) + " ms" + b);
        return true;
    }
    void CancelVibration() override { mo::DesktopServices::CancelVibration(); s_vibLen = 0.0; LogEvent("vibration cancelled"); }
    bool RequestPermission(mo::Permission p) override {
        const int i = (int)p;
        const mo::PermissionStatus st = asked[i] ? status[i] : mo::PermissionStatus::NotDetermined;
        // A system shows its dialog only while the answer is open: once granted, or refused for good, the answer comes back at once.
        const bool final = st == mo::PermissionStatus::Granted || st == mo::PermissionStatus::DeniedAlways || st == mo::PermissionStatus::Restricted;
        if (final) { mo::PostPermissionResult(p, st); LogEvent(std::string("asks for ") + mo::PermissionName(p) + ": already " + mo::PermissionStatusName(st)); return true; }
        s_promptPerm = i;
        LogEvent(std::string("asks for ") + mo::PermissionName(p) + ": the dialog is on the screen");
        return true;
    }
    bool SetAllowedOrientations(std::uint32_t mask) override {
        mo::DesktopServices::SetAllowedOrientations(mask);
        LogEvent("orientations allowed: " + mo::OrientationMaskText(mask));
        return true;
    }
    bool SetKeepScreenOn(bool on) override { mo::DesktopServices::SetKeepScreenOn(on); LogEvent(on ? "keep the screen on" : "the screen may lock again"); return true; }
    bool OpenAppSettings() override { mo::DesktopServices::OpenAppSettings(); LogEvent("opened the app's settings page"); return true; }
    bool ShareText(const std::string& text, const std::string& subject) override {
        mo::DesktopServices::ShareText(text, subject);
        LogEvent("share sheet: \"" + text + "\"" + (subject.empty() ? std::string() : " (subject \"" + subject + "\")"));
        return true;
    }
};
SimServices& Sim() { static SimServices s; return s; }

// The dialog's answer, as the device's system records it: iOS asks once (a refusal is final), Android twice.
void AnswerPrompt(bool allow) {
    if (s_promptPerm < 0) return;
    const int i = s_promptPerm;
    s_promptPerm = -1;
    SimServices& sim = Sim();
    const dm::DeviceSpec* d = Device();
    const bool ios = d && d->platform == dm::Platform::Ios;
    mo::PermissionStatus st = mo::PermissionStatus::Granted;
    if (!allow) st = (ios || (sim.asked[i] && sim.status[i] == mo::PermissionStatus::Denied)) ? mo::PermissionStatus::DeniedAlways : mo::PermissionStatus::Denied;
    sim.asked[i] = true;
    sim.status[i] = st;
    mo::PostPermissionResult((mo::Permission)i, st);
    LogEvent(std::string(mo::PermissionName((mo::Permission)i)) + ": " + mo::PermissionStatusName(st));
}

// The project's Mobile settings, read from its project.okayproj (only the mobile_* lines).
void LoadProjectMobile() {
    s_projMobile = mo::Settings{};
    if (s_projectDir.empty()) return;
    std::string text;
    if (!okayproj::ReadText((std::filesystem::u8path(s_projectDir) / "project.okayproj").u8string(), text)) return;
    std::size_t pos = 0;
    while (pos < text.size()) {
        std::size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::size_t eq = line.find('=');
        if (eq != std::string::npos && line.compare(0, 7, "mobile_") == 0) mo::ApplySettingLine(s_projMobile, line.substr(0, eq), line.substr(eq + 1));
    }
}

// Hand one simulated platform event to the shared layer, as a phone's backend would: DeviceStatus and the script events
// (okay::mobile::OnPlatformEvent), then the game loop's run state (save on suspend, as the player does).
void RaisePlatformEvent(okay::platform::EventType t, int x = 0) {
    okay::platform::Event e;
    e.type = t; e.x = x;
    mo::OnPlatformEvent(e);
    const okay::platform::AppRunState::Actions a = s_run.OnEvent(t);
    if (a.saveNow) {
        // The shared suspend save (okay/Platform/SuspendSave.hpp) with a phone's 5-second budget: the game's settings first.
        okay::platform::SuspendFlush f;
        const std::string prefs = s_projectDir.empty() ? std::string() : (std::filesystem::u8path(s_projectDir) / "Logs" / "simulator.okayprefs").u8string();
        f.Add("settings", [prefs](std::string& err) { if (prefs.empty()) return true; if (okay::Prefs::Save(prefs)) return true; err = "could not write " + prefs; return false; });
        const okay::platform::SuspendReport r = f.Run([] { return (std::uint64_t)(Now() * 1000.0); }, okay::platform::FlushBudgetMs(okay::platform::SuspendRemainingMs(0, 0)));
        LogEvent("suspend save: " + r.Summary());
    }
    if (a.freeMemory) LogEvent("low memory: the game should free what it can");
}
dm::Box ToBox(ImVec2 o, ImVec2 s) { return dm::Box{o.x, o.y, s.x, s.y}; }
ImU32 Col(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }
double Now() { return ImGui::GetTime(); }

std::string ShortLabel(const dm::DeviceSpec& d) {
    char b[128];
    if (d.year > 0) std::snprintf(b, sizeof b, "%s   %dx%d   %d", d.name.c_str(), d.width, d.height, d.year);
    else std::snprintf(b, sizeof b, "%s   %dx%d", d.name.c_str(), d.width, d.height);
    return b;
}

std::tm LocalNow() {
    std::time_t now = std::time(nullptr);
    std::tm lt{};
#ifdef _WIN32
    localtime_s(&lt, &now);
#else
    localtime_r(&now, &lt);
#endif
    return lt;
}

df::Look MakeLook() {
    df::Look l;
    l.dark = s_set.darkTheme; l.statusBar = s_set.statusBar; l.safeArea = s_set.safeArea;
    l.battery = s_set.battery; l.charging = s_set.charging; l.network = s_set.network; l.location = s_set.locationOn;
    const std::tm lt = LocalNow();
    l.hour = lt.tm_hour; l.minute = lt.tm_min;
    return l;
}

// Orientations the device itself allows (phones without a home button do not turn upside down).
// Orientations the device itself allows (phones without a home button do not turn upside down) and the game allows: the project's
// Mobile setting, narrowed while playing by a script's Device.LockOrientation / AllowOrientations.
bool Allowed(const dm::DeviceSpec& d, dm::Orientation o) {
    return dm::RotateAllowed(d, o, s_playingNow ? mo::AllowedOrientations() : s_projMobile.orientations);
}

void Turn(dm::Orientation to) {
    if (to == s_set.orientation) return;
    s_rot.Start(s_set.orientation, to, Now());
    s_set.orientation = to;
    s_pan = {};
    DevEmuSave();
    // As a phone's system: the screen turned, and its safe area changed with it (ApplyScreenReport writes the device table's insets
    // for the new orientation into UISafeInsets this frame).
    ++s_generation;
    RaisePlatformEvent(okay::platform::EventType::OrientationChanged, (int)to);
    RaisePlatformEvent(okay::platform::EventType::SafeAreaChanged);
    LogEvent(std::string("turned to ") + dm::OrientationName(to));
}
void TurnNext(bool clockwise) {
    const dm::DeviceSpec* d = Device();
    if (!d) return;
    dm::Orientation o = s_set.orientation;
    for (int i = 0; i < 4; ++i) {
        o = clockwise ? dm::TurnRight(o) : dm::TurnLeft(o);
        if (Allowed(*d, o)) break;
    }
    Turn(o);
}

void PickDevice(const std::string& id) {
    s_set.device = id;
    ++s_generation;
    if (const dm::DeviceSpec* d = Device(); d && !Allowed(*d, s_set.orientation)) s_set.orientation = dm::Orientation::Portrait;
    s_pan = {};
    s_life.Reset();
    DevEmuSave();
}

// ---- the app's life: what a button did goes to the game as events, and to the Console so it can be seen ----
void SendEvents(const std::vector<dm::AppEvent>& ev) {
    // Outside Play the screens change (a preview) but no script runs to get the events.
    const std::string to = s_playingNow ? "; scripts got " : "; while playing, scripts get ";
    for (const dm::AppEvent& e : ev) {
        switch (e.kind) {
            // Pause, resume and low memory go through the shared lifecycle as a phone's backend sends them (AppWillSuspend,
            // AppSuspended, AppWillResume, AppResumed, AppLowMemory): DeviceStatus, the script events and the suspend save.
            case dm::AppEvent::Kind::Pause:
                for (okay::platform::EventType t : dm::PlatformEventsFor(e)) RaisePlatformEvent(t);
                LogEvent("the app is paused (" + e.detail + ")" + to + "on_application_pause(true).");
                break;
            case dm::AppEvent::Kind::Resume:
                for (okay::platform::EventType t : dm::PlatformEventsFor(e)) RaisePlatformEvent(t);
                LogEvent("the app is back" + to + "on_application_pause(false).");
                break;
            case dm::AppEvent::Kind::LowMemory:
                for (okay::platform::EventType t : dm::PlatformEventsFor(e)) RaisePlatformEvent(t);
                LogEvent("low-memory warning" + to + "on_low_memory().");
                break;
            case dm::AppEvent::Kind::Button:
                okay::device::Post("on_device_button", e.detail);
                if (e.detail.rfind("volume", 0) == 0) s_volumeShownAt = Now();
                break;
        }
    }
}
void PressHome() { std::vector<dm::AppEvent> ev; s_life.Home(ev); SendEvents(ev); }
void PressLock() { std::vector<dm::AppEvent> ev; s_life.Lock(ev); SendEvents(ev); }
void PressVolume(int dir) { std::vector<dm::AppEvent> ev; s_life.Volume(dir, ev); SendEvents(ev); }
void StartCall() { std::vector<dm::AppEvent> ev; s_life.IncomingCall(ev); SendEvents(ev); }
void EndCall() { std::vector<dm::AppEvent> ev; s_life.EndCall(ev); SendEvents(ev); }
void LowMemory() { std::vector<dm::AppEvent> ev; s_life.LowMemory(ev); SendEvents(ev); }

void DrawKeyboard(ImDrawList* dl, const dm::Placement& p, bool dark, bool clicks) {
    const dm::Box& s = p.screen;
    const ImVec2 a0(s.x + s_kb.area.x, s.y + s_kb.area.y), a1(s.x + s_kb.area.Right(), s.y + s_kb.area.Bottom());
    dl->AddRectFilled(a0, a1, dark ? Col(38, 38, 42, 248) : Col(208, 211, 218, 248));
    const ImVec2 m = ImGui::GetMousePos();
    const dm::Pt mg = dm::ViewToGame(p, dm::Pt{m.x, m.y});
    const dm::KeyCap* hot = dm::KeyAt(s_kb, mg);
    for (const dm::KeyCap& k : s_kb.keys) {
        const bool special = k.kind != dm::KeyKind::Char && k.kind != dm::KeyKind::Space;
        ImU32 bg = dark ? (special ? Col(70, 70, 76) : Col(100, 100, 106)) : (special ? Col(172, 177, 188) : Col(255, 255, 255));
        if (k.kind == dm::KeyKind::Shift && s_kbShift) bg = dark ? Col(230, 230, 236) : Col(255, 255, 255);
        if (&k == hot && ImGui::IsMouseDown(ImGuiMouseButton_Left)) bg = dark ? Col(140, 140, 150) : Col(225, 228, 236);
        const ImVec2 k0(s.x + k.box.x, s.y + k.box.y), k1(s.x + k.box.Right(), s.y + k.box.Bottom());
        dl->AddRectFilled(ImVec2(k0.x, k0.y + 1.0f), ImVec2(k1.x, k1.y + 1.0f), Col(0, 0, 0, 60), k.box.h * 0.14f);
        dl->AddRectFilled(k0, k1, bg, k.box.h * 0.14f);
        const ImU32 fg = (k.kind == dm::KeyKind::Shift && s_kbShift && dark) ? Col(20, 20, 24) : (dark ? Col(240, 240, 244) : Col(16, 16, 20));
        const float ts = std::max(7.0f, k.box.h * (k.kind == dm::KeyKind::Char ? 0.46f : 0.30f));
        df::CentredText(dl, ts, ImVec2((k0.x + k1.x) * 0.5f, (k0.y + k1.y) * 0.5f), fg, k.label.c_str());
    }
    if (!clicks || !hot || !ImGui::IsMouseClicked(ImGuiMouseButton_Left)) return;
    switch (hot->kind) {
        case dm::KeyKind::Char:
        case dm::KeyKind::Space:
            s_typed += hot->ch;
            if (s_kbShift && hot->kind == dm::KeyKind::Char) s_kbShift = false;   // one capital, like a phone
            break;
        case dm::KeyKind::Shift: s_kbShift = !s_kbShift; break;
        case dm::KeyKind::Backspace: ++s_backspaces; break;
        case dm::KeyKind::Enter: s_enter = true; break;
        case dm::KeyKind::Symbols: s_kbSymbols = !s_kbSymbols; break;
        case dm::KeyKind::Hide: s_kbHidden = true; s_kbPinned = false; break;
    }
}

void DrawTouchPoints(ImDrawList* dl, const dm::Placement& p, bool hovered) {
    const float r = std::max(10.0f, std::min(p.screen.w, p.screen.h) * 0.035f);
    auto dot = [&](dm::Pt g, bool ghost) {
        const dm::Pt v = dm::GameToView(p, g);
        const ImVec2 c(v.x, v.y);
        dl->AddCircleFilled(c, r, ghost ? Col(255, 255, 255, 30) : Col(255, 255, 255, 70), 28);
        dl->AddCircle(c, r, ghost ? Col(255, 255, 255, 110) : Col(255, 255, 255, 220), 28, ghost ? 1.2f : 2.0f);
    };
    for (int i = 0; i < s_touch.Fingers(); ++i) dot(s_touch.Finger(i), false);
    if (s_touch.Fingers() == 2) {   // the line between two fingers (pinch, rotate)
        const dm::Pt a = dm::GameToView(p, s_touch.Finger(0)), b = dm::GameToView(p, s_touch.Finger(1));
        dl->AddLine(ImVec2(a.x, a.y), ImVec2(b.x, b.y), Col(255, 255, 255, 120), 1.5f);
    }
    // While the second-finger key is held over the screen: where the two fingers would land.
    if (s_touch.Fingers() == 0 && hovered && ImGui::GetIO().KeyAlt) {
        const ImVec2 m = ImGui::GetMousePos();
        const dm::Pt g = dm::ViewToGame(p, dm::Pt{m.x, m.y});
        dot(g, true);
        dot(dm::TouchEmulator::Mirror(g, dm::Pt{p.screen.w * 0.5f, p.screen.h * 0.5f}), true);
    }
}

void ApplyNetwork() {
    okay::net::SimSettings& sim = okay::net::Simulator();
    const dm::NetValues v = dm::NetworkValues(s_set.network);
    const bool want = DevEmuActive() && v.enabled;
    if (want && !s_netOn) { s_netSaved = sim; s_netOn = true; }
    if (want) { sim.enabled = true; sim.latencyMs = v.latencyMs; sim.jitterMs = v.jitterMs; sim.loss = v.loss; }
    else if (s_netOn) { sim = s_netSaved; s_netOn = false; }
}

std::string SettingsPath() {
    if (s_projectDir.empty()) return {};
    return okayproj::layout::SettingsFile(std::filesystem::path(s_projectDir), dm::kSettingsFile, dm::kLegacySettingsFile).string();
}

std::string LogPath(const std::string& name) {
    // Never in Assets (pictures are not project content): the project's Logs/, or the user's log folder.
    const std::filesystem::path p = okayproj::layout::LogFile(s_projectDir, okay::Paths::LogDir(), name);
    std::error_code ec;
    std::filesystem::create_directories(p.parent_path(), ec);
    return p.string();
}

void RequestShot() {
    const dm::DeviceSpec* d = Device();
    if (!d) return;
    const std::tm lt = LocalNow();
    s_shotPath = LogPath("Screenshots/" + dm::ScreenshotName(d->name, s_set.orientation, lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min, lt.tm_sec));
    s_shotArm = 2;
}

void StopRecording() {
    if (!s_rec.IsOpen()) return;
    const int frames = s_rec.Frames();
    if (s_rec.Close()) ConsoleLog("Saved the screen recording " + s_recPath + " (" + std::to_string(frames) + " frames, " + std::to_string(kRecordFps) + " a second).");
    else ConsoleLog("Couldn't finish the screen recording " + s_recPath, 1);
}
void StartRecording() {
    const dm::DeviceSpec* d = Device();
    if (!d || !s_placed) return;
    const std::tm lt = LocalNow();
    s_recPath = LogPath("Recordings/" + dm::RecordingName(d->name, lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min, lt.tm_sec));
    const ImVec2 fb = ImGui::GetIO().DisplayFramebufferScale;
    int w = 0, h = 0;
    dm::RecordSize((int)std::lround(s_place.screen.w * fb.x), (int)std::lround(s_place.screen.h * fb.y), 1280, w, h);
    if (!s_rec.Open(s_recPath, w, h, kRecordFps)) { ConsoleLog("Couldn't start a screen recording at " + s_recPath, 1); return; }
    s_recStart = s_recNext = Now();
    ConsoleLog("Recording the device screen to " + s_recPath + " (press Record again to stop; it stops by itself after 5 minutes).");
}

const char* kNoDevice = "Off (no device)";

void DeviceMenu() {
    if (ImGui::Selectable(kNoDevice, s_set.device.empty())) { s_set.device.clear(); DevEmuSave(); }
    // Grouped by maker, newest first, with a search box (PickerOrder in the model).
    static char s_search[64] = "";
    ImGui::SetNextItemWidth(oked::UiPx(220));
    ImGui::InputTextWithHint("##devsearch", "Search devices (name, maker, year)", s_search, (int)sizeof s_search, 0, nullptr);
    std::string maker = "\x01";
    for (const dm::DeviceSpec* d : dm::PickerOrder(s_search)) {
        if (d->maker != maker) {
            maker = d->maker;
            ImGui::Separator();
            ImGui::TextDisabled("%s", maker == "Generic" ? "Stand-ins (typical devices)" : maker.c_str());
        }
        const std::string lbl = ShortLabel(*d) + "##" + d->id;
        if (ImGui::Selectable(lbl.c_str(), s_set.device == d->id)) PickDevice(d->id);
        if (ImGui::IsItemHovered()) {
            char b[256];
            std::snprintf(b, sizeof b, "%s, %.1f\" %d x %d, %.0f ppi, %d Hz, %.0f GB, %s at launch, %04d-%02d%s%s", d->name.c_str(), d->inches, d->width,
                          d->height, d->ppi, d->refreshHz, d->ramMB / 1024.0, d->osAtLaunch.c_str(), d->year, d->month,
                          d->estimated ? "\nEstimated (not published): " : "", dm::EstimatedText(d->estimated).c_str());
            ImGui::SetTooltip("%s", b);
        }
    }
    ImGui::Separator();
    ImGui::TextDisabled("Your devices (saved in the project)");
    if (ImGui::Selectable((ShortLabel(s_set.custom) + "##custom").c_str(), s_set.device == "custom")) PickDevice("custom");
    for (const dm::DeviceSpec& c : s_set.moreCustom)
        if (ImGui::Selectable((ShortLabel(c) + "##" + c.id).c_str(), s_set.device == c.id)) PickDevice(c.id);
}

bool DeviceCombo(const char* id, std::string& pick) {
    bool changed = false;
    const dm::DeviceSpec* cur = dm::FindDevice(pick, s_set);
    ImGui::SetNextItemWidth(oked::UiPx(220));
    if (BeginDropdown(id, cur ? cur->name.c_str() : "(none)")) {
        if (ImGui::Selectable("(none)", pick.empty())) { pick.clear(); changed = true; }
        for (const dm::DeviceSpec* d : dm::PickerOrder(""))   // grouped by maker, newest first
            if (ImGui::Selectable((ShortLabel(*d) + "##x" + d->id).c_str(), pick == d->id)) { pick = d->id; changed = true; }
        if (ImGui::Selectable((s_set.custom.name + "##xcustom").c_str(), pick == "custom")) { pick = "custom"; changed = true; }
        for (const dm::DeviceSpec& c : s_set.moreCustom)
            if (ImGui::Selectable((c.name + "##x" + c.id).c_str(), pick == c.id)) { pick = c.id; changed = true; }
        ImGui::EndCombo();
    }
    return changed;
}

// A small square: drag in it to tilt the device (left / right = roll, up / down = pitch). Double-click levels it.
bool TiltPad() {
    const float sz = 110.0f;
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##tiltpad", ImVec2(sz, sz));
    bool changed = false;
    if (ImGui::IsItemActive()) {
        const ImVec2 m = ImGui::GetMousePos();
        const float u = std::clamp((m.x - p0.x) / sz * 2.0f - 1.0f, -1.0f, 1.0f), v = std::clamp((m.y - p0.y) / sz * 2.0f - 1.0f, -1.0f, 1.0f);
        s_set.tiltRoll = u * 90.0f; s_set.tiltPitch = v * 90.0f;
        changed = true;
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { s_set.tiltRoll = s_set.tiltPitch = 0.0f; changed = true; }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Drag to tilt the device (left / right rolls it, up / down tips it back).\nDouble-click to hold it upright again.");
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p1(p0.x + sz, p0.y + sz), c((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
    dl->AddRectFilled(p0, p1, Col(30, 32, 38), 6.0f);
    dl->AddRect(p0, p1, Col(90, 94, 106), 6.0f);
    dl->AddLine(ImVec2(c.x, p0.y + 4), ImVec2(c.x, p1.y - 4), Col(70, 74, 84));
    dl->AddLine(ImVec2(p0.x + 4, c.y), ImVec2(p1.x - 4, c.y), Col(70, 74, 84));
    const float rr = std::clamp(s_set.tiltRoll, -90.0f, 90.0f) / 90.0f, pp = std::clamp(s_set.tiltPitch, -90.0f, 90.0f) / 90.0f;
    dl->AddCircleFilled(ImVec2(c.x + rr * sz * 0.5f, c.y + pp * sz * 0.5f), 6.0f, Col(90, 170, 255));
    return changed;
}

bool CustomEditor(dm::DeviceSpec& c) {
    bool ch = false;
    // UI round 18 (audit item 70): the Inspector's look (labels in a column on the left, every box starting at the same place; before,
    // each label came after its box). The same in the Simulator's side panel and in the Game view's "..." menu: the menu is as wide as
    // its widest line (about 330 px at 100%), room for the column (100 px at its narrowest) and a box. Long labels are cut with "..."
    // and shown whole in their tooltip.
    oked::PushInspectorForm();
    char name[96];
    std::snprintf(name, sizeof name, "%s", c.name.c_str());
    if (ImGui::InputText("Name##cd", name, sizeof name)) { c.name = name; ch = true; }
    int plat = (int)c.platform, form = (int)c.form, cut = (int)c.cutout, nav = (int)c.nav, tier = (int)c.tier;
    ch |= ImGui::Combo("Platform##cd", &plat, "iOS\0Android\0");
    ch |= ImGui::Combo("Kind##cd", &form, "Phone\0Foldable\0Tablet\0");
    ch |= ImGui::DragInt("Width px##cd", &c.width, 4.0f, 64, 8192);
    ch |= ImGui::DragInt("Height px##cd", &c.height, 4.0f, 64, 8192);
    ch |= ImGui::DragFloat("Pixels per inch##cd", &c.ppi, 1.0f, 50.0f, 1000.0f, "%.0f");
    ch |= ImGui::DragFloat("Pixels per point / dp##cd", &c.scale, 0.01f, 0.5f, 5.0f, "%.3f");
    ch |= ImGui::DragFloat("Corner radius##cd", &c.cornerPt, 0.5f, 0.0f, 200.0f, "%.0f pt");
    ch |= ImGui::Combo("Camera cut-out##cd", &cut, "None\0Notch\0Pill (island)\0Punch hole\0Home button\0");
    ch |= ImGui::DragFloat("Cut-out width##cd", &c.cutoutWPt, 0.5f, 0.0f, 400.0f, "%.0f pt");
    ch |= ImGui::DragFloat("Cut-out height##cd", &c.cutoutHPt, 0.5f, 0.0f, 100.0f, "%.0f pt");
    ch |= ImGui::DragFloat("Top inset (portrait)##cd", &c.topPt, 0.5f, 0.0f, 200.0f, "%.0f pt");
    ch |= ImGui::DragFloat("Bottom inset (portrait)##cd", &c.bottomPt, 0.5f, 0.0f, 200.0f, "%.0f pt");
    ch |= ImGui::DragFloat("Camera side (landscape)##cd", &c.landSidePt, 0.5f, 0.0f, 200.0f, "%.0f pt");
    ch |= ImGui::DragFloat("Bottom inset (landscape)##cd", &c.landBottomPt, 0.5f, 0.0f, 200.0f, "%.0f pt");
    ch |= ImGui::DragFloat("Status bar (landscape)##cd", &c.landTopPt, 0.5f, 0.0f, 200.0f, "%.0f pt");
    ch |= oked::FormCheckbox("Inset both sides in landscape##cd", &c.bothSides);   // (a sentence: its words after the box, whole; UI round 19)
    ch |= ImGui::Combo("Navigation##cd", &nav, "Gesture bar\0Three buttons\0Home button\0");
    ch |= oked::FormCheckbox("Turns upside down##cd", &c.upsideDown);
    ch |= ImGui::DragInt("Memory MB##cd", &c.ramMB, 64.0f, 256, 65536);
    ch |= ImGui::DragInt("Refresh rate Hz##cd", &c.refreshHz, 1.0f, 24, 240);
    ch |= ImGui::Combo("Speed class##cd", &tier, "High-end\0Mid-range\0Low-end\0");
    oked::PopInspectorForm();
    if (ch) {
        c.platform = (dm::Platform)plat; c.form = (dm::Form)form; c.cutout = (dm::Cutout)cut; c.nav = (dm::Nav)nav; c.tier = (dm::Tier)tier;
        dm::ClampCustomDevice(c);
    }
    return ch;
}

// ---- the panel's sections (the Simulator window's side panel and the Game view's "..." menu share them) ----
bool SectionTurn(const dm::DeviceSpec& d) {
    bool ch = false;
    for (int i = 0; i < 4; ++i) {
        const dm::Orientation o = (dm::Orientation)i;
        ImGui::BeginDisabled(!Allowed(d, o));
        if (ImGui::RadioButton(dm::OrientationName(o), s_set.orientation == o)) Turn(o);
        ImGui::EndDisabled();
        if (i % 2 == 0) ImGui::SameLine(oked::UiPx(170));
    }
    bool autoRot = !s_set.rotationLock;
    if (ImGui::Checkbox("Auto-rotate (follows the tilt)", &autoRot)) { s_set.rotationLock = !autoRot; ch = true; }
    return ch;
}

bool SectionDisplay() {
    bool ch = false;
    ch |= ImGui::Checkbox("Safe area tint", &s_set.safeArea);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Tint the parts the camera, the rounded corners, the status bar and the home bar\ncover: keep buttons and text out of them. UI Safe Area containers always keep clear.");
    ch |= ImGui::Checkbox("Status bar (time, signal, battery)", &s_set.statusBar);
    ch |= ImGui::Checkbox("Render at the device's resolution", &s_set.deviceResolution);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Draw the 3D picture at the phone's own pixels (sharp as on the device),\nthen scale it to the view. Off: at the size shown (faster).");
    // The Physical zoom's monitor density, with a card to check it against.
    const float fb = ImGui::GetIO().DisplayFramebufferScale.x > 0.25f ? ImGui::GetIO().DisplayFramebufferScale.x : 1.0f;
    float ppi = s_set.monitorPpi > 0.0f ? s_set.monitorPpi : 96.0f * fb;
    ImGui::SetNextItemWidth(oked::UiPx(160));
    if (ImGui::DragFloat("Monitor pixels per inch", &ppi, 0.25f, 40.0f, 1000.0f, "%.1f")) { s_set.monitorPpi = ppi; ch = true; }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("For the Physical size zoom. Hold a bank card against the screen and drag this\nuntil the outline below is exactly the card's width (85.6 mm).");
    const float cardW = dm::kCardWidthMm / 25.4f * ppi / fb, cardH = 53.98f / 25.4f * ppi / fb;
    const ImVec2 c0 = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(cardW, cardH));
    ImGui::GetWindowDrawList()->AddRect(c0, ImVec2(c0.x + cardW, c0.y + cardH), Col(120, 190, 255), 8.0f, 0, 1.5f);
    df::CentredText(ImGui::GetWindowDrawList(), ImGui::GetFontSize() * 0.85f, ImVec2(c0.x + cardW * 0.5f, c0.y + cardH * 0.5f), Col(150, 160, 180), "a bank card");
    if (s_set.monitorPpi > 0.0f && ImGui::SmallButton("Use the display's DPI again")) { s_set.monitorPpi = 0.0f; ch = true; }
    return ch;
}

bool SectionTouch(const dm::DeviceSpec& d) {
    bool ch = false;
    ch |= ImGui::Checkbox("The mouse is a finger", &s_set.touchInput);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("While playing, clicks and drags on the screen reach the game as touches (Input touches, PointerIsTouch):\nno hover, no wheel, no right button. Hold Alt for a second finger (pinch and rotate around the centre),\nAlt+Shift to move both fingers together (two-finger pan).");
    ImGui::BeginDisabled(!s_set.touchInput);
    ch |= ImGui::Checkbox("The finger also clicks as the mouse", &s_set.fingerIsMouse);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Phones turn the first finger into the left mouse button too, so mouse-only UI still works.\nOff: the game gets touches only (test that your game reads touches).");
    ch |= ImGui::Checkbox("Show touch points", &s_set.touchPoints);
    ImGui::EndDisabled();
    ch |= ImGui::Checkbox("On-screen keyboard for text fields", &s_set.keyboard);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("When a text field in the game has the keyboard, the phone's keyboard opens and covers\nthe bottom of the screen; the safe area shrinks above it (Screen.keyboardHeight).");
    if (ImGui::Button(s_kbPinned ? "Close the keyboard" : "Open the keyboard now")) { s_kbPinned = !s_kbPinned; s_kbHidden = false; }
    if (d.platform == dm::Platform::Android) {
        ImGui::SameLine();
        if (ImGui::Button("Back")) s_back = true;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Android's Back: the game gets Escape for one frame.");
    }
    return ch;
}

bool SectionMotion() {
    bool ch = false;
    if (TiltPad()) ch = true;
    ImGui::SameLine();
    if (ImGui::Button("Shake")) s_motion.Shake(Now());
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Shake the device for a moment: the accelerometer swings side to side (up to 2 g).");
    ImGui::SetNextItemWidth(oked::UiPx(200));
    ch |= ImGui::SliderFloat("Roll##tilt", &s_set.tiltRoll, -180.0f, 180.0f, "%.0f deg");
    ImGui::SetNextItemWidth(oked::UiPx(200));
    ch |= ImGui::SliderFloat("Tip back##tilt", &s_set.tiltPitch, -90.0f, 90.0f, "%.0f deg");
    for (int i = 0; i < dm::kTiltPresetCount; ++i) {
        if (i) SameLineIfFits(ButtonWidth(dm::TiltPresetName((dm::TiltPreset)i), true));   // wrap instead of running off the panel
        if (ImGui::SmallButton(dm::TiltPresetName((dm::TiltPreset)i))) { dm::TiltPresetAngles((dm::TiltPreset)i, s_set.tiltPitch, s_set.tiltRoll); ch = true; }
    }
    const dm::MotionFrame& m = s_motionNow;
    ImGui::TextDisabled("Input.acceleration %.2f, %.2f, %.2f g", m.accel.x, m.accel.y, m.accel.z);
    ImGui::TextDisabled("Input.gyroRate %.2f, %.2f, %.2f rad/s", m.gyro.x, m.gyro.y, m.gyro.z);
    return ch;
}

bool SectionLocation() {
    bool ch = false;
    ch |= ImGui::Checkbox("Location on", &s_set.locationOn);
    ImGui::BeginDisabled(!s_set.locationOn);
    float lat = (float)s_set.latitude, lon = (float)s_set.longitude;
    ImGui::SetNextItemWidth(oked::UiPx(130));
    if (ImGui::DragFloat("Latitude", &lat, 0.001f, -90.0f, 90.0f, "%.4f")) { s_set.latitude = lat; ch = true; }
    ImGui::SetNextItemWidth(oked::UiPx(130));
    if (ImGui::DragFloat("Longitude", &lon, 0.001f, -180.0f, 180.0f, "%.4f")) { s_set.longitude = lon; ch = true; }
    const auto& presets = dm::LocationPresets();
    for (std::size_t i = 0; i < presets.size(); ++i) {
        if (i % 3) ImGui::SameLine();
        if (ImGui::SmallButton(presets[i].name)) { s_set.latitude = presets[i].latitude; s_set.longitude = presets[i].longitude; ch = true; }
    }
    ImGui::EndDisabled();
    ImGui::TextDisabled("Scripts: Location.latitude,\nLocation.longitude, Location.enabled");
    return ch;
}

bool SectionSystem() {
    bool ch = false;
    ImGui::SetNextItemWidth(oked::UiPx(160));
    ch |= ImGui::SliderInt("Battery", &s_set.battery, 0, 100, "%d%%");
    ch |= ImGui::Checkbox("Charging", &s_set.charging);
    ch |= ImGui::Checkbox("Dark system theme", &s_set.darkTheme);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The phone's dark mode: the status bar, keyboard and navigation bar turn dark,\nand scripts read Screen.darkMode (screen_dark_mode()).");
    // The system language: the project's localization languages (Localization > String Table), or the editor's.
    const std::vector<std::string> langs = okay::Localization::Languages();
    const std::string cur = s_set.language.empty() ? std::string("(the editor's)") : s_set.language;
    {   // as wide as the longest choice
        std::vector<std::string> names{"(the editor's)"};
        for (const std::string& code : langs) names.push_back(code);
        std::vector<const char*> items;
        for (const std::string& n : names) items.push_back(n.c_str());
        ImGui::SetNextItemWidth(FitComboWidth("Language##devlang", items.data(), (int)items.size()));
    }
    if (BeginDropdown("Language##devlang", cur.c_str())) {
        if (ImGui::Selectable("(the editor's)", s_set.language.empty())) { s_set.language.clear(); ch = true; }
        for (const std::string& code : langs) {
            const std::string lbl = okay::Localization::LanguageName(code) + "  (" + code + ")";
            if (ImGui::Selectable(lbl.c_str(), s_set.language == code)) { s_set.language = code; ch = true; }
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip(langs.empty() ? "The project has no localization languages yet (Window > Localization).\nScripts read Device.systemLanguage."
                                                                : "The phone's language: the game's localized text switches to it, and scripts\nread Device.systemLanguage.");
    return ch;
}

bool SectionNetwork() {
    bool ch = false;
    int net = (int)s_set.network;
    if (FitCombo("Connection##devnet", &net, "Online (no change)\0Slow 3G\0Offline\0LTE\0WiFi\0")) { s_set.network = (dm::Network)net; ch = true; }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Through the network simulator (View > Panels > Net): its delay and lost packets for the game's\nmultiplayer traffic, and Device.networkReachability for scripts. Web requests are not slowed.");
    const dm::NetValues v = dm::NetworkValues(s_set.network);
    if (v.enabled && s_set.network != dm::Network::Offline) {
        const double t = dm::TransferSeconds(s_set.network, 1024.0 * 1024.0);
        ImGui::TextDisabled("%.0f ms delay, %.1f%% lost\n1 MB takes about %.1f s", v.latencyMs, v.loss * 100.0f, t);
    } else if (s_set.network == dm::Network::Offline) ImGui::TextDisabled("Every packet is dropped;\nreachability \"none\"");
    return ch;
}

void SectionInterruptions(bool playing) {
    const dm::AppState st = s_life.State();
    ImGui::Text("App: %s", dm::AppStateName(st));
    if (ImGui::Button(st == dm::AppState::Background ? "Return to the app" : "Home (to the background)")) PressHome();
    ImGui::SameLine();
    if (ImGui::Button(st == dm::AppState::Locked ? "Wake" : "Lock")) PressLock();
    if (ImGui::Button(st == dm::AppState::InCall ? "End the call" : "Incoming call")) { if (st == dm::AppState::InCall) EndCall(); else StartCall(); }
    ImGui::SameLine();
    if (ImGui::Button("Low-memory warning")) LowMemory();
    ImGui::TextWrapped("%s", playing ? "Scripts get on_application_pause(paused), on_low_memory() and on_device_button(name); the game pauses while away."
                                     : "Press Play: the events go to the game's scripts while it plays.");
}

// Each permission as the simulated phone has it, with Reset (never asked), Grant and Deny.
void SectionPermissions() {
    SimServices& sim = Sim();
    for (int i = 0; i < (int)mo::Permission::Count; ++i) {
        const mo::Permission p = (mo::Permission)i;
        ImGui::PushID(i);
        const mo::PermissionStatus st = sim.asked[i] ? sim.status[i] : mo::PermissionStatus::NotDetermined;
        ImGui::Text("%-13s %s", mo::PermissionName(p), mo::PermissionStatusName(st));
        ImGui::SameLine(oked::UiPx(200));
        if (ImGui::SmallButton("Reset")) { sim.asked[i] = false; sim.status[i] = mo::PermissionStatus::NotDetermined; LogEvent(std::string(mo::PermissionName(p)) + " reset (never asked)"); }
        ImGui::SameLine();
        if (ImGui::SmallButton("Grant")) { sim.asked[i] = true; sim.status[i] = mo::PermissionStatus::Granted; mo::PostPermissionResult(p, sim.status[i]); LogEvent(std::string(mo::PermissionName(p)) + " granted in the settings"); }
        ImGui::SameLine();
        if (ImGui::SmallButton("Deny")) { sim.asked[i] = true; sim.status[i] = mo::PermissionStatus::DeniedAlways; mo::PostPermissionResult(p, sim.status[i]); LogEvent(std::string(mo::PermissionName(p)) + " denied in the settings"); }
        ImGui::PopID();
    }
    if (s_promptPerm >= 0) ImGui::TextWrapped("A permission dialog is on the screen: answer it there.");
}

// The phone's heat and Low Power Mode, and what the battery rule and the tier make of them.
void SectionPower(bool playing) {
    int th = (int)s_thermal;
    if (FitCombo("Heat##devheat", &th, "Nominal\0Fair\0Serious (hot)\0Critical\0")) { s_thermal = (okay::hw::ThermalState)th; LogEvent(std::string("heat: ") + dm::ThermalLabel(s_thermal)); }
    if (ImGui::Checkbox("Low Power Mode / Battery Saver", &s_lowPower)) LogEvent(s_lowPower ? "low power mode on" : "low power mode off");
    const okay::hw::ProfilePick tier = okay::hw::PickProfile(okay::hw::Current());
    ImGui::TextWrapped("Tier: %s (%s)", okay::hw::ProfileName(tier.profile), tier.reason.c_str());
    ImGui::TextWrapped("Battery rule: %s, quality %s (%s)%s", s_power.fpsCap == 0 ? "uncapped" : s_power.fpsCap == 1 ? "1 fps (idle)" : (std::to_string(s_power.fpsCap) + " fps").c_str(),
                       okay::DisplaySettings::QualityName(s_power.quality), s_power.reason.c_str(), playing ? "" : "\n(applies while playing)");
}

void SectionEventLog() {
    if (ImGui::SmallButton("Clear##devlog")) s_log.clear();
    if (s_log.empty()) { ImGui::TextDisabled("Nothing yet: vibration, permissions, turns, the app's pause, sharing ... show here."); return; }
    for (auto it = s_log.rbegin(); it != s_log.rend(); ++it) ImGui::TextWrapped("%s", it->c_str());
}

bool SectionPerformance(const dm::DeviceSpec& d) {
    bool ch = false;
    ImGui::TextDisabled("%s, %d Hz screen, %.1f GB memory", dm::TierName(d.tier), d.refreshHz, d.ramMB / 1024.0f);
    static const int kCaps[] = {0, 120, 60, 30, 20, 15};
    static const char* kCapNames[] = {"Full speed", "120 fps", "60 fps", "30 fps (older phone)", "20 fps (slow phone)", "15 fps"};
    int sel = 0;
    for (int i = 0; i < 6; ++i) if (kCaps[i] == s_set.fpsCap) sel = i;
    if (FitCombo("Frame rate while playing", &sel, kCapNames, 6)) { s_set.fpsCap = kCaps[sel]; ch = true; }
    ImGui::BeginDisabled(s_set.fpsCap > 0);
    ch |= ImGui::Checkbox("Cap at the screen's refresh rate", &s_set.matchRefresh);
    ImGui::EndDisabled();
    ch |= ImGui::Checkbox("Slow it down like this device", &s_set.throttle);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Pads every frame while playing (x%.1f for a %s device). A rough stand-in for a slower\nphone, not its real speed: your PC's CPU and GPU are not the phone's.", dm::ThrottleFactor(d.tier), dm::TierName(d.tier));
    const int budget = dm::MemoryBudgetMB(d);
    if (s_memNowMB > 0.0) {
        ImGui::TextDisabled("Memory: about %d MB for one app\n(half of this device's memory)", budget);
        if (s_memPlayStartMB >= 0.0) {
            const double grew = std::max(0.0, s_memNowMB - s_memPlayStartMB);
            ImGui::ProgressBar(std::min(1.0f, (float)(grew / budget)), ImVec2(200, 0));
            ImGui::TextDisabled("The game added %.0f MB since Play\n(the editor's own %.0f MB not counted)", grew, s_memPlayStartMB);
        } else ImGui::TextDisabled("Editor now %.0f MB;\npress Play to measure the game", s_memNowMB);
    }
    return ch;
}

bool SectionMoreDevices() {
    bool ch = false;
    for (int i = 0; i < dm::kMaxExtraDevices; ++i) {
        std::string pick = i < (int)s_set.extra.size() ? s_set.extra[(std::size_t)i] : std::string();
        char id[24];
        std::snprintf(id, sizeof id, "##extra%d", i);
        if (DeviceCombo(id, pick)) {
            s_set.extra.resize(std::max<std::size_t>(s_set.extra.size(), (std::size_t)i + 1));
            s_set.extra[(std::size_t)i] = pick;
            std::vector<std::string> kept;
            for (const std::string& e : s_set.extra) if (!e.empty()) kept.push_back(e);
            s_set.extra = kept;
            ch = true;
        }
        if (i >= (int)s_set.extra.size()) break;   // one empty row at a time
    }
    ImGui::TextDisabled("Shown side by side in the Game view.");
    return ch;
}

bool SectionCustomDevices() {
    bool ch = false;
    std::vector<dm::DeviceSpec*> all{&s_set.custom};
    for (dm::DeviceSpec& c : s_set.moreCustom) all.push_back(&c);
    s_editCustom = std::clamp(s_editCustom, 0, (int)all.size() - 1);
    ImGui::SetNextItemWidth(oked::UiPx(200));
    if (BeginDropdown("##editcustom", all[(std::size_t)s_editCustom]->name.c_str())) {
        for (int i = 0; i < (int)all.size(); ++i)
            if (ImGui::Selectable((all[(std::size_t)i]->name + "##ec" + all[(std::size_t)i]->id).c_str(), i == s_editCustom)) s_editCustom = i;
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if ((int)all.size() < dm::kMaxCustomDevices && ImGui::Button("Add")) {
        // the next free id, starting from the picked device (or a default phone)
        std::string id;
        for (int n = 1; n < dm::kMaxCustomDevices && id.empty(); ++n) {
            bool used = false;
            for (const dm::DeviceSpec& c : s_set.moreCustom) used |= c.id == dm::CustomDeviceId(n);
            if (!used) id = dm::CustomDeviceId(n);
        }
        dm::DeviceSpec c = Device() ? *Device() : dm::DefaultCustomDevice();
        c.id = id; c.name = (Device() ? Device()->name : std::string("Custom device")) + " (mine)";
        dm::ClampCustomDevice(c);
        s_set.moreCustom.push_back(c);
        s_editCustom = (int)s_set.moreCustom.size();
        return true;
    }
    if (s_editCustom > 0) {
        ImGui::SameLine();
        if (ImGui::Button("Remove")) {
            const std::string id = s_set.moreCustom[(std::size_t)s_editCustom - 1].id;
            s_set.moreCustom.erase(s_set.moreCustom.begin() + (s_editCustom - 1));
            if (s_set.device == id) s_set.device = "custom";
            s_editCustom = 0;
            return true;
        }
    }
    dm::DeviceSpec& c = *all[(std::size_t)s_editCustom];
    ch |= CustomEditor(c);
    if (ImGui::Button("Use this device")) { PickDevice(c.id); }
    if (const dm::DeviceSpec* d = Device(); d && d != &c) {
        ImGui::SameLine();
        if (ImGui::Button("Copy the current device into it")) {
            const std::string id = c.id;
            c = *d; c.id = id; c.name = d->name + " (mine)";
            dm::ClampCustomDevice(c);
            ch = true;
        }
    }
    return ch;
}

void SectionCapture() {
    if (ImGui::Button("Save a screenshot")) RequestShot();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The device's screen as a PNG in the project's Logs/Screenshots folder (never in Assets).");
    ImGui::SameLine();
    if (ImGui::Button(s_rec.IsOpen() ? "Stop recording" : "Record the screen")) { if (s_rec.IsOpen()) StopRecording(); else StartRecording(); }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("An AVI video (%d frames a second, uncompressed, so large) in the project's Logs/Recordings folder.", kRecordFps);
}

void OptionsMenu(bool playing) {
    const dm::DeviceSpec* d = Device();
    if (!d) return;
    bool ch = false;
    ImGui::TextDisabled("%s  -  %s %s, %d x %d, %.0f ppi", d->name.c_str(), dm::PlatformName(d->platform), dm::FormName(d->form), d->width, d->height, d->ppi);
    if (ImGui::Button("Open the Simulator window")) { DevEmuOpenSimulator(); ImGui::CloseCurrentPopup(); }
    if (s_devYours) {   // OKAY_UI_SIM "yours=1" (screenshots): this section first and open, so it is in the picture
        ImGui::SetNextItemOpen(true);
        if (ImGui::CollapsingHeader("Your devices")) ch |= SectionCustomDevices();
    }
    ImGui::SeparatorText("Turn");
    ch |= SectionTurn(*d);
    ImGui::SeparatorText("Screen");
    ch |= SectionDisplay();
    ImGui::SeparatorText("Touch and keyboard");
    ch |= SectionTouch(*d);
    ImGui::SeparatorText("Motion sensors");
    ch |= SectionMotion();
    ImGui::SeparatorText("System");
    ch |= SectionSystem();
    ImGui::SeparatorText("Network");
    ch |= SectionNetwork();
    ImGui::SeparatorText("Performance");
    ch |= SectionPerformance(*d);
    ImGui::SeparatorText("More devices beside it");
    ch |= SectionMoreDevices();
    ImGui::SeparatorText("Capture");
    SectionCapture();
    if (!s_devYours && ImGui::CollapsingHeader("Your devices")) ch |= SectionCustomDevices();
    (void)playing;
    if (ch) DevEmuSave();
}

// A square toolbar button with our own drawn glyph.
enum class Glyph { TurnLeft, TurnRight, Home, Lock, VolDown, VolUp, Camera, Record, Panel };
bool GlyphButton(const char* id, Glyph g, const char* tip, bool active = false) {
    const float sz = ImGui::GetFrameHeight();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(sz, sz));
    const bool hov = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p1(p0.x + sz, p0.y + sz), c((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
    dl->AddRectFilled(p0, p1, active ? Col(70, 110, 170) : hov ? Col(62, 66, 76) : Col(46, 49, 56), 4.0f);
    const ImU32 fg = Col(225, 228, 236);
    const float r = sz * 0.28f, t = 1.6f;
    switch (g) {
        case Glyph::TurnLeft:
        case Glyph::TurnRight: {
            const bool left = g == Glyph::TurnLeft;
            dl->PathClear();
            dl->PathArcTo(c, r, left ? -0.3f : 3.44f, left ? 3.9f : -0.76f, 14);
            dl->PathStroke(fg, false, t);
            const float a = left ? -0.3f : 3.44f;
            const ImVec2 tip0(c.x + std::cos(a) * r, c.y + std::sin(a) * r);
            const float k = r * 0.55f;
            dl->AddTriangleFilled(ImVec2(tip0.x - k * 0.6f, tip0.y - k * 0.2f), ImVec2(tip0.x + k * 0.6f, tip0.y - k * 0.2f), ImVec2(tip0.x, tip0.y + k * 0.7f), fg);
        } break;
        case Glyph::Home: dl->AddCircle(c, r, fg, 20, t); break;
        case Glyph::Lock:
            dl->AddRectFilled(ImVec2(c.x - r * 0.8f, c.y - r * 0.1f), ImVec2(c.x + r * 0.8f, c.y + r * 0.9f), fg, 2.0f);
            dl->PathClear();
            dl->PathArcTo(ImVec2(c.x, c.y - r * 0.1f), r * 0.5f, 3.14159f, 6.28318f, 10);
            dl->PathStroke(fg, false, t);
            break;
        case Glyph::VolDown:
        case Glyph::VolUp:
            dl->AddRectFilled(ImVec2(c.x - r, c.y - r * 0.35f), ImVec2(c.x - r * 0.5f, c.y + r * 0.35f), fg);
            dl->AddTriangleFilled(ImVec2(c.x - r * 0.5f, c.y - r * 0.35f), ImVec2(c.x, c.y - r * 0.9f), ImVec2(c.x, c.y + r * 0.9f), fg);
            dl->AddTriangleFilled(ImVec2(c.x - r * 0.5f, c.y - r * 0.35f), ImVec2(c.x, c.y + r * 0.9f), ImVec2(c.x - r * 0.5f, c.y + r * 0.35f), fg);
            dl->AddLine(ImVec2(c.x + r * 0.3f, c.y), ImVec2(c.x + r, c.y), fg, t);
            if (g == Glyph::VolUp) dl->AddLine(ImVec2(c.x + r * 0.65f, c.y - r * 0.35f), ImVec2(c.x + r * 0.65f, c.y + r * 0.35f), fg, t);
            break;
        case Glyph::Camera:
            dl->AddRect(ImVec2(c.x - r, c.y - r * 0.6f), ImVec2(c.x + r, c.y + r * 0.7f), fg, 2.0f, 0, t);
            dl->AddCircle(ImVec2(c.x, c.y + r * 0.05f), r * 0.4f, fg, 14, t);
            break;
        case Glyph::Record: dl->AddCircleFilled(c, r * 0.75f, active ? Col(255, 90, 80) : Col(220, 70, 60), 18); break;
        case Glyph::Panel:
            dl->AddRect(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), fg, 2.0f, 0, t);
            dl->AddRectFilled(ImVec2(c.x + r * 0.2f, c.y - r), ImVec2(c.x + r, c.y + r), fg, 2.0f);
            break;
    }
    if (hov && tip) ImGui::SetTooltip("%s", tip);
    return clicked;
}

void ZoomDropdown(float width) {
    char zl[32];
    if (s_set.zoom == dm::Zoom::Fit) std::snprintf(zl, sizeof zl, "Fit");
    else if (s_set.zoom == dm::Zoom::Actual) std::snprintf(zl, sizeof zl, "100%%");
    else if (s_set.zoom == dm::Zoom::Physical) std::snprintf(zl, sizeof zl, "Physical");
    else std::snprintf(zl, sizeof zl, "%.0f%%", s_set.zoomPercent);
    ImGui::SetNextItemWidth(width);
    if (BeginDropdown("##devzoom", zl)) {
        bool ch = false;
        if (ImGui::Selectable("Fit", s_set.zoom == dm::Zoom::Fit)) { s_set.zoom = dm::Zoom::Fit; ch = true; }
        if (ImGui::Selectable("100% (one device pixel per screen pixel)", s_set.zoom == dm::Zoom::Actual)) { s_set.zoom = dm::Zoom::Actual; ch = true; }
        if (ImGui::Selectable("Physical size (the real phone's size on this monitor)", s_set.zoom == dm::Zoom::Physical)) { s_set.zoom = dm::Zoom::Physical; ch = true; }
        static const float kZ[] = {25, 33, 50, 75, 150, 200};
        for (float z : kZ) {
            char l[16];
            std::snprintf(l, sizeof l, "%.0f%%", z);
            if (ImGui::Selectable(l, s_set.zoom == dm::Zoom::Percent && s_set.zoomPercent == z)) { s_set.zoom = dm::Zoom::Percent; s_set.zoomPercent = z; ch = true; }
        }
        if (ch) { s_pan = {}; DevEmuSave(); }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Zoom: Fit the view, 100%, or the phone's real size (set the monitor's pixels per inch in Screen).\nA zoomed screen larger than the view: drag the dark area around it to move it.");
}

float MonitorPpi() {
    if (s_set.monitorPpi > 0.0f) return s_set.monitorPpi;
    const float fb = ImGui::GetIO().DisplayFramebufferScale.x;
    return 96.0f * (fb > 0.25f ? fb : 1.0f);
}

}  // namespace

// ---- the device and its settings ----
bool DevEmuActive() { return Device() != nullptr; }

void DevEmuDevHook() {
    const char* spec = std::getenv("OKAY_UI_SIM");
    if (!spec) return;
    static int frame = 0;
    if (frame > 200) return;
    ++frame;
    auto value = [&](const char* key) {
        const std::string s = spec, k = std::string(key) + "=";
        std::size_t at = s.find(k);
        if (at == std::string::npos) return std::string();
        at += k.size();
        const std::size_t end = s.find(';', at);
        return s.substr(at, end == std::string::npos ? std::string::npos : end - at);
    };
    if (frame == 30) {
        LoadProjectMobile();   // the project's name and Mobile settings
        s_simShown = true;
        const std::string dev = value("device");
        PickDevice(dev.empty() ? std::string("iphone-17-pro") : dev);
        s_set.sidePanel = true;
        s_devYours = value("yours") == "1";
        s_devMenu = value("menu") == "1";
        if (s_devMenu) s_simShown = false;   // UI round 19: the menu is the Game view's, so the Game view keeps the device (not the Simulator)
    }
    if (frame == 60) {
        mo::Orientation o;
        if (mo::ParseOrientation(value("turn"), o)) { s_projMobile.orientations = mo::kOrientAll; Turn((dm::Orientation)(int)o); }
    }
    if (frame == 80) {
        mo::Permission p;
        if (mo::ParsePermission(value("prompt"), p)) {
            mo::SetRationaleText(p, value("usage"));
            Sim().RequestPermission(p);
        }
    }
}
int DevEmuGeneration() { return s_generation; }
const dm::DeviceSpec* DevEmuDevice() { return Device(); }
dm::Orientation DevEmuOrientation() { return s_set.orientation; }
void DevEmuScreenPixels(int& w, int& h) {
    w = h = 0;
    if (const dm::DeviceSpec* d = Device()) dm::ScreenPixels(*d, s_set.orientation, w, h);
}

bool DevEmuLoadLegacySetting(const std::string& key, int value) {
    if (key == "devsimwindow") { s_simShown = value != 0; return true; }
    if (!s_projectDir.empty()) {   // the project's own file decides; the old keys only say what they are
        dm::Settings ignore;
        return dm::ApplyLegacySetting(ignore, key, value);
    }
    return dm::ApplyLegacySetting(s_set, key, value);
}
std::string DevEmuLegacySettingLines() {
    std::string o;
    o += "gamedevice2 " + std::to_string(dm::LegacyDeviceIndex(s_set.device)) + "\n";
    o += "gamedeviceland " + std::to_string(dm::IsLandscape(s_set.orientation) ? 1 : 0) + "\n";
    o += "gamesafearea " + std::to_string(s_set.safeArea ? 1 : 0) + "\n";
    o += "devsimwindow " + std::to_string(s_simShown ? 1 : 0) + "\n";
    return o;
}
void DevEmuLoadProject(const std::string& projectDir) {
    s_projectDir = projectDir;
    const std::string path = SettingsPath();
    std::string text;
    if (!path.empty() && okayproj::ReadText(path, text)) {
        dm::Settings fresh;
        dm::ParseSettings(text, fresh);
        s_set = fresh;
    }
    LoadProjectMobile();   // the project's orientations, usage texts, battery and tier settings
    if (const dm::DeviceSpec* d = Device(); d && !Allowed(*d, s_set.orientation))
        s_set.orientation = (dm::Orientation)(int)mo::ChooseOrientation(dm::ToMobile(s_set.orientation), dm::ToMobile(s_set.orientation), s_projMobile.orientations);
}
void DevEmuSave() {
    SaveSettings();   // the old keys in okay_settings.txt, for an older editor
    const std::string path = SettingsPath();
    if (path.empty()) return;
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    std::string err;
    if (!okayproj::WriteTextAtomic(path, dm::WriteSettings(s_set), &err)) ConsoleLog("Couldn't save the device simulator settings: " + err, 1);
}

// ---- the Game view ----
bool DevEmuToolbar(bool playing, float deviceW) {
    const dm::DeviceSpec* d = Device();
    ImGui::SetNextItemWidth(deviceW > 0.0f && std::isfinite(deviceW) ? deviceW : oked::UiPx(170));
    if (BeginDropdown("##device", d ? d->name.c_str() : "Device: off")) { DeviceMenu(); ImGui::EndCombo(); }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Device simulator: play the game on a phone or tablet screen: its real resolution and pixel density,\n"
                          "rounded corners, camera cut-out, status bar, safe area and keyboard. The mouse is your finger.\n"
                          "View > Simulator opens it in its own window with sensors and the app's buttons.");
    d = Device();
    if (!d) return false;
    ImGui::SameLine();
    if (IconButton("##devrot", TbIcon::Rotate, "Turn the device a quarter (right-click: the other way)")) TurnNext(false);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) TurnNext(true);
    ImGui::SameLine();
    ZoomDropdown(oked::UiPx(78));   // UI round 19: grows with the UI scale ("Physical" was cut at 150%)
    if (d->platform == dm::Platform::Android) {
        ImGui::SameLine();
        if (ImGui::Button("Back##devback")) s_back = true;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Android's Back button: the game gets Escape for one frame.");
    }
    ImGui::SameLine();
    if (IconButton("##devmore", TbIcon::More, "Device options: turn, safe area, status bar, theme, touch, keyboard, tilt,\nlocation, network, performance, more devices, screenshot, recording, your devices"))
        ImGui::OpenPopup("##devoptions");
    if (s_devMenu) { s_devMenu = false; ImGui::OpenPopup("##devoptions"); }   // OKAY_UI_SIM "menu=1" (screenshots)
    if (ImGui::BeginPopup("##devoptions")) { OptionsMenu(playing); ImGui::EndPopup(); }
    return true;
}

bool DevEmuPlace(ImVec2 origin, ImVec2 avail, bool fitOnly, ImVec2& pos, ImVec2& size, float& resScale) {
    const dm::DeviceSpec* d = Device();
    if (!d) { s_placed = false; return false; }
    int w = 0, h = 0;
    dm::ScreenPixels(*d, s_set.orientation, w, h);
    const dm::Box view = ToBox(origin, avail);
    const float fb = ImGui::GetIO().DisplayFramebufferScale.x;
    dm::Zoom z = fitOnly ? dm::Zoom::Fit : s_set.zoom;
    float percent = s_set.zoomPercent;
    if (z == dm::Zoom::Physical) { z = dm::Zoom::Percent; percent = dm::PhysicalZoomPercent(d->ppi, MonitorPpi()); }
    // Drag the dark area around a zoomed screen to move it.
    if (!fitOnly && z != dm::Zoom::Fit && ImGui::IsWindowHovered() && ImGui::IsMouseDragging(ImGuiMouseButton_Left) && s_placed) {
        const ImVec2 m = ImGui::GetMousePos(), dlt = ImGui::GetIO().MouseDelta;
        const dm::Pt start{m.x - dlt.x, m.y - dlt.y};
        if (view.Contains(start) && !s_place.screen.Contains(start)) { s_pan.x += dlt.x; s_pan.y += dlt.y; }
    }
    const dm::Placement p = dm::PlaceScreen(view, w, h, z, percent, fb, s_pan, dm::FrameRoom(view));
    pos = ImVec2(p.screen.x, p.screen.y);
    size = ImVec2(p.screen.w, p.screen.h);
    resScale = p.scale;
    if (!fitOnly) {
        s_place = p; s_placed = true;
        s_draw = Drawing{d, s_set.orientation, p, 1};
        s_mainDraw = s_draw;
    }
    return true;
}

int DevEmuExtraCount() {
    if (!Device()) return 0;
    int n = 0;
    for (const std::string& e : s_set.extra) if (dm::FindDevice(e, s_set)) ++n;
    return std::min(n, dm::kMaxExtraDevices);
}

ImVec2 DevEmuCell(ImVec2 origin, ImVec2 avail, int cell, ImVec2& cellSize) {
    const std::vector<dm::Box> cells = dm::SplitView(ToBox(origin, avail), 1 + DevEmuExtraCount(), 8.0f);
    const dm::Box& b = cells[(std::size_t)std::clamp(cell, 0, (int)cells.size() - 1)];
    cellSize = ImVec2(b.w, b.h);
    return ImVec2(b.x, b.y);
}

bool DevEmuBeginExtra(int i, ImVec2 origin, ImVec2 avail, ImVec2& pos, ImVec2& size, float& resScale) {
    int seen = 0;
    const dm::DeviceSpec* d = nullptr;
    for (const std::string& e : s_set.extra)
        if (const dm::DeviceSpec* x = dm::FindDevice(e, s_set)) { if (seen == i) { d = x; break; } ++seen; }
    if (!d) return false;
    s_mainInsets = okay::UISafeInsets();
    s_mainCanvasW = okay::UICanvas::Width(); s_mainCanvasH = okay::UICanvas::Height();
    s_mainResScale = okay::UIResolutionScale();
    // The extra device takes the main one's turn when it can (a phone that does not turn upside down stays upright).
    dm::Orientation o = Allowed(*d, s_set.orientation) ? s_set.orientation : dm::Orientation::Portrait;
    int w = 0, h = 0;
    dm::ScreenPixels(*d, o, w, h);
    const dm::Box view = ToBox(origin, avail);
    const dm::Placement p = dm::PlaceScreen(view, w, h, dm::Zoom::Fit, 100, 1.0f, {}, dm::FrameRoom(view));
    s_draw = Drawing{d, o, p, 4 + std::clamp(i, 0, 2)};
    pos = ImVec2(p.screen.x, p.screen.y); size = ImVec2(p.screen.w, p.screen.h); resScale = p.scale;
    const dm::ScreenReport r = dm::MakeScreenReport(*d, o, p, 0.0f, s_set.darkTheme);
    okay::UICanvas::Set(r.width, r.height);
    okay::UISafeInsets() = okay::UISafeInsetFractions{r.safe.left, r.safe.top, r.safe.right, r.safe.bottom};
    okay::UIResolutionScale() = p.scale;
    return true;
}

void DevEmuEndExtra(ImDrawList* dl) {
    if (s_draw.dev && dl) {   // its name under the screen
        const dm::Box& s = s_draw.place.screen;
        float bl, bt, br, bb;   // below the body (a home-button phone has a tall chin)
        df::Bezels(*s_draw.dev, s_draw.o, std::min(s.w, s.h), bl, bt, br, bb, dm::CornerPx(*s_draw.dev) * s_draw.place.scale);
        df::CentredText(dl, ImGui::GetFontSize() * 0.9f, ImVec2(s.x + s.w * 0.5f, s.Bottom() + bb + ImGui::GetFontSize() * 0.9f), Col(170, 176, 190), s_draw.dev->name.c_str());
    }
    okay::UISafeInsets() = s_mainInsets;
    okay::UICanvas::Set(s_mainCanvasW, s_mainCanvasH);
    okay::UIResolutionScale() = s_mainResScale;
    s_draw = s_mainDraw;
}

void DevEmuDrawBody(ImDrawList* dl, ImVec2 sp, ImVec2 se) {
    const dm::DeviceSpec* d = s_draw.dev;
    if (!d) return;
    dm::Placement p = s_draw.place;
    p.screen = dm::Box{sp.x, sp.y, se.x - sp.x, se.y - sp.y};
    if (s_draw.slot == 1) p.screen.x += dm::VibrationShake(s_vibStart, s_vibLen, s_vibStrength, Now());   // a vibration shakes the phone
    df::DrawBody(dl, *d, s_draw.o, p);
}

void DevEmuDrawOverlay(ImDrawList* dl, ImVec2 sp, ImVec2 se, bool playing, bool hovered) {
    const dm::DeviceSpec* d = s_draw.dev;
    if (!d) return;
    const dm::Orientation o = s_draw.o;
    dm::Placement p = s_draw.place;
    p.screen = dm::Box{sp.x, sp.y, se.x - sp.x, se.y - sp.y};
    const bool mainDevice = s_draw.slot == 1;
    const df::Look look = MakeLook();
    // The keyboard: open while a game text field has the keyboard (or opened from the menu), until Hide.
    if (mainDevice) {
        const bool want = s_kbPinned || (s_set.keyboard && playing && okay::Input::TextFocused());
        if (!okay::Input::TextFocused() && !s_kbPinned) s_kbHidden = false;
        s_kbShown = want && !s_kbHidden && s_life.State() == dm::AppState::Running;
        if (s_kbShown)
            s_kb = dm::LayoutKeyboard(p.screen.w, p.screen.h, d->form == dm::Form::Tablet, dm::HomeBarPx(*d, o) * p.scale, s_kbShift, s_kbSymbols);
        else s_kb = dm::KeyboardLayout{};
    }
    // The safe-area tint first, the keyboard over it, then the bars, corners and camera on top (DrawOverlay without its tint).
    df::Look rest = look;
    rest.safeArea = false;
    if (look.safeArea) df::DrawSafeAreaTint(dl, *d, o, p);
    if (mainDevice && s_kbShown) DrawKeyboard(dl, p, look.dark, playing || s_kbPinned);
    df::DrawOverlay(dl, *d, o, p, rest);
    // Android's Back button in the three-button bar is the game's Escape.
    if (mainDevice && d->nav == dm::Nav::ThreeButton && dm::HomeBarPx(*d, o) > 0.0f && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const ImVec2 m = ImGui::GetMousePos();
        const float h = dm::HomeBarPx(*d, o) * p.scale;
        if (m.y >= p.screen.Bottom() - h && m.y <= p.screen.Bottom() && std::fabs(m.x - (p.screen.x + p.screen.w * 0.25f)) < p.screen.w * 0.12f) s_back = true;
    }
    if (mainDevice && s_set.touchPoints && s_set.touchInput && playing) DrawTouchPoints(dl, p, hovered);
}

void DevEmuDrawAppLayer(ImDrawList* dl, bool hovered) {
    const dm::DeviceSpec* d = s_draw.dev;
    if (!d || s_draw.slot != 1 || !dl) return;
    const dm::Placement& p = s_draw.place;
    const df::Look look = MakeLook();
    const dm::AppState st = s_life.State();
    if (st != dm::AppState::Running) {
        df::DrawAppScreen(dl, *d, p, st, look);
        if (look.statusBar && st != dm::AppState::Locked) df::DrawStatusBar(dl, *d, s_draw.o, p, look);
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            const ImVec2 m = ImGui::GetMousePos();
            if (st == dm::AppState::InCall) {
                ImVec2 dec, acc; float r = 0.0f;
                df::CallButtons(p, dec, acc, r);
                const float dd = std::hypot(m.x - dec.x, m.y - dec.y), da = std::hypot(m.x - acc.x, m.y - acc.y);
                if (dd <= r || da <= r) EndCall();
            } else if (st == dm::AppState::Background) {
                // the game's tile (the first one) opens the app again
                const float cell = p.screen.w / (p.screen.w > p.screen.h ? 6.0f : 4.0f);
                if (m.x < p.screen.x + cell && m.y < p.screen.y + p.screen.h * 0.3f) PressHome();
            }
        }
    }
    if (s_promptPerm >= 0 && st == dm::AppState::Running) {   // the system's permission dialog over the game
        const mo::Permission perm = (mo::Permission)s_promptPerm;
        const dm::PermissionPrompt pr = dm::MakePermissionPrompt(d->platform, perm, CurrentGameName(), mo::RationaleText(perm));   // read now: a project opened later counts
        const dm::Box& sc = p.screen;
        dl->AddRectFilled(ImVec2(sc.x, sc.y), ImVec2(sc.Right(), sc.Bottom()), Col(0, 0, 0, 110));
        const bool ios = d->platform == dm::Platform::Ios;
        const float w = std::min(sc.w * 0.78f, 320.0f), pad = 14.0f, fs = std::max(11.0f, std::min(16.0f, sc.w * 0.04f));
        ImFont* f = ImGui::GetFont();
        const float textW = w - pad * 2.0f;
        // Wrapped heights: the one-line width over the room gives the line count (rounded up a little for word breaks).
        auto wrapped = [&](float size, const std::string& t) {
            if (t.empty()) return ImVec2(0, 0);
            const ImVec2 one = f->CalcTextSizeA(size, 1e9f, 0.0f, t.c_str());
            const int lines = std::max(1, (int)std::ceil(one.x * 1.08f / std::max(1.0f, textW)));
            return ImVec2(std::min(one.x, textW), one.y * (float)lines);
        };
        const ImVec2 ts = wrapped(fs, pr.title);
        const ImVec2 bs = wrapped(fs * 0.85f, pr.body);
        const float btnH = fs * 2.4f;
        const float h = pad * 2.0f + ts.y + (pr.body.empty() ? 0.0f : bs.y + pad * 0.6f) + btnH * (ios ? 1.0f : 2.0f) + pad;
        const ImVec2 a(sc.x + (sc.w - w) * 0.5f, sc.y + (sc.h - h) * 0.5f), b(a.x + w, a.y + h);
        const ImU32 bg = s_set.darkTheme ? Col(44, 44, 46) : Col(242, 242, 247), fg = s_set.darkTheme ? Col(240, 240, 245) : Col(20, 20, 24);
        dl->AddRectFilled(a, b, bg, ios ? 14.0f : 24.0f);
        float y = a.y + pad;
        dl->AddText(f, fs, ImVec2(a.x + pad, y), fg, pr.title.c_str(), nullptr, textW);
        y += ts.y + pad * 0.6f;
        if (!pr.body.empty()) { dl->AddText(f, fs * 0.85f, ImVec2(a.x + pad, y), Col(120, 120, 128), pr.body.c_str(), nullptr, textW); y += bs.y + pad * 0.6f; }
        const ImU32 accent = ios ? Col(10, 132, 255) : Col(60, 110, 200);
        ImVec2 denyA, denyB, allowA, allowB;
        if (ios) {   // two buttons side by side under a line
            dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), Col(160, 160, 168, 120));
            denyA = ImVec2(a.x, y); denyB = ImVec2(a.x + w * 0.5f, y + btnH); allowA = ImVec2(a.x + w * 0.5f, y); allowB = ImVec2(b.x, y + btnH);
            dl->AddLine(ImVec2(a.x + w * 0.5f, y), ImVec2(a.x + w * 0.5f, b.y), Col(160, 160, 168, 120));
        } else {     // Android: the buttons one above the other
            allowA = ImVec2(a.x + pad, y); allowB = ImVec2(b.x - pad, y + btnH * 0.85f);
            denyA = ImVec2(a.x + pad, y + btnH); denyB = ImVec2(b.x - pad, y + btnH * 1.85f);
            dl->AddRectFilled(allowA, allowB, Col(210, 222, 245), btnH * 0.4f);
            dl->AddRectFilled(denyA, denyB, Col(210, 222, 245), btnH * 0.4f);
        }
        df::CentredText(dl, fs, ImVec2((denyA.x + denyB.x) * 0.5f, (denyA.y + denyB.y) * 0.5f), accent, pr.deny.c_str());
        df::CentredText(dl, fs, ImVec2((allowA.x + allowB.x) * 0.5f, (allowA.y + allowB.y) * 0.5f), accent, pr.allow.c_str());
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            const ImVec2 m = ImGui::GetMousePos();
            auto in = [&](ImVec2 p0, ImVec2 p1) { return m.x >= p0.x && m.x <= p1.x && m.y >= p0.y && m.y <= p1.y; };
            if (in(allowA, allowB)) AnswerPrompt(true);
            else if (in(denyA, denyB)) AnswerPrompt(false);
        }
    }
    const double since = Now() - s_volumeShownAt;
    if (since < 1.5) df::DrawVolumePopup(dl, p, s_life.VolumeLevel(), dm::Lifecycle::kVolumeSteps, since < 1.0 ? 1.0f : (float)((1.5 - since) / 0.5));
    if (s_rec.IsOpen()) {   // a red dot while recording
        const float r = std::max(4.0f, std::min(p.screen.w, p.screen.h) * 0.012f);
        dl->AddCircleFilled(ImVec2(p.screen.Right() - r * 3.0f, p.screen.y + std::max(r * 3.0f, dm::StatusBarPx(*d, s_draw.o) * p.scale + r * 2.0f)), r,
                            Col(235, 60, 50, ((int)(Now() * 2.0) % 2) ? 255 : 120), 16);
    }
}

void DevEmuRotateBegin(ImDrawList* dl) { s_rotVtx = (dl && s_rot.Running(Now())) ? dl->VtxBuffer.size() : -1; }
void DevEmuRotateEnd(ImDrawList* dl, ImVec2 regionPos, ImVec2 regionSize) {
    if (!dl || s_rotVtx < 0) return;
    const float ang = s_rot.Angle(Now()) * 3.14159265358979f / 180.0f;
    const int from = s_rotVtx;
    s_rotVtx = -1;
    if (std::fabs(ang) < 1e-4f || !s_placed) return;
    // Turn about the screen's centre, scaled down so the turning device stays inside the region (the screen y axis is
    // down, so a counter-clockwise turn is a negative angle in these coordinates).
    const dm::Box& s = s_place.screen;
    const ImVec2 c(s.x + s.w * 0.5f, s.y + s.h * 0.5f);
    const float cs = std::cos(-ang), sn = std::sin(-ang);
    const float bw = std::fabs(s.w * cs) + std::fabs(s.h * sn), bh = std::fabs(s.w * sn) + std::fabs(s.h * cs);
    const float k = std::min(1.0f, std::min(regionSize.x / std::max(1.0f, bw * 1.12f), regionSize.y / std::max(1.0f, bh * 1.12f)));
    (void)regionPos;
    for (int i = from; i < dl->VtxBuffer.size(); ++i) {
        ImDrawVert& v = dl->VtxBuffer[i];
        const float x = v.pos.x - c.x, y = v.pos.y - c.y;
        v.pos.x = c.x + (x * cs - y * sn) * k;
        v.pos.y = c.y + (x * sn + y * cs) * k;
    }
}

void DevEmuLabelOffsets(float& drop, float& in) {
    drop = in = 0.0f;
    const dm::DeviceSpec* d = Device();
    if (!d || !s_placed) return;
    const dm::Insets ins = dm::SafeInsetsPx(*d, s_set.orientation);
    drop = ins.top * s_place.scale + 4.0f;
    in = dm::CornerPx(*d) * s_place.scale * 0.45f + ins.left * s_place.scale;
}

bool DevEmuRenderSize(float canvasW, float canvasH, float framebufferScale, int& w, int& h) {
    if (!s_draw.dev || !Device()) return false;
    int sw = 0, sh = 0;
    dm::ScreenPixels(*s_draw.dev, s_draw.o, sw, sh);
    dm::Placement p = s_draw.place;
    p.screen.w = canvasW; p.screen.h = canvasH;
    // Extra devices are drawn at their on-screen size (four full-resolution phones a frame would be slow).
    dm::RenderSize(sw, sh, p, framebufferScale, s_set.deviceResolution && s_draw.slot == 1, 4096, w, h);
    return true;
}
int DevEmuRenderSlot() { return Device() && s_draw.dev ? s_draw.slot : 1; }

// ---- the frame loop ----
bool DevEmuFeedPointer(float& x, float& y, unsigned& mask, bool twoFinger, bool pan) {
    const dm::DeviceSpec* d = Device();
    if (!d || !s_set.touchInput || !s_placed) return false;
    dm::PointerFrame in;
    in.pos = dm::Pt{x, y};
    in.down = (mask & 1u) != 0 && s_life.State() == dm::AppState::Running && s_promptPerm < 0;   // the home / lock / call screens and a permission dialog take the clicks
    if ((mask & 1u) != 0) s_lastInputAt = Now();   // a touch: the battery rule's idle clock starts again
    in.twoFinger = twoFinger;
    in.pan = pan && twoFinger;
    const dm::Box screen{0.0f, 0.0f, s_place.screen.w, s_place.screen.h};
    std::vector<dm::TouchEvent> ev;
    s_touch.Update(in, screen, s_kbShown ? s_kb.area : dm::Box{}, ev);
    for (const dm::TouchEvent& e : ev) okay::Input::FeedTouch(e.id, e.state, okay::Vec2{e.pos.x, e.pos.y});
    // A phone's mouse: the first finger, no hover, no right or middle button (none at all with "finger also clicks" off).
    if (s_touch.Fingers() > 0) { s_lastTouch = s_touch.Finger(0); mask = s_set.fingerIsMouse ? 1u : 0u; }
    else mask = 0u;
    for (const dm::TouchEvent& e : ev) if (e.state == 2 && e.id == ev.front().id) s_lastTouch = e.pos;
    x = s_lastTouch.x; y = s_lastTouch.y;
    return true;
}

std::string DevEmuTakeTyped() { std::string t; t.swap(s_typed); return t; }
int DevEmuTakeBackspaces() { const int n = s_backspaces; s_backspaces = 0; return n; }
bool DevEmuTakeEnter() { const bool e = s_enter; s_enter = false; return e; }
bool DevEmuTakeBack() { const bool b = s_back; s_back = false; return b; }

void DevEmuPublish(bool playing, okay::Scene* scene) {
    if (playing && !s_wasPlaying) {   // Play starts: the project's Mobile settings apply, as a built game's start does
        LoadProjectMobile();
        mo::ResetSession();
        mo::ApplyAtStart(s_projMobile);
        Sim().ResetLogs();
        s_promptPerm = -1; s_run = okay::platform::AppRunState{}; s_lastInputAt = Now(); s_appliedQuality = -1;
    }
    s_playingNow = playing;
    const dm::DeviceSpec* d = Device();
    const bool active = d && s_placed;
    // The simulator is the phone's system while a device is shown: its services answer the game, its device is okay::hw's machine
    // (so the tier is the phone's), and its heat and low-power switches are the power facts.
    if (active) {
        mo::SetServices(&Sim());
        if (!s_hwSwapped) { s_realHw = okay::hw::Current(); s_hwSwapped = true; s_hwFor.clear(); }
        if (s_hwFor != d->id) {
            okay::hw::Snapshot sim = s_realHw;
            dm::FillHardware(*d, sim);
            okay::hw::SetCurrent(sim);
            s_hwFor = d->id;
            LogEvent(std::string("device ") + d->name + ": tier " + okay::hw::ProfileName(okay::hw::PickProfile(sim).profile) + " (" + okay::hw::PickProfile(sim).reason + ")");
        }
        okay::hw::PowerInfo pw; pw.thermal = s_thermal; pw.lowPowerMode = s_lowPower;
        okay::hw::SetPower(pw);
        if (!Allowed(*d, s_set.orientation)) Turn((dm::Orientation)(int)mo::ChooseOrientation(dm::ToMobile(s_set.orientation), dm::ToMobile(s_set.orientation),
                                                                                            playing ? mo::AllowedOrientations() : s_projMobile.orientations));
        // The battery rule (okay/Platform/MobilePower.hpp), as the player runs it on a phone.
        mo::PowerInputs in;
        in.batteryLevel = (float)std::clamp(s_set.battery, 0, 100) / 100.0f;
        in.charging = s_set.charging;
        in.lowPowerMode = s_lowPower;
        in.thermal = s_thermal;
        in.secondsSinceInput = (float)(Now() - s_lastInputAt);
        const int tier = (int)okay::hw::PickProfile(okay::hw::Current()).profile;
        in.baseQuality = s_projMobile.tierQuality[std::clamp(tier, 0, 2)];
        const mo::PowerDecision before = s_power;
        s_power = mo::DecidePower(in, s_projMobile.power);
        if (playing && (s_power.reason != before.reason || s_power.quality != before.quality))
            LogEvent("battery rule: " + std::string(s_power.fpsCap == 0 ? "uncapped" : std::to_string(s_power.fpsCap) + " fps") + ", quality " +
                     okay::DisplaySettings::QualityName(s_power.quality) + " (" + s_power.reason + ")");
        if (playing && s_power.quality != s_appliedQuality) { okay::DisplaySettings::SetQualityForThisRun(s_power.quality); s_appliedQuality = s_power.quality; }
    } else if (s_hwSwapped) {   // off: the PC's own facts, services and power again
        mo::SetServices(nullptr);
        okay::hw::SetCurrent(s_realHw);
        s_hwSwapped = false; s_hwFor.clear(); s_promptPerm = -1;
    }
    // The game's memory, twice a second: the process now, and what it was when Play started.
    if (Now() - s_memAt > 0.5) {
        s_memAt = Now();
        const okay::ProcessMemory pm = okay::QueryProcessMemory();
        s_memNowMB = pm.known ? (double)pm.privateBytes / (1024.0 * 1024.0) : 0.0;
        if (playing && s_memPlayStartMB < 0.0 && s_memNowMB > 0.0) s_memPlayStartMB = s_memNowMB;
    }
    if (!playing) s_memPlayStartMB = -1.0;
    if (active) {
        // The motion sensors; auto-rotate follows the tilt when the lock is off.
        s_motionNow = s_motion.Update(Now(), s_set.tiltPitch, s_set.tiltRoll);
        if (!s_set.rotationLock) {
            const dm::Orientation want = dm::OrientationForGravity(dm::TiltToGravity(s_set.tiltPitch, s_set.tiltRoll), s_set.orientation, d->upsideDown);
            if (want != s_set.orientation) Turn(want);
        }
        okay::Input::FeedAcceleration(s_motionNow.accel.x, s_motionNow.accel.y, s_motionNow.accel.z);
        const float kbGame = s_kbShown ? s_kb.area.h : 0.0f;
        dm::ApplyScreenReport(dm::MakeScreenReport(*d, s_set.orientation, s_place, kbGame, s_set.darkTheme));
        if (s_set.touchInput) okay::Input::SetTouchScreen(true);
        // The device status scripts read.
        okay::device::Status& st = okay::device::Current();
        st.fed = true;
        st.batteryLevel = (float)std::clamp(s_set.battery, 0, 100) / 100.0f;
        st.charging = s_set.charging;
        st.connection = dm::NetworkReachability(s_set.network);
        st.locationOn = s_set.locationOn;
        st.latitude = s_set.locationOn ? s_set.latitude : 0.0;
        st.longitude = s_set.locationOn ? s_set.longitude : 0.0;
        st.locationAccuracyM = s_set.locationOn ? 5.0f : 0.0f;
        st.systemLanguage = s_set.language;
        st.volume = (float)s_life.VolumeLevel() / (float)dm::Lifecycle::kVolumeSteps;
        okay::AudioMixer::deviceVolume = playing ? st.volume : 1.0f;   // the phone's volume buttons change what the game sounds like
        st.gyro[0] = s_motionNow.gyro.x; st.gyro[1] = s_motionNow.gyro.y; st.gyro[2] = s_motionNow.gyro.z;
        st.appPaused = s_life.Paused();
        if (s_set.language != s_appliedLanguage) {   // the phone's language: the game's localized text follows
            s_appliedLanguage = s_set.language;
            if (!s_set.language.empty()) okay::Localization::SetLanguage(s_set.language);
        }
        if (!playing) {   // Stop: no finger stays down, the app runs again
            std::vector<dm::TouchEvent> ev;
            s_touch.Release(ev);
            for (const dm::TouchEvent& e : ev) okay::Input::FeedTouch(e.id, e.state, okay::Vec2{e.pos.x, e.pos.y});
            s_typed.clear(); s_backspaces = 0; s_enter = s_back = false;
        }
    } else if (s_wasActive) {   // turned off: the desktop's values again
        std::vector<dm::TouchEvent> ev;
        s_touch.Release(ev);
        for (const dm::TouchEvent& e : ev) okay::Input::FeedTouch(e.id, e.state, okay::Vec2{e.pos.x, e.pos.y});
        dm::ResetScreenReport();
        okay::Input::FeedAcceleration(0.0f, 0.0f, 0.0f);
        okay::Input::SetTouchScreen(false);   // the frame loop sets it again for a real touch screen
        okay::device::Reset();
        okay::AudioMixer::deviceVolume = 1.0f;
        s_kbShown = s_kbPinned = false;
        s_life.Reset();
        s_appliedLanguage.clear();
        StopRecording();
    }
    // The app's pause: the game stops while it is in the background, locked or on a call; the events reach the scripts
    // while playing (and are dropped otherwise, so nothing old arrives at the next Play).
    const bool wantPause = active && playing && s_life.Paused();
    if (wantPause != okay::Game::IsPausedBy(kPauseReason)) {
        if (wantPause) okay::Game::PushPause(kPauseReason); else okay::Game::ClearPause(kPauseReason);
    }
    const std::vector<okay::device::Event> events = okay::device::TakeEvents();
    if (playing && scene && !events.empty()) okay::DispatchDeviceEvents(*scene, events);
    if (playing != s_wasPlaying) s_life.Reset();   // Play starts or stops: the app runs (a preview of the home screen ends)
    s_wasPlaying = playing;
    if (s_rec.IsOpen() && Now() - s_recStart > 300.0) StopRecording();
    if (!d) s_placed = false;
    {   // the insets the game sees changed (a keyboard, the safe-area switch, another device): one more generation
        const okay::UISafeInsetFractions& f = okay::UISafeInsets();
        if (f.left != s_lastInsets.left || f.top != s_lastInsets.top || f.right != s_lastInsets.right || f.bottom != s_lastInsets.bottom) { s_lastInsets = f; ++s_generation; }
    }
    s_wasActive = active;
    ApplyNetwork();
}

int DevEmuFpsCap(int editorCap, bool playing) {
    const dm::DeviceSpec* d = Device();
    int deviceCap = d ? dm::DeviceFpsCap(*d, s_set.fpsCap, s_set.matchRefresh) : 0;
    // The battery rule's cap (30 on a low battery or a hot phone, 1 when idle) when it is lower.
    if (d && s_placed && s_power.fpsCap > 0 && (deviceCap == 0 || s_power.fpsCap < deviceCap)) deviceCap = s_power.fpsCap;
    return dm::EffectiveFpsCap(editorCap, deviceCap, playing, d != nullptr);
}

double DevEmuThrottleSleep(double workSeconds, bool playing) {
    const dm::DeviceSpec* d = Device();
    if (!d || !playing || !s_set.throttle || !s_placed) return 0.0;
    return dm::ThrottleSleepSeconds(workSeconds, dm::ThrottleFactor(d->tier));
}

bool DevEmuTouchOnly() { return Device() && s_set.touchInput && s_placed; }

bool DevEmuTakeShot(std::string& path, int& x, int& y, int& w, int& h) {
    if (s_shotArm <= 0 || s_shotPath.empty()) return false;
    if (--s_shotArm > 0) return false;
    if (!s_placed) { s_shotPath.clear(); return false; }
    path = s_shotPath;
    s_shotPath.clear();
    const ImVec2 vp = ImGui::GetMainViewport()->Pos;
    const ImVec2 fb = ImGui::GetIO().DisplayFramebufferScale;
    x = (int)std::lround((s_place.screen.x - vp.x) * fb.x);
    y = (int)std::lround((s_place.screen.y - vp.y) * fb.y);
    w = (int)std::lround(s_place.screen.w * fb.x);
    h = (int)std::lround(s_place.screen.h * fb.y);
    return true;
}

bool DevEmuRecordDue(int& x, int& y, int& w, int& h) {
    if (!s_rec.IsOpen() || !s_placed) return false;
    const double now = Now();
    if (now < s_recNext) return false;
    // Frames the video owes since the last one (a slow editor frame is repeated, so the video keeps real time).
    s_recDue = std::clamp((int)std::floor((now - s_recNext) * kRecordFps) + 1, 1, kRecordFps);
    s_recNext += (double)s_recDue / kRecordFps;
    const ImVec2 vp = ImGui::GetMainViewport()->Pos;
    const ImVec2 fb = ImGui::GetIO().DisplayFramebufferScale;
    x = (int)std::lround((s_place.screen.x - vp.x) * fb.x);
    y = (int)std::lround((s_place.screen.y - vp.y) * fb.y);
    w = (int)std::lround(s_place.screen.w * fb.x);
    h = (int)std::lround(s_place.screen.h * fb.y);
    return true;
}

void DevEmuRecordFrame(const std::vector<std::uint8_t>& rgba, int w, int h) {
    if (!s_rec.IsOpen() || rgba.empty()) return;
    const std::vector<std::uint8_t> frame = (w == s_rec.Width() && h == s_rec.Height()) ? rgba : dm::ResizeRgbaNearest(rgba, w, h, s_rec.Width(), s_rec.Height());
    if (frame.empty()) return;
    for (int i = 0; i < s_recDue; ++i)
        if (!s_rec.AddFrame(frame.data())) { ConsoleLog("The screen recording could not be written; stopped.", 1); StopRecording(); return; }
}

// ---- the Simulator window ----
bool& DevEmuSimulatorShown() { return s_simShown; }
void DevEmuOpenSimulator() {
    s_simShown = true;
    if (!Device()) PickDevice("iphone-16-pro");
    SaveSettings();
}
bool DevEmuSimulatorHostsGame() { return s_simShown && Device() && ImGui::GetFrameCount() - s_simDrawnFrame <= 1; }
void DevEmuMarkSimulatorDrawn() { s_simDrawnFrame = ImGui::GetFrameCount(); }

void DevEmuSimulatorToolbar(bool playing) {
    const dm::DeviceSpec* d = Device();
    ImGui::SetNextItemWidth(oked::UiPx(190));
    if (BeginDropdown("##simdevice", d ? d->name.c_str() : "Pick a device")) { DeviceMenu(); ImGui::EndCombo(); }
    d = Device();
    if (!d) return;
    // UI round 19: each button goes on the row while it fits, else it starts the next row (at 150% in a 1280 x 800 editor the record
    // button was cut at the window's edge and the zoom box and the panel button were past it); the zoom box grows with the UI scale
    const float gw = ImGui::GetFrameHeight();
    oked::SameLineIfFits(gw);
    if (GlyphButton("##simrotl", Glyph::TurnLeft, "Rotate left (a quarter counter-clockwise)")) TurnNext(false);
    oked::SameLineIfFits(gw);
    if (GlyphButton("##simrotr", Glyph::TurnRight, "Rotate right (a quarter clockwise)")) TurnNext(true);
    oked::SameLineIfFits(gw);
    if (GlyphButton("##simhome", Glyph::Home, "Home: send the app to the background (the game pauses and gets\non_application_pause(true)); press again to return", s_life.State() == dm::AppState::Background)) PressHome();
    oked::SameLineIfFits(gw);
    if (GlyphButton("##simlock", Glyph::Lock, "Lock / sleep: the screen goes off and the game pauses; press again to wake", s_life.State() == dm::AppState::Locked)) PressLock();
    oked::SameLineIfFits(gw);
    if (GlyphButton("##simvoldn", Glyph::VolDown, "Volume down (scripts: on_device_button(\"volume_down\"), Device.volume)")) PressVolume(-1);
    oked::SameLineIfFits(gw);
    if (GlyphButton("##simvolup", Glyph::VolUp, "Volume up (scripts: on_device_button(\"volume_up\"), Device.volume)")) PressVolume(+1);
    oked::SameLineIfFits(gw);
    if (GlyphButton("##simshot", Glyph::Camera, "Screenshot of the device screen (Logs/Screenshots)")) RequestShot();
    oked::SameLineIfFits(gw);
    if (GlyphButton("##simrec", Glyph::Record, s_rec.IsOpen() ? "Stop the screen recording" : "Record the device screen to a video (Logs/Recordings)", s_rec.IsOpen()))
        { if (s_rec.IsOpen()) StopRecording(); else StartRecording(); }
    oked::SameLineIfFits(oked::UiPx(92));
    ZoomDropdown(oked::UiPx(92));
    oked::SameLineIfFits(gw);
    if (GlyphButton("##simpanel", Glyph::Panel, "Show or hide the sensors and environment panel", s_set.sidePanel)) { s_set.sidePanel = !s_set.sidePanel; DevEmuSave(); }
    (void)playing;
}

float DevEmuSidePanelWidth(float windowWidth) {
    if (!s_set.sidePanel || !Device()) return 0.0f;
    return std::clamp(windowWidth * 0.42f, 0.0f, oked::UiPx(340.0f));   // UI round 18: the most grows with the UI scale (100%: 340 px)
}

void DevEmuSimulatorSidePanel(bool playing) {
    const dm::DeviceSpec* d = Device();
    if (!d) return;
    bool ch = false;
    // The device's facts, wrapped to the panel (a long "estimated" list ran off its edge).
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
    ImGui::TextWrapped("%s %s, %d x %d, %.0f ppi", dm::PlatformName(d->platform), dm::FormName(d->form), d->width, d->height, d->ppi);
    if (d->year > 0) ImGui::TextWrapped("%s, %04d-%02d, %s at launch%s%s", d->maker.c_str(), d->year, d->month, d->osAtLaunch.c_str(),
                                        d->estimated ? "; estimated: " : "", dm::EstimatedText(d->estimated).c_str());
    ImGui::PopStyleColor();
    if (s_devYours) {   // OKAY_UI_SIM "yours=1" (screenshots): this section first and open, so it is in the picture
        ImGui::SetNextItemOpen(true);
        if (ImGui::CollapsingHeader("Your devices")) ch |= SectionCustomDevices();
    }
    if (ImGui::CollapsingHeader("Sensors", ImGuiTreeNodeFlags_DefaultOpen)) ch |= SectionMotion();
    if (ImGui::CollapsingHeader("Location")) ch |= SectionLocation();
    if (ImGui::CollapsingHeader("Battery, theme, language", ImGuiTreeNodeFlags_DefaultOpen)) ch |= SectionSystem();
    if (ImGui::CollapsingHeader("Network", ImGuiTreeNodeFlags_DefaultOpen)) ch |= SectionNetwork();
    if (ImGui::CollapsingHeader("Interruptions", ImGuiTreeNodeFlags_DefaultOpen)) SectionInterruptions(playing);
    if (ImGui::CollapsingHeader("Permissions", ImGuiTreeNodeFlags_DefaultOpen)) SectionPermissions();
    if (ImGui::CollapsingHeader("Heat, power and tier", ImGuiTreeNodeFlags_DefaultOpen)) SectionPower(playing);
    if (ImGui::CollapsingHeader("Event log", ImGuiTreeNodeFlags_DefaultOpen)) SectionEventLog();
    if (ImGui::CollapsingHeader("Performance")) ch |= SectionPerformance(*d);
    if (ImGui::CollapsingHeader("Touch and keyboard")) ch |= SectionTouch(*d);
    if (ImGui::CollapsingHeader("Turn")) ch |= SectionTurn(*d);
    if (ImGui::CollapsingHeader("Screen")) ch |= SectionDisplay();
    if (ImGui::CollapsingHeader("Capture")) SectionCapture();
    if (!s_devYours && ImGui::CollapsingHeader("Your devices")) ch |= SectionCustomDevices();
    if (ch) DevEmuSave();
}

// ---- the UI editor (the Scene window's UI view and the UI tab; called by editor/main.cpp's DrawViewport) ----
// Kept in this one block so the simulator's own code above stays as it is. The UI view lays the game's UI out on the picked
// device's screen: its safe area, density and orientation are the engine's screen facts while the view is drawn and edited, and
// its frame, rounded corners, cut-out and bars are drawn over it, so a layout made here is what the phone shows.
namespace {
struct UIEditSaved {
    bool on = false;
    okay::UISafeInsetFractions insets;
    float w = 0.0f, h = 0.0f, dpi = 96.0f, keyboard = 0.0f;
    int orientation = -1;
    bool dark = false;
    float pan = 0.0f;   // the keyboard pan (a game in Play may have one; the UI view lays out without it)
};
UIEditSaved s_uiEdit;
Drawing s_uiDraw;
} // namespace

bool DevEmuUIEditBegin(ImVec2 sp, ImVec2 se) {
    const dm::DeviceSpec* d = Device();
    if (!d || s_uiEdit.on || se.x - sp.x < 1.0f || se.y - sp.y < 1.0f) return false;
    int w = 0, h = 0;
    dm::ScreenPixels(*d, s_set.orientation, w, h);
    if (w <= 0 || h <= 0) return false;
    dm::Placement p;
    p.screen = dm::Box{sp.x, sp.y, se.x - sp.x, se.y - sp.y};
    p.scale = p.screen.w / (float)w;   // view units per device pixel, the UI view's zoom included
    s_uiDraw = Drawing{d, s_set.orientation, p, 1};
    s_uiEdit = UIEditSaved{true, okay::UISafeInsets(), okay::UICanvas::Width(), okay::UICanvas::Height(), okay::UICanvas::Dpi(),
                           okay::UICanvas::KeyboardHeight(), okay::UICanvas::Orientation(), okay::UICanvas::DarkTheme(),
                           okay::UICanvas::KeyboardPan()};
    okay::UICanvas::KeyboardPan() = 0.0f;
    const dm::ScreenReport r = dm::MakeScreenReport(*d, s_set.orientation, p, 0.0f, s_set.darkTheme);   // no keyboard while editing
    okay::UICanvas::Set(r.width, r.height);
    okay::UICanvas::Dpi() = r.dpi;
    okay::UICanvas::Orientation() = r.orientation;
    okay::UICanvas::KeyboardHeight() = 0.0f;
    okay::UICanvas::DarkTheme() = r.darkTheme;
    okay::UISafeInsets() = okay::UISafeInsetFractions{r.safe.left, r.safe.top, r.safe.right, r.safe.bottom};
    return true;
}

void DevEmuUIEditEnd() {
    if (!s_uiEdit.on) return;
    okay::UISafeInsets() = s_uiEdit.insets;
    okay::UICanvas::Set(s_uiEdit.w, s_uiEdit.h);
    okay::UICanvas::Dpi() = s_uiEdit.dpi;
    okay::UICanvas::Orientation() = s_uiEdit.orientation;
    okay::UICanvas::KeyboardHeight() = s_uiEdit.keyboard;
    okay::UICanvas::DarkTheme() = s_uiEdit.dark;
    okay::UICanvas::KeyboardPan() = s_uiEdit.pan;
    s_uiEdit.on = false;
}

void DevEmuUIEditBody(ImDrawList* dl) {
    if (s_uiEdit.on && dl) df::DrawBody(dl, *s_uiDraw.dev, s_uiDraw.o, s_uiDraw.place);
}

void DevEmuUIEditOverlay(ImDrawList* dl) {
    if (!s_uiEdit.on || !dl) return;
    df::Look look = MakeLook();
    look.safeArea = true;   // the UI view always shows what the phone covers (its own "Safe area" guide switch hides the outline)
    df::DrawOverlay(dl, *s_uiDraw.dev, s_uiDraw.o, s_uiDraw.place, look);
}

bool DevEmuUIEditToolbar() {
    const dm::DeviceSpec* d = Device();
    ImGui::SetNextItemWidth(oked::UiPx(150));
    if (BeginDropdown("##uidevice", d ? d->name.c_str() : "Device: off")) { DeviceMenu(); ImGui::EndCombo(); }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Lay the UI out on a phone or tablet: its resolution, density, safe area, notch and rounded corners.\n"
                          "The same device as the Game view and the Simulator.");
    d = Device();
    if (!d) return false;
    ImGui::SameLine();
    if (IconButton("##uidevrot", TbIcon::Rotate, "Turn the device a quarter (right-click: the other way)")) TurnNext(false);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) TurnNext(true);
    return true;
}

} // namespace oked
