#pragma once
// What the iPhone reports besides input: battery, charging, thermal state, language, network, low power mode; and the
// haptics and keep-awake requests the game makes. Pure C++ (no Apple headers), compiled and tested on Linux.
//
// The values go into the engine's device status, okay::device::Status (okay/Core/DeviceStatus.hpp, PR #1465 on
// claude2/device-simulator; not on main yet). So this header does not include it: FillStatus() is a template over any
// struct with those field names, which the Linux test checks with a stand-in and app/IosHost.mm calls with
// okay::device::Current() once #1465 is merged. Events (on_application_pause, on_low_memory, on_device_button) are posted
// with okay::device::Post by the host from IosLifecycle.hpp's actions.
//
// Sources, mirrored BY MEANING (app/IosServices.mm converts the named Apple constants):
//   UIDevice.batteryState (unknown, unplugged, charging, full) and batteryLevel (0..1, -1 unknown; needs
//   batteryMonitoringEnabled = YES), ProcessInfo.thermalState (nominal, fair, serious, critical),
//   ProcessInfo.lowPowerModeEnabled, NWPathMonitor's path (status satisfied; usesInterfaceType wifi / cellular),
//   NSLocale.preferredLanguages, UIApplication.idleTimerDisabled (keep the screen on).
// Haptics: UIImpactFeedbackGenerator (light, medium, heavy, soft, rigid; impactOccurredWithIntensity:) for short taps and
// Core Haptics (CHHapticEngine, a continuous event with intensity and sharpness for a duration) for longer buzzes.
//
// Written from Apple's documentation of the APIs above and the Human Interface Guidelines' "Playing haptics". No other
// project's code.
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace okay::ios {

enum class BatteryState : std::uint8_t { Unknown, Unplugged, Charging, Full };
enum class Thermal : std::uint8_t { Nominal, Fair, Serious, Critical };
enum class NetPath : std::uint8_t { Unknown, None, Wifi, Cellular, Wired, Other };

struct DeviceReport {
    BatteryState battery = BatteryState::Unknown;
    float batteryLevel = -1.0f;      // UIDevice.batteryLevel: 0..1, -1 = unknown (also in the simulator)
    Thermal thermal = Thermal::Nominal;
    bool lowPower = false;
    NetPath net = NetPath::Unknown;
    std::vector<std::string> languages;   // NSLocale.preferredLanguages: "en-US", "fr-FR", "pt-BR"
    bool paused = false;             // IosLifecycle: resigned active / background
};

/// "nominal", "fair", "serious", "critical".
inline const char* ThermalName(Thermal t) {
    switch (t) {
        case Thermal::Nominal: return "nominal";
        case Thermal::Fair: return "fair";
        case Thermal::Serious: return "serious";
        case Thermal::Critical: return "critical";
    }
    return "nominal";
}
/// A frame-rate cap for the thermal state, the engine's own policy following Apple's advice to reduce work at serious and
/// critical: 0 = no cap (the display's rate).
inline int FrameCapForThermal(Thermal t) {
    switch (t) {
        case Thermal::Serious: return 30;
        case Thermal::Critical: return 20;
        default: return 0;
    }
}
/// device::Status::connection: "none", "cellular", "wifi" or "unknown" (wired Ethernet on an iPad counts as wifi: a fast,
/// unmetered link, which is what games ask the connection for).
inline const char* ConnectionName(NetPath p) {
    switch (p) {
        case NetPath::None: return "none";
        case NetPath::Cellular: return "cellular";
        case NetPath::Wifi: case NetPath::Wired: return "wifi";
        default: return "unknown";
    }
}
/// device::Status::systemLanguage from the first preferred language: "en-US" and "pt-BR" stay as they are; iOS can add a
/// script part ("zh-Hans-CN", "sr-Latn-RS"), and then the region after the script is dropped ("zh-Hans").
inline std::string SystemLanguage(const std::vector<std::string>& langs) {
    if (langs.empty()) return std::string();
    const std::string& l = langs.front();
    std::vector<std::string> parts;
    std::string cur;
    for (char c : l) { if (c == '-' || c == '_') { parts.push_back(cur); cur.clear(); } else cur += c; }
    parts.push_back(cur);
    if (parts.size() >= 3 && parts[1].size() == 4) return parts[0] + "-" + parts[1];   // language-Script-Region
    if (parts.size() >= 2) return parts[0] + "-" + parts[1];
    return parts[0];
}

/// Write the report into a device::Status (or any struct with its field names).
template <class StatusT>
void FillStatus(StatusT& s, const DeviceReport& r) {
    s.fed = true;
    s.batteryLevel = (r.batteryLevel >= 0.0f && r.battery != BatteryState::Unknown) ? (r.batteryLevel > 1.0f ? 1.0f : r.batteryLevel) : -1.0f;
    s.charging = r.battery == BatteryState::Charging || r.battery == BatteryState::Full;
    s.connection = ConnectionName(r.net);
    s.systemLanguage = SystemLanguage(r.languages);
    s.appPaused = r.paused;
}

// ---- Haptics ---------------------------------------------------------------------------------------------------------

enum class ImpactStyle : std::uint8_t { Light, Medium, Heavy, Soft, Rigid };

/// What the host plays for one vibrate request: a single impact (UIImpactFeedbackGenerator) for a short tap, or a
/// continuous Core Haptics event for a longer buzz.
struct HapticPlan {
    bool continuous = false;
    ImpactStyle style = ImpactStyle::Medium;
    float intensity = 1.0f;    // 0..1 (impactOccurredWithIntensity:, or CHHapticEventParameterIDHapticIntensity)
    float sharpness = 0.5f;    // 0..1 (CHHapticEventParameterIDHapticSharpness)
    float seconds = 0.0f;      // continuous only
};
/// A vibrate request (`ms` long, `strength` 0..1) as a plan. Up to 60 ms is a tap; longer is a continuous event, capped at
/// 30 s (Core Haptics' limit for one continuous event). Out-of-range strengths are clamped; a zero request plays nothing
/// (intensity 0).
inline HapticPlan PlanHaptic(int ms, float strength) {
    HapticPlan p;
    if (!(strength >= 0.0f)) strength = 0.0f;
    if (strength > 1.0f) strength = 1.0f;
    p.intensity = ms > 0 ? strength : 0.0f;
    if (ms <= 60) {
        p.style = strength < 0.34f ? ImpactStyle::Light : strength < 0.67f ? ImpactStyle::Medium : ImpactStyle::Heavy;
        return p;
    }
    p.continuous = true;
    p.seconds = (ms > 30000 ? 30000 : ms) / 1000.0f;
    p.sharpness = 0.3f + 0.4f * strength;   // stronger buzzes feel crisper
    return p;
}

} // namespace okay::ios
