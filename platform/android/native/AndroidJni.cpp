// The JNI calls of AndroidJni.hpp. Written by us from the JNI specification (JavaVM AttachCurrentThread, FindClass,
// GetMethodID, Call*Method, ExceptionCheck / ExceptionClear) and Google's reference for the framework classes it calls:
// Context.getSystemService / registerReceiver / checkSelfPermission, Vibrator.vibrate(long), Intent.getIntExtra with
// BatteryManager.EXTRA_LEVEL / EXTRA_SCALE / EXTRA_STATUS, ConnectivityManager.getActiveNetwork / getNetworkCapabilities,
// NetworkCapabilities.hasTransport, Activity.getWindow / Window.getDecorView / View.getRootWindowInsets,
// WindowInsets.getDisplayCutout / getSystemWindowInset*, DisplayCutout.getSafeInset*, Activity.requestPermissions,
// android.os.Build.MODEL and Build.VERSION.SDK_INT. The phone services at the end were written from the JNI specification
// (GetEnv / AttachCurrentThread / DetachCurrentThread, NewByteArray, ExceptionOccurred) and Google's reference for
// java.security.KeyStore ("AndroidKeyStore" provider, load, getKey), android.security.keystore.KeyGenParameterSpec.Builder
// (PURPOSE_ENCRYPT / PURPOSE_DECRYPT, setBlockModes, setEncryptionPaddings, setKeySize), javax.crypto.KeyGenerator,
// javax.crypto.Cipher ("AES/GCM/NoPadding", init, updateAAD, doFinal, getIV), javax.crypto.spec.GCMParameterSpec,
// android.app.NotificationManager / NotificationChannel / Notification.Builder / PendingIntent.getActivity (FLAG_IMMUTABLE,
// FLAG_UPDATE_CURRENT), PackageManager.getLaunchIntentForPackage, Intent.putExtra / getStringExtra / removeExtra,
// Intent.ACTION_VIEW and Uri.parse. No cipher of our own (CLAUDE.md rule 18): the AndroidKeyStore does the encrypting. Android only.
#include "AndroidJni.hpp"
#include "AndroidApp.hpp"
#include "../AndroidDevice.hpp"
#include "okay/Core/StringId.hpp"   // StringId::HashOf (a notification's request code)
#include <atomic>
#include <cstdio>
#include <vector>
#include <jni.h>

namespace okay::android::jni {
namespace {

std::atomic<JavaVM*> g_vm{nullptr};
JavaVM* Vm() {
    if (JavaVM* vm = g_vm.load()) return vm;
    ANativeActivity* a = TheApp().activity;
    return a ? a->vm : nullptr;
}

// The game thread's JNIEnv: attached on first use and kept attached (the game thread lives as long as the app). Asked of the VM
// each time (GetEnv is cheap), so a ScopedEnv that detached a worker thread never leaves a stale pointer behind.
JNIEnv* Env() {
    JavaVM* vm = Vm();
    if (!vm) return nullptr;
    JNIEnv* env = nullptr;
    if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK) return env;
    if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK) return nullptr;
    return env;
}
bool Clear(JNIEnv* e) { if (e->ExceptionCheck()) { e->ExceptionClear(); return true; } return false; }
jobject Activity() { return TheApp().activity ? TheApp().activity->clazz : nullptr; }

// Context.getSystemService(name) (a local reference, or null).
jobject Service(JNIEnv* e, const char* name) {
    jobject act = Activity();
    if (!act) return nullptr;
    jclass cls = e->GetObjectClass(act);
    jmethodID m = e->GetMethodID(cls, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;");
    jobject svc = nullptr;
    if (m && !Clear(e)) {
        jstring n = e->NewStringUTF(name);
        svc = e->CallObjectMethod(act, m, n);
        e->DeleteLocalRef(n);
        if (Clear(e)) svc = nullptr;
    } else Clear(e);
    e->DeleteLocalRef(cls);
    return svc;
}

int StaticInt(JNIEnv* e, const char* cls, const char* field) {
    jclass c = e->FindClass(cls);
    if (!c || Clear(e)) return -1;
    jfieldID f = e->GetStaticFieldID(c, field, "I");
    int v = -1;
    if (f && !Clear(e)) v = e->GetStaticIntField(c, f);
    Clear(e);
    e->DeleteLocalRef(c);
    return v;
}

} // namespace

bool Vibrate(int ms) {
    JNIEnv* e = Env();
    if (!e || ms <= 0) return false;
    jobject v = Service(e, "vibrator");
    if (!v) return false;
    jclass cls = e->GetObjectClass(v);
    jmethodID m = e->GetMethodID(cls, "vibrate", "(J)V");   // deprecated in API 26 but present on every version
    bool ok = false;
    if (m && !Clear(e)) { e->CallVoidMethod(v, m, (jlong)ms); ok = !Clear(e); } else Clear(e);
    e->DeleteLocalRef(cls);
    e->DeleteLocalRef(v);
    return ok;
}

float Battery(bool* charging) {
    if (charging) *charging = false;
    JNIEnv* e = Env();
    jobject act = Activity();
    if (!e || !act) return -1.0f;
    // registerReceiver(null, new IntentFilter(ACTION_BATTERY_CHANGED)) returns the last (sticky) battery intent.
    jclass fcls = e->FindClass("android/content/IntentFilter");
    if (!fcls || Clear(e)) return -1.0f;
    jmethodID fctor = e->GetMethodID(fcls, "<init>", "(Ljava/lang/String;)V");
    jstring action = e->NewStringUTF("android.intent.action.BATTERY_CHANGED");
    jobject filter = fctor ? e->NewObject(fcls, fctor, action) : nullptr;
    Clear(e);
    float out = -1.0f;
    if (filter) {
        jclass acls = e->GetObjectClass(act);
        jmethodID reg = e->GetMethodID(acls, "registerReceiver", "(Landroid/content/BroadcastReceiver;Landroid/content/IntentFilter;)Landroid/content/Intent;");
        jobject intent = (reg && !Clear(e)) ? e->CallObjectMethod(act, reg, nullptr, filter) : nullptr;
        if (Clear(e)) intent = nullptr;
        if (intent) {
            jclass icls = e->GetObjectClass(intent);
            jmethodID get = e->GetMethodID(icls, "getIntExtra", "(Ljava/lang/String;I)I");
            auto extra = [&](const char* k) { jstring s = e->NewStringUTF(k); int v = e->CallIntMethod(intent, get, s, -1); e->DeleteLocalRef(s); if (Clear(e)) v = -1; return v; };
            if (get && !Clear(e)) {
                const int level = extra("level"), scale = extra("scale"), status = extra("status");
                if (level >= 0 && scale > 0) out = (float)level / (float)scale;
                if (charging) *charging = status == 2 || status == 5;   // BATTERY_STATUS_CHARGING / FULL
            }
            e->DeleteLocalRef(icls);
            e->DeleteLocalRef(intent);
        }
        e->DeleteLocalRef(acls);
        e->DeleteLocalRef(filter);
    }
    e->DeleteLocalRef(action);
    e->DeleteLocalRef(fcls);
    return out;
}

int Connection() {
    JNIEnv* e = Env();
    if (!e || SdkLevel() < 23) return -1;
    jobject cm = Service(e, "connectivity");
    if (!cm) return -1;
    int kind = -1;
    jclass cls = e->GetObjectClass(cm);
    jmethodID active = e->GetMethodID(cls, "getActiveNetwork", "()Landroid/net/Network;");
    jmethodID caps = e->GetMethodID(cls, "getNetworkCapabilities", "(Landroid/net/Network;)Landroid/net/NetworkCapabilities;");
    if (active && caps && !Clear(e)) {
        jobject net = e->CallObjectMethod(cm, active);
        if (Clear(e)) net = nullptr;
        if (!net) kind = 0;
        else {
            jobject nc = e->CallObjectMethod(cm, caps, net);
            if (Clear(e)) nc = nullptr;
            if (nc) {
                jclass ncls = e->GetObjectClass(nc);
                jmethodID has = e->GetMethodID(ncls, "hasTransport", "(I)Z");
                if (has && !Clear(e)) {
                    if (e->CallBooleanMethod(nc, has, 1) || e->CallBooleanMethod(nc, has, 3)) kind = 1;   // TRANSPORT_WIFI, TRANSPORT_ETHERNET
                    else if (e->CallBooleanMethod(nc, has, 0)) kind = 2;                              // TRANSPORT_CELLULAR
                    Clear(e);
                }
                e->DeleteLocalRef(ncls);
                e->DeleteLocalRef(nc);
            }
            e->DeleteLocalRef(net);
        }
    } else Clear(e);
    e->DeleteLocalRef(cls);
    e->DeleteLocalRef(cm);
    return kind;
}

bool WindowInsetsPx(int& l, int& t, int& r, int& b) {
    l = t = r = b = 0;
    JNIEnv* e = Env();
    jobject act = Activity();
    if (!e || !act || SdkLevel() < 23) return false;
    bool ok = false;
    jclass acls = e->GetObjectClass(act);
    jmethodID getWindow = e->GetMethodID(acls, "getWindow", "()Landroid/view/Window;");
    jobject win = (getWindow && !Clear(e)) ? e->CallObjectMethod(act, getWindow) : nullptr;
    if (Clear(e)) win = nullptr;
    if (win) {
        jclass wcls = e->GetObjectClass(win);
        jmethodID decor = e->GetMethodID(wcls, "getDecorView", "()Landroid/view/View;");
        jobject view = (decor && !Clear(e)) ? e->CallObjectMethod(win, decor) : nullptr;
        if (Clear(e)) view = nullptr;
        if (view) {
            jclass vcls = e->GetObjectClass(view);
            jmethodID root = e->GetMethodID(vcls, "getRootWindowInsets", "()Landroid/view/WindowInsets;");
            jobject ins = (root && !Clear(e)) ? e->CallObjectMethod(view, root) : nullptr;
            if (Clear(e)) ins = nullptr;
            if (ins) {
                jclass icls = e->GetObjectClass(ins);
                auto getInt = [&](jobject o, jclass c, const char* name) {
                    jmethodID m = e->GetMethodID(c, name, "()I");
                    int v = 0;
                    if (m && !Clear(e)) { v = e->CallIntMethod(o, m); if (Clear(e)) v = 0; } else Clear(e);
                    return v;
                };
                // The system bars (status bar, navigation bar) first.
                l = getInt(ins, icls, "getSystemWindowInsetLeft"); t = getInt(ins, icls, "getSystemWindowInsetTop");
                r = getInt(ins, icls, "getSystemWindowInsetRight"); b = getInt(ins, icls, "getSystemWindowInsetBottom");
                ok = true;
                if (SdkLevel() >= 28) {   // the display cutout (a notch or a camera hole), when larger
                    jmethodID cut = e->GetMethodID(icls, "getDisplayCutout", "()Landroid/view/DisplayCutout;");
                    jobject dc = (cut && !Clear(e)) ? e->CallObjectMethod(ins, cut) : nullptr;
                    if (Clear(e)) dc = nullptr;
                    if (dc) {
                        jclass dcls = e->GetObjectClass(dc);
                        const int cl = getInt(dc, dcls, "getSafeInsetLeft"), ct = getInt(dc, dcls, "getSafeInsetTop");
                        const int cr = getInt(dc, dcls, "getSafeInsetRight"), cb = getInt(dc, dcls, "getSafeInsetBottom");
                        if (cl > l) l = cl;
                        if (ct > t) t = ct;
                        if (cr > r) r = cr;
                        if (cb > b) b = cb;
                        e->DeleteLocalRef(dcls);
                        e->DeleteLocalRef(dc);
                    }
                }
                e->DeleteLocalRef(icls);
                e->DeleteLocalRef(ins);
            }
            e->DeleteLocalRef(vcls);
            e->DeleteLocalRef(view);
        }
        e->DeleteLocalRef(wcls);
        e->DeleteLocalRef(win);
    }
    e->DeleteLocalRef(acls);
    return ok;
}

bool HasPermission(const std::string& name) {
    JNIEnv* e = Env();
    jobject act = Activity();
    if (!e || !act) return false;
    if (SdkLevel() < 23) return true;   // before Android 6 every manifest permission is granted at install
    jclass cls = e->GetObjectClass(act);
    jmethodID m = e->GetMethodID(cls, "checkSelfPermission", "(Ljava/lang/String;)I");
    bool granted = false;
    if (m && !Clear(e)) {
        jstring s = e->NewStringUTF(name.c_str());
        granted = e->CallIntMethod(act, m, s) == 0;   // PERMISSION_GRANTED
        if (Clear(e)) granted = false;
        e->DeleteLocalRef(s);
    } else Clear(e);
    e->DeleteLocalRef(cls);
    return granted;
}

void RequestPermissions(const std::vector<std::string>& names) {
    JNIEnv* e = Env();
    jobject act = Activity();
    if (!e || !act || names.empty() || SdkLevel() < 23) return;
    jclass str = e->FindClass("java/lang/String");
    if (!str || Clear(e)) return;
    jobjectArray arr = e->NewObjectArray((jsize)names.size(), str, nullptr);
    for (size_t i = 0; i < names.size(); ++i) {
        jstring s = e->NewStringUTF(names[i].c_str());
        e->SetObjectArrayElement(arr, (jsize)i, s);
        e->DeleteLocalRef(s);
    }
    jclass cls = e->GetObjectClass(act);
    jmethodID m = e->GetMethodID(cls, "requestPermissions", "([Ljava/lang/String;I)V");
    if (m && !Clear(e)) { e->CallVoidMethod(act, m, arr, 7071); Clear(e); } else Clear(e);
    e->DeleteLocalRef(cls);
    e->DeleteLocalRef(arr);
    e->DeleteLocalRef(str);
}

bool PadInfo(int deviceId, std::string& name, int& vendor, int& product) {
    vendor = product = 0;
    JNIEnv* e = Env();
    if (!e) return false;
    jclass c = e->FindClass("android/view/InputDevice");
    if (!c || Clear(e)) return false;
    bool ok = false;
    jmethodID get = e->GetStaticMethodID(c, "getDevice", "(I)Landroid/view/InputDevice;");
    jobject dev = (get && !Clear(e)) ? e->CallStaticObjectMethod(c, get, (jint)deviceId) : nullptr;
    if (Clear(e)) dev = nullptr;
    if (dev) {
        jmethodID gn = e->GetMethodID(c, "getName", "()Ljava/lang/String;");
        jmethodID gv = e->GetMethodID(c, "getVendorId", "()I");
        jmethodID gp = e->GetMethodID(c, "getProductId", "()I");
        Clear(e);
        if (gn) {
            jstring s = (jstring)e->CallObjectMethod(dev, gn);
            if (s && !Clear(e)) { const char* u = e->GetStringUTFChars(s, nullptr); if (u) { name = u; e->ReleaseStringUTFChars(s, u); } e->DeleteLocalRef(s); }
            Clear(e);
        }
        if (gv) { vendor = e->CallIntMethod(dev, gv); if (Clear(e)) vendor = 0; }
        if (gp) { product = e->CallIntMethod(dev, gp); if (Clear(e)) product = 0; }
        ok = true;
        e->DeleteLocalRef(dev);
    }
    e->DeleteLocalRef(c);
    return ok;
}

std::string DeviceModel() {
    JNIEnv* e = Env();
    if (!e) return std::string();
    jclass c = e->FindClass("android/os/Build");
    if (!c || Clear(e)) return std::string();
    std::string out;
    jfieldID f = e->GetStaticFieldID(c, "MODEL", "Ljava/lang/String;");
    if (f && !Clear(e)) {
        jstring s = (jstring)e->GetStaticObjectField(c, f);
        if (s && !Clear(e)) { const char* u = e->GetStringUTFChars(s, nullptr); if (u) { out = u; e->ReleaseStringUTFChars(s, u); } e->DeleteLocalRef(s); }
    }
    Clear(e);
    e->DeleteLocalRef(c);
    return out;
}

int SdkLevel() {
    static int level = 0;
    if (level) return level;
    if (TheApp().activity) level = TheApp().activity->sdkVersion;
    if (!level) { JNIEnv* e = Env(); if (e) level = StaticInt(e, "android/os/Build$VERSION", "SDK_INT"); }
    return level;
}

// ---- Added with the shared mobile layer ----
namespace {
std::string ToUtf8(JNIEnv* e, jstring s) {
    std::string out;
    if (!s) return out;
    if (const char* u = e->GetStringUTFChars(s, nullptr)) { out = u; e->ReleaseStringUTFChars(s, u); }
    return out;
}
std::string StaticString(JNIEnv* e, const char* cls, const char* field) {
    jclass c = e->FindClass(cls);
    if (!c || Clear(e)) return std::string();
    std::string out;
    jfieldID f = e->GetStaticFieldID(c, field, "Ljava/lang/String;");
    if (f && !Clear(e)) { jstring v = (jstring)e->GetStaticObjectField(c, f); if (v && !Clear(e)) { out = ToUtf8(e, v); e->DeleteLocalRef(v); } }
    Clear(e);
    e->DeleteLocalRef(c);
    return out;
}
// Activity.startActivity(intent) (a local reference to `intent` is not deleted here).
bool StartActivity(JNIEnv* e, jobject intent) {
    jobject act = Activity();
    jclass cls = e->GetObjectClass(act);
    jmethodID m = e->GetMethodID(cls, "startActivity", "(Landroid/content/Intent;)V");
    bool ok = false;
    if (m && !Clear(e)) { e->CallVoidMethod(act, m, intent); ok = !Clear(e); } else Clear(e);
    e->DeleteLocalRef(cls);
    return ok;
}
// new Intent(action) (null on failure).
jobject NewIntent(JNIEnv* e, const char* action) {
    jclass ic = e->FindClass("android/content/Intent");
    if (!ic || Clear(e)) return nullptr;
    jmethodID ctor = e->GetMethodID(ic, "<init>", "(Ljava/lang/String;)V");
    jobject it = nullptr;
    if (ctor && !Clear(e)) { jstring a = e->NewStringUTF(action); it = e->NewObject(ic, ctor, a); e->DeleteLocalRef(a); if (Clear(e)) it = nullptr; } else Clear(e);
    e->DeleteLocalRef(ic);
    return it;
}
void PutExtra(JNIEnv* e, jobject intent, const char* key, const std::string& value) {
    jclass ic = e->GetObjectClass(intent);
    jmethodID put = e->GetMethodID(ic, "putExtra", "(Ljava/lang/String;Ljava/lang/String;)Landroid/content/Intent;");
    if (put && !Clear(e)) {
        jstring k = e->NewStringUTF(key), v = e->NewStringUTF(value.c_str());
        jobject r = e->CallObjectMethod(intent, put, k, v);
        Clear(e);
        if (r) e->DeleteLocalRef(r);
        e->DeleteLocalRef(k); e->DeleteLocalRef(v);
    } else Clear(e);
    e->DeleteLocalRef(ic);
}
}  // namespace

bool VibratePattern(const std::vector<int>& onOff) {
    JNIEnv* e = Env();
    if (!e || onOff.empty()) return false;
    jobject v = Service(e, "vibrator");
    if (!v) return false;
    jlongArray arr = e->NewLongArray((jsize)onOff.size() + 1);
    std::vector<jlong> vals(onOff.size() + 1, 0);
    for (size_t i = 0; i < onOff.size(); ++i) vals[i + 1] = onOff[i] < 0 ? 0 : onOff[i];   // the pattern starts with a wait: 0
    e->SetLongArrayRegion(arr, 0, (jsize)vals.size(), vals.data());
    jclass cls = e->GetObjectClass(v);
    jmethodID m = e->GetMethodID(cls, "vibrate", "([JI)V");
    bool ok = false;
    if (m && !Clear(e)) { e->CallVoidMethod(v, m, arr, (jint)-1); ok = !Clear(e); } else Clear(e);
    e->DeleteLocalRef(cls); e->DeleteLocalRef(arr); e->DeleteLocalRef(v);
    return ok;
}

void CancelVibration() {
    JNIEnv* e = Env();
    if (!e) return;
    jobject v = Service(e, "vibrator");
    if (!v) return;
    jclass cls = e->GetObjectClass(v);
    jmethodID m = e->GetMethodID(cls, "cancel", "()V");
    if (m && !Clear(e)) { e->CallVoidMethod(v, m); Clear(e); } else Clear(e);
    e->DeleteLocalRef(cls); e->DeleteLocalRef(v);
}

bool ShouldShowRationale(const std::string& name) {
    JNIEnv* e = Env();
    jobject act = Activity();
    if (!e || !act || SdkLevel() < 23) return false;
    jclass cls = e->GetObjectClass(act);
    jmethodID m = e->GetMethodID(cls, "shouldShowRequestPermissionRationale", "(Ljava/lang/String;)Z");
    bool r = false;
    if (m && !Clear(e)) { jstring s = e->NewStringUTF(name.c_str()); r = e->CallBooleanMethod(act, m, s); if (Clear(e)) r = false; e->DeleteLocalRef(s); } else Clear(e);
    e->DeleteLocalRef(cls);
    return r;
}

bool SetRequestedOrientation(int o) {
    JNIEnv* e = Env();
    jobject act = Activity();
    if (!e || !act) return false;
    jclass cls = e->GetObjectClass(act);
    jmethodID m = e->GetMethodID(cls, "setRequestedOrientation", "(I)V");
    bool ok = false;
    if (m && !Clear(e)) { e->CallVoidMethod(act, m, (jint)o); ok = !Clear(e); } else Clear(e);
    e->DeleteLocalRef(cls);
    return ok;
}

bool OpenAppSettings() {
    JNIEnv* e = Env();
    jobject act = Activity();
    if (!e || !act) return false;
    jobject it = NewIntent(e, "android.settings.APPLICATION_DETAILS_SETTINGS");
    if (!it) return false;
    bool ok = false;
    // intent.setData(Uri.fromParts("package", getPackageName(), null))
    jclass ac = e->GetObjectClass(act);
    jmethodID gp = e->GetMethodID(ac, "getPackageName", "()Ljava/lang/String;");
    jstring pkg = (gp && !Clear(e)) ? (jstring)e->CallObjectMethod(act, gp) : nullptr;
    if (Clear(e)) pkg = nullptr;
    jclass uc = e->FindClass("android/net/Uri");
    if (pkg && uc && !Clear(e)) {
        jmethodID fp = e->GetStaticMethodID(uc, "fromParts", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)Landroid/net/Uri;");
        jstring scheme = e->NewStringUTF("package");
        jobject uri = (fp && !Clear(e)) ? e->CallStaticObjectMethod(uc, fp, scheme, pkg, nullptr) : nullptr;
        if (Clear(e)) uri = nullptr;
        if (uri) {
            jclass ic = e->GetObjectClass(it);
            jmethodID sd = e->GetMethodID(ic, "setData", "(Landroid/net/Uri;)Landroid/content/Intent;");
            if (sd && !Clear(e)) { jobject r = e->CallObjectMethod(it, sd, uri); Clear(e); if (r) e->DeleteLocalRef(r); ok = StartActivity(e, it); } else Clear(e);
            e->DeleteLocalRef(ic); e->DeleteLocalRef(uri);
        }
        e->DeleteLocalRef(scheme);
    } else Clear(e);
    if (uc) e->DeleteLocalRef(uc);
    if (pkg) e->DeleteLocalRef(pkg);
    e->DeleteLocalRef(ac); e->DeleteLocalRef(it);
    return ok;
}

bool ShareText(const std::string& text, const std::string& subject) {
    JNIEnv* e = Env();
    if (!e || !Activity()) return false;
    jobject it = NewIntent(e, "android.intent.action.SEND");
    if (!it) return false;
    jclass ic = e->GetObjectClass(it);
    jmethodID st = e->GetMethodID(ic, "setType", "(Ljava/lang/String;)Landroid/content/Intent;");
    if (st && !Clear(e)) { jstring t = e->NewStringUTF("text/plain"); jobject r = e->CallObjectMethod(it, st, t); Clear(e); if (r) e->DeleteLocalRef(r); e->DeleteLocalRef(t); } else Clear(e);
    PutExtra(e, it, "android.intent.extra.TEXT", text);
    if (!subject.empty()) PutExtra(e, it, "android.intent.extra.SUBJECT", subject);
    bool ok = false;
    jmethodID cc = e->GetStaticMethodID(ic, "createChooser", "(Landroid/content/Intent;Ljava/lang/CharSequence;)Landroid/content/Intent;");
    if (cc && !Clear(e)) {
        jobject chooser = e->CallStaticObjectMethod(ic, cc, it, nullptr);
        if (chooser && !Clear(e)) { ok = StartActivity(e, chooser); e->DeleteLocalRef(chooser); } else Clear(e);
    } else Clear(e);
    e->DeleteLocalRef(ic); e->DeleteLocalRef(it);
    return ok;
}

std::string UnicodeChar(int keyCode, int metaState) {
    JNIEnv* e = Env();
    if (!e) return std::string();
    jclass kc = e->FindClass("android/view/KeyEvent");
    if (!kc || Clear(e)) return std::string();
    std::string out;
    jmethodID ctor = e->GetMethodID(kc, "<init>", "(II)V");
    jmethodID uc = e->GetMethodID(kc, "getUnicodeChar", "(I)I");
    if (ctor && uc && !Clear(e)) {
        jobject ke = e->NewObject(kc, ctor, (jint)0 /* ACTION_DOWN */, (jint)keyCode);
        if (ke && !Clear(e)) {
            const jint cp = e->CallIntMethod(ke, uc, (jint)metaState);
            if (!Clear(e) && cp > 0 && !(cp & 0x80000000)) {   // COMBINING_ACCENT marks a dead key: no character yet
                const unsigned c = (unsigned)cp;
                if (c >= 0x20 && c != 0x7f) {   // UTF-8 of one code point
                    if (c < 0x80) out += (char)c;
                    else if (c < 0x800) { out += (char)(0xC0 | (c >> 6)); out += (char)(0x80 | (c & 0x3F)); }
                    else if (c < 0x10000) { out += (char)(0xE0 | (c >> 12)); out += (char)(0x80 | ((c >> 6) & 0x3F)); out += (char)(0x80 | (c & 0x3F)); }
                    else { out += (char)(0xF0 | (c >> 18)); out += (char)(0x80 | ((c >> 12) & 0x3F)); out += (char)(0x80 | ((c >> 6) & 0x3F)); out += (char)(0x80 | (c & 0x3F)); }
                }
            }
            e->DeleteLocalRef(ke);
        } else Clear(e);
    } else Clear(e);
    e->DeleteLocalRef(kc);
    return out;
}

mobile_orientation_t CurrentOrientation() {
    JNIEnv* e = Env();
    ANativeActivity* a = TheApp().activity;
    if (!e || !a) return okay::mobile::Orientation::Portrait;
    // getWindowManager().getDefaultDisplay().getRotation(); the natural orientation from the configuration's current one
    int rotation = 0;
    jobject act = Activity();
    jclass ac = e->GetObjectClass(act);
    jmethodID gwm = e->GetMethodID(ac, "getWindowManager", "()Landroid/view/WindowManager;");
    jobject wm = (gwm && !Clear(e)) ? e->CallObjectMethod(act, gwm) : nullptr;
    if (Clear(e)) wm = nullptr;
    if (wm) {
        jclass wc = e->FindClass("android/view/WindowManager");
        jmethodID gd = wc && !Clear(e) ? e->GetMethodID(wc, "getDefaultDisplay", "()Landroid/view/Display;") : nullptr;
        jobject disp = (gd && !Clear(e)) ? e->CallObjectMethod(wm, gd) : nullptr;
        if (Clear(e)) disp = nullptr;
        if (disp) {
            jclass dc = e->GetObjectClass(disp);
            jmethodID gr = e->GetMethodID(dc, "getRotation", "()I");
            if (gr && !Clear(e)) { rotation = e->CallIntMethod(disp, gr); if (Clear(e)) rotation = 0; } else Clear(e);
            e->DeleteLocalRef(dc); e->DeleteLocalRef(disp);
        }
        if (wc) e->DeleteLocalRef(wc);
        e->DeleteLocalRef(wm);
    }
    e->DeleteLocalRef(ac);
    // ACONFIGURATION_ORIENTATION_PORT = 1, LAND = 2: at rotation 0 or 180 the current orientation is the natural one.
    const int cur = TheApp().config ? AConfiguration_getOrientation(TheApp().config) : 1;
    const bool even = (rotation & 1) == 0;
    const bool naturalPortrait = even ? cur != 2 : cur == 2;
    return OrientationFromRotation(rotation, naturalPortrait);
}

int ThermalStatus() {
    JNIEnv* e = Env();
    if (!e || SdkLevel() < 29) return 0;
    jobject pm = Service(e, "power");
    if (!pm) return 0;
    int r = 0;
    jclass c = e->GetObjectClass(pm);
    jmethodID m = e->GetMethodID(c, "getCurrentThermalStatus", "()I");
    if (m && !Clear(e)) { r = e->CallIntMethod(pm, m); if (Clear(e)) r = 0; } else Clear(e);
    e->DeleteLocalRef(c); e->DeleteLocalRef(pm);
    return r;
}

bool PowerSaveMode() {
    JNIEnv* e = Env();
    if (!e) return false;
    jobject pm = Service(e, "power");
    if (!pm) return false;
    bool r = false;
    jclass c = e->GetObjectClass(pm);
    jmethodID m = e->GetMethodID(c, "isPowerSaveMode", "()Z");
    if (m && !Clear(e)) { r = e->CallBooleanMethod(pm, m); if (Clear(e)) r = false; } else Clear(e);
    e->DeleteLocalRef(c); e->DeleteLocalRef(pm);
    return r;
}

std::string CacheDir() {
    JNIEnv* e = Env();
    jobject act = Activity();
    if (!e || !act) return std::string();
    std::string out;
    jclass ac = e->GetObjectClass(act);
    jmethodID gc = e->GetMethodID(ac, "getCacheDir", "()Ljava/io/File;");
    jobject f = (gc && !Clear(e)) ? e->CallObjectMethod(act, gc) : nullptr;
    if (Clear(e)) f = nullptr;
    if (f) {
        jclass fc = e->GetObjectClass(f);
        jmethodID gp = e->GetMethodID(fc, "getAbsolutePath", "()Ljava/lang/String;");
        if (gp && !Clear(e)) { jstring s = (jstring)e->CallObjectMethod(f, gp); if (s && !Clear(e)) { out = ToUtf8(e, s); e->DeleteLocalRef(s); } else Clear(e); } else Clear(e);
        e->DeleteLocalRef(fc); e->DeleteLocalRef(f);
    }
    e->DeleteLocalRef(ac);
    return out;
}

std::string Manufacturer() { JNIEnv* e = Env(); return e ? StaticString(e, "android/os/Build", "MANUFACTURER") : std::string(); }

std::uint64_t TotalMemoryBytes() {
    JNIEnv* e = Env();
    if (!e) return 0;
    jobject am = Service(e, "activity");
    if (!am) return 0;
    std::uint64_t total = 0;
    jclass mic = e->FindClass("android/app/ActivityManager$MemoryInfo");
    if (mic && !Clear(e)) {
        jmethodID ctor = e->GetMethodID(mic, "<init>", "()V");
        jobject mi = (ctor && !Clear(e)) ? e->NewObject(mic, ctor) : nullptr;
        if (Clear(e)) mi = nullptr;
        if (mi) {
            jclass ac = e->GetObjectClass(am);
            jmethodID gm = e->GetMethodID(ac, "getMemoryInfo", "(Landroid/app/ActivityManager$MemoryInfo;)V");
            if (gm && !Clear(e)) {
                e->CallVoidMethod(am, gm, mi);
                if (!Clear(e)) {
                    jfieldID tf = e->GetFieldID(mic, "totalMem", "J");
                    if (tf && !Clear(e)) total = (std::uint64_t)e->GetLongField(mi, tf);
                    Clear(e);
                }
            } else Clear(e);
            e->DeleteLocalRef(ac); e->DeleteLocalRef(mi);
        }
        e->DeleteLocalRef(mic);
    } else Clear(e);
    e->DeleteLocalRef(am);
    return total;
}

void Detach() {
    ANativeActivity* a = TheApp().activity;
    if (a && a->vm) a->vm->DetachCurrentThread();
}

// ---- The phone services: any thread ----------------------------------------------------------------------------------------------

ScopedEnv::ScopedEnv() {
    JavaVM* vm = Vm();
    if (!vm) return;
    const jint got = vm->GetEnv(reinterpret_cast<void**>(&env_), JNI_VERSION_1_6);
    if (got == JNI_OK) return;
    env_ = nullptr;
    if (got == JNI_EDETACHED && vm->AttachCurrentThread(&env_, nullptr) == JNI_OK) attachedHere_ = true;
    else env_ = nullptr;
}
ScopedEnv::~ScopedEnv() {
    if (attachedHere_) if (JavaVM* vm = Vm()) vm->DetachCurrentThread();
}

void RememberVm() {
    ANativeActivity* a = TheApp().activity;
    if (a && a->vm) g_vm.store(a->vm);
}

bool TakeException(JNIEnv* e, std::string* what, std::string* className) {
    jthrowable t = e->ExceptionOccurred();
    if (!t) return false;
    e->ExceptionClear();
    if (what || className) {
        jclass tc = e->GetObjectClass(t);
        jclass cc = e->FindClass("java/lang/Class");
        jmethodID getName = cc ? e->GetMethodID(cc, "getName", "()Ljava/lang/String;") : nullptr;
        jmethodID toStr = e->GetMethodID(tc, "toString", "()Ljava/lang/String;");
        if (e->ExceptionCheck()) e->ExceptionClear();
        std::string cls, text;
        if (getName) {
            jstring n = (jstring)e->CallObjectMethod(tc, getName);
            if (e->ExceptionCheck()) e->ExceptionClear(); else if (n) { cls = StringUtf8(e, n); e->DeleteLocalRef(n); }
        }
        if (toStr) {
            jstring n = (jstring)e->CallObjectMethod(t, toStr);
            if (e->ExceptionCheck()) e->ExceptionClear(); else if (n) { text = StringUtf8(e, n); e->DeleteLocalRef(n); }
        }
        if (className) *className = cls;
        if (what) *what = text.empty() ? cls : text;
        if (cc) e->DeleteLocalRef(cc);
        e->DeleteLocalRef(tc);
    }
    e->DeleteLocalRef(t);
    return true;
}

jbyteArray JavaBytes(JNIEnv* e, const std::string& bytes) {
    jbyteArray a = e->NewByteArray((jsize)bytes.size());
    if (!a) { e->ExceptionClear(); return nullptr; }
    if (!bytes.empty()) e->SetByteArrayRegion(a, 0, (jsize)bytes.size(), reinterpret_cast<const jbyte*>(bytes.data()));
    return a;
}

std::string BytesOf(JNIEnv* e, jbyteArray a) {
    std::string out;
    if (!a) return out;
    const jsize n = e->GetArrayLength(a);
    out.resize((size_t)n);
    if (n > 0) e->GetByteArrayRegion(a, 0, n, reinterpret_cast<jbyte*>(&out[0]));
    return out;
}

jstring JavaString(JNIEnv* e, const std::string& s) {
    jclass sc = e->FindClass("java/lang/String");
    if (!sc) { e->ExceptionClear(); return nullptr; }
    jmethodID ctor = e->GetMethodID(sc, "<init>", "([BLjava/lang/String;)V");
    jstring out = nullptr;
    if (ctor && !e->ExceptionCheck()) {
        jbyteArray b = JavaBytes(e, s);
        jstring cs = e->NewStringUTF("UTF-8");
        if (b && cs) out = (jstring)e->NewObject(sc, ctor, b, cs);
        if (e->ExceptionCheck()) { e->ExceptionClear(); out = nullptr; }
        if (b) e->DeleteLocalRef(b);
        if (cs) e->DeleteLocalRef(cs);
    } else e->ExceptionClear();
    e->DeleteLocalRef(sc);
    return out;
}

std::string StringUtf8(JNIEnv* e, jstring s) {
    if (!s) return std::string();
    jclass sc = e->GetObjectClass(s);
    jmethodID gb = e->GetMethodID(sc, "getBytes", "(Ljava/lang/String;)[B");
    std::string out;
    if (gb && !e->ExceptionCheck()) {
        jstring cs = e->NewStringUTF("UTF-8");
        jbyteArray b = (jbyteArray)e->CallObjectMethod(s, gb, cs);
        if (e->ExceptionCheck()) e->ExceptionClear(); else { out = BytesOf(e, b); }
        if (b) e->DeleteLocalRef(b);
        if (cs) e->DeleteLocalRef(cs);
    } else e->ExceptionClear();
    e->DeleteLocalRef(sc);
    return out;
}

namespace {
// Small helpers for the calls below: each looks a method up on an object's class or a named class and clears any exception.
jmethodID Method(JNIEnv* e, jclass c, const char* name, const char* sig) {
    if (!c) return nullptr;
    jmethodID m = e->GetMethodID(c, name, sig);
    if (e->ExceptionCheck()) { e->ExceptionClear(); return nullptr; }
    return m;
}
jmethodID StaticMethod(JNIEnv* e, jclass c, const char* name, const char* sig) {
    if (!c) return nullptr;
    jmethodID m = e->GetStaticMethodID(c, name, sig);
    if (e->ExceptionCheck()) { e->ExceptionClear(); return nullptr; }
    return m;
}
jclass Class(JNIEnv* e, const char* name) {
    jclass c = e->FindClass(name);
    if (e->ExceptionCheck()) { e->ExceptionClear(); return nullptr; }
    return c;
}
jobjectArray StringArray(JNIEnv* e, const char* one) {
    jclass sc = Class(e, "java/lang/String");
    if (!sc) return nullptr;
    jstring v = e->NewStringUTF(one);
    jobjectArray a = e->NewObjectArray(1, sc, v);
    if (e->ExceptionCheck()) { e->ExceptionClear(); a = nullptr; }
    return a;
}

// Local references made inside a call are freed together (PushLocalFrame / PopLocalFrame).
struct LocalFrame {
    JNIEnv* e;
    bool ok;
    explicit LocalFrame(JNIEnv* env, jint n = 64) : e(env), ok(env && env->PushLocalFrame(n) == 0) { if (env && !ok) env->ExceptionClear(); }
    ~LocalFrame() { if (ok) e->PopLocalFrame(nullptr); }
};

constexpr const char* kKeyAlias = "okay_saved_secrets_v1";
constexpr const char kBlobMagic[4] = {'O', 'K', 'A', '1'};
// Bound into every ciphertext as GCM's associated data: a blob made for something else does not open as a saved secret.
constexpr const char kAad[] = "OkaySpace saved secret v1";
constexpr int kGcmTagBits = 128;

// The AndroidKeyStore's AES key for saved secrets; made (AES-256, GCM, no padding, encrypt + decrypt) when `create` and missing.
jobject KeystoreKey(JNIEnv* e, bool create) {
    jclass ksc = Class(e, "java/security/KeyStore");
    jmethodID getInstance = StaticMethod(e, ksc, "getInstance", "(Ljava/lang/String;)Ljava/security/KeyStore;");
    if (!getInstance) return nullptr;
    jstring prov = e->NewStringUTF("AndroidKeyStore");
    jobject ks = e->CallStaticObjectMethod(ksc, getInstance, prov);
    if (TakeException(e) || !ks) return nullptr;
    jmethodID load = Method(e, ksc, "load", "(Ljava/security/KeyStore$LoadStoreParameter;)V");
    if (!load) return nullptr;
    e->CallVoidMethod(ks, load, (jobject)nullptr);
    if (TakeException(e)) return nullptr;
    jmethodID getKey = Method(e, ksc, "getKey", "(Ljava/lang/String;[C)Ljava/security/Key;");
    jstring alias = e->NewStringUTF(kKeyAlias);
    jobject key = getKey ? e->CallObjectMethod(ks, getKey, alias, (jobject)nullptr) : nullptr;
    if (TakeException(e)) key = nullptr;
    if (key || !create) return key;
    // KeyGenParameterSpec.Builder(alias, PURPOSE_ENCRYPT | PURPOSE_DECRYPT).setBlockModes("GCM").setEncryptionPaddings("NoPadding")
    //     .setKeySize(256).build(); KeyGenerator.getInstance("AES", "AndroidKeyStore").init(spec); generateKey().
    jclass bc = Class(e, "android/security/keystore/KeyGenParameterSpec$Builder");
    jmethodID ctor = Method(e, bc, "<init>", "(Ljava/lang/String;I)V");
    if (!ctor) return nullptr;
    jobject b = e->NewObject(bc, ctor, alias, (jint)(1 | 2));
    if (TakeException(e) || !b) return nullptr;
    const char* builderSig = "([Ljava/lang/String;)Landroid/security/keystore/KeyGenParameterSpec$Builder;";
    jmethodID modes = Method(e, bc, "setBlockModes", builderSig);
    jmethodID pads = Method(e, bc, "setEncryptionPaddings", builderSig);
    jmethodID size = Method(e, bc, "setKeySize", "(I)Landroid/security/keystore/KeyGenParameterSpec$Builder;");
    jmethodID build = Method(e, bc, "build", "()Landroid/security/keystore/KeyGenParameterSpec;");
    if (!modes || !pads || !size || !build) return nullptr;
    e->CallObjectMethod(b, modes, StringArray(e, "GCM"));
    e->CallObjectMethod(b, pads, StringArray(e, "NoPadding"));
    e->CallObjectMethod(b, size, (jint)256);
    if (TakeException(e)) return nullptr;
    jobject spec = e->CallObjectMethod(b, build);
    if (TakeException(e) || !spec) return nullptr;
    jclass kgc = Class(e, "javax/crypto/KeyGenerator");
    jmethodID kgGet = StaticMethod(e, kgc, "getInstance", "(Ljava/lang/String;Ljava/lang/String;)Ljavax/crypto/KeyGenerator;");
    jmethodID kgInit = Method(e, kgc, "init", "(Ljava/security/spec/AlgorithmParameterSpec;)V");
    jmethodID kgGen = Method(e, kgc, "generateKey", "()Ljavax/crypto/SecretKey;");
    if (!kgGet || !kgInit || !kgGen) return nullptr;
    jobject kg = e->CallStaticObjectMethod(kgc, kgGet, e->NewStringUTF("AES"), prov);
    if (TakeException(e) || !kg) return nullptr;
    e->CallVoidMethod(kg, kgInit, spec);
    if (TakeException(e)) return nullptr;
    key = e->CallObjectMethod(kg, kgGen);
    if (TakeException(e)) return nullptr;
    return key;
}

jobject AesGcmCipher(JNIEnv* e) {
    jclass cc = Class(e, "javax/crypto/Cipher");
    jmethodID get = StaticMethod(e, cc, "getInstance", "(Ljava/lang/String;)Ljavax/crypto/Cipher;");
    if (!get) return nullptr;
    jobject c = e->CallStaticObjectMethod(cc, get, e->NewStringUTF("AES/GCM/NoPadding"));
    if (TakeException(e)) return nullptr;
    return c;
}

// cipher.updateAAD(kAad); cipher.doFinal(in) -> out. False on any exception (AEADBadTagException: not ours, or changed).
bool AadAndFinal(JNIEnv* e, jobject cipher, const std::string& in, std::string& out) {
    jclass cc = e->GetObjectClass(cipher);
    jmethodID aad = Method(e, cc, "updateAAD", "([B)V");
    jmethodID fin = Method(e, cc, "doFinal", "([B)[B");
    if (!aad || !fin) return false;
    e->CallVoidMethod(cipher, aad, JavaBytes(e, std::string(kAad, sizeof(kAad) - 1)));
    if (TakeException(e)) return false;
    jbyteArray r = (jbyteArray)e->CallObjectMethod(cipher, fin, JavaBytes(e, in));
    if (TakeException(e) || !r) return false;
    out = BytesOf(e, r);
    return true;
}
} // namespace

bool KeystoreProtect(const std::string& plain, std::string& blob) {
    ScopedEnv env;
    JNIEnv* e = env.get();
    LocalFrame frame(e, 128);
    if (!e || !frame.ok) return false;
    jobject key = KeystoreKey(e, true);
    jobject cipher = key ? AesGcmCipher(e) : nullptr;
    if (!cipher) return false;
    jclass cc = e->GetObjectClass(cipher);
    jmethodID init = Method(e, cc, "init", "(ILjava/security/Key;)V");
    jmethodID getIv = Method(e, cc, "getIV", "()[B");
    if (!init || !getIv) return false;
    e->CallVoidMethod(cipher, init, (jint)1 /* ENCRYPT_MODE */, key);   // the keystore picks a fresh random IV
    if (TakeException(e)) return false;
    std::string ct;
    if (!AadAndFinal(e, cipher, plain, ct)) return false;
    jbyteArray ivArr = (jbyteArray)e->CallObjectMethod(cipher, getIv);
    if (TakeException(e) || !ivArr) return false;
    const std::string iv = BytesOf(e, ivArr);
    if (iv.empty() || iv.size() > 255 || ct.size() < (size_t)kGcmTagBits / 8) return false;
    blob.assign(kBlobMagic, sizeof(kBlobMagic));
    blob.push_back((char)iv.size());
    blob += iv;
    blob += ct;
    return true;
}

bool KeystoreUnprotect(const std::string& blob, std::string& plain) {
    if (blob.size() < sizeof(kBlobMagic) + 1 || blob.compare(0, sizeof(kBlobMagic), kBlobMagic, sizeof(kBlobMagic)) != 0) return false;
    const size_t ivLen = (unsigned char)blob[sizeof(kBlobMagic)];
    const size_t at = sizeof(kBlobMagic) + 1;
    if (ivLen == 0 || blob.size() < at + ivLen + (size_t)kGcmTagBits / 8) return false;
    ScopedEnv env;
    JNIEnv* e = env.get();
    LocalFrame frame(e, 128);
    if (!e || !frame.ok) return false;
    jobject key = KeystoreKey(e, false);   // no key (a reset phone, another device's file): cannot be opened
    jobject cipher = key ? AesGcmCipher(e) : nullptr;
    if (!cipher) return false;
    jclass gc = Class(e, "javax/crypto/spec/GCMParameterSpec");
    jmethodID gctor = Method(e, gc, "<init>", "(I[B)V");
    if (!gctor) return false;
    jobject spec = e->NewObject(gc, gctor, (jint)kGcmTagBits, JavaBytes(e, blob.substr(at, ivLen)));
    if (TakeException(e) || !spec) return false;
    jclass cc = e->GetObjectClass(cipher);
    jmethodID init = Method(e, cc, "init", "(ILjava/security/Key;Ljava/security/spec/AlgorithmParameterSpec;)V");
    if (!init) return false;
    e->CallVoidMethod(cipher, init, (jint)2 /* DECRYPT_MODE */, key, spec);
    if (TakeException(e)) return false;
    return AadAndFinal(e, cipher, blob.substr(at + ivLen), plain);
}

namespace {
constexpr const char* kExtraId = "okay.notification.id";
constexpr const char* kExtraPayload = "okay.notification.payload";

jobject SystemService(JNIEnv* e, jobject act, const char* name) {
    jmethodID m = Method(e, e->GetObjectClass(act), "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;");
    if (!m) return nullptr;
    jobject svc = e->CallObjectMethod(act, m, e->NewStringUTF(name));
    if (TakeException(e)) return nullptr;
    return svc;
}

void PutStringExtra(JNIEnv* e, jobject intent, const char* key, const std::string& value) {
    jmethodID put = Method(e, e->GetObjectClass(intent), "putExtra", "(Ljava/lang/String;Ljava/lang/String;)Landroid/content/Intent;");
    if (!put) return;
    e->CallObjectMethod(intent, put, e->NewStringUTF(key), JavaString(e, value));
    TakeException(e);
}

// What opens the app on a tap: the launcher's own intent (MAIN / LAUNCHER, NEW_TASK), so a running game is brought to the front
// instead of a second activity being started, carrying the id and payload as extras.
jobject OpenAppIntent(JNIEnv* e, jobject act, const mobile::Notification& n) {
    jclass ac = e->GetObjectClass(act);
    jmethodID gpm = Method(e, ac, "getPackageManager", "()Landroid/content/pm/PackageManager;");
    jmethodID gpn = Method(e, ac, "getPackageName", "()Ljava/lang/String;");
    if (!gpm || !gpn) return nullptr;
    jobject pm = e->CallObjectMethod(act, gpm);
    jobject pkg = e->CallObjectMethod(act, gpn);
    if (TakeException(e) || !pm || !pkg) return nullptr;
    jmethodID li = Method(e, e->GetObjectClass(pm), "getLaunchIntentForPackage", "(Ljava/lang/String;)Landroid/content/Intent;");
    jobject it = li ? e->CallObjectMethod(pm, li, pkg) : nullptr;
    if (TakeException(e)) it = nullptr;
    if (!it) {   // no launcher entry (a test package): this activity's class, in a new task
        jclass ic = Class(e, "android/content/Intent");
        jmethodID ctor = Method(e, ic, "<init>", "(Landroid/content/Context;Ljava/lang/Class;)V");
        if (!ctor) return nullptr;
        it = e->NewObject(ic, ctor, act, ac);
        if (TakeException(e) || !it) return nullptr;
        jmethodID add = Method(e, ic, "addFlags", "(I)Landroid/content/Intent;");
        if (add) { e->CallObjectMethod(it, add, (jint)0x10000000 /* FLAG_ACTIVITY_NEW_TASK */); TakeException(e); }
    }
    PutStringExtra(e, it, kExtraId, n.id);
    PutStringExtra(e, it, kExtraPayload, n.payload);
    return it;
}

int IconFor(JNIEnv* e, jobject act) {
    jmethodID gai = Method(e, e->GetObjectClass(act), "getApplicationInfo", "()Landroid/content/pm/ApplicationInfo;");
    int icon = 0;
    if (gai) {
        jobject ai = e->CallObjectMethod(act, gai);
        if (!TakeException(e) && ai) {
            jfieldID f = e->GetFieldID(e->GetObjectClass(ai), "icon", "I");
            if (f && !TakeException(e)) icon = e->GetIntField(ai, f);
            TakeException(e);
        }
    }
    if (icon == 0) icon = StaticInt(e, "android/R$drawable", "ic_dialog_info");   // a package with no icon of its own
    return icon;
}
} // namespace

bool PostNotification(const mobile::Notification& n) {
    ScopedEnv env;
    JNIEnv* e = env.get();
    jobject act = Activity();
    LocalFrame frame(e, 128);
    if (!e || !act || !frame.ok) return false;
    jobject nm = SystemService(e, act, "notification");
    if (!nm) return false;
    jclass nmc = e->GetObjectClass(nm);
    // The channel (API 26+, the engine's minimum): made once, kept by the system; creating it again only updates its name.
    jclass chc = Class(e, "android/app/NotificationChannel");
    jmethodID chCtor = Method(e, chc, "<init>", "(Ljava/lang/String;Ljava/lang/CharSequence;I)V");
    jmethodID create = Method(e, nmc, "createNotificationChannel", "(Landroid/app/NotificationChannel;)V");
    if (!chCtor || !create) return false;
    jobject ch = e->NewObject(chc, chCtor, JavaString(e, n.channel), JavaString(e, n.channelName), (jint)3 /* IMPORTANCE_DEFAULT */);
    if (TakeException(e) || !ch) return false;
    e->CallVoidMethod(nm, create, ch);
    if (TakeException(e)) return false;
    // The tap: PendingIntent.getActivity(context, requestCode per id, intent, UPDATE_CURRENT | IMMUTABLE).
    jobject open = OpenAppIntent(e, act, n);
    jclass pic = Class(e, "android/app/PendingIntent");
    jmethodID getAct = StaticMethod(e, pic, "getActivity", "(Landroid/content/Context;ILandroid/content/Intent;I)Landroid/app/PendingIntent;");
    if (!open || !getAct) return false;
    // A request code per id (the engine's string hash): one PendingIntent per notification, so each keeps its own extras.
    const std::uint64_t h = okay::StringId::HashOf(n.id);
    jobject pi = e->CallStaticObjectMethod(pic, getAct, act, (jint)(h & 0x7fffffff), open, (jint)(0x08000000 | 0x04000000));
    if (TakeException(e) || !pi) return false;
    // new Notification.Builder(context, channel).setSmallIcon(...).setContentTitle(...).setContentText(...)
    //     .setAutoCancel(true).setContentIntent(pi).build()
    jclass bc = Class(e, "android/app/Notification$Builder");
    jmethodID bCtor = Method(e, bc, "<init>", "(Landroid/content/Context;Ljava/lang/String;)V");
    const char* bs = "Landroid/app/Notification$Builder;";
    jmethodID icon = Method(e, bc, "setSmallIcon", (std::string("(I)") + bs).c_str());
    jmethodID title = Method(e, bc, "setContentTitle", (std::string("(Ljava/lang/CharSequence;)") + bs).c_str());
    jmethodID text = Method(e, bc, "setContentText", (std::string("(Ljava/lang/CharSequence;)") + bs).c_str());
    jmethodID autoCancel = Method(e, bc, "setAutoCancel", (std::string("(Z)") + bs).c_str());
    jmethodID content = Method(e, bc, "setContentIntent", (std::string("(Landroid/app/PendingIntent;)") + bs).c_str());
    jmethodID build = Method(e, bc, "build", "()Landroid/app/Notification;");
    if (!bCtor || !icon || !title || !text || !autoCancel || !content || !build) return false;
    jobject b = e->NewObject(bc, bCtor, act, JavaString(e, n.channel));
    if (TakeException(e) || !b) return false;
    e->CallObjectMethod(b, icon, (jint)IconFor(e, act));
    if (!n.title.empty()) e->CallObjectMethod(b, title, JavaString(e, n.title));
    if (!n.body.empty()) e->CallObjectMethod(b, text, JavaString(e, n.body));
    e->CallObjectMethod(b, autoCancel, (jboolean)JNI_TRUE);
    e->CallObjectMethod(b, content, pi);
    if (TakeException(e)) return false;
    jobject note = e->CallObjectMethod(b, build);
    if (TakeException(e) || !note) return false;
    jmethodID notify = Method(e, nmc, "notify", "(Ljava/lang/String;ILandroid/app/Notification;)V");
    if (!notify) return false;
    e->CallVoidMethod(nm, notify, JavaString(e, n.id), (jint)0, note);
    return !TakeException(e);
}

bool CancelNotification(const std::string& id) {
    ScopedEnv env;
    JNIEnv* e = env.get();
    jobject act = Activity();
    LocalFrame frame(e);
    if (!e || !act || !frame.ok) return false;
    jobject nm = SystemService(e, act, "notification");
    jmethodID cancel = nm ? Method(e, e->GetObjectClass(nm), "cancel", "(Ljava/lang/String;I)V") : nullptr;
    if (!cancel) return false;
    e->CallVoidMethod(nm, cancel, JavaString(e, id), (jint)0);
    return !TakeException(e);
}

bool OpenUrl(const std::string& url) {
    ScopedEnv env;
    JNIEnv* e = env.get();
    jobject act = Activity();
    LocalFrame frame(e);
    if (!e || !act || !frame.ok) return false;
    jclass uc = Class(e, "android/net/Uri");
    jmethodID parse = StaticMethod(e, uc, "parse", "(Ljava/lang/String;)Landroid/net/Uri;");
    jclass ic = Class(e, "android/content/Intent");
    jmethodID ctor = Method(e, ic, "<init>", "(Ljava/lang/String;Landroid/net/Uri;)V");
    jmethodID start = Method(e, e->GetObjectClass(act), "startActivity", "(Landroid/content/Intent;)V");
    if (!parse || !ctor || !start) return false;
    jobject uri = e->CallStaticObjectMethod(uc, parse, JavaString(e, url));
    if (TakeException(e) || !uri) return false;
    jobject it = e->NewObject(ic, ctor, e->NewStringUTF("android.intent.action.VIEW"), uri);
    if (TakeException(e) || !it) return false;
    e->CallVoidMethod(act, start, it);
    return !TakeException(e);   // ActivityNotFoundException: nothing on the phone opens it
}

// Written from Android's public API reference: MediaStore.Downloads (API 29), ContentResolver.insert / openOutputStream / update,
// ContentValues, MediaStore.MediaColumns (DISPLAY_NAME, MIME_TYPE, RELATIVE_PATH, IS_PENDING), Intent.setDataAndType / addFlags
// (FLAG_GRANT_READ_URI_PERMISSION 0x1, FLAG_ACTIVITY_NEW_TASK 0x10000000). Our own code.
bool InstallApk(const std::string& path) {
    if (SdkLevel() < 29) return false;
    std::FILE* in = std::fopen(path.c_str(), "rb");
    if (!in) return false;
    struct Closer { std::FILE* f; ~Closer() { std::fclose(f); } } closer{in};
    ScopedEnv env;
    JNIEnv* e = env.get();
    jobject act = Activity();
    LocalFrame frame(e, 128);
    if (!e || !act || !frame.ok) return false;
    jmethodID getCr = Method(e, e->GetObjectClass(act), "getContentResolver", "()Landroid/content/ContentResolver;");
    jobject cr = getCr ? e->CallObjectMethod(act, getCr) : nullptr;
    if (TakeException(e) || !cr) return false;
    jclass crc = e->GetObjectClass(cr);
    jclass dl = Class(e, "android/provider/MediaStore$Downloads");
    jfieldID ext = dl ? e->GetStaticFieldID(dl, "EXTERNAL_CONTENT_URI", "Landroid/net/Uri;") : nullptr;
    if (TakeException(e) || !ext) return false;
    jobject collection = e->GetStaticObjectField(dl, ext);
    jclass cvc = Class(e, "android/content/ContentValues");
    jmethodID cvNew = Method(e, cvc, "<init>", "()V");
    jmethodID putS = Method(e, cvc, "put", "(Ljava/lang/String;Ljava/lang/String;)V");
    jmethodID putI = Method(e, cvc, "put", "(Ljava/lang/String;Ljava/lang/Integer;)V");
    jclass ic = Class(e, "java/lang/Integer");
    jmethodID valueOf = StaticMethod(e, ic, "valueOf", "(I)Ljava/lang/Integer;");
    jmethodID insert = Method(e, crc, "insert", "(Landroid/net/Uri;Landroid/content/ContentValues;)Landroid/net/Uri;");
    jmethodID openOut = Method(e, crc, "openOutputStream", "(Landroid/net/Uri;)Ljava/io/OutputStream;");
    jmethodID update = Method(e, crc, "update", "(Landroid/net/Uri;Landroid/content/ContentValues;Ljava/lang/String;[Ljava/lang/String;)I");
    if (!collection || !cvNew || !putS || !putI || !valueOf || !insert || !openOut || !update) return false;
    std::string name = path;
    const std::size_t slash = name.find_last_of('/');
    if (slash != std::string::npos) name = name.substr(slash + 1);
    jobject cv = e->NewObject(cvc, cvNew);
    if (TakeException(e) || !cv) return false;
    e->CallVoidMethod(cv, putS, JavaString(e, "_display_name"), JavaString(e, name));
    e->CallVoidMethod(cv, putS, JavaString(e, "mime_type"), JavaString(e, "application/vnd.android.package-archive"));
    e->CallVoidMethod(cv, putS, JavaString(e, "relative_path"), JavaString(e, "Download/OkaySpace"));
    e->CallVoidMethod(cv, putI, JavaString(e, "is_pending"), e->CallStaticObjectMethod(ic, valueOf, (jint)1));
    if (TakeException(e)) return false;
    jobject item = e->CallObjectMethod(cr, insert, collection, cv);
    if (TakeException(e) || !item) return false;
    jobject out = e->CallObjectMethod(cr, openOut, item);
    if (TakeException(e) || !out) return false;
    jclass osc = e->GetObjectClass(out);
    jmethodID write = Method(e, osc, "write", "([BII)V");
    jmethodID close = Method(e, osc, "close", "()V");
    if (!write || !close) return false;
    const jsize chunk = 256 * 1024;
    jbyteArray buf = e->NewByteArray(chunk);
    if (!buf) { e->ExceptionClear(); return false; }
    std::vector<char> bytes(static_cast<std::size_t>(chunk));
    bool ok = true;
    for (;;) {
        const std::size_t n = std::fread(bytes.data(), 1, bytes.size(), in);
        if (n == 0) { ok = !std::ferror(in); break; }
        e->SetByteArrayRegion(buf, 0, (jsize)n, reinterpret_cast<const jbyte*>(bytes.data()));
        e->CallVoidMethod(out, write, buf, (jint)0, (jint)n);
        if (TakeException(e)) { ok = false; break; }
    }
    e->CallVoidMethod(out, close);
    if (TakeException(e) || !ok) return false;
    jobject done = e->NewObject(cvc, cvNew);
    if (TakeException(e) || !done) return false;
    e->CallVoidMethod(done, putI, JavaString(e, "is_pending"), e->CallStaticObjectMethod(ic, valueOf, (jint)0));
    e->CallIntMethod(cr, update, item, done, (jobject)nullptr, (jobject)nullptr);
    if (TakeException(e)) return false;
    jclass intentc = Class(e, "android/content/Intent");
    jmethodID ctor = Method(e, intentc, "<init>", "(Ljava/lang/String;)V");
    jmethodID setDT = Method(e, intentc, "setDataAndType", "(Landroid/net/Uri;Ljava/lang/String;)Landroid/content/Intent;");
    jmethodID addFlags = Method(e, intentc, "addFlags", "(I)Landroid/content/Intent;");
    jmethodID start = Method(e, e->GetObjectClass(act), "startActivity", "(Landroid/content/Intent;)V");
    if (!ctor || !setDT || !addFlags || !start) return false;
    jobject it = e->NewObject(intentc, ctor, e->NewStringUTF("android.intent.action.VIEW"));
    if (TakeException(e) || !it) return false;
    e->CallObjectMethod(it, setDT, item, JavaString(e, "application/vnd.android.package-archive"));
    e->CallObjectMethod(it, addFlags, (jint)(0x1 | 0x10000000));
    if (TakeException(e)) return false;
    e->CallVoidMethod(act, start, it);
    return !TakeException(e);   // ActivityNotFoundException: no installer answers
}

bool TakeLaunchNotification(std::string& id, std::string& payload) {
    id.clear(); payload.clear();
    ScopedEnv env;
    JNIEnv* e = env.get();
    jobject act = Activity();
    LocalFrame frame(e);
    if (!e || !act || !frame.ok) return false;
    jmethodID gi = Method(e, e->GetObjectClass(act), "getIntent", "()Landroid/content/Intent;");
    jobject it = gi ? e->CallObjectMethod(act, gi) : nullptr;
    if (TakeException(e) || !it) return false;
    jclass ic = e->GetObjectClass(it);
    jmethodID get = Method(e, ic, "getStringExtra", "(Ljava/lang/String;)Ljava/lang/String;");
    jmethodID rm = Method(e, ic, "removeExtra", "(Ljava/lang/String;)V");
    if (!get || !rm) return false;
    jstring kId = e->NewStringUTF(kExtraId), kPayload = e->NewStringUTF(kExtraPayload);
    jstring vId = (jstring)e->CallObjectMethod(it, get, kId);
    jstring vPayload = (jstring)e->CallObjectMethod(it, get, kPayload);
    if (TakeException(e) || !vId) return false;   // not started from one of our notifications
    id = StringUtf8(e, vId);
    payload = StringUtf8(e, vPayload);
    e->CallVoidMethod(it, rm, kId);   // once: a later resume of the same activity does not deliver it again
    e->CallVoidMethod(it, rm, kPayload);
    TakeException(e);
    return true;
}

} // namespace okay::android::jni
