// Lua scripts on the engine: IScriptVM for language "lua" on okay::lua.
//
// The engine API is the OkayEngine script API (docs/scripting/okay_api.md): the global table `Okay` with one table per
// area (Okay.Transform, Okay.Physics, ...) whose functions are the entries of the shared table (ScriptApis(), generated
// from scripts/okay_api.json), spelled snake_case as Lua code is. Every call goes through the shared table, so the engine
// work is written once in C++ and Lua only converts its values. A script's hooks are on_start, on_update(dt), on_hit_begin
// (other) ... (OkayApiHooks). Names of the other engine's API are refused when a script is loaded, with the line, the
// column and what to use instead (FindRemovedApiUses).
//
// Objects are userdata holding an object id: a removed object is reported by the call that gets it, never freed memory.
// Vector3 is a userdata with x, y, z, the arithmetic operators and a few methods of its own (length, normalized, dot,
// cross, distance, lerp).
#include "okay/Lua/LuaScriptVM.hpp"
#include "okay/Lua/Lua.hpp"
#include "okay/Scripting/OkayApi.hpp"          // the OkayEngine script API: entries, hooks, removed names
#include "okay/Scripting/ScriptApiRegistry.hpp"
#include "okay/Scripting/ScriptDebug.hpp"      // the shared script debugger (breakpoints, steps, locals, watches)
#include "okay/Scripting/ScriptHotReload.hpp"  // the state carrier for hot reload
#include "LuaCode.hpp"                         // Proto (the chunk a frame runs)
#include "../Script/CheckerInternal.hpp"       // EditDistance for the lint's "did you mean"
#include "okay/Core/Log.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <set>
#include <unordered_map>

namespace okay {

using LV = lua::Value;
using lua::State;

namespace {
enum UdTag { kObjTag = 1, kVecTag = 2 };

// names the engine sets on a script that are not the script's own settings
const char* const kEngineSet[] = {"other", "contact_point", "contact_normal", "contact_x", "contact_y", "contact_z",
                                  "contact_nx", "contact_ny", "contact_nz", "impact_speed", "other_tag"};
bool IsEngineSet(const std::string& n) {
    for (const char* e : kEngineSet) if (n == e) return true;
    return false;
}
} // namespace

struct LuaScriptVM::Impl {
    State L;
    bool loaded = false;
    bool tableStyle = false;
    int scriptRef = 0;            ///< the script table (table style)
    int running = 0;              ///< nested calls into this VM (the budget is set by the outermost one)
    lua::Table* objMeta = nullptr;
    lua::Table* vecMeta = nullptr;
    GameObject* self = nullptr;   ///< the script's own object (the API's default target)
    std::set<std::string> builtinGlobals;
    std::set<std::string> warnedAt;   ///< "entry:line" of API problems already written to the Console
    LuaScriptVM* owner = nullptr;
    std::shared_ptr<int> alive = std::make_shared<int>(0);   ///< timers holding a Lua function check this first
    std::vector<const ScriptApiEntry*> entries;               ///< the API entries, by the index the bound natives keep
    Impl() { L.userData = this; }
};

namespace {

LuaScriptVM::Impl& Ctx(State& L) { return *static_cast<LuaScriptVM::Impl*>(L.userData); }

LV Str(State& L, const std::string& s) { return LV::Obj(L.NewString(s)); }

int CallerLine(State& L) {
    std::string w = L.Where(1);   // "chunk:line: "
    std::size_t c = w.rfind(':', w.size() >= 2 ? w.size() - 3 : 0);
    if (c == std::string::npos) return 0;
    return std::atoi(w.c_str() + c + 1);
}

LV MakeVec(State& L, const Vec3& v) {
    lua::UData* u = L.NewUData();
    u->tag = kVecTag;
    u->meta = Ctx(L).vecMeta;
    u->v[0] = v.x;
    u->v[1] = v.y;
    u->v[2] = v.z;
    return LV::Obj(u);
}

LV MakeObj(State& L, std::uint64_t id) {
    if (id == 0) return LV();
    lua::UData* u = L.NewUData();
    u->tag = kObjTag;
    u->meta = Ctx(L).objMeta;
    u->id = id;
    return LV::Obj(u);
}

bool IsVec(const LV& v) { return v.t == lua::Type::Userdata && v.UD()->tag == kVecTag; }
bool IsObj(const LV& v) { return v.t == lua::Type::Userdata && v.UD()->tag == kObjTag; }
Vec3 VecOf(const LV& v) { return Vec3{(float)v.UD()->v[0], (float)v.UD()->v[1], (float)v.UD()->v[2]}; }

const char* LuaTypeWord(State& L, const LV& v) {
    if (IsVec(v)) return "Vector3";
    if (IsObj(v)) return "object";
    return L.TypeName(v);
}

// ---- values between Lua and the engine (vs::VsValue, what the shared table takes and gives)
vs::VsValue ToVs(const LV& v, int depth = 0) {
    switch (v.t) {
        case lua::Type::Bool: return vs::VsValue{v.b};
        case lua::Type::Int: case lua::Type::Float: return vs::VsValue{(float)v.AsNum()};
        case lua::Type::String: return vs::VsValue{v.Str()->s};
        default:
            if (IsVec(v)) return vs::VsValue{VecOf(v)};
            if (IsObj(v)) return vs::VsValue::Object(v.UD()->id);
            if (v.IsTable() && depth < 8) {
                lua::Table* t = v.Tab();
                // {r = , g = , b = [, a = ]}: a colour
                auto num = [&](const char* k, double def) {
                    for (const auto& n : t->node)
                        if (n.k.IsString() && n.k.Str()->s == k && n.v.IsNumber()) return n.v.AsNum();
                    return def;
                };
                if (num("r", -1) >= 0 || num("g", -1) >= 0 || num("b", -1) >= 0)
                    return vs::VsValue::Color((float)num("r", 0), (float)num("g", 0), (float)num("b", 0), (float)num("a", 1));
                // {a, b, c}: a sequence is a list (an API list, a message payload, a custom node's outputs)
                vs::VsValue list = vs::VsValue::MakeArray();
                const std::int64_t n = t->Length();
                for (std::int64_t k = 1; k <= n && k <= 100000; ++k) list.AsArray()->push_back(ToVs(t->GetInt(k), depth + 1));
                return list;
            }
            return vs::VsValue{};
    }
}

LV FromVs(State& L, const vs::VsValue& v, const LV& like = LV(), int depth = 0) {
    if (v.IsBool()) return LV::Bool(v.AsBool());
    if (v.IsNumber()) {
        double d = v.AsFloat();
        // a whole number stays an integer where the script had one
        if ((like.t == lua::Type::Int || like.IsNil()) && d == std::floor(d) && std::fabs(d) < 9.0e15) return LV::Int((std::int64_t)d);
        return LV::Num(d);
    }
    if (v.IsString()) return Str(L, v.AsString());
    if (v.IsVec3()) return MakeVec(L, v.AsVec3());
    if (v.IsColor()) {
        const vs::VsColor c = v.AsColor();
        lua::Table* t = L.NewTable();
        L.Push(LV::Obj(t));
        t->Set(L, Str(L, "r"), LV::Num(c.r));
        t->Set(L, Str(L, "g"), LV::Num(c.g));
        t->Set(L, Str(L, "b"), LV::Num(c.b));
        t->Set(L, Str(L, "a"), LV::Num(c.a));
        L.Pop();
        return LV::Obj(t);
    }
    if (v.IsObject()) {
        GameObject* g = GameObject::FromInstanceId(v.AsObjectId());
        return g ? MakeObj(L, g->InstanceId()) : LV();
    }
    if (v.IsArray() && depth < 8) {
        lua::Table* t = L.NewTable();
        L.Push(LV::Obj(t));
        std::int64_t k = 1;
        if (auto a = v.AsArray())
            for (const auto& x : *a) t->SetInt(L, k++, FromVs(L, x, LV(), depth + 1));
        L.Pop();
        return LV::Obj(t);
    }
    return LV();
}

bool IsSetting(const LV& v) { return v.IsNumber() || v.IsString() || v.t == lua::Type::Bool || IsVec(v); }

// ---- objects: references, compared by id; what they are is asked through the Okay areas
GameObject* ObjOf(const LV& v) { return IsObj(v) ? GameObject::FromInstanceId(v.UD()->id) : nullptr; }

int ObjIndex(State& L, int n) {
    (void)n;
    LV key = L.Arg(1);
    L.Error("an object has no field '" + (key.IsString() ? key.Str()->s : std::string("?")) +
            "': pass it to an Okay function as the last argument (Okay.Objects.name(obj), Okay.Transform.position(obj))");
}
int ObjNewIndex(State& L, int n) {
    (void)n;
    L.Error("an object's fields can't be set: use an Okay function (Okay.Objects.set_name(\"Box\", obj))");
}
int ObjEq(State& L, int n) {
    (void)n;
    LV a = L.Arg(0), b = L.Arg(1);
    L.Push(LV::Bool(IsObj(a) && IsObj(b) && a.UD()->id == b.UD()->id));
    return 1;
}
int ObjToString(State& L, int n) {
    (void)n;
    GameObject* g = ObjOf(L.Arg(0));
    L.Push(Str(L, g ? "object '" + g->name + "'" : std::string("removed object")));
    return 1;
}

// ---- Vector3: our own small vector type with operators and a few methods (snake_case, as Lua code is written)
Vec3 CheckVec(State& L, int arg, const char* what) {
    LV v = L.Arg(arg);
    if (!IsVec(v)) L.Error(std::string("Vector3 expected for ") + what + ", got " + LuaTypeWord(L, v));
    return VecOf(v);
}
double Len(const Vec3& v) { return std::sqrt((double)v.x * v.x + (double)v.y * v.y + (double)v.z * v.z); }

int VecMethod(State& L, int n) {
    const std::string& name = L.Current()->frames.back().ncl->up[0].Str()->s;
    const Vec3 a = CheckVec(L, 0, (name + " (call it with a colon: v:" + name + "(...))").c_str());
    if (name == "length") { L.Push(LV::Num(Len(a))); return 1; }
    if (name == "length_squared") { L.Push(LV::Num(Len(a) * Len(a))); return 1; }
    if (name == "normalized") {
        const double l = Len(a);
        L.Push(MakeVec(L, l > 1e-9 ? Vec3{(float)(a.x / l), (float)(a.y / l), (float)(a.z / l)} : Vec3{0, 0, 0}));
        return 1;
    }
    if (name == "copy") { L.Push(MakeVec(L, a)); return 1; }
    const Vec3 b = CheckVec(L, 1, name.c_str());
    if (name == "dot") { L.Push(LV::Num((double)a.x * b.x + (double)a.y * b.y + (double)a.z * b.z)); return 1; }
    if (name == "cross") { L.Push(MakeVec(L, Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x})); return 1; }
    if (name == "distance") { L.Push(LV::Num(Len(Vec3{a.x - b.x, a.y - b.y, a.z - b.z}))); return 1; }
    if (name == "lerp") {
        const double t = n > 2 ? L.CheckNum(2, "lerp") : 0.0;
        L.Push(MakeVec(L, Vec3{(float)(a.x + (b.x - a.x) * t), (float)(a.y + (b.y - a.y) * t), (float)(a.z + (b.z - a.z) * t)}));
        return 1;
    }
    L.Error("Vector3 has no method '" + name + "'");
}
const char* const kVecMethods[] = {"length", "length_squared", "normalized", "copy", "dot", "cross", "distance", "lerp"};

int VecIndex(State& L, int n) {
    (void)n;
    LV o = L.Arg(0), key = L.Arg(1);
    if (!key.IsString()) L.Error("Vector3 fields are x, y and z");
    const std::string& k = key.Str()->s;
    if (k.size() == 1 && (k[0] == 'x' || k[0] == 'y' || k[0] == 'z')) { L.Push(LV::Num(o.UD()->v[k[0] - 'x'])); return 1; }
    for (const char* m : kVecMethods)
        if (k == m) { L.Push(LV::Obj(L.NewNative(VecMethod, m, {Str(L, k)}))); return 1; }
    L.Error("Vector3 has no member '" + k + "' (it has x, y, z, length, length_squared, normalized, copy, dot, cross, distance and lerp)");
}

int VecNewIndex(State& L, int n) {
    (void)n;
    LV o = L.Arg(0), key = L.Arg(1), val = L.Arg(2);
    if (key.IsString() && key.Str()->s.size() == 1 && key.Str()->s[0] >= 'x' && key.Str()->s[0] <= 'z') {
        if (!val.IsNumber()) L.Error("Vector3." + key.Str()->s + " must be a number");
        o.UD()->v[key.Str()->s[0] - 'x'] = val.AsNum();
        return 0;
    }
    L.Error("Vector3 has only x, y and z to set");
}

int VecAdd(State& L, int n) { (void)n; L.Push(MakeVec(L, CheckVec(L, 0, "+") + CheckVec(L, 1, "+"))); return 1; }
int VecSub(State& L, int n) { (void)n; L.Push(MakeVec(L, CheckVec(L, 0, "-") - CheckVec(L, 1, "-"))); return 1; }
int VecUnm(State& L, int n) { (void)n; L.Push(MakeVec(L, CheckVec(L, 0, "-") * -1.0f)); return 1; }
int VecMul(State& L, int n) {
    (void)n;
    LV a = L.Arg(0), b = L.Arg(1);
    if (IsVec(a) && b.IsNumber()) { L.Push(MakeVec(L, VecOf(a) * (float)b.AsNum())); return 1; }
    if (a.IsNumber() && IsVec(b)) { L.Push(MakeVec(L, VecOf(b) * (float)a.AsNum())); return 1; }
    if (IsVec(a) && IsVec(b)) { Vec3 x = VecOf(a), y = VecOf(b); L.Push(MakeVec(L, Vec3{x.x * y.x, x.y * y.y, x.z * y.z})); return 1; }
    L.Error("Vector3 can be multiplied by a number or another Vector3");
}
int VecDiv(State& L, int n) {
    (void)n;
    LV a = L.Arg(0), b = L.Arg(1);
    if (IsVec(a) && b.IsNumber()) { float d = (float)b.AsNum(); Vec3 v = VecOf(a); L.Push(MakeVec(L, Vec3{v.x / d, v.y / d, v.z / d})); return 1; }
    L.Error("Vector3 can be divided by a number");
}
int VecEq(State& L, int n) {
    (void)n;
    LV a = L.Arg(0), b = L.Arg(1);
    bool eq = IsVec(a) && IsVec(b) && a.UD()->v[0] == b.UD()->v[0] && a.UD()->v[1] == b.UD()->v[1] && a.UD()->v[2] == b.UD()->v[2];
    L.Push(LV::Bool(eq));
    return 1;
}
std::string VecText(const LV& v) {
    auto f = [](double d) { return State::NumberToString(LV::Num(d)); };
    return "(" + f(v.UD()->v[0]) + ", " + f(v.UD()->v[1]) + ", " + f(v.UD()->v[2]) + ")";
}
int VecToString(State& L, int n) { (void)n; L.Push(Str(L, VecText(L.Arg(0)))); return 1; }
int AnyConcat(State& L, int n) {
    (void)n;
    LV a = L.Arg(0), b = L.Arg(1);
    std::string s = (a.IsString() || a.IsNumber()) ? L.ToStringBasic(a) : L.ToStringMeta(a);
    s += (b.IsString() || b.IsNumber()) ? L.ToStringBasic(b) : L.ToStringMeta(b);
    L.Push(Str(L, s));
    return 1;
}
int VecNew(State& L, int n) {
    // Vector3.new(x, y, z) and Vector3(x, y, z) (the table itself is argument 0 there)
    int first = (n >= 1 && L.Arg(0).IsTable()) ? 1 : 0;
    double c[3] = {0, 0, 0};
    for (int i = 0; i < 3; ++i) {
        LV v = L.Arg(first + i);
        if (v.IsNil()) continue;
        if (!v.IsNumber()) L.Error("Vector3.new takes numbers (x, y, z)");
        c[i] = v.AsNum();
    }
    L.Push(MakeVec(L, Vec3{(float)c[0], (float)c[1], (float)c[2]}));
    return 1;
}

// ---- the OkayEngine API: Okay.<Area>.<name>(...) -> the shared table entry; up = {entry index}
std::string Spelled(const ScriptApiEntry& e) { return OkayApiName(e, ApiCase::Snake); }

// Call a Lua function value later (Okay.Timer.after(2, function() ... end)): the timer keeps a reference and checks that
// this script is still the one running (a hot swap or a removed object makes it a no-op).
void ScheduleFunction(LuaScriptVM::Impl& I, bool repeat, float seconds, const LV& fn, int* timerOut) {
    const int ref = I.L.Ref(fn);
    std::weak_ptr<int> alive = I.alive;
    LuaScriptVM::Impl* ip = &I;
    auto run = [alive, ip, ref, repeat]() {
        if (alive.expired()) return;
        ip->owner->CallFunctionRef(ref);
        if (!repeat && !alive.expired()) ip->L.Unref(ref);
    };
    *timerOut = repeat ? okayapi::Every(I.self, seconds, run) : okayapi::After(I.self, seconds, run);
    if (*timerOut == 0) I.L.Unref(ref);
}

int OkayCall(State& L, int n) {
    LuaScriptVM::Impl& I = Ctx(L);
    const ScriptApiEntry& e = *I.entries[(std::size_t)L.Current()->frames.back().ncl->up[0].i];
    // a Lua function value for the timers runs on the scene's scheduler like a handler name does
    if (e.area == "Timer" && (e.apiName == "after" || e.apiName == "every") && n >= 2 && L.Arg(1).IsFunction()) {
        int timer = 0;
        ScheduleFunction(I, e.apiName == "every", (float)L.CheckNum(0, Spelled(e).c_str()), L.Arg(1), &timer);
        L.Push(LV::Int(timer));
        return 1;
    }
    std::vector<vs::VsValue> raw;
    raw.reserve((std::size_t)n);
    for (int i = 0; i < n; ++i) {
        const LV a = L.Arg(i);
        if (a.IsFunction()) L.Error(Spelled(e) + ": argument " + std::to_string(i + 1) + " can't be a function here");
        raw.push_back(ToVs(a));
    }
    if ((std::size_t)n > e.params.size())
        L.Error(Spelled(e) + " takes at most " + std::to_string(e.params.size()) + " argument" + (e.params.size() == 1 ? "" : "s") +
                ", got " + std::to_string(n));
    std::string err;
    vs::VsValue r;
    try {
        r = CallScriptApiChecked(e, I.self, raw, err);
    } catch (const std::exception& ex) {
        err = ex.what();
    }
    if (!err.empty()) {
        // the API's rule for Lua: one warning per place in the script, and the call gives an empty answer
        const int line = CallerLine(L);
        if (I.warnedAt.insert(e.apiName + ":" + e.area + ":" + std::to_string(line)).second) {
            const GameObject* g = I.self;
            Log::Warning("Script on '", g ? g->name : std::string("?"), "', line ", line, ": ", Spelled(e), ": ", err);
        }
    }
    if (e.ret == ScriptApiType::Void) return 0;
    L.Push(FromVs(L, r, e.ret == ScriptApiType::Int ? LV::Int(0) : LV()));
    return 1;
}

// An unknown name in an area (a typo, a function that does not exist) is an error with the nearest real name.
int AreaIndex(State& L, int n) {
    (void)n;
    const lua::NClosure* self = L.Current()->frames.back().ncl;
    const std::string area = self->up[0].Str()->s;
    LV key = L.Arg(1);
    // the functions live in a hidden table, so the area table itself stays empty and every write reaches __newindex
    const LV found = self->up[1].Tab()->Get(key);
    if (!found.IsNil()) { L.Push(found); return 1; }
    const std::string k = key.IsString() ? key.Str()->s : std::string("?");
    std::string best;
    int bestD = 3;
    for (const ScriptApiEntry* e : Ctx(L).entries) {
        const bool here = area == "Okay" ? (e->area == "Okay" || e->area == k) : e->area == area;
        if (!here) continue;
        const std::string cand = area == "Okay" && e->area != "Okay" ? e->area : OkayApiCased(e->apiName, ApiCase::Snake);
        const int d = script::checker_detail::EditDistance(k, cand);
        if (d < bestD) { bestD = d; best = cand; }
    }
    const std::string where = area == "Okay" ? "Okay" : "Okay." + area;
    L.Error("'" + where + "." + k + "' is not part of the OkayEngine API" + (best.empty() ? std::string() : "; did you mean '" + where + "." + best + "'?"));
}
int AreaNewIndex(State& L, int n) {
    (void)n;
    L.Error("the Okay API tables can't be changed");
}

void SetField(State& L, lua::Table* t, const char* k, const LV& v) { t->Set(L, Str(L, k), v); }

void InstallBindings(LuaScriptVM::Impl& I) {
    State& L = I.L;
    L.printSink = [](const std::string& s) { Log::Info(s); };
    I.objMeta = L.NewTable();
    L.Ref(LV::Obj(I.objMeta));
    SetField(L, I.objMeta, "__index", LV::Obj(L.NewNative(ObjIndex, "__index")));
    SetField(L, I.objMeta, "__newindex", LV::Obj(L.NewNative(ObjNewIndex, "__newindex")));
    SetField(L, I.objMeta, "__eq", LV::Obj(L.NewNative(ObjEq, "__eq")));
    SetField(L, I.objMeta, "__tostring", LV::Obj(L.NewNative(ObjToString, "__tostring")));
    SetField(L, I.objMeta, "__concat", LV::Obj(L.NewNative(AnyConcat, "__concat")));
    SetField(L, I.objMeta, "__metatable", Str(L, "object"));
    I.vecMeta = L.NewTable();
    L.Ref(LV::Obj(I.vecMeta));
    SetField(L, I.vecMeta, "__index", LV::Obj(L.NewNative(VecIndex, "__index")));
    SetField(L, I.vecMeta, "__newindex", LV::Obj(L.NewNative(VecNewIndex, "__newindex")));
    SetField(L, I.vecMeta, "__add", LV::Obj(L.NewNative(VecAdd, "__add")));
    SetField(L, I.vecMeta, "__sub", LV::Obj(L.NewNative(VecSub, "__sub")));
    SetField(L, I.vecMeta, "__mul", LV::Obj(L.NewNative(VecMul, "__mul")));
    SetField(L, I.vecMeta, "__div", LV::Obj(L.NewNative(VecDiv, "__div")));
    SetField(L, I.vecMeta, "__unm", LV::Obj(L.NewNative(VecUnm, "__unm")));
    SetField(L, I.vecMeta, "__eq", LV::Obj(L.NewNative(VecEq, "__eq")));
    SetField(L, I.vecMeta, "__tostring", LV::Obj(L.NewNative(VecToString, "__tostring")));
    SetField(L, I.vecMeta, "__concat", LV::Obj(L.NewNative(AnyConcat, "__concat")));
    SetField(L, I.vecMeta, "__metatable", Str(L, "Vector3"));
    // Vector3(x, y, z) / Vector3.new(x, y, z)
    lua::Table* vec = L.NewTable();
    L.SetGlobal("Vector3", LV::Obj(vec));
    SetField(L, vec, "new", LV::Obj(L.NewNative(VecNew, "new")));
    lua::Table* vmt = L.NewTable();
    vec->meta = vmt;
    SetField(L, vmt, "__call", LV::Obj(L.NewNative(VecNew, "Vector3")));
    // Okay and its areas: every API entry of the shared table
    I.entries = OkayApiEntries();
    // each area is an empty table whose __index reads a hidden table of its functions (read-only: writes go to
    // __newindex, which refuses them)
    lua::Table* okay = L.NewTable();
    L.SetGlobal("Okay", LV::Obj(okay));
    lua::Table* okayFns = L.NewTable();
    L.Ref(LV::Obj(okayFns));
    std::unordered_map<std::string, std::pair<lua::Table*, lua::Table*>> areas;   // area -> (table, its functions)
    auto areaTable = [&](const std::string& area) -> lua::Table* {
        if (area == "Okay") return okayFns;
        auto it = areas.find(area);
        if (it != areas.end()) return it->second.second;
        lua::Table* t = L.NewTable();
        lua::Table* fns = L.NewTable();
        L.Ref(LV::Obj(t));
        L.Ref(LV::Obj(fns));
        SetField(L, okayFns, area.c_str(), LV::Obj(t));
        areas[area] = {t, fns};
        return fns;
    };
    for (std::size_t i = 0; i < I.entries.size(); ++i) {
        const ScriptApiEntry& e = *I.entries[i];
        const std::string fn = OkayApiCased(e.apiName, ApiCase::Snake);
        areaTable(e.area)->Set(L, Str(L, fn), LV::Obj(L.NewNative(OkayCall, fn.c_str(), {LV::Int((std::int64_t)i)})));
    }
    // read-only, and a misspelled name says what it should be
    auto guard = [&](lua::Table* t, lua::Table* fns, const std::string& area) {
        lua::Table* mt = L.NewTable();
        t->meta = mt;
        SetField(L, mt, "__index", LV::Obj(L.NewNative(AreaIndex, "__index", {Str(L, area), LV::Obj(fns)})));
        SetField(L, mt, "__newindex", LV::Obj(L.NewNative(AreaNewIndex, "__newindex")));
        SetField(L, mt, "__metatable", Str(L, "Okay"));
    };
    guard(okay, okayFns, "Okay");
    for (auto& [name, tf] : areas) guard(tf.first, tf.second, name);
    // what is there before the script runs is not the script's own
    LV k, v;
    while (L.Globals()->Next(L, k, v))
        if (k.IsString()) I.builtinGlobals.insert(k.Str()->s);
}

} // namespace

// ---- hooks and removed names
namespace {
// The hook a script defines for an engine event, snake_case ("Update" -> "on_update", "on_trigger_enter" ->
// "on_overlap_begin"); a name that is no engine event (a message: Okay.Events.send("hurt", ...)) is used as it is.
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
        if (event == h.event || snake == h.event) return OkayApiCased(h.hook, ApiCase::Snake);
    return event;
}
} // namespace

bool LuaScriptVM::RemovedNamesOk(const std::string& source, std::string* error) {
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

// ---- the script debugger (okay/Scripting/ScriptDebug.hpp): Lua's side
namespace {

scriptdbg::Variable DescribeLua(State& L, const std::string& name, const LV& v) {
    scriptdbg::Variable out;
    out.name = name;
    switch (v.t) {
        case lua::Type::Nil: out.value = "nil"; out.type = "nil"; break;
        case lua::Type::Bool: out.value = v.b ? "true" : "false"; out.type = "bool"; break;
        case lua::Type::Int: case lua::Type::Float: out.value = L.ToStringBasic(v); out.type = "number"; break;
        case lua::Type::String: out.value = "\"" + v.Str()->s + "\""; out.type = "text"; break;
        case lua::Type::Table: {
            std::size_t n = 0;
            LV k, x;
            while (v.Tab()->Next(L, k, x) && n < 100000) ++n;
            out.value = "table (" + std::to_string(n) + (n == 1 ? " field)" : " fields)");
            out.type = "table";
            break;
        }
        case lua::Type::LFunc: case lua::Type::NFunc: out.value = "function"; out.type = "function"; break;
        case lua::Type::Thread: out.value = "coroutine"; out.type = "coroutine"; break;
        default: {
            const scriptdbg::ValueText t = scriptdbg::DescribeValue(ToVs(v));
            out.value = t.value;
            out.type = t.type;
        }
    }
    return out;
}

class LuaDebugTarget : public scriptdbg::IDebugTarget {
public:
    explicit LuaDebugTarget(LuaScriptVM::Impl& i) : I(i) {}
    const char* Language() const override { return "lua"; }
    std::vector<scriptdbg::StackFrame> CallStack() override {
        std::vector<scriptdbg::StackFrame> out;
        for (const State::StackEntry& e : I.L.CallStack())
            out.push_back({e.function == "main chunk" ? "(top level)" : e.function,
                           e.chunk == "script" ? scriptdbg::ScriptDebugger::CurrentFile() : e.chunk, e.line});
        return out;
    }
    std::vector<scriptdbg::Variable> Locals(int frame) override {
        std::vector<scriptdbg::Variable> out;
        for (const auto& kv : I.L.Locals(frame)) out.push_back(DescribeLua(I.L, kv.first, kv.second));
        std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
        return out;
    }
    std::vector<scriptdbg::Variable> Globals() override {
        std::vector<scriptdbg::Variable> out;
        State& L = I.L;
        auto add = [&](lua::Table* t, bool skipBuiltins) {
            LV k, v;
            while (t->Next(L, k, v)) {
                if (!k.IsString() || v.IsFunction()) continue;
                const std::string& n = k.Str()->s;
                if (skipBuiltins && I.builtinGlobals.count(n)) continue;
                bool dup = false;
                for (const auto& o : out) if (o.name == n) dup = true;
                if (!dup) out.push_back(DescribeLua(L, n, v));
            }
        };
        if (I.tableStyle) add(L.GetRef(I.scriptRef).Tab(), false);
        add(L.Globals(), true);
        std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
        return out;
    }
    // `return <expression>` compiled with an environment holding the frame's locals, whose lookups fall back to the globals.
    bool Evaluate(const std::string& expression, int frame, scriptdbg::Variable& out, std::string& error) override {
        State& L = I.L;
        const int top = L.Top();
        lua::Table* env = L.NewTable();
        L.Push(LV::Obj(env));
        for (const auto& kv : L.Locals(frame)) env->Set(L, Str(L, kv.first), kv.second);
        lua::Table* mt = L.NewTable();
        env->meta = mt;
        mt->Set(L, Str(L, "__index"), LV::Obj(L.Globals()));
        lua::SyntaxError se;
        if (!L.Load("return " + expression, "watch", &se, env)) {
            error = se.bare;
            L.SetTop(top);
            return false;
        }
        std::string err;
        const bool ok = L.PCallHost(0, 1, &err);
        if (!ok) {
            error = err;
            L.SetTop(top);
            return false;
        }
        out = DescribeLua(L, expression, L.At(-1));
        L.SetTop(top);
        return true;
    }
    LuaScriptVM::Impl& I;
};

// The hooks are set only for a call that starts while the debugger may stop, so a game without breakpoints pays nothing.
void LuaLineHook(State& L, int line) {
    auto& dbg = scriptdbg::ScriptDebugger::Get();
    if (!dbg.Active()) return;
    const lua::Frame& f = L.Current()->frames.back();
    if (!f.cl || f.cl->p->chunk != "script") return;   // code a script made with load() has lines of its own text
    LuaDebugTarget target(Ctx(L));
    dbg.AtLine(target, "", line, L.LuaDepth());
}

void LuaErrorHook(State& L, const LV& err) {
    auto& dbg = scriptdbg::ScriptDebugger::Get();
    if (!dbg.ErrorsActive()) return;
    std::vector<State::StackEntry> st = L.CallStack();
    const int line = st.empty() ? 0 : st[0].line;
    std::string msg = err.IsString() ? err.Str()->s : std::string("(error object is a ") + L.TypeName(err) + " value)";
    LuaDebugTarget target(Ctx(L));
    dbg.AtError(target, "", line, msg);
}

// Deep copy of a value from one script's interpreter to another's (hot reload): plain values, tables (cycles kept, depth
// limited), vectors and engine objects. Functions and coroutines do not cross (nil): the new version brings its own code.
LV CopyAcross(State& from, State& to, const LV& v, std::unordered_map<lua::Table*, lua::Table*>& seen, int depth) {
    switch (v.t) {
        case lua::Type::Nil: case lua::Type::Bool: case lua::Type::Int: case lua::Type::Float: return v;
        case lua::Type::String: return Str(to, v.Str()->s);
        case lua::Type::Table: {
            if (auto it = seen.find(v.Tab()); it != seen.end()) return LV::Obj(it->second);
            if (depth > 64) return LV();
            lua::Table* t = to.NewTable();
            to.Push(LV::Obj(t));
            seen[v.Tab()] = t;
            LV k, x;
            while (v.Tab()->Next(from, k, x)) {
                LV nk = CopyAcross(from, to, k, seen, depth + 1);
                if (nk.IsNil()) continue;
                to.Push(nk);
                LV nx = CopyAcross(from, to, x, seen, depth + 1);
                if (!nx.IsNil()) t->Set(to, nk, nx);
                to.Pop();
            }
            to.Pop();
            return LV::Obj(t);
        }
        case lua::Type::Userdata:
            if (v.UD()->tag == kVecTag || v.UD()->tag == kObjTag) {
                lua::UData* u = to.NewUData();
                *u = *v.UD();
                u->meta = v.UD()->tag == kVecTag ? Ctx(to).vecMeta : Ctx(to).objMeta;
                return LV::Obj(u);
            }
            return LV();
        default: return LV();
    }
}

} // namespace

void LuaScriptVM::CarryState(LuaScriptVM& fromVm, LuaScriptVM& toVm, HotReloadResult& result) {
    if (!fromVm.m_impl->loaded || !toVm.m_impl->loaded) return;
    Impl& A = *fromVm.m_impl;
    Impl& B = *toVm.m_impl;
    std::unordered_map<lua::Table*, lua::Table*> seen;
    std::set<std::string> oldNames;
    auto carry = [&](lua::Table* src, lua::Table* dst, bool skipBuiltins) {
        LV k, v;
        std::vector<std::pair<std::string, LV>> items;
        while (src->Next(A.L, k, v)) {
            if (!k.IsString() || v.IsFunction() || v.t == lua::Type::Thread) continue;
            const std::string& n = k.Str()->s;
            if (IsEngineSet(n) || (skipBuiltins && A.builtinGlobals.count(n))) continue;
            items.emplace_back(n, v);
        }
        for (const auto& [n, val] : items) {
            if (!oldNames.insert(n).second) continue;
            LV key = Str(B.L, n);
            B.L.Push(key);
            LV cur = dst->Get(key);
            // the same kind of value (a vector stays a vector, a table a table)
            const bool sameKind = !cur.IsNil() && (cur.t == val.t || (cur.IsNumber() && val.IsNumber())) &&
                                  (cur.t != lua::Type::Userdata || cur.UD()->tag == val.UD()->tag);
            if (sameKind) {
                LV nv = CopyAcross(A.L, B.L, val, seen, 0);
                dst->Set(B.L, key, nv);
                result.kept.push_back(n);
            } else result.dropped.push_back(n);
            B.L.Pop();
        }
    };
    if (A.tableStyle && B.tableStyle) carry(A.L.GetRef(A.scriptRef).Tab(), B.L.GetRef(B.scriptRef).Tab(), false);
    carry(A.L.Globals(), B.L.Globals(), true);
    // what only the new version has
    auto added = [&](lua::Table* t, bool skipBuiltins) {
        LV k, v;
        while (t->Next(B.L, k, v)) {
            if (!k.IsString() || v.IsFunction() || v.t == lua::Type::Thread) continue;
            const std::string& n = k.Str()->s;
            if (IsEngineSet(n) || (skipBuiltins && B.builtinGlobals.count(n)) || oldNames.count(n)) continue;
            result.added.push_back(n);
        }
    };
    if (B.tableStyle) added(B.L.GetRef(B.scriptRef).Tab(), false);
    added(B.L.Globals(), true);
    std::sort(result.kept.begin(), result.kept.end());
    std::sort(result.dropped.begin(), result.dropped.end());
    std::sort(result.added.begin(), result.added.end());
    result.added.erase(std::unique(result.added.begin(), result.added.end()), result.added.end());
}

namespace {
const bool kLuaCarrier = (hotreload::RegisterStateCarrier(
                              "lua",
                              [](IScriptVM& from, IScriptVM& to, HotReloadResult& r) {
                                  auto* a = dynamic_cast<LuaScriptVM*>(&from);
                                  auto* b = dynamic_cast<LuaScriptVM*>(&to);
                                  if (a && b) LuaScriptVM::CarryState(*a, *b, r);
                                  else hotreload::CarryGlobals(from, to, r);
                              }),
                          true);
} // namespace

LuaScriptVM::LuaScriptVM() : m_impl(std::make_unique<Impl>()) {
    m_impl->owner = this;
    m_impl->L.OpenLibs();
    InstallBindings(*m_impl);
}

LuaScriptVM::~LuaScriptVM() = default;

namespace {
const char* const kLibMembers[][2] = {
    {"string", "byte char find format gmatch gsub len lower match pack packsize rep reverse sub unpack upper"},
    {"table", "concat insert move pack remove sort unpack"},
    {"math", "abs acos asin atan ceil cos deg exp floor fmod huge log max maxinteger min mininteger modf pi rad random randomseed sin sqrt tan tointeger type ult"},
    {"coroutine", "close create isyieldable resume running status wrap yield"},
    {"os", "clock date difftime time"},
    {"utf8", "char charpattern codepoint codes len offset"},
    {"debug", "traceback"},
};

std::vector<std::string> Words(const char* s) {
    std::vector<std::string> out;
    std::string w;
    for (const char* p = s;; ++p) {
        if (*p == ' ' || *p == 0) { if (!w.empty()) out.push_back(w); w.clear(); if (!*p) break; }
        else w += *p;
    }
    return out;
}

const char* KindWord(ScriptApiType t) {
    switch (t) {
        case ScriptApiType::Bool: return "boolean";
        case ScriptApiType::Int: return "whole number";
        case ScriptApiType::Float: return "number";
        case ScriptApiType::String: return "string";
        case ScriptApiType::Vector3: return "Vector3";
        case ScriptApiType::Object: return "object";
        case ScriptApiType::List: return "table (list)";
        case ScriptApiType::Any: return "any value";
        default: return "nothing";
    }
}

// "Okay.Transform.move_by(offset: Vector3, target: object = self)"
std::string LuaSignature(const ScriptApiEntry& e) {
    std::string s = OkayApiName(e, ApiCase::Snake) + "(";
    for (std::size_t i = 0; i < e.params.size(); ++i) {
        s += (i ? ", " : "") + e.params[i].name + ": " + KindWord(e.params[i].type);
        if (e.params[i].optional) s += " (optional)";
    }
    s += ")";
    if (e.ret != ScriptApiType::Void) s += " -> " + std::string(KindWord(e.ret));
    return s;
}

std::set<std::string> AreaNames() {
    std::set<std::string> out;
    for (const ScriptApiEntry* e : OkayApiEntries()) if (e->area != "Okay") out.insert(e->area);
    return out;
}

// Single-letter edits between two names (any case): the typed checker's helper, so "did you mean" works alike.
using script::checker_detail::EditDistance;

struct LintTok { std::string text; int line, col; };

// Identifiers and punctuation of a Lua source, skipping strings and comments.
std::vector<LintTok> LintTokens(const std::string& s) {
    std::vector<LintTok> out;
    int line = 1, col = 1;
    std::size_t i = 0;
    auto adv = [&](std::size_t n) {
        for (std::size_t k = 0; k < n && i < s.size(); ++k, ++i) {
            if (s[i] == '\n') { ++line; col = 1; } else ++col;
        }
    };
    auto longLevel = [&](std::size_t at) -> int {   // at '[': level of a long bracket, or -1
        std::size_t k = at + 1;
        int lvl = 0;
        while (k < s.size() && s[k] == '=') { ++lvl; ++k; }
        return (k < s.size() && s[k] == '[') ? lvl : -1;
    };
    auto skipLong = [&](int lvl) {
        adv((std::size_t)lvl + 2);
        std::string close = "]" + std::string((std::size_t)lvl, '=') + "]";
        std::size_t e = s.find(close, i);
        adv(e == std::string::npos ? s.size() - i : e - i + close.size());
    };
    while (i < s.size()) {
        char c = s[i];
        if (c == '-' && i + 1 < s.size() && s[i + 1] == '-') {
            adv(2);
            if (i < s.size() && s[i] == '[' && longLevel(i) >= 0) { skipLong(longLevel(i)); continue; }
            while (i < s.size() && s[i] != '\n') adv(1);
            continue;
        }
        if (c == '[' && longLevel(i) >= 0) { skipLong(longLevel(i)); continue; }
        if (c == '"' || c == '\'') {
            adv(1);
            while (i < s.size() && s[i] != c && s[i] != '\n') adv(s[i] == '\\' ? 2 : 1);
            adv(1);
            continue;
        }
        if (std::isalpha((unsigned char)c) || c == '_') {
            LintTok t{"", line, col};
            while (i < s.size() && (std::isalnum((unsigned char)s[i]) || s[i] == '_')) { t.text += s[i]; adv(1); }
            out.push_back(t);
            continue;
        }
        if (c == '.' || c == ':' || c == '(') { out.push_back(LintTok{std::string(1, c), line, col}); adv(1); continue; }
        adv(1);
    }
    return out;
}
} // namespace

std::vector<std::string> LuaScriptVM::CompletionNames() {
    std::set<std::string> names;
    for (const char* k : lua::kKeywords) names.insert(k);
    for (const char* n : {"print", "pairs", "ipairs", "next", "select", "type", "tostring", "tonumber", "pcall", "xpcall",
                          "error", "assert", "setmetatable", "getmetatable", "rawget", "rawset", "rawequal", "rawlen",
                          "load", "warn", "string", "table", "math", "coroutine", "os", "utf8", "debug", "self",
                          "Vector3", "Vector3.new", "Okay"})
        names.insert(n);
    for (const auto& lib : kLibMembers)
        for (const std::string& w : Words(lib[1])) names.insert(std::string(lib[0]) + "." + w);
    for (const std::string& a : AreaNames()) names.insert("Okay." + a);
    for (const ScriptApiEntry* e : OkayApiEntries()) names.insert(OkayApiName(*e, ApiCase::Snake));
    for (const OkayApiHook& h : OkayApiHooks()) names.insert(h.hook);
    return {names.begin(), names.end()};
}

std::vector<std::string> LuaScriptVM::BuiltinNames() const { return CompletionNames(); }

std::string LuaScriptVM::CompletionDoc(const std::string& name) {
    for (const char* k : lua::kKeywords) if (name == k) return "Lua keyword";
    for (const auto& lib : kLibMembers) if (name == lib[0]) return std::string("Lua library ") + lib[0] + ": " + lib[1];
    for (const OkayApiHook& h : OkayApiHooks())
        if (name == h.hook)
            return std::string("hook ") + h.hook + "(" + h.args + "): runs " + h.doc + " (function Script:" + h.hook + "(" + h.args + "))";
    if (name == "Okay") return "the OkayEngine API: Okay.log, Okay.warn, Okay.error and the areas Okay.Time, Okay.Objects, Okay.Transform, ...";
    if (name == "Vector3" || name == "Vector3.new")
        return "Vector3(x, y, z) or Vector3.new(x, y, z): a vector with x, y, z, + - * /, and v:length(), v:normalized(), v:dot(w), v:cross(w), v:distance(w), v:lerp(w, t)";
    if (name == "self") return "the script table: your settings and functions";
    for (const ScriptApiEntry* e : OkayApiEntries()) {
        const std::string full = OkayApiName(*e, ApiCase::Snake);
        const std::string bare = OkayApiCased(e->apiName, ApiCase::Snake);
        if (name == full || name == bare || name == (e->area == "Okay" ? full : "Okay." + e->area + "." + bare))
            return LuaSignature(*e) + ". " + e->doc;
    }
    for (const std::string& a : AreaNames())
        if (name == a || name == "Okay." + a) {
            std::string fns;
            for (const ScriptApiEntry* e : OkayApiEntries())
                if (e->area == a) fns += (fns.empty() ? "" : ", ") + OkayApiCased(e->apiName, ApiCase::Snake);
            return "Okay." + a + ": " + fns;
        }
    return "";
}

std::vector<std::string> LuaScriptVM::CompletionMembers(const std::string& receiver) {
    std::set<std::string> out;
    for (const auto& lib : kLibMembers)
        if (receiver == lib[0])
            for (const std::string& w : Words(lib[1])) out.insert(w);
    if (receiver == "Okay") {
        for (const std::string& a : AreaNames()) out.insert(a);
        for (const ScriptApiEntry* e : OkayApiEntries())
            if (e->area == "Okay") out.insert(OkayApiCased(e->apiName, ApiCase::Snake));
    } else if (receiver.rfind("Okay.", 0) == 0) {
        const std::string area = receiver.substr(5);
        for (const ScriptApiEntry* e : OkayApiEntries())
            if (e->area == area) out.insert(OkayApiCased(e->apiName, ApiCase::Snake));
    } else if (receiver == "Vector3") {
        out.insert("new");
    }
    return {out.begin(), out.end()};
}

std::vector<LuaScriptVM::Setting> LuaScriptVM::Settings(const std::string& source) {
    std::vector<Setting> out;
    LuaScriptVM vm;
    vm.SetBudget(1'000'000);
    vm.m_quiet = true;
    if (!vm.Load(source, nullptr)) return out;
    std::vector<std::pair<std::size_t, Setting>> found;
    for (const std::string& n : vm.GlobalNames()) {
        vs::VsValue v = vm.GetGlobal(n);
        Setting st;
        st.name = n;
        if (v.IsBool()) { st.type = "boolean"; st.defaultText = v.AsBool() ? "true" : "false"; }
        else if (v.IsNumber()) {
            st.type = "number";
            st.defaultText = State::NumberToString(LV::Num((double)v.AsFloat()));
            if (st.defaultText.size() > 2 && st.defaultText.compare(st.defaultText.size() - 2, 2, ".0") == 0)
                st.defaultText.resize(st.defaultText.size() - 2);
        } else if (v.IsString()) { st.type = "string"; st.defaultText = "\"" + v.AsString() + "\""; }
        else if (v.IsVec3()) {
            Vec3 p = v.AsVec3();
            auto f = [](float x) { std::string t = State::NumberToString(LV::Num((double)x)); if (t.size() > 2 && t.compare(t.size() - 2, 2, ".0") == 0) t.resize(t.size() - 2); return t; };
            st.type = "Vector3";
            st.defaultText = "Vector3(" + f(p.x) + ", " + f(p.y) + ", " + f(p.z) + ")";
        } else continue;
        // where the name is first written in the source, for the Inspector's order
        std::size_t pos = std::string::npos;
        for (std::size_t at = source.find(n); at != std::string::npos; at = source.find(n, at + 1)) {
            bool startOk = at == 0 || !(std::isalnum((unsigned char)source[at - 1]) || source[at - 1] == '_');
            std::size_t e = at + n.size();
            bool endOk = e >= source.size() || !(std::isalnum((unsigned char)source[e]) || source[e] == '_');
            if (startOk && endOk) { pos = at; break; }
        }
        found.push_back({pos, st});
    }
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (auto& f : found) out.push_back(f.second);
    return out;
}

std::string LuaScriptVM::Format(const std::string& src) {
    // Tokens that open and close blocks, per line, outside strings and comments.
    // Indentation is a stack of levels: a line that opens blocks pushes one level
    // (however many openers it has, so "foo(function()" indents once), and a level
    // goes when all of its openers are closed. Leading closers ("end", "}", "else")
    // pull their own line out.
    struct Line { std::vector<std::string> toks; bool verbatim = false; std::size_t begin = 0, end = 0; };
    std::vector<Line> lines(1);
    std::size_t i = 0;
    auto newline = [&]() { lines.back().end = i; lines.emplace_back(); lines.back().begin = i + 1; };
    auto longLevel = [&](std::size_t at) -> int {
        std::size_t k = at + 1;
        int lvl = 0;
        while (k < src.size() && src[k] == '=') { ++lvl; ++k; }
        return (k < src.size() && src[k] == '[') ? lvl : -1;
    };
    auto skipLong = [&](int lvl) {
        std::string close = "]" + std::string((std::size_t)lvl, '=') + "]";
        std::size_t e = src.find(close, i);
        std::size_t stop = e == std::string::npos ? src.size() : e + close.size();
        for (; i < stop; ++i)
            if (src[i] == '\n') { newline(); lines.back().verbatim = true; }
    };
    while (i < src.size()) {
        char c = src[i];
        if (c == '\n') { newline(); ++i; continue; }
        if (c == '-' && i + 1 < src.size() && src[i + 1] == '-') {
            i += 2;
            if (i < src.size() && src[i] == '[' && longLevel(i) >= 0) { skipLong(longLevel(i)); continue; }
            while (i < src.size() && src[i] != '\n') ++i;
            continue;
        }
        if (c == '[' && longLevel(i) >= 0) { lines.back().toks.push_back("x"); skipLong(longLevel(i)); continue; }
        if (c == '"' || c == '\'') {
            lines.back().toks.push_back("x");
            ++i;
            while (i < src.size() && src[i] != c && src[i] != '\n') i += (src[i] == '\\' && i + 1 < src.size()) ? 2 : 1;
            if (i < src.size() && src[i] == c) ++i;
            continue;
        }
        if (std::isalpha((unsigned char)c) || c == '_') {
            std::size_t s0 = i;
            while (i < src.size() && (std::isalnum((unsigned char)src[i]) || src[i] == '_')) ++i;
            lines.back().toks.push_back(src.substr(s0, i - s0));
            continue;
        }
        if (c == '{' || c == '}' || c == '(' || c == ')') { lines.back().toks.push_back(std::string(1, c)); ++i; continue; }
        if (c != ' ' && c != '\t' && c != '\r') lines.back().toks.push_back("x");
        ++i;
    }
    lines.back().end = src.size();
    auto isOpen = [](const std::string& w) { return w == "function" || w == "do" || w == "then" || w == "repeat" || w == "{" || w == "("; };
    auto isClose = [](const std::string& w) { return w == "end" || w == "until" || w == "}" || w == ")"; };
    std::vector<int> levels;   // open tokens per level
    std::string out;
    for (std::size_t n = 0; n < lines.size(); ++n) {
        const Line& L = lines[n];
        std::string text = src.substr(L.begin, L.end > L.begin ? L.end - L.begin : 0);
        bool pushed = false;
        auto close = [&]() {
            if (levels.empty()) return;
            if (--levels.back() <= 0) { levels.pop_back(); if (pushed) pushed = false; }
        };
        auto open = [&]() {
            if (pushed && !levels.empty()) ++levels.back();
            else { levels.push_back(1); pushed = true; }
        };
        std::size_t indent = std::string::npos;
        for (const std::string& w : L.toks) {
            bool leadingCloser = indent == std::string::npos && (isClose(w) || w == "else" || w == "elseif");
            if (w == "else" || w == "elseif") {
                close();
                if (leadingCloser) indent = levels.size();
                if (w == "else") open();   // elseif's own 'then' opens again
                continue;
            }
            if (isClose(w)) { close(); continue; }
            if (indent == std::string::npos) indent = levels.size();
            if (isOpen(w)) open();
        }
        if (indent == std::string::npos) indent = levels.size();
        if (n) out += '\n';
        if (L.verbatim) { out += text; continue; }
        std::size_t a = text.find_first_not_of(" \t");
        std::size_t b = text.find_last_not_of(" \t\r");
        if (a == std::string::npos) continue;   // blank lines stay blank
        out += std::string(indent * 4, ' ') + text.substr(a, b - a + 1);
    }
    return out;
}

std::vector<ScriptDiagnostic> LuaScriptVM::Lint(const std::string& source) {
    std::vector<ScriptDiagnostic> out;
    const std::set<std::string> areas = AreaNames();
    std::vector<LintTok> t = LintTokens(source);
    auto nearest = [](const std::string& w, const std::vector<std::string>& names) {
        std::string best;
        int bestD = 3;
        for (const std::string& n : names) {
            const int d = EditDistance(w, n);
            if (d < bestD) { bestD = d; best = n; }
        }
        return best;
    };
    // Okay.<area>.<name> and Okay.<name>: a name the API does not have
    for (std::size_t i = 0; i + 2 < t.size(); ++i) {
        if (t[i].text != "Okay" || t[i + 1].text != "." || (i > 0 && (t[i - 1].text == "." || t[i - 1].text == ":"))) continue;
        const LintTok& a = t[i + 2];
        if (areas.count(a.text)) {
            if (i + 4 >= t.size() || t[i + 3].text != ".") continue;
            const LintTok& f = t[i + 4];
            std::vector<std::string> fns;
            for (const ScriptApiEntry* e : OkayApiEntries())
                if (e->area == a.text) fns.push_back(OkayApiCased(e->apiName, ApiCase::Snake));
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
                roots.push_back(OkayApiCased(e->apiName, ApiCase::Snake));
                if (roots.back() == a.text) isRoot = true;
            }
        if (isRoot) continue;
        const std::string best = nearest(a.text, roots);
        out.push_back(ScriptDiagnostic{a.line, "'Okay." + a.text + "' is not part of the OkayEngine API" +
                                                   (best.empty() ? "" : "; did you mean 'Okay." + best + "'?"),
                                       1, a.col});
    }
    // function X:name( / function X.name( / function name( close to a hook name
    std::vector<std::string> hooks;
    for (const OkayApiHook& h : OkayApiHooks()) hooks.push_back(h.hook);
    for (std::size_t i = 0; i + 1 < t.size(); ++i) {
        if (t[i].text != "function") continue;
        std::size_t k = i + 1;
        while (k + 2 < t.size() && (t[k + 1].text == "." || t[k + 1].text == ":")) k += 2;
        if (k >= t.size()) continue;
        const std::string& n = t[k].text;
        if (std::find(hooks.begin(), hooks.end(), n) != hooks.end() || n.size() < 5) continue;
        const std::string best = nearest(n, hooks);
        if (!best.empty())
            out.push_back(ScriptDiagnostic{t[k].line, n + " is never called by the engine. Did you mean " + best + "? (names are case-sensitive)", 1, t[k].col});
    }
    std::stable_sort(out.begin(), out.end(), [](const ScriptDiagnostic& a, const ScriptDiagnostic& b) { return a.line < b.line; });
    return out;
}

bool LuaScriptVM::Validate(const std::string& source, std::string* error) {
    State tmp;
    auto errs = tmp.CheckSyntax(source, "script");
    if (!errs.empty()) {
        if (error) *error = "line " + std::to_string(errs[0].line) + ": " + errs[0].bare;
        return false;
    }
    return RemovedNamesOk(source, error);
}

std::vector<ScriptDiagnostic> LuaScriptVM::ValidateAll(const std::string& source) {
    State tmp;
    std::vector<ScriptDiagnostic> out;
    for (const lua::SyntaxError& e : tmp.CheckSyntax(source, "script"))
        out.push_back(ScriptDiagnostic{e.line, e.bare, 0, e.column});
    for (const ScriptDiagnostic& d : FindRemovedApiUses(source, kLanguage)) out.push_back(d);   // the other engine's names
    std::vector<ScriptDiagnostic> warn = Lint(source);
    out.insert(out.end(), warn.begin(), warn.end());
    return out;
}

bool LuaScriptVM::Load(const std::string& source, std::string* error) {
    // the other engine's names are refused before anything runs: "line 4, column 5: 'Input.GetKey' is not part of ..."
    if (!RemovedNamesOk(source, error)) return false;
    // a fresh interpreter for each load (a reload starts clean)
    m_impl = std::make_unique<Impl>();
    m_impl->owner = this;
    m_impl->L.OpenLibs();
    InstallBindings(*m_impl);
    if (m_host) m_impl->self = m_host->gameObject;   // top-level code may call the API on its own object
    State& L = m_impl->L;
    if (m_quiet) L.printSink = nullptr;
    lua::SyntaxError se;
    if (!L.Load(source, "script", &se)) {
        if (error) *error = "line " + std::to_string(se.line) + ": " + se.bare;
        return false;
    }
    L.SetBudget(m_budget);
    std::string err;
    int before = L.Top() - 1;
    if (!L.PCallHost(0, 1, &err)) {
        if (error) *error = err;
        L.SetTop(before);
        return false;
    }
    LV r = L.Pop();
    L.SetTop(before);
    m_impl->tableStyle = r.IsTable();
    if (m_impl->tableStyle) m_impl->scriptRef = L.Ref(r);
    m_impl->loaded = true;
    if (m_host) Bind(m_host);
    return true;
}

void LuaScriptVM::Bind(ScriptHost* host) {
    m_host = host;
    if (!host) return;
    m_impl->self = host->gameObject;   // the API's default object
}

void LuaScriptVM::CallFunctionRef(int ref) {
    if (!m_impl->loaded) return;
    State& L = m_impl->L;
    if (m_host) m_impl->self = m_host->gameObject;
    const int top = L.Top();
    L.Push(L.GetRef(ref));
    if (m_impl->running == 0) L.SetBudget(m_budget);
    ++m_impl->running;
    std::string err;
    const bool ok = L.PCallHost(0, 0, &err);
    --m_impl->running;
    L.SetTop(top);
    if (!ok) {
        ++m_errorCount;
        m_lastError = err;
        const GameObject* g = m_impl->self;
        Log::Error("Script on '", g ? g->name : std::string("?"), "', timer function: ", err);
    }
}

bool LuaScriptVM::Run(const std::string& engineName, const std::vector<vs::VsValue>& args, vs::VsValue* ret,
                      std::string* error) {
    if (!m_impl->loaded) return false;
    State& L = m_impl->L;
    // find the handler
    LV fn, self;
    std::string used;
    LV holder = m_impl->tableStyle ? L.GetRef(m_impl->scriptRef) : LV::Obj(L.Globals());
    for (const std::string& n : {HookFor(engineName)}) {
        LV f = holder.Tab()->Get(Str(L, n));
        if (f.IsNil() && holder.Tab()->meta) {
            // a script table with a metatable (class-style inheritance)
            L.Push(holder);
            L.Push(Str(L, n));
            try { f = L.Index(holder, L.At(-1)); } catch (...) { f = LV(); }
            L.SetTop(L.Top() - 2);
        }
        if (f.IsFunction()) { fn = f; used = n; break; }
    }
    if (fn.IsNil()) return false;
    if (m_host) m_impl->self = m_host->gameObject;
    int top = L.Top();
    L.Push(fn);
    int nargs = 0;
    if (m_impl->tableStyle) { L.Push(holder); ++nargs; }
    for (const auto& a : args) { L.Push(FromVs(L, a)); ++nargs; }
    if (m_impl->running == 0) {
        L.SetBudget(m_budget);
        // the debugger's hooks, only while it may stop (no cost in a game without breakpoints)
        const auto& dbg = scriptdbg::ScriptDebugger::Get();
        L.lineHook = dbg.Active() ? LuaLineHook : nullptr;
        L.errorHook = dbg.ErrorsActive() ? LuaErrorHook : nullptr;
    }
    ++m_impl->running;
    std::string err;
    L.lastTraceback.clear();
    bool ok = L.PCallHost(nargs, 1, &err);
    --m_impl->running;
    LV r = ok ? L.At(-1) : LV();
    if (ret) *ret = ToVs(r);
    L.SetTop(top);
    if (!ok) {
        std::string msg = used + "(): " + err;
        if (error) { *error = msg; return true; }
        ++m_errorCount;
        m_lastError = err;
        m_lastTraceback = L.lastTraceback;
        const GameObject* g = m_impl->self;
        // the file the Script component runs, in place of the chunk name, so the Console line points at the file
        std::string where = msg, trace = m_lastTraceback;
        const std::string& file = scriptdbg::ScriptDebugger::CurrentFile();
        if (!file.empty())
            for (std::string* t : {&where, &trace})
                for (std::size_t at = 0; (at = t->find("script:", at)) != std::string::npos; at += file.size() + 1)
                    t->replace(at, 6, file);
        Log::Error("Script on '", g ? g->name : std::string("?"), "', ", where, trace.empty() ? "" : "\n", trace);
    }
    return true;
}

void LuaScriptVM::CallStart() {
    Run("Awake", {}, nullptr, nullptr);
    Run("OnEnable", {}, nullptr, nullptr);
    Run("Start", {}, nullptr, nullptr);
}

void LuaScriptVM::CallUpdate(float deltaTime) {
    if (m_host) m_host->deltaTime = deltaTime;
    Run("Update", {vs::VsValue{deltaTime}}, nullptr, nullptr);
}

void LuaScriptVM::CallEvent(const std::string& function) {
    std::vector<vs::VsValue> args;
    if (function == "on_fixed_update" && m_host) args.push_back(vs::VsValue{m_host->deltaTime});
    Run(function, args, nullptr, nullptr);
}

void LuaScriptVM::CallEventWith(const std::string& function, const vs::VsValue& arg) {
    Run(function, {arg}, nullptr, nullptr);
}

vs::VsValue LuaScriptVM::CallEventArgs(const std::string& function, const std::vector<vs::VsValue>& args,
                                       std::string* error) {
    vs::VsValue r;
    Run(function, args, &r, error);
    return r;
}

bool LuaScriptVM::HasEvent(const std::string& function) const {
    if (!m_impl->loaded) return false;
    State& L = m_impl->L;
    LV holder = m_impl->tableStyle ? L.GetRef(m_impl->scriptRef) : LV::Obj(L.Globals());
    return holder.Tab()->Get(Str(L, HookFor(function))).IsFunction();
}

vs::VsValue LuaScriptVM::GetGlobal(const std::string& name) const {
    if (!m_impl->loaded) return {};
    State& L = m_impl->L;
    LV k = Str(L, name);
    if (m_impl->tableStyle) {
        LV v = L.GetRef(m_impl->scriptRef).Tab()->Get(k);
        if (!v.IsNil()) return ToVs(v);
    }
    return ToVs(L.Globals()->Get(k));
}

void LuaScriptVM::SetGlobal(const std::string& name, const vs::VsValue& v) {
    if (!m_impl->loaded) return;
    State& L = m_impl->L;
    LV k = Str(L, name);
    L.Push(k);
    if (m_impl->tableStyle) {
        lua::Table* t = L.GetRef(m_impl->scriptRef).Tab();
        LV cur = t->Get(k);
        if (!cur.IsNil() && !cur.IsFunction()) {   // one of the script's settings
            LV nv = FromVs(L, v, cur);
            t->Set(L, k, nv);
            L.Pop();
            return;
        }
    }
    LV cur = L.Globals()->Get(k);
    LV nv = FromVs(L, v, cur);
    L.Globals()->Set(L, k, nv);
    L.Pop();
}

std::vector<std::string> LuaScriptVM::GlobalNames() const {
    std::vector<std::string> out;
    if (!m_impl->loaded) return out;
    State& L = m_impl->L;
    lua::Table* t = m_impl->tableStyle ? L.GetRef(m_impl->scriptRef).Tab() : L.Globals();
    LV k, v;
    while (t->Next(L, k, v)) {
        if (!k.IsString() || !IsSetting(v)) continue;
        const std::string& n = k.Str()->s;
        if (IsEngineSet(n)) continue;
        if (!m_impl->tableStyle && m_impl->builtinGlobals.count(n)) continue;
        out.push_back(n);
    }
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace okay
