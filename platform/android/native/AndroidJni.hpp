#pragma once
// Calls into the Android framework through JNI, from the game thread (AndroidJni.cpp). Every call returns a "did not work"
// value instead of throwing when the method is missing (an older Android) or a permission is not granted.
// TODO(mobile-core): these are what the shared Mobile API (vibrate, permissions, device info, battery) calls on Android once
// that interface lands; until then the backend and the runtime call them directly.
#include <string>
#include <vector>

namespace okay::android::jni {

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

} // namespace okay::android::jni
