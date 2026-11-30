// The JNI calls of AndroidJni.hpp. Written by us from the JNI specification (JavaVM AttachCurrentThread, FindClass,
// GetMethodID, Call*Method, ExceptionCheck / ExceptionClear) and Google's reference for the framework classes it calls:
// Context.getSystemService / registerReceiver / checkSelfPermission, Vibrator.vibrate(long), Intent.getIntExtra with
// BatteryManager.EXTRA_LEVEL / EXTRA_SCALE / EXTRA_STATUS, ConnectivityManager.getActiveNetwork / getNetworkCapabilities,
// NetworkCapabilities.hasTransport, Activity.getWindow / Window.getDecorView / View.getRootWindowInsets,
// WindowInsets.getDisplayCutout / getSystemWindowInset*, DisplayCutout.getSafeInset*, Activity.requestPermissions,
// android.os.Build.MODEL and Build.VERSION.SDK_INT. Android only.
#include "AndroidJni.hpp"
#include "AndroidApp.hpp"
#include <jni.h>

namespace okay::android::jni {
namespace {

JNIEnv* Env() {
    static thread_local JNIEnv* env = nullptr;
    if (env) return env;
    ANativeActivity* a = TheApp().activity;
    if (!a || !a->vm) return nullptr;
    if (a->vm->AttachCurrentThread(&env, nullptr) != JNI_OK) env = nullptr;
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

void Detach() {
    ANativeActivity* a = TheApp().activity;
    if (a && a->vm) a->vm->DetachCurrentThread();
}

} // namespace okay::android::jni
