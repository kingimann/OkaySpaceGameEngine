#pragma once
// What the Android backend tells the game about the device, as pure functions (tested on Linux): the lifecycle events as
// the script events of okay/Scene/SceneDeviceEvents.hpp (on_application_pause(paused), on_low_memory(), on_device_button),
// the network kind and battery level in the form okay/Core/DeviceStatus.hpp keeps them, and the safe area (the display
// cutout and system bars) as fractions of the screen for UI Safe Area containers (okay::UISafeInsets()).
// DeviceStatus.hpp and SceneDeviceEvents.hpp come from Claude 2's device-simulator work (PR #1465); AndroidBackend.cpp
// feeds them when they are in the build (__has_include) and leaves them alone otherwise.
// Written by us from Google's documentation of BatteryManager (EXTRA_LEVEL / EXTRA_SCALE), ConnectivityManager /
// NetworkCapabilities (TRANSPORT_WIFI, TRANSPORT_CELLULAR) and WindowInsets / DisplayCutout (safe insets in pixels).
#include "AndroidLifecycle.hpp"

namespace okay::android {

/// The script event a lifecycle event raises (null: none).
inline const char* DeviceEventName(MobileEvent e) {
    switch (e) {
    case MobileEvent::AppWillSuspend: case MobileEvent::AppResumed: return "on_application_pause";
    case MobileEvent::LowMemory: return "on_low_memory";
    default: return nullptr;
    }
}
inline const char* DeviceEventArg(MobileEvent e) {
    switch (e) {
    case MobileEvent::AppWillSuspend: return "true";
    case MobileEvent::AppResumed: return "false";
    default: return "";
    }
}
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

} // namespace okay::android
