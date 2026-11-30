#pragma once
// What the iPhone reports besides input, in the engine's one place for each fact, and the haptics a vibration request plays.
// Pure C++ (no Apple headers), compiled and tested on Linux.
//
//   battery level, charging, network, language   okay::device::Status (Core/DeviceStatus.hpp): FillStatus
//   thermal state, Low Power Mode                 okay::hw::PowerInfo through hw::SetPower: ToPower
//   device model, screen, notch, GPU, RAM, cores  okay::hw::Snapshot through the platform probe (hw::SetPlatformProbe): FillSnapshot
// The paused flag (Status::appPaused) is NOT set here: mobile::OnPlatformEvent sets it from the lifecycle events. The frame rate
// and quality under heat and low battery are the shared rule (mobile::DecidePower), not ours.
//
// Sources, mirrored BY MEANING (app/IosServices.mm converts the named Apple constants): UIDevice.batteryState (unknown,
// unplugged, charging, full) and batteryLevel (0..1, -1 unknown; needs batteryMonitoringEnabled = YES),
// ProcessInfo.thermalState (nominal, fair, serious, critical) and lowPowerModeEnabled, NWPathMonitor's path (satisfied;
// usesInterfaceType wifi / cellular / wiredEthernet), NSLocale.preferredLanguages, UIDevice.userInterfaceIdiom, uname()'s
// machine ("iPhone16,1"), UIScreen.nativeBounds, MTLDevice.name, ProcessInfo.physicalMemory / activeProcessorCount.
// Haptics: UIImpactFeedbackGenerator (light, medium, heavy; impactOccurredWithIntensity:) for short taps and Core Haptics
// (CHHapticEngine, continuous events with intensity and sharpness at a relative time) for longer ones and patterns.
//
// Written from Apple's documentation of the APIs above and the Human Interface Guidelines' "Playing haptics".
#include "okay/Core/DeviceStatus.hpp"
#include "okay/Platform/Hardware.hpp"
#include "okay/Platform/Mobile.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace okay::ios {

enum class BatteryState : std::uint8_t { Unknown, Unplugged, Charging, Full };
enum class NetPath : std::uint8_t { Unknown, None, Wifi, Cellular, Wired, Other };

struct DeviceReport {
    BatteryState battery = BatteryState::Unknown;
    float batteryLevel = -1.0f;      // UIDevice.batteryLevel: 0..1, -1 = unknown (also in the simulator)
    hw::ThermalState thermal = hw::ThermalState::Nominal;
    bool lowPower = false;
    NetPath net = NetPath::Unknown;
    std::vector<std::string> languages;   // NSLocale.preferredLanguages: "en-US", "zh-Hans-CN"
};

/// device::Status::connection: "none", "cellular", "wifi" or "unknown" (wired Ethernet on an iPad counts as wifi: a fast,
/// unmetered link, which is what a game asks the connection for).
inline const char* ConnectionName(NetPath p) {
    switch (p) {
        case NetPath::None: return "none";
        case NetPath::Cellular: return "cellular";
        case NetPath::Wifi: case NetPath::Wired: return "wifi";
        default: return "unknown";
    }
}
/// device::Status::systemLanguage from the first preferred language: "en-US" and "pt-BR" stay as they are; iOS may add a
/// script part ("zh-Hans-CN", "sr-Latn-RS"), and then the region after the script is dropped ("zh-Hans").
inline std::string SystemLanguage(const std::vector<std::string>& langs) {
    if (langs.empty()) return std::string();
    std::vector<std::string> parts;
    std::string cur;
    for (char c : langs.front()) { if (c == '-' || c == '_') { parts.push_back(cur); cur.clear(); } else cur += c; }
    parts.push_back(cur);
    if (parts.size() >= 3 && parts[1].size() == 4) return parts[0] + "-" + parts[1];
    if (parts.size() >= 2) return parts[0] + "-" + parts[1];
    return parts[0];
}

/// Battery, charging, network and language into the device status (`fed` set). Leaves appPaused, location and the rest alone.
inline void FillStatus(device::Status& s, const DeviceReport& r) {
    s.fed = true;
    s.batteryLevel = (r.batteryLevel >= 0.0f && r.battery != BatteryState::Unknown) ? (r.batteryLevel > 1.0f ? 1.0f : r.batteryLevel) : -1.0f;
    s.charging = r.battery == BatteryState::Charging || r.battery == BatteryState::Full;
    s.connection = ConnectionName(r.net);
    s.systemLanguage = SystemLanguage(r.languages);
}
inline hw::PowerInfo ToPower(const DeviceReport& r) { hw::PowerInfo p; p.thermal = r.thermal; p.lowPowerMode = r.lowPower; return p; }

/// What the platform probe learns from UIKit, Metal and Foundation.
struct DeviceFacts {
    bool pad = false;                 // UIUserInterfaceIdiomPad
    std::string machine;              // uname: "iPhone16,1"
    int nativeW = 0, nativeH = 0;     // UIScreen.nativeBounds (pixels, portrait)
    bool notch = false;               // a top safe-area inset taller than a plain status bar (more than 24 points)
    std::string gpuName;              // MTLDevice.name ("Apple A17 Pro GPU")
    std::uint64_t ramBytes = 0;       // ProcessInfo.physicalMemory
    int cores = 0;                    // ProcessInfo.activeProcessorCount
    std::string osVersion;            // UIDevice.systemVersion
};
/// The snapshot's device, memory, core and OS facts from them (the platform probe calls this).
inline void FillSnapshot(hw::Snapshot& s, const DeviceFacts& f) {
    s.device.form = f.pad ? hw::FormFactor::Tablet : hw::FormFactor::Phone;
    s.device.manufacturer = "Apple";
    s.device.model = f.machine;
    s.device.screenW = f.nativeW < f.nativeH ? f.nativeW : f.nativeH;   // natural orientation: portrait
    s.device.screenH = f.nativeW < f.nativeH ? f.nativeH : f.nativeW;
    s.device.notch = f.notch;
    s.device.gpuClass = hw::GpuClassFromName(f.gpuName);
    if (f.ramBytes) s.memory.totalBytes = f.ramBytes;
    if (f.cores > 0) s.cpu.logicalThreads = f.cores;
    s.cpu.arch = s.cpu.nativeArch = "arm64";
    s.os.family = "iOS";
    s.os.name = "iOS " + f.osVersion;
    s.os.version = f.osVersion;
    s.os.is64Bit = true;
}

// ---- Haptics ---------------------------------------------------------------------------------------------------------
enum class ImpactStyle : std::uint8_t { Light, Medium, Heavy };

/// One haptic the host plays: a single impact (UIImpactFeedbackGenerator) for a short tap, or a continuous Core Haptics event,
/// starting `atMs` after the request.
struct HapticPlan {
    int atMs = 0;
    bool continuous = false;
    ImpactStyle style = ImpactStyle::Medium;
    float intensity = 1.0f;    // 0..1 (impactOccurredWithIntensity:, or CHHapticEventParameterIDHapticIntensity)
    float sharpness = 0.5f;    // 0..1 (CHHapticEventParameterIDHapticSharpness)
    float seconds = 0.0f;      // continuous only
};
/// One "on" step of `ms` at `strength` (0..1). Up to 60 ms is a tap; longer is a continuous event (the vibration rules
/// already cut a pattern at mobile::kMaxVibrationMs).
inline HapticPlan PlanHaptic(int atMs, int ms, float strength) {
    HapticPlan p;
    p.atMs = atMs;
    if (!(strength >= 0.0f)) strength = 0.0f;
    if (strength > 1.0f) strength = 1.0f;
    p.intensity = strength;
    if (ms <= 60) { p.style = strength < 0.34f ? ImpactStyle::Light : strength < 0.67f ? ImpactStyle::Medium : ImpactStyle::Heavy; return p; }
    p.continuous = true;
    p.seconds = ms / 1000.0f;
    p.sharpness = 0.3f + 0.4f * strength;   // stronger buzzes feel crisper
    return p;
}
/// A vibration (on, off, on ... ms; mobile::MakeVibration cleaned it) as the haptics to play: one per "on" step longer than 0.
inline std::vector<HapticPlan> PlanVibration(const mobile::Vibration& v) {
    std::vector<HapticPlan> out;
    if (v.strength <= 0.0f) return out;
    int t = 0;
    for (std::size_t i = 0; i < v.pattern.size(); ++i) {
        const int ms = v.pattern[i];
        if (i % 2 == 0 && ms > 0) out.push_back(PlanHaptic(t, ms, v.strength));
        t += ms;
    }
    return out;
}

} // namespace okay::ios
