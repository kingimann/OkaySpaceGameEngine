// The engine's own entries in the shared script-function table (okay/Scripting/ScriptApiRegistry.hpp).
// Each function here is the ONLY binding of that feature: OkayScript reaches it by the snake_case name,
// the typed language (okayscript-next / C#) and the visual-script Engine API nodes by Type.Member.
// To add one, see docs/scripting/script_api_registry.md. Written for this engine from the behaviour of
// the two copies it replaces (OkayScriptVM's builtins and Script/EngineApi); no outside code.
#include "okay/Scripting/ScriptApiRegistry.hpp"
#include "okay/Audio/AudioMixer.hpp"
#include "okay/Components/UIAnchor.hpp"     // UICanvas: the Screen facts
#include "okay/Components/UISafeArea.hpp"   // UISafeInsets
#include "okay/Core/LiveUpdates.hpp"
#include "okay/Core/DeviceStatus.hpp"   // Device.*, Location.*, Input.gyroRate
#include "okay/Core/Log.hpp"
#include "okay/Core/SaveGame.hpp"
#include "okay/Core/Time.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Input/InputActions.hpp"
#include "okay/Math/Mathf.hpp"
#include "okay/Physics/Rigidbody2D.hpp"
#include "okay/Physics/Rigidbody3D.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include <cmath>
#include <cstdlib>
#include <utility>

namespace okay::automation::detail {
void AddScriptRunApi(std::vector<ScriptApiEntry>& out);   // engine/src/Automation/ScriptRun.cpp
}

namespace okay::okayapi {
// The OkayEngine API's code (OkayApi_*.cpp) that the older names below run: one copy of each job, two names for it
// (docs/status/duplicates_script_render.md, "Duplicates inside the shared layer").
vs::VsValue InputKeyHeld(GameObject*, std::vector<vs::VsValue>&);
vs::VsValue InputKeyPressed(GameObject*, std::vector<vs::VsValue>&);
vs::VsValue InputKeyReleased(GameObject*, std::vector<vs::VsValue>&);
vs::VsValue AudioSetGroupVolume(GameObject*, std::vector<vs::VsValue>&);
vs::VsValue AudioGroupVolume(GameObject*, std::vector<vs::VsValue>&);
vs::VsValue TimeSinceStart(GameObject*, std::vector<vs::VsValue>&);
vs::VsValue TimeFrame(GameObject*, std::vector<vs::VsValue>&);
} // namespace okay::okayapi

namespace okay::detail {

namespace {

using V = vs::VsValue;
using Args = std::vector<V>;
using T = ScriptApiType;

ScriptApiParam P(const char* name, T type) { return ApiParam(name, type); }
ScriptApiParam Opt(const char* name, T type, V def) { return ApiOptParam(name, type, std::move(def)); }

ScriptApiEntry Fn(const char* okay, const char* type, const char* member, std::vector<ScriptApiParam> params, T ret,
                  ScriptApiFn fn, const char* doc) {
    ScriptApiEntry e;
    e.name = okay; e.typedType = type; e.typedName = member; e.kind = ScriptApiKind::Function;
    e.params = std::move(params); e.ret = ret; e.fn = std::move(fn); e.doc = doc;
    return e;
}
ScriptApiEntry Method(const char* okay, const char* type, const char* member, std::vector<ScriptApiParam> params, T ret,
                      ScriptApiFn fn, const char* doc) {
    ScriptApiEntry e = Fn(okay, type, member, std::move(params), ret, std::move(fn), doc);
    e.kind = ScriptApiKind::Method;
    return e;
}
ScriptApiEntry Prop(const char* okay, const char* type, const char* member, T ret, ScriptApiFn fn, const char* doc) {
    ScriptApiEntry e = Fn(okay, type, member, {}, ret, std::move(fn), doc);
    e.kind = ScriptApiKind::StaticProperty;
    e.pure = true;
    return e;
}

// ---- Input ----
// Key names are Input::KeyFromName's ("space", "shift", "up", "f5", one letter or digit, any case). An
// unknown longer name acts as its first letter at run time (old OkayScript scripts rely on that); the typed
// language refuses a literal one when the script is checked.
std::string CheckKeyLiteral(int, const std::string& lit) {
    if (Input::IsKnownKeyName(lit)) return "";
    return "\"" + lit + "\" isn't a key name. Use one of: a-z, 0-9, space, enter, escape, tab, backspace, shift, "
           "ctrl, alt, up, down, left, right, f1-f12, insert, delete, home, end, pageup, pagedown";
}

std::string ActionArg(const Args& a) {   // by value: AsString() returns a temporary (ASan stack-use-after-return in CI, #1159)
    std::string n = a[0].AsString();
    if (!InputActions::Has(n))
        throw ScriptApiError("There's no input action called \"" + n + "\" (Move, Look, Jump, Sprint, Crouch, Fire, Aim, "
                             "Interact, Reload, Inventory, Pause, or one the game defined)");
    return n;
}
int PlayerArg(const Args& a) { const float p = a[1].AsFloat(); return std::isfinite(p) ? (int)p : -1; }

// ---- Physics ----
std::string NameOf(GameObject* g) { return g ? g->name : std::string("this object"); }
// The body a force call pushes: a 2D body first (what OkayScript did), else the 3D one.
template <class F2, class F3> void Push(GameObject* g, F2 on2d, F3 on3d) {
    if (!g) throw ScriptApiError("This script has no object to push");
    if (auto* b2 = g->GetComponent<Rigidbody2D>()) { on2d(*b2); return; }
    if (auto* b3 = g->GetComponent<Rigidbody3D>()) { on3d(*b3); return; }
    throw ScriptApiError("'" + g->name + "' has no Rigidbody (add one in the Inspector)");
}

// ---- Saves ----
Scene& SceneOf(GameObject* g) {
    Scene* s = g ? g->scene() : nullptr;
    if (!s) throw ScriptApiError("Saving and loading need a script running in a scene");
    return *s;
}

// ---- Audio ----

} // namespace

void RegisterCoreScriptApis(std::vector<ScriptApiEntry>& out) {
    auto add = [&out](ScriptApiEntry e) { out.push_back(std::move(e)); };
    okay::automation::detail::AddScriptRunApi(out);   // automation_call (engine/src/Automation/ScriptRun.cpp): only inside script.run

    // ---- Input: keys (the "game" reads: a typing key is off while a text field has the keyboard) ----
    {
        ScriptApiEntry k = Fn("key", "Input", "GetKey", {P("key", T::String)}, T::Bool,
            &okayapi::InputKeyHeld,   // Okay.Input.key_held
            "True while the key is held.");
        k.checkLiteral = CheckKeyLiteral;
        k.pure = true;
        add(k);
        ScriptApiEntry d = Fn("key_down", "Input", "GetKeyDown", {P("key", T::String)}, T::Bool,
            &okayapi::InputKeyPressed,   // Okay.Input.key_pressed
            "True on the frame the key is pressed.");
        d.checkLiteral = CheckKeyLiteral;
        d.pure = true;
        add(d);
        ScriptApiEntry u = Fn("key_up", "Input", "GetKeyUp", {P("key", T::String)}, T::Bool,
            &okayapi::InputKeyReleased,   // Okay.Input.key_released
            "True on the frame the key is released.");
        u.checkLiteral = CheckKeyLiteral;
        u.pure = true;
        add(u);
    }
    // ---- Input: game actions (InputActions), after the player's own rebinding; player -1 = any ----
    {
        auto action = [&](const char* okay, const char* member, bool (*any)(const std::string&),
                          bool (*one)(const std::string&, int), const char* doc) {
            ScriptApiEntry e = Fn(okay, "Input", member, {P("action", T::String), Opt("player", T::Int, V(-1.0f))}, T::Bool,
                [any, one](GameObject*, Args& a) {
                    const std::string& n = ActionArg(a);
                    const int p = PlayerArg(a);
                    return V(p < 0 ? any(n) : one(n, p));
                }, doc);
            e.typedMinParams = 1;
            e.pure = true;
            add(e);
        };
        action("action", "GetButton", &InputActions::Get, &InputActions::Get,
               "True while the action is held (\"Jump\", \"Fire\"...), on keyboard, mouse or controller. "
               "A player number (0-3) reads one controller's action.");
        action("action_down", "GetButtonDown", &InputActions::Down, &InputActions::Down, "True on the frame the action is pressed.");
        action("action_up", "GetButtonUp", &InputActions::Up, &InputActions::Up, "True on the frame the action is released.");
        ScriptApiEntry v = Fn("action_value", "Input", "GetActionValue", {P("action", T::String), Opt("player", T::Int, V(-1.0f))},
            T::Float,
            [](GameObject*, Args& a) {
                const std::string& n = ActionArg(a);
                const int p = PlayerArg(a);
                return V(p < 0 ? InputActions::Value(n) : InputActions::Value(n, p));
            }, "How far the action is pressed, 0 to 1 (a trigger can be part way).");
        v.typedMinParams = 1;
        v.pure = true;
        add(v);
    }
    // ---- Physics: forces on this object's body (2D or 3D) ----
    add(Method("add_force", "Rigidbody", "AddForce", {P("force", T::Vector3)}, T::Void,
        [](GameObject* g, Args& a) {
            const Vec3 f = a[0].AsVec3();
            Push(g, [&](Rigidbody2D& b) { b.AddForce(Vec2{f.x, f.y}); }, [&](Rigidbody3D& b) { b.AddForce(f); });
            return V();
        }, "Push it, over the next physics step (heavier bodies move less)."));
    add(Method("add_impulse", "Rigidbody", "AddImpulse", {P("impulse", T::Vector3)}, T::Void,
        [](GameObject* g, Args& a) {
            const Vec3 f = a[0].AsVec3();
            Push(g, [&](Rigidbody2D& b) { b.AddImpulse(Vec2{f.x, f.y}); }, [&](Rigidbody3D& b) { b.AddImpulse(f); });
            return V();
        }, "Kick it at once (a jump, a hit)."));
    add(Method("add_torque", "Rigidbody", "AddTorque", {P("torque", T::Vector3)}, T::Void,
        [](GameObject* g, Args& a) {
            const Vec3 t = a[0].AsVec3();
            Push(g, [&](Rigidbody2D& b) { b.AddTorque(t.z); }, [&](Rigidbody3D& b) { b.AddTorque(t); });
            return V();
        }, "Twist it around X / Y / Z (a 2D body turns by the Z part)."));
    // ---- Whole-game saves (SaveGame). OkayScript's slot defaults to "save1" and its yes / no answers are 1 / 0. ----
    {
        auto save = [&](ScriptApiEntry e) { e.boolAsNumber = e.ret == T::Bool; add(std::move(e)); };
        save(Fn("save_game", "SaveGame", "Save", {Opt("slot", T::String, V("save1")), Opt("label", T::String, V(""))}, T::Bool,
            [](GameObject* g, Args& a) {
                std::string err;
                const bool ok = SaveGame::Save(SceneOf(g), a[0].AsString(), a[1].AsString(), &err);
                if (!ok) Log::Warning("[script] save to slot '", a[0].AsString(), "' failed: ", err);
                return V(ok);
            }, "Save the game to a slot (\"1\", \"quick\"...) with a label for the load menu. False if it couldn't."));
        save(Fn("load_game", "SaveGame", "Load", {Opt("slot", T::String, V("save1"))}, T::Bool,
            [](GameObject* g, Args& a) {
                std::string err;
                const bool ok = SaveGame::Load(SceneOf(g), a[0].AsString(), &err);
                if (!ok) Log::Warning("[script] load of slot '", a[0].AsString(), "' failed: ", err);
                return V(ok);
            }, "Load a slot at the end of this frame. False if there's no save there."));
        ScriptApiEntry has = Fn("has_save", "SaveGame", "Exists", {Opt("slot", T::String, V("save1"))}, T::Bool,
            [](GameObject*, Args& a) { return V(SaveGame::Exists(a[0].AsString())); }, "True if the slot has a save.");
        has.aliases = {"save_exists"};
        has.pure = true;
        save(has);
        save(Fn("delete_save", "SaveGame", "Delete", {Opt("slot", T::String, V("save1"))}, T::Bool,
            [](GameObject*, Args& a) { return V(SaveGame::Delete(a[0].AsString())); }, "Delete the save in a slot."));
        ScriptApiEntry label = Fn("save_label", "SaveGame", "Label", {Opt("slot", T::String, V("save1"))}, T::String,
            [](GameObject*, Args& a) { return V(SaveGame::Info(a[0].AsString()).label); },
            "The label a slot was saved with (\"\" if empty).");
        label.pure = true;
        save(label);
        save(Prop("play_time", "SaveGame", "playTime", T::Float, [](GameObject*, Args&) { return V(SaveGame::PlayTime()); },
            "Seconds played, counting the time in the save that was loaded."));
    }
    // ---- Audio mixer groups ----
    add(Fn("set_group_volume", "Audio", "SetGroupVolume", {P("group", T::String), P("volume", T::Float)}, T::Void,
        &okayapi::AudioSetGroupVolume,   // Okay.Audio.set_group_volume
        "Set one group's volume, 0 to 1 (\"Music\", \"SFX\", \"UI\" or \"Voice\")."));
    {
        ScriptApiEntry gv = Fn("group_volume", "Audio", "GetGroupVolume", {P("group", T::String)}, T::Float,
            &okayapi::AudioGroupVolume, "One group's volume.");   // Okay.Audio.group_volume
        gv.pure = true;
        add(gv);
    }
    // ---- Time ----
    add(Prop("time", "Time", "time", T::Float, &okayapi::TimeSinceStart,   // Okay.Time.since_start
        "Seconds since the game started."));
    add(Prop("frame_count", "Time", "frameCount", T::Int, &okayapi::TimeFrame,   // Okay.Time.frame
        "Frames since the game started."));
    // ---- Screen (UICanvas holds the facts; the editor's device emulator reports the emulated phone) ----
    {
        ScriptApiEntry w = Prop("screen_w", "Screen", "width", T::Float, [](GameObject*, Args&) { return V(UICanvas::Width()); },
            "The screen's width in pixels.");
        w.aliases = {"screen_width"};
        add(w);
        ScriptApiEntry h = Prop("screen_h", "Screen", "height", T::Float, [](GameObject*, Args&) { return V(UICanvas::Height()); },
            "The screen's height in pixels.");
        h.aliases = {"screen_height"};
        add(h);
    }
    add(Prop("screen_dpi", "Screen", "dpi", T::Float, [](GameObject*, Args&) { return V(UICanvas::Dpi()); },
        "Screen pixels per inch (96 on a desktop): a button of dpi / 2.54 pixels is one centimetre wide."));
    add(Prop("screen_orientation", "Screen", "orientation", T::String, [](GameObject*, Args&) {
            static const char* kNames[] = {"portrait", "landscape_left", "portrait_upside_down", "landscape_right"};
            const int o = UICanvas::OrientationNow();
            return V(std::string(kNames[o >= 0 && o < 4 ? o : 0]));
        }, "\"portrait\", \"landscape_left\", \"portrait_upside_down\" or \"landscape_right\"."));
    add(Prop("safe_area_x", "Screen", "safeAreaX", T::Float, [](GameObject*, Args&) { return V(UISafeInsets().left * UICanvas::Width()); },
        "Left edge of the safe area (the part no notch, rounded corner or home bar covers), in pixels."));
    add(Prop("safe_area_y", "Screen", "safeAreaY", T::Float, [](GameObject*, Args&) { return V(UISafeInsets().top * UICanvas::Height()); },
        "Top edge of the safe area, in pixels from the top."));
    add(Prop("safe_area_w", "Screen", "safeAreaWidth", T::Float, [](GameObject*, Args&) {
            const UISafeInsetFractions& f = UISafeInsets();
            return V(std::fmax(0.0f, (1.0f - f.left - f.right) * UICanvas::Width()));
        }, "Width of the safe area in pixels."));
    add(Prop("safe_area_h", "Screen", "safeAreaHeight", T::Float, [](GameObject*, Args&) {
            const UISafeInsetFractions& f = UISafeInsets();
            return V(std::fmax(0.0f, (1.0f - f.top - f.bottom) * UICanvas::Height()));
        }, "Height of the safe area in pixels (the on-screen keyboard, when shown, is outside it)."));
    add(Prop("screen_dark_mode", "Screen", "darkMode", T::Bool, [](GameObject*, Args&) { return V(UICanvas::DarkTheme()); },
        "True when the device is set to its dark appearance."));
    add(Prop("keyboard_height", "Screen", "keyboardHeight", T::Float, [](GameObject*, Args&) { return V(UICanvas::KeyboardHeight()); },
        "Height in pixels of the on-screen keyboard covering the bottom of the screen (0 when hidden)."));
    // ---- Input: motion sensor ----
    add(Prop("device_acceleration", "Input", "acceleration", T::Vector3, [](GameObject*, Args&) {
            const Vec2 xy = Input::AccelerationXY();
            return V(Vec3{xy.x, xy.y, Input::AccelerationZ()});
        }, "Gravity as the device feels it, in g (upright: 0, -1, 0; flat face up: 0, 0, -1; no sensor: 0, 0, 0)."));
    add(Prop("device_gyro", "Input", "gyroRate", T::Vector3, [](GameObject*, Args&) {
            const float* g = device::Current().gyro;
            return V(Vec3{g[0], g[1], g[2]});
        }, "How fast the device is turning, radians a second about its x (across the screen), y (up) and z (out of the screen) axes; 0 with no gyroscope."));
    // ---- Device: battery, connection, language, volume, app pause (okay/Core/DeviceStatus.hpp; the editor's device simulator feeds it) ----
    add(Prop("battery_level", "Device", "batteryLevel", T::Float, [](GameObject*, Args&) { return V(device::Current().batteryLevel); },
        "Battery charge 0..1, or -1 when unknown (a desktop)."));
    add(Prop("battery_charging", "Device", "batteryCharging", T::Bool, [](GameObject*, Args&) { return V(device::Current().charging); },
        "True while the device is plugged in and charging."));
    add(Prop("network_reachability", "Device", "networkReachability", T::String, [](GameObject*, Args&) { return V(device::Current().connection); },
        "The connection: \"none\", \"cellular\", \"wifi\" or \"unknown\"."));
    add(Prop("system_language", "Device", "systemLanguage", T::String, [](GameObject*, Args&) { return V(device::Current().systemLanguage); },
        "The device's language code (\"en\", \"fr\", \"pt-BR\"), or \"\" when unknown."));
    add(Prop("device_volume", "Device", "volume", T::Float, [](GameObject*, Args&) { return V(device::Current().volume); },
        "The device's volume 0..1, or -1 when unknown. The volume buttons also call on_device_button(\"volume_up\" / \"volume_down\")."));
    add(Prop("app_paused", "Device", "appPaused", T::Bool, [](GameObject*, Args&) { return V(device::Current().appPaused); },
        "True while the app is in the background, the screen is locked or a call is on (on_application_pause(true) ran)."));
    // ---- Location ----
    add(Prop("location_enabled", "Location", "enabled", T::Bool, [](GameObject*, Args&) { return V(device::Current().locationOn); },
        "True when the location service is on and has a position."));
    add(Prop("location_latitude", "Location", "latitude", T::Float, [](GameObject*, Args&) { return V((float)device::Current().latitude); },
        "Latitude in degrees (north positive); 0 when there is no position."));
    add(Prop("location_longitude", "Location", "longitude", T::Float, [](GameObject*, Args&) { return V((float)device::Current().longitude); },
        "Longitude in degrees (east positive); 0 when there is no position."));
    add(Prop("location_accuracy", "Location", "accuracy", T::Float, [](GameObject*, Args&) { return V(device::Current().locationAccuracyM); },
        "How far off the position may be, in metres."));
    // ---- Live Updates (okay/Core/LiveUpdates.hpp): the exported game fills the hooks; elsewhere they answer "off" ----
    {
        using liveupdates::Current;
        auto pureFn = [&](ScriptApiEntry e) { e.pure = true; add(std::move(e)); };
        pureFn(Prop("live_update_status", "LiveUpdate", "status", T::String,
            [](GameObject*, Args&) { return V(Current().state ? Current().state() : std::string("off")); },
            "Live Updates state: \"off\", \"up-to-date\", \"checking\", \"downloading\", \"ready\" (a new version waits), \"offline\" or \"failed\"."));
        pureFn(Prop("live_update_progress", "LiveUpdate", "progress", T::Float,
            [](GameObject*, Args&) { return V(Current().progress ? Current().progress() : 1.0f); },
            "How far the content download is, 0 to 1 (1 when nothing is downloading)."));
        pureFn(Prop("live_update_version", "LiveUpdate", "version", T::Int,
            [](GameObject*, Args&) { return V((float)(Current().version ? Current().version() : 0.0)); },
            "The content version the game shows (0 = only the installed files)."));
        pureFn(Prop("live_update_pending", "LiveUpdate", "pendingVersion", T::Int,
            [](GameObject*, Args&) { return V((float)(Current().pending ? Current().pending() : 0.0)); },
            "A downloaded and checked content version waiting to be applied (0 = none)."));
        pureFn(Prop("live_update_message", "LiveUpdate", "message", T::String,
            [](GameObject*, Args&) { return V(Current().message ? Current().message() : std::string()); },
            "The last Live Updates status line, in plain words."));
        ScriptApiEntry apply = Fn("live_update_apply_now", "LiveUpdate", "ApplyPending", {}, T::Bool,
            [](GameObject*, Args&) { return V(Current().applyNow ? Current().applyNow() : false); },
            "Call between matches or on a menu: apply a waiting content version now (unless it was published for the next start). "
            "True if it was applied.");
        apply.boolAsNumber = true;
        add(apply);
        add(Fn("live_update_check", "LiveUpdate", "CheckNow", {}, T::Void,
            [](GameObject*, Args&) { if (Current().checkNow) Current().checkNow(); return V(); },
            "Look for a new content version now (it downloads in the background)."));
        add(Fn("live_update_set_in_match", "LiveUpdate", "SetInMatch", {P("playing", T::Bool)}, T::Void,
            [](GameObject*, Args& a) { if (Current().setInMatch) Current().setInMatch(a[0].AsBool()); return V(); },
            "Tell Live Updates a match is (true) or is not (false) being played; \"between-matches\" updates wait for false."));
        ScriptApiEntry val = Fn("live_config", "LiveUpdate", "GetValue", {P("key", T::String), Opt("fallback", T::String, V(""))}, T::String,
            [](GameObject*, Args& a) {
                const std::string k = a[0].AsString(), fb = a[1].AsString();
                return V(Current().value ? Current().value(k, fb) : fb);
            }, "A live config value now (remote settings and scheduled events), or the fallback when there is none.");
        val.typedMinParams = 1;
        pureFn(val);
        ScriptApiEntry num = Fn("live_config_number", "LiveUpdate", "GetNumber", {P("key", T::String), Opt("fallback", T::Float, V(0.0f))}, T::Float,
            [](GameObject*, Args& a) {
                const std::string k = a[0].AsString();
                const float fb = a[1].AsFloat();
                if (!Current().value) return V(fb);
                const std::string v = Current().value(k, std::string());
                char* end = nullptr;
                const float x = v.empty() ? fb : std::strtof(v.c_str(), &end);
                return V((end && *end == '\0' && std::isfinite(x)) ? x : fb);
            }, "A live config number now, or the fallback when there is none or it is not a number.");
        num.typedMinParams = 1;
        pureFn(num);
        ScriptApiEntry on = Fn("live_feature", "LiveUpdate", "IsOn", {P("key", T::String), Opt("fallback", T::Bool, V(false))}, T::Bool,
            [](GameObject*, Args& a) {
                const std::string k = a[0].AsString();
                const bool fb = a[1].AsBool();
                return V(Current().isOn ? Current().isOn(k, fb) : fb);
            }, "Whether a live feature toggle is on now (1, true, on, yes), or the fallback when it is not set.");
        on.typedMinParams = 1;
        on.boolAsNumber = true;
        pureFn(on);
    }
}

} // namespace okay::detail
