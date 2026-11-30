// The binding table C# scripts use (EngineApi::CSharp): the shared table (EngineApi::Get) at the same
// indexes, plus the names C# game scripts expect - Random, Collider (what OnTriggerEnter and
// OnCollisionEnter get), GameObject.SetActive / activeSelf / CompareTag / FindGameObjectsWithTag,
// transform.rotation (a Quaternion) and the other Transform members, Renderer / Material colours, the
// Mathf and Vector3 members game scripts use, the value types (EngineApi_CSharpValues.cpp) and what
// AddComponent<T>() can add. Every entry
// calls real engine code. These are not in the shared table so the typed OkayScript, Lua, JavaScript and
// the visual-script nodes stay as they are. Written for this engine from its own APIs; the member names
// are the ones C# game scripts are written with.
#include "EngineApiInternal.hpp"
#include "okay/Core/Random.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/SpriteRenderer.hpp"
#include <limits>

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
    BindCSharpValues(ctx);   // string, int, float, bool, char, Vector2, Quaternion, Color, Exception
    const Type tVec = ctx.tVec, tAny = ctx.tAny;
    const Type tQ{TK::Small, (int)SmallKind::Quaternion}, tC{TK::Small, (int)SmallKind::Color};
    using A = std::vector<Value>;
    auto Q = [](const Value& v) { const SmallVal s = SV(v); return Quat{s.x, s.y, s.z, s.w}; };
    auto MQ = [](const Quat& q) { return Value{Sv(SmallKind::Quaternion, q.x, q.y, q.z, q.w)}; };
    auto TrOf = [](const Value& v, CallContext& c) { return SelfTransform(v, c); };

    // ---- GameObject: finding by tag (C# names) and what AddComponent<T>() can add ----
    {
        ApiType& g = api.types[(std::size_t)api.gameObject];
        g.staticMethods.push_back(Ctx::method("FindGameObjectWithTag", {tString}, {"tag"}, tGO,
            [goIdx](const Value&, A& a, CallContext& c) {
                Scene* sc = c.self ? c.self->scene() : nullptr;
                return sc ? MakeRef(sc->FindWithTag(S(a[0])), goIdx) : Value{};
            }, "The first active object with this tag, or null (the same as FindWithTag)."));
        g.staticMethods.push_back(Ctx::method("FindGameObjectsWithTag", {tString}, {"tag"}, Type{TK::Array, -3},
            [goIdx](const Value&, A& a, CallContext& c) {
                auto arr = std::make_shared<ArrayObj>();
                arr->typeName = "GameObject[]";
                if (Scene* sc = c.self ? c.self->scene() : nullptr)
                    for (GameObject* o : sc->FindGameObjectsWithTag(S(a[0]))) arr->items.push_back(MakeRef(o, goIdx));
                return Value{std::move(arr)};
            }, "Every object with this tag, as an array (empty when there are none)."));
    }
    // ---- Transform: rotation as a Quaternion, and the C# members for moving between local and world ----
    {
        ApiType& t = api.types[(std::size_t)api.transform];
        t.props.push_back(Ctx::prop("rotation", tQ,
            [TrOf, MQ](const Value& s, CallContext& c) { return MQ(TrOf(s, c)->Rotation()); },
            [TrOf, Q](const Value& s, const Value& v, CallContext& c) { TrOf(s, c)->SetRotation(Q(v).Normalized()); },
            "The rotation in the world (a Quaternion: Quaternion.Euler(0, 90, 0))."));
        t.props.push_back(Ctx::prop("localRotation", tQ,
            [TrOf, MQ](const Value& s, CallContext& c) { return MQ(TrOf(s, c)->localRotation); },
            [TrOf, Q](const Value& s, const Value& v, CallContext& c) { TrOf(s, c)->localRotation = Q(v).Normalized(); },
            "The rotation relative to the parent (a Quaternion)."));
        t.props.push_back(Ctx::prop("parent", tTr,
            [trIdx](const Value& s, CallContext& c) {
                Transform* p = SelfTransform(s, c)->Parent();
                return p && p->gameObject ? MakeRef(p->gameObject, trIdx) : Value{};
            },
            [](const Value& s, const Value& v, CallContext& c) {
                Transform* p = nullptr;
                if (auto* r = std::get_if<ObjRef>(&v); r && r->go) p = Resolve(*r, c.loc)->transform;
                SelfTransform(s, c)->SetParent(p, true);
            }, "The parent's Transform, or null for an object at the top. Setting it keeps the object where it is in the world."));
        t.props.push_back(Ctx::ro("childCount", tInt, [](const Value& s, CallContext& c) { return Value{(std::int32_t)SelfTransform(s, c)->ChildCount()}; },
            "How many children the object has."));
        t.methods.push_back(Ctx::method("GetChild", {tInt}, {"index"}, tTr, [trIdx](const Value& s, A& a, CallContext& c) {
            Transform* tr = SelfTransform(s, c);
            const std::int32_t i = I(a[0]);
            if (i < 0 || i >= tr->ChildCount())
                throw RuntimeError("GetChild(" + std::to_string(i) + ") is outside the children (there are " + std::to_string(tr->ChildCount()) + ")", c.loc);
            Transform* k = tr->GetChild(i);
            return k && k->gameObject ? MakeRef(k->gameObject, trIdx) : Value{};
        }, "The child at index (0 is the first)."));
        auto vec1 = [&](const char* n, Vec3 (*fn)(Transform*, const Vec3&), const char* doc) {
            t.methods.push_back(Ctx::method(n, {tVec}, {"v"}, tVec, [fn](const Value& s, A& a, CallContext& c) { return Value{fn(SelfTransform(s, c), V(a[0]))}; }, doc));
        };
        vec1("TransformPoint", [](Transform* t2, const Vec3& v) { return t2->TransformPoint(v); }, "A point from the object's own space to the world.");
        vec1("InverseTransformPoint", [](Transform* t2, const Vec3& v) { return t2->InverseTransformPoint(v); }, "A world point in the object's own space.");
        vec1("TransformDirection", [](Transform* t2, const Vec3& v) { return t2->TransformDirection(v); }, "A direction from the object's own space to the world.");
        vec1("InverseTransformDirection", [](Transform* t2, const Vec3& v) { return t2->InverseTransformDirection(v); }, "A world direction in the object's own space.");
        t.methods.push_back(Ctx::method("Rotate", {tVec, tFloat}, {"axis", "angle"}, tVoid, [](const Value& s, A& a, CallContext& c) {
            SelfTransform(s, c)->Rotate(V(a[0]), F(a[1])); return Value{};
        }, "Turn angle degrees around axis (the object's own axes)."));
        t.methods.push_back(Ctx::method("RotateAround", {tVec, tVec, tFloat}, {"point", "axis", "angle"}, tVoid, [](const Value& s, A& a, CallContext& c) {
            SelfTransform(s, c)->RotateAround(V(a[0]), V(a[1]), F(a[2])); return Value{};
        }, "Turn angle degrees around a line through point along axis (world space): orbiting."));
        t.methods.push_back(Ctx::method("LookAt", {tTr}, {"target"}, tVoid, [](const Value& s, A& a, CallContext& c) {
            Transform* tr = SelfTransform(s, c);
            const Vec3 d = SelfTransform(a[0], c)->Position() - tr->Position();
            if (d.Magnitude() > 1e-6f) tr->SetRotation(Quat::LookRotation(d));
            return Value{};
        }, "Turn so forward points at the target object."));
    }
    // ---- Renderer, MeshRenderer, SpriteRenderer and their Material: the colour an object is drawn with ----
    {
        auto colorOf = [](GameObject* g) -> Color* {
            if (auto* m = g->GetComponent<MeshRenderer>()) return &m->color;
            if (auto* s = g->GetComponent<SpriteRenderer>()) return &s->color;
            return nullptr;
        };
        ApiType mat; mat.name = "Material";
        mat.doc = "What a Renderer draws with. Here it is the renderer's own colour (each object has its own).";
        mat.props.push_back(Ctx::prop("color", tC,
            [colorOf](const Value& s, CallContext& c) {
                GameObject* g = Go(s, c);
                Color* col = colorOf(g);
                if (!col) throw RuntimeError("'" + g->name + "' has no MeshRenderer or SpriteRenderer, so it has no material colour", c.loc);
                return Value{Sv(SmallKind::Color, col->r, col->g, col->b, col->a)};
            },
            [colorOf](const Value& s, const Value& v, CallContext& c) {
                GameObject* g = Go(s, c);
                Color* col = colorOf(g);
                if (!col) throw RuntimeError("'" + g->name + "' has no MeshRenderer or SpriteRenderer, so it has no material colour", c.loc);
                const SmallVal x = SV(v);
                *col = Color{x.x, x.y, x.z, x.w};
            }, "The colour the object is drawn with."));
        const int matIdx = (int)api.types.size();
        api.types.push_back(std::move(mat));
        auto renderer = [&](const char* name, std::function<Component*(GameObject*)> find, const char* doc) {
            ApiType r; r.name = name; r.isComponent = true; r.doc = doc; r.find = find;
            r.props.push_back(Ctx::ro("material", Type::Obj(matIdx), [matIdx](const Value& s, CallContext& c) { return MakeRef(Go(s, c), matIdx); },
                                      "The renderer's material (material.color is its colour)."));
            r.props.push_back(Ctx::ro("sharedMaterial", Type::Obj(matIdx), [matIdx](const Value& s, CallContext& c) { return MakeRef(Go(s, c), matIdx); },
                                      "The same as material here: each object has its own colour."));
            r.props.push_back(Ctx::prop("enabled", tBool,
                [find](const Value& s, CallContext& c) { Component* k = find(Go(s, c)); return Value{k && k->enabled}; },
                [find](const Value& s, const Value& v, CallContext& c) { if (Component* k = find(Go(s, c))) k->enabled = std::get<bool>(v); },
                "Whether it draws."));
            return r;
        };
        ApiType any = renderer("Renderer", [](GameObject* g) -> Component* {
            if (!g) return nullptr;
            if (auto* m = g->GetComponent<MeshRenderer>()) return m;
            return g->GetComponent<SpriteRenderer>();
        }, "Whatever draws the object: its MeshRenderer or SpriteRenderer.");
        api.types.push_back(std::move(any));
        ApiType mesh = renderer("MeshRenderer", [](GameObject* g) -> Component* { return g ? g->GetComponent<MeshRenderer>() : nullptr; },
                                "Draws the object's 3D mesh.");
        api.types.push_back(std::move(mesh));
        ApiType sprite = renderer("SpriteRenderer", [](GameObject* g) -> Component* { return g ? g->GetComponent<SpriteRenderer>() : nullptr; },
                                  "Draws a flat picture or a coloured square.");
        sprite.props.push_back(Ctx::prop("color", tC,
            [](const Value& s, CallContext& c) {
                GameObject* g = Go(s, c);
                auto* sr = g->GetComponent<SpriteRenderer>();
                if (!sr) throw RuntimeError("'" + g->name + "' has no SpriteRenderer", c.loc);
                return Value{Sv(SmallKind::Color, sr->color.r, sr->color.g, sr->color.b, sr->color.a)};
            },
            [](const Value& s, const Value& v, CallContext& c) {
                GameObject* g = Go(s, c);
                auto* sr = g->GetComponent<SpriteRenderer>();
                if (!sr) throw RuntimeError("'" + g->name + "' has no SpriteRenderer", c.loc);
                const SmallVal x = SV(v);
                sr->color = Color{x.x, x.y, x.z, x.w};
            }, "The colour it is drawn with (the picture is tinted by it)."));
        sprite.add = [](GameObject* g) -> Component* { return g->GetComponent<SpriteRenderer>() ? g->GetComponent<SpriteRenderer>() : g->AddComponent<SpriteRenderer>(); };
        api.types.push_back(std::move(sprite));
    }
    // ---- what AddComponent<T>() can add (each one the engine makes with its defaults) ----
    if (int ri = api.Find("Rigidbody"); ri >= 0)
        api.types[(std::size_t)ri].add = [](GameObject* g) -> Component* {
            if (auto* rb = g->GetComponent<Rigidbody3D>()) return rb;
            return g->AddComponent<Rigidbody3D>();
        };
    if (int li = api.Find("LineRenderer"); li >= 0)
        api.types[(std::size_t)li].add = [](GameObject* g) -> Component* {
            if (auto* lr = g->GetComponent<LineRenderer>()) return lr;
            return g->AddComponent<LineRenderer>();
        };
    // ---- Debug.LogException ----
    if (int di = api.Find("Debug"); di >= 0)
        api.types[(std::size_t)di].staticMethods.push_back(Ctx::method("LogException", {Type{TK::Exception, 0}}, {"exception"}, tVoid,
            [](const Value&, A& a, CallContext&) { Log::Error("[script] ", ValueToString(a[0])); return Value{}; },
            "Print a caught exception (its type and message) to the Console as an error."));
    // ---- Vector3: the C# members game scripts use, from the engine's Vec3 ----
    {
        ApiType& v = api.types[(std::size_t)api.vector3];
        v.props.push_back(Ctx::ro("sqrMagnitude", tFloat, [](const Value& s, CallContext&) { return Value{V(s).SqrMagnitude()}; }, "The length squared (quicker to compare)."));
        auto two = [&](const char* n, Vec3 (*fn)(const Vec3&, const Vec3&), const char* a1, const char* a2, const char* doc) {
            v.staticMethods.push_back(Ctx::method(n, {tVec, tVec}, {a1, a2}, tVec, [fn](const Value&, A& a, CallContext&) { return Value{fn(V(a[0]), V(a[1]))}; }, doc));
        };
        two("Project", [](const Vec3& a, const Vec3& b) { return Vec3::Project(a, b); }, "vector", "onNormal", "The part of vector that points along onNormal.");
        two("ProjectOnPlane", [](const Vec3& a, const Vec3& b) { return Vec3::ProjectOnPlane(a, b); }, "vector", "planeNormal", "vector flattened onto the plane with this normal.");
        two("Reflect", [](const Vec3& a, const Vec3& b) { return Vec3::Reflect(a, b); }, "inDirection", "inNormal", "A direction bounced off a surface with this normal.");
        two("Scale", [](const Vec3& a, const Vec3& b) { return Vec3::Scale(a, b); }, "a", "b", "a and b multiplied part by part.");
        two("Min", [](const Vec3& a, const Vec3& b) { return Vec3::Min(a, b); }, "a", "b", "The smaller of each part.");
        two("Max", [](const Vec3& a, const Vec3& b) { return Vec3::Max(a, b); }, "a", "b", "The larger of each part.");
        v.staticMethods.push_back(Ctx::method("Angle", {tVec, tVec}, {"from", "to"}, tFloat, [](const Value&, A& a, CallContext&) { return Value{Vec3::Angle(V(a[0]), V(a[1]))}; },
            "The angle between two directions, in degrees (0 to 180)."));
        v.staticMethods.push_back(Ctx::method("SignedAngle", {tVec, tVec, tVec}, {"from", "to", "axis"}, tFloat,
            [](const Value&, A& a, CallContext&) { return Value{Vec3::SignedAngle(V(a[0]), V(a[1]), V(a[2]))}; }, "The angle from one direction to another around axis, in degrees (-180 to 180)."));
        v.staticMethods.push_back(Ctx::method("ClampMagnitude", {tVec, tFloat}, {"vector", "maxLength"}, tVec,
            [](const Value&, A& a, CallContext&) { return Value{Vec3::ClampMagnitude(V(a[0]), F(a[1]))}; }, "The vector, made shorter if it is longer than maxLength."));
        v.staticMethods.push_back(Ctx::method("Normalize", {tVec}, {"value"}, tVec, [](const Value&, A& a, CallContext&) { return Value{V(a[0]).Normalized()}; },
            "The same direction with length 1."));
        v.staticMethods.push_back(Ctx::method("Magnitude", {tVec}, {"vector"}, tFloat, [](const Value&, A& a, CallContext&) { return Value{V(a[0]).Magnitude()}; }, "The length."));
        v.staticMethods.push_back(Ctx::method("SqrMagnitude", {tVec}, {"vector"}, tFloat, [](const Value&, A& a, CallContext&) { return Value{V(a[0]).SqrMagnitude()}; }, "The length squared."));
        v.staticMethods.push_back(Ctx::method("LerpUnclamped", {tVec, tVec, tFloat}, {"a", "b", "t"}, tVec,
            [](const Value&, A& a, CallContext&) { return Value{Vec3::LerpUnclamped(V(a[0]), V(a[1]), F(a[2]))}; }, "Blend from a to b; t may go past 0 and 1."));
        v.staticMethods.push_back(Ctx::method("Slerp", {tVec, tVec, tFloat}, {"a", "b", "t"}, tVec,
            [](const Value&, A& a, CallContext&) { return Value{Vec3::Slerp(V(a[0]), V(a[1]), F(a[2]))}; }, "Turn from direction a to b (t = 0 to 1), blending their lengths."));
        ApiMethod sd = Ctx::method("SmoothDamp", {tVec, tVec, tVec, tFloat}, {"current", "target", "currentVelocity", "smoothTime"}, tVec,
            [](const Value&, A& a, CallContext& c) {
                Vec3 vel = V(a[2]);
                const Vec3 r = Vec3::SmoothDamp(V(a[0]), V(a[1]), vel, F(a[3]), c.deltaTime);
                a[2] = Value{vel};
                return Value{r};
            }, "Move smoothly toward target over about smoothTime seconds; the speed is kept in currentVelocity (pass it with ref).");
        sd.refMask = 4;
        v.staticMethods.push_back(std::move(sd));
        v.staticProps.push_back(Ctx::ro("negativeInfinity", tVec, [](const Value&, CallContext&) { return Value{Vec3{-Mathf::Infinity, -Mathf::Infinity, -Mathf::Infinity}}; }, "(-Infinity, -Infinity, -Infinity)"));
        v.staticProps.push_back(Ctx::ro("positiveInfinity", tVec, [](const Value&, CallContext&) { return Value{Vec3{Mathf::Infinity, Mathf::Infinity, Mathf::Infinity}}; }, "(Infinity, Infinity, Infinity)"));
        (void)tAny;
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
        // The rest of the C# Mathf, from the engine's Mathf.
        auto f1 = [&](const char* n, float (*fn)(float), const char* doc) {
            m.staticMethods.push_back(Ctx::method(n, {tFloat}, {"f"}, tFloat, [fn](const Value&, std::vector<Value>& a, CallContext&) { return Value{fn(F(a[0]))}; }, doc));
        };
        f1("Asin", [](float x) { return std::asin(x); }, "Arc-sine, in radians.");
        f1("Acos", [](float x) { return std::acos(x); }, "Arc-cosine, in radians.");
        f1("Atan", [](float x) { return std::atan(x); }, "Arc-tangent, in radians.");
        f1("Exp", [](float x) { return std::exp(x); }, "e to the power f.");
        f1("Log10", [](float x) { return std::log10(x); }, "Logarithm base 10.");
        m.staticMethods.push_back(Ctx::method("Log", {tFloat}, {"f"}, tFloat, [](const Value&, std::vector<Value>& a, CallContext&) { return Value{std::log(F(a[0]))}; }, "Natural logarithm."));
        m.staticMethods.push_back(Ctx::method("Log", {tFloat, tFloat}, {"f", "p"}, tFloat,
            [](const Value&, std::vector<Value>& a, CallContext&) { return Value{std::log(F(a[0])) / std::log(F(a[1]))}; }, "Logarithm of f in base p."));
        auto toInt = [&](const char* n, float (*fn)(float), const char* doc) {
            m.staticMethods.push_back(Ctx::method(n, {tFloat}, {"f"}, tInt, [fn](const Value&, std::vector<Value>& a, CallContext& c) {
                const float r = fn(F(a[0]));
                if (!std::isfinite(r) || r < -2147483648.0f || r >= 2147483648.0f) throw RuntimeError(ValueToString(Value{F(a[0])}) + " doesn't fit in an int", c.loc);
                return Value{(std::int32_t)r};
            }, doc));
        };
        toInt("FloorToInt", [](float x) { return std::floor(x); }, "Round down, as an int.");
        toInt("CeilToInt", [](float x) { return std::ceil(x); }, "Round up, as an int.");
        toInt("RoundToInt", [](float x) { return Mathf::Round(x); }, "Round to the nearest whole number, as an int (the same rounding as Mathf.Round).");
        auto f2 = [&](const char* n, std::vector<std::string> names, Type ret, auto fn, const char* doc) {
            m.staticMethods.push_back(Ctx::method(n, {tFloat, tFloat}, std::move(names), ret, fn, doc));
        };
        f2("Approximately", {"a", "b"}, tBool, [](const Value&, std::vector<Value>& a, CallContext&) { return Value{Mathf::Approximately(F(a[0]), F(a[1]))}; },
           "True when a and b are equal or very close.");
        f2("DeltaAngle", {"current", "target"}, tFloat, [](const Value&, std::vector<Value>& a, CallContext&) { return Value{Mathf::DeltaAngle(F(a[0]), F(a[1]))}; },
           "The shortest turn from current to target, in degrees (-180 to 180).");
        auto f3 = [&](const char* n, std::vector<std::string> names, float (*fn)(float, float, float), const char* doc) {
            m.staticMethods.push_back(Ctx::method(n, {tFloat, tFloat, tFloat}, std::move(names), tFloat,
                [fn](const Value&, std::vector<Value>& a, CallContext&) { return Value{fn(F(a[0]), F(a[1]), F(a[2]))}; }, doc));
        };
        f3("InverseLerp", {"a", "b", "value"}, [](float a, float b, float v) { return Mathf::InverseLerp(a, b, v); }, "Where value is between a (0) and b (1).");
        f3("LerpUnclamped", {"a", "b", "t"}, [](float a, float b, float t) { return Mathf::LerpUnclamped(a, b, t); }, "Blend from a to b; t may go past 0 and 1.");
        f3("LerpAngle", {"a", "b", "t"}, [](float a, float b, float t) { return Mathf::LerpAngle(a, b, t); }, "Blend between two angles (degrees) the short way round.");
        f3("MoveTowardsAngle", {"current", "target", "maxDelta"}, [](float a, float b, float d) { return Mathf::MoveTowardsAngle(a, b, d); },
           "Turn current toward target (degrees) by at most maxDelta, the short way round.");
        f3("SmoothStep", {"from", "to", "t"}, [](float a, float b, float t) { return Mathf::SmoothStep(a, b, t); }, "Blend from a to b, easing in and out.");
        for (int angle = 0; angle < 2; ++angle) {
            ApiMethod sd = Ctx::method(angle ? "SmoothDampAngle" : "SmoothDamp", {tFloat, tFloat, tFloat, tFloat}, {"current", "target", "currentVelocity", "smoothTime"}, tFloat,
                [angle](const Value&, std::vector<Value>& a, CallContext& c) {
                    float vel = F(a[2]);
                    const float r = angle ? Mathf::SmoothDampAngle(F(a[0]), F(a[1]), vel, F(a[3]), c.deltaTime)
                                          : Mathf::SmoothDamp(F(a[0]), F(a[1]), vel, F(a[3]), c.deltaTime);
                    a[2] = Value{vel};
                    return Value{r};
                }, angle ? "Turn smoothly toward a target angle (degrees); the speed is kept in currentVelocity (pass it with ref)."
                         : "Move smoothly toward target over about smoothTime seconds; the speed is kept in currentVelocity (pass it with ref).");
            sd.refMask = 4;
            m.staticMethods.push_back(std::move(sd));
        }
        m.staticProps.push_back(Ctx::ro("Infinity", tFloat, [](const Value&, CallContext&) { return Value{Mathf::Infinity}; }, "Infinity."));
        m.staticProps.push_back(Ctx::ro("NegativeInfinity", tFloat, [](const Value&, CallContext&) { return Value{-Mathf::Infinity}; }, "-Infinity."));
        m.staticProps.push_back(Ctx::ro("Epsilon", tFloat, [](const Value&, CallContext&) { return Value{std::numeric_limits<float>::denorm_min()}; },
                                        "The smallest float above 0."));
        // Whole-number Min / Max / Abs / Clamp come first, so Mathf.Max(1, 2) is an int (as in C#).
        std::vector<ApiMethod> ints;
        ints.push_back(Ctx::method("Min", {tInt, tInt}, {"a", "b"}, tInt, [](const Value&, std::vector<Value>& a, CallContext&) { return Value{std::min(I(a[0]), I(a[1]))}; }, "The smaller value."));
        ints.push_back(Ctx::method("Max", {tInt, tInt}, {"a", "b"}, tInt, [](const Value&, std::vector<Value>& a, CallContext&) { return Value{std::max(I(a[0]), I(a[1]))}; }, "The larger value."));
        ints.push_back(Ctx::method("Abs", {tInt}, {"value"}, tInt, [](const Value&, std::vector<Value>& a, CallContext&) {
            const std::int32_t x = I(a[0]); return Value{x == INT32_MIN ? x : (x < 0 ? -x : x)}; }, "The value without its sign."));
        ints.push_back(Ctx::method("Clamp", {tInt, tInt, tInt}, {"value", "min", "max"}, tInt, [](const Value&, std::vector<Value>& a, CallContext&) {
            const std::int32_t v = I(a[0]), lo = I(a[1]), hi = I(a[2]); return Value{v < lo ? lo : v > hi ? hi : v}; }, "Keep between min and max."));
        m.staticMethods.insert(m.staticMethods.begin(), ints.begin(), ints.end());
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
