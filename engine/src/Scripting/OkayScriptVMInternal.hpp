#pragma once
// Private to the OkayScriptVM*.cpp files: the script VM's value helpers, Runtime, the builtin table context and
// OkayScriptVM::Impl, shared by the topic files (OkayScriptVM_<Topic>.cpp) that register the builtin commands.
#include "okay/Core/SafeCast.hpp"
#include "okay/Scene/UIGallery.hpp"
#include "okay/Scene/UIStyleLib.hpp"
#include "okay/Components/UIWidgetsMore.hpp"
#include "okay/Scripting/OkayScriptVM.hpp"
#include "okay/Scripting/ScriptDebug.hpp"
#include "okay/Scripting/ScriptApiRegistry.hpp"
#include "okay/Modules/ModuleRegistry.hpp"
#include "okay/Scripting/ScriptBindings.hpp"
#include "FirstPersonHandsScript.hpp"
#include "okay/Components/VisualScriptComponent.hpp"
#include "okay/Components/UIAnimation.hpp"
#include "okay/Components/Ragdoll.hpp"
#include "okay/Components/TweenAnimation.hpp"
#include "okay/Scene/PropertyRegistry.hpp"
#include "okay/Components/ScriptComponent.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Core/Clipboard.hpp"
#include "okay/Core/DisplaySettings.hpp"
#include "okay/Core/GameLoop.hpp"
#include "okay/Input/Cursor.hpp"
#include "okay/Input/Gestures.hpp"
#include "okay/Scripting/ScriptUI.hpp"
#include "okay/Scene/Transform.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Layers.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "okay/Scene/SceneManager.hpp"
#include "okay/Physics/Physics2D.hpp"
#include "okay/Physics/Collider2D.hpp"
#include "okay/Physics/Rigidbody2D.hpp"
#include "okay/Physics/Rigidbody3D.hpp"
#include "okay/Physics/Physics3D.hpp"
#include "okay/Math/Vec2.hpp"
#include "okay/Components/Camera.hpp"
#include "okay/Components/VehicleController.hpp"
#include "okay/Components/VehicleSeat.hpp"
#include "okay/Components/CameraFollow.hpp"
#include "okay/Components/CinemachineBrain.hpp"
#include "okay/Components/VirtualCamera.hpp"
#include "okay/Components/Stats.hpp"
#include "okay/Components/SurvivalStats.hpp"
#include "okay/Components/Light.hpp"
#include "okay/Render/Lighting.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/Character.hpp"
#include "okay/Components/PlayerView.hpp"
#include "okay/Components/PlayerController.hpp"
#include "okay/Components/UITheme.hpp"          // grok/ui-theme
#include "okay/Components/UINavigation.hpp"     // SetUIFocus
#include "okay/Components/UIDamageNumbers.hpp"
#include "okay/Components/UIDialogueBox.hpp"
#include "okay/Components/ModelAnimator.hpp"
#include "okay/Render/ModelImport.hpp"
#include "okay/Script/AnimIkTools.hpp"
#include "okay/Components/AnimControl.hpp"
#include "okay/Components/AnimStateMachine.hpp"
#include "okay/Animation/HumanoidActions.hpp"
#include "okay/Components/BlendShapes.hpp"
#include "okay/Components/LimbIK.hpp"
#include "okay/Components/ChainIK.hpp"
#include "okay/Components/LookAtIK.hpp"
#include "okay/Components/AimIK.hpp"
#include "okay/Components/FullBodyIK.hpp"
#include "okay/Components/AimOffset.hpp"
#include "okay/Components/PoseCapture.hpp"
#include "okay/Components/ProceduralObjectHolding.hpp"
#include "okay/Components/ActionList.hpp"
#include "okay/Components/UIButton.hpp"
#include "okay/Components/ParticleSystem.hpp"
#include "okay/Components/SpriteAnimator.hpp"
#include "okay/Components/SpriteRenderer.hpp"
#include "okay/Net/NetworkManager.hpp"
#include "okay/Net/SessionTicket.hpp"
#include "okay/Components/NetValidator.hpp"
#include "okay/Platform/GameIpc.hpp"
#include "okay/Net/ServerBrowser.hpp"
#include "okay/Net/MatchResults.hpp"
#include "okay/Net/Matchmaker.hpp"
#include "okay/Components/NetworkSync.hpp"
#include "okay/Components/NetworkObject.hpp"
#include "okay/Net/Matchmaking.hpp"
#include "okay/Platform/Steam/Steam.hpp"
#include "okay/Platform/PlayFab/PlayFab.hpp"
#include "okay/Platform/Account/Account.hpp"
#include "okay/Components/UIImage.hpp"
#include "okay/Components/TextRenderer.hpp"
#include "okay/Components/AudioSource.hpp"
#include "okay/Components/MusicPlayer.hpp"
#include "okay/Components/UIProgressBar.hpp"
#include "okay/Components/UIColorPicker.hpp"   // grok/ui-color
#include "okay/Components/UIRadialProgress.hpp"   // grok/ui-hud
#include "okay/Components/Crosshair.hpp"          // grok/ui-hud
#include "okay/Components/UISlotGrid.hpp"         // grok/ui-hud
#include "okay/Components/UIToast.hpp"    // grok/ui-toast
#include "okay/Components/UIModal.hpp"    // grok/ui-toast
#include "okay/Components/UIElement.hpp"
#include "okay/Components/UISlider.hpp"
#include "okay/Components/UIToggle.hpp"
#include "okay/Components/UIInputField.hpp"
#include "okay/Components/UIDropdown.hpp"
#include "okay/Components/UITabs.hpp"
#include "okay/Components/UIScrollView.hpp"   // grok/ui-controls
#include "okay/Components/UITooltip.hpp"
#include "okay/Components/Tilemap.hpp"
#include "okay/Components/NPCController.hpp"
#include "okay/Components/NavMeshAgent.hpp"
#include "okay/Components/GridPathAgent2D.hpp"
#include "okay/Components/GridCostLayer.hpp"
#include "okay/Components/GridObstacle2D.hpp"
#include "okay/AI/Navigation.hpp"
#include "okay/Components/BehaviorTreeRunner.hpp"
#include "okay/Components/Spawner.hpp"
#include "okay/Components/BuildMode.hpp"
#include "okay/Components/LogicLinks.hpp"
#include "okay/Components/Crafting.hpp"
#include "okay/Components/MeleeAttacker.hpp"
#include "okay/Components/RangedWeapon.hpp"
#include "okay/Components/TopDownShooterController.hpp"
#include "okay/Combat/WeaponDefinition.hpp"
#include "okay/Components/Equipment.hpp"
#include "okay/Components/GridInventory.hpp"
#include "okay/Components/InventoryUI.hpp"
#include "okay/Components/ItemPickup.hpp"
#include "okay/Inventory/LootTable.hpp"
#include "okay/Audio/AudioMixer.hpp"
#include "okay/Core/Time.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Core/Localization.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Input/InputRecorder.hpp"
#include "okay/Input/Haptics.hpp"
#include "okay/Input/RemapModel.hpp"
#include "okay/Input/InputActions.hpp"
#include "okay/Input/PadProfiles.hpp"
#include "okay/Input/InputRuntime.hpp"
#include "okay/Components/LocalPlayerInput.hpp"
#include "okay/Input/InputAsset.hpp"
#include "okay/Core/SaveGame.hpp"
#include "okay/Core/GameSaves.hpp"
#include "okay/Core/SaveFramework.hpp"
#include "okay/Components/SequencePlayer.hpp"
#include "okay/Components/DialogueRunner.hpp"   // dialogue / story / quest builtins
#include "okay/Components/QuestLog.hpp"
#include "okay/Components/StoryState.hpp"
#include "okay/Render/Atmosphere.hpp"          // post_set / fog_set / weather_set
#include "okay/Components/WindZone.hpp"        // wind_speed / wind_set / wind_gust (docs/gameplay/wind.md)
#include "okay/Components/DayNightCycle.hpp"   // time_of_day
#include "okay/Components/Spline.hpp"
#include "okay/Components/LineRenderer.hpp"
#include "okay/Math/Mathf.hpp"
#include "okay/Core/Random.hpp"
#include "okay/Core/Prefs.hpp"
#include "okay/Core/DataAsset.hpp"
#include "okay/Core/SaveData.hpp"
#include "okay/Math/Easing.hpp"
#include "okayscript/Lexer.hpp"      // Tok, Token, ScriptError, Lexer (the engine-independent OkayScript core)
#include "okayscript/Parser.hpp"     // the OkayScript parser and syntax tree
#include "okayscript/BytecodeFile.hpp"   // precompiled scripts (.okbc): LoadProgram reads source or bytecode
#include "okayscript/Runtime.hpp"    // the interpreter core (a template over the value type)
#include "okayscript/detail/Support.hpp"
#include "okayscript/CoreBuiltins.hpp"    // the builtins the engine and the okayscript CLI share

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <vector>


#include "okay/Core/ScriptPaths.hpp"   // ScriptPathOk: the one gate for script-supplied file names

namespace okay {
// A file that used to live beside the game (before saves moved to the save
// folder): read it from there if the new place has nothing yet.
inline std::string ScriptReadPath(const std::string& name) {
    std::string p = Save::Resolve(name);
    if (p != name && !std::ifstream(p).good() && std::ifstream(name).good()) return name;
    return p;
}
} // namespace okay

namespace okay {
namespace script_vm {

using Value = vs::VsValue;

// FpHandsGet / FpHandsSet / FpHandsCall: FirstPersonHandsScript.hpp (the binding layer uses them too).

// Friendly key name -> Input char code (shared with the visual-script nodes).
inline char KeyCharFromName(const std::string& s) { return Input::KeyFromName(s); }

// JSON for to_json / from_json is the language core's (okayscript/include/okayscript/CoreBuiltins.hpp).

// ===================== Lexer =====================
// Tok, Token, ScriptError and Lexer live in the engine-independent OkayScript core (okayscript/include/okayscript/,
// target okayscript_lang); they were moved there unchanged. The engine VM uses them under its own names.
using okayscript::Tok;
using okayscript::Token;
using okayscript::ScriptError;
using okayscript::Lexer;

// ===================== The language core =====================
// The parser, syntax tree and interpreter are the engine-independent OkayScript core (okayscript/: Parser.hpp,
// Runtime.hpp), instantiated in OkayScriptVM.cpp for the engine's value (vs::VsValue). The engine adds its scene
// names, object references and components through its okayscript::BasicHost (EngineHooks in OkayScriptVM.cpp).
using Environment = okayscript::BasicEnvironment<Value>;
using okayscript::IsNullish;
using okayscript::detail::IsClassInstance;

// ---- Object references (#888 Findings 108 and 111) ----------------------------
// A reference to a scene object is the object's instance id (a VsValue object),
// not its name: spawned copies all share one name, so a name alone picks the
// first copy. A reference still prints, concatenates and compares with text as
// the object's name. A plain name (old scripts, "Enemy") still works and means
// the first object with that name, exactly as before.
inline Value ObjectRef(const GameObject* g) { return g ? Value::Object(g->InstanceId()) : Value{}; }
/// The object `v` refers to: by instance id first (nullptr once destroyed), else
/// by name in `s` (the first object with that name).
inline GameObject* ResolveObject(Scene* s, const Value& v) {
    if (v.IsObject()) return v.AsObjectId() ? GameObject::FromInstanceId(v.AsObjectId()) : nullptr;
    return s ? s->Find(v.AsString()) : nullptr;
}
/// A member of a referenced object: other.name, other.tag, other.transform (the
/// reference itself), other.transform.position, ... False when it isn't one.
inline bool ObjectMember(GameObject* o, const Value& ref, const std::string& prop, Value& out) {
    if (prop == "gameObject" || prop == "transform" || prop == "collider") { out = ref; return true; }
    if (prop == "name") { out = Value{o ? o->name : (ref.IsObject() ? std::string() : ref.AsString())}; return true; }
    if (!o) return false;
    if (prop == "tag") { out = Value{o->tag}; return true; }
    if (prop == "activeSelf" || prop == "active") { out = Value{(bool)o->active}; return true; }
    if (prop == "activeInHierarchy") { out = Value{o->ActiveInHierarchy()}; return true; }
    Transform* t = o->transform;
    if (!t) return false;
    if (prop == "position")      { out = Value{t->Position()}; return true; }
    if (prop == "localPosition") { out = Value{t->localPosition}; return true; }
    if (prop == "localScale")    { out = Value{t->localScale}; return true; }
    if (prop == "eulerAngles" || prop == "localEulerAngles") { out = Value{t->localRotation.ToEuler()}; return true; }
    if (prop == "forward") { out = Value{t->Forward()}; return true; }
    if (prop == "up")      { out = Value{t->Up()}; return true; }
    if (prop == "right")   { out = Value{t->Right()}; return true; }
    return false;
}
/// Write a member of a referenced object: door.transform.position = v,
/// other.transform.localScale = v, door.transform.position.x = 3. False when
/// `path` isn't one that can be written.
inline bool SetObjectMember(GameObject* o, std::string path, const Value& v) {
    if (!o) return false;
    if (path.rfind("transform.", 0) == 0) path = path.substr(10);
    Transform* t = o->transform;
    if (!t) return false;
    auto axis = [&](const std::string& base, Vec3 cur, Vec3& out) -> bool {
        if (path == base) { out = v.AsVec3(); return true; }
        if (path.size() == base.size() + 2 && path.compare(0, base.size(), base) == 0 && path[base.size()] == '.') {
            const char c = path.back();
            if (c == 'x') cur.x = v.AsFloat(); else if (c == 'y') cur.y = v.AsFloat(); else if (c == 'z') cur.z = v.AsFloat();
            else return false;
            out = cur; return true;
        }
        return false;
    };
    Vec3 nv;
    if (axis("position", t->Position(), nv))   { t->SetPosition(nv); return true; }
    if (axis("localPosition", t->localPosition, nv)) { t->localPosition = nv; return true; }
    if (axis("localScale", t->localScale, nv)) { t->localScale = nv; return true; }
    if (path == "eulerAngles" || path == "localEulerAngles") { t->localRotation = Quat::Euler(v.AsVec3()); return true; }
    return false;
}
/// While alive, the script's host acts as `o` (its gameObject and transform), so
/// a builtin written for "this object" (transform.Translate, add_force3, the
/// Animator calls, ...) runs on another object. Restores the host on exit.
struct ActAsObject {
    ScriptHost* h; Transform* t = nullptr; GameObject* g = nullptr;
    ActAsObject(ScriptHost* host, GameObject* o) : h(host && o && o != host->gameObject ? host : nullptr) {
        if (!h) return;
        t = h->transform; g = h->gameObject;
        h->gameObject = o; h->transform = o->transform;
    }
    ~ActAsObject() { if (h) { h->transform = t; h->gameObject = g; } }
    ActAsObject(const ActAsObject&) = delete;
    ActAsObject& operator=(const ActAsObject&) = delete;
};

struct Runtime;
/// Gives a new Runtime the engine's hooks and settings (OkayScriptVM.cpp).
void InitEngineRuntime(Runtime& rt);

struct Runtime : okayscript::BasicRuntime<Value> {
    ScriptHost* host = nullptr;
    /// ref.Method(args) on an object reference (other.SetActive(false),
    /// door.transform.Translate(1, 0, 0), other.GetComponent<Rigidbody>()).
    Value CallOnObject(const Value& ref, const std::string& method, std::vector<Value>& args);
    /// The engine's own dotted names (Time.deltaTime, transform.position, gameObject.name, Color.red, a component
    /// or object reference in a variable): read / write by their whole text. EngineHooks hands them to the core.
    Value EngineDotted(const std::string& name, bool& ok);
    bool EngineSetDotted(const std::string& name, const Value& v);

    // Details of the most recent raycast()/raycast3() call, exposed to scripts
    // through ray_object()/ray_x()/ray_dist()/... accessors.
    struct LastHit {
        bool hit = false;
        std::string object;
        float px = 0, py = 0, pz = 0;   // hit point
        float nx = 0, ny = 0, nz = 0;   // surface normal
        float dist = 0;
    };
    LastHit lastHit2D;
    LastHit lastHit3D;
    std::vector<LastHit> lastHitAll;    // raycast_all / raycast_all3, nearest first

    // Scheduled callbacks (after / every). interval == 0 means fire once.
    struct Timer { float remaining; float interval; std::string fn; bool dead; };
    std::vector<Timer> timers;

    // Destroy(obj, seconds): {seconds left, object reference or name ("" = this object)}.
    std::vector<std::pair<float, Value>> pendingDestroy;

    // ---- C#-style coroutines -------------------------------------------------
    // StartCoroutine(Routine()) runs Routine on its own thread, but only one side
    // runs at a time: each `yield return` hands control back to the game loop,
    // which resumes the routine when its wait is over (next frame,
    // WaitForSeconds, or another coroutine finishing). The routine's local scope
    // frames are parked while it waits so the shared scope stack stays balanced.
    struct CoroutineAbort {};
    struct Coroutine;   // defined in OkayScriptVM_Coroutine.cpp: it holds the thread, mutex and condition variable
    std::vector<std::unique_ptr<Coroutine>> coroutines;
    Coroutine* currentCo = nullptr;
    int nextCoId = 1;
    long long frame = 0;
    Runtime();
    ~Runtime();
    Coroutine* FindCo(int id);
    void Resume(Coroutine* co);
    // Called on the coroutine's own thread by `yield return`.
    void YieldCoroutine(float wait, bool nextFrame, int waitFor, Value cond = Value{}, bool condWhile = false, bool real = false);
    int StartCoroutine(const std::string& fn, std::vector<Value> args, std::vector<std::string> argNames = {});
    void StopCoroutine(Coroutine* co);
    void StopCoroutines(const std::string& fn);   // "" = all
    void ReapCoroutines();
    void TickCoroutines(float dt);

    /// Advance scheduled timers by dt and invoke any that come due. Once-timers
    /// are removed after firing; repeating ones re-arm by their interval.
    void TickTimers(float dt) {
        if (!(dt > 0.0f) || !std::isfinite(dt)) dt = 0.0f;   // a NaN or negative frame time would stop every timer for good
        std::vector<std::string> due;
        const float kEps = 1e-4f;                // absorb fp dust at the boundary
        for (auto& t : timers) {
            t.remaining -= dt;
            int guard = 0;                       // cap multi-fires on a big dt
            while (t.remaining <= kEps && guard++ < 64) {
                due.push_back(t.fn);
                if (t.interval > 0.0f) t.remaining += t.interval;
                else { t.dead = true; break; }
            }
        }
        timers.erase(std::remove_if(timers.begin(), timers.end(),
                                    [](const Timer& t) { return t.dead; }), timers.end());
        std::vector<Value> none;
        for (const auto& fn : due) if (functions.count(fn)) Call(fn, none);
    }

    /// Set a global from outside (the Inspector): converted to its declared type
    /// when it has one; a value that can't convert is ignored.
    void SetGlobalChecked(const std::string& n, const Value& v) {
        Environment& g = Global();
        auto k = g.kinds.find(n);
        if (k == g.kinds.end()) { g.vars[n] = v; return; }
        try { g.vars[n] = okayscript::CoerceToKind<Value>(k->second, v, n); } catch (const ScriptError&) {}
    }
};

// A component reference returned by GetComponent<T>(): the string "@T" for this
// object's own component, "@T#<instance id>" for another object's (other.GetComponent<T>()).
inline bool IsComponentRef(const Value& v) {
    return v.IsString() && v.AsString().size() > 1 && v.AsString()[0] == '@';
}
float RealFps();   // Time.fps and fps(): defined in OkayScriptVM.cpp

// The generic binding layer (okay/Scripting/ScriptBindings.hpp) behind a "@T" reference: the members the hand-written
// component builtins (OkayScriptVM_Scene.cpp) know come first, anything else reaches the component's generated
// methods and registry properties here. A wrong type or a refused value throws a ScriptError; false = no such member.
inline Component* BoundComponentOf(GameObject* g, const std::string& type, const scriptbind::ClassBinding** cls) {
    if (!g) return nullptr;
    *cls = scriptbind::FindClass(type);
    return *cls ? scriptbind::FindComponent(*g, **cls) : nullptr;
}
inline bool BoundGet(GameObject* g, const std::string& type, const std::string& prop, Value& out) {
    const scriptbind::ClassBinding* cls = nullptr;
    Component* c = BoundComponentOf(g, type, &cls);
    if (!c) return false;
    std::string err;
    const auto r = scriptbind::GetMember(scriptbind::MakeHandle(c, cls), prop, out, err);
    if (r == scriptbind::Result::Error) throw ScriptError(err);
    return r == scriptbind::Result::Ok;
}
inline bool BoundSet(GameObject* g, const std::string& type, const std::string& prop, const Value& v) {
    const scriptbind::ClassBinding* cls = nullptr;
    Component* c = BoundComponentOf(g, type, &cls);
    if (!c) return false;
    std::string err;
    const auto r = scriptbind::SetMember(scriptbind::MakeHandle(c, cls), prop, v, err);
    if (r == scriptbind::Result::Error) throw ScriptError(err);
    return r == scriptbind::Result::Ok;
}
inline bool BoundCall(GameObject* g, const std::string& type, const std::string& method, const std::vector<Value>& args, Value& out) {
    const scriptbind::ClassBinding* cls = nullptr;
    Component* c = BoundComponentOf(g, type, &cls);
    if (!c) return false;
    std::string err;
    const auto r = scriptbind::CallMethod(scriptbind::MakeHandle(c, cls), method, args, out, err);
    if (r == scriptbind::Result::Error) throw ScriptError(err);
    return r == scriptbind::Result::Ok;
}

// A function from the shared table (okay/Scripting/ScriptApiRegistry.hpp) as an OkayScript builtin. It is a
// named type so RegisterBuiltins can tell a shared function from a second, hand-written copy in the map.
struct SharedApiCall {
    std::shared_ptr<const ScriptApiEntry> entry;
    const Runtime* rt = nullptr;
    std::shared_ptr<bool> warned = std::make_shared<bool>(false);   // warn once per VM, not every frame
    Value operator()(std::vector<Value>& a) const {
        return CallScriptApiDynamic(*entry, rt->host ? rt->host->gameObject : nullptr, a, warned.get());
    }
};


// What the topic functions of OkayScriptVM::Impl (RegisterXxxBuiltins) share: the command table and the few
// small closures that more than one topic needs. Each topic copies the ones it uses at its top, so its body
// reads exactly as it did when it was part of one long function.
using BuiltinTable = decltype(Runtime::builtins);
struct HostTransformFn {
    Runtime* rt;
    Transform* operator()() const { return rt->host ? rt->host->transform : nullptr; }
};
struct HostObjectFn {
    Runtime* rt;
    GameObject* operator()() const { return rt->host ? rt->host->gameObject : nullptr; }
};
struct HostSceneFn {
    Runtime* rt;
    Scene* operator()() const { return (rt->host && rt->host->gameObject) ? rt->host->gameObject->scene() : nullptr; }
};
// An object reference resolves by its id; a name ("" / "self" = this object) by the first object with that name.
struct FindNamedFn {
    Runtime* rt;
    HostSceneFn sceneOf;
    GameObject* operator()(const Value& v) const {
        if (v.IsObject()) return ResolveObject(nullptr, v);
        const std::string n = v.AsString();
        if (n.empty() || n == "self") return rt->host ? rt->host->gameObject : nullptr;
        Scene* s = sceneOf(); return s ? s->Find(n) : nullptr;
    }
};
// alias("from", "to"): a second name for a builtin that is already registered.
struct BuiltinAliasFn {
    BuiltinTable* table;
    void operator()(const char* from, const char* to) const {
        auto it = table->find(to);
        if (it != table->end()) (*table)[from] = it->second;
    }
};
// aliasTargetFirst("from", "Okay.Area.fn"): an old name that takes the object first, as fn(widget, x, y), for a shared
// function that takes it last, as fn(x, y, widget). The call moves the first argument to the object's place, filling
// left-out optional arguments in between with their defaults, so both names run the same shared code. A first
// argument of "" or "self" means this object, as it did for the old built-ins.
struct TargetFirstCall {
    std::function<Value(std::vector<Value>&)> to;
    std::shared_ptr<const ScriptApiEntry> entry;
    Value operator()(std::vector<Value>& a) const {
        if (a.empty() || entry->params.empty()) return to(a);
        const std::size_t before = entry->params.size() - 1;   // the arguments ahead of the object
        // The old built-ins read "" and "self" as this object (FindNamedFn); the shared entry reads its default.
        const bool self = a[0].IsString() && (a[0].AsString().empty() || a[0].AsString() == "self");
        const Value target = self ? entry->params.back().def : a[0];
        std::vector<Value> r(a.begin() + 1, a.end());
        if (r.size() > before) r.resize(before);                // the old built-ins ignored extra arguments
        while (r.size() < before) {
            const ScriptApiParam& p = entry->params[r.size()];
            if (!p.optional) return to(r);                     // reports the missing argument
            r.push_back(p.def);
        }
        r.push_back(target);
        return to(r);
    }
};
struct BuiltinTargetFirstFn {
    BuiltinTable* table;
    void operator()(const char* from, const char* to) const {
        auto it = table->find(to);
        const ScriptApiEntry* e = FindScriptApi(to);
        if (it != table->end() && e) (*table)[from] = TargetFirstCall{it->second, std::make_shared<const ScriptApiEntry>(*e)};
    }
};
// aliasNameFirst("from", "Okay.Area.fn"): an old name that takes an optional object first, as fn("Guard", x, y, z) or
// fn(x, y, z), and answers yes / no as 1 / 0, for a shared function that takes the object last and answers a bool.
// A leading text or object reference is the object ("" and "self" mean this object); a leading number is the first
// argument. Extra arguments are dropped, as the old built-ins ignored them. aliasNameFirstIfExtra is the same for old
// names whose first argument is text anyway (a blackboard key): there the object comes first only when one is extra.
struct NameFirstCall {
    std::function<Value(std::vector<Value>&)> to;
    std::shared_ptr<const ScriptApiEntry> entry;
    bool onlyWhenExtra = false;   // the first argument is text too (a key): it is the object only when one is extra
    Value operator()(std::vector<Value>& a) const {
        if (entry->params.empty()) return to(a);
        const std::size_t before = entry->params.size() - 1;   // the arguments ahead of the object
        const bool named = !a.empty() && (a[0].IsString() || a[0].IsObject()) && (!onlyWhenExtra || a.size() > before);
        Value target = entry->params.back().def;
        if (named && !(a[0].IsString() && (a[0].AsString().empty() || a[0].AsString() == "self"))) target = a[0];
        const std::vector<Value> in(a.begin() + (named ? 1 : 0), a.end());
        // The arguments ahead of the object, as the shared call reads them: a vector is one vector or three numbers.
        std::vector<Value> r;
        std::size_t j = 0;
        for (std::size_t i = 0; i < before; ++i) {
            const ScriptApiParam& p = entry->params[i];
            if (j >= in.size()) {
                if (!p.optional) return NumberBool(to(r));    // reports the missing argument
                r.push_back(p.def);
                continue;
            }
            const bool numbers = p.type == ScriptApiType::Vector3 && !in[j].IsVec3();
            if (numbers && in.size() - j < 3) return NumberBool(to(r));   // a point needs all three numbers
            const std::size_t n = numbers ? 3 : 1;
            r.insert(r.end(), in.begin() + j, in.begin() + j + n);
            j += n;
        }
        r.push_back(target);
        return NumberBool(to(r));
    }
    Value NumberBool(Value v) const { return entry->ret == ScriptApiType::Bool ? Value{v.AsBool() ? 1.0f : 0.0f} : v; }
};
struct BuiltinNameFirstFn {
    BuiltinTable* table;
    bool onlyWhenExtra = false;
    void operator()(const char* from, const char* to) const {
        auto it = table->find(to);
        const ScriptApiEntry* e = FindScriptApi(to);
        if (it != table->end() && e) (*table)[from] = NameFirstCall{it->second, std::make_shared<const ScriptApiEntry>(*e), onlyWhenExtra};
    }
};
// aliasNumberBool("from", "Okay.Area.fn"): an old name with the same arguments as the shared function, whose yes / no
// answer was the number 1 / 0. The shared call answers a bool; this keeps the number for the old name.
struct NumberBoolCall {
    std::function<Value(std::vector<Value>&)> to;
    Value operator()(std::vector<Value>& a) const {
        Value v = to(a);
        return v.IsBool() ? Value{v.AsBool() ? 1.0f : 0.0f} : v;
    }
};
struct BuiltinNumberBoolFn {
    BuiltinTable* table;
    void operator()(const char* from, const char* to) const {
        auto it = table->find(to);
        if (it != table->end()) (*table)[from] = NumberBoolCall{it->second};
    }
};
template <class T> struct HostAnimFn {
    HostObjectFn self;
    T* operator()() const { return FindAnimComponent<T>(self()); }
};
struct BuiltinCtx {
    explicit BuiltinCtx(Runtime& r)
        : b(r.builtins), tf{&r}, go{&r}, sceneOf{&r}, findNamed{&r, HostSceneFn{&r}}, alias{&r.builtins}, aliasTargetFirst{&r.builtins}, aliasNameFirst{&r.builtins}, aliasNameFirstIfExtra{&r.builtins, true}, aliasNumberBool{&r.builtins},
          selfObj{&r}, charSelf{HostObjectFn{&r}}, modelSelf{HostObjectFn{&r}}, smSelf{HostObjectFn{&r}} {}
    BuiltinTable& b;
    HostTransformFn tf;
    HostObjectFn go;
    HostSceneFn sceneOf;
    FindNamedFn findNamed;
    BuiltinAliasFn alias;
    BuiltinTargetFirstFn aliasTargetFirst;
    BuiltinNameFirstFn aliasNameFirst;
    BuiltinNameFirstFn aliasNameFirstIfExtra;
    BuiltinNumberBoolFn aliasNumberBool;
    HostObjectFn selfObj;
    HostAnimFn<Character> charSelf;
    HostAnimFn<ModelAnimator> modelSelf;
    HostAnimFn<AnimStateMachine> smSelf;
};
} // namespace script_vm

using namespace script_vm;

// The engine's script debugger (okay/Scripting/ScriptDebug.hpp) on an OkayScript runtime: the core's statement hook
// (okayscript::BasicDebugHook, called before every statement) hands each place to ScriptDebugger::AtLine, and while it
// is stopped the debugger reads the call stack, locals and globals and works out watches through the core's Debug*
// functions (okayscript/detail/Debug.ipp). The hook is only set on the runtime while the debugger may stop
// (OkayScriptVM's entry points call Arm), so a game with no debugger pays one null test per statement.
struct OkayScriptDebugBridge final : okayscript::BasicDebugHook<Value>, scriptdbg::IDebugTarget {
    Runtime* rt = nullptr;
    // ---- BasicDebugHook ----
    bool Active() const override { return scriptdbg::ScriptDebugger::Get().Active(); }
    bool ErrorsActive() const override { return scriptdbg::ScriptDebugger::Get().ErrorsActive(); }
    void AtLine(okayscript::BasicRuntime<Value>&, int line, int depth) override {
        scriptdbg::ScriptDebugger::Get().AtLine(*this, "", line, depth);
    }
    void AtError(okayscript::BasicRuntime<Value>&, int line, const std::string& message) override {
        scriptdbg::ScriptDebugger::Get().AtError(*this, "", line, message);
    }
    // ---- IDebugTarget ----
    const char* Language() const override { return "okayscript"; }
    std::vector<scriptdbg::StackFrame> CallStack() override {
        std::vector<scriptdbg::StackFrame> out;
        for (const okayscript::DebugFrame& f : rt->DebugStack())
            out.push_back(scriptdbg::StackFrame{f.function, scriptdbg::ScriptDebugger::CurrentFile(), f.line});
        return out;
    }
    static scriptdbg::Variable Describe(const std::string& name, const Value& v) {
        const scriptdbg::ValueText t = scriptdbg::DescribeValue(v);
        return scriptdbg::Variable{name, t.value, t.type};
    }
    std::vector<scriptdbg::Variable> Locals(int frame) override {
        std::vector<scriptdbg::Variable> out;
        for (const auto& kv : rt->DebugLocals(frame)) out.push_back(Describe(kv.first, kv.second));
        return out;
    }
    std::vector<scriptdbg::Variable> Globals() override {
        std::vector<scriptdbg::Variable> out;
        for (const auto& kv : rt->DebugGlobals()) out.push_back(Describe(kv.first, kv.second));
        return out;
    }
    bool Evaluate(const std::string& expression, int frame, scriptdbg::Variable& out, std::string& error) override {
        Value v;
        if (!rt->DebugEvaluate(expression, frame, v, error)) return false;
        out = Describe(expression, v);
        return true;
    }
    /// Before a call into the script: hook the runtime up while the debugger may stop, unhook it otherwise.
    void Arm() { rt->debug = scriptdbg::ScriptDebugger::Get().WantsFreezableTick() ? this : nullptr; }
};

struct OkayScriptVM::Impl {
    // Every shared function under its OkayScript name and aliases. Runs first in RegisterBuiltins, so the
    // aliases made further down find it; the check at the end refuses a later hand-written copy.
    void InstallSharedApis() {
        ModuleRegistry::Get();   // modules add their functions before a script sees the table
        for (const ScriptApiEntry& e : ScriptApis()) {
            if (!e.module.empty() && !ModuleRegistry::Get().IsEnabled(e.module)) continue;
            auto shared = std::make_shared<const ScriptApiEntry>(e);
            SharedApiCall call{shared, &rt};
            rt.builtins[e.name] = call;
            for (const std::string& a : e.aliases) rt.builtins[a] = call;
        }
    }
    void CheckSharedApis() {
        for (const ScriptApiEntry& e : ScriptApis()) {
            if (!e.module.empty() && !ModuleRegistry::Get().IsEnabled(e.module)) continue;
            std::vector<std::string> names = e.aliases;
            names.push_back(e.name);
            for (const std::string& n : names) {
                auto it = rt.builtins.find(n);
                if (it != rt.builtins.end() && it->second.target<SharedApiCall>()) continue;
                NoteScriptApiDuplicate("OkayScript", n);
                rt.builtins[n] = SharedApiCall{std::make_shared<const ScriptApiEntry>(e), &rt};
            }
        }
    }

    Runtime rt;
    OkayScriptDebugBridge debugBridge;   // the debugger's view of rt (Arm before each call in)
    // Tweens and timers outlive a call; their callbacks check this so they do
    // nothing once the script is gone (its component removed or reloaded).
    std::shared_ptr<int> life = std::make_shared<int>(0);
    std::unique_ptr<okayscript::Program> program;   // the loaded source: functions, classes and lambdas point into it
    bool loaded = false;
    ~Impl() { rt.StopCoroutines(""); }   // unwind every suspended coroutine thread
    // "Bare mode": a script with NO functions at all — its top-level statements ARE the
    // per-frame loop. Lets a whole script be one line, e.g. `on_key_move(5)`. Setup-style
    // top-level code (globals) still runs once at load whenever any function is defined.
    bool bareMode = false;
    // In bare mode the top-level runs once at Load (so globals exist immediately,
    // as for any script) AND every frame. To keep the per-frame tick count the
    // same as before, the first bare Update skips the re-run that Load already did.
    bool bareSkipFirstUpdate = false;

    // Last network message popped by net_poll(), exposed via net_msg_* builtins.
    std::string netMsgChannel, netMsgData;
    float       netMsgFrom = 0.0f;
    // Last object RPC popped by net_obj_rpc_poll().
    std::string netObjRpcName, netObjRpcData;
    float       netObjRpcFrom = 0.0f;

    // The scene's NetworkManager, if any (multiplayer is opt-in per scene).
    NetworkManager* Net() {
        Scene* s = (rt.host && rt.host->gameObject) ? rt.host->gameObject->scene() : nullptr;
        return s ? s->FindObjectOfType<NetworkManager>() : nullptr;
    }
    // Find or create the scene's NetworkManager, wiring the host object as the
    // broadcast avatar and a default factory that mirrors remote peers as sprites.
    NetworkManager* EnsureNet() {
        if (NetworkManager* n = Net()) return n;
        if (!rt.host || !rt.host->gameObject || !rt.host->gameObject->scene()) return nullptr;
        Scene* s = rt.host->gameObject->scene();
        GameObject* netObj = s->CreateGameObject("__Network");
        NetworkManager* n = netObj->AddComponent<NetworkManager>();
        if (rt.host->transform) n->SetLocalAvatar(rt.host->transform, '@');
        n->SetRemoteFactory([s](std::uint32_t id, char) {
            GameObject* g = s->CreateGameObject("Peer" + std::to_string(id));
            g->AddComponent<SpriteRenderer>()->color = Color::FromBytes(230, 120, 90);
            return g;
        });
        return n;
    }

    void RegisterDebugBuiltins(BuiltinCtx& c);
    void RegisterScriptUiBuiltins(BuiltinCtx& c);
    void RegisterMotionHelperBuiltins(BuiltinCtx& c);
    void RegisterInputBuiltins(BuiltinCtx& c);
    void RegisterScoreSpawnBuiltins(BuiltinCtx& c);
    void RegisterObjectPoolBuiltins(BuiltinCtx& c);
    void RegisterNamedObjectBuiltins(BuiltinCtx& c);
    void RegisterNpcBuiltins(BuiltinCtx& c);
    void RegisterSpawnerBuiltins(BuiltinCtx& c);
    void RegisterBuildModeBuiltins(BuiltinCtx& c);
    void RegisterMovementHelperBuiltins(BuiltinCtx& c);
    void RegisterCameraControlBuiltins(BuiltinCtx& c);
    void RegisterCameraRigBuiltins(BuiltinCtx& c);
    void RegisterUiByNameBuiltins(BuiltinCtx& c);
    void RegisterUiRuntimeBuiltins(BuiltinCtx& c);
    void RegisterUiControlBuiltins(BuiltinCtx& c);
    void RegisterBody2DBuiltins(BuiltinCtx& c);
    void RegisterSpriteEffectBuiltins(BuiltinCtx& c);
    void RegisterAudioSaveBuiltins(BuiltinCtx& c);
    void RegisterDisplayBuiltins(BuiltinCtx& c);
    void RegisterStoryBuiltins(BuiltinCtx& c);
    void RegisterNavigationBuiltins(BuiltinCtx& c);
    void RegisterGridPathBuiltins(BuiltinCtx& c);
    void RegisterNavmeshQueryBuiltins(BuiltinCtx& c);
    void RegisterBehaviorTreeBuiltins(BuiltinCtx& c);
    void RegisterSplineBuiltins(BuiltinCtx& c);
    void RegisterMusicBuiltins(BuiltinCtx& c);
    void RegisterRaycast2DBuiltins(BuiltinCtx& c);
    void RegisterSceneLoadBuiltins(BuiltinCtx& c);
    void RegisterCharacterAnimBuiltins(BuiltinCtx& c);
    void RegisterAnimStateMachineBuiltins(BuiltinCtx& c);
    void RegisterBlendShapeBuiltins(BuiltinCtx& c);
    void RegisterIkBuiltins(BuiltinCtx& c);
    void RegisterInventoryBuiltins(BuiltinCtx& c);
    void RegisterNetworkBuiltins(BuiltinCtx& c);
    void RegisterMatchmakingQueueBuiltins(BuiltinCtx& c);
    void RegisterMatchResultBuiltins(BuiltinCtx& c);
    void RegisterServerBrowserBuiltins(BuiltinCtx& c);
    void RegisterSteamBuiltins(BuiltinCtx& c);
    void RegisterFriendsBuiltins(BuiltinCtx& c);
    void RegisterLobbyBuiltins(BuiltinCtx& c);
    void RegisterPlayFabBuiltins(BuiltinCtx& c);
    void RegisterAccountBuiltins(BuiltinCtx& c);
    void RegisterEasingBuiltins(BuiltinCtx& c);
    void RegisterBitsJsonStringBuiltins(BuiltinCtx& c);
    void RegisterTransformHelperBuiltins(BuiltinCtx& c);
    void RegisterPhysicsQueryBuiltins(BuiltinCtx& c);
    void RegisterMaterialEventBuiltins(BuiltinCtx& c);
    void RegisterMathUtilityBuiltins(BuiltinCtx& c);
    void RegisterTweenBuiltins(BuiltinCtx& c);
    void RegisterFriendlyAliasBuiltins(BuiltinCtx& c);
    void RegisterCsApiBuiltins(BuiltinCtx& c);
    void RegisterVehicleBuiltins(BuiltinCtx& c);
    void RegisterPlainAliasBuiltins(BuiltinCtx& c);
    void RegisterCsCompatBuiltins(BuiltinCtx& c);
    void RegisterCoroutineBuiltins(BuiltinCtx& c);
    void RegisterObjectLifecycleBuiltins(BuiltinCtx& c);
    void RegisterComponentAccessBuiltins(BuiltinCtx& c);
    void RegisterBuiltins();
};

} // namespace okay
