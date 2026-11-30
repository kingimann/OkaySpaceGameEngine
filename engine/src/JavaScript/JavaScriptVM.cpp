// JavaScript game scripts: IScriptVM for language "javascript" on okay::js.
//
// The engine API is the OkayEngine script API (docs/scripting/okay_api.md), the same one every language binds: the
// global object `Okay` with one object per area (Okay.Transform, Okay.Physics, ...) whose functions are the entries of
// the shared table (ScriptApis(), generated from scripts/okay_api.json), spelled camelCase as JavaScript code is
// (Okay.Transform.moveBy). Every call goes through the shared table, so the engine work is written once in C++ and this
// file only converts values. A script's hooks are onStart, onUpdate(dt), onHitBegin(other) ... (OkayApiHooks). Names of
// the other engine's API are refused when a script is loaded, with the line, the column and what to use instead.
//
// Objects are host objects holding an object id; the same object always gives the same JavaScript object, so ===
// compares them. A removed object is reported by the call that gets it, never freed memory. Vector3 is a constructor
// (new Vector3(1, 2, 3)) with x, y, z and methods of its own.
#include "okay/JavaScript/JavaScriptVM.hpp"
#include "JsInternal.hpp"
#include "okay/Scripting/OkayApi.hpp"          // the OkayEngine script API: entries, hooks, removed names
#include "okay/Scripting/ScriptApiRegistry.hpp"
#include "okay/Scripting/ScriptDebug.hpp"      // the shared script debugger
#include "okay/Scripting/ScriptHotReload.hpp"  // the state carrier for hot reload
#include "../Script/CheckerInternal.hpp"       // EditDistance for "did you mean"
#include "../Scripting/ScriptLanguageGlue.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <memory>
#include <set>
#include <sstream>
#include <unordered_map>

namespace okay {

using js::Value;
namespace glue = scriptglue;

struct JavaScriptVM::Impl {
    js::Runtime rt;
    bool loaded = false;
    int style = 0;           ///< 0 global functions, 1 an exported object, 2 an instance of the exported class
    int scriptRef = -1;      ///< the script object (styles 1 and 2)
    int running = 0;         ///< nested calls into this VM (the budget is set by the outermost one)
    std::uint32_t kObj = 0, kVec = 0, kArea = 0;
    js::Object* objProto = nullptr;
    js::Object* vecProto = nullptr;
    GameObject* self = nullptr;                                 ///< the script's own object (the API's default target)
    std::unordered_map<std::uint64_t, js::HostObj*> objCache;   ///< object id -> its one host object
    std::vector<const ScriptApiEntry*> entries;                 ///< the API entries, by the index the bound natives keep
    std::vector<std::string> areaNames;                         ///< by the index an area host object keeps
    std::vector<std::unordered_map<std::string, int>> areaFns;  ///< per area: camelCase name -> function (a ref)
    std::set<std::string> warnedAt;                             ///< "entry:line" of API problems already reported
    std::set<std::string> builtinGlobals;
    std::shared_ptr<int> alive = std::make_shared<int>(0);      ///< timers holding a JS function check this first
    JavaScriptVM* owner = nullptr;
    Impl() { rt.userData = this; }
    // The runtime is destroyed after the caches below it; it must not call back into them while it frees.
    ~Impl() { rt.onHostFree = nullptr; }
};

namespace {

using Impl = JavaScriptVM::Impl;

Impl& Ctx(js::Runtime& rt) { return *static_cast<Impl*>(rt.userData); }

js::String* S(js::Runtime& rt, const std::string& s) { return rt.NewStringUtf8(s); }

// An engine float as the shortest double that reads back as the same float, so an Inspector 0.1 is 0.1 in
// the script and not 0.10000000149011612.
double Nice(float f) {
    if (!std::isfinite(f) || f == std::trunc(f)) return (double)f;
    char buf[32];
    for (int p = 1; p <= 9; ++p) {
        std::snprintf(buf, sizeof buf, "%.*g", p, (double)f);
        double d = std::strtod(buf, nullptr);
        if ((float)d == f) return d;
    }
    return (double)f;
}
std::string U8(const js::String* s) { return js::Utf16To8(s->s); }

int CurrentLine(js::Runtime& rt) {
    std::string w = rt.Where();
    std::size_t c = w.rfind(':');
    return c == std::string::npos ? 0 : std::atoi(w.c_str() + c + 1);
}

bool IsHost(const Value& v, std::uint32_t cls) {
    return v.IsObj() && v.O()->cls == js::Cls::Host && static_cast<js::HostObj*>(v.O())->hostClass == cls;
}
js::HostObj* H(const Value& v) { return static_cast<js::HostObj*>(v.O()); }

Value MakeVec(js::Runtime& rt, const Vec3& v) {
    Impl& I = Ctx(rt);
    js::HostObj* h = rt.NewHost(I.kVec, I.vecProto);
    h->v[0] = v.x;
    h->v[1] = v.y;
    h->v[2] = v.z;
    return Value::Obj(h);
}
Vec3 VecOf(const Value& v) { return Vec3{(float)H(v)->v[0], (float)H(v)->v[1], (float)H(v)->v[2]}; }

Value MakeObj(js::Runtime& rt, std::uint64_t id) {
    if (id == 0) return Value::Null();
    Impl& I = Ctx(rt);
    auto it = I.objCache.find(id);
    if (it != I.objCache.end() && it->second->id == id) return Value::Obj(it->second);
    js::HostObj* h = rt.NewHost(I.kObj, I.objProto);
    h->id = id;
    I.objCache[id] = h;
    return Value::Obj(h);
}

std::string JsTypeWord(js::Runtime& rt, const Value& v) {
    Impl& I = Ctx(rt);
    if (IsHost(v, I.kVec)) return "Vector3";
    if (IsHost(v, I.kObj)) return "object";
    if (v.IsNull()) return "null";
    if (rt.IsArray(v)) return "an array";
    return rt.TypeOf(v);
}

bool IsSetting(js::Runtime& rt, const Value& v) {
    return v.IsNum() || v.IsStr() || v.IsBool() || IsHost(v, Ctx(rt).kVec);
}

// ---- values between JavaScript and the engine (vs::VsValue, what the shared table takes and gives)
vs::VsValue ToVs(js::Runtime& rt, const Value& v, int depth = 0) {
    Impl& I = Ctx(rt);
    switch (v.t) {
        case js::Tag::Bool: return vs::VsValue{v.b};
        case js::Tag::Number: return vs::VsValue{(float)v.n};
        case js::Tag::String: return vs::VsValue{U8(v.S())};
        default: break;
    }
    if (IsHost(v, I.kVec)) return vs::VsValue{VecOf(v)};
    if (IsHost(v, I.kObj)) return vs::VsValue::Object(H(v)->id);
    if (rt.IsArray(v) && depth < 8) {   // an API list, a message payload
        vs::VsValue list = vs::VsValue::MakeArray();
        js::ArrayObj* a = static_cast<js::ArrayObj*>(v.O());
        for (std::size_t i = 0; i < a->elems.size() && i < 100000; ++i)
            list.AsArray()->push_back(a->elems[i].IsEmpty() ? vs::VsValue{} : ToVs(rt, a->elems[i], depth + 1));
        return list;
    }
    if (v.IsObj() && !v.O()->IsCallable() && v.O()->cls == js::Cls::Ordinary) {   // {r, g, b[, a]}: a colour
        struct Fields { js::Runtime* rt; js::Object* o; } f{&rt, v.O()};
        vs::VsValue c;
        auto field = [](void* ctx, const char* k, double fallback) {
            Fields* x = static_cast<Fields*>(ctx);
            js::Prop* p = x->o->FindRaw(x->rt->Intern(k));
            return p && p->v.IsNum() ? p->v.n : fallback;
        };
        if (glue::ColorFromFields(field, &f, c)) return c;
    }
    return vs::VsValue{};
}

Value FromVs(js::Runtime& rt, const vs::VsValue& v, int depth = 0) {
    if (v.IsBool()) return Value::Bool(v.AsBool());
    if (v.IsNumber()) return Value::Num(Nice(v.AsFloat()));
    if (v.IsString()) return Value::Str(S(rt, v.AsString()));
    if (v.IsVec3()) return MakeVec(rt, v.AsVec3());
    if (v.IsColor()) {
        const vs::VsColor c = v.AsColor();
        js::Object* o = rt.NewObject();
        rt.DefineData(o, rt.Intern("r"), Value::Num(c.r));
        rt.DefineData(o, rt.Intern("g"), Value::Num(c.g));
        rt.DefineData(o, rt.Intern("b"), Value::Num(c.b));
        rt.DefineData(o, rt.Intern("a"), Value::Num(c.a));
        return Value::Obj(o);
    }
    if (v.IsObject()) {
        GameObject* g = GameObject::FromInstanceId(v.AsObjectId());
        return g ? MakeObj(rt, g->InstanceId()) : Value::Null();
    }
    if (v.IsArray() && depth < 8) {
        js::ArrayObj* arr = rt.NewArray();
        if (auto a = v.AsArray())
            for (const auto& x : *a) {
                Value e = FromVs(rt, x, depth + 1);
                rt.DefineIndex(arr, arr->length, e);
            }
        return Value::Obj(arr);
    }
    return Value();
}

// ---- objects (host class kObj): references; what they are is asked through the Okay areas
bool ObjGet(js::Runtime& rt, js::HostObj*, js::String* key, Value&) {
    const std::string k = U8(key);
    if (k == "then" || k == "toJSON" || k == "constructor") return false;   // await / JSON / class checks look for these
    if (k == "toString") return false;                                      // the prototype's
    rt.ThrowType("an object has no property '" + k + "': pass it to an Okay function as the last argument "
                 "(Okay.Objects.name(obj), Okay.Transform.position(obj))");
}
bool ObjSet(js::Runtime& rt, js::HostObj*, js::String* key, const Value&) {
    rt.ThrowType("an object's properties can't be set ('" + U8(key) + "'): use an Okay function (Okay.Objects.setName(\"Box\", obj))");
}
std::string ObjText(js::Runtime&, js::HostObj* h) {
    GameObject* g = GameObject::FromInstanceId(h->id);
    return g ? "object '" + g->name + "'" : std::string("removed object");
}

// ---- Vector3 (host class kVec): x, y, z here, methods on its prototype
bool VecGet(js::Runtime&, js::HostObj* h, js::String* key, Value& out) {
    const std::u16string& k = key->s;
    if (k.size() == 1 && k[0] >= u'x' && k[0] <= u'z') { out = Value::Num(h->v[k[0] - u'x']); return true; }
    return false;   // the Vector3 prototype: add, sub, scale, length, ...
}
bool VecSet(js::Runtime& rt, js::HostObj* h, js::String* key, const Value& v) {
    const std::u16string& k = key->s;
    if (k.size() == 1 && k[0] >= u'x' && k[0] <= u'z') {
        if (!v.IsNum()) rt.ThrowType("Vector3." + U8(key) + " must be a number");
        h->v[k[0] - u'x'] = v.n;
        return true;
    }
    rt.ThrowType("Vector3 has only x, y and z to set");
}
std::string VecText(js::Runtime&, js::HostObj* h) {
    auto f = [](double d) { return js::Runtime::NumberToStdString((double)(float)d); };
    return "(" + f(h->v[0]) + ", " + f(h->v[1]) + ", " + f(h->v[2]) + ")";
}
std::vector<std::string> VecKeys(js::Runtime&, js::HostObj*) { return {"x", "y", "z"}; }

Vec3 VecArg(js::Runtime& rt, const Value& v, const char* what) {
    if (!IsHost(v, Ctx(rt).kVec)) rt.ThrowType(std::string("Vector3 expected for ") + what + ", got " + JsTypeWord(rt, v));
    return VecOf(v);
}
Value VecCtor(js::Runtime& rt, js::CallArgs& a) {
    double c[3] = {0, 0, 0};
    for (int i = 0; i < 3; ++i) {
        Value v = a[i];
        if (v.IsUndef()) continue;
        if (!v.IsNum()) rt.ThrowType("Vector3 takes numbers (x, y, z)");
        c[i] = v.n;
    }
    return MakeVec(rt, Vec3{(float)c[0], (float)c[1], (float)c[2]});
}
double Len(const Vec3& v) { return std::sqrt((double)v.x * v.x + (double)v.y * v.y + (double)v.z * v.z); }

// ---- the OkayEngine API: Okay.<Area>.<name>(...) -> the shared table entry; slot 0 = the entry index
std::string Spelled(const ScriptApiEntry& e) { return OkayApiName(e, ApiCase::Camel); }

// A JavaScript function value for the timers (Okay.Timer.after(2, () => boom())): the timer keeps a reference and
// checks that this script is still the one running (a hot swap or a removed object makes it a no-op).
int ScheduleFunction(Impl& I, bool repeat, float seconds, const Value& fn) {
    const int ref = I.rt.Ref(fn);
    std::weak_ptr<int> alive = I.alive;
    Impl* ip = &I;
    auto run = [alive, ip, ref, repeat]() {
        if (alive.expired()) return;
        ip->owner->CallFunctionRef(ref);
        if (!repeat && !alive.expired()) ip->rt.Unref(ref);
    };
    const int timer = repeat ? okayapi::Every(I.self, seconds, run) : okayapi::After(I.self, seconds, run);
    if (timer == 0) I.rt.Unref(ref);
    return timer;
}

Value OkayCall(js::Runtime& rt, js::CallArgs& a) {
    Impl& I = Ctx(rt);
    const ScriptApiEntry& e = *I.entries[(std::size_t)a.callee->slots[0].n];
    if (e.area == "Timer" && (e.apiName == "after" || e.apiName == "every") && a.argc >= 2 && rt.IsCallable(a[1])) {
        if (!a[0].IsNum()) rt.ThrowType(Spelled(e) + ": the seconds must be a number");
        return Value::Num(ScheduleFunction(I, e.apiName == "every", (float)a[0].n, a[1]));
    }
    if ((std::size_t)a.argc > e.params.size())
        rt.ThrowType(Spelled(e) + " takes at most " + std::to_string(e.params.size()) + " argument" +
                     (e.params.size() == 1 ? "" : "s") + ", got " + std::to_string(a.argc));
    std::vector<vs::VsValue> raw;
    raw.reserve((std::size_t)a.argc);
    for (int i = 0; i < a.argc; ++i) {
        if (rt.IsCallable(a[i])) rt.ThrowType(Spelled(e) + ": argument " + std::to_string(i + 1) + " can't be a function here");
        raw.push_back(a[i].IsUndef() || a[i].IsNull() ? vs::VsValue{} : ToVs(rt, a[i]));
    }
    std::string err;
    vs::VsValue r;
    try {
        r = CallScriptApiChecked(e, I.self, raw, err);
    } catch (const std::exception& ex) {
        err = ex.what();
    }
    if (!err.empty()) {
        // the API's rule for JavaScript: one warning per place in the script, and the call gives an empty answer
        const int line = CurrentLine(rt);
        if (I.warnedAt.insert(e.area + "." + e.apiName + ":" + std::to_string(line)).second) {
            const GameObject* g = I.self;
            Log::Warning("Script on '", g ? g->name : std::string("?"), "', line ", line, ": ", Spelled(e), ": ", err);
        }
    }
    if (e.ret == ScriptApiType::Void) return Value();
    return FromVs(rt, r);
}

// ---- areas (host class kArea): Okay.Transform ... A name that is not there is an error with the nearest real one.
bool AreaGet(js::Runtime& rt, js::HostObj* h, js::String* key, Value& out) {
    Impl& I = Ctx(rt);
    const std::string k = U8(key);
    const auto& fns = I.areaFns[(std::size_t)h->i32];
    auto it = fns.find(k);
    if (it != fns.end()) { out = rt.GetRef(it->second); return true; }
    if (k == "then" || k == "toJSON" || k == "constructor" || k == "toString") return false;
    std::string best;
    int bestD = 3;
    for (const auto& kv : fns) {
        const int d = script::checker_detail::EditDistance(k, kv.first);
        if (d < bestD) { bestD = d; best = kv.first; }
    }
    const std::string where = I.areaNames[(std::size_t)h->i32];
    rt.ThrowType("'" + where + "." + k + "' is not part of the OkayEngine API" +
                 (best.empty() ? std::string() : "; did you mean '" + where + "." + best + "'?"));
}
bool AreaSet(js::Runtime& rt, js::HostObj*, js::String*, const Value&) { rt.ThrowType("the Okay API objects can't be changed"); }
std::string AreaText(js::Runtime& rt, js::HostObj* h) { return Ctx(rt).areaNames[(std::size_t)h->i32]; }
std::vector<std::string> AreaKeys(js::Runtime& rt, js::HostObj* h) {
    std::vector<std::string> out;
    for (const auto& kv : Ctx(rt).areaFns[(std::size_t)h->i32]) out.push_back(kv.first);
    std::sort(out.begin(), out.end());
    return out;
}

void InstallBindings(Impl& I, bool quiet) {
    js::Runtime& rt = I.rt;
    if (!quiet) rt.printSink = [](const std::string& s) { Log::Info(s); };
    I.kObj = rt.AddHostClass({"object", ObjGet, ObjSet, ObjText, nullptr});
    I.kVec = rt.AddHostClass({"Vector3", VecGet, VecSet, VecText, VecKeys});
    I.kArea = rt.AddHostClass({"Okay", AreaGet, AreaSet, AreaText, AreaKeys});
    Impl* ip = &I;
    rt.onHostFree = [ip](js::HostObj* h) {
        if (h->hostClass != ip->kObj) return;
        auto it = ip->objCache.find(h->id);
        if (it != ip->objCache.end() && it->second == h) ip->objCache.erase(it);
    };
    I.objProto = rt.NewObject();
    rt.Ref(Value::Obj(I.objProto));
    js::DefNative(rt, I.objProto, "toString", [](js::Runtime& rt, js::CallArgs& a) {
        if (!IsHost(a.thisv, Ctx(rt).kObj)) rt.ThrowType("toString needs an object");
        return Value::Str(S(rt, ObjText(rt, H(a.thisv))));
    }, 0);
    // Vector3: a constructor; its prototype holds the vector's own methods (JavaScript has no operator overloading)
    I.vecProto = rt.NewObject();
    rt.Ref(Value::Obj(I.vecProto));
    js::Object* vp = I.vecProto;
    js::DefNative(rt, vp, "toString", [](js::Runtime& rt, js::CallArgs& a) { return Value::Str(S(rt, VecText(rt, H(Value::Obj(rt.ToObject(a.thisv)))))); }, 0);
    js::DefNative(rt, vp, "add", [](js::Runtime& rt, js::CallArgs& a) { return MakeVec(rt, VecArg(rt, a.thisv, "add") + VecArg(rt, a[0], "add")); }, 1);
    js::DefNative(rt, vp, "sub", [](js::Runtime& rt, js::CallArgs& a) { return MakeVec(rt, VecArg(rt, a.thisv, "sub") - VecArg(rt, a[0], "sub")); }, 1);
    js::DefNative(rt, vp, "scale", [](js::Runtime& rt, js::CallArgs& a) {
        Vec3 v = VecArg(rt, a.thisv, "scale");
        if (a[0].IsNum()) return MakeVec(rt, v * (float)a[0].n);
        Vec3 w = VecArg(rt, a[0], "scale");
        return MakeVec(rt, Vec3{v.x * w.x, v.y * w.y, v.z * w.z});
    }, 1);
    js::DefNative(rt, vp, "div", [](js::Runtime& rt, js::CallArgs& a) {
        Vec3 v = VecArg(rt, a.thisv, "div");
        if (!a[0].IsNum()) rt.ThrowType("Vector3.div needs a number");
        float d = (float)a[0].n;
        return MakeVec(rt, Vec3{v.x / d, v.y / d, v.z / d});
    }, 1);
    js::DefNative(rt, vp, "negate", [](js::Runtime& rt, js::CallArgs& a) { return MakeVec(rt, VecArg(rt, a.thisv, "negate") * -1.0f); }, 0);
    js::DefNative(rt, vp, "clone", [](js::Runtime& rt, js::CallArgs& a) { return MakeVec(rt, VecArg(rt, a.thisv, "clone")); }, 0);
    js::DefNative(rt, vp, "equals", [](js::Runtime& rt, js::CallArgs& a) {
        Vec3 v = VecArg(rt, a.thisv, "equals");
        if (!IsHost(a[0], Ctx(rt).kVec)) return Value::Bool(false);
        Vec3 w = VecOf(a[0]);
        return Value::Bool(v.x == w.x && v.y == w.y && v.z == w.z);
    }, 1);
    js::DefNative(rt, vp, "set", [](js::Runtime& rt, js::CallArgs& a) {
        VecArg(rt, a.thisv, "set");
        for (int i = 0; i < 3; ++i) {
            if (!a[i].IsNum()) rt.ThrowType("Vector3.set takes numbers (x, y, z)");
            H(a.thisv)->v[i] = a[i].n;
        }
        return a.thisv;
    }, 3);
    js::DefNative(rt, vp, "length", [](js::Runtime& rt, js::CallArgs& a) { return Value::Num(Len(VecArg(rt, a.thisv, "length"))); }, 0);
    js::DefNative(rt, vp, "lengthSquared", [](js::Runtime& rt, js::CallArgs& a) {
        const double l = Len(VecArg(rt, a.thisv, "lengthSquared"));
        return Value::Num(l * l);
    }, 0);
    js::DefNative(rt, vp, "normalized", [](js::Runtime& rt, js::CallArgs& a) {
        const Vec3 v = VecArg(rt, a.thisv, "normalized");
        const double l = Len(v);
        return MakeVec(rt, l > 1e-9 ? Vec3{(float)(v.x / l), (float)(v.y / l), (float)(v.z / l)} : Vec3{0, 0, 0});
    }, 0);
    js::DefNative(rt, vp, "dot", [](js::Runtime& rt, js::CallArgs& a) {
        const Vec3 v = VecArg(rt, a.thisv, "dot"), w = VecArg(rt, a[0], "dot");
        return Value::Num((double)v.x * w.x + (double)v.y * w.y + (double)v.z * w.z);
    }, 1);
    js::DefNative(rt, vp, "cross", [](js::Runtime& rt, js::CallArgs& a) {
        const Vec3 v = VecArg(rt, a.thisv, "cross"), w = VecArg(rt, a[0], "cross");
        return MakeVec(rt, Vec3{v.y * w.z - v.z * w.y, v.z * w.x - v.x * w.z, v.x * w.y - v.y * w.x});
    }, 1);
    js::DefNative(rt, vp, "distance", [](js::Runtime& rt, js::CallArgs& a) {
        const Vec3 v = VecArg(rt, a.thisv, "distance"), w = VecArg(rt, a[0], "distance");
        return Value::Num(Len(Vec3{v.x - w.x, v.y - w.y, v.z - w.z}));
    }, 1);
    js::DefNative(rt, vp, "lerp", [](js::Runtime& rt, js::CallArgs& a) {
        const Vec3 v = VecArg(rt, a.thisv, "lerp"), w = VecArg(rt, a[0], "lerp");
        if (!a[1].IsNum()) rt.ThrowType("Vector3.lerp(to, t): t must be a number");
        const double t = a[1].n;
        return MakeVec(rt, Vec3{(float)(v.x + (w.x - v.x) * t), (float)(v.y + (w.y - v.y) * t), (float)(v.z + (w.z - v.z) * t)});
    }, 2);
    js::NativeFunc* vc = rt.NewNative(VecCtor, "Vector3", 3);
    vc->ctor = true;
    rt.MakeLazyProps(vc);
    vc->AddRaw(rt.atoms->prototype, Value::Obj(I.vecProto), 0);
    I.vecProto->AddRaw(rt.atoms->constructor, Value::Obj(vc), js::kHidden);
    rt.SetGlobal("Vector3", Value::Obj(vc));
    // Okay and its areas: every API entry of the shared table, camelCase
    I.entries = OkayApiEntries();
    std::unordered_map<std::string, int> areaIndex;
    auto areaOf = [&](const std::string& area) {
        auto it = areaIndex.find(area);
        if (it != areaIndex.end()) return it->second;
        const int idx = (int)I.areaNames.size();
        I.areaNames.push_back(area == "Okay" ? std::string("Okay") : "Okay." + area);
        I.areaFns.emplace_back();
        areaIndex[area] = idx;
        return idx;
    };
    const int root = areaOf("Okay");
    for (std::size_t i = 0; i < I.entries.size(); ++i) {
        const ScriptApiEntry& e = *I.entries[i];
        const std::string fn = OkayApiCased(e.apiName, ApiCase::Camel);
        js::NativeFunc* f = rt.NewNative(OkayCall, fn.c_str(), (int)e.params.size(), {Value::Num((double)i)});
        I.areaFns[(std::size_t)areaOf(e.area)][fn] = rt.Ref(Value::Obj(f));
    }
    std::vector<js::HostObj*> areaObjs;
    for (std::size_t i = 0; i < I.areaNames.size(); ++i) {
        js::HostObj* h = rt.NewHost(I.kArea, nullptr);
        h->i32 = (int)i;
        rt.Ref(Value::Obj(h));
        areaObjs.push_back(h);
    }
    for (const auto& [area, idx] : areaIndex)
        if (idx != root) I.areaFns[(std::size_t)root][area] = rt.Ref(Value::Obj(areaObjs[(std::size_t)idx]));
    rt.SetGlobal("Okay", Value::Obj(areaObjs[(std::size_t)root]));
    for (js::GcObj* k : rt.OwnKeys(rt.global, true, false)) I.builtinGlobals.insert(U8(static_cast<js::String*>(k)));
}

// The hook a script defines for an engine event, camelCase ("Update" -> "onUpdate", "on_trigger_enter" ->
// "onOverlapBegin"); a name that is no engine event (a message: Okay.Events.send("hurt", ...)) is used as it is.
std::string HookFor(const std::string& event) {
    std::string snake;
    for (std::size_t i = 0; i < event.size(); ++i) {   // "OnEnable" -> "on_enable"
        const char c = event[i];
        if (std::isupper((unsigned char)c)) {
            if (i > 0 && event[i - 1] != '_') snake += '_';
            snake += (char)std::tolower((unsigned char)c);
        } else snake += c;
    }
    for (const OkayApiHook& h : OkayApiHooks())
        if (event == h.event || snake == h.event) return OkayApiCased(h.hook, ApiCase::Camel);
    return event;
}

} // namespace

// ============================================================ the IScriptVM
JavaScriptVM::JavaScriptVM() : m_impl(std::make_unique<Impl>()) {
    m_impl->owner = this;
    InstallBindings(*m_impl, false);
}
JavaScriptVM::~JavaScriptVM() = default;

// ============================================================ the script debugger (okay/Scripting/ScriptDebug.hpp)
namespace {

scriptdbg::Variable DescribeJs(js::Runtime& rt, const std::string& name, const Value& v) {
    scriptdbg::Variable out;
    out.name = name;
    Impl& I = Ctx(rt);
    if (v.IsUndef()) { out.value = "undefined"; out.type = "undefined"; }
    else if (v.IsNull()) { out.value = "null"; out.type = "null"; }
    else if (v.IsBool()) { out.value = v.b ? "true" : "false"; out.type = "bool"; }
    else if (v.IsNum()) { out.value = rt.Display(v); out.type = "number"; }
    else if (v.IsStr()) { out.value = "\"" + U8(v.S()) + "\""; out.type = "text"; }
    else if (IsHost(v, I.kVec) || IsHost(v, I.kObj)) {
        const scriptdbg::ValueText t = scriptdbg::DescribeValue(ToVs(rt, v));
        out.value = t.value;
        out.type = t.type;
    } else if (rt.IsArray(v)) {
        const std::size_t n = static_cast<js::ArrayObj*>(v.O())->length;
        out.value = "[" + std::to_string(n) + (n == 1 ? " item]" : " items]");
        out.type = "list";
    } else if (v.IsObj() && v.O()->IsCallable()) { out.value = "function"; out.type = "function"; }
    else if (v.IsObj()) {
        std::size_t n = 0;
        for (const js::Prop& p : v.O()->props) if (p.flags & js::kEnumerable) ++n;
        out.value = "{" + std::to_string(n) + (n == 1 ? " field}" : " fields}");
        out.type = "object";
    } else { out.value = rt.TypeOf(v); out.type = rt.TypeOf(v); }
    return out;
}

class JsDebugTarget : public scriptdbg::IDebugTarget {
public:
    JsDebugTarget(Impl& i) : I(i) {}
    const char* Language() const override { return "javascript"; }
    std::vector<scriptdbg::StackFrame> CallStack() override {
        std::vector<scriptdbg::StackFrame> out;
        for (const js::Runtime::StackEntry& e : I.rt.CallStack())
            out.push_back({e.function == "<script>" ? "(top level)" : e.function,
                           e.chunk == "script" ? scriptdbg::ScriptDebugger::CurrentFile() : e.chunk, e.line});
        return out;
    }
    std::vector<scriptdbg::Variable> Locals(int frame) override {
        std::vector<scriptdbg::Variable> out;
        for (const auto& kv : I.rt.Locals(frame)) out.push_back(DescribeJs(I.rt, kv.first, kv.second));
        const Value self = I.rt.FrameThis(frame);
        if (self.IsObj()) out.push_back(DescribeJs(I.rt, "this", self));
        std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
        return out;
    }
    std::vector<scriptdbg::Variable> Globals() override {
        std::vector<scriptdbg::Variable> out;
        js::Runtime& rt = I.rt;
        auto take = [&](js::Object* o, bool skipBuiltins) {
            for (const js::Prop& p : o->props) {
                if (p.key->kind != js::Kind::String || (p.flags & js::kAccessor) || p.v.IsEmpty()) continue;
                if (o != rt.lexicals && !(p.flags & js::kEnumerable)) continue;
                if (p.v.IsObj() && p.v.O()->IsCallable()) continue;
                const std::string n = U8(static_cast<js::String*>(p.key));
                if (glue::IsEngineSetName(n) || (skipBuiltins && I.builtinGlobals.count(n))) continue;
                bool dup = false;
                for (const auto& x : out) if (x.name == n) dup = true;
                if (!dup) out.push_back(DescribeJs(rt, n, p.v));
            }
        };
        if (I.style != 0) take(rt.GetRef(I.scriptRef).O(), false);
        take(rt.lexicals, false);
        take(rt.global, true);
        std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
        return out;
    }
    // There is no eval in game scripts; the debugger compiles `export default function (locals...) { return (expr); }`
    // itself and calls it with the frame's locals and `this`, so a watch reads exactly what the frame sees.
    bool Evaluate(const std::string& expression, int frame, scriptdbg::Variable& out, std::string& error) override {
        js::Runtime& rt = I.rt;
        std::vector<std::pair<std::string, Value>> locals = rt.Locals(frame);
        std::string params;
        std::vector<Value> args;
        for (const auto& kv : locals) {
            bool ident = !kv.first.empty() && !std::isdigit((unsigned char)kv.first[0]);
            for (char c : kv.first) if (!std::isalnum((unsigned char)c) && c != '_' && c != '$') ident = false;
            if (!ident) continue;
            params += (params.empty() ? "" : ", ") + kv.first;
            args.push_back(kv.second);
        }
        Value fn;
        js::SyntaxError se;
        if (!rt.Compile("export default function (" + params + ") { return (" + expression + "\n); }", "watch", fn, &se)) {
            error = se.message;
            return false;
        }
        Value made, r;
        std::string err;
        if (!rt.CallHost(fn, Value(), {}, &made, &err) || !rt.IsCallable(made)) {
            error = err.empty() ? "not an expression" : err;
            return false;
        }
        if (!rt.CallHost(made, rt.FrameThis(frame), args, &r, &err)) {
            error = err;
            return false;
        }
        out = DescribeJs(rt, expression, r);
        return true;
    }
    Impl& I;
};

void JsLineHook(js::Runtime& rt, int line) {
    auto& dbg = scriptdbg::ScriptDebugger::Get();
    if (!dbg.Active()) return;
    std::vector<js::Runtime::StackEntry> st = rt.CallStack();
    if (st.empty() || st[0].chunk != "script") return;   // the debugger's own watch functions
    JsDebugTarget target(Ctx(rt));
    dbg.AtLine(target, "", line, rt.Depth());
}

void JsErrorHook(js::Runtime& rt, const Value& exc) {
    auto& dbg = scriptdbg::ScriptDebugger::Get();
    if (!dbg.ErrorsActive()) return;
    std::vector<js::Runtime::StackEntry> st = rt.CallStack();
    if (st.empty() || st[0].chunk != "script") return;
    std::string msg;
    try { msg = rt.ExceptionText(exc); } catch (...) { msg = "uncaught exception"; }
    JsDebugTarget target(Ctx(rt));
    dbg.AtError(target, "", st[0].line, msg);
}

// Hot reload: a value of one script runtime rebuilt in another. Primitives, arrays, plain objects (cycles kept, depth
// limited) and engine values cross; functions, class instances, Maps and other objects do not (undefined).
Value CopyJs(js::Runtime& from, js::Runtime& to, const Value& v, std::unordered_map<js::Object*, js::Object*>& seen,
             int depth) {
    if (v.IsUndef() || v.IsNull() || v.IsBool() || v.IsNum()) return v;
    if (v.IsStr()) return Value::Str(S(to, U8(v.S())));
    if (!v.IsObj()) return Value();
    Impl& A = Ctx(from);
    if (IsHost(v, A.kVec) || IsHost(v, A.kObj)) return FromVs(to, ToVs(from, v));
    if (auto it = seen.find(v.O()); it != seen.end()) return Value::Obj(it->second);
    if (depth > 64) return Value();
    if (from.IsArray(v)) {
        js::ArrayObj* src = static_cast<js::ArrayObj*>(v.O());
        js::ArrayObj* a = to.NewArray(src->elems.size());
        seen[src] = a;
        for (const Value& x : src->elems) a->elems.push_back(x.IsEmpty() ? Value() : CopyJs(from, to, x, seen, depth + 1));
        a->length = (std::uint32_t)a->elems.size();
        return Value::Obj(a);
    }
    js::Object* o = v.O();
    if (o->cls != js::Cls::Ordinary || !o->proto || o->proto->proto) return Value();   // only plain { } objects
    js::Object* n = to.NewObject();
    seen[o] = n;
    for (const js::Prop& p : o->props) {
        if (p.key->kind != js::Kind::String || (p.flags & js::kAccessor) || !(p.flags & js::kEnumerable)) continue;
        Value x = CopyJs(from, to, p.v, seen, depth + 1);
        to.DefineData(n, to.Intern(static_cast<js::String*>(p.key)->s), x);
    }
    return Value::Obj(n);
}

const char* JsKind(js::Runtime& rt, const Value& v) {
    Impl& I = Ctx(rt);
    if (v.IsUndef() || v.IsNull()) return "null";
    if (IsHost(v, I.kVec)) return "vector";
    if (IsHost(v, I.kObj)) return "engine";
    if (rt.IsArray(v)) return "list";
    if (v.IsObj() && v.O()->IsCallable()) return "function";
    return rt.TypeOf(v);
}

} // namespace

void JavaScriptVM::CarryState(JavaScriptVM& fromVm, JavaScriptVM& toVm, HotReloadResult& result) {
    if (!fromVm.m_impl->loaded || !toVm.m_impl->loaded) return;
    Impl& A = *fromVm.m_impl;
    Impl& B = *toVm.m_impl;
    std::unordered_map<js::Object*, js::Object*> seen;
    std::set<std::string> oldNames, newNames;
    // the places a script keeps its state, each copied to the same place: the script object (styles 1 and 2), top-level
    // let / const / class, and globals
    struct Place { js::Object* a; js::Object* b; bool skipBuiltins; };
    std::vector<Place> places;
    if (A.style != 0 && B.style != 0) places.push_back({A.rt.GetRef(A.scriptRef).O(), B.rt.GetRef(B.scriptRef).O(), false});
    else if (A.style != 0) places.push_back({A.rt.GetRef(A.scriptRef).O(), nullptr, false});
    places.push_back({A.rt.lexicals, B.rt.lexicals, false});
    places.push_back({A.rt.global, B.rt.global, true});
    auto usable = [](Impl& X, js::Object* o, const js::Prop& p, bool skipBuiltins) {
        if (p.key->kind != js::Kind::String || (p.flags & js::kAccessor) || !(p.flags & js::kWritable)) return false;
        if (o != X.rt.lexicals && !(p.flags & js::kEnumerable)) return false;
        if (p.v.IsEmpty() || (p.v.IsObj() && p.v.O()->IsCallable())) return false;
        const std::string n = U8(static_cast<const js::String*>(p.key));
        return !glue::IsEngineSetName(n) && !(skipBuiltins && X.builtinGlobals.count(n));
    };
    for (const Place& pl : places) {
        std::vector<std::pair<std::string, Value>> items;
        for (const js::Prop& p : pl.a->props)
            if (usable(A, pl.a, p, pl.skipBuiltins)) items.emplace_back(U8(static_cast<const js::String*>(p.key)), p.v);
        for (const auto& [n, val] : items) {
            if (!oldNames.insert(n).second) continue;
            js::Prop* q = pl.b ? pl.b->FindRaw(B.rt.Intern(js::Utf8To16(n))) : nullptr;
            const bool ok = q && usable(B, pl.b, *q, pl.skipBuiltins) && std::string(JsKind(A.rt, val)) == JsKind(B.rt, q->v);
            if (!ok) { result.dropped.push_back(n); continue; }
            try {
                q->v = CopyJs(A.rt, B.rt, val, seen, 0);
                result.kept.push_back(n);
            } catch (...) {   // the heap is full (or a copy threw): the new default stays
                B.rt.exception = Value();
                result.dropped.push_back(n);
            }
        }
    }
    std::vector<std::pair<js::Object*, bool>> pb;
    if (B.style != 0) pb.push_back({B.rt.GetRef(B.scriptRef).O(), false});
    pb.push_back({B.rt.lexicals, false});
    pb.push_back({B.rt.global, true});
    for (const auto& [o, skip] : pb)
        for (const js::Prop& p : o->props)
            if (usable(B, o, p, skip)) {
                std::string n = U8(static_cast<const js::String*>(p.key));
                if (!oldNames.count(n) && newNames.insert(n).second) result.added.push_back(n);
            }
    std::sort(result.kept.begin(), result.kept.end());
    std::sort(result.dropped.begin(), result.dropped.end());
    std::sort(result.added.begin(), result.added.end());
}

namespace {
const bool kJsCarrier = (hotreload::RegisterStateCarrier(
                             "javascript",
                             [](IScriptVM& from, IScriptVM& to, HotReloadResult& r) {
                                 auto* a = dynamic_cast<JavaScriptVM*>(&from);
                                 auto* b = dynamic_cast<JavaScriptVM*>(&to);
                                 if (a && b) JavaScriptVM::CarryState(*a, *b, r);
                                 else hotreload::CarryGlobals(from, to, r);
                             }),
                         true);
} // namespace

void JavaScriptVM::SetMemoryLimit(std::size_t bytes) {
    m_memoryLimit = bytes;
    m_impl->rt.memoryLimit = bytes;
}

bool JavaScriptVM::Validate(const std::string& source, std::string* error) {
    js::Runtime tmp;
    auto errs = tmp.CheckSyntax(source, "script");
    if (!errs.empty()) {
        if (error) *error = "line " + std::to_string(errs[0].line) + ": " + errs[0].message;
        return false;
    }
    return RemovedNamesOk(source, error);
}

bool JavaScriptVM::RemovedNamesOk(const std::string& source, std::string* error) {
    const std::vector<ScriptDiagnostic> uses = FindRemovedApiUses(source, kLanguage);
    if (uses.empty()) return true;
    if (error) {
        const ScriptDiagnostic& d = uses[0];
        *error = "line " + std::to_string(d.line) + (d.column > 0 ? ", column " + std::to_string(d.column) : std::string()) +
                 ": " + d.message;
        if (uses.size() > 1) *error += " (and " + std::to_string(uses.size() - 1) + " more)";
    }
    return false;
}

std::vector<ScriptDiagnostic> JavaScriptVM::ValidateAll(const std::string& source) {
    js::Runtime tmp;
    std::vector<ScriptDiagnostic> out;
    for (const js::SyntaxError& e : tmp.CheckSyntax(source, "script")) out.push_back(ScriptDiagnostic{e.line, e.message, 0, e.column});
    for (const ScriptDiagnostic& d : FindRemovedApiUses(source, kLanguage)) out.push_back(d);   // the other engine's names
    std::vector<ScriptDiagnostic> warn = Lint(source);
    out.insert(out.end(), warn.begin(), warn.end());
    return out;
}

bool JavaScriptVM::Load(const std::string& source, std::string* error) {
    // the other engine's names are refused before anything runs: "line 4, column 5: 'Input.GetKey' is not part of ..."
    if (!RemovedNamesOk(source, error)) return false;
    m_impl = std::make_unique<Impl>();   // a reload starts clean
    m_impl->owner = this;
    InstallBindings(*m_impl, m_quiet);
    js::Runtime& rt = m_impl->rt;
    rt.memoryLimit = m_memoryLimit;
    if (m_host) m_impl->self = m_host->gameObject;   // top-level code may call the API on its own object
    js::Value fn;
    js::SyntaxError se;
    if (!rt.Compile(source, "script", fn, &se)) {
        if (error) *error = "line " + std::to_string(se.line) + ": " + se.message;
        return false;
    }
    rt.SetBudget(m_budget);
    std::string err;
    js::Value exported;
    if (!rt.CallHost(fn, Value(), {}, &exported, &err)) {
        if (error) *error = err;
        return false;
    }
    m_impl->style = 0;
    if (exported.IsObj()) {
        if (rt.IsConstructor(exported) && exported.O()->cls == js::Cls::Closure &&
            (static_cast<js::Closure*>(exported.O())->code->flags & js::PF_ClassCtor)) {
            int keep = rt.Ref(exported);
            js::Value inst;
            rt.SetBudget(m_budget);
            bool ok = rt.ConstructHost(exported, {}, &inst, &err);
            rt.Unref(keep);
            if (!ok) {
                if (error) *error = err;
                return false;
            }
            m_impl->style = 2;
            m_impl->scriptRef = rt.Ref(inst);
        } else if (!exported.O()->IsCallable()) {
            m_impl->style = 1;
            m_impl->scriptRef = rt.Ref(exported);
        }
    }
    m_impl->loaded = true;
    if (m_host) Bind(m_host);
    return true;
}

void JavaScriptVM::Bind(ScriptHost* host) {
    m_host = host;
    if (host) m_impl->self = host->gameObject;   // the API's default object
}

void JavaScriptVM::CallFunctionRef(int ref) {
    if (!m_impl->loaded) return;
    js::Runtime& rt = m_impl->rt;
    if (m_host) m_impl->self = m_host->gameObject;
    if (m_impl->running == 0) rt.SetBudget(m_budget);
    ++m_impl->running;
    std::string err;
    Value r;
    const bool ok = rt.CallHost(rt.GetRef(ref), Value(), {}, &r, &err);
    --m_impl->running;
    if (!ok) {
        ++m_errorCount;
        m_lastError = err;
        glue::ReportHandlerError(m_impl->self, "timer function: " + err);
    }
}

bool JavaScriptVM::Run(const std::string& engineName, const std::vector<vs::VsValue>& args, vs::VsValue* ret,
                       std::string* error) {
    if (!m_impl->loaded) return false;
    js::Runtime& rt = m_impl->rt;
    Value holder = m_impl->style != 0 ? rt.GetRef(m_impl->scriptRef) : Value::Obj(rt.global);
    Value fn;
    std::string used;
    for (const std::string& n : {HookFor(engineName)}) {
        Value f;
        js::String* key = rt.Intern(js::Utf8To16(n));
        if (m_impl->style == 0) {
            if (js::Prop* p = rt.lexicals->FindRaw(key)) f = p->v;
            else if (js::Prop* g = rt.global->FindRaw(key)) f = (g->flags & js::kAccessor) ? Value() : g->v;
        } else {
            // the script object and its prototype chain (methods of the exported class)
            for (js::Object* o = holder.O(); o && f.IsUndef(); o = o->proto) {
                js::Prop* p = o->FindRaw(key);
                if (p && !(p->flags & js::kAccessor)) f = p->v;
            }
        }
        if (rt.IsCallable(f)) {
            fn = f;
            used = n;
            break;
        }
    }
    if (fn.IsUndef()) return false;
    if (m_host) m_impl->self = m_host->gameObject;
    std::vector<Value> jsArgs;
    try {
        for (const auto& a : args) jsArgs.push_back(FromVs(rt, a));
    } catch (const js::JsTerminate& t) {   // the heap is full: report it like any other stop
        if (error) *error = used + "(): " + t.why;
        else glue::ReportHandlerError(m_impl->self, used + "(): " + t.why);
        return true;
    }
    if (m_impl->running == 0) {
        rt.SetBudget(m_budget);
        // the debugger's hooks, only while it may stop (no cost in a game without breakpoints)
        const auto& dbg = scriptdbg::ScriptDebugger::Get();
        rt.lineHook = dbg.Active() ? JsLineHook : nullptr;
        rt.errorHook = dbg.ErrorsActive() ? JsErrorHook : nullptr;
    }
    ++m_impl->running;
    std::string err;
    Value r;
    bool ok = rt.CallHost(fn, m_impl->style != 0 ? holder : Value(), jsArgs, &r, &err);
    --m_impl->running;
    if (ret) *ret = ok ? ToVs(rt, r) : vs::VsValue{};
    if (!ok) {
        std::string msg = used + "(): " + err;
        if (error) {
            *error = msg;
            return true;
        }
        ++m_errorCount;
        m_lastError = err;
        glue::ReportHandlerError(m_impl->self, msg);
    }
    return true;
}

void JavaScriptVM::CallStart() {
    Run("Awake", {}, nullptr, nullptr);
    Run("OnEnable", {}, nullptr, nullptr);
    Run("Start", {}, nullptr, nullptr);
}

void JavaScriptVM::CallUpdate(float deltaTime) {
    if (m_host) m_host->deltaTime = deltaTime;
    Run("Update", {vs::VsValue{deltaTime}}, nullptr, nullptr);
}

void JavaScriptVM::CallEvent(const std::string& function) {
    std::vector<vs::VsValue> args;
    if (function == "on_fixed_update" && m_host) args.push_back(vs::VsValue{m_host->deltaTime});
    Run(function, args, nullptr, nullptr);
}

void JavaScriptVM::CallEventWith(const std::string& function, const vs::VsValue& arg) { Run(function, {arg}, nullptr, nullptr); }

vs::VsValue JavaScriptVM::CallEventArgs(const std::string& function, const std::vector<vs::VsValue>& args, std::string* error) {
    vs::VsValue r;
    Run(function, args, &r, error);
    return r;
}

bool JavaScriptVM::HasEvent(const std::string& function) const {
    if (!m_impl->loaded) return false;
    js::Runtime& rt = m_impl->rt;
    for (const std::string& n : {HookFor(function)}) {
        js::String* key = rt.Intern(js::Utf8To16(n));
        Value f;
        if (m_impl->style == 0) {
            if (js::Prop* p = rt.lexicals->FindRaw(key)) f = p->v;
            else if (js::Prop* g = rt.global->FindRaw(key)) f = g->v;
        } else
            for (js::Object* o = rt.GetRef(m_impl->scriptRef).O(); o && f.IsUndef(); o = o->proto)
                if (js::Prop* p = o->FindRaw(key)) f = (p->flags & js::kAccessor) ? Value() : p->v;
        if (rt.IsCallable(f)) return true;
    }
    return false;
}

vs::VsValue JavaScriptVM::GetGlobal(const std::string& name) const {
    if (!m_impl->loaded) return {};
    js::Runtime& rt = m_impl->rt;
    js::String* key = rt.Intern(js::Utf8To16(name));
    if (m_impl->style != 0) {
        js::Object* o = rt.GetRef(m_impl->scriptRef).O();
        if (js::Prop* p = o->FindRaw(key))
            if (!(p->flags & js::kAccessor)) return ToVs(rt, p->v);
    }
    if (js::Prop* p = rt.lexicals->FindRaw(key)) return p->v.IsEmpty() ? vs::VsValue{} : ToVs(rt, p->v);
    if (js::Prop* p = rt.global->FindRaw(key)) return (p->flags & js::kAccessor) ? vs::VsValue{} : ToVs(rt, p->v);
    return {};
}

void JavaScriptVM::SetGlobal(const std::string& name, const vs::VsValue& v) {
    if (!m_impl->loaded) return;
    js::Runtime& rt = m_impl->rt;
    js::String* key;
    Value nv;
    try {
        key = rt.Intern(js::Utf8To16(name));
        nv = FromVs(rt, v);
    } catch (const js::JsTerminate&) {
        return;   // the heap is full; the next callback reports it
    }
    if (m_impl->style != 0) {
        js::Object* o = rt.GetRef(m_impl->scriptRef).O();
        js::Prop* p = o->FindRaw(key);
        if (p && !(p->flags & js::kAccessor) && (p->flags & js::kWritable) && !rt.IsCallable(p->v)) {
            p->v = nv;   // one of the script's settings
            return;
        }
    }
    if (js::Prop* p = rt.lexicals->FindRaw(key)) {
        if (p->flags & js::kWritable) p->v = nv;
        return;
    }
    if (js::Prop* p = rt.global->FindRaw(key)) {
        if (!(p->flags & js::kAccessor) && (p->flags & js::kWritable)) p->v = nv;
        return;
    }
    rt.global->AddRaw(key, nv, js::kDefault);
}

std::vector<std::string> JavaScriptVM::GlobalNames() const {
    std::vector<std::string> out;
    if (!m_impl->loaded) return out;
    js::Runtime& rt = m_impl->rt;
    auto take = [&](js::Object* o, bool skipBuiltins) {
        for (const js::Prop& p : o->props) {
            if (p.key->kind != js::Kind::String || (p.flags & js::kAccessor)) continue;
            if (!(p.flags & js::kEnumerable) && o != rt.lexicals) continue;
            if (!IsSetting(rt, p.v)) continue;
            std::string n = U8(static_cast<js::String*>(p.key));
            if (glue::IsEngineSetName(n)) continue;
            if (skipBuiltins && m_impl->builtinGlobals.count(n)) continue;
            out.push_back(n);
        }
    };
    if (m_impl->style != 0) take(rt.GetRef(m_impl->scriptRef).O(), false);
    else {
        take(rt.lexicals, false);
        take(rt.global, true);
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

// ============================================================ editor support
namespace {

const char* const kLibMembers[][2] = {
    {"Math", "abs acos acosh asin asinh atan atan2 atanh cbrt ceil clz32 cos cosh E exp expm1 floor fround hypot imul LN10 LN2 log log10 log1p log2 LOG10E LOG2E max min PI pow random round sign sin sinh sqrt SQRT1_2 SQRT2 tan tanh trunc"},
    {"JSON", "parse stringify"},
    {"console", "log info warn error debug"},
    {"Object", "assign create defineProperties defineProperty entries freeze fromEntries getOwnPropertyDescriptor groupBy getOwnPropertyDescriptors getOwnPropertyNames getOwnPropertySymbols getPrototypeOf hasOwn is isExtensible isFrozen isSealed keys preventExtensions seal setPrototypeOf values"},
    {"Array", "from isArray of"},
    {"Number", "EPSILON isFinite isInteger isNaN isSafeInteger MAX_SAFE_INTEGER MAX_VALUE MIN_SAFE_INTEGER MIN_VALUE NaN NEGATIVE_INFINITY parseFloat parseInt POSITIVE_INFINITY"},
    {"String", "fromCharCode fromCodePoint raw"},
    {"Promise", "all allSettled any race reject resolve withResolvers"},
    {"Symbol", "for keyFor iterator asyncIterator toPrimitive toStringTag hasInstance"},
    {"RegExp", "prototype"},
    {"Reflect", "apply construct defineProperty deleteProperty get getOwnPropertyDescriptor getPrototypeOf has isExtensible ownKeys preventExtensions set setPrototypeOf"},
    {"Date", "now parse UTC"},
    {"BigInt", "asIntN asUintN"},
    {"Intl", "Collator DateTimeFormat ListFormat NumberFormat PluralRules RelativeTimeFormat getCanonicalLocales"},
};
const char* const kGlobals[] = {"console", "Math", "JSON", "Object", "Array", "String", "Number", "Boolean", "Symbol", "RegExp",
                                "Map", "Set", "Promise", "Error", "TypeError", "RangeError", "ReferenceError",
                                "SyntaxError", "Reflect", "parseInt", "parseFloat", "isNaN", "isFinite", "globalThis",
                                "queueMicrotask", "Date", "BigInt", "Intl", "WeakMap", "WeakSet", "WeakRef",
                                "FinalizationRegistry", "encodeURIComponent", "decodeURIComponent", "encodeURI", "decodeURI",
                                "Okay", "Vector3", "this", "undefined", "null", "NaN", "Infinity", "console.log"};
const char* const kVecMembers = "x y z add sub scale div negate clone equals set length lengthSquared normalized dot cross distance lerp toString";

// The space-separated names of a library row.
std::vector<std::string> Names(const char* list) {
    std::istringstream in(list);
    return {std::istream_iterator<std::string>(in), std::istream_iterator<std::string>()};
}

bool IsJsKeyword(const std::string& w) {
    for (int i = 0; i < js::kKeywordCount; ++i)
        if (w == js::kKeywords[i]) return true;
    return false;
}

const char* KindWord(ScriptApiType t) {
    switch (t) {
        case ScriptApiType::Bool: return "boolean";
        case ScriptApiType::Int: return "whole number";
        case ScriptApiType::Float: return "number";
        case ScriptApiType::String: return "string";
        case ScriptApiType::Vector3: return "Vector3";
        case ScriptApiType::Object: return "object";
        case ScriptApiType::List: return "array";
        case ScriptApiType::Any: return "any value";
        default: return "nothing";
    }
}

// "Okay.Transform.moveBy(offset: Vector3, target?: object)"
std::string JsSignature(const ScriptApiEntry& e) {
    std::string s = OkayApiName(e, ApiCase::Camel) + "(";
    for (std::size_t i = 0; i < e.params.size(); ++i)
        s += (i ? ", " : "") + OkayApiCased(e.params[i].name, ApiCase::Camel) + (e.params[i].optional ? "?" : "") + ": " +
             KindWord(e.params[i].type);
    s += ")";
    if (e.ret != ScriptApiType::Void) s += ": " + std::string(KindWord(e.ret));
    return s;
}

std::set<std::string> AreaNames() {
    std::set<std::string> out;
    for (const ScriptApiEntry* e : OkayApiEntries()) if (e->area != "Okay") out.insert(e->area);
    return out;
}

struct LintTok {
    std::string text;
    int line, col;
};

// Names and the punctuation the lint looks at, from our lexer (so strings, templates and comments are skipped
// exactly as the engine reads them). A source that does not tokenize gives none: its syntax error is reported.
std::vector<LintTok> LintTokens(const std::string& s) {
    std::vector<js::Token> toks;
    js::SyntaxError err;
    std::vector<LintTok> out;
    if (!js::Tokenize(s, toks, err)) return out;
    for (const js::Token& t : toks) {
        if (t.t == js::TT::Name) out.push_back(LintTok{js::Utf16To8(t.s), t.line, t.col});
        else if (t.t == js::TT::Punct && (t.p == js::P_Dot || t.p == js::P_LParen || t.p == js::P_RParen || t.p == js::P_LBrace))
            out.push_back(LintTok{t.p == js::P_Dot ? "." : t.p == js::P_LParen ? "(" : t.p == js::P_RParen ? ")" : "{", t.line, t.col});
        else if (t.t != js::TT::End) out.push_back(LintTok{"", t.line, t.col});
    }
    return out;
}

} // namespace

std::vector<std::string> JavaScriptVM::CompletionNames() {
    std::set<std::string> names;
    for (int i = 0; i < js::kKeywordCount; ++i) names.insert(js::kKeywords[i]);
    for (const char* g : kGlobals) names.insert(g);
    for (const auto& lib : kLibMembers)
        for (const std::string& w : Names(lib[1])) names.insert(std::string(lib[0]) + "." + w);
    for (const std::string& a : AreaNames()) names.insert("Okay." + a);
    for (const ScriptApiEntry* e : OkayApiEntries()) names.insert(OkayApiName(*e, ApiCase::Camel));
    for (const OkayApiHook& h : OkayApiHooks()) names.insert(OkayApiCased(h.hook, ApiCase::Camel));
    return {names.begin(), names.end()};
}

std::vector<std::string> JavaScriptVM::BuiltinNames() const { return CompletionNames(); }

std::string JavaScriptVM::CompletionDoc(const std::string& name) {
    if (IsJsKeyword(name)) return "JavaScript keyword";
    for (const auto& lib : kLibMembers)
        if (name == lib[0]) return std::string("JavaScript library ") + lib[0] + ": " + lib[1];
    for (const OkayApiHook& h : OkayApiHooks()) {
        const std::string hook = OkayApiCased(h.hook, ApiCase::Camel);
        if (name == hook) return "hook " + hook + "(" + h.args + "): runs " + h.doc;
    }
    if (name == "Okay") return "the OkayEngine API: Okay.log, Okay.warn, Okay.error and the areas Okay.Time, Okay.Objects, Okay.Transform, ...";
    if (name == "Vector3")
        return "new Vector3(x, y, z): a vector with x, y, z and add, sub, scale, div, negate, length, normalized, dot, cross, distance, lerp, equals, clone";
    if (name == "console.log") return "console.log(...values): writes a line to the Console";
    for (const ScriptApiEntry* e : OkayApiEntries()) {
        const std::string full = OkayApiName(*e, ApiCase::Camel);
        if (name == full || name == OkayApiCased(e->apiName, ApiCase::Camel)) return JsSignature(*e) + ". " + e->doc;
    }
    for (const std::string& a : AreaNames())
        if (name == a || name == "Okay." + a) {
            std::string fns;
            for (const ScriptApiEntry* e : OkayApiEntries())
                if (e->area == a) fns += (fns.empty() ? "" : ", ") + OkayApiCased(e->apiName, ApiCase::Camel);
            return "Okay." + a + ": " + fns;
        }
    return "";
}

std::vector<std::string> JavaScriptVM::CompletionMembers(const std::string& receiver) {
    std::set<std::string> out;
    for (const auto& lib : kLibMembers)
        if (receiver == lib[0])
            for (const std::string& w : Names(lib[1])) out.insert(w);
    if (receiver == "Okay") {
        for (const std::string& a : AreaNames()) out.insert(a);
        for (const ScriptApiEntry* e : OkayApiEntries())
            if (e->area == "Okay") out.insert(OkayApiCased(e->apiName, ApiCase::Camel));
    } else if (receiver.rfind("Okay.", 0) == 0) {
        const std::string area = receiver.substr(5);
        for (const ScriptApiEntry* e : OkayApiEntries())
            if (e->area == area) out.insert(OkayApiCased(e->apiName, ApiCase::Camel));
    } else if (receiver == "Vector3.prototype" || receiver.find("position") != std::string::npos ||
               receiver.find("velocity") != std::string::npos) {
        for (const std::string& w : Names(kVecMembers)) out.insert(w);
    }
    return {out.begin(), out.end()};
}

std::vector<ScriptDiagnostic> JavaScriptVM::Lint(const std::string& source) {
    std::vector<ScriptDiagnostic> out;
    const std::set<std::string> areas = AreaNames();
    std::vector<LintTok> t = LintTokens(source);
    auto nearest = [](const std::string& w, const std::vector<std::string>& names) {
        std::string best;
        int bestD = 3;
        for (const std::string& n : names) {
            const int d = script::checker_detail::EditDistance(w, n);
            if (d < bestD) { bestD = d; best = n; }
        }
        return best;
    };
    // Okay.<Area>.<name> and Okay.<name>: a name the API does not have
    for (std::size_t i = 0; i + 2 < t.size(); ++i) {
        if (t[i].text != "Okay" || t[i + 1].text != "." || (i > 0 && t[i - 1].text == ".")) continue;
        const LintTok& a = t[i + 2];
        if (areas.count(a.text)) {
            if (i + 4 >= t.size() || t[i + 3].text != ".") continue;
            const LintTok& f = t[i + 4];
            std::vector<std::string> fns;
            for (const ScriptApiEntry* e : OkayApiEntries())
                if (e->area == a.text) fns.push_back(OkayApiCased(e->apiName, ApiCase::Camel));
            if (std::find(fns.begin(), fns.end(), f.text) != fns.end()) continue;
            const std::string best = nearest(f.text, fns);
            out.push_back(ScriptDiagnostic{f.line, "'Okay." + a.text + "." + f.text + "' is not part of the OkayEngine API" +
                                                       (best.empty() ? "" : "; did you mean 'Okay." + a.text + "." + best + "'?"),
                                           1, f.col});
            continue;
        }
        std::vector<std::string> roots(areas.begin(), areas.end());
        bool isRoot = false;
        for (const ScriptApiEntry* e : OkayApiEntries())
            if (e->area == "Okay") {
                roots.push_back(OkayApiCased(e->apiName, ApiCase::Camel));
                if (roots.back() == a.text) isRoot = true;
            }
        if (isRoot) continue;
        const std::string best = nearest(a.text, roots);
        out.push_back(ScriptDiagnostic{a.line, "'Okay." + a.text + "' is not part of the OkayEngine API" +
                                                   (best.empty() ? "" : "; did you mean 'Okay." + best + "'?"),
                                       1, a.col});
    }
    // a function or method definition whose name is close to a hook's: `function name(` or `name(...) {`
    std::vector<std::string> hooks;
    for (const OkayApiHook& h : OkayApiHooks()) hooks.push_back(OkayApiCased(h.hook, ApiCase::Camel));
    for (std::size_t i = 0; i + 1 < t.size(); ++i) {
        if (t[i + 1].text != "(" || t[i].text.empty() || !std::isalpha((unsigned char)t[i].text[0])) continue;
        bool def = i > 0 && t[i - 1].text == "function";
        if (!def && (i == 0 || t[i - 1].text != ".")) {
            int depth = 0;
            for (std::size_t k = i + 1; k < t.size(); ++k) {
                if (t[k].text == "(") ++depth;
                else if (t[k].text == ")" && --depth == 0) {
                    def = k + 1 < t.size() && t[k + 1].text == "{";
                    break;
                }
            }
        }
        if (!def) continue;
        const std::string& n = t[i].text;
        if (std::find(hooks.begin(), hooks.end(), n) != hooks.end() || n.size() < 5) continue;
        const std::string best = nearest(n, hooks);
        if (!best.empty())
            out.push_back(ScriptDiagnostic{t[i].line, n + " is never called by the engine. Did you mean " + best + "? (names are case-sensitive)", 1, t[i].col});
    }
    std::stable_sort(out.begin(), out.end(), [](const ScriptDiagnostic& a, const ScriptDiagnostic& b) { return a.line < b.line; });
    return out;
}

std::vector<JavaScriptVM::Setting> JavaScriptVM::Settings(const std::string& source) {
    std::vector<Setting> out;
    JavaScriptVM vm;
    vm.SetBudget(1'000'000);
    vm.SetMemoryLimit(32u << 20);
    vm.m_quiet = true;
    if (!vm.Load(source, nullptr)) return out;
    std::vector<std::pair<std::size_t, Setting>> found;
    auto num = [](double x) {   // the shortest text that reads back as the same float (settings are floats)
        char buf[32];
        for (int p = 1; p <= 9; ++p) {
            std::snprintf(buf, sizeof buf, "%.*g", p, x);
            if ((float)std::strtod(buf, nullptr) == (float)x) break;
        }
        return js::Runtime::NumberToStdString(std::strtod(buf, nullptr));
    };
    for (const std::string& n : vm.GlobalNames()) {
        Setting st;
        st.name = n;
        if (!glue::SettingText(vm.GetGlobal(n), st.type, st.defaultText, num)) continue;
        found.push_back({glue::FirstWordPos(source, n), st});
    }
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (auto& f : found) out.push_back(f.second);
    return out;
}

std::string JavaScriptVM::Format(const std::string& src) {
    // Every open bracket remembers the indent of the line it was opened on. A line inside it is
    // indented one step more; a line that starts with closers goes back to the indent of the line
    // that opened the last of them, so "foo(() => {" adds one step, not two. Brackets inside strings,
    // comments and template text do not count; lines that start inside a template literal or a
    // block comment are kept as written.
    std::string out;
    std::vector<int> opens;        // indent of the line each open bracket is on
    std::size_t i = 0;
    bool inBlockComment = false;
    std::vector<int> tplStack;     // template literals open: -1 in text, else the bracket count at ${
    while (i <= src.size()) {
        std::size_t e = src.find('\n', i);
        if (e == std::string::npos) e = src.size();
        std::string line = src.substr(i, e - i);
        bool verbatim = inBlockComment || (!tplStack.empty() && tplStack.back() == -1);
        // indent of this line: count the closers it starts with (outside strings and comments)
        int ind = opens.empty() ? 0 : opens.back() + 1;
        if (!verbatim) {
            std::size_t lead = 0;
            for (std::size_t k = 0; k < line.size(); ++k) {
                char c = line[k];
                if (c == ' ' || c == '\t' || c == '\r') continue;
                if (c == '}' || c == ']' || c == ')') { ++lead; continue; }
                break;
            }
            if (lead > 0) ind = lead <= opens.size() ? opens[opens.size() - lead] : 0;
        }
        for (std::size_t k = 0; k < line.size(); ++k) {
            char c = line[k];
            if (inBlockComment) {
                if (c == '*' && k + 1 < line.size() && line[k + 1] == '/') { inBlockComment = false; ++k; }
                continue;
            }
            if (!tplStack.empty() && tplStack.back() == -1) {   // inside template text
                if (c == '\\') { ++k; continue; }
                if (c == '`') { tplStack.pop_back(); continue; }
                if (c == '$' && k + 1 < line.size() && line[k + 1] == '{') {
                    tplStack.back() = (int)opens.size(); opens.push_back(ind); ++k;
                }
                continue;
            }
            if (c == '/' && k + 1 < line.size() && line[k + 1] == '/') break;
            if (c == '/' && k + 1 < line.size() && line[k + 1] == '*') { inBlockComment = true; ++k; continue; }
            if (c == '"' || c == '\'') {
                for (++k; k < line.size() && line[k] != c; ++k)
                    if (line[k] == '\\') ++k;
                continue;
            }
            if (c == '`') { tplStack.push_back(-1); continue; }
            if (c == '{' || c == '[' || c == '(') { opens.push_back(ind); continue; }
            if (c == '}' || c == ']' || c == ')') {
                if (!opens.empty()) opens.pop_back();
                if (!tplStack.empty() && c == '}' && tplStack.back() == (int)opens.size()) tplStack.back() = -1;
                continue;
            }
        }
        if (i) out += '\n';
        std::size_t a = line.find_first_not_of(" \t");
        if (verbatim) out += line;
        else if (a != std::string::npos) {
            std::size_t b = line.find_last_not_of(" \t\r");
            out += std::string((std::size_t)std::max(0, ind) * 4, ' ') + line.substr(a, b - a + 1);
        }
        if (e >= src.size()) break;
        i = e + 1;
    }
    return out;
}

} // namespace okay

