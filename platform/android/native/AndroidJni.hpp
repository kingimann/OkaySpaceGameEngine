#pragma once
// Calls into the Android framework through JNI, from the game thread (AndroidJni.cpp). Every call returns a "did not work"
// value instead of throwing when the method is missing (an older Android) or a permission is not granted.
// okay::mobile::Services on Android (AndroidBackend.cpp, AndroidServices), hw's probe and DeviceStatus call these.
#include "okay/Platform/Mobile.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace okay::android::jni {

using mobile_orientation_t = okay::mobile::Orientation;

bool Vibrate(int milliseconds);                         // needs the VIBRATE permission in the manifest
/// 0..1 and whether it is charging; -1 when the system did not say.
float Battery(bool* charging);
/// 0 none, 1 Wi-Fi / Ethernet, 2 cellular, -1 unknown (needs ACCESS_NETWORK_STATE).
int Connection();
/// The safe-area insets in window pixels: the display cutout where Android 9+ reports one, else the system bars.
bool WindowInsetsPx(int& left, int& top, int& right, int& bottom);
bool HasPermission(const std::string& fullName);       // "android.permission.CAMERA"
void RequestPermissions(const std::vector<std::string>& fullNames);   // the system asks the person; the answer is read later with HasPermission
/// A game controller's name and USB vendor / product ids (InputDevice.getDevice(id): getName, getVendorId, getProductId;
/// the ids need API 19). False when Android does not know the device.
bool PadInfo(int deviceId, std::string& name, int& vendor, int& product);
std::string DeviceModel();                              // android.os.Build.MODEL
int SdkLevel();                                         // android.os.Build.VERSION.SDK_INT
void Detach();                                          // the game thread is ending
// ---- Added with the shared mobile layer (okay::mobile::Services, hw's probe, Paths) ----
bool VibratePattern(const std::vector<int>& onOffMs);  // Vibrator.vibrate(long[] {0, on, off, on, ...}, -1)
void CancelVibration();                                 // Vibrator.cancel()
bool ShouldShowRationale(const std::string& fullName);  // Activity.shouldShowRequestPermissionRationale (API 23)
bool SetRequestedOrientation(int screenOrientation);    // Activity.setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_*)
bool OpenAppSettings();                                 // Settings.ACTION_APPLICATION_DETAILS_SETTINGS for this package
bool ShareText(const std::string& text, const std::string& subject);   // ACTION_SEND text/plain through Intent.createChooser
std::string UnicodeChar(int keyCode, int metaState);    // new KeyEvent(ACTION_DOWN, code).getUnicodeChar(meta) as UTF-8 ("" = none)
mobile_orientation_t CurrentOrientation();              // Display.getRotation and the natural orientation -> okay::mobile::Orientation
int ThermalStatus();                                    // PowerManager.getCurrentThermalStatus (API 29; 0 before)
bool PowerSaveMode();                                   // PowerManager.isPowerSaveMode
std::string CacheDir();                                 // Context.getCacheDir()
std::string Manufacturer();                             // android.os.Build.MANUFACTURER
std::uint64_t TotalMemoryBytes();                       // ActivityManager.MemoryInfo.totalMem (0 = unknown)

} // namespace okay::android::jni
