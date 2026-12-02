#pragma once
// Calls into the Android framework through JNI, from the game thread (AndroidJni.cpp; the phone services below from any thread). Every call returns a "did not work"
// value instead of throwing when the method is missing (an older Android) or a permission is not granted.
// okay::mobile::Services on Android (AndroidBackend.cpp, AndroidServices), hw's probe and DeviceStatus call these.
#include "okay/Platform/Mobile.hpp"
#include "okay/Platform/NativeHttp.hpp"   // ExResult, RequestOptions (HttpRequestEx)
#include <cstdint>
#include <jni.h>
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

// ---- Added with the phone services: secure storage, notifications, links (AndroidJni.cpp), HTTPS (AndroidHttp.cpp) ----
// These may run on any thread (a download worker, the account service's thread): each takes a ScopedEnv, which attaches the
// thread to the Java VM for the call and detaches it again when it was not attached before. Never on Android's UI thread
// (the network calls would throw NetworkOnMainThreadException there); the game thread is not the UI thread.

/// The calling thread's JNIEnv for this scope (null when there is no Java VM yet).
class ScopedEnv {
public:
    ScopedEnv();
    ~ScopedEnv();
    ScopedEnv(const ScopedEnv&) = delete;
    ScopedEnv& operator=(const ScopedEnv&) = delete;
    JNIEnv* get() const { return env_; }
private:
    JNIEnv* env_ = nullptr;
    bool attachedHere_ = false;
};
/// Remember the process's Java VM (InstallPlatformServices calls it on the game thread; the activity may be gone later).
void RememberVm();
/// Clear a pending Java exception. True when there was one; `what` gets "ClassName: message".
bool TakeException(JNIEnv* e, std::string* what = nullptr, std::string* className = nullptr);
/// A Java String from real UTF-8 (NewStringUTF wants modified UTF-8, which breaks emoji): new String(bytes, "UTF-8").
jstring JavaString(JNIEnv* e, const std::string& s);
/// A Java String as real UTF-8 (String.getBytes("UTF-8")).
std::string StringUtf8(JNIEnv* e, jstring s);
/// Java byte[] from bytes, and bytes from a Java byte[].
jbyteArray JavaBytes(JNIEnv* e, const std::string& bytes);
std::string BytesOf(JNIEnv* e, jbyteArray a);

/// okay::account::detail::PlatformSecretStore's functions: AES-256-GCM with a key that lives in the AndroidKeyStore
/// (KeyGenerator "AES" / "AndroidKeyStore", KeyGenParameterSpec PURPOSE_ENCRYPT | PURPOSE_DECRYPT, GCM, NoPadding; made on the
/// first save), Cipher "AES/GCM/NoPadding" with a 128-bit tag. The blob is "OKA1", the IV's length, the IV, the ciphertext.
bool KeystoreProtect(const std::string& plain, std::string& blob);
bool KeystoreUnprotect(const std::string& blob, std::string& plain);

/// NotificationManager.notify(tag = id, 0, ...) on its NotificationChannel (made when missing), Notification.Builder with the
/// app's icon, auto-cancel and a PendingIntent that opens the app the way its launcher icon does, carrying the id and payload.
bool PostNotification(const okay::mobile::Notification& n);
bool CancelNotification(const std::string& id);          // NotificationManager.cancel(tag = id, 0)
bool OpenUrl(const std::string& url);                    // startActivity(new Intent(ACTION_VIEW, Uri.parse(url)))
/// Hand a downloaded, checked .apk to the system installer (Android 10 / API 29 and newer): the file is copied into
/// MediaStore.Downloads ("Download/OkaySpace", MIME application/vnd.android.package-archive) through ContentResolver.insert and
/// openOutputStream, then ACTION_VIEW on that content:// URI with FLAG_GRANT_READ_URI_PERMISSION. No FileProvider (that is an
/// AndroidX class, and our APK has no Java code). Needs REQUEST_INSTALL_PACKAGES in the manifest (the OkaySpace app's build
/// only) and the person's "Install unknown apps" allowance, which the installer asks for. False before API 29 or on any failure.
bool InstallApk(const std::string& path);
/// The notification the activity was started from (its intent's extras), once: the extras are removed when read.
bool TakeLaunchNotification(std::string& id, std::string& payload);

/// okay::http::PlatformClient over java.net.URL / HttpURLConnection (HttpsURLConnection for https: the platform's
/// certificate checks, never turned off). AndroidHttp.cpp.
okay::http::ExResult HttpRequestEx(const std::string& method, const std::string& url, const std::vector<std::string>& headers,
                                   const std::string& body, const std::string& bodyFile, const std::string& outFile,
                                   const okay::http::RequestOptions& ro);

} // namespace okay::android::jni
