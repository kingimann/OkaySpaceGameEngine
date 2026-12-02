// The Mobile system's script calls, in the shared script table (okay/Scripting/ScriptApiRegistry.hpp), so OkayScript, Lua,
// JavaScript, the typed C#-style language and the visual-script Engine API nodes all get the one binding. Under the `Device` type
// next to the device simulator's Device.batteryLevel / Device.appPaused (ScriptApiCore.cpp), and only for what has no call yet:
// vibration, permissions, orientation lock, keep screen on, the app's settings page, sharing, local notifications, opening a link,
// heat, low power, the tier.
// Written for this engine; no outside code.
#include "okay/Platform/Mobile.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/Scripting/ScriptApiRegistry.hpp"
#include <cmath>
#include <utility>

namespace okay::mobile::detail {

namespace {
using V = vs::VsValue;
using Args = std::vector<V>;
using T = ScriptApiType;


ScriptApiEntry Entry(const char* okay, const char* member, ScriptApiKind kind, std::vector<ScriptApiParam> params, T ret, ScriptApiFn fn,
                     const char* doc) {
    ScriptApiEntry e;
    e.name = okay; e.typedType = "Device"; e.typedName = member; e.kind = kind;
    e.params = std::move(params); e.ret = ret; e.fn = std::move(fn); e.doc = doc;
    e.pure = kind == ScriptApiKind::StaticProperty;
    return e;
}

Permission PermArg(const Args& a) {
    const std::string n = a[0].AsString();
    Permission p;
    if (!ParsePermission(n, p))
        throw ScriptApiError("There's no permission called \"" + n + "\" (use camera, microphone, location, notifications, photos, motion or bluetooth)");
    return p;
}
int IntArg(const V& v, int fallback) { const float f = v.AsFloat(); return std::isfinite(f) ? (int)f : fallback; }
} // namespace

void AddMobileScriptApi(std::vector<ScriptApiEntry>& out) {
    using K = ScriptApiKind;
    ScriptApiEntry vib = Entry("device_vibrate", "Vibrate", K::Function, {ApiOptParam("ms", T::Int, V(40.0f)), ApiOptParam("strength", T::Float, V(1.0f))}, T::Bool,
        [](GameObject*, Args& a) { return V(Vibrate(MakeVibration(IntArg(a[0], 40), a[1].AsFloat()))); },
        "Vibrate the phone for ms milliseconds (1..5000) at strength 0..1. False when the device cannot (a desktop, a phone with vibration off).");
    vib.typedMinParams = 0;
    out.push_back(std::move(vib));
    ScriptApiEntry pat = Entry("device_vibrate_pattern", "VibratePattern", K::Function, {ApiParam("pattern", T::String), ApiOptParam("strength", T::Float, V(1.0f))}, T::Bool,
        [](GameObject*, Args& a) { return V(Vibrate(MakeVibration(a[0].AsString(), a[1].AsFloat()))); },
        "Vibrate in a pattern of on and off times in milliseconds, \"100,50,100\" (on 100, off 50, on 100); 5 seconds at most.");
    pat.typedMinParams = 1;
    out.push_back(std::move(pat));
    out.push_back(Entry("device_cancel_vibration", "CancelVibration", K::Function, {}, T::Void,
        [](GameObject*, Args&) { CancelVibration(); return V(); }, "Stop a vibration that is playing."));

    out.push_back(Entry("device_permission", "PermissionStatus", K::Function, {ApiParam("permission", T::String)}, T::String,
        [](GameObject*, Args& a) { return V(std::string(PermissionStatusName(GetPermission(PermArg(a))))); },
        "Where a permission stands: \"not_determined\" (never asked), \"granted\", \"denied\", \"denied_always\" (only the app's settings page "
        "can change it) or \"restricted\". Permissions: camera, microphone, location, notifications, photos, motion, bluetooth."));
    out.push_back(Entry("device_request_permission", "RequestPermission", K::Function, {ApiParam("permission", T::String)}, T::Bool,
        [](GameObject*, Args& a) { return V(RequestPermission(PermArg(a))); },
        "Ask the player for a permission. The answer arrives later as on_permission_result(\"camera:granted\"). False when this platform cannot ask."));
    out.push_back(Entry("device_permission_rationale", "PermissionRationale", K::Function, {ApiParam("permission", T::String)}, T::String,
        [](GameObject*, Args& a) { return V(RationaleText(PermArg(a))); },
        "The project's text saying why the game needs a permission (Project Settings > Mobile), to show before asking; \"\" when none."));
    out.push_back(Entry("device_should_explain_permission", "ShouldShowPermissionRationale", K::Function, {ApiParam("permission", T::String)}, T::Bool,
        [](GameObject*, Args& a) { return V(ShouldShowRationale(PermArg(a))); },
        "True when the player refused once and the game should explain why before asking again (Android; always false on iOS)."));

    out.push_back(Entry("device_lock_orientation", "LockOrientation", K::Function, {ApiParam("orientation", T::String)}, T::Bool,
        [](GameObject*, Args& a) {
            Orientation o;
            if (!ParseOrientation(a[0].AsString(), o))
                throw ScriptApiError("\"" + a[0].AsString() + "\" is not an orientation (portrait, landscape_left, landscape_right, portrait_upside_down)");
            return V(LockOrientation(o));
        }, "Keep the screen in one orientation. False when this device cannot turn its screen (a desktop)."));
    out.push_back(Entry("device_allow_orientations", "AllowOrientations", K::Function, {ApiParam("orientations", T::String)}, T::Bool,
        [](GameObject*, Args& a) {
            const std::uint32_t m = ParseOrientationMask(a[0].AsString());
            if (!m) throw ScriptApiError("\"" + a[0].AsString() + "\" names no orientation (use portrait, landscape, sensor, all or the four names)");
            return V(SetAllowedOrientations(m));
        }, "Let the screen turn to these orientations: \"portrait,landscape\", \"sensor\" or \"all\"."));
    out.push_back(Entry("device_allowed_orientations", "allowedOrientations", K::StaticProperty, {}, T::String,
        [](GameObject*, Args&) { return V(OrientationMaskText(AllowedOrientations())); }, "The orientations the screen may turn to, comma separated."));

    out.push_back(Entry("device_keep_screen_on", "KeepScreenOn", K::Function, {ApiParam("on", T::Bool)}, T::Bool,
        [](GameObject*, Args& a) { return V(KeepScreenOn(a[0].AsBool())); },
        "Keep the screen from dimming and locking while the game runs (on), or let it again (off). False when this platform cannot."));
    out.push_back(Entry("device_open_app_settings", "OpenAppSettings", K::Function, {}, T::Bool,
        [](GameObject*, Args&) { return V(OpenAppSettings()); },
        "Open this game's page in the phone's settings (where a refused permission can be turned on)."));
    ScriptApiEntry share = Entry("device_share_text", "ShareText", K::Function, {ApiParam("text", T::String), ApiOptParam("subject", T::String, V(std::string()))}, T::Bool,
        [](GameObject*, Args& a) { return V(ShareText(a[0].AsString(), a[1].AsString())); },
        "Open the system share sheet with this text (and a subject, for e-mail). False when this platform has none.");
    share.typedMinParams = 1;
    out.push_back(std::move(share));

    ScriptApiEntry notify = Entry("device_notify", "Notify",
        K::Function, {ApiParam("id", T::String), ApiParam("title", T::String), ApiParam("text", T::String), ApiOptParam("payload", T::String, V(std::string()))}, T::Bool,
        [](GameObject*, Args& a) {
            Notification n; n.id = a[0].AsString(); n.title = a[1].AsString(); n.body = a[2].AsString(); n.payload = a[3].AsString();
            const std::string why = CheckNotification(n);
            if (!why.empty()) throw ScriptApiError(why);
            return V(PostNotification(n));
        },
        "Show a notification on this phone now. Tapping it opens the game with on_notification_opened(payload). The same id replaces "
        "the one shown before. False when it cannot be shown (no permission yet: Android 13 and newer then ask for it; a desktop).");
    notify.typedMinParams = 3;
    out.push_back(std::move(notify));
    ScriptApiEntry later = Entry("device_notify_later", "NotifyLater",
        K::Function, {ApiParam("id", T::String), ApiParam("title", T::String), ApiParam("text", T::String), ApiParam("seconds", T::Int),
                      ApiOptParam("payload", T::String, V(std::string()))}, T::Bool,
        [](GameObject*, Args& a) {
            Notification n; n.id = a[0].AsString(); n.title = a[1].AsString(); n.body = a[2].AsString(); n.payload = a[4].AsString();
            const std::string why = CheckNotification(n);
            if (!why.empty()) throw ScriptApiError(why);
            return V(ScheduleNotification(n, IntArg(a[3], 0)));
        },
        "Show a notification this many seconds from now (1 second to 30 days), also when the game is closed by then. False when this "
        "platform cannot schedule one (iOS can; Android cannot yet).");
    later.typedMinParams = 4;
    out.push_back(std::move(later));
    out.push_back(Entry("device_cancel_notification", "CancelNotification", K::Function, {ApiParam("id", T::String)}, T::Bool,
        [](GameObject*, Args& a) { return V(CancelNotification(a[0].AsString())); },
        "Take away a notification that is shown or waiting to be shown."));
    out.push_back(Entry("device_open_url", "OpenUrl", K::Function, {ApiParam("url", T::String)}, T::Bool,
        [](GameObject*, Args& a) {
            const std::string why = CheckOpenUrl(a[0].AsString());
            if (!why.empty()) throw ScriptApiError(why);
            return V(OpenUrl(a[0].AsString()));
        },
        "Open a web (https://...) or mail (mailto:...) link in the phone's browser or mail app. False when nothing could open it."));

    out.push_back(Entry("device_show_keyboard", "ShowKeyboard", K::Function, {}, T::Bool,
        [](GameObject*, Args&) { return V(ShowKeyboard()); }, "Show the on-screen keyboard (a text field does this itself). False when there is none (a desktop)."));
    out.push_back(Entry("device_hide_keyboard", "HideKeyboard", K::Function, {}, T::Bool,
        [](GameObject*, Args&) { return V(HideKeyboard()); }, "Hide the on-screen keyboard."));
    out.push_back(Entry("thermal_state", "thermalState", K::StaticProperty, {}, T::String,
        [](GameObject*, Args&) { return V(std::string(hw::ThermalStateName(Thermal()))); },
        "How hot the device is: \"nominal\", \"fair\", \"serious\" or \"critical\" (always nominal on a desktop)."));
    out.push_back(Entry("low_power_mode", "lowPowerMode", K::StaticProperty, {}, T::Bool,
        [](GameObject*, Args&) { return V(LowPowerMode()); }, "True while the phone's Low Power Mode or Battery Saver is on."));
    out.push_back(Entry("device_tier", "qualityTier", K::StaticProperty, {}, T::String,
        [](GameObject*, Args&) { return V(str::LowerAscii(hw::ProfileName(Tier().profile))); },
        "How capable this device is: \"low\", \"medium\" or \"high\" (the engine's automatic quality pick)."));
    out.push_back(Entry("device_model", "model", K::StaticProperty, {}, T::String,
        [](GameObject*, Args&) { return V(Device().model); }, "The device's model (\"Pixel 8\", \"iPhone16,1\"); \"\" on a desktop."));
    out.push_back(Entry("device_kind", "kind", K::StaticProperty, {}, T::String,
        [](GameObject*, Args&) { return V(std::string(hw::FormFactorName(Device().form))); },
        "\"phone\", \"tablet\", \"desktop\", \"console\" or \"web\"."));
}

} // namespace okay::mobile::detail
