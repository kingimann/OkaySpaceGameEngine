// OkayEngine script API bodies: Okay (Console), Time, Objects, Transform, Math (docs/scripting/okay_api.md).
// Each calls the engine's own classes; written for this engine, no other engine's code.
#include "OkayApiInternal.hpp"
#include "okay/Components/GridCostLayer.hpp"
#include "okay/Components/GridObstacle2D.hpp"
#include "okay/Components/GridPathAgent2D.hpp"
#include "okay/Components/NavMeshAgent.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Core/Random.hpp"
#include "okay/Core/ScriptPaths.hpp"
#include "okay/Core/Time.hpp"
#include "okay/Math/Mathf.hpp"
#include "okay/Scene/PropertyRegistry.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "okay/Scripting/ScriptBindings.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace okay::okayapi {

namespace {
GameObject* Me(GameObject* self, const V& v) { return NeedObject(self, v, self, "object"); }
Transform& TransformOf(GameObject* g) {
    if (!g->transform) throw ScriptApiError("'" + g->name + "' has no Transform");
    return *g->transform;
}
}

// ---- Okay ----
V OkayLog(GameObject*, Args& a) { Log::Info(a[0].AsString()); return V(); }
V OkayWarn(GameObject*, Args& a) { Log::Warning(a[0].AsString()); return V(); }
V OkayError(GameObject*, Args& a) { Log::Error(a[0].AsString()); return V(); }

// ---- Time ----
namespace {
float FrameDelta() {
    const float d = ScriptDelta();
    if (d >= 0.0f) return d;
    return Time::InFixedStep() ? Time::FixedDeltaTime() : Time::DeltaTime();
}
}
V TimeDelta(GameObject*, Args&) { return V(FrameDelta()); }
V TimeStepDelta(GameObject*, Args&) { return V(Time::FixedDeltaTime()); }
V TimeRealDelta(GameObject*, Args&) { return V(Time::UnscaledDeltaTime()); }
V TimeSinceStart(GameObject*, Args&) { return V(Time::ElapsedTime()); }
V TimeFrame(GameObject*, Args&) { return V((float)Time::FrameCount()); }
V TimeScale(GameObject*, Args&) { return V(Time::TimeScale()); }
V TimeSetScale(GameObject*, Args& a) {
    const float s = a[0].AsFloat();
    if (!std::isfinite(s) || s < 0.0f) throw ScriptApiError("the time scale must be 0 or more");
    Time::SetTimeScale(s);
    return V();
}
V TimeHitStop(GameObject*, Args& a) { Time::HitStop(std::max(0.0f, a[0].AsFloat()), std::max(0.0f, a[1].AsFloat())); return V(); }

// ---- Objects ----
V ObjectsSelf(GameObject* self, Args&) { return Obj(self); }
namespace {
// The first object named `n` (or at the "Parent/Child" path) that is switched on, or with `any`, the first at all.
GameObject* FindNamed(Scene& s, const std::string& n, bool any) {
    if (n.find('/') != std::string::npos) {
        for (GameObject* g : s.FindAllByPath(n))
            if (any || g->ActiveInHierarchy()) return g;
        return nullptr;
    }
    for (GameObject* g : s.FindGameObjectsWithName(n))
        if (any || g->ActiveInHierarchy()) return g;
    return nullptr;
}
std::vector<GameObject*> Tagged(Scene& s, const std::string& tag) {
    std::vector<GameObject*> out;
    for (GameObject* g : s.FindGameObjectsWithTag(tag))
        if (g->ActiveInHierarchy()) out.push_back(g);
    return out;
}
}
V ObjectsFind(GameObject* self, Args& a) { return Obj(FindNamed(NeedScene(self), a[0].AsString(), false)); }
V ObjectsFindAny(GameObject* self, Args& a) { return Obj(FindNamed(NeedScene(self), a[0].AsString(), true)); }
V ObjectsFindTagged(GameObject* self, Args& a) {
    const auto all = Tagged(NeedScene(self), a[0].AsString());
    return Obj(all.empty() ? nullptr : all.front());
}
V ObjectsAllTagged(GameObject* self, Args& a) {
    V list = V::MakeArray();
    for (GameObject* g : Tagged(NeedScene(self), a[0].AsString())) list.AsArray()->push_back(Obj(g));
    return list;
}
V ObjectsNearestTagged(GameObject* self, Args& a) {
    GameObject* from = Me(self, a[1]);
    const Vec3 p = from->transform ? from->transform->Position() : Vec3::Zero;
    GameObject* best = nullptr;
    float bestD = std::numeric_limits<float>::max();
    for (GameObject* g : Tagged(NeedScene(self), a[0].AsString())) {
        if (g == from || !g->transform) continue;
        const float d = (g->transform->Position() - p).Magnitude();
        if (d < bestD) { bestD = d; best = g; }
    }
    return Obj(best);
}
V ObjectsCreate(GameObject* self, Args& a) {
    GameObject* g = NeedScene(self).CreateGameObject(a[0].AsString());
    if (g && g->transform) g->transform->SetPosition(a[1].AsVec3());
    return Obj(g);
}
V ObjectsFromPrefab(GameObject* self, Args& a) {
    Scene& s = NeedScene(self);
    const std::string path = a[0].AsString();
    if (!ScriptAssetPathOk(path, "Okay.Objects.from_prefab")) throw ScriptApiError("'" + path + "' is not a file inside the game");
    std::string err;
    GameObject* g = SceneSerializer::InstantiateFromFile(s, SceneSerializer::GameFile(path), &err);
    if (!g) throw ScriptApiError("couldn't make an object from '" + path + "'" + (err.empty() ? "" : ": " + err));
    if (g->transform) g->transform->SetPosition(a[1].AsVec3());
    return Obj(g);
}
V ObjectsCopy(GameObject* self, Args& a) {
    GameObject* src = NeedObject(self, a[0], nullptr, "object to copy");
    Scene* s = src->scene();
    if (!s) throw ScriptApiError("'" + src->name + "' is not in a scene");
    GameObject* g = s->Instantiate(*src, a[1].AsVec3());
    return Obj(g);
}
V ObjectsRemove(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[0]);
    if (Scene* s = g->scene()) s->Destroy(g);
    return V();
}
V ObjectsRemoveAfter(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[1]);
    if (Scene* s = g->scene()) s->Destroy(g, std::max(0.0f, a[0].AsFloat()));
    return V();
}
V ObjectsExists(GameObject* self, Args& a) {
    GameObject* g = ObjectArg(self, a[0], nullptr);
    return V(g != nullptr && !(g->scene() && g->scene()->IsDestroyPending(g)));
}
V ObjectsSetOn(GameObject* self, Args& a) { Me(self, a[1])->active = a[0].AsBool(); return V(); }
V ObjectsIsOn(GameObject* self, Args& a) { return V(Me(self, a[0])->ActiveInHierarchy()); }
V ObjectsName(GameObject* self, Args& a) { return V(Me(self, a[0])->name); }
V ObjectsSetName(GameObject* self, Args& a) { Me(self, a[1])->name = a[0].AsString(); return V(); }
V ObjectsTag(GameObject* self, Args& a) { return V(Me(self, a[0])->tag); }
V ObjectsSetTag(GameObject* self, Args& a) { Me(self, a[1])->tag = a[0].AsString(); return V(); }
V ObjectsHasTag(GameObject* self, Args& a) { return V(Me(self, a[1])->tag == a[0].AsString()); }
V ObjectsLayer(GameObject* self, Args& a) { return V((float)Me(self, a[0])->layer); }
V ObjectsSetLayer(GameObject* self, Args& a) {
    const int l = IntArg(a[0]);
    if (l < 0 || l > 31) throw ScriptApiError("a layer is a number from 0 to 31");
    Me(self, a[1])->SetLayer(l);   // moves the object's colliders that were on its old layer too
    return V();
}
V ObjectsHasComponent(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[1]);
    const std::string type = a[0].AsString();
    auto info = PropertyRegistry::FindByName(type);
    if (!info) throw ScriptApiError("there's no component type called '" + type + "'");
    for (const auto& c : g->Components())
        if (c && std::type_index(typeid(*c)) == info->type) return V(true);
    return V(false);
}
V ObjectsAddComponent(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[1]);
    auto info = PropertyRegistry::FindByName(a[0].AsString());
    if (info && info->add) return V(info->add(*g) != nullptr);
    // a component scripts can use (the generated binding layer) that the property registry does not list
    if (const scriptbind::ClassBinding* cls = scriptbind::FindClass(a[0].AsString()); cls && cls->add) return V(cls->add(*g) != nullptr);
    return V(false);
}
V ObjectsParent(GameObject* self, Args& a) {
    Transform* p = TransformOf(Me(self, a[0])).Parent();
    return Obj(p ? p->gameObject : nullptr);
}
V ObjectsSetParent(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[1]);
    GameObject* p = ObjectArg(self, a[0], nullptr);
    if (!TransformOf(g).SetParent(p ? p->transform : nullptr, true))
        throw ScriptApiError("'" + g->name + "' can't go under that object (it would be its own parent)");
    return V();
}
V ObjectsKeepAcrossLoads(GameObject* self, Args& a) {
    GameObject* g = Me(self, a[0]);
    if (Scene* s = g->scene()) s->DontDestroyOnLoad(g);
    return V();
}

// ---- Transform ----
V TransformPosition(GameObject* self, Args& a) { return V(TransformOf(Me(self, a[0])).Position()); }
V TransformSetPosition(GameObject* self, Args& a) { TransformOf(Me(self, a[1])).SetPosition(a[0].AsVec3()); return V(); }
V TransformMoveBy(GameObject* self, Args& a) {
    Transform& t = TransformOf(Me(self, a[1]));
    t.SetPosition(t.Position() + a[0].AsVec3());
    return V();
}
V TransformLocalPosition(GameObject* self, Args& a) { return V(TransformOf(Me(self, a[0])).localPosition); }
V TransformSetLocalPosition(GameObject* self, Args& a) { TransformOf(Me(self, a[1])).localPosition = a[0].AsVec3(); return V(); }
V TransformMoveLocalBy(GameObject* self, Args& a) { TransformOf(Me(self, a[1])).Translate(a[0].AsVec3()); return V(); }
V TransformRotation(GameObject* self, Args& a) { return V(TransformOf(Me(self, a[0])).Rotation().ToEuler()); }
V TransformSetRotation(GameObject* self, Args& a) { TransformOf(Me(self, a[1])).SetRotation(Quat::Euler(a[0].AsVec3())); return V(); }
V TransformTurnBy(GameObject* self, Args& a) {
    Transform& t = TransformOf(Me(self, a[1]));
    t.localRotation = (t.localRotation * Quat::Euler(a[0].AsVec3())).Normalized();
    return V();
}
V TransformLocalRotation(GameObject* self, Args& a) { return V(TransformOf(Me(self, a[0])).LocalEulerAngles()); }
V TransformSetLocalRotation(GameObject* self, Args& a) {
    TransformOf(Me(self, a[1])).localRotation = Quat::Euler(a[0].AsVec3());
    return V();
}
V TransformScale(GameObject* self, Args& a) { return V(TransformOf(Me(self, a[0])).localScale); }
V TransformSetScale(GameObject* self, Args& a) { TransformOf(Me(self, a[1])).localScale = a[0].AsVec3(); return V(); }
V TransformForward(GameObject* self, Args& a) { return V(TransformOf(Me(self, a[0])).Forward()); }
V TransformRight(GameObject* self, Args& a) { return V(TransformOf(Me(self, a[0])).Right()); }
V TransformUp(GameObject* self, Args& a) { return V(TransformOf(Me(self, a[0])).Up()); }
V TransformFace(GameObject* self, Args& a) { TransformOf(Me(self, a[1])).LookAt(a[0].AsVec3()); return V(); }
V TransformMoveToward(GameObject* self, Args& a) {
    Transform& t = TransformOf(Me(self, a[2]));
    const Vec3 to = a[0].AsVec3(), at = t.Position();
    const float step = std::max(0.0f, a[1].AsFloat()) * FrameDelta();
    const Vec3 d = to - at;
    const float dist = d.Magnitude();
    if (dist <= step || dist < 1e-6f) { t.SetPosition(to); return V(true); }
    t.SetPosition(at + d * (step / dist));
    return V(false);
}
V TransformDistanceTo(GameObject* self, Args& a) {
    GameObject* other = NeedObject(self, a[0], nullptr, "other object");
    return V((TransformOf(other).Position() - TransformOf(Me(self, a[1])).Position()).Magnitude());
}

// ---- Math ----
V MathRandom(GameObject*, Args& a) {
    Random::SharedLock lock;
    return V(Random::Shared().Range(a[0].AsFloat(), a[1].AsFloat()));
}
V MathRandomWhole(GameObject*, Args& a) {
    const int lo = IntArg(a[0]), hi = IntArg(a[1]);
    if (hi < lo) throw ScriptApiError("random_whole: high is below low");
    Random::SharedLock lock;
    return V((float)Random::Shared().Range(lo, hi == std::numeric_limits<int>::max() ? hi : hi + 1));
}
V MathPi(GameObject*, Args&) { return V(Mathf::PI); }
V MathLerp(GameObject*, Args& a) { return V(Mathf::Lerp(a[0].AsFloat(), a[1].AsFloat(), a[2].AsFloat())); }
V MathClamp(GameObject*, Args& a) { return V(Mathf::Clamp(a[0].AsFloat(), a[1].AsFloat(), a[2].AsFloat())); }

} // namespace okay::okayapi


namespace okay::okayapi {

V ObjectsComponent(GameObject* self, Args& a) {
    GameObject* g = NeedObject(self, a[1], self, "object");
    const std::string type = a[0].AsString();
    const scriptbind::ClassBinding* cls = scriptbind::FindClass(type);
    if (!cls) throw ScriptApiError("there's no component type called '" + type + "' that scripts can use");
    Component* c = scriptbind::FindComponent(*g, *cls, 0);
    return c ? scriptbind::MakeHandle(c, cls) : V::Object(0);
}

// ---- Navigation ----
V NavigationMoveTo(GameObject* self, Args& a) { Need<NavMeshAgent>(Me(self, a[1]), "NavMeshAgent").SetDestination(a[0].AsVec3()); return V(true); }
V NavigationStop(GameObject* self, Args& a) { Need<NavMeshAgent>(Me(self, a[0]), "NavMeshAgent").Stop(); return V(true); }
V NavigationArrived(GameObject* self, Args& a) { return V(Need<NavMeshAgent>(Me(self, a[0]), "NavMeshAgent").Arrived()); }
V NavigationRemaining(GameObject* self, Args& a) { return V(Need<NavMeshAgent>(Me(self, a[0]), "NavMeshAgent").RemainingDistance()); }
V NavigationGridMoveTo(GameObject* self, Args& a) {
    Need<GridPathAgent2D>(Me(self, a[2]), "GridPathAgent2D").SetDestination(a[0].AsFloat(), a[1].AsFloat());
    return V(true);
}
V NavigationGridMoveCell(GameObject* self, Args& a) {
    Need<GridPathAgent2D>(Me(self, a[2]), "GridPathAgent2D").SetCell(IntArg(a[0]), IntArg(a[1]));
    return V(true);
}
V NavigationGridStop(GameObject* self, Args& a) { Need<GridPathAgent2D>(Me(self, a[0]), "GridPathAgent2D").Stop(); return V(true); }
V NavigationGridArrived(GameObject* self, Args& a) { return V(Need<GridPathAgent2D>(Me(self, a[0]), "GridPathAgent2D").Arrived()); }
namespace {
// The component, added when the object has none yet (a cost layer or an obstacle is set up from a script).
template <class C> C& Have(GameObject* g) {
    C* c = g->GetComponent<C>();
    return c ? *c : *g->AddComponent<C>();
}
}
V NavigationSetTileCost(GameObject* self, Args& a) {
    Have<GridCostLayer>(Me(self, a[2])).SetTileCost(IntArg(a[0]), a[1].AsFloat());
    return V(true);
}
V NavigationSetCellCost(GameObject* self, Args& a) {
    Have<GridCostLayer>(Me(self, a[3])).SetCellCost(IntArg(a[0]), IntArg(a[1]), a[2].AsFloat());
    return V(true);
}
V NavigationBlockCells(GameObject* self, Args& a) {
    Have<GridObstacle2D>(Me(self, a[2])).Place(IntArg(a[0]), IntArg(a[1]));
    return V(true);
}
V NavigationUnblockCells(GameObject* self, Args& a) { Need<GridObstacle2D>(Me(self, a[0]), "GridObstacle2D").Clear(); return V(true); }

} // namespace okay::okayapi
