#pragma once
// Battery saving for phones and tablets (system "Mobile", feature map 37.10): picks the frame cap and the quality level from the
// battery, charging, low power mode, the device's heat and how long nobody touched the screen. Pure (no engine state); the player's
// frame pacing calls it once a frame on a phone or tablet (hw::IsMobile), so a desktop game is unchanged. Tested on Linux by
// tests/test_mobile.cpp.
//
// The rule (our own, written down here and in docs/platform/web_mobile.md "Battery"):
//   1. Start from the project's cap (PowerSettings::fpsCap: 30, 60 or 0 = the screen's rate) and the tier's quality level.
//   2. Low power mode on, or (lowerQualityOnBattery) not charging with a known battery under lowBatteryLevel: cap at 30 and, with
//      lowerQualityOnBattery, one quality step down.
//   3. (lowerQualityWhenHot) thermal Serious: one quality step down and cap at 30; Critical: quality Low and cap at 30.
//   4. (pauseRenderingWhenIdle) no input for idleSeconds while nothing asks to keep drawing: 1 frame a second until the next touch.
//   Steps 2 and 3 add up; quality never goes below 0 (Low). An unknown battery (-1) never triggers step 2.
#include "okay/Platform/Hardware.hpp"
#include "okay/Platform/MobileSettings.hpp"
#include <algorithm>
#include <string>

namespace okay::mobile {

struct PowerInputs {
    float batteryLevel = -1.0f;         ///< 0..1, -1 unknown (device::Status)
    bool charging = false;
    bool lowPowerMode = false;          ///< hw PowerInfo
    hw::ThermalState thermal = hw::ThermalState::Nominal;
    float secondsSinceInput = 0.0f;     ///< since the last touch, key or pad input
    bool keepDrawing = false;           ///< something on screen moves on its own (a cutscene, a video, a timer the player watches)
    int baseQuality = 1;                ///< the tier's level from Settings::tierQuality (0..2)
};

struct PowerDecision {
    int fpsCap = 60;                    ///< 0 = uncapped (the screen's rate), 1 = idle (one frame a second)
    int quality = 1;                    ///< 0 Low, 1 Medium, 2 High
    bool idle = false;
    std::string reason;                 ///< "on battery under 20%: 30 fps, quality -1" (for the log and the F3 overlay)
};

inline PowerDecision DecidePower(const PowerInputs& in, const PowerSettings& s) {
    PowerDecision d;
    d.fpsCap = (s.fpsCap == 30 || s.fpsCap == 60) ? s.fpsCap : 0;
    d.quality = std::clamp(in.baseQuality, 0, 2);
    auto capAt = [&](int c) { if (d.fpsCap == 0 || d.fpsCap > c) d.fpsCap = c; };
    auto note = [&](const std::string& r) { if (!d.reason.empty()) d.reason += "; "; d.reason += r; };
    const bool lowBattery = !in.charging && in.batteryLevel >= 0.0f && in.batteryLevel < s.lowBatteryLevel;
    if (in.lowPowerMode || (s.lowerQualityOnBattery && lowBattery)) {
        capAt(30);
        if (s.lowerQualityOnBattery) --d.quality;
        note(in.lowPowerMode ? "low power mode" : "battery low");
    }
    if (s.lowerQualityWhenHot) {
        if (in.thermal == hw::ThermalState::Critical) { capAt(30); d.quality = 0; note("device critically hot"); }
        else if (in.thermal == hw::ThermalState::Serious) { capAt(30); --d.quality; note("device hot"); }
    }
    d.quality = std::max(0, d.quality);
    if (s.pauseRenderingWhenIdle && !in.keepDrawing && in.secondsSinceInput >= s.idleSeconds) {
        d.fpsCap = 1; d.idle = true; note("idle");
    }
    if (d.reason.empty()) d.reason = "normal";
    return d;
}

} // namespace okay::mobile
