// okay::mobile (okay/Platform/Mobile.hpp): the shared phone and tablet layer, its desktop defaults and the pure rules.
// Written for this engine from the platforms' public API documentation listed in the header; no SDK code.
#include "okay/Platform/Mobile.hpp"
#include "okay/Components/UIAnchor.hpp"     // UICanvas: screen size and orientation
#include "okay/Components/UISafeArea.hpp"   // UISafeInsets
#include "okay/Core/DeviceStatus.hpp"       // battery, charging, the app-paused flag, the script events
#include "okay/Core/StringUtil.hpp"
#include "okay/Platform/Platform.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace okay::mobile {

// ---- Orientation --------------------------------------------------------------------------------------------------------------
const char* OrientationName(Orientation o) {
    switch (o) {
        case Orientation::LandscapeLeft: return "landscape_left";
        case Orientation::PortraitUpsideDown: return "portrait_upside_down";
        case Orientation::LandscapeRight: return "landscape_right";
        default: return "portrait";
    }
}

bool ParseOrientation(const std::string& text, Orientation& out) {
    const std::string t = str::LowerAscii(str::Trim(text));
    if (t == "portrait") { out = Orientation::Portrait; return true; }
    if (t == "landscape_left" || t == "landscape") { out = Orientation::LandscapeLeft; return true; }
    if (t == "portrait_upside_down" || t == "upside_down") { out = Orientation::PortraitUpsideDown; return true; }
    if (t == "landscape_right") { out = Orientation::LandscapeRight; return true; }
    return false;
}

std::uint32_t ParseOrientationMask(const std::string& text) {
    std::uint32_t m = 0;
    std::string word;
    auto take = [&]() {
        const std::string w = str::LowerAscii(word);
        word.clear();
        if (w.empty()) return;
        if (w == "sensor") m |= kOrientSensor;
        else if (w == "all") m |= kOrientAll;
        else if (w == "landscape") m |= kOrientLandscape;
        else if (w == "portrait") m |= kOrientPortrait;
        else { Orientation o; if (ParseOrientation(w, o)) m |= OrientationBit(o); }
    };
    for (char c : text) {
        if (c == ',' || c == ' ' || c == ';' || c == '\t' || c == '|') take();
        else word.push_back(c);
    }
    take();
    return m & kOrientAll;
}

std::string OrientationMaskText(std::uint32_t mask) {
    std::string out;
    for (int i = 0; i < 4; ++i)
        if (mask & (1u << i)) { if (!out.empty()) out += ','; out += OrientationName((Orientation)i); }
    return out;
}

Orientation ChooseOrientation(Orientation held, Orientation current, std::uint32_t allowed) {
    allowed &= kOrientAll;
    if (allowed & OrientationBit(held)) return held;
    if (allowed & OrientationBit(current)) return current;
    for (int i = 0; i < 4; ++i) if (allowed & (1u << i)) return (Orientation)i;
    return Orientation::Portrait;
}

// ---- Permissions --------------------------------------------------------------------------------------------------------------
namespace {
const char* const kPermNames[] = {"camera", "microphone", "location", "notifications", "photos", "motion", "bluetooth"};
const char* const kStatusNames[] = {"not_determined", "granted", "denied", "denied_always", "restricted"};
int Idx(Permission p) { const int i = (int)p; return i >= 0 && i < (int)Permission::Count ? i : 0; }
}

const char* PermissionName(Permission p) { return kPermNames[Idx(p)]; }
bool ParsePermission(const std::string& text, Permission& out) {
    const std::string t = str::LowerAscii(str::Trim(text));
    for (int i = 0; i < (int)Permission::Count; ++i) if (t == kPermNames[i]) { out = (Permission)i; return true; }
    return false;
}
const char* PermissionStatusName(PermissionStatus s) { const int i = (int)s; return kStatusNames[i >= 0 && i <= 4 ? i : 0]; }
bool ParsePermissionStatus(const std::string& text, PermissionStatus& out) {
    const std::string t = str::LowerAscii(str::Trim(text));
    for (int i = 0; i <= 4; ++i) if (t == kStatusNames[i]) { out = (PermissionStatus)i; return true; }
    return false;
}

// ---- Vibration ----------------------------------------------------------------------------------------------------------------
namespace {
float CleanStrength(float s) { return std::isfinite(s) ? std::clamp(s, 0.0f, 1.0f) : 1.0f; }
void Cut(Vibration& v) {
    if ((int)v.pattern.size() > kMaxVibrationSteps) v.pattern.resize(kMaxVibrationSteps);
    int total = 0;
    for (std::size_t i = 0; i < v.pattern.size(); ++i) {
        if (total + v.pattern[i] > kMaxVibrationMs) { v.pattern[i] = kMaxVibrationMs - total; v.pattern.resize(i + 1); break; }
        total += v.pattern[i];
    }
    while (!v.pattern.empty() && v.pattern.back() == 0) v.pattern.pop_back();
}
}

Vibration MakeVibration(const std::string& pattern, float strength) {
    Vibration v;
    v.strength = CleanStrength(strength);
    std::string word;
    auto take = [&]() {
        if (word.empty()) return;
        bool digits = true;
        for (char c : word) if (c < '0' || c > '9') digits = false;
        if (digits && word.size() <= 6) v.pattern.push_back(std::min(kMaxVibrationMs, std::atoi(word.c_str())));
        word.clear();
    };
    for (char c : pattern) { if (c == ',' || c == ' ' || c == ';' || c == '\t') take(); else word.push_back(c); }
    take();
    Cut(v);
    return v;
}

Vibration MakeVibration(int ms, float strength) {
    Vibration v;
    v.strength = CleanStrength(strength);
    v.pattern.push_back(std::clamp(ms, 1, kMaxVibrationMs));
    return v;
}

// ---- Safe area ----------------------------------------------------------------------------------------------------------------
SafeArea SafeAreaFromFractions(float sw, float sh, float l, float t, float r, float b) {
    auto clean = [](float f) { return std::isfinite(f) ? std::clamp(f, 0.0f, 1.0f) : 0.0f; };
    if (!(sw > 0.0f) || !std::isfinite(sw)) sw = 0.0f;
    if (!(sh > 0.0f) || !std::isfinite(sh)) sh = 0.0f;
    l = clean(l); t = clean(t); r = clean(r); b = clean(b);
    if (l + r > 1.0f) { const float k = 1.0f / (l + r); l *= k; r *= k; }
    if (t + b > 1.0f) { const float k = 1.0f / (t + b); t *= k; b *= k; }
    SafeArea a;
    a.left = l * sw; a.right = r * sw; a.top = t * sh; a.bottom = b * sh;
    a.x = a.left; a.y = a.top;
    a.w = std::max(0.0f, sw - a.left - a.right);
    a.h = std::max(0.0f, sh - a.top - a.bottom);
    return a;
}

// ---- DesktopServices ----------------------------------------------------------------------------------------------------------
bool DesktopServices::Vibrate(const Vibration& v) { vibrations.push_back(v); return canVibrate && !v.pattern.empty(); }
PermissionStatus DesktopServices::GetPermission(Permission p) {
    if (!asksPermissions) return PermissionStatus::Granted;   // a desktop asks nobody
    return asked[Idx(p)] ? status[Idx(p)] : PermissionStatus::NotDetermined;
}
bool DesktopServices::RequestPermission(Permission p) {
    const int i = Idx(p);
    asked[i] = true;
    status[i] = asksPermissions ? answers[i] : PermissionStatus::Granted;
    PostPermissionResult(p, status[i]);
    return true;
}
bool DesktopServices::ShouldShowRationale(Permission p) { return asked[Idx(p)] && status[Idx(p)] == PermissionStatus::Denied; }
bool DesktopServices::SetAllowedOrientations(std::uint32_t mask) { allowedOrientations = mask & kOrientAll; return canRotate; }
bool DesktopServices::SetKeepScreenOn(bool on) { keepScreenOn = on; return canKeepScreenOn; }
bool DesktopServices::ShareText(const std::string& text, const std::string& subject) { shares.emplace_back(text, subject); return canShare; }
void DesktopServices::ResetLogs() {
    vibrations.clear(); shares.clear(); cancelCount = 0; keyboardVisible = false; keyboardCalls = 0; settingsOpened = 0; keepScreenOn = false; allowedOrientations = kOrientAll;
    for (int i = 0; i < (int)Permission::Count; ++i) { asked[i] = false; status[i] = PermissionStatus::NotDetermined; }
}

// ---- The installed services and the shared state ------------------------------------------------------------------------------
namespace {
struct State {
    Services* installed = nullptr;
    std::uint32_t allowed = kOrientSensor;
    bool keepScreenOn = false;
    bool keyboard = false;
    std::string rationale[(int)Permission::Count];
    PermissionStatus results[(int)Permission::Count] = {};
};
State& S() { static State s; return s; }
}

DesktopServices& Desktop() { static DesktopServices d; return d; }
void SetServices(Services* s) { S().installed = s; }
Services& ActiveServices() { return S().installed ? *S().installed : static_cast<Services&>(Desktop()); }

bool Vibrate(const Vibration& v) { return ActiveServices().Vibrate(v); }
void CancelVibration() { ActiveServices().CancelVibration(); }
PermissionStatus GetPermission(Permission p) { return ActiveServices().GetPermission(p); }
bool RequestPermission(Permission p) { return ActiveServices().RequestPermission(p); }
bool ShouldShowRationale(Permission p) { return ActiveServices().ShouldShowRationale(p); }
std::string RationaleText(Permission p) { return S().rationale[Idx(p)]; }
void SetRationaleText(Permission p, const std::string& text) { S().rationale[Idx(p)] = text; }
void PostPermissionResult(Permission p, PermissionStatus s) {
    S().results[Idx(p)] = s;
    device::Post("on_permission_result", std::string(PermissionName(p)) + ":" + PermissionStatusName(s));
}
PermissionStatus LastPermissionResult(Permission p) { return S().results[Idx(p)]; }

std::uint32_t AllowedOrientations() { return S().allowed; }
bool SetAllowedOrientations(std::uint32_t mask) {
    mask &= kOrientAll;
    if (!mask) return false;   // an empty list would leave the screen nowhere to go
    S().allowed = mask;
    return ActiveServices().SetAllowedOrientations(mask);
}
bool LockOrientation(Orientation o) { return SetAllowedOrientations(OrientationBit(o)); }
Orientation CurrentOrientation() { const int o = UICanvas::OrientationNow(); return (Orientation)(o >= 0 && o < 4 ? o : 0); }
SafeArea CurrentSafeArea() {
    const UISafeInsetFractions& f = UISafeInsets();
    return SafeAreaFromFractions(UICanvas::Width(), UICanvas::Height(), f.left, f.top, f.right, f.bottom);
}

const hw::DeviceInfo& Device() { return hw::Current().device; }
hw::ProfilePick Tier() { return hw::PickProfile(hw::Current()); }
hw::ThermalState Thermal() { return hw::Current().power.thermal; }
bool LowPowerMode() { return hw::Current().power.lowPowerMode; }
float BatteryLevel() { return device::Current().batteryLevel; }
bool Charging() { return device::Current().charging; }

bool KeepScreenOn(bool on) { S().keepScreenOn = on; return ActiveServices().SetKeepScreenOn(on); }
bool KeepScreenOnWanted() { return S().keepScreenOn; }
bool OpenAppSettings() { return ActiveServices().OpenAppSettings(); }
bool ShareText(const std::string& text, const std::string& subject) { return ActiveServices().ShareText(text, subject); }
bool ShowKeyboard() { S().keyboard = true; return ActiveServices().SetKeyboardVisible(true); }
bool HideKeyboard() { S().keyboard = false; return ActiveServices().SetKeyboardVisible(false); }
bool KeyboardWanted() { return S().keyboard; }

bool OnPlatformEvent(const platform::Event& e) {
    using ET = platform::EventType;
    device::Status& st = device::Current();
    switch (e.type) {
        case ET::AppWillSuspend:
        case ET::AppSuspended:
            if (!st.appPaused) { st.appPaused = true; device::Post("on_application_pause", "true"); }
            return true;
        case ET::AppResumed:
            if (st.appPaused) { st.appPaused = false; device::Post("on_application_pause", "false"); }
            return true;
        case ET::AppLowMemory:
            device::Post("on_low_memory");
            return true;
        case ET::OrientationChanged:
            if (e.x >= 0 && e.x < 4) {
                UICanvas::Orientation() = e.x;
                device::Post("on_orientation_changed", OrientationName((Orientation)e.x));
            }
            return true;
        case ET::SafeAreaChanged:
            device::Post("on_safe_area_changed");   // the backend set UISafeInsets itself
            return true;
        case ET::AppWillResume:
        case ET::AppTerminating:
            return true;   // nothing to copy: the player saves on AppTerminating
        default:
            return false;
    }
}

void ResetSession() {
    State& s = S();
    s.allowed = kOrientSensor;
    s.keepScreenOn = false;
    s.keyboard = false;
    for (int i = 0; i < (int)Permission::Count; ++i) { s.rationale[i].clear(); s.results[i] = PermissionStatus::NotDetermined; }
    Desktop().ResetLogs();
}

} // namespace okay::mobile
