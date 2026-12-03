#pragma once
#include "okay/VisualScript/NodeGraph.hpp"
#include "okay/Core/ScriptPaths.hpp"
#include "okay/VisualScript/VsRefs.hpp"
#include "okay/Scene/Transform.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "okay/Net/NetworkManager.hpp"
#include "okay/Components/NetworkObject.hpp"
#include "okay/Components/NetworkSync.hpp"
#include "okay/Platform/Steam/Steam.hpp"
#include "okay/Components/AudioSource.hpp"
#include "okay/Physics/Rigidbody2D.hpp"
#include "okay/Physics/Rigidbody3D.hpp"
#include "okay/Physics/Physics2D.hpp"
#include "okay/Math/Vec2.hpp"
#include "okay/Core/Time.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Input/Gestures.hpp"
#include <cmath>
#include <cstdint>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace okay::vs {

/// A shared, lazily-seeded RNG for the Random nodes. Deterministic seed so graph
/// behavior is reproducible across runs (tests, replays); games that want true
/// randomness can drive a seed in via a variable.
inline float VsRandom01() {
    static std::mt19937 rng(0xC0FFEEu);
    static std::uniform_real_distribution<float> dist(0.0f, 1.0f);
    return dist(rng);
}


// ---- Event entry nodes (one exec output) ------------------------------
struct EventNode : VsNode {
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph&, VsContext&) override { return 0; }
};

// ---- Data nodes -------------------------------------------------------
struct ConstNode : VsNode {
    VsValue value;
    explicit ConstNode(VsValue v) : value(std::move(v)) {}
    VsValue Eval(int, NodeGraph&, VsContext&) override { return value; }
};

struct GetVarNode : VsNode {
    std::string name;
    explicit GetVarNode(std::string n) : name(std::move(n)) {}
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override {
        auto it = ctx.variables.find(name);
        return it != ctx.variables.end() ? it->second : VsValue{};
    }
};

struct TimeNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext&) override { return Time::ElapsedTime(); }
};

struct DeltaTimeNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override { return ctx.deltaTime; }
};

struct AxisXNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext&) override { return Input::AxisWASD().x; }
};
struct AxisYNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext&) override { return Input::AxisWASD().y; }
};

struct BinaryOpNode : VsNode {
    enum class Op { Add, Sub, Mul, Div } op;
    explicit BinaryOpNode(Op o) : op(o) {}
    VsValue Eval(int, NodeGraph& g, VsContext& ctx) override {
        float a = In(0, g, ctx).AsFloat();
        float b = In(1, g, ctx).AsFloat();
        switch (op) {
            case Op::Add: return a + b;
            case Op::Sub: return a - b;
            case Op::Mul: return a * b;
            case Op::Div:
                if (b == 0.0f) { g.Error(this, ctx, "divided by zero; the result is 0"); return 0.0f; }
                return a / b;
        }
        return 0.0f;
    }
};

struct CompareNode : VsNode {
    enum class Op { Gt, Lt, Ge, Le, Eq, Ne } op;
    explicit CompareNode(Op o) : op(o) {}
    VsValue Eval(int, NodeGraph& g, VsContext& ctx) override {
        const VsValue av = In(0, g, ctx);
        const VsValue bv = In(1, g, ctx);
        if (av.IsObject() || bv.IsObject()) {
            if (op != Op::Eq && op != Op::Ne) {
                g.Error(this, ctx, "objects can only be compared as the same or not the same");
                return false;
            }
            const bool eq = av.IsObject() && bv.IsObject() && av.AsObjectId() == bv.AsObjectId();
            return op == Op::Eq ? eq : !eq;
        }
        if (av.IsString() || bv.IsString()) {
            const int c = av.AsString().compare(bv.AsString());
            switch (op) {
                case Op::Gt: return c > 0;
                case Op::Lt: return c < 0;
                case Op::Ge: return c >= 0;
                case Op::Le: return c <= 0;
                case Op::Eq: return c == 0;
                case Op::Ne: return c != 0;
            }
        }
        const float a = av.AsFloat();
        const float b = bv.AsFloat();
        switch (op) {
            case Op::Gt: return a > b;
            case Op::Lt: return a < b;
            case Op::Ge: return a >= b;
            case Op::Le: return a <= b;
            case Op::Eq: return a == b;
            case Op::Ne: return a != b;
        }
        return false;
    }
};

// One-input math: Abs, Neg, Sqrt, Sin, Cos, Floor, Round, Sign (trig in radians).
struct UnaryMathNode : VsNode {
    enum class Op { Abs, Neg, Sqrt, Sin, Cos, Floor, Round, Sign } op;
    explicit UnaryMathNode(Op o) : op(o) {}
    VsValue Eval(int, NodeGraph& g, VsContext& ctx) override {
        float a = In(0, g, ctx).AsFloat();
        switch (op) {
            case Op::Abs:   return std::fabs(a);
            case Op::Neg:   return -a;
            case Op::Sqrt:  return a > 0.0f ? std::sqrt(a) : 0.0f;
            case Op::Sin:   return std::sin(a);
            case Op::Cos:   return std::cos(a);
            case Op::Floor: return std::floor(a);
            case Op::Round: return std::round(a);
            case Op::Sign:  return a > 0.0f ? 1.0f : (a < 0.0f ? -1.0f : 0.0f);
        }
        return 0.0f;
    }
};

// Two-input math beyond the basic arithmetic ops: Mod, Min, Max, Pow.
struct MathFnNode : VsNode {
    enum class Op { Mod, Min, Max, Pow } op;
    explicit MathFnNode(Op o) : op(o) {}
    VsValue Eval(int, NodeGraph& g, VsContext& ctx) override {
        float a = In(0, g, ctx).AsFloat();
        float b = In(1, g, ctx).AsFloat();
        switch (op) {
            case Op::Mod:
                if (b == 0.0f) { g.Error(this, ctx, "modulo by zero; the result is 0"); return 0.0f; }
                return std::fmod(a, b);
            case Op::Min: return a < b ? a : b;
            case Op::Max: return a > b ? a : b;
            case Op::Pow: return std::pow(a, b);
        }
        return 0.0f;
    }
};

struct ClampNode : VsNode {   // in0 = value, in1 = lo, in2 = hi
    VsValue Eval(int, NodeGraph& g, VsContext& ctx) override {
        float v = In(0, g, ctx).AsFloat();
        float lo = In(1, g, ctx).AsFloat();
        float hi = In(2, g, ctx).AsFloat();
        if (lo > hi) std::swap(lo, hi);
        return v < lo ? lo : (v > hi ? hi : v);
    }
};

struct LerpNode : VsNode {    // in0 = a, in1 = b, in2 = t (clamped 0..1)
    VsValue Eval(int, NodeGraph& g, VsContext& ctx) override {
        float a = In(0, g, ctx).AsFloat();
        float b = In(1, g, ctx).AsFloat();
        float t = In(2, g, ctx).AsFloat();
        if (t < 0.0f) t = 0.0f; else if (t > 1.0f) t = 1.0f;
        return a + (b - a) * t;
    }
};

struct RandomNode : VsNode {  // uniform 0..1
    VsValue Eval(int, NodeGraph&, VsContext&) override { return VsRandom01(); }
};
struct RandomRangeNode : VsNode {  // in0 = lo, in1 = hi
    VsValue Eval(int, NodeGraph& g, VsContext& ctx) override {
        float lo = In(0, g, ctx).AsFloat();
        float hi = In(1, g, ctx).AsFloat();
        return lo + (hi - lo) * VsRandom01();
    }
};

// Boolean logic: And, Or, Xor (two inputs) and Not (one input).
struct LogicNode : VsNode {
    enum class Op { And, Or, Xor } op;
    explicit LogicNode(Op o) : op(o) {}
    VsValue Eval(int, NodeGraph& g, VsContext& ctx) override {
        bool a = In(0, g, ctx).AsBool();
        bool b = In(1, g, ctx).AsBool();
        switch (op) {
            case Op::And: return a && b;
            case Op::Or:  return a || b;
            case Op::Xor: return a != b;
        }
        return false;
    }
};
struct NotNode : VsNode {
    VsValue Eval(int, NodeGraph& g, VsContext& ctx) override { return !In(0, g, ctx).AsBool(); }
};

// ---- More conditions (data nodes returning a bool) --------------------
// Type-aware equality: compares as text if either side is a string, else
// numerically. Pairs with Branch for "if this == that".
struct EqualsNode : VsNode {
    bool invert;   // NotEquals reuses this with invert = true
    explicit EqualsNode(bool inv) : invert(inv) {}
    VsValue Eval(int, NodeGraph& g, VsContext& ctx) override {
        VsValue a = In(0, g, ctx), b = In(1, g, ctx);
        bool eq;
        if (a.IsObject() && b.IsObject()) eq = a.AsObjectId() == b.AsObjectId();   // the same object
        else if (a.IsObject() || b.IsObject() || a.IsString() || b.IsString()) eq = a.AsString() == b.AsString();   // object vs name
        else eq = a.AsFloat() == b.AsFloat();
        return invert ? !eq : eq;
    }
};

// |a - b| <= epsilon (in2, default 0.001) — float-safe equality.
struct ApproxNode : VsNode {
    VsValue Eval(int, NodeGraph& g, VsContext& ctx) override {
        float a = In(0, g, ctx).AsFloat();
        float b = In(1, g, ctx).AsFloat();
        float eps = In(2, g, ctx, VsValue{0.001f}).AsFloat();
        return std::fabs(a - b) <= eps;
    }
};

// in1 <= in0 <= in2 (range test).
struct BetweenNode : VsNode {
    VsValue Eval(int, NodeGraph& g, VsContext& ctx) override {
        float v = In(0, g, ctx).AsFloat();
        float lo = In(1, g, ctx).AsFloat();
        float hi = In(2, g, ctx).AsFloat();
        if (lo > hi) std::swap(lo, hi);
        return v >= lo && v <= hi;
    }
};

// True with probability p (0..1) — a coin-flip condition for variety.
struct ChanceNode : VsNode {
    float p;
    explicit ChanceNode(float prob) : p(prob) {}
    VsValue Eval(int, NodeGraph&, VsContext&) override { return VsRandom01() < p; }
};

// True if the named blackboard variable has been set.
struct HasVarNode : VsNode {
    std::string name;
    explicit HasVarNode(std::string n) : name(std::move(n)) {}
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override {
        return ctx.variables.find(name) != ctx.variables.end();
    }
};

struct KeyUpNode : VsNode {   // key released this frame
    char key;
    explicit KeyUpNode(char k) : key(k) {}
    VsValue Eval(int, NodeGraph&, VsContext&) override { return Input::GetKeyUp(key); }
};

// Ternary: in0 = condition, in1 = if-true, in2 = if-false. Passes the *value*
// through unchanged (any type), so it works for numbers, strings or vectors.
struct SelectNode : VsNode {
    VsValue Eval(int, NodeGraph& g, VsContext& ctx) override {
        return In(0, g, ctx).AsBool() ? In(1, g, ctx) : In(2, g, ctx);
    }
};

struct ConcatNode : VsNode {  // in0 .. in1 as strings (string building)
    VsValue Eval(int, NodeGraph& g, VsContext& ctx) override {
        return In(0, g, ctx).AsString() + In(1, g, ctx).AsString();
    }
};

struct MakeVec3Node : VsNode {  // in0=x, in1=y, in2=z -> Vec3
    VsValue Eval(int, NodeGraph& g, VsContext& ctx) override {
        return Vec3{In(0, g, ctx).AsFloat(), In(1, g, ctx).AsFloat(), In(2, g, ctx).AsFloat()};
    }
};
struct BreakVec3Node : VsNode {  // in0 = vec -> one component
    int axis;  // 0=x, 1=y, 2=z
    explicit BreakVec3Node(int a) : axis(a) {}
    VsValue Eval(int, NodeGraph& g, VsContext& ctx) override {
        Vec3 v = In(0, g, ctx).AsVec3();
        return axis == 0 ? v.x : (axis == 1 ? v.y : v.z);
    }
};

// Input query data nodes. The key comes from Input::KeyFromName, matching
// OkayScript ("a", "space", "shift", "enter", "up"...).
// "Key right exact" reads the key as a binding does (Input::GetKeyGameExact): W A S D held only because their
// arrow is down do not count, so a block that offers "arrow keys" or "W A S D" can keep them apart.
struct KeyNode : VsNode {
    char key;
    bool exact;
    explicit KeyNode(char k, bool ex = false) : key(k), exact(ex) {}
    VsValue Eval(int, NodeGraph&, VsContext&) override { return exact ? Input::GetKeyGameExact(key) : Input::GetKey(key); }
};
struct KeyDownNode : VsNode {
    char key;
    explicit KeyDownNode(char k) : key(k) {}
    VsValue Eval(int, NodeGraph&, VsContext&) override { return Input::GetKeyDown(key); }
};
struct MouseXNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext&) override { return Input::MousePosition().x; }
};
struct MouseYNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext&) override { return Input::MousePosition().y; }
};
struct GestureSwipeDirectionNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext&) override { return VsValue(Gestures::SwipeDirection()); }
};
struct GesturePinchScaleNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext&) override { return Gestures::PinchScale(); }
};
struct GestureTwistNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext&) override { return Gestures::TwistDegrees(); }
};

// Transform getters (read this object's local position).
struct GetPositionNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override {
        return ctx.transform ? VsValue{ctx.transform->localPosition} : VsValue{Vec3::Zero};
    }
};
struct GetAxisNode : VsNode {   // 0=x, 1=y, 2=z of local position
    int axis;
    explicit GetAxisNode(int a) : axis(a) {}
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override {
        if (!ctx.transform) return 0.0f;
        const Vec3& p = ctx.transform->localPosition;
        return axis == 0 ? p.x : (axis == 1 ? p.y : p.z);
    }
};

// ---- Exec nodes (perform side effects) --------------------------------
struct SetVarNode : VsNode {
    std::string name;
    explicit SetVarNode(std::string n) : name(std::move(n)) {}
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        VsValue v = In(0, g, ctx);
        std::string err;
        // A declared variable keeps its type: a value that doesn't fit is reported and not stored.
        if (!g.CoerceForStore(name, VarScope::Object, v, &err)) {
            g.Error(this, ctx, "Set Var '" + name + "': " + err + "; the variable keeps its value");
            return 0;
        }
        ctx.variables[name] = std::move(v);
        return 0;
    }
};

// Pin 0 is the message (typed or wired, as it always was); pin 1 is an optional
// value of any type. Text only prints the text, Value only prints the value, both
// print "text: value". A graph saved before pin 1 existed has nothing on it, so
// it prints exactly what it did.
struct PrintNode : VsNode {
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        const bool hasText = HasInput(0), hasValue = HasInput(1);
        if (hasText && hasValue)
            Log::Info(In(0, g, ctx).AsString() + ": " + In(1, g, ctx).AsString());
        else if (hasValue) Log::Info(In(1, g, ctx).AsString());
        else Log::Info(In(0, g, ctx).AsString());
        return 0;
    }
};

struct TranslateNode : VsNode {
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        if (ctx.transform)
            ctx.transform->Translate({In(0, g, ctx).AsFloat(),
                                      In(1, g, ctx).AsFloat(), In(2, g, ctx).AsFloat()});
        return 0;
    }
};

struct SetPositionNode : VsNode {
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        if (ctx.transform)
            ctx.transform->localPosition = {In(0, g, ctx).AsFloat(),
                                            In(1, g, ctx).AsFloat(),
                                            HasInput(2) ? In(2, g, ctx).AsFloat() : ctx.transform->localPosition.z};
        return 0;
    }
};

struct RotateNode : VsNode {
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        if (ctx.transform) ctx.transform->Rotate({0, 0, In(0, g, ctx).AsFloat()});
        return 0;
    }
};

struct BranchNode : VsNode {
    int ExecOutCount() const override { return 2; } // 0 = true, 1 = false
    int Exec(NodeGraph& g, VsContext& ctx) override {
        return In(0, g, ctx).AsBool() ? 0 : 1;
    }
};

// Add the data input to a variable in place (a counter / accumulator). Equivalent
// to wiring GetVar -> Add -> SetVar, but one node.
struct AddVarNode : VsNode {
    std::string name;
    explicit AddVarNode(std::string n) : name(std::move(n)) {}
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        VsValue cur;
        if (auto it = ctx.variables.find(name); it != ctx.variables.end()) cur = it->second;
        const VsValue add = In(0, g, ctx);
        // Vectors add component by component; everything else adds as numbers.
        VsValue next = (cur.IsVec3() || add.IsVec3()) ? VsValue(cur.AsVec3() + add.AsVec3())
                                                      : VsValue(cur.AsFloat() + add.AsFloat());
        std::string err;
        if (!g.CoerceForStore(name, VarScope::Object, next, &err)) {
            g.Error(this, ctx, "Add Var '" + name + "': " + err + "; the variable keeps its value");
            return 0;
        }
        ctx.variables[name] = std::move(next);
        return 0;
    }
};

struct SetScaleNode : VsNode {   // in0=x, in1=y, in2=z (defaults to 1)
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        if (ctx.transform)
            ctx.transform->localScale = {In(0, g, ctx, 1.0f).AsFloat(),
                                         In(1, g, ctx, 1.0f).AsFloat(),
                                         In(2, g, ctx, 1.0f).AsFloat()};
        return 0;
    }
};

struct SetRotationNode : VsNode {   // in0 = degrees about Z (absolute)
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        if (ctx.transform)
            ctx.transform->localRotation = Quat::Euler({0.0f, 0.0f, In(0, g, ctx).AsFloat()});
        return 0;
    }
};

/// Defined with the object helpers in NodesExtra.hpp (an object reference or a name).
inline GameObject* VsResolveObject(VsContext& ctx, const VsValue& v);

struct DestroyNode : VsNode {   // remove this object - or the Target (in0) - from the scene
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        GameObject* o = ctx.gameObject;
        if (HasInput(0)) {
            const VsValue t = In(0, g, ctx);
            o = VsResolveObject(ctx, t);
            if (!o) {   // already gone (destroyed twice) or never existed: say so, carry on
                g.Error(this, ctx, t.IsObject() ? std::string("its Target was already destroyed")
                                                : "no object named '" + t.AsString() + "' to destroy");
                return 0;
            }
        }
        if (o && o->scene()) o->scene()->Destroy(o);
        return o == ctx.gameObject ? -1 : 0;   // this object is going: its chain ends here
    }
};

// Fan-out: fire each exec output in order (then stop this chain). Drives the
// downstream chains itself, so it can branch control flow into several paths.
struct SequenceNode : VsNode {
    int count;
    explicit SequenceNode(int c) : count(c < 1 ? 1 : c) {}
    int ExecOutCount() const override { return count; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        for (int i = 0; i < count; ++i) {
            int nx = Next(i);
            if (nx >= 0) g.Run(nx, ctx);
            if (g.Aborted()) break;
        }
        return -1;   // we already ran the outputs
    }
};

// Passes control through only the first time it's reached; afterward it stops the
// chain. Great for one-shot setup inside OnUpdate.
struct OnceNode : VsNode {
    bool fired = false;
    int ExecOutCount() const override { return 1; }
    bool SaveFlow(VsFlowRecord& r) const override { if (!fired) return false; r.b0 = true; return true; }
    void LoadFlow(const VsFlowRecord& r, NodeGraph&) override { fired = r.b0; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        if (In(0, g, ctx, VsValue{false}).AsBool()) { fired = false; return -1; }   // Reset
        if (fired) return -1;
        fired = true;
        return 0;
    }
};

// A self-resetting timer: passes through at most once every `interval` seconds
// (accumulating deltaTime across frames), stopping the chain in between. Ideal
// for "every N seconds" spawners / pulses placed under OnUpdate.
struct TimerNode : VsNode {
    float interval;
    float acc = 0.0f;
    explicit TimerNode(float s) : interval(s > 0.0f ? s : 0.0f) {}
    int ExecOutCount() const override { return 1; }
    bool SaveFlow(VsFlowRecord& r) const override {
        if (acc == 0.0f) return false;
        r.f0 = acc;
        return true;
    }
    void LoadFlow(const VsFlowRecord& r, NodeGraph&) override { acc = r.f0; }
    int Exec(NodeGraph&, VsContext& ctx) override {
        // Zero or negative means "every time". A long frame keeps the leftover,
        // so the next pass is not a full interval late.
        if (!(interval > 0.0f)) return 0;
        acc += ctx.deltaTime;
        if (acc < interval) return -1;
        acc -= interval;
        if (acc > interval * 4.0f) acc = interval * 4.0f;
        return 0;
    }
};

// Alternates between its two exec outputs on each execution (out 0, then 1, ...).
struct FlipFlopNode : VsNode {
    bool state = false;
    int ExecOutCount() const override { return 2; }
    bool SaveFlow(VsFlowRecord& r) const override { if (!state) return false; r.b0 = true; return true; }
    void LoadFlow(const VsFlowRecord& r, NodeGraph&) override { state = r.b0; }
    int Exec(NodeGraph&, VsContext&) override {
        state = !state;
        return state ? 0 : 1;
    }
};

// ---- More instructions (exec nodes) -----------------------------------
// Run the downstream chain `count` times in a row, then continue. Handy for
// spawning N things or repeating an effect.
struct RepeatNode : VsNode {
    int count;
    int left = 0;
    VsLoopLatch latch;
    explicit RepeatNode(int c) : count(c < 0 ? 0 : c) {}
    int ExecOutCount() const override { return 1; }
    void OnSuspendRejected() override { latch.Finish(); }
    bool SaveFlow(VsFlowRecord& r) const override {
        if (!latch.busy) return false;
        latch.Save(r);
        r.i0 = left;
        r.i1 = count;
        return true;
    }
    void LoadFlow(const VsFlowRecord& r, NodeGraph& g) override {
        latch.Load(r, g);
        left = r.i0;
        count = r.i1;
    }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        if (!latch.Begin(g)) return -1;
        if (!g.Resuming()) left = count;
        const int nx = Next(0);
        g.EnterLoop();
        while (left > 0 && nx >= 0 && !g.Aborted()) {
            if (latch.Step(g, ctx, nx) == NodeGraph::kSuspend) { g.LeaveLoop(); return NodeGraph::kSuspend; }
            if (g.TakeLoopSignal() == NodeGraph::kLoopBreak || g.Aborted()) break;
            --left;
        }
        latch.Finish();
        g.LeaveLoop();
        return -1;
    }
};

// Flip a boolean variable (false<->true); creates it as true if unset.
struct ToggleNode : VsNode {
    std::string name;
    explicit ToggleNode(std::string n) : name(std::move(n)) {}
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph&, VsContext& ctx) override {
        bool cur = false;
        if (auto it = ctx.variables.find(name); it != ctx.variables.end()) cur = it->second.AsBool();
        ctx.variables[name] = !cur;
        return 0;
    }
};

struct LogNode : VsNode {   // severity: 0 info (Print covers it), 1 warn, 2 error
    int level;
    explicit LogNode(int lv) : level(lv) {}
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        std::string msg = In(0, g, ctx).AsString();
        if (level >= 2) Log::Error("[vs] ", msg);
        else if (level == 1) Log::Warning("[vs] ", msg);
        else Log::Info("[vs] ", msg);
        return 0;
    }
};

// Instantiate a prefab at this object's position (replicated object creation /
// bullets / pickups, all from the graph).
struct SpawnPrefabNode : VsNode {
    std::string path;
    std::uint64_t spawned = 0;   // the last object this node spawned (its "Object" output)
    explicit SpawnPrefabNode(std::string p) : path(std::move(p)) {}
    int ExecOutCount() const override { return 1; }
    VsValue Eval(int, NodeGraph&, VsContext&) override { return VsValue::Object(spawned); }
    // Spawns at X/Y/Z when any of them is given (wired or typed), else where this object is.
    int Exec(NodeGraph& gr, VsContext& ctx) override {
        spawned = 0;
        if (ctx.gameObject && ctx.gameObject->scene()) {
            const std::string file = SceneSerializer::GameFile(VsBareAsset(path));
            if (!ScriptAssetPathOk(file, "visual script Spawn Prefab")) return 0;
            GameObject* g = SceneSerializer::InstantiateFromFile(*ctx.gameObject->scene(), file);
            if (!g) {
                gr.Error(this, ctx, "couldn't spawn '" + file + "': the prefab file is missing or invalid");
                return 0;
            }
            if (g->transform) {
                Vec3 at = ctx.transform ? ctx.transform->Position() : Vec3{0, 0, 0};
                if (HasInput(0)) at.x = In(0, gr, ctx).AsFloat();
                if (HasInput(1)) at.y = In(1, gr, ctx).AsFloat();
                if (HasInput(2)) at.z = In(2, gr, ctx).AsFloat();
                g->transform->SetPosition(at);
            }
            spawned = g->InstanceId();
        }
        return 0;
    }
};

// A one-shot wait: the first time control reaches it, the chain pauses here
// (other events keep running) and carries on once `seconds` have passed. From
// then on control passes straight through. Reaching it again while it is still
// counting does nothing (no second copy of the chain starts).
struct WaitNode : VsNode {
    float seconds;
    float acc = 0.0f;
    bool  waiting = false, done = false;
    explicit WaitNode(float s) : seconds(s) {}
    int ExecOutCount() const override { return 1; }
    void OnSuspendRejected() override { waiting = false; }
    bool SaveFlow(VsFlowRecord& r) const override {
        if (!waiting && !done) return false;
        r.b0 = waiting; r.b1 = done; r.f0 = acc; r.f1 = seconds;
        return true;
    }
    void LoadFlow(const VsFlowRecord& r, NodeGraph&) override {
        waiting = r.b0; done = r.b1; acc = r.f0;
        if (r.f1 > 0.0f) seconds = r.f1;
    }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        if (done) return 0;
        if (!g.Resuming()) {
            if (waiting) return -1;
            if (!(seconds > 0.0f)) { done = true; return 0; }   // zero, negative, or not a real number
            waiting = true; acc = 0.0f;
            return NodeGraph::kSuspend;
        }
        acc += ctx.deltaTime;
        if (acc < seconds) return NodeGraph::kSuspend;
        waiting = false; done = true;
        return 0;
    }
};

// ---- Multiplayer (NetworkManager) -------------------------------------
// Find the scene's NetworkManager (optionally creating one — used by host/join).
inline NetworkManager* VsNet(VsContext& ctx, bool create = false) {
    if (!ctx.gameObject || !ctx.gameObject->scene()) return nullptr;
    Scene* s = ctx.gameObject->scene();
    NetworkManager* n = s->FindObjectOfType<NetworkManager>();
    if (!n && create) n = NetworkManager::Ensure(*s);
    return n;
}

// The same, for a node that has to do something: with no network session it says so (the flow carries on)
// instead of quietly doing nothing, so a graph that forgot Host / Join shows the problem in Problems.
inline NetworkManager* VsNetOrSay(VsNode* node, NodeGraph& g, VsContext& ctx) {
    NetworkManager* n = VsNet(ctx);
    if (!n) g.Error(node, ctx, "there is no network session in this scene yet: run Host or Join first");
    return n;
}

struct NetConnectedNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override { auto* n = VsNet(ctx); return n && n->IsConnected(); }
};
struct NetIsServerNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override { auto* n = VsNet(ctx); return n && n->IsServer(); }
};
struct NetIsClientNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override { auto* n = VsNet(ctx); return n && n->IsClient(); }
};
struct NetPeersNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override { auto* n = VsNet(ctx); return n ? (float)n->PeerCount() : 0.0f; }
};
struct NetIdNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override { auto* n = VsNet(ctx); return n ? (float)n->LocalId() : 0.0f; }
};
struct NetGetVarNode : VsNode {
    std::string key;
    explicit NetGetVarNode(std::string k) : key(std::move(k)) {}
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override { auto* n = VsNet(ctx); return n ? n->GetVar(key) : std::string{}; }
};

struct NetHostNode : VsNode {
    int port;
    explicit NetHostNode(int p) : port(p) {}
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        if (auto* n = VsNet(ctx, true))
            if (!n->StartServer((std::uint16_t)port)) g.Error(this, ctx, n->LastError());
        return 0;
    }
};
struct NetJoinNode : VsNode {
    std::string host; int port;
    NetJoinNode(std::string h, int p) : host(std::move(h)), port(p) {}
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        if (auto* n = VsNet(ctx, true))
            if (!n->StartClient(host, (std::uint16_t)port)) g.Error(this, ctx, n->LastError());
        return 0;
    }
};
struct NetSendNode : VsNode {
    std::string channel;
    explicit NetSendNode(std::string c) : channel(std::move(c)) {}
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override { if (auto* n = VsNetOrSay(this, g, ctx)) n->Send(channel, In(0, g, ctx).AsString()); return 0; }
};
struct NetSetVarNode : VsNode {
    std::string key;
    explicit NetSetVarNode(std::string k) : key(std::move(k)) {}
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override { if (auto* n = VsNetOrSay(this, g, ctx)) n->SetVar(key, In(0, g, ctx).AsString()); return 0; }
};
struct NetDisconnectNode : VsNode {
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override { if (auto* n = VsNetOrSay(this, g, ctx)) n->Stop(); return 0; }
};
// Broadcast a chat line (in0 = text).
struct NetChatNode : VsNode {
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override { if (auto* n = VsNetOrSay(this, g, ctx)) n->Chat(In(0, g, ctx).AsString()); return 0; }
};
// RPC on this object's NetworkObject (in0 = payload). The name is local to the object.
struct NetObjRpcNode : VsNode {
    std::string name;
    explicit NetObjRpcNode(std::string nm) : name(std::move(nm)) {}
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        if (ctx.gameObject) {
            if (auto* o = ctx.gameObject->GetComponent<NetworkObject>()) o->Rpc(name, In(0, g, ctx).AsString());
            else g.Error(this, ctx, "this object has no Network Object to send the RPC from");
        }
        return 0;
    }
};
// Write this object's SyncVar (in0 = value). Creates nothing: the component must be there,
// otherwise the value still goes out through SetVar under "<netId>.<name>".
struct SyncVarSetNode : VsNode {
    std::string varName;
    explicit SyncVarSetNode(std::string n) : varName(std::move(n)) {}
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        const std::string val = In(0, g, ctx).AsString();
        if (!ctx.gameObject) return 0;
        for (auto* sv : ctx.gameObject->GetComponents<SyncVar>())
            if (sv->name == varName) { sv->Set(val); return 0; }
        if (auto* n = VsNetOrSay(this, g, ctx)) {
            auto* o = ctx.gameObject->GetComponent<NetworkObject>();
            if (!o || o->IsLocallyOwned()) {
                const std::string id = o ? o->Id() : ctx.gameObject->name;
                n->SetVar(id.empty() ? varName : id + "." + varName, val);
            }
        }
        return 0;
    }
};
struct SyncVarGetNode : VsNode {
    std::string varName;
    explicit SyncVarGetNode(std::string n) : varName(std::move(n)) {}
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override {
        if (ctx.gameObject)
            for (auto* sv : ctx.gameObject->GetComponents<SyncVar>())
                if (sv->name == varName) return sv->Get();
        auto* n = VsNet(ctx);
        if (!n || !ctx.gameObject) return std::string{};
        auto* o = ctx.gameObject->GetComponent<NetworkObject>();
        const std::string id = o ? o->Id() : ctx.gameObject->name;
        return n->GetVar(id.empty() ? varName : id + "." + varName);
    }
};
// Fire a named RPC on every other peer (in0 = payload string).
struct NetRpcNode : VsNode {
    std::string name;
    explicit NetRpcNode(std::string nm) : name(std::move(nm)) {}
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override { if (auto* n = VsNetOrSay(this, g, ctx)) n->Rpc(name, In(0, g, ctx).AsString()); return 0; }
};
// Spawn a prefab THIS peer owns + auto-syncs, at this object's position.
struct NetSpawnOwnedNode : VsNode {
    std::string path;
    explicit NetSpawnOwnedNode(std::string p) : path(std::move(p)) {}
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        if (auto* n = VsNetOrSay(this, g, ctx))
            n->SpawnOwned(VsBareAsset(path), ctx.transform ? ctx.transform->localPosition : Vec3::Zero);
        return 0;
    }
};
// Despawn a SpawnOwned object on every peer (in0 = its sync id).
struct NetDespawnNode : VsNode {
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override { if (auto* n = VsNetOrSay(this, g, ctx)) n->Despawn(In(0, g, ctx).AsString()); return 0; }
};
// Mark this peer ready / not ready in the lobby (in0 = bool).
struct NetReadyNode : VsNode {
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override { if (auto* n = VsNetOrSay(this, g, ctx)) n->SetReady(In(0, g, ctx).AsBool()); return 0; }
};
// Host only: start the match for everyone in the room.
struct NetStartMatchNode : VsNode {
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override { if (auto* n = VsNetOrSay(this, g, ctx)) n->StartMatch(); return 0; }
};
// True once the match has started for this peer's room.
struct NetMatchStartedNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override { auto* n = VsNet(ctx); return n && n->MatchStarted(); }
};
// Host only: true when every client in the room is ready.
struct NetAllReadyNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override { auto* n = VsNet(ctx); return n && n->AllReady(); }
};

// ---- The easy layer (NetworkManagerEvents.cpp): players, events, the clock --
// Host if the port is free on this computer, else join the game hosted on it.
struct NetHostOrJoinNode : VsNode {
    int port;
    explicit NetHostOrJoinNode(int p) : port(p) {}
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        if (auto* n = VsNet(ctx, true))
            if (!n->HostOrJoin((std::uint16_t)port)) g.Error(this, ctx, n->LastError());
        return 0;
    }
};
// Host Online: host over the internet through the relay under a short room code (in0, empty = make one up);
// out0 = the room code to give friends.
struct NetHostOnlineNode : VsNode {
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        if (auto* n = VsNet(ctx, true))
            if (!n->HostOnline(In(0, g, ctx).AsString())) g.Error(this, ctx, n->LastError());
        return 0;
    }
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override { auto* n = VsNet(ctx); return n ? n->RoomCode() : std::string(); }
};
// Join By Code: join the online game with room code in0, through the relay.
struct NetJoinCodeNode : VsNode {
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        if (auto* n = VsNet(ctx, true))
            if (!n->JoinCode(In(0, g, ctx).AsString())) g.Error(this, ctx, n->LastError());
        return 0;
    }
};
// Send Network Event <name>: runs "On Network Event <name>" on every player (this one too). in0 = data.
struct NetSendEventNode : VsNode {
    std::string name;
    explicit NetSendEventNode(std::string nm) : name(std::move(nm)) {}
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        if (auto* n = VsNetOrSay(this, g, ctx))
            if (!n->SendEvent(name, In(0, g, ctx).AsString())) g.Error(this, ctx, n->LastError());
        return 0;
    }
};
// Who sent the network event being handled (a player id; 0 = the host).
struct NetEventSenderNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override {
        auto it = ctx.variables.find("event_sender");
        return it != ctx.variables.end() ? it->second : VsValue(0.0f);
    }
};
// Players in the game, this one included.
struct NetPlayerCountNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override { auto* n = VsNet(ctx); return n ? (float)n->Players().size() : 0.0f; }
};
// The id of player number in0 (0 = the first, in id order); -1 past the end.
struct NetPlayerIdAtNode : VsNode {
    VsValue Eval(int, NodeGraph& g, VsContext& ctx) override {
        auto* n = VsNet(ctx);
        if (!n) return -1.0f;
        const auto list = n->Players();
        const float f = In(0, g, ctx).AsFloat();
        const int i = std::isfinite(f) ? (int)f : -1;
        return i >= 0 && i < (int)list.size() ? (float)list[(std::size_t)i].id : -1.0f;
    }
};
// The name of the player with id in0.
struct NetPlayerNameNode : VsNode {
    VsValue Eval(int, NodeGraph& g, VsContext& ctx) override {
        auto* n = VsNet(ctx);
        if (!n) return std::string{};
        const float f = In(0, g, ctx).AsFloat();
        for (const auto& p : n->Players())
            if (std::isfinite(f) && (float)p.id == f) return p.name;
        return std::string{};
    }
};
struct NetLastErrorNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override { auto* n = VsNet(ctx); return n ? n->LastError() : std::string{}; }
};
struct NetTimeNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override { auto* n = VsNet(ctx); return n ? (float)n->NetworkTime() : 0.0f; }
};
struct NetPingNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override { auto* n = VsNet(ctx); return n ? n->RttMs() : 0.0f; }
};
// This object's network id: its Network Sync's (blank = the object's name); "" without one.
inline std::string VsSyncId(const VsContext& ctx) {
    auto* ns = ctx.gameObject ? ctx.gameObject->GetComponent<NetworkSync>() : nullptr;
    return ns ? (ns->netId.empty() ? ctx.gameObject->name : ns->netId) : std::string();
}
// Does this player drive this object now? (True offline or without a Network Sync.)
struct NetIsMineNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override {
        auto* ns = ctx.gameObject ? ctx.gameObject->GetComponent<NetworkSync>() : nullptr;
        return !ns || ns->IsLocallyOwned();
    }
};
// Is this object the local player that this client predicts (authoritative movement)?
struct NetIsPredictedNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override { auto* n = VsNet(ctx); return n && n->Predicted(VsSyncId(ctx)); }
};
// Host: give this object to player in0. A client: ask the host for it.
struct NetGiveOwnershipNode : VsNode {
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        auto* n = VsNetOrSay(this, g, ctx);
        const std::string id = VsSyncId(ctx);
        if (!n) return 0;
        if (id.empty()) { g.Error(this, ctx, "this object is not Networked (it has no Network Sync)"); return 0; }
        if (!n->IsServer()) { n->RequestOwnership(id); return 0; }
        const float who = In(0, g, ctx).AsFloat();
        if (!(who >= 0.0f) || !n->GiveOwnership(id, (std::uint32_t)who)) g.Error(this, ctx, n->LastError());
        return 0;
    }
};
struct NetRequestOwnershipNode : VsNode {
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        auto* n = VsNetOrSay(this, g, ctx);
        const std::string id = VsSyncId(ctx);
        if (n && !id.empty()) n->RequestOwnership(id);
        else if (n) g.Error(this, ctx, "this object is not Networked (it has no Network Sync)");
        return 0;
    }
};
// Who holds this object after a handoff (-1 = never handed: its Network Sync decides).
struct NetOwnerNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override { auto* n = VsNet(ctx); return n ? (float)n->OwnerOf(VsSyncId(ctx)) : -1.0f; }
};
// Simulate Bad Network: in0 latency ms, in1 jitter ms, in2 loss % (all 0 = off). For testing on one PC.
struct NetSimulateNode : VsNode {
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        if (auto* n = VsNet(ctx, true)) {
            n->simulateLatencyMs = In(0, g, ctx).AsFloat();
            n->simulateJitterMs = In(1, g, ctx).AsFloat();
            n->simulateLossPercent = In(2, g, ctx).AsFloat();
        }
        return 0;
    }
};
// Network Stats: out0 ping (ms), out1 loss (%), out2 bytes in / s, out3 bytes out / s.
struct NetStatsNode : VsNode {
    VsValue Eval(int pin, NodeGraph&, VsContext& ctx) override {
        auto* n = VsNet(ctx);
        if (!n) return 0.0f;
        const auto st = n->Stats();
        switch (pin) {
            case 1: return st.lossPercent;
            case 2: return st.bytesInPerSec;
            case 3: return st.bytesOutPerSec;
            default: return st.rttMs;
        }
    }
};

// Show Network Stats: the in-game overlay (ping, loss, bandwidth, players) on (in0 true) or off.
struct NetShowStatsNode : VsNode {
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        if (auto* n = VsNet(ctx, true)) n->showStatsOverlay = In(0, g, ctx).AsBool();
        return 0;
    }
};
// Is Migrating: between the host leaving and the new host taking over (host migration).
struct NetMigratingNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override { auto* n = VsNet(ctx); return n && n->Migrating(); }
};

// ---- Steam ------------------------------------------------------------
struct SteamNameNode : VsNode {
    VsValue Eval(int, NodeGraph&, VsContext&) override { return okay::Steam::Get().UserName(); }
};
struct SteamUnlockedNode : VsNode {
    std::string id;
    explicit SteamUnlockedNode(std::string i) : id(std::move(i)) {}
    VsValue Eval(int, NodeGraph&, VsContext&) override { return okay::Steam::Get().IsAchievementUnlocked(id); }
};
struct SteamGetStatNode : VsNode {
    std::string name;
    explicit SteamGetStatNode(std::string n) : name(std::move(n)) {}
    VsValue Eval(int, NodeGraph&, VsContext&) override { return okay::Steam::Get().GetStat(name); }
};
struct SteamUnlockNode : VsNode {
    std::string id;
    explicit SteamUnlockNode(std::string i) : id(std::move(i)) {}
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph&, VsContext&) override { okay::Steam::Get().UnlockAchievement(id); okay::Steam::Get().StoreStats(); return 0; }
};
struct SteamSetStatNode : VsNode {
    std::string name;
    explicit SteamSetStatNode(std::string n) : name(std::move(n)) {}
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override { okay::Steam::Get().SetStat(name, In(0, g, ctx).AsFloat()); return 0; }
};
struct SteamStoreNode : VsNode {
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph&, VsContext&) override { okay::Steam::Get().StoreStats(); return 0; }
};
struct SteamLeaderboardNode : VsNode {
    std::string board;
    explicit SteamLeaderboardNode(std::string b) : board(std::move(b)) {}
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override { okay::Steam::Get().UploadLeaderboardScore(board, (std::int32_t)In(0, g, ctx).AsFloat()); return 0; }
};

// ---- Audio ------------------------------------------------------------
// Play the AudioSource on this object (sound effects, one-shots).
struct PlaySoundNode : VsNode {
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph&, VsContext& ctx) override {
        if (ctx.gameObject) if (auto* au = ctx.gameObject->GetComponent<AudioSource>()) au->Play();
        return 0;
    }
};

// ---- Physics (sibling Rigidbody2D) ------------------------------------
// Rigidbody nodes: drive this object's Rigidbody2D, or its Rigidbody3D when it
// has no 2D body (in2 = z, optional) — the same graph works in 2D and 3D games.
struct AddForceNode : VsNode {     // in0=x, in1=y, in2=z (continuous force)
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        if (!ctx.gameObject) return 0;
        float x = In(0, g, ctx).AsFloat(), y = In(1, g, ctx).AsFloat();
        if (auto* rb = ctx.gameObject->GetComponent<Rigidbody2D>()) rb->AddForce({x, y});
        else if (auto* r3 = ctx.gameObject->GetComponent<Rigidbody3D>()) r3->AddForce(Vec3{x, y, In(2, g, ctx).AsFloat()});
        return 0;
    }
};
struct AddImpulseNode : VsNode {   // in0=x, in1=y, in2=z (instant kick — jumps/knockback)
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        if (!ctx.gameObject) return 0;
        float x = In(0, g, ctx).AsFloat(), y = In(1, g, ctx).AsFloat();
        if (auto* rb = ctx.gameObject->GetComponent<Rigidbody2D>()) rb->AddImpulse({x, y});
        else if (auto* r3 = ctx.gameObject->GetComponent<Rigidbody3D>()) r3->AddImpulse(Vec3{x, y, In(2, g, ctx).AsFloat()});
        return 0;
    }
};
struct SetVelocityNode : VsNode {  // in0=x, in1=y, in2=z
    int ExecOutCount() const override { return 1; }
    int Exec(NodeGraph& g, VsContext& ctx) override {
        if (!ctx.gameObject) return 0;
        float x = In(0, g, ctx).AsFloat(), y = In(1, g, ctx).AsFloat();
        if (auto* rb = ctx.gameObject->GetComponent<Rigidbody2D>()) rb->velocity = {x, y};
        else if (auto* r3 = ctx.gameObject->GetComponent<Rigidbody3D>()) { r3->velocity = {x, y, In(2, g, ctx).AsFloat()}; r3->WakeUp(); }
        return 0;
    }
};
struct VelAxisNode : VsNode {      // 0=x, 1=y, 2=z of this object's Rigidbody2D / Rigidbody3D velocity
    int axis;
    explicit VelAxisNode(int a) : axis(a) {}
    VsValue Eval(int, NodeGraph&, VsContext& ctx) override {
        if (!ctx.gameObject) return 0.0f;
        if (auto* rb = ctx.gameObject->GetComponent<Rigidbody2D>())
            return axis == 0 ? rb->velocity.x : axis == 1 ? rb->velocity.y : 0.0f;
        if (auto* r3 = ctx.gameObject->GetComponent<Rigidbody3D>())
            return axis == 0 ? r3->velocity.x : axis == 1 ? r3->velocity.y : r3->velocity.z;
        return 0.0f;
    }
};
// Cast a 2D ray (in0=ox, in1=oy, in2=dx, in3=dy [, in4=maxDist]) -> did it hit?
struct RaycastNode : VsNode {
    VsValue Eval(int, NodeGraph& g, VsContext& ctx) override {
        if (!ctx.gameObject || !ctx.gameObject->scene()) return false;
        Vec2 o{In(0, g, ctx).AsFloat(), In(1, g, ctx).AsFloat()};
        Vec2 d{In(2, g, ctx).AsFloat(), In(3, g, ctx).AsFloat()};
        float maxDist = In(4, g, ctx, VsValue{1e9f}).AsFloat();
        return ctx.gameObject->scene()->physics().Raycast(*ctx.gameObject->scene(), o, d, maxDist).hit;
    }
};

// ---- Tween / easing (shape a 0..1 t for smooth motion) ----------------
struct EaseNode : VsNode {
    enum class Mode { In, Out, InOut } mode;
    explicit EaseNode(Mode m) : mode(m) {}
    VsValue Eval(int, NodeGraph& g, VsContext& ctx) override {
        float t = In(0, g, ctx).AsFloat();
        if (t < 0.0f) t = 0.0f; else if (t > 1.0f) t = 1.0f;
        switch (mode) {
            case Mode::In:    return t * t;
            case Mode::Out:   return 1.0f - (1.0f - t) * (1.0f - t);
            case Mode::InOut: return t * t * (3.0f - 2.0f * t);   // smoothstep
        }
        return t;
    }
};

} // namespace okay::vs
#include "okay/VisualScript/NodesExtra.hpp"
namespace okay::vs {

/// Construct a node from its text-format type name and arguments.
/// Returns nullptr (and sets `err`) for an unknown type.
std::unique_ptr<VsNode> MakeNode(const std::string& type,
                                 const std::vector<std::string>& args,
                                 std::string* err);

} // namespace okay::vs
