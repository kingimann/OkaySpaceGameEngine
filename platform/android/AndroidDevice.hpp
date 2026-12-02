#pragma once
// What the Android backend tells the game about the device, as pure functions (tested on Linux): the network kind and battery
// level in the form okay/Core/DeviceStatus.hpp keeps them, the safe area (the display cutout and system bars) as fractions of the
// screen for UI Safe Area containers (okay::UISafeInsets()), the screen's turn as okay::mobile::Orientation, and the
// thermal status as hw::ThermalState. The lifecycle's script events (on_application_pause, on_low_memory) are posted by
// okay::mobile::OnPlatformEvent from the platform's App* events, not here.
// Written by us from Google's documentation of BatteryManager (EXTRA_LEVEL / EXTRA_SCALE), ConnectivityManager /
// NetworkCapabilities (TRANSPORT_WIFI, TRANSPORT_CELLULAR) and WindowInsets / DisplayCutout (safe insets in pixels).
#include "okay/Platform/Hardware.hpp"
#include "okay/Platform/Mobile.hpp"

namespace okay::android {

/// 0 none, 1 Wi-Fi (or Ethernet), 2 cellular, anything else unknown: DeviceStatus's connection words.
inline const char* ConnectionName(int kind) {
    switch (kind) { case 0: return "none"; case 1: return "wifi"; case 2: return "cellular"; default: return "unknown"; }
}
/// BatteryManager level / scale as 0..1 (-1 when the system did not say).
inline float BatteryFraction(int level, int scale) {
    if (level < 0 || scale <= 0) return -1.0f;
    const float f = (float)level / (float)scale;
    return f > 1.0f ? 1.0f : f;
}

struct SafeArea { float left = 0, top = 0, right = 0, bottom = 0; };
/// Insets in pixels to fractions of the screen (each clamped to half of it).
inline SafeArea SafeAreaFractions(int screenW, int screenH, int left, int top, int right, int bottom) {
    SafeArea s;
    if (screenW <= 0 || screenH <= 0) return s;
    auto f = [](int v, int ext) { float x = v <= 0 ? 0.0f : (float)v / (float)ext; return x > 0.5f ? 0.5f : x; };
    s.left = f(left, screenW); s.right = f(right, screenW); s.top = f(top, screenH); s.bottom = f(bottom, screenH);
    return s;
}

/// Display.getRotation (Surface.ROTATION_0/90/180/270 = 0..3) on a device whose natural orientation is portrait (a phone) or
/// landscape (most tablets) -> how the picture is held now.
inline mobile::Orientation OrientationFromRotation(int rotation, bool naturalPortrait) {
    rotation &= 3;
    if (naturalPortrait) {
        static const mobile::Orientation k[4] = {mobile::Orientation::Portrait, mobile::Orientation::LandscapeLeft,
                                                 mobile::Orientation::PortraitUpsideDown, mobile::Orientation::LandscapeRight};
        return k[rotation];
    }
    static const mobile::Orientation k[4] = {mobile::Orientation::LandscapeLeft, mobile::Orientation::PortraitUpsideDown,
                                             mobile::Orientation::LandscapeRight, mobile::Orientation::Portrait};
    return k[rotation];
}

/// PowerManager.getCurrentThermalStatus (THERMAL_STATUS_NONE 0 .. SHUTDOWN 6) -> the engine's four steps (Hardware.hpp's rule).
inline hw::ThermalState ThermalFromStatus(int status) {
    if (status <= 1) return hw::ThermalState::Nominal;
    if (status == 2) return hw::ThermalState::Fair;
    if (status == 3) return hw::ThermalState::Serious;
    return hw::ThermalState::Critical;
}

/// The allowed orientations (okay::mobile::OrientationBits) -> ActivityInfo.SCREEN_ORIENTATION_* for Activity.setRequestedOrientation.
inline int ScreenOrientationFor(std::uint32_t mask) {
    namespace m = mobile;
    mask &= m::kOrientAll;
    if (mask == m::kOrientPortrait) return 1;                                     // SCREEN_ORIENTATION_PORTRAIT
    if (mask == m::kOrientLandscapeLeft) return 0;                                // LANDSCAPE
    if (mask == m::kOrientLandscapeRight) return 8;                               // REVERSE_LANDSCAPE
    if (mask == m::kOrientPortraitUpsideDown) return 9;                           // REVERSE_PORTRAIT
    if (mask == m::kOrientLandscape) return 6;                                    // SENSOR_LANDSCAPE
    if (mask == (m::kOrientPortrait | m::kOrientPortraitUpsideDown)) return 7;    // SENSOR_PORTRAIT
    if (mask == m::kOrientAll) return 10;                                         // FULL_SENSOR
    if (mask == m::kOrientSensor) return 2;                                       // USER (the phone's own rotation rule)
    return -1;                                                                    // UNSPECIFIED
}

/// The form factor from the screen's smallest width in dp (Configuration.smallestScreenWidthDp): 600 and up is a tablet.
/// Screen pixels per dp (a density-independent pixel: 1/160 inch, the unit Android lays out in) for AConfiguration_getDensity's
/// dots per inch. 0 (ACONFIGURATION_DENSITY_DEFAULT), 0xfffe (ANY), 0xffff (NONE) and nonsense count as 160: one pixel per dp.
inline float DpScale(int density) { return density > 0 && density < 0xfffe ? (float)density / 160.0f : 1.0f; }
/// The window in dp for a screen of `pw` x `ph` pixels: the size the OkaySpace app lays out and takes touches in (its frame is
/// drawn at the pixels, so the UI is the same size on every phone and sharp). Rounded to the nearest dp, at least 1.
inline void DpWindowSize(int pw, int ph, int density, int& w, int& h) {
    const float s = DpScale(density);
    w = (int)((float)pw / s + 0.5f); h = (int)((float)ph / s + 0.5f);
    if (w < 1) w = 1;
    if (h < 1) h = 1;
}

inline hw::FormFactor FormFactorFor(int smallestWidthDp) { return smallestWidthDp >= 600 ? hw::FormFactor::Tablet : hw::FormFactor::Phone; }

} // namespace okay::android
