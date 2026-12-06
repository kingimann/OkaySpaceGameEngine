// The engine binding registry: every type, property and method a script can use.
// Each one calls real engine code; there are no placeholders. The checker
// resolves names against this table and the editor's autocomplete lists it.
#include "EngineApiInternal.hpp"

namespace okay::script {

GameObject* Resolve(const ObjRef& r, SrcLoc loc) {
    if (r.go == 0) throw RuntimeError("This reference is null (it doesn't point at an object)", loc);
    GameObject* g = GameObject::FromInstanceId(r.go);
    if (!g) throw RuntimeError("This object was destroyed, so it can't be used any more", loc);
    return g;
}

Value MakeRef(GameObject* go, int apiType) {
    if (!go) return Value{};
    return Value{ObjRef{go->InstanceId(), apiType}};
}

int EngineApi::Find(const std::string& name) const {
    for (std::size_t i = 0; i < types.size(); ++i) if (types[i].name == name) return (int)i;
    return -1;
}

using namespace engine_api;

namespace {


// ---- The shared table (okay/Scripting/ScriptApiRegistry.hpp) ----
// A shared function is written once, for every script language; here it becomes a member of its type.
int g_goType = -1;   // the GameObject type's index while AddSharedBindings runs (an Object entry's type)
Type TypeOf(ScriptApiType t) {
    switch (t) {
        case ScriptApiType::Object:  return Type::Obj(g_goType);
        case ScriptApiType::List:
        case ScriptApiType::Any:     return Type::Of(TK::Any);
        case ScriptApiType::Bool:    return Type::Of(TK::Bool);
        case ScriptApiType::Int:     return Type::Of(TK::Int);
        case ScriptApiType::Float:   return Type::Of(TK::Float);
        case ScriptApiType::String:  return Type::Of(TK::String);
        case ScriptApiType::Vector3: return Type::Of(TK::Vector3);
        default:                     return Type::Of(TK::Void);
    }
}
// Any value as the engine's value (a payload, a stored value); an object reference is its object.
vs::VsValue AnyToShared(const Value& v) {
    if (auto* b = std::get_if<bool>(&v)) return vs::VsValue(*b);
    if (auto* i = std::get_if<std::int32_t>(&v)) return vs::VsValue((float)*i);
    if (auto* f = std::get_if<float>(&v)) return vs::VsValue(*f);
    if (auto* s = std::get_if<std::string>(&v)) return vs::VsValue(*s);
    if (auto* p = std::get_if<Vec3>(&v)) return vs::VsValue(*p);
    if (auto* o = std::get_if<ObjRef>(&v)) return vs::VsValue::Object(o->go);
    return vs::VsValue::Object(0);   // null
}
Value AnyFromShared(const vs::VsValue& v) {
    if (v.IsBool()) return Value{v.AsBool()};
    if (v.IsString()) return Value{v.AsString()};
    if (v.IsVec3()) return Value{v.AsVec3()};
    if (v.IsObject()) return v.AsObjectId() ? Value{ObjRef{v.AsObjectId(), g_goType}} : Value{};
    if (v.IsArray()) return Value{v.AsString()};   // a list reads as its text in the typed language for now
    return Value{v.AsFloat()};
}
vs::VsValue ToShared(ScriptApiType t, const Value& v) {
    switch (t) {
        case ScriptApiType::Object:
            if (auto* o = std::get_if<ObjRef>(&v)) return vs::VsValue::Object(o->go);
            if (auto* s = std::get_if<std::string>(&v)) return vs::VsValue(*s);   // an object's name
            return vs::VsValue::Object(0);
        case ScriptApiType::List:
        case ScriptApiType::Any:     return AnyToShared(v);
        case ScriptApiType::Bool:    { auto* b = std::get_if<bool>(&v); return vs::VsValue(b ? *b : F(v) != 0.0f); }
        case ScriptApiType::Int:     return vs::VsValue((float)I(v));
        case ScriptApiType::String:  return vs::VsValue(S(v));
        case ScriptApiType::Vector3: return vs::VsValue(V(v));
        default:                     return vs::VsValue(F(v));
    }
}
Value FromShared(ScriptApiType t, const vs::VsValue& v) {
    switch (t) {
        case ScriptApiType::Void:    return Value{};
        case ScriptApiType::Object:
        case ScriptApiType::List:
        case ScriptApiType::Any:     return AnyFromShared(v);
        case ScriptApiType::Bool:    return Value{v.AsBool()};
        case ScriptApiType::Int: {
            const float f = v.AsFloat();
            return Value{(std::int32_t)(std::isfinite(f) ? std::max(-2147483648.0f, std::min(2147483520.0f, f)) : 0.0f)};
        }
        case ScriptApiType::String:  return Value{v.AsString()};
        case ScriptApiType::Vector3: return Value{v.AsVec3()};
        default:                     return Value{v.AsFloat()};
    }
}
// Run a shared function from a typed call: `self` is the receiver for a Method, else the script's object.
Value CallShared(const ScriptApiEntry& e, const Value& self, std::vector<Value>& a, CallContext& c) {
    GameObject* g = e.kind == ScriptApiKind::Method ? Resolve(std::get<ObjRef>(self), c.loc) : c.self;
    std::vector<vs::VsValue> args;
    args.reserve(e.params.size());
    for (std::size_t i = 0; i < e.params.size(); ++i)
        args.push_back(i < a.size() ? ToShared(e.params[i].type, a[i]) : e.params[i].def);
    try {
        return FromShared(e.ret, e.fn(g, args));
    } catch (const ScriptApiError& ex) {
        throw RuntimeError(ex.what(), c.loc);
    }
}
void AddSharedBindings(EngineApi& api) {
    g_goType = api.gameObject;
    for (const ScriptApiEntry& src : ScriptApis()) {
        if (src.typedType.empty()) continue;   // OkayScript only
        auto e = std::make_shared<const ScriptApiEntry>(src);
        int ti = api.Find(e->typedType);
        if (ti < 0) {
            ApiType t; t.name = e->typedType; t.isStatic = true;
            api.types.push_back(std::move(t));
            ti = (int)api.types.size() - 1;
        }
        ApiType& t = api.types[(std::size_t)ti];
        if (e->kind == ScriptApiKind::StaticProperty) {
            for (const ApiProperty& p : t.staticProps)
                if (p.name == e->typedName) NoteScriptApiDuplicate("the typed language", t.name + "." + p.name);
            ApiProperty p; p.name = e->typedName; p.type = TypeOf(e->ret); p.doc = e->doc;
            p.get = [e](const Value& self, CallContext& c) { std::vector<Value> none; return CallShared(*e, self, none, c); };
            t.staticProps.push_back(std::move(p));
            continue;
        }
        std::vector<ApiMethod>& list = e->kind == ScriptApiKind::Method ? t.methods : t.staticMethods;
        const std::size_t all = e->params.size();
        const std::size_t fewest = e->typedMinParams < 0 ? all : std::min(all, (std::size_t)e->typedMinParams);
        for (std::size_t n = fewest; n <= all; ++n) {   // one overload per argument count
            for (const ApiMethod& m : list)
                if (m.name == e->typedName && m.params.size() == n)
                    NoteScriptApiDuplicate("the typed language", t.name + "." + m.name);
            ApiMethod m; m.name = e->typedName; m.ret = TypeOf(e->ret); m.doc = e->doc; m.pure = e->pure;
            for (std::size_t i = 0; i < n; ++i) { m.params.push_back(TypeOf(e->params[i].type)); m.paramNames.push_back(e->params[i].name); }
            m.checkLiteral = e->checkLiteral;
            m.fn = [e](const Value& self, std::vector<Value>& a, CallContext& c) { return CallShared(*e, self, a, c); };
            list.push_back(std::move(m));
        }
    }
}

} // namespace

namespace engine_api {

namespace {
std::shared_ptr<const ScriptApiEntry> OkayApiEntry(const char* okayApiName) {
    for (const ScriptApiEntry& e : ScriptApis())
        if (e.name == okayApiName) return std::make_shared<const ScriptApiEntry>(e);
    throw std::logic_error(std::string("no OkayEngine API entry called ") + okayApiName);   // a typo in this table
}
} // namespace

ApiMethod Ctx::sharedMethod(std::string n, const char* okayApiName) {
    auto e = OkayApiEntry(okayApiName);
    ApiMethod m; m.name = std::move(n); m.ret = TypeOf(e->ret); m.doc = e->doc; m.pure = e->pure;
    for (const ScriptApiParam& p : e->params) { m.params.push_back(TypeOf(p.type)); m.paramNames.push_back(p.name); }
    m.fn = [e](const Value& self, std::vector<Value>& a, CallContext& c) { return CallShared(*e, self, a, c); };
    return m;
}

void Ctx::sharedSetter(ApiProperty& p, const char* okayApiName) {
    auto e = OkayApiEntry(okayApiName);
    p.set = [e](const Value& self, const Value& v, CallContext& c) { std::vector<Value> a{v}; CallShared(*e, self, a, c); };
}

void Ctx::addSharedOverloads(std::vector<ApiMethod>& list, const std::string& n, const char* okayApiName) {
    const ApiMethod all = sharedMethod(n, okayApiName);
    auto e = OkayApiEntry(okayApiName);
    std::size_t fewest = 0;
    for (const ScriptApiParam& p : e->params) if (!p.optional) ++fewest;
    for (std::size_t k = fewest; k <= all.params.size(); ++k) {
        ApiMethod m = all;
        m.params.resize(k);
        m.paramNames.resize(k);
        list.push_back(std::move(m));
    }
}

ApiProperty Ctx::sharedProp(std::string n, const char* okayApiName) {
    auto e = OkayApiEntry(okayApiName);
    ApiProperty p; p.name = std::move(n); p.type = TypeOf(e->ret); p.doc = e->doc;
    p.get = [e](const Value& self, CallContext& c) { std::vector<Value> none; return CallShared(*e, self, none, c); };
    return p;
}

void Ctx::Init() {
    // ---- GameObject ----
    api.gameObject = (int)api.types.size();
    api.types.push_back({});
    g_goType = api.gameObject;   // sharedMethod / sharedProp members made before AddSharedBindings can return objects
    // ---- Transform ----
    api.transform = (int)api.types.size();
    api.types.push_back({});
    // ---- Vector3 ----
    api.vector3 = (int)api.types.size();
    api.types.push_back({});
    tGO = Type::Obj(api.gameObject); tTr = Type::Obj(api.transform);
    goSlot = api.gameObject; trSlot = api.transform;
}

} // namespace engine_api

namespace {

EngineApi Build() {
    Ctx ctx;
    EngineApi& api = ctx.api;
    ctx.Init();
    ctx.BindCore();
    ctx.BindGameplay();
    ctx.BindUiControls();
    ctx.BindUiApp();
    ctx.BindUiLibrary();
    ctx.BindInput();
    ctx.BindRuntime();
    ctx.BindRendering();
    ctx.BindNavigation();
    ctx.BindStory();
    ctx.BindSplines();
    ctx.BindAnimation();
    ctx.BindTrail();
    ctx.BindMathf();
    AddSharedBindings(api);
    // Queries and maths have no side effects: in a visual script they're value
    // nodes, not steps in the flow.
    for (ApiType& t : api.types)
        if (t.name == "GameObject" || t.name == "Vector3" || t.name == "Input" || t.name == "Mathf")
            for (ApiMethod& m : t.staticMethods) m.pure = m.name != "Rumble" && m.name != "RebindAction" &&
                                                      m.name != "DefineAction" && m.name != "DefineDirection";
    return std::move(api);
}

} // namespace


const EngineApi& EngineApi::Get() {
    static const EngineApi api = Build();
    return api;
}

} // namespace okay::script
