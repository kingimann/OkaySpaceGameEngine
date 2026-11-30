// The JNI calls of AndroidJni.hpp. Written by us from the JNI specification (JavaVM AttachCurrentThread, FindClass,
// GetMethodID, Call*Method, ExceptionCheck / ExceptionClear) and Google's reference for the framework classes it calls:
// Context.getSystemService / registerReceiver / checkSelfPermission, Vibrator.vibrate(long), Intent.getIntExtra with
// BatteryManager.EXTRA_LEVEL / EXTRA_SCALE / EXTRA_STATUS, ConnectivityManager.getActiveNetwork / getNetworkCapabilities,
// NetworkCapabilities.hasTransport, Activity.getWindow / Window.getDecorView / View.getRootWindowInsets,
// WindowInsets.getDisplayCutout / getSystemWindowInset*, DisplayCutout.getSafeInset*, Activity.requestPermissions,
// android.os.Build.MODEL and Build.VERSION.SDK_INT. Android only.
#include "AndroidJni.hpp"
#include "AndroidApp.hpp"
#include "../AndroidDevice.hpp"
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

} // namespace okay::android::jni
