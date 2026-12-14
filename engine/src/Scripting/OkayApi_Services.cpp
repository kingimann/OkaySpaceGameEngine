// OkayEngine script API bodies: Events, Store, Scripts, Timer, Net, Scenes, Save, Inventory (docs/scripting/okay_api.md).
// These are the services scripts in different languages share: they go through the engine (IScriptVM for scripts,
// VisualScriptComponent for graphs, the scene's Scheduler, Net), so every language reaches the same ones.
// Written for this engine from its own classes; no other engine's code.
#include "OkayApiInternal.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "okay/Components/BehaviorTreeRunner.hpp"
#include "okay/Components/BuildMode.hpp"
#include "okay/Components/Crafting.hpp"
#include "okay/Components/DialogueRunner.hpp"
#include "okay/Components/Equipment.hpp"
#include "okay/Components/ActionList.hpp"
#include "okay/Components/GridInventory.hpp"
#include "okay/Components/Inventory.hpp"
#include "okay/Components/InventoryUI.hpp"
#include "okay/Components/ItemPickup.hpp"
#include "okay/Components/LogicLinks.hpp"
#include "okay/Components/QuestLog.hpp"
#include "okay/Components/ScriptComponent.hpp"
#include "okay/Components/Spawner.hpp"
#include "okay/Components/StoryState.hpp"
#include "okay/Components/VisualScriptComponent.hpp"
#include "okay/Core/EventBus.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Inventory/InventoryOps.hpp"
#include "okay/Inventory/ItemDatabase.hpp"
#include "okay/Inventory/LootTable.hpp"
#include "okay/Core/Random.hpp"
#include "okay/Core/Prefs.hpp"
#include "okay/Core/SaveData.hpp"
#include "okay/Core/SaveGame.hpp"
#include "okay/Core/SafeCast.hpp"
#include "okay/Core/ScriptPaths.hpp"
#include "okay/Core/Time.hpp"
#include "okay/Net/Net.hpp"
#include "okay/Net/NetworkManager.hpp"
#include "okay/Testing/ObjectPath.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_map>

namespace okay {

namespace okayapi {

namespace {
using Store = std::map<std::string, V>;
Store& ProgramStore() { static Store s; return s; }
Store* SceneStore(Scene* scene, bool make) {
    if (!scene) return &ProgramStore();
    std::shared_ptr<void>& slot = scene->ScriptStoreSlot();
    if (!slot) {
        if (!make) return nullptr;
        slot = std::make_shared<Store>();
    }
    return static_cast<Store*>(slot.get());
}

struct Listener { std::uint64_t object; std::string handler; };
std::unordered_map<std::string, std::vector<Listener>>& Listeners() { static std::unordered_map<std::string, std::vector<Listener>> l; return l; }

struct TimerRec { std::uint64_t owner; Scheduler::Handle handle; };
// Never freed: a timer's record is dropped when its scheduler task goes (Schedule), and a scene can be destroyed during
// static destruction, after a plain static map would already be gone.
std::unordered_map<int, TimerRec>& Timers() { static auto* t = new std::unordered_map<int, TimerRec>(); return *t; }
int g_nextTimer = 1;

GameObject* Me(GameObject* self, const V& v) { return NeedObject(self, v, self, "object"); }

// Call `handler(args)` on the object with this instance id, if it is still there.
void CallById(std::uint64_t id, const std::string& handler, const std::vector<V>& args) {
    if (GameObject* g = GameObject::FromInstanceId(id)) CallOnObject(g, handler, args);
}

int Schedule(GameObject* owner, float seconds, bool repeat, std::function<void()> fn) {
    if (!owner) throw ScriptApiError("a timer needs an object to belong to");
    Scene* s = owner->scene();
    if (!s) throw ScriptApiError("a timer needs its object to be in a scene");
    if (!std::isfinite(seconds) || seconds < 0.0f) throw ScriptApiError("a timer's seconds must be 0 or more");
    if (repeat && seconds <= 0.0f) throw ScriptApiError("a repeating timer needs more than 0 seconds");
    Scheduler::Options o;
    o.object = owner;
    o.tag = "okay-api";
    const int id = g_nextTimer++;
    // The record goes when the scheduler lets go of the task, however that happens: it ran once, it was cancelled, its
    // object was destroyed, its scene was cleared or freed. A record of a task that could never run again used to stay
    // until ResetServices, so every scene load with a repeating timer added one for good (lifecycle soak, LC-45).
    struct Forget {
        int id;
        explicit Forget(int i) : id(i) {}
        ~Forget() { Timers().erase(id); }
    };
    auto wrapped = [fn = std::move(fn), id, repeat, forget = std::make_shared<Forget>(id)] {
        if (!repeat) Timers().erase(id);
        fn();
    };
    Scheduler::Handle h = repeat ? s->scheduler().InvokeRepeating(seconds, wrapped, -1, o) : s->scheduler().Invoke(seconds, wrapped, o);
    if (h == Scheduler::InvalidHandle) return 0;
    Timers()[id] = {owner->InstanceId(), h};
    return id;
}

std::string PayloadText(const V& v) { return v.AsString(); }
}

int CallOnObject(GameObject* target, const std::string& function, const std::vector<V>& args, V* result, GameObject* sender) {
    if (!target || function.empty()) return 0;
    int ran = 0;
    const std::uint64_t id = target->InstanceId();
    // Copy the lists: a handler may add or remove components.
    std::vector<ScriptComponent*> scripts = target->GetComponents<ScriptComponent>();
    for (ScriptComponent* sc : scripts) {
        if (!GameObject::FromInstanceId(id)) break;
        IScriptVM* vm = sc ? sc->VM() : nullptr;
        if (!vm || !vm->HasEvent(function)) continue;
        std::string err;
        V r = vm->CallEventArgs(function, args, &err);
        if (!err.empty()) Log::Error("Script on '", target->name, "', ", function, ": ", err);
        if (result && ran == 0) *result = r;
        ++ran;
    }
    std::vector<VisualScriptComponent*> graphs = target->GetComponents<VisualScriptComponent>();
    std::string key = function;
    for (char& c : key) if (c == ' ' || c == '\t') c = '_';
    for (VisualScriptComponent* vc : graphs) {
        if (!GameObject::FromInstanceId(id)) break;
        if (!vc || !vc->Graph() || vc->Graph()->Entries("OnEvent:" + key).empty()) continue;
        vc->SendEvent(function, args.empty() ? V() : args[0], sender);
        ++ran;
    }
    return ran;
}

bool ObjectHasFunction(GameObject* target, const std::string& function) {
    if (!target) return false;
    for (ScriptComponent* sc : target->GetComponents<ScriptComponent>())
        if (sc && sc->VM() && sc->VM()->HasEvent(function)) return true;
    return false;
}

int After(GameObject* owner, float seconds, std::function<void()> fn) { return Schedule(owner, seconds, false, std::move(fn)); }
int Every(GameObject* owner, float seconds, std::function<void()> fn) { return Schedule(owner, seconds, true, std::move(fn)); }

bool CancelTimer(int timer) {
    auto it = Timers().find(timer);
    if (it == Timers().end()) return false;
    const TimerRec rec = it->second;
    Timers().erase(it);
    GameObject* owner = GameObject::FromInstanceId(rec.owner);
    return owner && owner->scene() && owner->scene()->scheduler().Cancel(rec.handle);
}

float TimerRemaining(int timer) {
    auto it = Timers().find(timer);
    if (it == Timers().end()) return -1.0f;
    GameObject* owner = GameObject::FromInstanceId(it->second.owner);
    if (!owner || !owner->scene()) return -1.0f;
    return owner->scene()->scheduler().Remaining(it->second.handle);
}

int Announce(const std::string& event, const V& payload) {
    auto it = Listeners().find(event);
    if (it == Listeners().end()) return 0;
    // Drop listeners whose object is gone, then call the rest (a copy: a handler may listen or ignore).
    auto& list = it->second;
    list.erase(std::remove_if(list.begin(), list.end(), [](const Listener& l) { return !GameObject::FromInstanceId(l.object); }),
               list.end());
    const std::vector<Listener> now = list;
    int heard = 0;
    for (const Listener& l : now)
        if (GameObject* g = GameObject::FromInstanceId(l.object)) heard += CallOnObject(g, l.handler, {payload}) > 0 ? 1 : 0;
    return heard;
}

void StoreSet(Scene* scene, const std::string& key, const V& v) { (*SceneStore(scene, true))[key] = v; }
V StoreGet(Scene* scene, const std::string& key, const V& fallback) {
    Store* s = SceneStore(scene, false);
    if (!s) return fallback;
    auto it = s->find(key);
    return it == s->end() ? fallback : it->second;
}
bool StoreHas(Scene* scene, const std::string& key) { Store* s = SceneStore(scene, false); return s && s->count(key); }
void StoreErase(Scene* scene, const std::string& key) { if (Store* s = SceneStore(scene, false)) s->erase(key); }

void ResetServices() {
    ProgramStore().clear();
    Listeners().clear();
    Timers().clear();
}

// Play mode starts and ends with empty script services (LC-49): EditorState::Play and Stop publish PlaySession, and
// what one session stored with set_global, listened for or timed never reaches edit mode or the next session.
const int g_playSessionReset = EngineBus().Subscribe<PlaySession>([](const PlaySession& e) {
    if (e.phase == PlaySession::Phase::Entering || e.phase == PlaySession::Phase::Stopped) ResetServices();
});

ServiceCounts CountServices() {
    ServiceCounts c;
    c.programStore = ProgramStore().size();
    for (const auto& kv : Listeners()) c.listeners += kv.second.size();
    c.timers = Timers().size();
    return c;
}

// ---- Events ----
V EventsSend(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[2]);
    return V((float)CallOnObject(g, a[0].AsString(), {a[1]}, nullptr, self));
}
V EventsSendAll(GameObject* self, Args& a) {
    Scene& s = NeedScene(self);
    std::vector<std::uint64_t> ids;
    for (const auto& o : s.Objects()) if (o && o->ActiveInHierarchy()) ids.push_back(o->InstanceId());
    int ran = 0;
    const std::string fn = a[0].AsString();
    for (std::uint64_t id : ids)
        if (GameObject* g = GameObject::FromInstanceId(id)) ran += CallOnObject(g, fn, {a[1]}, nullptr, self);
    return V((float)ran);
}
V EventsListen(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[2]);
    auto& list = Listeners()[a[0].AsString()];
    // Listeners whose object is gone go first: a scene loaded again listens again, and the old entries used to stay until
    // the event was next announced (lifecycle soak, LC-45).
    list.erase(std::remove_if(list.begin(), list.end(), [](const Listener& l) { return !GameObject::FromInstanceId(l.object); }),
               list.end());
    const std::string handler = a[1].AsString();
    for (const Listener& l : list) if (l.object == g->InstanceId() && l.handler == handler) return V();
    list.push_back({g->InstanceId(), handler});
    return V();
}
V EventsIgnore(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[2]);
    auto it = Listeners().find(a[0].AsString());
    if (it == Listeners().end()) return V();
    const std::string handler = a[1].AsString();
    auto& list = it->second;
    list.erase(std::remove_if(list.begin(), list.end(),
                              [&](const Listener& l) { return l.object == g->InstanceId() && l.handler == handler; }),
               list.end());
    return V();
}
V EventsAnnounce(GameObject*, Args& a) { return V((float)Announce(a[0].AsString(), a[1])); }

// ---- Store ----
V StoreSet(GameObject* self, Args& a) { StoreSet(&NeedScene(self), a[0].AsString(), a[1]); return V(); }
V StoreGet(GameObject* self, Args& a) { return StoreGet(&NeedScene(self), a[0].AsString(), a[1]); }
V StoreHas(GameObject* self, Args& a) { return V(StoreHas(&NeedScene(self), a[0].AsString())); }
V StoreErase(GameObject* self, Args& a) { StoreErase(&NeedScene(self), a[0].AsString()); return V(); }
V StoreSetGlobal(GameObject*, Args& a) { StoreSet(nullptr, a[0].AsString(), a[1]); return V(); }
V StoreGetGlobal(GameObject*, Args& a) { return StoreGet(nullptr, a[0].AsString(), a[1]); }
V StoreHasGlobal(GameObject*, Args& a) { return V(StoreHas(nullptr, a[0].AsString())); }

// ---- Scripts ----
V ScriptsCall(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[2]);
    const std::string fn = a[0].AsString();
    if (!ObjectHasFunction(g, fn)) throw ScriptApiError("no script on '" + g->name + "' has a function called '" + fn + "'");
    V r;
    for (ScriptComponent* sc : g->GetComponents<ScriptComponent>()) {
        if (!sc->VM() || !sc->VM()->HasEvent(fn)) continue;
        std::string err;
        r = sc->VM()->CallEventArgs(fn, {a[1]}, &err);
        if (!err.empty()) throw ScriptApiError(fn + " on '" + g->name + "' failed: " + err);
        break;
    }
    return r;
}
V ScriptsHas(GameObject* self, Args& a) { return V(ObjectHasFunction(Me(self, a[1]), a[0].AsString())); }
V ScriptsGet(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[1]);
    const std::string name = a[0].AsString();
    for (ScriptComponent* sc : g->GetComponents<ScriptComponent>()) {
        if (!sc->VM()) continue;
        const std::vector<std::string> names = sc->VM()->GlobalNames();
        if (names.empty() || std::find(names.begin(), names.end(), name) != names.end()) return sc->VM()->GetGlobal(name);
    }
    throw ScriptApiError("no script on '" + g->name + "' has a setting called '" + name + "'");
}
V ScriptsSet(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[2]);
    const std::string name = a[0].AsString();
    for (ScriptComponent* sc : g->GetComponents<ScriptComponent>()) {
        if (!sc->VM()) continue;
        const std::vector<std::string> names = sc->VM()->GlobalNames();
        if (names.empty() || std::find(names.begin(), names.end(), name) != names.end()) { sc->VM()->SetGlobal(name, a[1]); return V(); }
    }
    throw ScriptApiError("no script on '" + g->name + "' has a setting called '" + name + "'");
}

// ---- Timer ----
V TimerAfter(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[2]);
    const std::uint64_t id = g->InstanceId();
    const std::string h = a[1].AsString();
    return V((float)Schedule(g, a[0].AsFloat(), false, [id, h] { CallById(id, h, {}); }));
}
V TimerEvery(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[2]);
    const std::uint64_t id = g->InstanceId();
    const std::string h = a[1].AsString();
    return V((float)Schedule(g, a[0].AsFloat(), true, [id, h] { CallById(id, h, {}); }));
}
V TimerCancel(GameObject*, Args& a) { return V(CancelTimer(IntArg(a[0]))); }
V TimerRemaining(GameObject*, Args& a) { return V(TimerRemaining(IntArg(a[0]))); }

// ---- Net ----
namespace {
const char* kCallEvent = "__okay_call";
// The receiving side of call_everywhere: "path\nfunction\npayload" -> run it on the object with that path.
void EnsureCallRelay() {
    static NetworkManager* relayedOn = nullptr;
    NetworkManager* m = Net::Manager();
    if (!m || m == relayedOn) return;
    relayedOn = m;
    Net::On(kCallEvent, [](std::uint32_t, const std::string& data) {
        const std::size_t a = data.find('\n'), b = a == std::string::npos ? a : data.find('\n', a + 1);
        if (b == std::string::npos) return;
        NetworkManager* nm = Net::Manager();
        Scene* s = nm && nm->gameObject ? nm->gameObject->scene() : nullptr;
        if (!s) return;
        GameObject* g = s->FindByPath(data.substr(0, a));
        if (g) CallOnObject(g, data.substr(a + 1, b - a - 1), {V(data.substr(b + 1))});
    });
}
}
V NetHost(GameObject*, Args& a) {
    const int port = IntArg(a[0]);
    if (port < 0 || port > 65535) throw ScriptApiError("a port is a number from 1 to 65535 (0 = the default)");
    const bool ok = port == 0 ? Net::Host() : Net::Host((std::uint16_t)port);
    if (ok) EnsureCallRelay();
    return V(ok);
}
V NetJoin(GameObject*, Args& a) { const bool ok = Net::Join(a[0].AsString()); if (ok) EnsureCallRelay(); return V(ok); }
V NetLeave(GameObject*, Args&) { Net::Leave(); return V(); }
V NetIsHost(GameObject*, Args&) { return V(Net::IsHost()); }
V NetConnected(GameObject*, Args&) { return V(Net::IsConnected()); }
V NetMyId(GameObject*, Args&) { return V((float)Net::MyId()); }
V NetPlayerCount(GameObject*, Args&) { return V((float)Net::Players().size()); }
V NetSend(GameObject*, Args& a) { return V(Net::Send(a[0].AsString(), PayloadText(a[1]))); }
V NetSendTo(GameObject*, Args& a) {
    const int p = IntArg(a[0]);
    if (p < 0) throw ScriptApiError("a player number is 0 or more");
    return V(Net::SendTo((std::uint32_t)p, a[1].AsString(), PayloadText(a[2])));
}
V NetListen(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[2]);
    if (!Net::Manager()) throw ScriptApiError("there's no network game (call Okay.Net.host or Okay.Net.join, or add a NetworkManager)");
    EnsureCallRelay();
    const std::uint64_t id = g->InstanceId();
    const std::string handler = a[1].AsString();
    return V((float)Net::On(a[0].AsString(), [id, handler](std::uint32_t from, const std::string& data) {
        CallById(id, handler, {V(data), V((float)from)});
    }));
}
V NetCallEverywhere(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[2]);
    const std::string fn = a[0].AsString();
    if (fn.find('\n') != std::string::npos) throw ScriptApiError("a function name can't have a line break");
    CallOnObject(g, fn, {a[1]});
    if (!Net::Manager()) return V(false);
    EnsureCallRelay();
    return V(Net::Send(kCallEvent, testing::ObjectPath(g) + "\n" + fn + "\n" + PayloadText(a[1])));
}
V NetSetShared(GameObject*, Args& a) { Net::SetVar(a[0].AsString(), a[1].AsString()); return V(); }
V NetShared(GameObject*, Args& a) { return V(Net::GetVar(a[0].AsString())); }
V NetSpawn(GameObject*, Args& a) {
    const std::string prefab = a[0].AsString();
    if (!ScriptAssetPathOk(prefab, "Okay.Net.spawn")) throw ScriptApiError("'" + prefab + "' is not a file inside the game");
    return Obj(Net::Spawn(prefab, a[1].AsVec3()));
}
V NetPing(GameObject*, Args&) { return V(Net::Ping()); }

// ---- Scenes ----
namespace {
std::string ScenePath(const V& v, const char* api) {
    const std::string p = v.AsString();
    if (!ScriptAssetPathOk(p, api)) throw ScriptApiError("'" + p + "' is not a scene file inside the game");
    return SceneSerializer::GameFile(p);
}
int BeginLoad(GameObject* self, const std::string& path, bool additive, const Vec3& offset, const std::string& handler,
              GameObject* target) {
    Scene& s = NeedScene(self);
    Scene::AsyncLoadOptions o;
    o.additive = additive;
    o.offset = offset;
    if (!handler.empty()) {
        const std::uint64_t id = target ? target->InstanceId() : 0;
        o.onDone = [id, handler](bool ok) { CallById(id, handler, {V(ok)}); };
    }
    return s.BeginAsyncLoad(path, std::move(o));
}
}
V ScenesName(GameObject* self, Args&) { return V(NeedScene(self).Name()); }
V ScenesLoad(GameObject* self, Args& a) { NeedScene(self).RequestLoad(ScenePath(a[0], "Okay.Scenes.load")); return V(); }
V ScenesLoadOverTime(GameObject* self, Args& a) {
    return V((float)BeginLoad(self, ScenePath(a[0], "Okay.Scenes.load_over_time"), false, Vec3::Zero, a[1].AsString(),
                              ObjectArg(self, a[2], self)));
}
V ScenesAdd(GameObject* self, Args& a) {
    return V((float)BeginLoad(self, ScenePath(a[0], "Okay.Scenes.add"), true, a[1].AsVec3(), a[2].AsString(),
                              ObjectArg(self, a[3], self)));
}
V ScenesUnload(GameObject* self, Args& a) { return V(NeedScene(self).UnloadAdditive(IntArg(a[0]))); }
V ScenesProgress(GameObject* self, Args& a) { return V(NeedScene(self).LoadProgress(IntArg(a[0]))); }
V ScenesIsLoaded(GameObject* self, Args& a) { return V(NeedScene(self).IsLoaded(IntArg(a[0]))); }
V ScenesObjectCount(GameObject* self, Args&) { return V((float)NeedScene(self).Objects().size()); }

// ---- Save ----
namespace {
std::string SlotOf(const V& v) {
    const std::string s = v.AsString();
    if (!ScriptPathOk(s, "Okay.Save")) throw ScriptApiError("'" + s + "' can't be a save slot name");
    return s;
}
}
V SaveSave(GameObject* self, Args& a) {
    std::string err;
    const bool ok = SaveGame::Save(NeedScene(self), SlotOf(a[0]), a[1].AsString(), &err);
    if (!ok) Log::Warning("[script] save to slot '", a[0].AsString(), "' failed: ", err);
    return V(ok);
}
V SaveLoad(GameObject* self, Args& a) {
    std::string err;
    const bool ok = SaveGame::Load(NeedScene(self), SlotOf(a[0]), &err);
    if (!ok) Log::Warning("[script] load of slot '", a[0].AsString(), "' failed: ", err);
    return V(ok);
}
V SaveExists(GameObject*, Args& a) { return V(SaveGame::Exists(SlotOf(a[0]))); }
V SaveErase(GameObject*, Args& a) { return V(SaveGame::Delete(SlotOf(a[0]))); }
V SaveLabel(GameObject*, Args& a) { return V(SaveGame::Info(SlotOf(a[0])).label); }
V SavePlayTime(GameObject*, Args&) { return V(SaveGame::PlayTime()); }
V SaveSetSetting(GameObject*, Args& a) {
    const std::string k = a[0].AsString();
    const V& v = a[1];
    if (v.IsBool()) Prefs::SetBool(k, v.AsBool());
    else if (v.IsNumber()) Prefs::SetFloat(k, v.AsFloat());
    else if (v.IsVec3()) Prefs::SetVec3(k, v.AsVec3());
    else Prefs::SetString(k, v.AsString());
    return V();
}
V SaveSetting(GameObject*, Args& a) {
    const std::string k = a[0].AsString();
    const V& fb = a[1];
    if (!Prefs::Has(k)) return fb;
    if (fb.IsBool()) return V(Prefs::GetBool(k, fb.AsBool()));
    if (fb.IsVec3()) return V(Prefs::GetVec3(k, fb.AsVec3()));
    if (fb.IsNumber() && !(fb.AsFloat() == 0.0f && Prefs::GetString(k).find_first_not_of("-+.0123456789eE") != std::string::npos))
        return V(Prefs::GetFloat(k, fb.AsFloat()));
    return V(Prefs::GetString(k));
}
V SaveWriteSettings(GameObject*, Args&) { return V(Prefs::Save(Save::Resolve("game.okayprefs"))); }

// ---- Inventory, crafting, building ----
// The item by id, old name or display name, as the item database maps them.
static std::string ItemId(const V& v) { return ItemDatabase::Get().Resolve(v.AsString()); }
// The object's Inventory: on it, else on its root (a weapon or a hand reaches the carrier's bag).
static Inventory& InvOf(GameObject* self, const V& target) {
    GameObject* g = Me(self, target);
    if (Inventory* inv = ItemPickup::InventoryOf(g)) return *inv;
    throw ScriptApiError("'" + g->name + "' has no Inventory (add one in the Inspector)");
}
V InventoryAdd(GameObject* self, Args& a) {
    const int n = IntArg(a[1]);
    if (n <= 0) throw ScriptApiError("add at least 1 item");
    return V(InvOf(self, a[2]).Add(ItemId(a[0]), n));
}
V InventoryTake(GameObject* self, Args& a) {
    const int n = IntArg(a[1]);
    if (n <= 0) throw ScriptApiError("take at least 1 item");
    Inventory& inv = InvOf(self, a[2]);
    const std::string item = ItemId(a[0]);
    return V(inv.Count(item) >= n && inv.Remove(item, n));   // all or nothing
}
V InventoryCount(GameObject* self, Args& a) { return V((float)InvOf(self, a[1]).Count(ItemId(a[0]))); }
V InventoryIsFull(GameObject* self, Args& a) { return V(InvOf(self, a[0]).IsFull()); }
V InventoryEmptyOut(GameObject* self, Args& a) { InvOf(self, a[0]).Clear(); return V(); }
V InventoryHas(GameObject* self, Args& a) { return V(InvOf(self, a[2]).Has(ItemId(a[0]), IntArg(a[1]))); }
V InventorySlot(GameObject* self, Args& a) {
    // An answer even without an Inventory: scripts read slot[0] and slot[1] straight away.
    Inventory* inv = ItemPickup::InventoryOf(ObjectArg(self, a[1], self));
    const int i = IntArg(a[0]);
    const bool full = inv && i >= 0 && i < (int)inv->slots.size() && !Inventory::Empty(inv->slots[i]);
    V v = V::MakeArray();
    v.AsArray()->push_back(V(full ? inv->slots[i].item : std::string()));
    v.AsArray()->push_back(V(full ? (float)inv->slots[i].count : 0.0f));
    return v;
}
V InventorySetSlot(GameObject* self, Args& a) {
    Inventory& inv = InvOf(self, a[3]);
    const int i = IntArg(a[0]);
    if (i < 0 || (inv.capacity > 0 && i >= inv.capacity) || i > 4096) return V(false);
    const std::string item = ItemId(a[1]);
    const long long n = std::min<long long>(IntArg(a[2]), inv.StackCap(item));
    if ((int)inv.slots.size() <= i) inv.slots.resize(i + 1);
    inv.slots[i] = (item.empty() || n <= 0) ? Inventory::Slot{} : Inventory::Slot{item, (int)n, {}};
    inv.NotifyChanged();
    return V(true);
}
V InventoryCapacity(GameObject* self, Args& a) { return V((float)InvOf(self, a[0]).capacity); }
V InventoryMoveStack(GameObject* self, Args& a) {
    Inventory& inv = InvOf(self, a[3]);
    return V(InventoryOps::Move(&inv, IntArg(a[0]), &inv, IntArg(a[1]), IntArg(a[2]), InventoryOps::UsableSlots(inv)).Ok());
}
V InventoryGive(GameObject* self, Args& a) {
    Inventory& src = InvOf(self, a[3]);
    GameObject* to = NeedObject(self, a[0], nullptr, "receiver");
    Inventory* dst = ItemPickup::InventoryOf(to);
    if (!dst) throw ScriptApiError("'" + to->name + "' has no Inventory to give to (add one in the Inspector)");
    if (dst == &src) return V(0.0f);
    const std::string item = ItemId(a[1]);
    int left = IntArg(a[2]), moved = 0;
    for (Inventory::Slot& s : src.slots) {   // stack by stack, keeping each stack's own data
        if (left <= 0) break;
        if (Inventory::Empty(s) || s.item != item) continue;
        Inventory carried;
        carried.slots.push_back(Inventory::Slot{s.item, std::min(left, s.count), s.data});
        const int want = carried.slots[0].count;
        const InvResult r = InventoryOps::Transfer(&carried, 0, dst);
        s.count -= r.moved; moved += r.moved; left -= r.moved;
        if (s.count <= 0) s = Inventory::Slot{};
        if (r.moved < want) break;   // the receiver is full
    }
    if (moved > 0) src.NotifyChanged();
    return V((float)moved);
}
namespace {
// The object's Equipment (on it or its root) and the slot with this name.
Equipment& WornOf(GameObject* g) {
    if (Equipment* eq = Equipment::Of(g)) return *eq;
    throw ScriptApiError("'" + g->name + "' has no Equipment (add one in the Inspector)");
}
int WornSlot(const Equipment& eq, const V& name, GameObject* g) {
    const int slot = eq.Find(name.AsString());
    if (slot < 0) throw ScriptApiError("'" + g->name + "' has no equipment slot called '" + name.AsString() + "'");
    return slot;
}
}
V InventoryEquip(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[2]);
    Equipment& eq = WornOf(g);
    const int slot = WornSlot(eq, a[0], g);
    Inventory& inv = InvOf(self, a[2]);
    const std::string item = ItemId(a[1]);
    for (int i = 0; i < (int)inv.slots.size(); ++i)
        if (!Inventory::Empty(inv.slots[i]) && inv.slots[i].item == item) return V(eq.EquipFrom(inv, i, slot).Ok());
    return V(false);
}
V InventoryUnequip(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[1]);
    Equipment& eq = WornOf(g);
    const int slot = WornSlot(eq, a[0], g);
    return V(eq.Unequip(slot, InvOf(self, a[1])).Ok());
}
V InventoryEquipped(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[1]);
    Equipment& eq = WornOf(g);
    return V(eq.ItemIn(WornSlot(eq, a[0], g)));
}
V InventoryDrop(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[2]);
    Inventory& inv = InvOf(self, a[2]);
    Scene* sc = g->scene();
    if (!sc || !g->transform) throw ScriptApiError("'" + g->name + "' is not in a scene, so there is no ground to drop on");
    const std::string item = ItemId(a[0]);
    const Vec3 pos = g->transform->Position() + g->transform->Forward() * 1.2f;   // just in front of the object
    int left = IntArg(a[1]), dropped = 0;
    for (int i = 0; i < (int)inv.slots.size() && left > 0; ++i) {
        if (Inventory::Empty(inv.slots[i]) || inv.slots[i].item != item) continue;
        const ItemInstanceData data = inv.slots[i].data;
        const int k = std::min(left, inv.slots[i].count);
        if (!InventoryOps::Drop(&inv, i, k).Ok()) break;
        ItemPickup::Spawn(*sc, item, k, data, pos);
        dropped += k; left -= k;
    }
    return V((float)dropped);
}
V InventoryCraft(GameObject* self, Args& a) {
    const int n = std::max(1, IntArg(a[1]));   // fewer than 1 crafts once, as craft always did
    return V(Need<Crafting>(Me(self, a[2]), "Crafting").Craft(ItemId(a[0]), n));
}
V InventoryCanCraft(GameObject* self, Args& a) { return V(Need<Crafting>(Me(self, a[1]), "Crafting").CanCraft(ItemId(a[0]))); }
V InventoryItemInfo(GameObject*, Args& a) {
    const ItemDefinition* d = ItemDatabase::Get().Find(ItemId(a[0]));
    if (!d) return V(std::string());
    const std::string f = a[1].AsString();
    if (f == "name") return V(d->DisplayName());
    if (f == "description") return V(d->description);
    if (f == "icon") return V(d->icon);
    if (f == "category") return V(d->category);
    if (f == "weight") return V(d->weight);
    if (f == "stack") return V((float)d->maxStack);
    if (f == "rarity") return V((float)d->rarity);
    if (f == "equip") return V(std::string(EquipSlotName(d->equip)));
    if (f == "use") return V(d->useAction);
    if (f == "prefab") return V(d->worldPrefab);
    if (f == "width") return V((float)d->gridW);
    if (f == "height") return V((float)d->gridH);
    return V(d->Custom(f));   // a custom value by its key ("" when the item has none)
}
V InventorySpawnPickup(GameObject* self, Args& a) {
    GameObject* g = ItemPickup::Spawn(NeedScene(self), ItemId(a[0]), std::max(1, IntArg(a[1])), {}, a[2].AsVec3());
    return V(g ? g->name : std::string());
}
V InventoryRollLoot(GameObject* self, Args& a) {
    GameObject* t = Me(self, a[1]);
    Inventory* inv = ItemPickup::InventoryOf(t);
    GridInventory* grid = t->GetComponent<GridInventory>();
    int n = 0;
    for (const auto& st : LootTable::Cached(a[0].AsString()).Roll(Random::Shared())) {
        n += st.count;
        int left = st.count;
        if (inv) left = inv->AddPartial(st.item, left);
        else if (grid) for (; left > 0 && grid->AddDefined(st.item, 1) >= 0; --left) {}
        // What does not fit lands at the object's feet.
        if (left > 0 && t->scene() && t->transform) ItemPickup::Spawn(*t->scene(), st.item, left, {}, t->transform->Position());
    }
    return V((float)n);
}

// ---- Behavior ----
V BehaviorSetValue(GameObject* self, Args& a) {
    Need<BehaviorTreeRunner>(Me(self, a[2]), "BehaviorTreeRunner").blackboard.Set(a[0].AsString(), BtValue::FromVs(a[1]));
    return V(true);
}
V BehaviorValue(GameObject* self, Args& a) {
    const BtValue* v = Need<BehaviorTreeRunner>(Me(self, a[1]), "BehaviorTreeRunner").blackboard.Find(a[0].AsString());
    return v ? v->ToVs() : V();
}
V BehaviorRun(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[1]);
    BehaviorTreeRunner* r = g->GetComponent<BehaviorTreeRunner>();
    if (!r) r = g->AddComponent<BehaviorTreeRunner>();
    const std::string tree = a[0].AsString();
    if (!tree.empty()) {
        std::string err;
        if (!r->LoadTree(tree, &err)) throw ScriptApiError(err);
    }
    r->Run();
    return V(r->IsRunning());
}
V BehaviorStop(GameObject* self, Args& a) { Need<BehaviorTreeRunner>(Me(self, a[0]), "BehaviorTreeRunner").Stop(); return V(true); }

V InventoryAddSome(GameObject* self, Args& a) {
    const int n = IntArg(a[1]);
    // No Inventory (or no such object) is an answer here, not a mistake: nothing fitted.
    Inventory* inv = ItemPickup::InventoryOf(ObjectArg(self, a[2], self));
    return V((float)(inv ? inv->AddPartial(ItemId(a[0]), n) : n));
}
namespace {
// The Inventory UI that shows the object's Inventory: on the object, or on another one (a HUD) pointing at its bag.
InventoryUI& UiOf(GameObject* g) {
    if (auto* ui = g->GetComponent<InventoryUI>()) return *ui;
    Inventory* inv = ItemPickup::InventoryOf(g);
    if (Scene* s = g->scene(); s && inv)
        for (InventoryUI* ui : s->FindObjectsOfType<InventoryUI>())
            if (ui->Inv() == inv) return *ui;
    throw ScriptApiError("'" + g->name + "' has no InventoryUI showing its Inventory (add one in the Inspector)");
}
}
V InventorySelectedItem(GameObject* self, Args& a) { return V(UiOf(Me(self, a[0])).SelectedItem()); }
V InventorySelectSlot(GameObject* self, Args& a) {
    InventoryUI& ui = UiOf(Me(self, a[1]));
    const int i = IntArg(a[0]);
    if (i >= 0 && i < ui.hotbarSlots) ui.selected = i;
    return V();
}
V InventoryGridAdd(GameObject* self, Args& a) {
    const int n = std::max(1, IntArg(a[1]));   // fewer than 1 adds one, as grid_add always did
    return V(Need<GridInventory>(Me(self, a[2]), "GridInventory").AddDefined(ItemId(a[0]), n) >= 0);
}
V InventoryGridFits(GameObject* self, Args& a) {
    GridInventory& g = Need<GridInventory>(Me(self, a[1]), "GridInventory");
    const ItemDefinition* d = ItemDatabase::Get().Find(ItemId(a[0]));
    if (!d) return V(false);
    int x = 0, y = 0;
    const bool room = g.FindSpot(d->gridW, d->gridH, x, y) || g.FindSpot(d->gridH, d->gridW, x, y);
    return V(room && g.WeightAllows(d->weight));
}
V InventoryGridWeight(GameObject* self, Args& a) { return V(Need<GridInventory>(Me(self, a[0]), "GridInventory").TotalWeight()); }
V InventorySetBuilding(GameObject* self, Args& a) { Need<BuildMode>(Me(self, a[1]), "BuildMode").SetActive(a[0].AsBool()); return V(); }
V InventoryIsBuilding(GameObject* self, Args& a) { return V(Need<BuildMode>(Me(self, a[0]), "BuildMode").Active()); }
V InventoryAddBuildPiece(GameObject* self, Args& a) {
    const std::string prefab = a[1].AsString();
    if (!ScriptAssetPathOk(prefab, "Okay.Inventory.add_build_piece")) throw ScriptApiError("'" + prefab + "' is not a file inside the game");
    return V((float)Need<BuildMode>(Me(self, a[2]), "BuildMode").AddToPalette(a[0].AsString(), prefab));
}
V InventoryChooseBuildPiece(GameObject* self, Args& a) { Need<BuildMode>(Me(self, a[1]), "BuildMode").SelectSlot(IntArg(a[0])); return V(); }
V InventoryBuildAt(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[2]);
    BuildMode& b = Need<BuildMode>(g, "BuildMode");
    Scene* s = g->scene();
    if (!s) throw ScriptApiError("'" + g->name + "' is not in a scene");
    return Obj(b.PlaceAt(*s, a[0].AsVec3(), a[1].AsVec3()));
}

// ---- Story: dialogue, story values and flags, quests (the scene's DialogueRunner, StoryState and QuestLog) ----
// Reading something that is not there is an answer, not a mistake: no QuestLog means the quest is not active, no
// StoryState means the flag is down. Only start_dialogue reports, when there is no runner to start.
V StoryStartDialogue(GameObject* self, Args& a) {
    Scene& s = NeedScene(self);
    const std::string name = a[0].AsString();
    DialogueRunner* r = name.empty() && self ? self->GetComponent<DialogueRunner>() : nullptr;
    if (!r && !name.empty()) r = DialogueRunner::FindByName(&s, name);
    if (!r) throw ScriptApiError(name.empty() ? std::string("this object has no Dialogue Runner")
                                              : "There's no Dialogue Runner named '" + name + "'");
    return V(r->StartDialogue(SafeInt(a[1].AsFloat())));
}
V StoryStopDialogue(GameObject* self, Args&) {
    if (DialogueRunner* r = DialogueRunner::ActiveIn(&NeedScene(self))) r->Stop();
    return V();
}
V StoryDialogueActive(GameObject* self, Args&) { return V(DialogueRunner::ActiveIn(SceneOf(self)) != nullptr); }
V StorySetValue(GameObject* self, Args& a) {
    if (StoryState* st = StoryState::Get(&NeedScene(self), true)) st->Set(a[0].AsString(), a[1]);
    return V();
}
V StoryValue(GameObject* self, Args& a) {
    const StoryState* st = StoryState::Get(SceneOf(self), false);
    return st ? st->Get(a[0].AsString()) : V();
}
V StoryHasValue(GameObject* self, Args& a) {
    const StoryState* st = StoryState::Get(SceneOf(self), false);
    return V(st && st->Has(a[0].AsString()));
}
V StorySetFlag(GameObject* self, Args& a) {
    if (StoryState* st = StoryState::Get(&NeedScene(self), true)) st->SetFlag(a[0].AsString(), a[1].AsBool());
    return V();
}
V StoryFlag(GameObject* self, Args& a) {
    const StoryState* st = StoryState::Get(SceneOf(self), false);
    return V(st && st->HasFlag(a[0].AsString()));
}
namespace {
QuestLog* Quests(GameObject* self, bool create) { return QuestLog::Get(create ? &NeedScene(self) : SceneOf(self), create); }
} // namespace
V StoryStartQuest(GameObject* self, Args& a) {
    QuestLog* q = Quests(self, true);
    return V(q && q->StartQuest(a[0].AsString()));
}
V StoryCompleteObjective(GameObject* self, Args& a) {
    QuestLog* q = Quests(self, true);
    return V(q && q->CompleteObjective(a[0].AsString(), SafeInt(a[1].AsFloat())));
}
V StoryAddQuestProgress(GameObject* self, Args& a) {
    QuestLog* q = Quests(self, true);
    return V(q && q->AddProgress(a[0].AsString(), SafeInt(a[1].AsFloat()), SafeInt(a[2].AsFloat())));
}
V StoryCompleteQuest(GameObject* self, Args& a) {
    QuestLog* q = Quests(self, false);
    return V(q && q->CompleteQuest(a[0].AsString()));
}
V StoryFailQuest(GameObject* self, Args& a) {
    QuestLog* q = Quests(self, false);
    return V(q && q->FailQuest(a[0].AsString()));
}
V StoryQuestState(GameObject* self, Args& a) {
    const QuestLog* q = Quests(self, false);
    return V(std::string(q ? q->StatusName(a[0].AsString()) : "inactive"));
}
V StoryQuestActive(GameObject* self, Args& a) {
    const QuestLog* q = Quests(self, false);
    return V(q && q->IsActive(a[0].AsString()));
}
V StoryQuestCompleted(GameObject* self, Args& a) {
    const QuestLog* q = Quests(self, false);
    return V(q && q->IsCompleted(a[0].AsString()));
}
V StoryToggleJournal(GameObject* self, Args&) {
    QuestLog* q = Quests(self, false);
    if (!q) throw ScriptApiError("the scene has no QuestLog, so there is no journal to show");
    q->ToggleJournal();
    return V();
}

// ---- Spawners ----
V SpawnersStart(GameObject* self, Args& a) { Need<Spawner>(Me(self, a[0]), "Spawner").StartWaves(); return V(true); }
V SpawnersStop(GameObject* self, Args& a) { Need<Spawner>(Me(self, a[0]), "Spawner").StopWaves(); return V(true); }
V SpawnersAlive(GameObject* self, Args& a) { return V((float)Need<Spawner>(Me(self, a[0]), "Spawner").AliveCount()); }

// ---- Logic ----
V LogicPress(GameObject* self, Args& a) {
    LogicSource& ls = Need<LogicSource>(Me(self, a[0]), "LogicSource");
    // A button runs its press (and its release timer); a plate, zone, timer or relay flips its output.
    if (ls.kind == LogicSource::Kind::Button) ls.Press(); else ls.SetOutput(!ls.Output());
    return V(true);
}
V LogicState(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[0]);
    if (const auto* lt = g->GetComponent<LogicTarget>()) return V(lt->State());
    if (const auto* ls = g->GetComponent<LogicSource>()) return V(ls->Output());
    return V(false);
}
V LogicFireOutput(GameObject* self, Args& a) {
    int n = 0;
    for (LogicSource* ls : Me(self, a[2])->GetComponents<LogicSource>())
        n += ls->FireOutput(a[0].AsString(), a[1].AsString());
    return V((float)n);
}
V LogicSendMessage(GameObject* self, Args& a) {
    // dup-allow: the OkayScript send_message builtin moved here (its old name is now an alias); not a new copy
    for (ActionList* al : NeedScene(self).FindObjectsOfType<ActionList>()) al->ReceiveMessage(a[0].AsString());
    return V();
}
V LogicRunAction(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[1]);
    // A one-off list that is not added to the object: it runs its step once, this frame.
    ActionList runner;
    runner.gameObject = g;
    runner.transform = g->transform;
    runner.instructions = ActionList::DecodeItems(a[0].AsString());
    const float d = ScriptDelta();
    if (runner.BeginRun()) runner.Update(d >= 0.0f ? d : Time::DeltaTime());
    return V();
}
V LogicLoadActions(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[1]);
    const std::string text = a[0].AsString();
    for (const ActionList* have : g->GetComponents<ActionList>())
        if (have->ToText() == text) return V();
    g->AddComponent<ActionList>()->FromText(text);
    return V();
}

} // namespace okayapi

} // namespace okay
