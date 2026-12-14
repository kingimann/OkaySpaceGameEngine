#pragma once
// Shared pieces of the OkayEngine script API's C++ bodies (OkayApi_*.cpp) and its generated registration
// (OkayApiGenerated.cpp). See docs/scripting/okay_api.md. Written for this engine from its own classes.
#include "okay/Scripting/OkayApi.hpp"
#include "okay/Scripting/ScriptApiRegistry.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"
#include <string>
#include <utility>
#include <vector>

namespace okay::okayapi {

using V = vs::VsValue;
using Args = std::vector<V>;
using T = ScriptApiType;
using ScriptApiFnPtr = V (*)(GameObject*, Args&);

inline ScriptApiParam P(const char* name, T type) { return ApiParam(name, type); }
inline ScriptApiParam Opt(const char* name, T type, V def) { return ApiOptParam(name, type, std::move(def)); }

/// One API entry for the shared table: OkayScript name "Okay.Area.name" ("Okay.name" for the root area), typed type
/// "Okay.Area" ("Okay") with the PascalCase member.
ScriptApiEntry Entry(const char* area, const char* name, std::vector<ScriptApiParam> params, T ret, ScriptApiFn fn,
                     bool pure, const char* doc, const char* engine);

/// An object value for a script (a null object reference for none: OkayScript reads it as null).
inline V Obj(const GameObject* g) { return V::Object(g ? g->InstanceId() : 0); }
/// What a left-out object argument holds: the call then uses its default object (the script's own, or the main
/// camera). Text no object name can be, so a null a script passes stays "no object".
inline V DefaultTarget() { return V(std::string("\x01" "default")); }
inline bool IsDefaultTarget(const V& v) { return v.IsString() && v.AsString() == "\x01" "default"; }

/// The object an argument names: an object reference, or a name (or "Parent/Child" path) in `self`'s scene. A left-out
/// argument (DefaultTarget) is `fallback`. Null when there is none (a null reference, 0, an unknown name).
GameObject* ObjectArg(GameObject* self, const V& v, GameObject* fallback);
/// Same, but a missing object is reported to the script ("There's no object called 'Door'").
GameObject* NeedObject(GameObject* self, const V& v, GameObject* fallback, const char* what);
/// The scene a call works in: the script's object's scene. Reported when there is none.
Scene& NeedScene(GameObject* self);
Scene* SceneOf(GameObject* self);

/// The component of type C on `g`, or the call is reported ("'Crate' has no AudioSource").
template <class C> C& Need(GameObject* g, const char* typeName) {
    if (C* c = g->GetComponent<C>()) return *c;
    throw ScriptApiError("'" + g->name + "' has no " + typeName + " (add one in the Inspector)");
}

/// A whole number argument (truncated; 0 for NaN).
int IntArg(const V& v);

/// The touch a hit or overlap hook is running for (set by ScriptComponent before the hook runs).
struct Contact { Vec3 point; Vec3 normal; float speed = 0.0f; };
Contact& CurrentContact();

/// How much the script services hold now (leak checks: tests/test_lifecycle_soak.cpp). Declared here, not in
/// OkayApi.hpp, because Scene.hpp includes that header and every engine file would rebuild for a test-only query.
struct ServiceCounts {
    std::size_t programStore = 0;   ///< Okay.Store.set_global values
    std::size_t listeners = 0;      ///< Okay.Events.listen entries, over every event
    std::size_t timers = 0;         ///< Okay.Timer.after / every records
};
ServiceCounts CountServices();

} // namespace okay::okayapi
