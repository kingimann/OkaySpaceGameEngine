// Runs a checked program. The checker has already resolved every name and type,
// so this walks the tree doing exactly what each node says; the only failures
// left are things that depend on the running game (a destroyed object, dividing
// by zero, a loop that never ends), and those are reported with their line.
#include "ScriptInternal.hpp"
#include "okay/Scene/Component.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scripting/ScriptDebug.hpp"
#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdio>

namespace okay::script {

std::string ValueToString(const Value& v) {
    struct V {
        std::string operator()(std::monostate) const { return "null"; }
        std::string operator()(bool b) const { return b ? "True" : "False"; }
        std::string operator()(std::int32_t i) const { return std::to_string(i); }
        std::string operator()(float f) const {
            if (std::isnan(f)) return "NaN";   // the same on every platform, not printf's nan / -nan
            if (std::isinf(f)) return f > 0 ? "Infinity" : "-Infinity";
            char buf[48];
            std::snprintf(buf, sizeof(buf), "%.7g", (double)f);
            return buf;
        }
        std::string operator()(const std::string& s) const { return s; }
        std::string operator()(const Vec3& p) const { return "(" + (*this)(p.x) + ", " + (*this)(p.y) + ", " + (*this)(p.z) + ")"; }
        std::string operator()(const ObjRef& r) const {
            if (r.go == 0) return "null";
            GameObject* g = GameObject::FromInstanceId(r.go);
            return g ? g->name : "(destroyed)";
        }
        std::string operator()(const ArrayRef& a) const { return a ? a->typeName : "null"; }
        std::string operator()(const ObjPtr& o) const { return o ? o->className : "null"; }
        std::string operator()(const DictRef& d) const { return d ? d->typeName : "null"; }
        std::string operator()(const FuncRef& f) const { return f ? f->typeName : "null"; }
        std::string operator()(const CellRef& c) const { return c ? std::visit(*this, c->v) : "null"; }
    };
    return std::visit(V{}, v);
}

namespace {
// Dropping the last reference to a long chain (a linked list of 100k nodes)
// would free it one nested destructor per link and overflow the stack, so the
// links are moved onto a list and freed one at a time instead.
bool HoldsRef(const Value& v) {
    return std::holds_alternative<ObjPtr>(v) || std::holds_alternative<ArrayRef>(v) || std::holds_alternative<DictRef>(v);
}
void Take(std::vector<Value>& from, std::vector<Value>& to) { for (Value& x : from) if (HoldsRef(x)) to.push_back(std::move(x)); }
void ReleaseChain(std::vector<Value> pending) {
    while (!pending.empty()) {
        Value v = std::move(pending.back());
        pending.pop_back();
        if (auto* o = std::get_if<ObjPtr>(&v); o && *o && o->use_count() == 1) Take((*o)->fields, pending);
        if (auto* a = std::get_if<ArrayRef>(&v); a && *a && a->use_count() == 1) Take((*a)->items, pending);
        if (auto* d = std::get_if<DictRef>(&v); d && *d && d->use_count() == 1)
            for (auto& kv : (*d)->entries) {
                if (HoldsRef(kv.first)) pending.push_back(std::move(kv.first));
                if (HoldsRef(kv.second)) pending.push_back(std::move(kv.second));
            }
    }   // each v is freed here with nothing left inside it
}
std::vector<Value> Refs(std::vector<Value>& values) { std::vector<Value> r; Take(values, r); return r; }
} // namespace

ScriptObj::~ScriptObj() { ReleaseChain(Refs(fields)); }
ArrayObj::~ArrayObj() { ReleaseChain(Refs(items)); }
DictObj::~DictObj() {
    index.clear();   // its keys are copies; the entries hold the values that matter
    std::vector<Value> r;
    for (auto& kv : entries) {
        if (HoldsRef(kv.first)) r.push_back(std::move(kv.first));
        if (HoldsRef(kv.second)) r.push_back(std::move(kv.second));
    }
    ReleaseChain(std::move(r));
}

bool KeyLess::operator()(const Value& a, const Value& b) const {
    if (a.index() != b.index()) return a.index() < b.index();
    if (auto* r = std::get_if<ObjRef>(&a)) { const ObjRef& s = std::get<ObjRef>(b); return r->go != s.go ? r->go < s.go : r->type < s.type; }
    if (auto* o = std::get_if<ObjPtr>(&a)) return std::less<ScriptObj*>()(o->get(), std::get<ObjPtr>(b).get());
    if (auto* l = std::get_if<ArrayRef>(&a)) return std::less<ArrayObj*>()(l->get(), std::get<ArrayRef>(b).get());
    if (auto* d = std::get_if<DictRef>(&a)) return std::less<DictObj*>()(d->get(), std::get<DictRef>(b).get());
    if (auto* s = std::get_if<std::string>(&a)) return *s < std::get<std::string>(b);
    if (auto* i = std::get_if<std::int32_t>(&a)) return *i < std::get<std::int32_t>(b);
    if (auto* f = std::get_if<float>(&a)) return *f < std::get<float>(b);
    if (auto* t = std::get_if<bool>(&a)) return !*t && std::get<bool>(b);
    return false;   // null
}

namespace {

enum class Flow { Normal, Break, Continue, Return };

// Thrown when a ?. finds null; the chain's NullCond node turns it into null.
struct NullSkip {};

float AsF(const Value& v) {
    if (auto* f = std::get_if<float>(&v)) return *f;
    if (auto* i = std::get_if<std::int32_t>(&v)) return (float)*i;
    return 0.0f;
}
std::int32_t AsI(const Value& v) { if (auto* i = std::get_if<std::int32_t>(&v)) return *i; return (std::int32_t)AsF(v); }
bool AsB(const Value& v) { if (auto* b = std::get_if<bool>(&v)) return *b; return false; }
Vec3 AsV(const Value& v) { if (auto* p = std::get_if<Vec3>(&v)) return *p; return Vec3::Zero; }
ObjRef AsRef(const Value& v) { if (auto* r = std::get_if<ObjRef>(&v)) return *r; return ObjRef{}; }

Value DefaultFor(const Type& t) {
    switch (t.kind) {
        case TK::Bool: return Value{false};
        case TK::Int: case TK::Enum: return Value{std::int32_t{0}};
        case TK::Float: return Value{0.0f};
        case TK::String: return Value{std::string()};
        case TK::Vector3: return Value{Vec3::Zero};
        default: return Value{};
    }
}

// The most items one array can hold, so a bad length is an error instead of
// running out of memory.
constexpr std::int64_t kMaxArrayLength = 1'000'000;

// Wrapping int arithmetic (like C#), done in unsigned to stay well-defined.
std::int32_t Wrap(std::int64_t v) { return (std::int32_t)(std::uint32_t)(std::uint64_t)v; }

// How deeply script calls are nested right now, across every script (a lambda can
// call into the script that made it), so endless recursion stops with an error.
thread_local int g_depth = 0;
constexpr int kMaxDepth = 200;
struct DepthGuard {
    DepthGuard(const std::string& what, SrcLoc loc) {
        if (g_depth >= kMaxDepth) { RuntimeError e(what + " calls itself too deeply (endless recursion?)", loc); e.fatal = true; throw e; }
        ++g_depth;
    }
    ~DepthGuard() { --g_depth; }
};

// A stable merge sort of 0..n-1 by `less`. Unlike std::sort it stays in bounds
// whatever `less` answers (a script's comparison can be inconsistent).
template <typename Less>
std::vector<std::size_t> SafeOrder(std::size_t n, Less less) {
    std::vector<std::size_t> a(n), b(n);
    for (std::size_t i = 0; i < n; ++i) a[i] = i;
    for (std::size_t w = 1; w < n; w *= 2) {
        for (std::size_t lo = 0; lo < n; lo += 2 * w) {
            const std::size_t mid = std::min(lo + w, n), hi = std::min(lo + 2 * w, n);
            std::size_t i = lo, j = mid, k = lo;
            while (i < mid && j < hi) b[k++] = less(a[j], a[i]) ? a[j++] : a[i++];
            while (i < mid) b[k++] = a[i++];
            while (j < hi) b[k++] = a[j++];
        }
        std::swap(a, b);
    }
    return a;
}
std::vector<Value> Reorder(const std::vector<Value>& items, const std::vector<std::size_t>& order) {
    std::vector<Value> out;
    out.reserve(order.size());
    for (std::size_t i : order) out.push_back(items[i]);
    return out;
}

// ---- C# coroutines (ECMA-334 15.15, iterators) ----
// A coroutine is a method returning IEnumerator. Calling it makes this state without running anything;
// StartCoroutine runs it up to its first `yield return`, and the object's ticks resume it when what it
// waits for is over. It runs as an explicit stack of the statements that hold a yield (a block's next
// statement, a loop's phase, a foreach's position), so it can stop in the middle and go on later; any
// statement without a yield inside runs whole, as usual.
struct CoFrame {
    const Stmt* s = nullptr;
    std::size_t pc = 0;                 ///< a block's (or switch section's) next statement; a foreach's next item
    int phase = 0;                      ///< where a loop is: 0 start, then its own steps
    Value coll;                         ///< foreach: the collection (held while looping)
    std::uint32_t version = 0;          ///< foreach: the list's version when the loop began
    const SwitchSection* sec = nullptr; ///< switch: the section running
};
struct WaitObj {
    WaitKind kind = WaitKind::Seconds;
    float seconds = 0.0f;
    FuncRef cond;   ///< WaitUntil / WaitWhile
};
struct CoState {
    int method = -1;
    std::string name;                   ///< the method's name (StopCoroutine("Name"), error messages)
    std::vector<Value> locals;
    std::vector<CoFrame> stack;
    bool started = false, done = false;
    static constexpr int kNextFrame = -1, kChild = 100;
    int wait = kNextFrame;              ///< a WaitKind, kNextFrame (yield return null) or kChild (another coroutine)
    float left = 0.0f;                  ///< seconds still to wait
    FuncRef cond;
    std::shared_ptr<CoState> child;
    std::uint64_t ranFrame = 0;         ///< the frame it last ran in (a yield never resumes in the same frame)
    void Finish() { done = true; stack.clear(); locals.clear(); child.reset(); cond.reset(); }
};
Value MakeNative(std::shared_ptr<void> state, const std::string& name) {
    auto o = std::make_shared<ScriptObj>();
    o->cls = ScriptObj::kNativeCls;
    o->className = name;
    o->native = std::move(state);
    return Value{std::move(o)};
}
std::shared_ptr<CoState> CoOf(const Value& v) {
    auto* o = std::get_if<ObjPtr>(&v);
    if (!o || !*o || (*o)->cls != ScriptObj::kNativeCls || (*o)->className != "IEnumerator") return nullptr;
    return std::static_pointer_cast<CoState>((*o)->native);
}
std::shared_ptr<WaitObj> WaitOf(const Value& v) {
    auto* o = std::get_if<ObjPtr>(&v);
    if (!o || !*o || (*o)->cls != ScriptObj::kNativeCls || (*o)->className == "IEnumerator") return nullptr;
    return std::static_pointer_cast<WaitObj>((*o)->native);
}

// ---- Call frames: stack traces of runtime errors, and the script debugger (okay/Scripting/ScriptDebug.hpp) ----
// Every method, constructor and lambda a script runs pushes a frame here (per thread, across every script, since a
// lambda can call into the script that made it). The debugger reads the frames while a script is stopped; a runtime
// error adds one "Class.Method() line N" per frame it leaves.
struct ExecFrame {
    const Program* prog = nullptr;
    const MethodDecl* method = nullptr;   ///< null for a lambda
    const LambdaDecl* lambda = nullptr;
    int cls = -1;
    std::vector<Value>* locals = nullptr;
    std::vector<Value>* self = nullptr;   ///< the fields of the object it runs for
    ObjPtr thisObj;
    Instance* inst = nullptr;
    int line = 0;
};
thread_local std::vector<ExecFrame> g_frames;
thread_local int g_tryDepth = 0;   ///< try blocks with catches running now (an error inside one may be caught)
struct FrameGuard {
    explicit FrameGuard(ExecFrame f) { g_frames.push_back(std::move(f)); }
    ~FrameGuard() { g_frames.pop_back(); }
    FrameGuard(const FrameGuard&) = delete;
    FrameGuard& operator=(const FrameGuard&) = delete;
};

std::string FrameName(const ExecFrame& f) {
    const std::string cls = f.prog && f.cls >= 0 && f.cls < (int)f.prog->classes.size() ? f.prog->classes[(std::size_t)f.cls].name : std::string();
    if (!f.method) return "lambda" + (cls.empty() ? std::string() : " in " + cls);
    const std::string& n = f.method->name;
    if (f.method->isCtor) return cls + " constructor";
    if (n.rfind("get_", 0) == 0) return cls + "." + n.substr(4) + " (get)";
    if (n.rfind("set_", 0) == 0) return cls + "." + n.substr(4) + " (set)";
    return (cls.empty() ? std::string() : cls + ".") + n + "()";
}

scriptdbg::Variable DescribeVar(const std::string& name, const Value& v0) {
    const Value& v = std::holds_alternative<CellRef>(v0) && std::get<CellRef>(v0) ? std::get<CellRef>(v0)->v : v0;
    scriptdbg::Variable out;
    out.name = name;
    if (std::holds_alternative<std::monostate>(v)) { out.value = "null"; out.type = "null"; return out; }
    if (auto* b = std::get_if<bool>(&v)) { out.value = *b ? "true" : "false"; out.type = "bool"; return out; }
    if (std::holds_alternative<std::int32_t>(v) || std::holds_alternative<float>(v)) { out.value = ValueToString(v); out.type = "number"; return out; }
    if (auto* t = std::get_if<std::string>(&v)) { out.value = "\"" + *t + "\""; out.type = "text"; return out; }
    if (std::holds_alternative<Vec3>(v)) { out.value = ValueToString(v); out.type = "vector"; return out; }
    if (auto* a = std::get_if<ArrayRef>(&v)) {
        out.type = "list";
        out.value = *a ? (*a)->typeName + " [" + std::to_string((*a)->items.size()) + " items]" : "null";
        return out;
    }
    if (auto* d = std::get_if<DictRef>(&v)) { out.type = "map"; out.value = *d ? (*d)->typeName + " [" + std::to_string((*d)->entries.size()) + " items]" : "null"; return out; }
    if (auto* o = std::get_if<ObjPtr>(&v)) { out.type = "object"; out.value = *o ? (*o)->className : "null"; return out; }
    if (auto* f = std::get_if<FuncRef>(&v)) { out.type = "function"; out.value = *f ? (*f)->typeName : "null"; return out; }
    out.type = "object";
    out.value = ValueToString(v);
    return out;
}

// The fields of a script object, with their names (the object's class and its bases).
void ObjectFields(const Program& prog, const ScriptObj& o, std::vector<std::pair<std::string, const Value*>>& out) {
    if (o.cls < 0 || o.cls >= (int)prog.classes.size()) return;
    for (int k = o.cls, guard = 0; k >= 0 && guard < 64; k = prog.classes[(std::size_t)k].baseClass, ++guard) {
        const ClassDecl& c = prog.classes[(std::size_t)k];
        for (std::size_t i = 0; i < c.fields.size(); ++i) {
            const std::size_t g = (std::size_t)c.fieldOffset + i;
            if (!c.fields[i].isStatic && !c.fields[i].isConst && g < o.fields.size() && c.fields[i].name[0] != '<')
                out.emplace_back(c.fields[i].name, &o.fields[g]);
        }
    }
}

/// What the debugger sees of the running script: the frames in g_frames, innermost first.
class ExecTarget : public scriptdbg::IDebugTarget {
public:
    explicit ExecTarget(bool csharp) : cs_(csharp) {}
    const char* Language() const override { return cs_ ? "csharp" : "okayscript"; }
    std::vector<scriptdbg::StackFrame> CallStack() override {
        std::vector<scriptdbg::StackFrame> out;
        for (auto it = g_frames.rbegin(); it != g_frames.rend(); ++it) out.push_back({FrameName(*it), "", it->line});
        return out;
    }
    std::vector<scriptdbg::Variable> Locals(int frame) override {
        std::vector<scriptdbg::Variable> out;
        for (auto& [n, v] : Raw(frame)) out.push_back(DescribeVar(n, *v));
        std::sort(out.begin(), out.end(), [](const scriptdbg::Variable& a, const scriptdbg::Variable& b) { return a.name < b.name; });
        return out;
    }
    std::vector<scriptdbg::Variable> Globals() override {
        std::vector<scriptdbg::Variable> out;
        for (auto& [n, v] : RawGlobals(0)) out.push_back(DescribeVar(n, *v));
        std::sort(out.begin(), out.end(), [](const scriptdbg::Variable& a, const scriptdbg::Variable& b) { return a.name < b.name; });
        return out;
    }
    // A watch: a variable or field name, then .member steps (fields, Length / Count, x / y / z) and [index] steps.
    bool Evaluate(const std::string& expression, int frame, scriptdbg::Variable& out, std::string& error) override {
        std::string ex = expression;
        while (!ex.empty() && std::isspace((unsigned char)ex.back())) ex.pop_back();
        std::size_t i = 0;
        while (i < ex.size() && std::isspace((unsigned char)ex[i])) ++i;
        auto ident = [&]() { std::string n; while (i < ex.size() && (std::isalnum((unsigned char)ex[i]) || ex[i] == '_')) n += ex[i++]; return n; };
        if (i < ex.size() && (std::isdigit((unsigned char)ex[i]) || ex[i] == '-')) {   // a number on its own
            out = scriptdbg::Variable{expression, ex.substr(i), "number"};
            return true;
        }
        std::string first = ident();
        if (first == "this") { if (i < ex.size() && ex[i] == '.') { ++i; first = ident(); } }
        if (first.empty()) { error = "A watch is a variable or a field, like speed or enemy.health"; return false; }
        Value cur;
        bool found = false;
        for (auto& [n, v] : Raw(frame)) if (n == first) { cur = *v; found = true; }
        if (!found) for (auto& [n, v] : RawGlobals(frame)) if (n == first) { cur = *v; found = true; }
        if (!found) { error = "'" + first + "' isn't a variable or a field here"; return false; }
        const Program* prog = FrameAt(frame) ? FrameAt(frame)->prog : nullptr;
        while (i < ex.size()) {
            if (auto* c = std::get_if<CellRef>(&cur)) cur = (*c)->v;
            if (ex[i] == '.') {
                ++i;
                const std::string m = ident();
                if (auto* o = std::get_if<ObjPtr>(&cur); o && *o && prog) {
                    std::vector<std::pair<std::string, const Value*>> fs;
                    ObjectFields(*prog, **o, fs);
                    bool hit = false;
                    for (auto& [n, v] : fs) if (n == m) { cur = *v; hit = true; break; }
                    if (!hit) { error = (*o)->className + " has no field '" + m + "'"; return false; }
                } else if (auto* a = std::get_if<ArrayRef>(&cur); a && *a && (m == "Length" || m == "Count")) {
                    cur = Value{(std::int32_t)(*a)->items.size()};
                } else if (auto* d = std::get_if<DictRef>(&cur); d && *d && m == "Count") {
                    cur = Value{(std::int32_t)(*d)->entries.size()};
                } else if (auto* t = std::get_if<std::string>(&cur); t && m == "Length") {
                    cur = Value{(std::int32_t)t->size()};
                } else if (auto* p = std::get_if<Vec3>(&cur); p && (m == "x" || m == "y" || m == "z")) {
                    cur = Value{m == "x" ? p->x : m == "y" ? p->y : p->z};
                } else { error = "Can't read '" + m + "' here"; return false; }
            } else if (ex[i] == '[') {
                ++i;
                std::string num;
                while (i < ex.size() && std::isdigit((unsigned char)ex[i])) num += ex[i++];
                if (i >= ex.size() || ex[i] != ']' || num.empty()) { error = "Write an index as [3]"; return false; }
                ++i;
                const std::size_t k = (std::size_t)std::stoul(num);
                auto* a = std::get_if<ArrayRef>(&cur);
                if (!a || !*a || k >= (*a)->items.size()) { error = "Index " + num + " is outside the list"; return false; }
                cur = (*a)->items[k];
            } else if (std::isspace((unsigned char)ex[i])) { ++i; }
            else { error = "A watch is a name with .field and [index] steps (no operators)"; return false; }
        }
        out = DescribeVar(expression, cur);
        return true;
    }

private:
    bool cs_;
    static ExecFrame* FrameAt(int frame) {
        if (frame < 0 || frame >= (int)g_frames.size()) return nullptr;
        return &g_frames[g_frames.size() - 1 - (std::size_t)frame];
    }
    static std::vector<std::pair<std::string, const Value*>> Raw(int frame) {
        std::vector<std::pair<std::string, const Value*>> out;
        ExecFrame* f = FrameAt(frame);
        if (!f || !f->locals) return out;
        const std::vector<Value>& L = *f->locals;
        if (f->method) {
            std::vector<std::pair<std::string, int>> pick;   // per name: the latest declaration at or before the line
            for (const MethodDecl::LocalName& n : f->method->localNames) {
                if (n.line > f->line || n.slot < 0 || n.slot >= (int)L.size()) continue;
                bool replaced = false;
                for (auto& p : pick) if (p.first == n.name) { p.second = n.slot; replaced = true; }
                if (!replaced) pick.emplace_back(n.name, n.slot);
            }
            for (auto& [n, slot] : pick) out.emplace_back(n, &L[(std::size_t)slot]);
        } else if (f->lambda) {
            for (std::size_t i = 0; i < f->lambda->params.size() && i < L.size(); ++i) out.emplace_back(f->lambda->params[i].name, &L[i]);
        }
        return out;
    }
    static std::vector<std::pair<std::string, const Value*>> RawGlobals(int frame) {
        std::vector<std::pair<std::string, const Value*>> out;
        ExecFrame* f = FrameAt(frame);
        if (!f || !f->prog) return out;
        if (f->thisObj) ObjectFields(*f->prog, *f->thisObj, out);
        else if (f->inst && f->prog->Component()) {
            const ClassDecl& c = *f->prog->Component();
            std::vector<Value>& fs = f->inst->Fields();
            for (std::size_t i = 0; i < c.fields.size() && i < fs.size(); ++i)
                if (!c.fields[i].isStatic && !c.fields[i].isConst) out.emplace_back(c.fields[i].name, &fs[i]);
        }
        if (f->inst) {
            std::vector<Value>& st = f->inst->Statics();
            for (std::size_t k = 0; k < f->prog->staticFields.size() && k < st.size(); ++k) {
                const auto [c, i] = f->prog->staticFields[k];
                out.emplace_back(f->prog->classes[(std::size_t)c].fields[(std::size_t)i].name, &st[k]);
            }
        }
        return out;
    }
};

// Tell the debugger about an error that may leave the script, and add the frame it leaves to the error's stack.
void NoteError(RuntimeError& e, const Program& prog) {
    if (!g_frames.empty()) e.stack.push_back(FrameName(g_frames.back()) + " line " + std::to_string(g_frames.back().line ? g_frames.back().line : e.loc.line));
    if (e.debuggerSaw || g_tryDepth > 0) return;
    scriptdbg::ScriptDebugger& dbg = scriptdbg::ScriptDebugger::Get();
    if (!dbg.ErrorsActive()) return;
    e.debuggerSaw = true;
    ExecTarget t(prog.CSharp());
    dbg.AtError(t, "", e.loc.line, e.what());
}

class Exec {
public:
    Exec(const Program& p, std::vector<Value>& fields, CallContext& ctx, Instance& inst)
        : prog_(p), self_(&fields), cls_(p.component), ctx_(ctx), inst_(inst), api_(p.api ? *p.api : EngineApi::Get()) {}

    Value CallMethod(int index, std::vector<Value>& args) { return CallMethodIn(cls_, index, args); }

    /// Run method `index` of class `cls` (an ancestor of the object's class, or the class itself) with `args`.
    /// `targs`: a generic method's type arguments (Program::typeArgLists), -1 for none. `outs` (when given) gets the
    /// final values of the parameters, for out / ref.
    Value CallMethodIn(int cls, int index, std::vector<Value>& args, int targs = -1, std::vector<Value>* outs = nullptr) {
        const MethodDecl& m = prog_.classes[(std::size_t)cls].methods[(std::size_t)index];
        if (m.isCoroutine) {   // C#: calling a coroutine makes it; StartCoroutine runs it
            auto co = std::make_shared<CoState>();
            co->method = index;
            co->name = m.name;
            co->locals.resize((std::size_t)std::max(m.localCount, (int)m.params.size()));
            for (std::size_t i = 0; i < m.params.size() && i < args.size(); ++i) co->locals[i] = args[i];
            return MakeNative(std::move(co), "IEnumerator");
        }
        if (!m.body) throw RuntimeError(m.name + "() has no code (it is abstract)", m.loc);
        DepthGuard depth(m.name + "()", m.loc);
        std::vector<Value> frame((std::size_t)std::max(m.localCount, (int)m.params.size()));
        for (std::size_t i = 0; i < m.params.size() && i < args.size(); ++i) frame[i] = args[i];
        for (std::size_t i = args.size(); i < m.params.size(); ++i) if (m.params[i].def) frame[i] = m.params[i].defValue;
        std::vector<Value>* saved = locals_;
        const FuncObj* savedFn = fn_;
        const int savedCls = cls_, savedTargs = methodTargs_;
        locals_ = &frame;
        fn_ = nullptr;
        cls_ = cls;
        methodTargs_ = targs;
        auto restore = [&] { locals_ = saved; fn_ = savedFn; cls_ = savedCls; methodTargs_ = savedTargs; };
        Value ret;
        FrameGuard fg(ExecFrame{&prog_, &m, nullptr, cls, &frame, self_, this_, &inst_, m.loc.line});
        try {
            if (m.isCtor) Construct(m);
            Flow f = Run(*m.body);
            if (f == Flow::Return) ret = std::move(retVal_);
        } catch (RuntimeError& err) { NoteError(err, prog_); restore(); throw; }
        catch (...) { restore(); throw; }
        if (outs) {
            outs->assign(m.params.size(), Value{});
            for (std::size_t i = 0; i < m.params.size(); ++i) {
                const Value& v = frame[i];
                (*outs)[i] = std::holds_alternative<CellRef>(v) ? std::get<CellRef>(v)->v : v;
            }
        }
        restore();
        return ret;
    }

    // Call a lambda value. It runs as code of the object that made it, which may
    // be another script object running the same program.
    Value Invoke(const FuncRef& f, std::vector<Value>& args, SrcLoc loc) {
        if (!f) throw RuntimeError("This function is null", loc, "NullReferenceException");
        if (!f->multi.empty()) return RunFunc(*f, args, loc);
        if (f->alive.expired()) throw RuntimeError("This function belongs to a script that was destroyed", loc);
        if (f->inst != &inst_ || f->prog.get() != &prog_) {
            Exec other(*f->prog, f->inst->Fields(), f->inst->Context(), *f->inst);
            return other.RunFunc(*f, args, loc);
        }
        return RunFunc(*f, args, loc);
    }

    Value EvalStandalone(const Expr& e) { return Eval(e); }

    /// WaitUntil / WaitWhile's condition, now.
    bool Test(const FuncRef& f, SrcLoc loc) { std::vector<Value> none; return AsB(Invoke(f, none, loc)); }

    /// Run coroutine `co` until its next yield (true; co.wait says what it waits for) or its end (false).
    bool Resume(CoState& co) {
        const MethodDecl& m = prog_.classes[(std::size_t)cls_].methods[(std::size_t)co.method];
        std::vector<Value>* saved = locals_;
        const FuncObj* savedFn = fn_;
        locals_ = &co.locals;
        fn_ = nullptr;
        struct Restore { Exec& x; std::vector<Value>* l; const FuncObj* f; ~Restore() { x.locals_ = l; x.fn_ = f; } } restore{*this, saved, savedFn};
        DepthGuard depth(m.name + "()", m.loc);
        FrameGuard fg(ExecFrame{&prog_, &m, nullptr, cls_, &co.locals, self_, this_, &inst_, m.loc.line});
        if (!co.started) { co.started = true; co.stack.push_back(CoFrame{m.body.get()}); }
        while (!co.stack.empty()) {
            const Stmt& s = *co.stack.back().s;
            if (s.yields) AtStatement(s);
            if (!s.yields) {   // runs whole
                co.stack.pop_back();
                const Flow f = Run(s);
                if (f != Flow::Normal && !Unwind(co, f)) return false;
                continue;
            }
            Step(s.loc);
            CoFrame& fr = co.stack.back();
            switch (s.kind) {
                case SK::Block:
                    if (fr.pc < s.body.size()) { const Stmt* next = s.body[fr.pc++].get(); co.stack.push_back(CoFrame{next}); }
                    else co.stack.pop_back();
                    break;
                case SK::If: {
                    co.stack.pop_back();
                    const Stmt* next = AsB(Eval(*s.expr)) ? s.then.get() : s.otherwise.get();
                    if (next) co.stack.push_back(CoFrame{next});
                    break;
                }
                case SK::While:
                    if (AsB(Eval(*s.expr))) co.stack.push_back(CoFrame{s.loopBody.get()});
                    else co.stack.pop_back();
                    break;
                case SK::DoWhile:
                    if (fr.phase == 0 || AsB(Eval(*s.expr))) { fr.phase = 1; co.stack.push_back(CoFrame{s.loopBody.get()}); }
                    else co.stack.pop_back();
                    break;
                case SK::For:
                    if (fr.phase == 0) { fr.phase = 1; if (s.init) Run(*s.init); }
                    else if (fr.phase == 2) { fr.phase = 1; for (auto& st : s.step) Eval(*st); }
                    if (!s.expr || AsB(Eval(*s.expr))) { co.stack.back().phase = 2; co.stack.push_back(CoFrame{s.loopBody.get()}); }
                    else co.stack.pop_back();
                    break;
                case SK::Foreach: {
                    if (fr.phase == 0) {
                        fr.phase = 1;
                        fr.coll = Receiver(*s.expr);
                        if (auto* a = std::get_if<ArrayRef>(&fr.coll)) fr.version = (*a)->version;
                        if (auto* d = std::get_if<DictRef>(&fr.coll)) fr.version = (*d)->version;
                    }
                    const LocalDecl& d = s.locals[0];
                    Value item;
                    bool more = false;
                    if (auto* a = std::get_if<ArrayRef>(&fr.coll)) {
                        if ((*a)->version != fr.version) throw RuntimeError("The " + (*a)->typeName + " was changed during foreach", s.loc, "InvalidOperationException");
                        if (fr.pc < (*a)->items.size()) { item = (*a)->items[fr.pc]; more = true; }
                        if (d.promote) if (auto* n = std::get_if<std::int32_t>(&item)) item = Value{(float)*n};
                    } else if (auto* text = std::get_if<std::string>(&fr.coll)) {
                        if (fr.pc < text->size()) { item = Value{(std::int32_t)(unsigned char)(*text)[fr.pc]}; more = true; }
                    } else if (auto* dict = std::get_if<DictRef>(&fr.coll)) {
                        if ((*dict)->version != fr.version) throw RuntimeError("The " + (*dict)->typeName + " was changed during foreach", s.loc, "InvalidOperationException");
                        if (fr.pc < (*dict)->entries.size()) {
                            auto kv = std::make_shared<ArrayObj>();
                            kv->typeName = prog_.NameOf(d.resolved);
                            kv->items = {(*dict)->entries[fr.pc].first, (*dict)->entries[fr.pc].second};
                            item = Value{std::move(kv)};
                            more = true;
                        }
                    }
                    if (!more) { co.stack.pop_back(); break; }
                    ++fr.pc;
                    (*locals_)[(std::size_t)d.slot] = std::move(item);
                    co.stack.push_back(CoFrame{s.loopBody.get()});
                    break;
                }
                case SK::Switch: {
                    if (fr.phase == 0) {
                        fr.sec = SectionFor(s, Eval(*s.expr));
                        fr.phase = 1;
                    }
                    if (fr.sec && fr.pc < fr.sec->body.size()) { const Stmt* next = fr.sec->body[fr.pc++].get(); co.stack.push_back(CoFrame{next}); }
                    else co.stack.pop_back();
                    break;
                }
                case SK::Yield: {
                    co.stack.pop_back();
                    const Value v = s.expr ? Eval(*s.expr) : Value{};
                    co.wait = CoState::kNextFrame;
                    co.child.reset();
                    co.cond.reset();
                    if (auto w = WaitOf(v)) {
                        co.wait = (int)w->kind;
                        co.left = w->seconds;
                        co.cond = w->cond;
                    } else if (auto child = CoOf(v)) {   // yield return Other() / StartCoroutine(Other()): wait for it to end
                        if (!child->started) inst_.StartCoroutine(v, s.loc);
                        co.wait = CoState::kChild;
                        co.child = std::move(child);
                    }
                    return true;
                }
                case SK::YieldBreak: co.stack.clear(); return false;
                default: co.stack.pop_back(); break;   // (statements without a yield ran whole above)
            }
        }
        return false;
    }

private:
    const Program& prog_;
    // The object the running code belongs to: the component's fields, or a plain
    // class object (`this`) while one of its methods runs.
    std::vector<Value>* self_;
    int cls_;
    ObjPtr this_;
    CallContext& ctx_;
    Instance& inst_;
    const EngineApi& api_;
    std::vector<Value>* locals_ = nullptr;
    const FuncObj* fn_ = nullptr;   ///< the lambda running now (its captures)
    Value retVal_;
    int methodTargs_ = -1;          ///< C#: the running generic method's type arguments (Program::typeArgLists)
    std::vector<Value> caught_;     ///< C#: the exceptions being handled by the catch blocks running now (for throw;)

    Value RunFunc(const FuncObj& f, std::vector<Value>& args, SrcLoc loc) {
        if (!f.multi.empty()) {   // C#: a delegate made with +=: each one in order, the last one's result
            Value last;
            const std::vector<FuncRef> parts = f.multi;   // a copy: a handler may change the delegate
            for (const FuncRef& p : parts) { std::vector<Value> a = args; last = Invoke(p, a, loc); }
            return last;
        }
        if (f.method >= 0) {   // C#: a method used as a delegate, run on the object it was taken from
            std::vector<Value>* self = self_;
            ObjPtr savedThis = this_;
            const int cls = cls_;
            if (f.self) { self_ = &f.self->fields; this_ = f.self; cls_ = f.self->cls; }
            else { self_ = &inst_.Fields(); this_.reset(); }
            Value r;
            try { r = CallMethodIn(f.cls, f.method, args); } catch (...) { self_ = self; this_ = std::move(savedThis); cls_ = cls; throw; }
            self_ = self; this_ = std::move(savedThis); cls_ = cls;
            return r;
        }
        const LambdaDecl& L = *f.decl;
        DepthGuard depth("This lambda", loc);
        std::vector<Value> frame((std::size_t)std::max(L.localCount, (int)L.params.size()));
        for (std::size_t i = 0; i < L.params.size() && i < args.size(); ++i) frame[i] = args[i];
        std::vector<Value>* self = self_;
        std::vector<Value>* locals = locals_;
        const FuncObj* fn = fn_;
        const int cls = cls_;
        ObjPtr savedThis = std::move(this_);
        self_ = f.self ? &f.self->fields : &inst_.Fields();
        cls_ = f.cls;
        this_ = f.self;
        locals_ = &frame;
        fn_ = &f;
        auto restore = [&] { self_ = self; locals_ = locals; fn_ = fn; cls_ = cls; this_ = std::move(savedThis); };
        Value ret;
        FrameGuard fg(ExecFrame{&prog_, nullptr, &L, cls_, &frame, self_, this_, &inst_, loc.line});
        try {
            if (L.value) {
                ret = Eval(*L.value);
                if (L.ret.kind == TK::Void) ret = Value{};
            } else if (Run(*L.body) == Flow::Return) {
                ret = std::move(retVal_);
            }
        } catch (RuntimeError& err) { NoteError(err, prog_); restore(); throw; }
        catch (...) { restore(); throw; }
        restore();
        return ret;
    }
    Value Call1(const FuncRef& f, const Value& x, SrcLoc loc) { std::vector<Value> a{x}; return Invoke(f, a, loc); }

    // A lambda value: what it captures is shared with the code that made it.
    Value MakeLambda(const Expr& e) {
        const LambdaDecl& L = *e.lambda;
        auto f = std::make_shared<FuncObj>();
        f->decl = &L;
        f->prog = inst_.programPtr();
        f->inst = &inst_;
        f->alive = inst_.AliveToken();
        if (L.usesSelf) f->self = this_;
        f->cls = cls_;
        f->typeName = prog_.NameOf(e.type);
        f->captures.reserve(L.captureFrom.size());
        for (int from : L.captureFrom) {
            if (from < 0) { f->captures.push_back(fn_->captures[(std::size_t)(-1 - from)]); continue; }
            Value& slot = (*locals_)[(std::size_t)from];   // the local moves into a cell both share from now on
            if (!std::holds_alternative<CellRef>(slot)) slot = Value{std::make_shared<Cell>(Cell{std::move(slot)})};
            f->captures.push_back(std::get<CellRef>(slot));
        }
        return Value{std::move(f)};
    }

    void Step(SrcLoc loc) {
        if (++inst_.steps > inst_.stepLimit) {
            RuntimeError e("This ran too long and was stopped (an endless loop?)", loc);
            e.fatal = true;
            throw e;
        }
    }

    // The switch section for value `v`: the case that matches, else default, else none.
    static const SwitchSection* SectionFor(const Stmt& s, const Value& v) {
        const SwitchSection* def = nullptr;
        for (const SwitchSection& sec : s.sections) {
            if (sec.isDefault) def = &sec;
            for (const Value& c : sec.values) if (Equal(v, c)) return &sec;
        }
        return def;
    }

    // A break, continue or return from a statement a coroutine ran whole: leave the frames it ends.
    // False when the coroutine is over (a return).
    static bool Unwind(CoState& co, Flow f) {
        if (f == Flow::Return) { co.stack.clear(); return false; }
        while (!co.stack.empty()) {
            CoFrame& fr = co.stack.back();
            const SK k = fr.s->kind;
            const bool loop = k == SK::While || k == SK::DoWhile || k == SK::For || k == SK::Foreach;
            if (f == Flow::Break && (loop || k == SK::Switch)) { co.stack.pop_back(); return true; }
            if (f == Flow::Continue && loop) return true;   // the loop's frame goes on with its next round (For: its steps first)
            co.stack.pop_back();
        }
        return true;
    }

    // The debugger's look at each statement (a breakpoint, a step) and the line a stack trace shows.
    void AtStatement(const Stmt& s) {
        if (s.kind == SK::Block) return;
        if (!g_frames.empty()) g_frames.back().line = s.loc.line;
        scriptdbg::ScriptDebugger& dbg = scriptdbg::ScriptDebugger::Get();
        if (dbg.Active()) { ExecTarget t(prog_.CSharp()); dbg.AtLine(t, "", s.loc.line, (int)g_frames.size()); }
    }

    // C#: an exception as the object a catch gets: the one thrown, or one made for a runtime error
    // (NullReferenceException, DivideByZeroException...) with the error's text as its Message.
    Value ExceptionObject(const RuntimeError& err) {
        if (std::holds_alternative<ObjPtr>(err.thrown)) return err.thrown;
        int ci = err.exType.empty() ? -1 : prog_.ClassByName(err.exType);
        if (ci < 0) ci = prog_.ClassByName("Exception");
        if (ci < 0) return Value{};
        const ClassDecl& k = prog_.classes[(std::size_t)ci];
        auto o = std::make_shared<ScriptObj>();
        o->cls = ci;
        o->className = k.name;
        o->fields.resize((std::size_t)k.fieldCount);
        for (int c = ci, guard = 0; c >= 0 && guard < 64; c = prog_.classes[(std::size_t)c].baseClass, ++guard) {
            const ClassDecl& ck = prog_.classes[(std::size_t)c];
            for (std::size_t i = 0; i < ck.fields.size(); ++i) {
                Value& f = o->fields[(std::size_t)ck.fieldOffset + i];
                f = DefaultFor(ck.fields[i].resolved);
                if (ck.fields[i].name == "Message") f = Value{std::string(err.what())};
                if (ck.fields[i].name == "StackTrace") {
                    std::string st;
                    for (const std::string& line : err.stack) st += (st.empty() ? "" : "\n") + std::string("at ") + line;
                    f = Value{st};
                }
            }
        }
        return Value{std::move(o)};
    }

    // try / catch / finally (ECMA-334 13.11): the first catch whose type fits runs; the finally always runs, also
    // when the try or a catch returns, breaks or throws.
    Flow RunTry(const Stmt& s) {
        Flow f = Flow::Normal;
        auto runFinally = [&] {
            if (!s.otherwise) return;
            Value savedRet = retVal_;   // a return in the try keeps its value
            Run(*s.otherwise);
            retVal_ = std::move(savedRet);
        };
        try {
            struct TryGuard { bool on; TryGuard(bool o) : on(o) { if (on) ++g_tryDepth; } ~TryGuard() { if (on) --g_tryDepth; } } guard(!s.catches.empty());
            f = Run(*s.then);
        } catch (RuntimeError& err) {
            if (err.fatal || s.catches.empty()) { runFinally(); throw; }
            Value ex = ExceptionObject(err);
            const ObjPtr* o = std::get_if<ObjPtr>(&ex);
            const CatchClause* hit = nullptr;
            for (const CatchClause& c : s.catches)
                if (c.cls < 0 || (o && *o && prog_.IsA((*o)->cls, c.cls))) { hit = &c; break; }
            if (!hit) { runFinally(); throw; }
            if (o && *o) {   // the stack it went through, for e.StackTrace
                for (int c = (*o)->cls, g2 = 0; c >= 0 && g2 < 64; c = prog_.classes[(std::size_t)c].baseClass, ++g2) {
                    const ClassDecl& ck = prog_.classes[(std::size_t)c];
                    for (std::size_t i = 0; i < ck.fields.size(); ++i)
                        if (ck.fields[i].name == "StackTrace" && std::holds_alternative<ObjPtr>(err.thrown)) {
                            std::string st;
                            for (const std::string& line : err.stack) st += (st.empty() ? "" : "\n") + std::string("at ") + line;
                            (*o)->fields[(std::size_t)ck.fieldOffset + i] = Value{st};
                        }
                }
            }
            if (hit->slot >= 0) (*locals_)[(std::size_t)hit->slot] = ex;
            caught_.push_back(ex);
            try { f = Run(*hit->body); }
            catch (...) { caught_.pop_back(); runFinally(); throw; }
            caught_.pop_back();
        } catch (...) { runFinally(); throw; }
        runFinally();
        return f;
    }

    // throw expr; / throw; (ECMA-334 13.10)
    [[noreturn]] void RunThrow(const Stmt& s) {
        Value ex;
        if (!s.expr) {
            if (caught_.empty()) throw RuntimeError("throw; only works inside a catch", s.loc);
            ex = caught_.back();
        } else {
            ex = Eval(*s.expr);
        }
        auto* o = std::get_if<ObjPtr>(&ex);
        if (!o || !*o) throw RuntimeError("throw got null instead of an exception", s.loc, "NullReferenceException");
        std::string msg;
        for (int c = (*o)->cls, guard = 0; c >= 0 && c < (int)prog_.classes.size() && guard < 64; c = prog_.classes[(std::size_t)c].baseClass, ++guard) {
            const ClassDecl& ck = prog_.classes[(std::size_t)c];
            for (std::size_t i = 0; i < ck.fields.size(); ++i)
                if (ck.fields[i].name == "Message") msg = ValueToString((*o)->fields[(std::size_t)ck.fieldOffset + i]);
        }
        RuntimeError err((*o)->className + ": " + msg, s.loc, "");
        err.exType = (*o)->className;
        err.thrown = ex;
        throw err;
    }

    Flow Run(const Stmt& s) {
        Step(s.loc);
        AtStatement(s);
        switch (s.kind) {
            case SK::Block:
                for (auto& c : s.body) { Flow f = Run(*c); if (f != Flow::Normal) return f; }
                return Flow::Normal;
            case SK::Expr: Eval(*s.expr); return Flow::Normal;
            case SK::Try: return RunTry(s);
            case SK::Throw: RunThrow(s);
            case SK::Local:
                for (const LocalDecl& d : s.locals)
                    (*locals_)[(std::size_t)d.slot] = d.init ? EvalCopy(*d.init) : DefaultOfType(d.resolved);
                return Flow::Normal;
            case SK::If:
                if (AsB(Eval(*s.expr))) return Run(*s.then);
                return s.otherwise ? Run(*s.otherwise) : Flow::Normal;
            case SK::While:
                while (AsB(Eval(*s.expr))) {
                    Flow f = Run(*s.loopBody);
                    if (f == Flow::Break) break;
                    if (f == Flow::Return) return f;
                    Step(s.loc);
                }
                return Flow::Normal;
            case SK::DoWhile:
                do {
                    Flow f = Run(*s.loopBody);
                    if (f == Flow::Break) break;
                    if (f == Flow::Return) return f;
                    Step(s.loc);
                } while (AsB(Eval(*s.expr)));
                return Flow::Normal;
            case SK::For: {
                if (s.init) Run(*s.init);
                while (!s.expr || AsB(Eval(*s.expr))) {
                    Flow f = Run(*s.loopBody);
                    if (f == Flow::Break) break;
                    if (f == Flow::Return) return f;
                    for (auto& st : s.step) Eval(*st);
                    Step(s.loc);
                }
                return Flow::Normal;
            }
            case SK::Return:
                retVal_ = s.expr ? EvalCopy(*s.expr) : Value{};
                return Flow::Return;
            case SK::Break: return Flow::Break;
            case SK::Continue: return Flow::Continue;
            case SK::Yield: case SK::YieldBreak: return Flow::Normal;   // only in coroutines, which Resume runs
            case SK::Switch: {
                // The checker made sure no section runs into the next one.
                const SwitchSection* hit = SectionFor(s, Eval(*s.expr));
                if (!hit) return Flow::Normal;
                for (auto& st : hit->body) {
                    Flow f = Run(*st);
                    if (f == Flow::Break) return Flow::Normal;
                    if (f != Flow::Normal) return f;
                }
                return Flow::Normal;
            }
            case SK::Foreach: {
                const Value c = Receiver(*s.expr);   // holds the collection while looping
                const LocalDecl& d = s.locals[0];
                if (auto* dict = std::get_if<DictRef>(&c)) return ForeachDict(s, **dict);
                if (auto* text = std::get_if<std::string>(&c)) {   // C#: foreach (char ch in text)
                    for (std::size_t i = 0; i < text->size(); ++i) {
                        (*locals_)[(std::size_t)d.slot] = Value{(std::int32_t)(unsigned char)(*text)[i]};
                        Flow f = Run(*s.loopBody);
                        if (f == Flow::Break) break;
                        if (f == Flow::Return) return f;
                        Step(s.loc);
                    }
                    return Flow::Normal;
                }
                const ArrayRef& arr = std::get<ArrayRef>(c);
                const std::uint32_t version = arr->version;
                for (std::size_t i = 0; i < arr->items.size(); ++i) {
                    if (arr->version != version) throw RuntimeError("The " + arr->typeName + " was changed during foreach", s.loc, "InvalidOperationException");
                    Value item = arr->items[i];
                    if (d.promote) if (auto* n = std::get_if<std::int32_t>(&item)) item = Value{(float)*n};
                    (*locals_)[(std::size_t)d.slot] = std::move(item);
                    Flow f = Run(*s.loopBody);
                    if (f == Flow::Break) break;
                    if (f == Flow::Return) return f;
                    Step(s.loc);
                }
                return Flow::Normal;
            }
        }
        return Flow::Normal;
    }

    // foreach over a dictionary: each entry as a KeyValuePair (key, value).
    Flow ForeachDict(const Stmt& s, DictObj& dict) {
        const LocalDecl& d = s.locals[0];
        const std::string pairName = prog_.NameOf(d.resolved);
        const std::uint32_t version = dict.version;
        for (std::size_t i = 0; i < dict.entries.size(); ++i) {
            if (dict.version != version) throw RuntimeError("The " + dict.typeName + " was changed during foreach", s.loc, "InvalidOperationException");
            auto kv = std::make_shared<ArrayObj>();
            kv->typeName = pairName;
            kv->items = {dict.entries[i].first, dict.entries[i].second};
            (*locals_)[(std::size_t)d.slot] = Value{std::move(kv)};
            Flow f = Run(*s.loopBody);
            if (f == Flow::Break) break;
            if (f == Flow::Return) return f;
            Step(s.loc);
        }
        return Flow::Normal;
    }

    // How a dictionary key reads in a message.
    static std::string KeyText(const Value& k) {
        if (auto* str = std::get_if<std::string>(&k)) return "\"" + *str + "\"";
        return ValueToString(k);
    }
    // The value stored under `key`, or a runtime error naming the key.
    static Value* DictFind(DictObj& d, const Value& key) {
        auto it = d.index.find(key);
        return it == d.index.end() ? nullptr : &d.entries[it->second].second;
    }
    static void DictSet(DictObj& d, const Value& key, Value v) {
        if (Value* slot = DictFind(d, key)) { *slot = std::move(v); return; }
        d.index[key] = d.entries.size();
        d.entries.emplace_back(key, std::move(v));
        ++d.version;
    }
    static bool DictErase(DictObj& d, const Value& key) {
        auto it = d.index.find(key);
        if (it == d.index.end()) return false;
        const std::size_t at = it->second;
        d.index.erase(it);
        d.entries.erase(d.entries.begin() + (std::ptrdiff_t)at);
        for (auto& ix : d.index) if (ix.second > at) --ix.second;
        ++d.version;
        return true;
    }
    static RuntimeError OutsideList(std::int64_t i, const ArrayObj& a, bool isArray, SrcLoc loc) {
        return RuntimeError("Index " + std::to_string(i) + " is outside the " + (isArray ? std::string("array") : a.typeName) +
                            " (length " + std::to_string(a.items.size()) + ")", loc, isArray ? "IndexOutOfRangeException" : "ArgumentOutOfRangeException");
    }

    // An array element or an object's field as a place to read or write: the
    // array and index (or the object) are worked out once, however the place is
    // then used. `keep` holds what `v` points into.
    struct Place { std::shared_ptr<void> keep; Value* v = nullptr; };
    static bool IsPlace(const Expr& e) { return e.kind == EK::Index || e.bind == Bind::ObjField; }
    Place PlaceOf(const Expr& e) {
        if (e.kind == EK::Index) {
            Value a = Receiver(*e.object);
            if (auto* dict = std::get_if<DictRef>(&a)) {   // d[key] must already be there to read it
                const Value key = Eval(*e.lhs);
                Value* v = DictFind(**dict, key);
                if (!v) throw RuntimeError("The key " + KeyText(key) + " isn't in this " + (*dict)->typeName, e.loc, "KeyNotFoundException");
                return {std::move(*dict), v};
            }
            const std::int32_t i = AsI(Eval(*e.lhs));
            ArrayRef arr = std::get<ArrayRef>(a);
            if (i < 0 || (std::size_t)i >= arr->items.size()) throw OutsideList(i, *arr, e.object->type.kind == TK::Array, e.loc);
            Value* v = &arr->items[(std::size_t)i];
            return {std::move(arr), v};
        }
        ObjPtr o = std::get<ObjPtr>(Receiver(*e.object, e.nullCond));
        Value* v = &o->fields[(std::size_t)e.slot];
        return {std::move(o), v};
    }

    Value CollCall(const Expr& e) {
        Value c = Receiver(*e.object, e.nullCond);
        std::vector<Value> a;
        for (auto& x : e.args) a.push_back(Eval(*x));
        const CollOp op = (CollOp)e.member;
        if (auto* dp = std::get_if<DictRef>(&c)) {
            DictObj& d = **dp;
            switch (op) {
                case CollOp::DictAdd:
                    if (DictFind(d, a[0])) throw RuntimeError("The key " + KeyText(a[0]) + " is already in this " + d.typeName, e.loc, "ArgumentException");
                    DictSet(d, a[0], a[1]);
                    return Value{};
                case CollOp::DictTryAdd:
                    if (DictFind(d, a[0])) return Value{false};
                    DictSet(d, a[0], a[1]);
                    return Value{true};
                case CollOp::DictRemove: return Value{DictErase(d, a[0])};
                case CollOp::DictContainsKey: return Value{DictFind(d, a[0]) != nullptr};
                case CollOp::DictContainsValue:
                    for (auto& kv : d.entries) if (Equal(kv.second, a[0])) return Value{true};
                    return Value{false};
                case CollOp::DictClear:
                    if (!d.entries.empty()) ++d.version;
                    d.entries.clear(); d.index.clear();
                    return Value{};
                case CollOp::DictGetValueOrDefault: {
                    if (Value* v = DictFind(d, a[0])) return *v;
                    return a.size() > 1 ? a[1] : DefaultFor(prog_.generics[(std::size_t)e.object->type.id].b);
                }
                default: return Value{};
            }
        }
        ArrayObj& l = *std::get<ArrayRef>(c);
        if (op >= CollOp::Where) return Linq(e, l, a);
        auto find = [&](const Value& v) -> std::int64_t {
            for (std::size_t i = 0; i < l.items.size(); ++i) if (Equal(l.items[i], v)) return (std::int64_t)i;
            return -1;
        };
        switch (op) {
            case CollOp::ListAdd: l.items.push_back(a[0]); ++l.version; return Value{};
            case CollOp::ListAddRange: {
                const std::vector<Value> more = std::get<ArrayRef>(a[0])->items;   // a copy: xs.AddRange(xs) doubles it
                l.items.insert(l.items.end(), more.begin(), more.end());
                ++l.version;
                return Value{};
            }
            case CollOp::ListInsert: {
                const std::int32_t i = AsI(a[0]);
                if (i < 0 || (std::size_t)i > l.items.size()) throw OutsideList(i, l, false, e.loc);
                l.items.insert(l.items.begin() + i, a[1]);
                ++l.version;
                return Value{};
            }
            case CollOp::ListRemove: {
                const std::int64_t i = find(a[0]);
                if (i < 0) return Value{false};
                l.items.erase(l.items.begin() + (std::ptrdiff_t)i);
                ++l.version;
                return Value{true};
            }
            case CollOp::ListRemoveAt: {
                const std::int32_t i = AsI(a[0]);
                if (i < 0 || (std::size_t)i >= l.items.size()) throw OutsideList(i, l, false, e.loc);
                l.items.erase(l.items.begin() + i);
                ++l.version;
                return Value{};
            }
            case CollOp::ListClear:
                if (!l.items.empty()) ++l.version;
                l.items.clear();
                return Value{};
            case CollOp::ListContains: return Value{find(a[0]) >= 0};
            case CollOp::ListIndexOf: return Value{(std::int32_t)find(a[0])};
            case CollOp::ListSort:   // numbers, text or enums (the checker allows nothing else)
                l.items = Reorder(l.items, SafeOrder(l.items.size(), [&](std::size_t i, std::size_t j) { return KeyCompare(l.items[i], l.items[j]) < 0; }));
                ++l.version;
                return Value{};
            case CollOp::ListReverse: std::reverse(l.items.begin(), l.items.end()); ++l.version; return Value{};
            case CollOp::ListToArray: {
                auto out = std::make_shared<ArrayObj>();
                out->typeName = prog_.NameOf(e.type);
                out->items = l.items;
                return Value{std::move(out)};
            }
            default: return Value{};
        }
    }

    // Sorting order of numbers, text and enums; NaN comes first, as in C#.
    static int KeyCompare(const Value& x, const Value& y) {
        if (auto* s = std::get_if<std::string>(&x)) { const std::string& t = std::get<std::string>(y); return *s < t ? -1 : t < *s ? 1 : 0; }
        if (std::holds_alternative<std::int32_t>(x) && std::holds_alternative<std::int32_t>(y)) {
            const std::int32_t a = std::get<std::int32_t>(x), b = std::get<std::int32_t>(y);
            return a < b ? -1 : b < a ? 1 : 0;
        }
        const float a = AsF(x), b = AsF(y);
        if (std::isnan(a) || std::isnan(b)) return std::isnan(a) ? (std::isnan(b) ? 0 : -1) : 1;
        return a < b ? -1 : b < a ? 1 : 0;
    }

    // The LINQ-style methods and the List methods that take a lambda. They work on
    // a copy of the items, so a lambda that changes the list can't upset them.
    Value Linq(const Expr& e, ArrayObj& l, std::vector<Value>& a) {
        const CollOp op = (CollOp)e.member;
        const std::vector<Value> items = l.items;
        FuncRef fn;
        if (!a.empty()) {
            if (auto* f = std::get_if<FuncRef>(&a[0])) fn = *f;
            else throw RuntimeError("The function given to " + e.name + "() is null", e.args[0]->loc);
        }
        auto test = [&](const Value& x) { return AsB(Call1(fn, x, e.loc)); };
        auto newList = [&](std::vector<Value> v) {
            auto out = std::make_shared<ArrayObj>();
            out->typeName = prog_.NameOf(e.type);
            out->items = std::move(v);
            return Value{std::move(out)};
        };
        const Type& ct = e.object->type;
        const Type elem = ct.kind == TK::List ? prog_.generics[(std::size_t)ct.id].a : prog_.arrays[(std::size_t)ct.id];
        switch (op) {
            case CollOp::Where: case CollOp::FindAll: {
                std::vector<Value> out;
                for (const Value& x : items) if (test(x)) out.push_back(x);
                return newList(std::move(out));
            }
            case CollOp::Select: {
                std::vector<Value> out;
                out.reserve(items.size());
                for (const Value& x : items) out.push_back(Call1(fn, x, e.loc));
                return newList(std::move(out));
            }
            case CollOp::OrderBy: case CollOp::OrderByDescending: {
                std::vector<Value> keys;
                keys.reserve(items.size());
                for (const Value& x : items) keys.push_back(Call1(fn, x, e.loc));
                const bool desc = op == CollOp::OrderByDescending;
                return newList(Reorder(items, SafeOrder(items.size(), [&](std::size_t i, std::size_t j) {
                    const int c = KeyCompare(keys[i], keys[j]);
                    return desc ? c > 0 : c < 0;
                })));
            }
            case CollOp::First: case CollOp::FirstOrDefault: case CollOp::Last: case CollOp::LastOrDefault: {
                const bool last = op == CollOp::Last || op == CollOp::LastOrDefault;
                for (std::size_t k = 0; k < items.size(); ++k) {
                    const Value& x = items[last ? items.size() - 1 - k : k];
                    if (!fn || test(x)) return x;
                }
                if (op == CollOp::FirstOrDefault || op == CollOp::LastOrDefault) return DefaultFor(elem);
                throw RuntimeError(std::string(last ? "Last()" : "First()") + " found nothing" + (fn ? " that matches" : "") + " in this " + l.typeName, e.loc, "InvalidOperationException");
            }
            case CollOp::Any:
                for (const Value& x : items) if (!fn || test(x)) return Value{true};
                return Value{false};
            case CollOp::All:
                for (const Value& x : items) if (!test(x)) return Value{false};
                return Value{true};
            case CollOp::Count: {
                if (!fn) return Value{(std::int32_t)items.size()};
                std::int32_t n = 0;
                for (const Value& x : items) if (test(x)) ++n;
                return Value{n};
            }
            case CollOp::Sum: case CollOp::Min: case CollOp::Max: case CollOp::Average: {
                std::vector<Value> v;
                if (fn) for (const Value& x : items) v.push_back(Call1(fn, x, e.loc));
                else v = items;
                const char* name = op == CollOp::Sum ? "Sum()" : op == CollOp::Min ? "Min()" : op == CollOp::Max ? "Max()" : "Average()";
                if (v.empty() && op != CollOp::Sum) throw RuntimeError(std::string(name) + " of an empty " + l.typeName, e.loc);
                const bool ints = e.type.kind == TK::Int;
                if (op == CollOp::Min || op == CollOp::Max) {
                    std::size_t best = 0;
                    for (std::size_t i = 1; i < v.size(); ++i) {
                        const int c = KeyCompare(v[i], v[best]);
                        if (op == CollOp::Min ? c < 0 : c > 0) best = i;
                    }
                    return ints ? Value{AsI(v[best])} : Value{AsF(v[best])};
                }
                if (ints && op == CollOp::Sum) {   // like C#: a sum too big for an int is an error, not a wrong number
                    std::int64_t sum = 0;
                    for (const Value& x : v) {
                        sum += AsI(x);
                        if (sum > INT32_MAX || sum < INT32_MIN) throw RuntimeError("Sum() is too big for an int", e.loc);
                    }
                    return Value{(std::int32_t)sum};
                }
                double sum = 0;
                for (const Value& x : v) sum += std::holds_alternative<std::int32_t>(x) ? (double)std::get<std::int32_t>(x) : (double)AsF(x);
                if (op == CollOp::Average) sum /= (double)v.size();
                return Value{(float)sum};
            }
            case CollOp::ToList: return newList(items);
            case CollOp::Find:
                for (const Value& x : items) if (test(x)) return x;
                return DefaultFor(elem);
            case CollOp::FindIndex:
                for (std::size_t i = 0; i < items.size(); ++i) if (test(items[i])) return Value{(std::int32_t)i};
                return Value{std::int32_t{-1}};
            case CollOp::RemoveAll: {
                std::vector<Value> keep;
                for (const Value& x : items) if (!test(x)) keep.push_back(x);
                const std::int32_t removed = (std::int32_t)(items.size() - keep.size());
                if (removed > 0) { l.items = std::move(keep); ++l.version; }
                return Value{removed};
            }
            case CollOp::ForEach:
                for (const Value& x : items) Call1(fn, x, e.loc);
                return Value{};
            case CollOp::SortBy: {
                l.items = Reorder(items, SafeOrder(items.size(), [&](std::size_t i, std::size_t j) {
                    std::vector<Value> xy{items[i], items[j]};
                    return AsI(Invoke(fn, xy, e.loc)) < 0;
                }));
                ++l.version;
                return Value{};
            }
            default: return Value{};
        }
    }

    // Run `f` as code of object `o` (its fields, its class, `this`).
    template <typename F>
    Value As(const ObjPtr& o, F&& f) {
        std::vector<Value>* self = self_;
        const int cls = cls_;
        ObjPtr saved = std::move(this_);
        self_ = &o->fields; cls_ = o->cls; this_ = o;
        auto restore = [&] { self_ = self; cls_ = cls; this_ = std::move(saved); };
        Value v;
        try { v = f(); } catch (...) { restore(); throw; }
        restore();
        return v;
    }

    // C#: a constructor first runs the one it names (: base(...) / : this(...)), or the base class's constructor
    // without values (ECMA-334 15.11.2), then its own code.
    void Construct(const MethodDecl& m) {
        if (m.ctorTarget >= 0) {
            std::vector<Value> a;
            a.reserve(m.ctorArgs.size());
            for (auto& x : m.ctorArgs) a.push_back(EvalCopy(*x));
            CallMethodIn(m.ctorTargetCls, m.ctorTarget, a);
            return;
        }
        if (prog_.CSharp()) BaseDefaultCtor(prog_.classes[(std::size_t)cls_].baseClass);
    }
    // The constructor without values of class `k` (or of its nearest base that has constructors).
    void BaseDefaultCtor(int k) {
        for (int guard = 0; k >= 0 && guard < 64; k = prog_.classes[(std::size_t)k].baseClass, ++guard) {
            const ClassDecl& c = prog_.classes[(std::size_t)k];
            bool any = false;
            for (std::size_t i = 0; i < c.methods.size(); ++i) {
                if (!c.methods[i].isCtor) continue;
                any = true;
                bool none = true;
                for (auto& p : c.methods[i].params) if (!p.def) none = false;
                if (none) { std::vector<Value> a; CallMethodIn(k, (int)i, a); return; }
            }
            if (any) return;   // (the checker made sure a derived constructor names one)
        }
    }

public:
    /// C#: the value a variable of type `t` starts with: 0, false, "", a new struct of zeros, null; a type parameter
    /// becomes what the object or the generic method was made with.
    Value DefaultOfType(const Type& t, int depth = 0) {
        if (t.kind == TK::TypeParam && t.id >= 0 && t.id < (int)prog_.typeParams.size() && depth < 16) {
            const Program::TypeParamInfo& p = prog_.typeParams[(std::size_t)t.id];
            const int list = p.ownerMethod < 0 ? (this_ ? this_->targs : -1) : methodTargs_;
            if (list >= 0 && list < (int)prog_.typeArgLists.size() && p.position < (int)prog_.typeArgLists[(std::size_t)list].size())
                return DefaultOfType(prog_.typeArgLists[(std::size_t)list][(std::size_t)p.position], depth + 1);
            return Value{};
        }
        if (t.kind == TK::Char) return Value{std::int32_t{0}};
        if (t.kind == TK::String && prog_.CSharp()) return Value{std::string()};
        if (t.kind == TK::Class && t.id >= 0 && t.id < (int)prog_.classes.size() && prog_.classes[(std::size_t)t.id].isStruct && depth < 16) {
            const ClassDecl& k = prog_.classes[(std::size_t)t.id];
            auto o = std::make_shared<ScriptObj>();
            o->cls = t.id;
            o->className = prog_.NameOf(t);
            o->targs = t.args;
            o->fields.resize((std::size_t)k.fieldCount);
            for (std::size_t i = 0; i < k.fields.size(); ++i)
                if (!k.fields[i].isStatic && !k.fields[i].isConst) o->fields[(std::size_t)k.fieldOffset + i] = DefaultOfType(k.fields[i].resolved, depth + 1);
            return Value{std::move(o)};
        }
        return DefaultFor(t);
    }
    /// C#: a struct is a value: storing it stores a copy (its struct fields copied too).
    Value CopyStruct(const Value& v, int depth = 0) {
        auto* o = std::get_if<ObjPtr>(&v);
        if (!o || !*o || (*o)->cls < 0 || (*o)->cls >= (int)prog_.classes.size() || !prog_.classes[(std::size_t)(*o)->cls].isStruct || depth > 32) return v;
        auto c = std::make_shared<ScriptObj>(**o);
        for (Value& f : c->fields) f = CopyStruct(f, depth + 1);
        return Value{std::move(c)};
    }
private:
    Value EvalCopy(const Expr& e) { return prog_.CSharp() ? CopyStruct(Eval(e)) : Eval(e); }

    // new Node(...): fields at their defaults, then their starting values, then the constructor.
    Value NewObject(const Expr& e) {
        if (prog_.CSharp()) return NewObjectCs(e);
        std::vector<Value> args;
        args.reserve(e.args.size());
        for (auto& a : e.args) args.push_back(Eval(*a));
        const ClassDecl& k = prog_.classes[(std::size_t)e.slot];
        // A field that starts as `new` of its own class would recurse in here forever.
        if (g_depth >= kMaxDepth) throw RuntimeError("Making a " + k.name + " makes more objects without end (a field that starts as new " + k.name + "?)", e.loc);
        DepthGuard depth(k.name, e.loc);
        auto o = std::make_shared<ScriptObj>();
        o->cls = e.slot;
        o->className = k.name;
        o->fields.reserve(k.fields.size());
        for (const FieldDecl& f : k.fields) o->fields.push_back(DefaultFor(f.resolved));
        As(o, [&] {
            for (std::size_t i = 0; i < k.fields.size(); ++i)
                if (k.fields[i].init) o->fields[i] = Eval(*k.fields[i].init);
            if (e.member >= 0) CallMethod(e.member, args);
            return Value{};
        });
        return Value{std::move(o)};
    }

    // C#: the fields of every class in the chain at their defaults, then their starting values (the base's first),
    // then the constructor (which runs its base's first).
    Value NewObjectCs(const Expr& e) {
        std::vector<Value> args;
        args.reserve(e.args.size());
        for (auto& a : e.args) args.push_back(EvalCopy(*a));
        const ClassDecl& k = prog_.classes[(std::size_t)e.slot];
        if (g_depth >= kMaxDepth) { RuntimeError err("Making a " + k.name + " makes more objects without end (a field that starts as new " + k.name + "?)", e.loc); err.fatal = true; throw err; }
        DepthGuard depth(k.name, e.loc);
        auto o = std::make_shared<ScriptObj>();
        o->cls = e.slot;
        o->className = prog_.NameOf(e.type);
        o->targs = e.type.args;
        o->fields.resize((std::size_t)k.fieldCount);
        std::vector<int> chain;
        for (int c = e.slot, guard = 0; c >= 0 && guard < 64; c = prog_.classes[(std::size_t)c].baseClass, ++guard) chain.push_back(c);
        std::reverse(chain.begin(), chain.end());
        As(o, [&] {
            for (int c : chain) {
                const ClassDecl& ck = prog_.classes[(std::size_t)c];
                for (std::size_t i = 0; i < ck.fields.size(); ++i)
                    if (!ck.fields[i].isStatic && !ck.fields[i].isConst) o->fields[(std::size_t)ck.fieldOffset + i] = DefaultOfType(ck.fields[i].resolved);
            }
            const int saved = cls_;
            for (int c : chain) {
                const ClassDecl& ck = prog_.classes[(std::size_t)c];
                cls_ = c;
                for (std::size_t i = 0; i < ck.fields.size(); ++i)
                    if (ck.fields[i].init && !ck.fields[i].isStatic && !ck.fields[i].isConst) o->fields[(std::size_t)ck.fieldOffset + i] = EvalCopy(*ck.fields[i].init);
            }
            cls_ = saved;
            if (e.member >= 0) CallMethodIn(e.slot, e.member, args);
            else BaseDefaultCtor(e.slot);
            return Value{};
        });
        return Value{std::move(o)};
    }

    Value MakeArray(const Expr& e) {
        auto arr = std::make_shared<ArrayObj>();
        arr->typeName = prog_.NameOf(e.type);
        const Type& elem = prog_.arrays[(std::size_t)e.type.id];
        std::int64_t n = (std::int64_t)e.args.size();
        if (e.kind == EK::NewArray && e.lhs) {
            n = AsI(Eval(*e.lhs));
            if (n < 0) throw RuntimeError("An array can't have a negative length (" + std::to_string(n) + ")", e.loc);
            if (n > kMaxArrayLength)
                throw RuntimeError("An array of " + std::to_string(n) + " items is too big (the most is " + std::to_string(kMaxArrayLength) + ")", e.loc);
        }
        arr->items.reserve((std::size_t)n);
        for (auto& a : e.args) arr->items.push_back(Eval(*a));
        while ((std::int64_t)arr->items.size() < n) arr->items.push_back(DefaultFor(elem));
        return Value{std::move(arr)};
    }

    // C#: which method an object of class `dyn` runs for method `index` of class `owner`: its override, when the
    // method is virtual, abstract or an interface's. {-1, -1} when an interface's property is a plain field there.
    std::pair<int, int> Dispatch(int dyn, int owner, int index) const {
        const MethodDecl& m = prog_.classes[(std::size_t)owner].methods[(std::size_t)index];
        const bool virt = m.isVirtual || m.isOverride || m.isAbstract || prog_.classes[(std::size_t)owner].isInterface;
        if (!virt || m.vkey.empty() || dyn < 0 || dyn >= (int)prog_.vtables.size()) return {owner, index};
        auto it = prog_.vtables[(std::size_t)dyn].find(m.vkey);
        if (it == prog_.vtables[(std::size_t)dyn].end()) return {-1, -1};
        return it->second;
    }
    // The global field index of `name` in an object of class `cls`, or -1.
    int FieldNamed(int cls, const std::string& name) const {
        for (int k = cls, guard = 0; k >= 0 && guard < 64; k = prog_.classes[(std::size_t)k].baseClass, ++guard) {
            const ClassDecl& c = prog_.classes[(std::size_t)k];
            for (std::size_t i = 0; i < c.fields.size(); ++i) if (c.fields[i].name == name) return c.fieldOffset + (int)i;
        }
        return -1;
    }
    // Call method `index` of class `owner` on object `o` (its override when it is virtual).
    Value CallOn(const ObjPtr& o, int owner, int index, std::vector<Value>& args, bool noVirtual, int targs, std::vector<Value>* outs, SrcLoc loc) {
        auto [c, m] = noVirtual ? std::pair<int, int>{owner, index} : Dispatch(o->cls, owner, index);
        if (c < 0) {   // an interface property that the object's class has as a plain field
            const std::string& n = prog_.classes[(std::size_t)owner].methods[(std::size_t)index].name;
            const int fi = FieldNamed(o->cls, n.substr(4));
            if (fi < 0) throw RuntimeError(o->className + " has no " + n.substr(4), loc);
            if (n[0] == 'g') return o->fields[(std::size_t)fi];
            o->fields[(std::size_t)fi] = args.empty() ? Value{} : args[0];
            return Value{};
        }
        return As(o, [&] { return CallMethodIn(c, m, args, targs, outs); });
    }
    // The arguments of a call (structs copied); out / ref values are written back by StoreOuts.
    std::vector<Value> Args(const Expr& e) {
        std::vector<Value> args;
        args.reserve(e.args.size());
        for (auto& a : e.args) args.push_back(EvalCopy(*a));
        return args;
    }
    void StoreOuts(const Expr& e, const std::vector<Value>& outs) {
        for (std::size_t i = 0; i < e.args.size() && i < outs.size(); ++i)
            if (e.args[i]->isOut || e.args[i]->isRef) Store(*e.args[i], outs[i]);
    }
    static bool HasOutArgs(const Expr& e) { for (auto& a : e.args) if (a->isOut || a->isRef) return true; return false; }

    // C#: a value as text: a char as its letter, a class object through its ToString() override (else its class name).
    Value TextOf(const Value& v, const Type& t) {
        if (auto* s = std::get_if<std::string>(&v)) return Value{*s};
        if (t.kind == TK::Char) if (auto* i = std::get_if<std::int32_t>(&v)) return Value{CharText(*i)};
        if (auto* o = std::get_if<ObjPtr>(&v); o && *o && (*o)->cls >= 0 && (*o)->cls < (int)prog_.vtables.size()) {
            auto it = prog_.vtables[(std::size_t)(*o)->cls].find("ToString/0");
            if (it != prog_.vtables[(std::size_t)(*o)->cls].end()) {
                std::vector<Value> none;
                return Value{ValueToString(As(*o, [&] { return CallMethodIn(it->second.first, it->second.second, none); }))};
            }
        }
        return Value{ValueToString(v)};
    }
    // C#: delegates add up with += and come apart with -= (ECMA-334 20.5): the parts in order.
    static std::vector<FuncRef> Parts(const Value& v) {
        auto* f = std::get_if<FuncRef>(&v);
        if (!f || !*f) return {};
        if (!(*f)->multi.empty()) return (*f)->multi;
        return {*f};
    }
    static bool SameFn(const FuncRef& a, const FuncRef& b) {
        if (a == b) return true;
        return a && b && a->method >= 0 && a->method == b->method && a->cls == b->cls && a->self == b->self && a->inst == b->inst;
    }
    Value Combine(const Value& a, const Value& b, bool add, const Type& t) {
        std::vector<FuncRef> pa = Parts(a);
        const std::vector<FuncRef> pb = Parts(b);
        if (add) pa.insert(pa.end(), pb.begin(), pb.end());
        else if (!pb.empty() && pb.size() <= pa.size()) {   // the last place the parts appear together
            for (std::size_t start = pa.size() - pb.size() + 1; start-- > 0;) {
                bool same = true;
                for (std::size_t k = 0; k < pb.size() && same; ++k) same = SameFn(pa[start + k], pb[k]);
                if (same) { pa.erase(pa.begin() + (std::ptrdiff_t)start, pa.begin() + (std::ptrdiff_t)(start + pb.size())); break; }
            }
        }
        if (pa.empty()) return Value{};
        if (pa.size() == 1) return Value{pa[0]};
        auto f = std::make_shared<FuncObj>();
        f->multi = std::move(pa);
        f->typeName = prog_.NameOf(t);
        return Value{std::move(f)};
    }
    // A method as a delegate value, bound to the object it was taken from.
    Value MakeMethodRef(const Expr& e) {
        auto f = std::make_shared<FuncObj>();
        f->prog = inst_.programPtr();
        f->inst = &inst_;
        f->alive = inst_.AliveToken();
        f->typeName = prog_.NameOf(e.type);
        const MethodDecl& m = prog_.classes[(std::size_t)e.member].methods[(std::size_t)e.slot];
        ObjPtr self;
        if (e.object) {
            Value r = Receiver(*e.object, e.nullCond);
            if (auto* o = std::get_if<ObjPtr>(&r)) self = *o;
        } else if (!m.isStatic) self = this_;
        auto [c, mi] = self && !e.noVirtual ? Dispatch(self->cls, e.member, e.slot) : std::pair<int, int>{e.member, e.slot};
        if (c < 0) throw RuntimeError(e.name + " has no code to run", e.loc);
        f->cls = c;
        f->method = mi;
        f->self = self;
        return Value{std::move(f)};
    }
    static const char* RuntimeTypeName(const Value& v) {
        if (std::holds_alternative<std::int32_t>(v)) return "Int32";
        if (std::holds_alternative<float>(v)) return "Single";
        if (std::holds_alternative<std::string>(v)) return "String";
        if (std::holds_alternative<bool>(v)) return "Boolean";
        return "Object";
    }

    Value Eval(const Expr& e) {
        Value v = EvalRaw(e);
        if (e.asText) v = TextOf(v, e.type);
        if (e.toFloat) if (auto* i = std::get_if<std::int32_t>(&v)) v = Value{(float)*i};
        if (e.enumStr >= 0)
            if (auto* i = std::get_if<std::int32_t>(&v)) {
                const std::string* n = prog_.enums[(std::size_t)e.enumStr].NameOf(*i);
                v = Value{n ? *n : std::to_string(*i)};
            }
        return v;
    }

    Value Receiver(const Expr& obj, bool nullCond = false) {
        Value v = Eval(obj);
        if (nullCond && IsNull(v)) throw NullSkip{};
        if (std::holds_alternative<std::monostate>(v)) throw RuntimeError("'" + Describe(obj) + "' is null here", obj.loc, "NullReferenceException");
        return v;
    }
    /// null, or a reference to a destroyed object.
    static bool IsNull(const Value& v) { return Equal(v, Value{}); }
    static std::string Describe(const Expr& e) {
        if (e.kind == EK::Name || e.kind == EK::Member || e.kind == EK::Call) return e.name;
        return "this value";
    }

    Value SelfRef(int which) {
        GameObject* g = ctx_.self;
        if (!g) throw RuntimeError("This script isn't attached to an object", ctx_.loc);
        return MakeRef(g, which == 0 ? api_.gameObject : api_.transform);
    }

    Value EvalRaw(const Expr& e) {
        ctx_.loc = e.loc;
        switch (e.kind) {
            case EK::IntLit: return Value{e.ival};
            case EK::CharLit: return Value{e.ival};
            case EK::TypeTest: {
                const Value v = Eval(*e.lhs);
                if (e.bind == Bind::IsType && e.member == -100) return Value{IsNull(v) != e.notPattern};
                const auto* o = std::get_if<ObjPtr>(&v);
                const bool fits = o && *o && (*o)->cls >= 0 && prog_.IsA((*o)->cls, e.member);
                if (e.bind == Bind::AsType) return fits ? v : Value{};
                if (fits && e.slot >= 0) (*locals_)[(std::size_t)e.slot] = v;
                return Value{fits != e.notPattern};
            }
            case EK::FloatLit: return Value{e.fval};
            case EK::StringLit: return Value{e.sval};
            case EK::BoolLit: return Value{e.bval};
            case EK::NullLit: return Value{};
            case EK::This: return Value{this_};
            case EK::Name: case EK::Member: return Load(e);
            case EK::Call: return Call(e);
            case EK::New: {
                if (e.bind == Bind::NewObject) return NewObject(e);
                if (e.bind == Bind::NewWait) {
                    auto w = std::make_shared<WaitObj>();
                    w->kind = (WaitKind)e.member;
                    if (w->kind == WaitKind::Seconds || w->kind == WaitKind::Realtime) w->seconds = AsF(Eval(*e.args[0]));
                    else if (w->kind == WaitKind::Until || w->kind == WaitKind::While) w->cond = std::get<FuncRef>(Receiver(*e.args[0]));
                    return MakeNative(std::move(w), TypeName(e.type));
                }
                if (e.bind == Bind::NewCollection) {
                    if (e.type.kind == TK::Dict) {
                        auto d = std::make_shared<DictObj>();
                        d->typeName = prog_.NameOf(e.type);
                        return Value{std::move(d)};
                    }
                    auto l = std::make_shared<ArrayObj>();
                    l->typeName = prog_.NameOf(e.type);
                    for (auto& a : e.args) l->items.push_back(Eval(*a));
                    return Value{std::move(l)};
                }
                float c[3] = {0, 0, 0};
                for (std::size_t i = 0; i < e.args.size(); ++i) c[i] = AsF(Eval(*e.args[i]));
                return Value{Vec3{c[0], c[1], c[2]}};
            }
            case EK::Unary: {
                Value a = Eval(*e.lhs);
                if (e.op == T::Not) return Value{!AsB(a)};
                if (auto* i = std::get_if<std::int32_t>(&a)) return Value{Wrap(-(std::int64_t)*i)};
                if (auto* f = std::get_if<float>(&a)) return Value{-*f};
                return Value{AsV(a) * -1.0f};
            }
            case EK::Binary: return Binary(e);
            case EK::Assign: return Assign(e);
            case EK::IncDec: {
                if (IsPlace(*e.lhs)) {
                    Place pl = PlaceOf(*e.lhs);
                    Value cur = *pl.v;
                    Value next = IncDecValue(cur, e.op == T::PlusPlus);
                    *pl.v = next;
                    return e.prefix ? next : cur;
                }
                Value cur = Load(*e.lhs);
                Value next = IncDecValue(cur, e.op == T::PlusPlus);
                Store(*e.lhs, next);
                return e.prefix ? next : cur;
            }
            case EK::Cast: {
                Value a = Eval(*e.lhs);
                if (e.bind == Bind::ClassCast) {   // (Derived)baseValue: checked now (ECMA-334 12.9.7)
                    if (IsNull(a)) return Value{};
                    const auto* o = std::get_if<ObjPtr>(&a);
                    if (!o || !*o || !prog_.IsA((*o)->cls, e.member))
                        throw RuntimeError("Can't turn this " + std::string(o && *o ? (*o)->className : "value") + " into " + prog_.classes[(std::size_t)e.member].name, e.loc, "InvalidCastException");
                    return a;
                }
                if (e.type.kind == TK::Char) {
                    if (auto* f = std::get_if<float>(&a)) return Value{(std::int32_t)(std::uint16_t)(std::int32_t)*f};
                    return Value{(std::int32_t)(std::uint16_t)AsI(a)};
                }
                if (e.type.kind == TK::Class || e.type.kind == TK::TypeParam) return a;
                if (e.type.kind == TK::Int || e.type.kind == TK::Enum) {
                    if (auto* f = std::get_if<float>(&a)) {
                        if (!std::isfinite(*f)) throw RuntimeError("Can't turn this number into an int (it isn't finite)", e.loc, "OverflowException");
                        const double t = std::trunc((double)*f);
                        if (t < -2147483648.0 || t > 2147483647.0) throw RuntimeError(ValueToString(a) + " doesn't fit in an int", e.loc, "OverflowException");
                        return Value{(std::int32_t)t};
                    }
                    return a;
                }
                return Value{AsF(a)};
            }
            case EK::Conditional: return AsB(Eval(*e.third)) ? Eval(*e.lhs) : Eval(*e.rhs);
            case EK::Index:
                if (e.bind == Bind::CharAt) {   // s[i]
                    const Value sv = Receiver(*e.object);
                    const std::string& text = std::get<std::string>(sv);
                    const std::int32_t i = AsI(Eval(*e.lhs));
                    if (i < 0 || (std::size_t)i >= text.size())
                        throw RuntimeError("Index " + std::to_string(i) + " is outside the text (length " + std::to_string(text.size()) + ")", e.loc, "IndexOutOfRangeException");
                    return Value{(std::int32_t)(unsigned char)text[(std::size_t)i]};
                }
                return *PlaceOf(e).v;
            case EK::NullCond:
                try { return Eval(*e.lhs); } catch (const NullSkip&) { return Value{}; }
            case EK::NewArray: case EK::ArrayLit: return MakeArray(e);
            case EK::Lambda: return MakeLambda(e);
            case EK::Interp: {
                std::string s;
                for (auto& a : e.args) s += ValueToString(Eval(*a));
                return Value{std::move(s)};
            }
            case EK::Format: {
                const Value v = Eval(*e.lhs);
                if (e.ival < 0) {   // C# formats
                    std::string out;
                    if (!FormatNumber(v, e.sval, out)) throw RuntimeError("'" + e.sval + "' isn't a number format", e.loc, "FormatException");
                    return Value{out};
                }
                const auto* i = std::get_if<std::int32_t>(&v);
                if (!i && !std::isfinite(AsF(v))) return Value{ValueToString(v)};
                char buf[96];
                std::snprintf(buf, sizeof(buf), "%.*f", (int)e.ival, i ? (double)*i : (double)AsF(v));
                return Value{std::string(buf)};
            }
        }
        return Value{};
    }

    static Value IncDecValue(const Value& cur, bool inc) {
        if (auto* i = std::get_if<std::int32_t>(&cur)) return Value{Wrap((std::int64_t)*i + (inc ? 1 : -1))};
        return Value{AsF(cur) + (inc ? 1.0f : -1.0f)};
    }

    Value Load(const Expr& e) {
        if (e.kind == EK::Index && e.bind == Bind::CharAt) return EvalRaw(e);
        if (IsPlace(e)) return *PlaceOf(e).v;
        switch (e.bind) {
            case Bind::EnumValue: return Value{e.ival};
            case Bind::ArrayLength: {
                Value a = Receiver(*e.object, e.nullCond);
                return Value{(std::int32_t)std::get<ArrayRef>(a)->items.size()};
            }
            case Bind::CollCount: {
                Value c = Receiver(*e.object, e.nullCond);
                if (auto* d = std::get_if<DictRef>(&c)) return Value{(std::int32_t)(*d)->entries.size()};
                return Value{(std::int32_t)std::get<ArrayRef>(c)->items.size()};
            }
            case Bind::DictKeys: case Bind::DictValues: {   // a new List of the keys / values, in order
                DictRef d = std::get<DictRef>(Receiver(*e.object, e.nullCond));
                auto out = std::make_shared<ArrayObj>();
                out->typeName = prog_.NameOf(e.type);
                for (auto& kv : d->entries) out->items.push_back(e.bind == Bind::DictKeys ? kv.first : kv.second);
                return Value{std::move(out)};
            }
            case Bind::PairKey: case Bind::PairValue:
                return std::get<ArrayRef>(Receiver(*e.object, e.nullCond))->items[e.bind == Bind::PairKey ? 0 : 1];
            case Bind::Local: {
                const Value& v = (*locals_)[(std::size_t)e.slot];
                if (auto* c = std::get_if<CellRef>(&v)) return (*c)->v;
                return v;
            }
            case Bind::Captured: return fn_->captures[(std::size_t)e.slot]->v;
            case Bind::Field: return (*self_)[(std::size_t)e.slot];
            case Bind::StaticField: return inst_.Statics()[(std::size_t)e.slot];
            case Bind::SelfMember:
                if (e.slot == 2) return Value{ctx_.component ? ctx_.component->enabled : true};
                return SelfRef(e.slot);
            case Bind::VecField: {
                Vec3 v = AsV(Eval(*e.object));
                return Value{e.member == 0 ? v.x : e.member == 1 ? v.y : v.z};
            }
            case Bind::ApiProp: {
                Value self = Receiver(*e.object, e.nullCond);
                ctx_.loc = e.loc;
                return api_.types[(std::size_t)e.slot].props[(std::size_t)e.member].get(self, ctx_);
            }
            case Bind::ApiStaticProp:
                ctx_.loc = e.loc;
                return api_.types[(std::size_t)e.slot].staticProps[(std::size_t)e.member].get(Value{}, ctx_);
            case Bind::MethodRef: return MakeMethodRef(e);
            case Bind::ToText: {   // t.Name of a Type
                const Value v = Receiver(*e.object, e.nullCond);
                return Value{ValueToString(v)};
            }
            default:
                throw RuntimeError("Internal error: unresolved name '" + e.name + "'", e.loc);
        }
    }

    void Store(const Expr& e, const Value& v) {
        if (IsPlace(e)) { *PlaceOf(e).v = v; return; }
        switch (e.bind) {
            case Bind::Local: {
                Value& slot = (*locals_)[(std::size_t)e.slot];
                if (auto* c = std::get_if<CellRef>(&slot)) (*c)->v = v;
                else slot = v;
                return;
            }
            case Bind::Captured: fn_->captures[(std::size_t)e.slot]->v = v; return;
            case Bind::Field: (*self_)[(std::size_t)e.slot] = v; return;
            case Bind::StaticField: inst_.Statics()[(std::size_t)e.slot] = v; return;
            case Bind::SelfMember:
                if (e.slot == 2 && ctx_.component) ctx_.component->enabled = AsB(v);
                return;
            case Bind::VecField: {
                Vec3 p = AsV(Load(*e.object));
                float f = AsF(v);
                (e.member == 0 ? p.x : e.member == 1 ? p.y : p.z) = f;
                Store(*e.object, Value{p});
                return;
            }
            case Bind::ApiProp: {
                Value self = Receiver(*e.object);
                ctx_.loc = e.loc;
                api_.types[(std::size_t)e.slot].props[(std::size_t)e.member].set(self, v, ctx_);
                return;
            }
            case Bind::ApiStaticProp:
                ctx_.loc = e.loc;
                api_.types[(std::size_t)e.slot].staticProps[(std::size_t)e.member].set(Value{}, v, ctx_);
                return;
            default:
                throw RuntimeError("Internal error: can't assign here", e.loc);
        }
    }

    Value Arith(T op, const Value& a, const Value& b, const Type& type, bool pl, bool pr, SrcLoc loc) {
        if (type.kind == TK::String) return Value{ValueToString(a) + ValueToString(b)};
        if (type.kind == TK::Vector3) {
            const bool av = std::holds_alternative<Vec3>(a), bv = std::holds_alternative<Vec3>(b);
            switch (op) {
                case T::Plus: return Value{AsV(a) + AsV(b)};
                case T::Minus: return Value{AsV(a) - AsV(b)};
                case T::Star: return Value{av ? AsV(a) * AsF(b) : AsV(b) * AsF(a)};
                case T::Slash: {
                    float d = AsF(b);
                    if (d == 0.0f) throw RuntimeError("Division by zero", loc, "DivideByZeroException");
                    return Value{AsV(a) * (1.0f / d)};
                }
                default: break;
            }
            (void)bv;
        }
        if (type.kind == TK::Int) {
            std::int64_t x = AsI(a), y = AsI(b);
            switch (op) {
                case T::Plus: return Value{Wrap(x + y)};
                case T::Minus: return Value{Wrap(x - y)};
                case T::Star: return Value{Wrap(x * y)};
                case T::Slash:
                    if (y == 0) throw RuntimeError("Division by zero", loc, "DivideByZeroException");
                    return Value{Wrap(x / y)};
                case T::Percent:
                    if (y == 0) throw RuntimeError("Division by zero", loc, "DivideByZeroException");
                    return Value{Wrap(x % y)};
                default: break;
            }
        }
        float x = pl ? (float)AsI(a) : AsF(a), y = pr ? (float)AsI(b) : AsF(b);
        switch (op) {
            case T::Plus: return Value{x + y};
            case T::Minus: return Value{x - y};
            case T::Star: return Value{x * y};
            case T::Slash: return Value{x / y};     // float division by zero gives infinity, like C#
            case T::Percent: return Value{std::fmod(x, y)};
            default: return Value{};
        }
    }

    static bool Equal(const Value& a, const Value& b) {
        if (std::holds_alternative<std::monostate>(a) || std::holds_alternative<std::monostate>(b)) {
            // null == ref: a reference to a destroyed object also counts as null.
            const Value& other = std::holds_alternative<std::monostate>(a) ? b : a;
            if (std::holds_alternative<std::monostate>(other)) return true;
            if (auto* r = std::get_if<ObjRef>(&other)) return r->go == 0 || !GameObject::FromInstanceId(r->go);
            return false;
        }
        if (a.index() != b.index()) return AsF(a) == AsF(b);
        if (auto* r = std::get_if<ObjRef>(&a)) return *r == std::get<ObjRef>(b);
        if (auto* v = std::get_if<Vec3>(&a)) { Vec3 w = std::get<Vec3>(b); return v->x == w.x && v->y == w.y && v->z == w.z; }
        return a == b;
    }

    Value Binary(const Expr& e) {
        if (e.op == T::QuestionQuestion) {
            Value a = Eval(*e.lhs);
            return IsNull(a) ? Eval(*e.rhs) : a;
        }
        if (e.op == T::AndAnd) return Value{AsB(Eval(*e.lhs)) && AsB(Eval(*e.rhs))};
        if (e.op == T::OrOr) return Value{AsB(Eval(*e.lhs)) || AsB(Eval(*e.rhs))};
        Value a = Eval(*e.lhs), b = Eval(*e.rhs);
        switch (e.op) {
            case T::EqEq: return Value{Equal(a, b)};
            case T::NotEq: return Value{!Equal(a, b)};
            case T::Lt: case T::Gt: case T::Le: case T::Ge: {
                const bool ints = std::holds_alternative<std::int32_t>(a) && std::holds_alternative<std::int32_t>(b);
                if (ints) {
                    std::int32_t x = AsI(a), y = AsI(b);
                    return Value{e.op == T::Lt ? x < y : e.op == T::Gt ? x > y : e.op == T::Le ? x <= y : x >= y};
                }
                float x = AsF(a), y = AsF(b);
                return Value{e.op == T::Lt ? x < y : e.op == T::Gt ? x > y : e.op == T::Le ? x <= y : x >= y};
            }
            default: return Arith(e.op, a, b, e.type, e.promoteL, e.promoteR, e.loc);
        }
    }

    Value Assign(const Expr& e) {
        if (e.op == T::Assign && e.lhs->kind == EK::Index && e.lhs->object->type.kind == TK::Dict) {   // d[key] = v adds or replaces
            DictRef d = std::get<DictRef>(Receiver(*e.lhs->object));
            const Value key = Eval(*e.lhs->lhs);
            Value v = Eval(*e.rhs);
            DictSet(*d, key, v);
            return v;
        }
        if (e.op == T::QuestionQuestionEq) {   // the value is only worked out when the target is null
            if (IsPlace(*e.lhs)) {
                Place pl = PlaceOf(*e.lhs);
                if (!IsNull(*pl.v)) return *pl.v;
                Value v = Eval(*e.rhs);
                return *pl.v = std::move(v);
            }
            Value cur = Load(*e.lhs);
            if (!IsNull(cur)) return cur;
            Value v = Eval(*e.rhs);
            Store(*e.lhs, v);
            return v;
        }
        const bool fnOp = e.lhs->type.kind == TK::Func && (e.op == T::PlusEq || e.op == T::MinusEq);
        if (IsPlace(*e.lhs)) {   // a[i] = v, o.f += v: the array and index (or object) first, once
            Place pl = PlaceOf(*e.lhs);
            Value rhs = EvalCopy(*e.rhs);
            Value v = e.op == T::Assign ? rhs : fnOp ? Combine(*pl.v, rhs, e.op == T::PlusEq, e.lhs->type)
                                                     : Arith(CompoundOp(e.op), *pl.v, rhs, e.lhs->type, false, false, e.loc);
            *pl.v = v;
            return v;
        }
        if (e.op == T::Assign) {
            Value v = EvalCopy(*e.rhs);
            Store(*e.lhs, v);
            return v;
        }
        if (fnOp) {
            Value v = Combine(Load(*e.lhs), Eval(*e.rhs), e.op == T::PlusEq, e.lhs->type);
            Store(*e.lhs, v);
            return v;
        }
        Value cur = Load(*e.lhs);
        Value rhs = Eval(*e.rhs);
        T op = CompoundOp(e.op);
        const Type& lt = e.lhs->type;
        Type resultType = lt;
        Value v = Arith(op, cur, rhs, resultType, false, false, e.loc);
        Store(*e.lhs, v);
        return v;
    }

    static T CompoundOp(T op) {
        return op == T::PlusEq ? T::Plus : op == T::MinusEq ? T::Minus : op == T::StarEq ? T::Star : op == T::SlashEq ? T::Slash : T::Percent;
    }

    Value Call(const Expr& e) {
        switch (e.bind) {
            case Bind::Method: {
                std::vector<Value> args = Args(e);
                std::vector<Value> outs;
                std::vector<Value>* po = HasOutArgs(e) ? &outs : nullptr;
                Value r;
                const int owner = e.member >= 0 ? e.member : cls_;
                const MethodDecl& m = prog_.classes[(std::size_t)owner].methods[(std::size_t)e.slot];
                if (this_ && !m.isStatic && prog_.CSharp()) r = CallOn(this_, owner, e.slot, args, e.noVirtual, e.targs, po, e.loc);
                else r = CallMethodIn(owner, e.slot, args, e.targs, po);
                if (po) StoreOuts(e, outs);
                return r;
            }
            case Bind::ConstValue:
                switch (e.type.kind) {
                    case TK::String: return Value{e.sval};
                    case TK::Int: case TK::Char: case TK::Enum: return Value{e.ival};
                    case TK::Float: return Value{e.member == 1 ? 0.0f : e.fval};
                    case TK::Bool: return Value{e.bval};
                    default: return DefaultOfType(e.type);
                }
            case Bind::DefaultOf: return DefaultOfType(e.type);
            case Bind::TypeOfExpr: return Value{e.sval};
            case Bind::GetTypeOf: {
                const Value v = Receiver(*e.object, e.nullCond);
                if (auto* o = std::get_if<ObjPtr>(&v); o && *o && (*o)->cls >= 0 && (*o)->cls < (int)prog_.classes.size())
                    return Value{prog_.classes[(std::size_t)(*o)->cls].name};
                if (!e.sval.empty()) return Value{e.sval};
                return Value{std::string(RuntimeTypeName(v))};
            }
            case Bind::ToText: {
                const Value v = Receiver(*e.object, e.nullCond);
                return TextOf(v, e.object->type);
            }
            case Bind::CollMethod: return CollCall(e);
            case Bind::Invoke: {
                const Value f = Receiver(*e.object, e.nullCond);   // held while it runs
                std::vector<Value> args;
                args.reserve(e.args.size());
                for (auto& a : e.args) args.push_back(Eval(*a));
                return Invoke(std::get<FuncRef>(f), args, e.loc);
            }
            case Bind::ObjMethod: {
                ObjPtr o = std::get<ObjPtr>(Receiver(*e.object, e.nullCond));
                std::vector<Value> args = Args(e);
                if (!prog_.CSharp()) return As(o, [&] { return CallMethod(e.slot, args); });
                std::vector<Value> outs;
                std::vector<Value>* po = HasOutArgs(e) ? &outs : nullptr;
                Value r = CallOn(o, e.member, e.slot, args, e.noVirtual, e.targs, po, e.loc);
                if (po) StoreOuts(e, outs);
                return r;
            }
            case Bind::ApiStaticMethod: case Bind::ApiMethod: {
                const ApiType& t = api_.types[(std::size_t)e.slot];
                const ApiMethod& m = e.bind == Bind::ApiMethod ? t.methods[(std::size_t)e.member] : t.staticMethods[(std::size_t)e.member];
                Value self = e.bind == Bind::ApiMethod ? Receiver(*e.object, e.nullCond) : Value{};
                std::vector<Value> args;
                args.reserve(e.args.size());
                for (auto& a : e.args) args.push_back(Eval(*a));
                ctx_.loc = e.loc;
                Value r = m.fn(self, args, ctx_);
                if (m.outMask) StoreOuts(e, args);   // C#: int.TryParse(text, out n)
                return r;
            }
            case Bind::GetComponent: {
                GameObject* g = nullptr;
                if (e.object) g = Resolve(AsRef(Receiver(*e.object, e.nullCond)), e.object->loc);
                else g = ctx_.self;
                if (!g) throw RuntimeError("This script isn't attached to an object", e.loc);
                const ApiType& t = api_.types[(std::size_t)e.slot];
                return t.find && t.find(g) ? MakeRef(g, e.slot) : Value{};
            }
            case Bind::Destroy: {
                GameObject* g = Resolve(AsRef(Eval(*e.args[0])), e.args[0]->loc);
                if (Scene* sc = g->scene()) sc->Destroy(g);
                return Value{};
            }
            case Bind::StartCoroutine: {
                std::vector<Value> none;
                const Value r = e.slot >= 0 ? CallMethod(e.slot, none) : Receiver(*e.args[0]);
                return inst_.StartCoroutine(r, e.loc);
            }
            case Bind::StopCoroutine:
                if (e.slot >= 0) inst_.StopCoroutinesOf(prog_.classes[(std::size_t)cls_].methods[(std::size_t)e.slot].name);
                else inst_.StopCoroutine(Eval(*e.args[0]));
                return Value{};
            case Bind::StopAllCoroutines: inst_.StopAllCoroutines(); return Value{};
            default:
                throw RuntimeError("Internal error: unresolved call '" + e.name + "'", e.loc);
        }
    }
};

} // namespace

namespace {
std::unordered_map<const Scene*, std::unordered_map<std::string, std::shared_ptr<StaticStore>>>& AllStatics() {
    static std::unordered_map<const Scene*, std::unordered_map<std::string, std::shared_ptr<StaticStore>>> all;
    return all;
}
} // namespace

std::shared_ptr<StaticStore> SceneStatics(const Scene* scene, const std::string& source) {
    auto& s = AllStatics()[scene][source];
    if (!s) s = std::make_shared<StaticStore>();
    return s;
}

Instance::Instance(std::shared_ptr<Program> prog, GameObject* self)
    : prog_(std::move(prog)), statics_(std::make_shared<StaticStore>()) {
    ctx_.self = self;
    const ClassDecl* c = prog_->Component();
    if (c) {
        fields_.resize(c->fields.size());
        for (std::size_t i = 0; i < c->fields.size(); ++i) fields_[i] = DefaultFor(c->fields[i].resolved);
    }
}

void Instance::Init() {
    const ClassDecl* c = prog_->Component();
    if (!c) return;
    steps = 0;
    Exec ex(*prog_, fields_, ctx_, *this);
    if (prog_->CSharp())   // C#: struct fields start as a struct of zeros
        for (std::size_t i = 0; i < c->fields.size(); ++i)
            if (!c->fields[i].init && !c->fields[i].isStatic && !c->fields[i].isConst) fields_[i] = ex.DefaultOfType(c->fields[i].resolved);
    for (std::size_t i = 0; i < c->fields.size(); ++i)
        if (c->fields[i].init && !c->fields[i].isStatic && c->fields[i].staticSlot < 0) fields_[i] = ex.EvalStandalone(*c->fields[i].init);
    InitStatics();
}

// Static starting values are set once per store, by the first object to use it.
void Instance::InitStatics() {
    if (statics_->ready) return;
    statics_->ready = true;
    // every class's static (and, in C#, const) fields, by their static slot
    statics_->values.assign((std::size_t)prog_->staticCount, Value{});
    Exec ex(*prog_, fields_, ctx_, *this);
    for (std::size_t k = 0; k < prog_->staticFields.size(); ++k) {
        const auto [c, i] = prog_->staticFields[k];
        statics_->values[k] = ex.DefaultOfType(prog_->classes[(std::size_t)c].fields[(std::size_t)i].resolved);
    }
    for (std::size_t k = 0; k < prog_->staticFields.size(); ++k) {
        const auto [c, i] = prog_->staticFields[k];
        const FieldDecl& f = prog_->classes[(std::size_t)c].fields[(std::size_t)i];
        if (f.init) statics_->values[k] = ex.EvalStandalone(*f.init);
    }
}

void Instance::AttachStatics(std::shared_ptr<StaticStore> store) {
    if (!prog_->Component()) return;
    statics_ = std::move(store);
    steps = 0;
    InitStatics();
}

void ForgetSceneStatics(const Scene* scene) { AllStatics().erase(scene); }

Value InvokeFunction(const FuncRef& f, std::vector<Value>& args, SrcLoc loc) {
    if (!f) throw RuntimeError("This function is null", loc, "NullReferenceException");
    Instance* inst = f->inst;
    if (!f->multi.empty()) {   // a delegate made with +=: each part runs on its own object
        Value last;
        for (const FuncRef& p : f->multi) { std::vector<Value> a = args; last = InvokeFunction(p, a, loc); }
        return last;
    }
    if (!inst || f->alive.expired()) throw RuntimeError("This function belongs to a script that was removed", loc);
    inst->steps = 0;
    Exec ex(inst->program(), inst->Fields(), inst->Context(), *inst);
    return ex.Invoke(f, args, loc);
}

Value Instance::Call(int method, std::vector<Value> args) {
    steps = 0;
    Exec ex(*prog_, fields_, ctx_, *this);
    return ex.CallMethod(method, args);
}

// ---- C# coroutines ----
struct Instance::Routines {
    std::vector<std::shared_ptr<CoState>> list;
    std::uint64_t frame = 0;   ///< counts Update ticks
};

Value Instance::StartCoroutine(const Value& routine, SrcLoc loc) {
    std::shared_ptr<CoState> co = CoOf(routine);
    if (!co) throw RuntimeError(std::holds_alternative<std::monostate>(routine) ? "StartCoroutine got null instead of a coroutine"
                                                                              : "StartCoroutine needs a coroutine (a method that returns IEnumerator)", loc);
    if (co->started) throw RuntimeError("This coroutine was already started: start a new one with StartCoroutine(" + co->name + "())", loc);
    if (!routines_) routines_ = std::make_shared<Routines>();
    routines_->list.push_back(co);
    co->ranFrame = routines_->frame;
    Exec ex(*prog_, fields_, ctx_, *this);
    try {
        if (!ex.Resume(*co)) co->Finish();
    } catch (...) { co->Finish(); throw; }
    return routine;
}

void Instance::StopCoroutine(const Value& routine) {
    if (std::shared_ptr<CoState> co = CoOf(routine)) co->Finish();
}

void Instance::StopCoroutinesOf(const std::string& method) {
    if (!routines_) return;
    for (auto& co : routines_->list) if (co->name == method) co->Finish();
}

void Instance::StopAllCoroutines() {
    if (!routines_) return;
    for (auto& co : routines_->list) co->Finish();
}

int Instance::RunningCoroutines() const {
    int n = 0;
    if (routines_) for (auto& co : routines_->list) if (!co->done) ++n;
    return n;
}

void Instance::TickCoroutines(Tick when, float dt, float realDt, const std::function<void(const std::string&, const RuntimeError&)>& onError) {
    if (!routines_) return;
    Routines& R = *routines_;
    const std::size_t n = R.list.size();   // coroutines started while this runs have run already
    for (std::size_t i = 0; i < n && i < R.list.size(); ++i) {
        std::shared_ptr<CoState> co = R.list[i];
        if (co->done) continue;
        const bool thisFrame = co->ranFrame == R.frame;   // a yield waits at least until the next frame
        bool go = false;
        steps = 0;
        try {
            switch (co->wait) {
                case CoState::kNextFrame: go = when == Tick::Update && !thisFrame; break;
                case CoState::kChild: go = when == Tick::Update && !thisFrame && (!co->child || co->child->done); break;
                case (int)WaitKind::Seconds: case (int)WaitKind::Realtime:
                    if (when != Tick::Update || thisFrame) break;
                    co->left -= co->wait == (int)WaitKind::Seconds ? dt : realDt;
                    go = co->left <= 0.0f;
                    break;
                case (int)WaitKind::Until: case (int)WaitKind::While:
                    if (when != Tick::Update || thisFrame) break;
                    {
                        Exec ex(*prog_, fields_, ctx_, *this);
                        const bool c = ex.Test(co->cond, ctx_.loc);
                        go = co->wait == (int)WaitKind::Until ? c : !c;
                    }
                    break;
                case (int)WaitKind::EndOfFrame: go = when == Tick::LateUpdate; break;
                case (int)WaitKind::FixedUpdate: go = when == Tick::FixedUpdate; break;
                default: break;
            }
            if (!go) continue;
            // After LateUpdate the frame count has moved on already: count this run as the frame it belongs to.
            co->ranFrame = when == Tick::LateUpdate && R.frame > 0 ? R.frame - 1 : R.frame;
            Exec ex(*prog_, fields_, ctx_, *this);
            if (!ex.Resume(*co)) co->Finish();
        } catch (const RuntimeError& e) {
            const std::string name = co->name;
            co->Finish();
            if (onError) onError(name, e);
        }
    }
    if (when == Tick::Update) ++R.frame;
    R.list.erase(std::remove_if(R.list.begin(), R.list.end(), [](const std::shared_ptr<CoState>& c) { return c->done; }), R.list.end());
}

Value Instance::GetField(const std::string& name) const {
    const ClassDecl* c = prog_->Component();
    if (!c) return Value{};
    for (std::size_t i = 0; i < c->fields.size(); ++i)
        if (c->fields[i].name == name) {
            const int ss = c->fields[i].staticSlot;
            if (ss >= 0) return (std::size_t)ss < statics_->values.size() ? statics_->values[(std::size_t)ss] : Value{};
            return fields_[i];
        }
    return Value{};
}

bool Instance::SetField(const std::string& name, const Value& v) {
    const ClassDecl* c = prog_->Component();
    if (!c) return false;
    for (std::size_t i = 0; i < c->fields.size(); ++i) {
        const FieldDecl& f = c->fields[i];
        if (f.name != name || f.isConst || f.isStatic) continue;   // a static isn't any one object's setting
        // Convert to the field's type; values that don't fit are refused.
        const TK k = f.resolved.kind;
        if (k == TK::Int || k == TK::Enum) {
            if (auto* x = std::get_if<float>(&v)) {   // a value that doesn't fit an int is refused
                const double t = std::isfinite(*x) ? std::trunc((double)*x) : 1e300;
                if (t < -2147483648.0 || t > 2147483647.0) return false;
                fields_[i] = Value{(std::int32_t)t};
                return true;
            }
            if (std::holds_alternative<std::int32_t>(v)) { fields_[i] = v; return true; }
            return false;
        }
        if (k == TK::Float) {
            if (auto* x = std::get_if<std::int32_t>(&v)) { fields_[i] = Value{(float)*x}; return true; }
            if (std::holds_alternative<float>(v)) { fields_[i] = v; return true; }
            return false;
        }
        if ((k == TK::Bool && std::holds_alternative<bool>(v)) || (k == TK::String && std::holds_alternative<std::string>(v)) ||
            (k == TK::Vector3 && std::holds_alternative<Vec3>(v)) || (k == TK::Object && (std::holds_alternative<ObjRef>(v) || std::holds_alternative<std::monostate>(v)))) {
            fields_[i] = v;
            return true;
        }
        return false;
    }
    return false;
}

} // namespace okay::script
