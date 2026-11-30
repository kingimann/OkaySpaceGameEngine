// The binding table C# scripts use (EngineApi::CSharp): the shared table (EngineApi::Get) at the same
// indexes, plus a few names C# game scripts expect - Random, Collider (what OnTriggerEnter and
// OnCollisionEnter get), GameObject.SetActive / activeSelf / CompareTag and Mathf.Deg2Rad. Every entry
// calls real engine code. These are not in the shared table so the typed OkayScript, Lua, JavaScript and
// the visual-script nodes stay as they are. Written for this engine from its own APIs; the member names
// are the ones C# game scripts are written with.
#include "EngineApiInternal.hpp"
#include "okay/Core/Random.hpp"

namespace okay::script {

namespace {

using namespace engine_api;

GameObject* Go(const Value& self, CallContext& c) { return Resolve(std::get<ObjRef>(self), c.loc); }

EngineApi BuildCSharp() {
    Ctx ctx;
    ctx.api = EngineApi::Get();   // a copy: the same types at the same indexes
    EngineApi& api = ctx.api;
    ctx.tGO = Type::Obj(api.gameObject);
    ctx.tTr = Type::Obj(api.transform);
    const Type tFloat = ctx.tFloat, tInt = ctx.tInt, tBool = ctx.tBool, tString = ctx.tString, tVoid = ctx.tVoid;
    const Type tGO = ctx.tGO, tTr = ctx.tTr;
    const int goIdx = api.gameObject, trIdx = api.transform;

    // ---- GameObject: the C# names for switching an object on and off and for its tag ----
    {
        ApiType& g = api.types[(std::size_t)api.gameObject];
        g.methods.push_back(Ctx::method("SetActive", {tBool}, {"value"}, tVoid,
            [](const Value& s, std::vector<Value>& a, CallContext& c) { Go(s, c)->active = std::get<bool>(a[0]); return Value{}; },
            "Switch the object on (true) or off (false). An object that is off doesn't update or draw."));
        g.methods.push_back(Ctx::method("CompareTag", {tString}, {"tag"}, tBool,
            [](const Value& s, std::vector<Value>& a, CallContext& c) { return Value{Go(s, c)->tag == S(a[0])}; },
            "True when the object's tag is this one."));
        g.props.push_back(Ctx::ro("activeSelf", tBool,
            [](const Value& s, CallContext& c) { return Value{Go(s, c)->active}; },
            "Whether the object is switched on (SetActive)."));
    }
    // ---- Collider: the other object in OnTriggerEnter(Collider other) / OnCollisionEnter(Collision c) ----
    {
        ApiType k;
        k.name = "Collider";
        k.doc = "The other object in a trigger or collision event (Collider, Collider2D, Collision and Collision2D are all this).";
        k.props.push_back(Ctx::ro("gameObject", tGO,
            [goIdx](const Value& s, CallContext& c) { return MakeRef(Go(s, c), goIdx); }, "The other object."));
        k.props.push_back(Ctx::ro("transform", tTr,
            [trIdx](const Value& s, CallContext& c) { return MakeRef(Go(s, c), trIdx); }, "The other object's Transform."));
        k.props.push_back(Ctx::ro("name", tString,
            [](const Value& s, CallContext& c) { return Value{Go(s, c)->name}; }, "The other object's name."));
        k.props.push_back(Ctx::ro("tag", tString,
            [](const Value& s, CallContext& c) { return Value{Go(s, c)->tag}; }, "The other object's tag."));
        k.methods.push_back(Ctx::method("CompareTag", {tString}, {"tag"}, tBool,
            [](const Value& s, std::vector<Value>& a, CallContext& c) { return Value{Go(s, c)->tag == S(a[0])}; },
            "True when the other object's tag is this one."));
        api.collider = (int)api.types.size();
        api.types.push_back(std::move(k));
    }
    // ---- Random ----
    {
        ApiType r;
        r.name = "Random";
        r.isStatic = true;
        r.doc = "Random numbers.";
        // The int form first: Random.Range(0, 10) is a whole number from 0 to 9, as in C# game scripts.
        r.staticMethods.push_back(Ctx::method("Range", {tInt, tInt}, {"min", "max"}, tInt,
            [](const Value&, std::vector<Value>& a, CallContext&) { return Value{(std::int32_t)Random::Shared().Range(I(a[0]), I(a[1]))}; },
            "A whole number from min up to (not including) max."));
        r.staticMethods.push_back(Ctx::method("Range", {tFloat, tFloat}, {"min", "max"}, tFloat,
            [](const Value&, std::vector<Value>& a, CallContext&) { return Value{Random::Shared().Range(F(a[0]), F(a[1]))}; },
            "A number from min to max."));
        r.staticProps.push_back(Ctx::ro("value", tFloat,
            [](const Value&, CallContext&) { return Value{Random::Shared().Value()}; }, "A number from 0 to 1."));
        api.types.push_back(std::move(r));
    }
    // ---- Mathf: the C# constants and two helpers ----
    if (int mi = api.Find("Mathf"); mi >= 0) {
        ApiType& m = api.types[(std::size_t)mi];
        m.staticProps.push_back(Ctx::ro("Deg2Rad", tFloat, [](const Value&, CallContext&) { return Value{Mathf::PI / 180.0f}; },
                                        "Multiply degrees by this to get radians."));
        m.staticProps.push_back(Ctx::ro("Rad2Deg", tFloat, [](const Value&, CallContext&) { return Value{180.0f / Mathf::PI}; },
                                        "Multiply radians by this to get degrees."));
        m.staticMethods.push_back(Ctx::method("Repeat", {tFloat, tFloat}, {"t", "length"}, tFloat,
            [](const Value&, std::vector<Value>& a, CallContext&) {
                const float len = F(a[1]);
                if (!(len > 0.0f)) return Value{0.0f};
                const float t = F(a[0]);
                return Value{t - std::floor(t / len) * len};
            }, "t wrapped into 0..length (it starts again from 0)."));
        m.staticMethods.push_back(Ctx::method("PingPong", {tFloat, tFloat}, {"t", "length"}, tFloat,
            [](const Value&, std::vector<Value>& a, CallContext&) {
                const float len = F(a[1]);
                if (!(len > 0.0f)) return Value{0.0f};
                const float t = F(a[0]);
                const float w = t - std::floor(t / (2.0f * len)) * (2.0f * len);   // 0..2*length
                return Value{len - std::fabs(w - len)};
            }, "t going up to length and back down again, over and over."));
        for (ApiMethod& x : m.staticMethods) x.pure = true;
    }
    return std::move(api);
}

} // namespace

const EngineApi& EngineApi::CSharp() {
    static const EngineApi api = BuildCSharp();
    return api;
}

} // namespace okay::script
