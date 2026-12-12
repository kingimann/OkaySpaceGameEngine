#pragma once
// Scopes, typed variables and calls (natives, script functions, lambdas, methods by dotted name) of the OkayScript core.
// Written for this project; the rules are the engine OkayScriptVM's (engine/src/Scripting/OkayScriptVM.cpp).
#include "okayscript/Runtime.hpp"
#include <algorithm>
#include <functional>
#include "okayscript/detail/Support.hpp"
#include "okayscript/detail/ValueMethods.ipp"
#include <algorithm>

namespace okayscript {

namespace detail {
template <class V> V Arith(Tok op, const V& a, const V& b);   // Eval.ipp
// A tuple's array marks itself (`tuple`, design note 217); the engine's script values have no such mark, so their
// arrays are never tuples. The overloads pick the member when the array type has it (C++17, no requires).
template <class A> auto IsTupleArray(const A& a, int) -> decltype(bool(a.tuple)) { return a.tuple; }
template <class A> bool IsTupleArray(const A&, long) { return false; }
template <class V> bool SameListener(const V& a, const V& b);   // below (events)
template <class M> std::int64_t EventAdd(M& m, const typename M::mapped_type& fn);   // below (events)
template <class M> bool EventUnsubscribe(M& m, const typename M::mapped_type& fn);
// The error names the function only when it is raised: building that text on every call cost a heap allocation.
/// The memory meter went over the run's limit (RunBudgets).
[[noreturn]] inline void MemoryOver(const RunBudgets& b) {
    throw LimitError(LimitError::Kind::Memory, "the script used more than " + std::to_string(b.memoryGiven) +
                                               " bytes of memory and was stopped", 0);
}
/// One step of the thread's StepBudget (Runtime.hpp): a loop turn or a call. The memory limit is checked here too.
inline void ChargeStep() {
    RunBudgets& b = Budgets();
    if (b.meter && b.meter() > b.memoryLimit) MemoryOver(b);
    long long& left = b.steps;
    if (left < 0) return;
    if (left == 0) throw LimitError(LimitError::Kind::Steps, "the script used up its step budget and was stopped (an endless loop?)", 0);
    --left;
}
/// One instruction of the thread's instruction budget (counted runs only: Limits::maxInstructions).
inline void ChargeInstruction() {
    long long& left = Budgets().instructions;
    if (left == 0) throw LimitError(LimitError::Kind::Instructions, "the script ran out of its instruction budget and was stopped (an endless loop?)", 0);
    if (left > 0) --left;
}
struct CallDepthGuard {
    int& depth;
    template <class MakeWhat> CallDepthGuard(int& d, int max, MakeWhat what) : depth(d) {
        ChargeStep();
        if (depth >= max) throw LimitError(LimitError::Kind::CallDepth, std::string(what()) + " calls itself too deeply (endless recursion?)", 0);
        ++depth;
    }
    ~CallDepthGuard() { --depth; }
    CallDepthGuard(const CallDepthGuard&) = delete;
    CallDepthGuard& operator=(const CallDepthGuard&) = delete;
};
inline bool AnyNamed(const std::vector<std::string>* names) {
    if (!names) return false;
    for (const std::string& n : *names) if (!n.empty()) return true;
    return false;
}
// Lay call arguments onto parameter slots. Extra positional arguments are ignored (engine rule).
template <class V>
void PlaceArgs(const std::vector<std::string>& params, const std::vector<V>& args, const std::vector<std::string>* names,
               std::vector<char>& present, std::vector<V>& slot, const std::string& what) {
    present.assign(params.size(), 0);
    slot.assign(params.size(), V{});
    bool sawNamed = false;
    std::size_t next = 0;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string nm = (names && i < names->size()) ? (*names)[i] : std::string();
        if (nm.empty()) {
            if (sawNamed) throw RuntimeError(what + ": a value without a name can't follow a named one", 0);
            if (next >= params.size()) continue;
            slot[next] = args[i]; present[next] = 1; ++next;
        } else {
            sawNamed = true;
            std::size_t idx = params.size();
            for (std::size_t p = 0; p < params.size(); ++p) if (params[p] == nm) { idx = p; break; }
            if (idx == params.size()) throw RuntimeError(what + " has no parameter '" + nm + "'", 0);
            if (present[idx]) throw RuntimeError(what + ": '" + nm + "' was given twice", 0);
            slot[idx] = args[i]; present[idx] = 1;
        }
    }
}
template <class V> struct PopScope {
    BasicRuntime<V>& rt;
    ~PopScope() { rt.scopes.pop_back(); rt.BumpVars(); }
};

/// The operand stacks and local slots of the running chunks on one thread. A chunk takes its slots on entry and gives them back on
/// exit (strictly nested), and slots never move, so a pointer to them stays good while the chunk calls out.
template <class V> class ValueStack {
public:
    V* Take(std::size_t n) {
        if (n == 0) n = 1;
        if (m_segs.empty()) m_segs.push_back(Seg(n));
        Seg* s = &m_segs[m_cur];
        if (s->used + n > s->size) {
            if (s->used != 0) ++m_cur;   // this segment stays in use: go on to the next one
            if (m_cur == m_segs.size()) m_segs.push_back(Seg(n));
            else if (m_segs[m_cur].size < n) m_segs[m_cur] = Seg(n);
            s = &m_segs[m_cur];
        }
        V* p = s->v.get() + s->used;
        s->used += n;
        return p;
    }
    void Give(V* p, std::size_t n) {
        if (n == 0) n = 1;
        for (std::size_t i = 0; i < n; ++i) p[i] = V{};   // drop what the slots still hold (lists, objects)
        m_segs[m_cur].used -= n;
        if (m_segs[m_cur].used == 0 && m_cur > 0) --m_cur;
    }
    static ValueStack& ForThisThread() {
        thread_local ValueStack s;
        return s;
    }

private:
    struct Seg {
        explicit Seg(std::size_t need) : size(need > 1024 ? need : 1024), v(new V[size]) {}
        std::size_t size;
        std::unique_ptr<V[]> v;
        std::size_t used = 0;
    };
    std::vector<Seg> m_segs;
    std::size_t m_cur = 0;
};

template <class V> struct StackSlots {
    ValueStack<V>& st;
    V* p;
    std::size_t n;
    ~StackSlots() { st.Give(p, n); }
};

/// A function's or lambda's locals while it runs: one value and one state byte per slot (Chunk::slotNames), all
/// "not declared yet" at the start. Taken from the thread's ValueStack, so they never move while the body calls out.
template <class V> struct Frame {
    ValueStack<V>& st;
    std::size_t n;
    V* slots = nullptr;
    unsigned char* state = nullptr;
    unsigned char fixed[16];
    std::unique_ptr<unsigned char[]> more;
    explicit Frame(const Chunk& c) : st(ValueStack<V>::ForThisThread()), n(c.slotNames.size()) {
        if (!n) return;
        slots = st.Take(n);
        if (n > sizeof fixed) { more.reset(new unsigned char[n]); state = more.get(); } else state = fixed;
        for (std::size_t i = 0; i < n; ++i) state[i] = 0;
    }
    ~Frame() { if (n) st.Give(slots, n); }
    Frame(const Frame&) = delete;
    Frame& operator=(const Frame&) = delete;
    /// Hang the slots on the scope the call just opened, so the names are found from the functions it calls.
    void Attach(BasicEnvironment<V>& e, const Chunk& c) const {
        if (!n) return;
        e.chunk = &c;
        e.slots = slots;
        e.slotState = state;
    }
};
/// Write v to a declared slot with its type rule (state = kDeclared | kind).
template <class V> void StoreTypedSlot(V& slot, unsigned char state, const V& v, const std::string& name) {
    const unsigned char kind = (unsigned char)(state & 0x7F);
    if (kind & KConst) throw RuntimeError("'" + name + "' is const, so it can't change after it's set", 0);
    slot = (kind & 0x0F) ? CoerceToKind<V>(kind, v, name) : v;
}

// ---- Closure boxes (BasicEnvironment::env): a map of captured variables, "__up" the box around it, "__k" the kinds
// of its typed variables ----
template <class V> bool IsBoxed(const BasicEnvironment<V>& e, const std::string& n) {
    if (!e.boxed) return false;
    for (const std::string& b : *e.boxed) if (b == n) return true;
    return false;
}
/// The variable n in the box chain from `env` outwards, or nullptr; `kind` gets its type rule (0 = none).
template <class V> V* BoxFind(const V& env, const std::string& n, unsigned char* kind = nullptr) {
    for (auto m = env.AsMap(); m;) {
        auto f = m->find(n);
        if (f != m->end()) {
            if (kind) {
                *kind = 0;
                auto k = m->find("__k");
                if (k != m->end()) if (auto km = k->second.AsMap()) {
                    auto kk = km->find(n);
                    if (kk != km->end()) *kind = (unsigned char)SafeInt(kk->second.AsFloat());
                }
            }
            return &f->second;
        }
        auto up = m->find("__up");
        if (up == m->end()) break;
        m = up->second.AsMap();
    }
    return nullptr;
}
/// Declare n in a scope's own box with this type rule.
template <class V> void BoxDeclare(BasicEnvironment<V>& e, const std::string& n, const V& v, unsigned char kind) {
    auto m = e.env.AsMap();
    (*m)[n] = (kind & 0x0F) ? CoerceToKind<V>(kind, v, n) : v;
    if (kind) {
        V& k = (*m)["__k"];
        if (!k.AsMap()) k = V::MakeMap();
        (*k.AsMap())[n] = V{(float)kind};
    } else if (auto k = m->find("__k"); k != m->end()) {
        if (auto km = k->second.AsMap()) km->erase(n);
    }
}
} // namespace detail

// ---- Scopes ------------------------------------------------------------------------------------------------------
template <class V> void BasicRuntime<V>::Define(const std::string& n, const V& v) {
    if (scopes.size() > 1 && !localNames.count(n)) { localNames.insert(n); BumpGlobals(); }   // keeps Lookup's shortcut true
    Env& e = scopes.back();
    const int slot = e.SlotOf(n);
    if (slot >= 0) {   // a local of the running function: its slot
        e.slots[slot] = v;
        if (e.slotState[slot] != kDeclared) { e.slotState[slot] = kDeclared; BumpVars(); }
        return;
    }
    if (detail::IsBoxed(e, n)) { detail::BoxDeclare(e, n, v, 0); BumpVars(); return; }   // a captured local
    auto ins = e.vars.try_emplace(n);
    ins.first->second = v;
    // A new name may hide one further out, and a dropped type rule changes how it is written: places cached by
    // bytecode are stale. Setting a name this scope already has changes nothing they rely on.
    if (ins.second) BumpVars();
    else if (!e.kinds.empty() && e.kinds.erase(n)) { BumpVars(); BumpGlobals(); }
}
template <class V> void BasicRuntime<V>::DefineTyped(const std::string& n, const V& v, unsigned char kind) {
    if (scopes.size() > 1 && !localNames.count(n)) localNames.insert(n);
    BumpGlobals();   // a type rule may change on a global
    Env& e = scopes.back();
    const int slot = e.SlotOf(n);
    if (slot >= 0) {
        e.slots[slot] = (kind & 0x0F) ? CoerceToKind<V>(kind, v, n) : v;
        e.slotState[slot] = (unsigned char)(kDeclared | (kind & 0x1F));
        BumpVars();
        return;
    }
    if (detail::IsBoxed(e, n)) { detail::BoxDeclare(e, n, v, (unsigned char)(kind & 0x1F)); BumpVars(); return; }
    e.vars[n] = (kind & 0x0F) ? CoerceToKind<V>(kind, v, n) : v;
    if (kind) e.kinds[n] = kind; else if (!e.kinds.empty()) e.kinds.erase(n);
    BumpVars();
}
namespace detail {
template <class V> bool AssignIn(BasicEnvironment<V>& e, const std::string& n, const V& v) {
    if (e.chunk) {
        const int i = e.SlotOf(n);
        if (i >= 0 && (e.slotState[i] & kDeclared)) {
            if (e.slotState[i] == kDeclared) e.slots[i] = v;
            else StoreTypedSlot<V>(e.slots[i], e.slotState[i], v, n);
            return true;
        }
    }
    auto f = e.vars.find(n);
    if (f == e.vars.end()) {
        if (!e.env.IsMap()) return false;
        unsigned char kind = 0;
        V* b = BoxFind(e.env, n, &kind);   // a variable a lambda keeps
        if (!b) return false;
        if (kind) StoreTypedSlot<V>(*b, (unsigned char)(kDeclared | kind), v, n);
        else *b = v;
        return true;
    }
    if (!e.kinds.empty()) {
        auto k = e.kinds.find(n);
        if (k != e.kinds.end()) {
            if (k->second & KConst) throw RuntimeError("'" + n + "' is const, so it can't change after it's set", 0);
            f->second = (k->second & 0x0F) ? CoerceToKind<V>(k->second, v, n) : v;
            return true;
        }
    }
    f->second = v;
    return true;
}
} // namespace detail
// Every scope on the stack is searched, innermost first, then the globals (dynamic scoping, as in the engine): a
// function also sees the locals of the functions that called it, and a lambda the locals of whoever calls it. Under
// the typed number model a named function's call is a boundary (CallBoundary, design note 194): after it come
// the globals only, as natively. Then the shared statics, then (inside a method) the fields of the object it runs on.
template <class V> void BasicRuntime<V>::Assign(const std::string& n, const V& v) {
    for (auto it = scopes.rbegin(); it != scopes.rend(); ++it) {
        if (detail::AssignIn(*it, n, v)) return;
        if (CallBoundary(*it)) it = std::prev(scopes.rend(), 2);   // next: the globals
    }
    if (statics && detail::AssignIn(*statics, n, v)) return;
    if (auto* f = SelfField(n)) { WriteField(self, *f, v); return; }
    if (SelfProperty(n)) { SetMember(self, n, v, false); return; }   // design note 75: `Hp = 4` in a method runs its `set`
    if (methodClass) if (V* sf = StaticField(methodClass, n)) { *sf = StaticValue(methodClass, n, v); return; }   // a static field of the class
    Global().vars[n] = v;   // a new name becomes a global
}
namespace detail {
template <class V> void FillCache(NameCache* c, const BasicEnvironment<V>& e, const std::string& n, const V* p,
                                  unsigned long long epoch) {
    if (!c) return;
    c->epoch = epoch;
    c->value = const_cast<V*>(p);
    c->writable = e.kinds.empty() || !e.kinds.count(n);
}
inline void FillCache(NameCache* c, void* p, bool writable, unsigned long long epoch) {
    if (!c) return;
    c->epoch = epoch;
    c->value = p;
    c->writable = writable;
}
/// A declared slot named n in e, or -1.
template <class V> int DeclaredSlot(const BasicEnvironment<V>& e, const std::string& n) {
    const int i = e.SlotOf(n);
    return (i >= 0 && (e.slotState[i] & kDeclared)) ? i : -1;
}
} // namespace detail
template <class V> void BasicRuntime<V>::AssignCached(const std::string& n, const V& v, NameCache& cache) {
    for (auto it = scopes.rbegin(); it != scopes.rend(); ++it) {
        if (!detail::AssignIn(*it, n, v)) {
            if (CallBoundary(*it)) it = std::prev(scopes.rend(), 2);   // next: the globals (design note 194)
            continue;
        }
        const int i = it->chunk ? detail::DeclaredSlot(*it, n) : -1;
        if (i >= 0) { detail::FillCache(&cache, &it->slots[i], it->slotState[i] == kDeclared, varEpoch); return; }
        auto f = it->vars.find(n);
        if (f != it->vars.end()) {
            detail::FillCache(&cache, *it, n, &f->second, &*it == &scopes.front() ? GlobalEpochFor(n) : varEpoch);
            return;
        }
        unsigned char kind = 0;
        if (V* b = detail::BoxFind(it->env, n, &kind)) detail::FillCache(&cache, b, kind == 0, varEpoch);
        return;
    }
    if (statics && detail::AssignIn(*statics, n, v)) return;
    if (auto* f = SelfField(n)) { WriteField(self, *f, v); return; }
    if (SelfProperty(n)) { SetMember(self, n, v, false); return; }   // design note 75
    if (methodClass) if (V* sf = StaticField(methodClass, n)) { *sf = StaticValue(methodClass, n, v); return; }
    auto& slot = Global().vars[n];   // a new name becomes a global
    slot = v;
    detail::FillCache(&cache, Global(), n, &slot, GlobalEpochFor(n));
}
template <class V> const V* BasicRuntime<V>::Lookup(const std::string& n, NameCache* cache) const {
    if (scopes.size() > 1 && !localNames.count(n)) {
        // Not a local anywhere: only the globals (scopes[0]) and the statics can hold it.
        auto f = scopes.front().vars.find(n);
        if (f != scopes.front().vars.end()) { detail::FillCache(cache, scopes.front(), n, &f->second, globalEpoch); return &f->second; }
        if (statics && !statics->vars.empty()) { auto g = statics->vars.find(n); if (g != statics->vars.end()) return &g->second; }
        return nullptr;
    }
    for (auto it = scopes.rbegin(); it != scopes.rend(); ++it) {
        if (it->chunk) {
            const int i = detail::DeclaredSlot(*it, n);
            if (i >= 0) { detail::FillCache(cache, &it->slots[i], it->slotState[i] == kDeclared, varEpoch); return &it->slots[i]; }
        }
        if (!it->vars.empty()) {
            auto f = it->vars.find(n);
            if (f != it->vars.end()) {
                detail::FillCache(cache, *it, n, &f->second, &*it == &scopes.front() ? GlobalEpochFor(n) : varEpoch);
                return &f->second;
            }
        }
        if (it->env.IsMap()) {   // a variable a lambda keeps (its own box, then the boxes it was made in)
            unsigned char kind = 0;
            if (V* b = detail::BoxFind(it->env, n, &kind)) { detail::FillCache(cache, b, kind == 0, varEpoch); return b; }
        }
        if (CallBoundary(*it)) it = std::prev(scopes.rend(), 2);   // next: the globals (design note 194)
    }
    if (statics && !statics->vars.empty()) { auto f = statics->vars.find(n); if (f != statics->vars.end()) return &f->second; }
    return nullptr;
}
template <class V> V BasicRuntime<V>::Get(const std::string& n) const {
    if (const V* p = Lookup(n)) return *p;
    if (!selfClass.empty() && const_cast<BasicRuntime*>(this)->SelfField(n)) {
        auto mp = self.AsMap();
        if (!mp) return V{};
        auto it = mp->find(n);
        return it == mp->end() ? V{} : it->second;
    }
    if (SelfProperty(n)) return const_cast<BasicRuntime*>(this)->GetMember(self, n, false);  // `Hp` in a method: its `get`
    if (methodClass) if (V* sf = const_cast<BasicRuntime*>(this)->StaticField(methodClass, n)) return *sf;
    return V{};   // never set: 0
}
template <class V> bool BasicRuntime<V>::Has(const std::string& n) const {
    if (Lookup(n)) return true;
    if (methodClass && const_cast<BasicRuntime*>(this)->StaticField(methodClass, n)) return true;
    return !selfClass.empty() && (const_cast<BasicRuntime*>(this)->SelfField(n) != nullptr || SelfProperty(n));
}

// ---- Statics -----------------------------------------------------------------------------------------------------
template <class V> void BasicRuntime<V>::DefineStatic(const std::string& n, const V& v, unsigned char kind) {
    BumpVars();
    BumpGlobals();
    if (!statics) statics = std::make_shared<Env>();
    if (statics->vars.count(n)) return;   // only the first run sets it
    statics->vars[n] = (kind & 0x0F) ? CoerceToKind<V>(kind, v, n) : v;
    statics->kinds[n] = kind;
}
template <class V> std::shared_ptr<BasicEnvironment<V>> BasicRuntime<V>::SharedStatics(const std::string& source) {
    static std::unordered_map<std::size_t, std::shared_ptr<Env>> all;
    auto& e = all[std::hash<std::string>{}(source)];
    if (!e) e = std::make_shared<Env>();
    return e;
}

// ---- Plain classes -----------------------------------------------------------------------------------------------
template <class V> UserClass* BasicRuntime<V>::ClassOf(const V& inst) {
    auto mp = inst.AsMap();
    if (!mp) return nullptr;
    auto tag = mp->find("__class");
    if (tag == mp->end() || !tag->second.IsString()) return nullptr;
    auto cit = classes.find(tag->second.AsString());
    return cit == classes.end() ? nullptr : const_cast<UserClass*>(cit->second);
}
template <class V> const UserClass* BasicRuntime<V>::FindClass(const std::string& name) const {
    auto it = classes.find(name);
    return it == classes.end() ? nullptr : it->second;
}
template <class V> bool BasicRuntime<V>::ClassImplements(const std::string& type, const std::string& iface) const {
    std::vector<const UserClass*> todo;   // its classes, then the interfaces they name and those extend (design note 156)
    for (const UserClass* c = FindClass(type); c && todo.size() < 64; c = BaseOf(*c)) todo.push_back(c);
    for (std::size_t n = 0; n < todo.size() && n < 256; ++n) {
        if (todo[n]->isInterface && todo[n]->name == iface) return true;
        for (const std::string& i : todo[n]->interfaces) {
            if (i == iface) return true;
            if (const UserClass* ic = FindClass(i)) todo.push_back(ic);
        }
    }
    return false;
}
template <class V> const UserClass* BasicRuntime<V>::BaseOf(const UserClass& c) const {
    return c.base.empty() ? nullptr : FindClass(c.base);
}
template <class V>
const MethodDef* BasicRuntime<V>::FindMethod(const UserClass* c, const std::string& name, const UserClass** owner) const {
    const UserClass* first = c;
    for (int guard = 0; c && guard < 64; c = BaseOf(*c), ++guard) {
        auto it = c->methods.find(name);
        if (it != c->methods.end()) { if (owner) *owner = c; return &it->second; }
    }
    // a default body of an interface it implements (design note 156), the nearest first: its own, then their bases
    std::vector<const UserClass*> todo;
    for (const UserClass* k = first; k && todo.size() < 64; k = BaseOf(*k))
        for (const std::string& i : k->interfaces)
            if (const UserClass* ic = FindClass(i)) todo.push_back(ic);
    for (std::size_t n = 0; n < todo.size() && n < 256; ++n) {
        auto it = todo[n]->methods.find(name);
        if (it != todo[n]->methods.end()) { if (owner) *owner = todo[n]; return &it->second; }
        for (const std::string& b : todo[n]->interfaces)
            if (const UserClass* ic = FindClass(b)) todo.push_back(ic);
    }
    return nullptr;
}
template <class V> const FieldDef* BasicRuntime<V>::FindField(const UserClass* c, const std::string& name,
                                                             const UserClass** owner) const {
    for (int guard = 0; c && guard < 64; c = BaseOf(*c), ++guard)
        for (auto& f : c->fields)
            if (f.name == name) {
                if (owner) *owner = c;
                return &f;
            }
    return nullptr;
}
template <class V> bool BasicRuntime<V>::MaySee(bool isPublic, bool isInternal, const UserClass* owner) const {
    if (isPublic || isInternal) return true;  // internal: the script file is one module
    int guard = 0;
    for (const UserClass* c = methodClass; c && guard < 64; c = BaseOf(*c), ++guard)
        if (c == owner) return true;
    return false;
}
template <class V> void BasicRuntime<V>::Private(const std::string& name, const UserClass& owner) const {
    throw RuntimeError("'" + name + "' is private to " + owner.name + ": only " + owner.name + "'s own code may use it " +
                       "(write `public` before it, or `internal` for the whole script)", 0);
}
template <class V> bool BasicRuntime<V>::HasMethod(const std::string& name) {
    if (selfClass.empty() || name.find('.') != std::string::npos) return false;
    return FindMethod(FindClass(selfClass), name) != nullptr;
}
template <class V> bool BasicRuntime<V>::SelfProperty(const std::string& n) const {
    if (selfClass.empty() || n.find('.') != std::string::npos || !detail::IsClassInstance(self)) return false;
    const UserClass* c = FindClass(selfClass);
    return c && (FindMethod(c, "get_" + n) || FindMethod(c, "set_" + n));
}
template <class V> const FieldDef* BasicRuntime<V>::SelfField(const std::string& n) {
    if (selfClass.empty()) return nullptr;
    return FindField(FindClass(selfClass), n);
}
template <class V> void BasicRuntime<V>::WriteField(const V& inst, const FieldDef& f, const V& v) {
    auto mp = inst.AsMap();
    if (!mp) throw RuntimeError("can't set '" + f.name + "': the object is null", 0);
    if (f.items) { (*mp)[f.name] = detail::TypedCollection<V>(v, f.items); return; }   // design note 131
    if constexpr (detail::HasInt<V>::value) {   // a fixed array field (its default made it one) stays one (note 212)
        auto had = mp->find(f.name);
        if (had != mp->end())
            if (auto old = had->second.AsArray(); old && old->fixed)
                if (auto arr = v.AsArray(); arr && !arr->fixed) {
                    if (arr->size() != old->size())
                        throw RuntimeError("error OS2002: `" + f.name + "` holds " + std::to_string(old->size()) +
                                           " values, found " + std::to_string(arr->size()), 0);
                    V copy = CopyKept(v);
                    copy.AsArray()->fixed = true;
                    copy.AsArray()->itemKind = old->itemKind;
                    had->second = copy;
                    return;
                }
    }
    (*mp)[f.name] = (f.kind & 0x0F) ? CoerceToKind<V>(f.kind, v, f.name) : v;
}
template <class V> V BasicRuntime<V>::GetMember(const V& inst, const std::string& name, bool external) {
    UserClass* c = ClassOf(inst);
    if (!c) throw RuntimeError("no field '" + name + "' on this value", 0);
    const UserClass* fowner = nullptr;
    const FieldDef* f = FindField(c, name, &fowner);
    if (!f) {
        const UserClass* owner = nullptr;
        if (const MethodDef* g = FindMethod(c, "get_" + name, &owner)) {   // a property
            if (external && !MaySee(g->isPublic, g->isInternal, owner)) Private(name, *owner);
            std::vector<V> none;
            return CallMethod(inst, "get_" + name, none, false);
        }
        if (FindMethod(c, "set_" + name)) throw RuntimeError("'" + name + "' on " + c->name + " can only be set", 0);
        throw RuntimeError(c->name + " has no field '" + name + "'", 0);
    }
    if (external && !MaySee(f->isPublic, f->isInternal, fowner)) Private(name, *fowner);
    auto mp = inst.AsMap();
    auto it = mp->find(name);
    return it == mp->end() ? V{} : it->second;
}
template <class V> void BasicRuntime<V>::SetMember(const V& inst, const std::string& name, const V& v, bool external) {
    UserClass* c = ClassOf(inst);
    if (!c) throw RuntimeError("can't set '" + name + "' on this value", 0);
    const UserClass* fowner = nullptr;
    const FieldDef* f = FindField(c, name, &fowner);
    if (!f) {
        const UserClass* sowner = nullptr;
        if (const MethodDef* st = FindMethod(c, "set_" + name, &sowner)) {   // a property
            if (external && !MaySee(st->isPublic, st->isInternal, sowner)) Private(name, *sowner);
            std::vector<V> one{v};
            CallMethod(inst, "set_" + name, one, false);
            return;
        }
        if (FindMethod(c, "get_" + name)) throw RuntimeError("'" + name + "' on " + c->name + " can only be read", 0);
        throw RuntimeError(c->name + " has no field '" + name + "'", 0);
    }
    if (external && !MaySee(f->isPublic, f->isInternal, fowner)) Private(name, *fowner);
    WriteField(inst, *f, v);
}
namespace detail {
// Runs `fn` with `self` set to an object, and puts the old one back afterwards (also when it throws).
template <class V> struct SelfScope {
    BasicRuntime<V>& r; V prev; std::string prevClass; const UserClass* prevMethodClass;
    SelfScope(BasicRuntime<V>& rt, const V& inst, const std::string& cls, const UserClass* methodCls = nullptr)
        : r(rt), prev(rt.self), prevClass(rt.selfClass), prevMethodClass(rt.methodClass) {
        r.self = inst; r.selfClass = cls; r.methodClass = methodCls ? methodCls : rt.FindClass(cls);
    }
    ~SelfScope() { r.self = prev; r.selfClass = prevClass; r.methodClass = prevMethodClass; }
    SelfScope(const SelfScope&) = delete;
    SelfScope& operator=(const SelfScope&) = delete;
};
} // namespace detail
template <class V> V BasicRuntime<V>::CallMethod(const V& inst, const std::string& method, std::vector<V>& args, bool external) {
    UserClass* c = ClassOf(inst);
    if (!c) throw RuntimeError("no method '" + method + "' on this value", 0);
    const UserClass* owner = nullptr;
    const MethodDef* md = FindMethod(c, method, &owner);
    if (!md) {
        const UserClass* fowner = nullptr;
        if (const FieldDef* f = FindField(c, method, &fowner)) {
            if (external && !MaySee(f->isPublic, f->isInternal, fowner)) Private(method, *fowner);
            auto mp = inst.AsMap();
            auto it = mp->find(method);
            V fv = it == mp->end() ? V{} : it->second;
            if (detail::IsCallableValue(fv)) return CallValue(fv, args);   // a lambda or an event kept in a field
        }
        V derived;
        if (DerivedMethod(inst, c, method, args, derived)) return derived;
        throw RuntimeError(c->name + " has no method '" + method + "'", 0);
    }
    if (external && !MaySee(md->isPublic, md->isInternal, owner)) Private(method, *owner);
    detail::SelfScope<V> scope(*this, inst, c->name, owner);
    FunctionDecl& decl = const_cast<MethodDef*>(md)->decl;
    if (decl.name.empty()) decl.name = owner->name + "." + method;
    return Invoke(decl, args, nullptr);
}
template <class V> V BasicRuntime<V>::MakeInstance(const std::string& type, std::vector<V>& args,
                                                   const std::vector<std::string>* names) {
    detail::CallDepthGuard guard(CallDepth(), limits.maxCallDepth, [&] { return "new " + type; });
    auto cit = classes.find(type);
    if (cit == classes.end()) throw RuntimeError("no class named '" + type + "'", 0);
    UserClass& c = *const_cast<UserClass*>(cit->second);
    V inst = V::MakeMap();
    if (HasDestructor(&c)) {   // when its last reference goes, its fields wait in `dying` for the destructor
        using Map = typename V::Map;
        std::weak_ptr<Dying> to = dying;
        inst = V(std::shared_ptr<Map>(new Map(), [to](Map* m) {
            if (auto d = to.lock()) d->Add(std::move(*m));
            delete m;
        }));
    }
    (*inst.AsMap())["__class"] = V{type};
    // `Box<long> { v = 5 }`, `Box<long>(5)` (design note 153): the type arguments come last, named "__tp_<name>"
    std::vector<std::string> typeArgs, ownNames;
    if (names && !c.typeParams.empty()) {
        ownNames = *names;
        typeArgs.assign(c.typeParams.size(), std::string());
        while (!ownNames.empty() && ownNames.back().compare(0, 5, "__tp_") == 0 && !args.empty()) {
            for (std::size_t t = 0; t < c.typeParams.size(); ++t)
                if (ownNames.back() == "__tp_" + c.typeParams[t]) typeArgs[t] = args.back().IsString() ? args.back().AsString() : "";
            ownNames.pop_back();
            args.pop_back();
        }
        names = &ownNames;
    }
    if constexpr (detail::HasInt<V>::value) {   // the object keeps its type arguments for its methods (design note 213)
        std::string joined;
        bool any = false;
        for (std::size_t t = 0; t < typeArgs.size(); ++t) {
            joined += (t ? "\x1f" : "") + typeArgs[t];
            any = any || !typeArgs[t].empty();
        }
        if (any) (*inst.AsMap())["__targs"] = V{joined};
    }
    struct TypedFields {   // once the object is made, each field written as a type parameter is converted
        const UserClass& c; V& inst; const std::vector<std::string>& types;
        void Apply() const {
            if (types.empty()) return;
            for (const FieldDef& f : c.fields)
                if (f.typeParam >= 0 && (std::size_t)f.typeParam < types.size()) {
                    auto& slotV = (*inst.AsMap())[f.name];
                    const std::string& t = types[(std::size_t)f.typeParam];
                    slotV = IsNullish(slotV) && !f.HasInit() ? detail::GenericZero<V>(t) : detail::GenericArg<V>(t, slotV);
                }
        }
    } typedFields{c, inst, typeArgs};
    // `P { x = 1 }` (design note 127): the parser marks a struct literal with the first name "{"
    const bool literal = names && !names->empty() && (*names)[0] == "{";
    // The fields of the classes it extends first (the furthest base first), each starting value worked out with
    // `self` the new object.
    std::vector<const UserClass*> chain;
    for (const UserClass* k = &c; k && chain.size() < 64; k = BaseOf(*k)) chain.push_back(k);
    for (auto k = chain.rbegin(); k != chain.rend(); ++k) {
        detail::SelfScope<V> scope(*this, inst, type, *k);
        for (auto& f : (*k)->fields) {
            V v = f.HasInit() ? EvalCode(f.init.get(), f.initCode) : DefaultForKind<V>(f.kind);
            if (f.kind & 0x0F) v = CoerceToKind<V>(f.kind, v, f.name);
            if (f.items) v = detail::TypedCollection<V>(std::move(v), f.items);   // design note 131
            (*inst.AsMap())[f.name] = std::move(v);
        }
    }
    if (literal) {   // the fields by name, as natively: no constructor runs, every field without a starting value is set
        if (!c.base.empty())
            throw RuntimeError("`" + type + " { .. }` sets the fields of a class that extends none; " + type + " extends " + c.base, 0);
        std::vector<V> values(args.begin() + 1, args.end());
        std::vector<std::string> fieldNames(names->begin() + 1, names->end());
        FromFields(c, inst, values, &fieldNames);
        typedFields.Apply();
        return inst;
    }
    // Its constructor for this many values; a class with no constructors of its own uses its base's.
    const UserClass* withCtors = &c;
    while (withCtors && withCtors->ctors.empty() && !withCtors->base.empty()) withCtors = BaseOf(*withCtors);
    if (!withCtors) withCtors = &c;
    auto ct = withCtors->ctors.find((int)args.size());
    if (ct == withCtors->ctors.end())  // a constructor with default values may take fewer (design note 75, as native)
        for (auto it = withCtors->ctors.begin(); it != withCtors->ctors.end(); ++it) {
            const FunctionDecl& d = it->second.decl;
            if (d.params.size() < args.size()) continue;
            bool fits = true;
            for (std::size_t i = args.size(); i < d.params.size() && fits; ++i)
                fits = d.HasDefault(i) || (names && std::find(names->begin(), names->end(), d.params[i]) != names->end());
            if (fits && (ct == withCtors->ctors.end() || it->first < ct->first)) ct = it;
        }
    if (ct != withCtors->ctors.end()) {
        // design note 75: a constructor is private unless written otherwise (only the class's own code uses it)
        if (!MaySee(ct->second.isPublic, ct->second.isInternal, withCtors)) {
            const std::string who = withCtors->name;
            throw RuntimeError(who + "'s constructor is private: only " + who + "'s own code may make objects with it "
                               "(write `public` before `constructor`, or `internal` for the whole script)", 0);
        }
        detail::SelfScope<V> scope(*this, inst, type, withCtors);
        FunctionDecl& decl = const_cast<MethodDef&>(ct->second).decl;
        if (decl.name.empty()) decl.name = withCtors->name;
        if (!typeArgs.empty() && withCtors == &c)   // `Cell<double>(2)`: a parameter written `T x` takes T's type (note 153)
            for (std::size_t a = 0, next = 0; a < args.size(); ++a) {
                const std::string nm = names && a < names->size() ? (*names)[a] : std::string();
                std::size_t i = nm.empty() ? next++ : std::find(decl.params.begin(), decl.params.end(), nm) - decl.params.begin();
                if (i < decl.paramTypeParam.size() && decl.paramTypeParam[i] >= 0 && !(decl.paramTypeParam[i] & 0x40) &&
                    (std::size_t)decl.paramTypeParam[i] < typeArgs.size())
                    args[a] = detail::GenericArg<V>(typeArgs[(std::size_t)decl.paramTypeParam[i]], args[a]);
            }
        Invoke(decl, args, names);
    } else if (!args.empty() && withCtors->ctors.empty() && c.base.empty()) {
        FromFields(c, inst, args, names);   // `P(1, 2)`, `P(y: 2)`: no constructor, made from its fields (as natively)
    } else if (!args.empty() || !withCtors->ctors.empty()) {
        throw RuntimeError(type + " has no constructor that takes " + std::to_string(args.size()) +
                           (args.size() == 1 ? " value" : " values"), 0);
    }
    typedFields.Apply();
    return inst;
}
// A class with no constructor (and no base) made from values for its fields, as the native compiler makes a struct or
// class with none (owner point 4, design note 125; okayscript/native/src/Check.cpp): the values in the fields' order,
// then by name (`P(1, y: 2)`); a field left out keeps its starting value, and one with none must be given; the code
// making it must be allowed to see each field it sets (point 3).
template <class V> void BasicRuntime<V>::FromFields(const UserClass& c, V& inst, std::vector<V>& args,
                                                   const std::vector<std::string>* names) {
    std::vector<bool> given(c.fields.size(), false);
    auto put = [&](std::size_t i, const V& v) {
        const FieldDef& f = c.fields[i];
        if (given[i]) throw RuntimeError("the field `" + f.name + "` of " + c.name + " is given twice", 0);
        if (!MaySee(f.isPublic, f.isInternal, &c)) Private(f.name, c);
        given[i] = true;
        WriteField(inst, f, v);
    };
    std::size_t next = 0;
    for (std::size_t a = 0; a < args.size(); ++a) {
        const std::string name = names && a < names->size() ? (*names)[a] : std::string();
        if (name.empty()) {
            if (next >= c.fields.size()) {
                std::string list;
                for (const FieldDef& f : c.fields) list += (list.empty() ? "" : ", ") + f.name;
                throw RuntimeError("`" + c.name + "(..)` is made from its fields in order (" + list + "): it takes at most " +
                                   std::to_string(c.fields.size()) + (c.fields.size() == 1 ? " argument" : " arguments") +
                                   ", got " + std::to_string(args.size()), 0);
            }
            put(next++, args[a]);
            continue;
        }
        std::size_t i = 0;
        while (i < c.fields.size() && c.fields[i].name != name) ++i;
        if (i == c.fields.size()) throw RuntimeError(c.name + " has no field `" + name + "`", 0);
        put(i, args[a]);
    }
    for (std::size_t i = 0; i < c.fields.size(); ++i)
        if (!given[i] && !c.fields[i].HasInit())
            throw RuntimeError("field `" + c.fields[i].name + "` of " + c.name + " is not set (and has no starting value)", 0);
}
// `v with { y = 0 }` (design note 127, as natively): a new object of v's struct with v's fields, those named changed
// (each set as `p.y = 0` sets it: its declared type converts the value; a field the calling code may not see is
// refused). `vals` holds each name as text, then its value. The copy runs no constructor (natively a struct value).
template <class V> V BasicRuntime<V>::WithFields(const V& v, std::vector<V>& vals) {
    if (!detail::IsClassInstance(v))
        throw RuntimeError(std::string("`with` makes a copy of an object with some fields changed, not of ") + detail::ValueKindName(v), 0);
    const UserClass* c = FindClass(v.AsMap()->at("__class").AsString());
    if (!c) throw RuntimeError("`with`: this object's class is not known", 0);
    if (!c->isStruct)   // as natively (OS2107): a class object is shared, so a changed copy is not what it means
        throw RuntimeError(c->name + " is a class (its values refer to one shared object): `with` copies only struct "
                           "values (make a new object with " + c->name + "(..))", 0);
    V copy = V::MakeMap();
    *copy.AsMap() = *v.AsMap();
    for (auto& kv : *copy.AsMap()) kv.second = CopyKept(kv.second);   // its struct fields and fixed arrays too (notes 129, 212)
    std::vector<std::string> seen;
    for (std::size_t i = 0; i + 1 < vals.size(); i += 2) {
        const std::string name = vals[i].AsString();
        if (std::find(seen.begin(), seen.end(), name) != seen.end())
            throw RuntimeError("the field `" + name + "` is changed twice in this `with`", 0);
        seen.push_back(name);
        const FieldDef* f = nullptr;
        const UserClass* owner = c;
        for (int guard = 0; owner && !f && guard < 64; owner = f ? owner : BaseOf(*owner), ++guard)
            for (const FieldDef& fd : owner->fields) if (fd.name == name) f = &fd;
        if (!f) throw RuntimeError(c->name + " has no field `" + name + "`", 0);
        if (!MaySee(f->isPublic, f->isInternal, owner)) Private(name, *owner);
        WriteField(copy, *f, vals[i + 1]);
    }
    return copy;
}
template <class V> V BasicRuntime<V>::CopyStruct(const V& v) {
    auto m = v.AsMap();
    if (!m) return v;
    if (OptionalState(v) == 2) {   // a `T?` holds its own copy of a struct (design note 135)
        const V item = OptionalItem(v);
        const V copied = CopyStruct(item);
        return copied.AsMap() == item.AsMap() ? v : MakeOptional(&copied);
    }
    auto tag = m->find("__class");
    if (tag == m->end() && m->count("__copies")) {   // a library object that is a value natively (a Rng, a DateTime)
        V copy = V::MakeMap();
        *copy.AsMap() = *m;
        return copy;
    }
    if (tag == m->end() || !tag->second.IsString()) return v;
    const UserClass* c = FindClass(tag->second.AsString());
    if (!c || !c->isStruct) return v;
    detail::CallDepthGuard guard(CallDepth(), limits.maxCallDepth, [&] { return "a copy of " + c->name; });
    V copy = V::MakeMap();
    auto& into = *copy.AsMap();
    into = *m;
    for (auto& kv : into)
        if (kv.second.IsMap() || kv.second.IsArray()) kv.second = CopyKept(kv.second);
    return copy;
}
template <class V> V BasicRuntime<V>::CopyKept(const V& v) {
    if constexpr (detail::HasInt<V>::value) {
        if (auto arr = v.AsArray(); arr && arr->fixed) {   // a fixed array is a value (T-29, design note 212)
            V copy = V::MakeArray();
            auto& into = *copy.AsArray();
            into.reserve(arr->size());
            for (const V& item : *arr) into.push_back(item.IsMap() || item.IsArray() ? CopyKept(item) : item);
            into.itemKind = arr->itemKind;
            into.fixed = true;
            return copy;
        }
    }
    return v.IsMap() ? CopyStruct(v) : v;
}
template <class V> bool BasicRuntime<V>::GuardWalk(const std::string& path, int kind, V& obj) {
    std::size_t at = 0, dot = path.find('.');
    std::string first = path.substr(0, dot);
    if (kind == 2) {   // the `this` of a struct method: `this.a`, or a field written alone (`a.x`)
        obj = self;
        if (first == "this") first.clear();
    } else {
        if (!Has(first)) return false;
        obj = Get(first);
        first.clear();
        // a List or Map a parameter or a `foreach` name holds (not in a struct) is read only too, as natively: `ref`
        // lends it to be changed (design note 139)
        if (dot == std::string::npos && detail::IsPlainCollection(obj)) return true;
    }
    const UserClass* c = ClassOf(obj);
    if (!c || !c->isStruct) return false;
    for (;;) {
        std::string part;
        if (!first.empty()) { part = first; first.clear(); }
        else if (dot == std::string::npos) return true;
        else {
            at = dot + 1;
            dot = path.find('.', at);
            part = path.substr(at, dot == std::string::npos ? std::string::npos : dot - at);
        }
        auto m = obj.AsMap();
        if (!m) return false;
        auto f = m->find(part);
        if (f == m->end()) return false;   // a property: what its accessor does is its own
        const V next = f->second;
        obj = next;
        const UserClass* k = ClassOf(obj);
        if (k && !k->isStruct) return false;   // a class object: its fields can be changed through any reference
    }
}
template <class V> void BasicRuntime<V>::GuardEnd(bool on, const V& obj, const std::string& root, int kind,
                                                  const std::string* method, int line) {
    if (!on) return;
    const UserClass* c = ClassOf(obj);
    if (method) {
        if (!c) {   // `xs.Add(1)` on a List or Map that can only be read (design note 139)
            if (!detail::IsPlainCollection(obj) || !detail::ChangesCollection(*method)) return;
        } else {
            if (!c->isStruct) return;
            auto m = c->methods.find(*method);
            if (m == c->methods.end() || !m->second.decl.refThis) return;
        }
    } else if (c ? !c->isStruct : !(obj.IsArray() || obj.IsMap())) {
        return;
    }
    const std::string name = root.substr(0, root.find('.'));
    std::string msg;
    if (kind == 2) msg = "error OS2006: this method borrows `this` to read: write `ref this` to change it";
    else if (kind == 1)
        msg = "error OS2006: `" + name + "` is a `foreach` name: it can be read, not changed (change the item through "
              "the list, `xs[i] = ..`)";
    else
        msg = "error OS2006: `" + name + "` is a parameter: it can be read, not changed (`ref` lends it to be changed)";
    throw RuntimeError(msg, Ln(line));
}
template <class V> bool BasicRuntime<V>::HasDestructor(const UserClass* c) const {
    for (int guard = 0; c && guard < 64; c = BaseOf(*c), ++guard)
        if (c->methods.count("~")) return true;
    return false;
}
template <class V> void BasicRuntime<V>::RunDestructorsNow() {
    struct Running {   // one loop at a time: a destructor's own calls do not start another
        bool& on;
        explicit Running(bool& b) : on(b) { on = true; }
        ~Running() { on = false; }
    } running(runningDestructors);
    typename V::Map fields;
    while (dying->Take(fields)) {
        auto tag = fields.find("__class");
        const UserClass* c = tag != fields.end() && tag->second.IsString() ? FindClass(tag->second.AsString()) : nullptr;
        if (!c) continue;
        const std::string type = c->name;
        // The object again, for `this` in the destructor (made without the deleter: a destructor runs once). Its own
        // class's destructor first, then those of the classes it extends.
        V obj(std::make_shared<typename V::Map>(std::move(fields)));
        fields = typename V::Map();
        for (int guard = 0; c && guard < 64; c = BaseOf(*c), ++guard) {
            auto it = c->methods.find("~");
            if (it == c->methods.end()) continue;
            detail::SelfScope<V> scope(*this, obj, type, c);
            FunctionDecl& decl = const_cast<MethodDef&>(it->second).decl;
            if (decl.name.empty()) decl.name = c->name + ".destructor";
            std::vector<V> none;
            Invoke(decl, none, nullptr);
        }
    }
}
template <class V> V* BasicRuntime<V>::StaticField(const UserClass* c, const std::string& name) {
    for (int guard = 0; c && guard < 64; c = BaseOf(*c), ++guard) {
        const FieldDef* f = nullptr;
        for (auto& sf : c->staticFields) if (sf.name == name) f = &sf;
        if (!f) continue;
        V& box = classStatics[c->name];
        if (!box.AsMap()) {   // first use: every static field of the class gets its starting value
            box = V::MakeMap();
            detail::SelfScope<V> scope(*this, V{}, c->name, c);
            for (auto& sf : c->staticFields) {
                V v = sf.HasInit() ? EvalCode(sf.init.get(), sf.initCode) : DefaultForKind<V>(sf.kind);
                if (sf.kind & 0x0F) v = CoerceToKind<V>(sf.kind, v, sf.name);
                if (sf.items) v = detail::TypedCollection<V>(std::move(v), sf.items);   // design note 135
                (*box.AsMap())[sf.name] = std::move(v);
            }
        }
        return &(*box.AsMap())[name];
    }
    return nullptr;
}
template <class V> V BasicRuntime<V>::StaticValue(const UserClass* c, const std::string& name, const V& v) {
    if (!detail::TypedNumbersOn()) return v;   // the engine's rules: stored as given, as before
    for (int guard = 0; c && guard < 64; c = BaseOf(*c), ++guard)
        for (const FieldDef& sf : c->staticFields)
            if (sf.name == name) {   // design note 135: the declared type converts, a List<T> checks its items
                V out = (sf.kind & 0x0F) ? CoerceToKind<V>(sf.kind, v, sf.name) : v;
                return sf.items ? detail::TypedCollection<V>(std::move(out), sf.items) : out;
            }
    return v;
}
template <class V> bool BasicRuntime<V>::CallStatic(const std::string& cls, const std::string& method, std::vector<V>& args, V& out) {
    for (const UserClass* c = FindClass(cls); c; c = BaseOf(*c)) {
        auto it = c->staticMethods.find(method);
        if (it == c->staticMethods.end()) continue;
        detail::SelfScope<V> scope(*this, V{}, c->name, c);
        out = Invoke(it->second.decl, args, nullptr);
        return true;
    }
    return false;
}
template <class V> bool BasicRuntime<V>::ClassOperator(Tok op, const V& a, const V& b, V& out) {
    const char* sym = nullptr;
    switch (op) {
        case Tok::Plus: sym = "operator+"; break; case Tok::Minus: sym = "operator-"; break;
        case Tok::Star: sym = "operator*"; break; case Tok::Slash: sym = "operator/"; break;
        case Tok::Percent: sym = "operator%"; break; case Tok::Eq: sym = "operator=="; break;
        case Tok::Ne: sym = "operator!="; break; case Tok::Lt: sym = "operator<"; break;
        case Tok::Gt: sym = "operator>"; break; case Tok::Le: sym = "operator<="; break;
        case Tok::Ge: sym = "operator>="; break;
        default: return false;
    }
    for (const V* side : {&a, &b}) {
        const UserClass* c = ClassOf(*side);
        for (; c; c = BaseOf(*c)) {
            auto it = c->staticMethods.find(sym);
            if (it == c->staticMethods.end()) continue;
            std::vector<V> args{a, b};
            detail::SelfScope<V> scope(*this, V{}, c->name, c);
            out = Invoke(it->second.decl, args, nullptr);
            return true;
        }
    }
    // The native spelling (design note 191, as natively Check.cpp OperatorCall): a method of the left side with a fixed
    // name. `a + b` is a.Plus(b) (Minus, Times, Divide, Remainder), `a == b` a.Equals(b) (`!=` its opposite), and
    // `a < b` a.Compare(b) < 0 (`<= > >=` the same way).
    if (!detail::IsClassInstance(a)) return false;
    const char* method = nullptr;
    switch (op) {
        case Tok::Plus: method = "Plus"; break; case Tok::Minus: method = "Minus"; break;
        case Tok::Star: method = "Times"; break; case Tok::Slash: method = "Divide"; break;
        case Tok::Percent: method = "Remainder"; break; case Tok::Eq: case Tok::Ne: method = "Equals"; break;
        case Tok::Lt: case Tok::Gt: case Tok::Le: case Tok::Ge: method = "Compare"; break;
        default: return false;
    }
    const bool derived = detail::TypedNumbersOn() &&
                         ListsInterface(ClassOf(a), std::string(method) == "Equals" ? "Equality" : "Ordered") &&
                         (std::string(method) == "Equals" || std::string(method) == "Compare");
    if (!FindMethod(ClassOf(a), method) && !derived) {
        // natively OS2012 while compiling; the engine's rules keep their old answer
        if (detail::TypedNumbersOn() && op != Tok::Eq && op != Tok::Ne && !b.IsString())
            throw RuntimeError(std::string("error OS2012: `") + (sym + 8) + "` on " + ClassOf(a)->name +
                               " needs a method `" + method + "` (operators on structs are methods with fixed names: Plus, "
                               "Minus, Times, Divide, Remainder, Negate, Equals and Compare)", 0);
        return false;
    }
    if (detail::TypedNumbersOn()) OperatorShape(ClassOf(a), method, sym + 8);   // OS2065, as natively (note 197)
    std::vector<V> args{b};
    V r = CallMethod(a, method, args, true);
    if (op == Tok::Eq) out = V{r.AsBool()};
    else if (op == Tok::Ne) out = V{!r.AsBool()};
    else if (op == Tok::Lt || op == Tok::Gt || op == Tok::Le || op == Tok::Ge) {
        const double n = r.AsFloat();
        out = V{op == Tok::Lt ? n < 0 : op == Tok::Gt ? n > 0 : op == Tok::Le ? n <= 0 : n >= 0};
    } else out = std::move(r);
    return true;
}
// The shape a method must have to be an operator (natively Check.cpp OperatorCall, OS2065; design note 197): one
// parameter (none for Negate, `[ ]`'s Get one index) read through `this`, not `ref this`; Equals returns bool, Compare
// a signed whole number. `op` is the operator's spelling for the message.
template <class V> void BasicRuntime<V>::OperatorShape(const UserClass* c, const char* method, const char* op) {
    const UserClass* owner = nullptr;
    const MethodDef* m = FindMethod(c, method, &owner);
    if (!m) return;
    const FunctionDecl& d = m->decl;
    const std::string display = (owner ? owner->name : c->name) + "." + method;
    const std::string name(method);
    const bool unary = name == "Negate";
    if (d.params.size() != (unary ? 0u : 1u) || d.refThis || (name == "Get") != d.refResult)
        throw RuntimeError("error OS2065: `" + display + "` cannot be the `" + op + "` operator: it is written `function " +
                           name + (name == "Get" ? "(this, I index) -> T`" : unary ? "(this) -> T`" : "(this, T other) -> T`"), 0);
    const unsigned char k = (unsigned char)(d.returnKind & 0x0F);
    if (name == "Equals" && k != KBool)
        throw RuntimeError("error OS2065: `" + display + "` cannot be the `" + op + "` operator: it must return bool", 0);
    if (name == "Compare" && k != KInt && (k < KI8 || k > KI64))
        throw RuntimeError("error OS2065: `" + display + "` cannot be the `" + op + "` operator: it must return a signed "
                           "integer (below 0, 0 or above 0)", 0);
}
template <class V> bool BasicRuntime<V>::NegateObject(V& v) {
    if constexpr (detail::HasInt<V>::value) {   // `-d` of a dynamic (design note 236)
        if (dyn::IsDynamic(v) && detail::TypedNumbersOn()) { v = dyn::Negate(v); return true; }
    }
    if (classes.empty() || !detail::IsClassInstance(v) || !FindMethod(ClassOf(v), "Negate")) return false;
    if (detail::TypedNumbersOn()) OperatorShape(ClassOf(v), "Negate", "-");   // design note 197
    std::vector<V> none;   // `-a` is a.Negate() (design note 191, as natively)
    v = CallMethod(v, "Negate", none, true);
    return true;
}
template <class V> bool BasicRuntime<V>::IsType(const V& v, const std::string& type) {
    if (detail::IsClassInstance(v)) {
        for (const UserClass* c = ClassOf(v); c; c = BaseOf(*c)) if (c->name == type) return true;
        if (const UserClass* c = ClassOf(v); c && ClassImplements(c->name, type)) return true;   // an interface (note 156)
        return type == "object";
    }
    if (type == "null") return IsNullish(v) && !v.IsBool();
    // `T?` (design notes 135, 138); under the engine's rules, which have no `T?`, None is its null and Has anything else
    if (type == "None") return OptionalState(v) == 1 || (IsNullish(v) && !v.IsBool());
    if (type == "Has") return detail::TypedNumbersOn() ? OptionalState(v) == 2 : !(IsNullish(v) && !v.IsBool());
    if (type == "number" || type == "float" || type == "double") return v.IsNumber();
    if (type == "int" || type == "long" || type == "short" || type == "signed char" || type == "unsigned char" ||
        type == "unsigned short" || type == "unsigned int" || type == "unsigned long") {
        if (detail::IntOf(v)) return true;
        if (!v.IsNumber()) return false;
        const float f = v.AsFloat();
        return f == std::floor(f);
    }
    if (type == "string" || type == "string_view" || type == "text") return v.IsString();
    if (type == "bool") return v.IsBool();
    if (type == "vector" || type == "Vector3" || type == "Vector2") return v.IsVec3();
    if (type == "function") return IsLambda(v) || detail::IsCallableValue(v);
    if (type == "event") { auto m = v.AsMap(); return m && m->count("__event"); }
    if (type == "task") { auto m = v.AsMap(); return m && m->count("__task"); }   // design note 73
    if (type == "list" || type == "List" || type == "array") return v.IsArray();
    if (type == "map" || type == "Dictionary") {
        auto m = v.AsMap();
        return m && !m->count("__lambda") && !m->count("__fn") && !m->count("__event") && !m->count("__gen") && !m->count("__task");
    }
    if (type == "generator") return GeneratorOf(v) != nullptr;
    if (type == "object") return v.IsObject();
    if (!FindClass(type))
        throw RuntimeError("'is " + type + "': there is no class or kind of value named " + type +
                           " (kinds: number, int, string, bool, list, map, function, event, vector, null)", 0);
    return false;
}
template <class V> V BasicRuntime<V>::BinarySlow(Tok op, const V& a, const V& b) {
    if (op == Tok::Is) return V{IsType(a, b.AsString())};
    // An object's own event (`obj.Died += f` / `-= f`): its listener list changes and the event stays itself.
    if ((op == Tok::Plus || op == Tok::Minus) && detail::IsCallableValue(b))
        if (auto m = a.AsMap()) {
            auto subs = m->find("__subs");
            if (subs != m->end() && m->count("__event")) {
                if (op == Tok::Plus) detail::EventAdd(*m, b);
                else detail::EventUnsubscribe(*m, b);
                return a;
            }
        }
    if (!classes.empty() && (detail::IsClassInstance(a) || detail::IsClassInstance(b))) {
        V out;
        if (ClassOperator(op, a, b, out)) return out;
        if (op == Tok::Plus && (a.IsString() || b.IsString())) return V{detail::JoinText(Text(a), Text(b))};
    }
    return detail::Arith<V>(op, a, b);
}
template <class V> bool BasicRuntime<V>::SortObjects(const V& v, const std::string& m, std::vector<V>& a) {
    auto items = v.AsArray();
    if (m != "Sort" || !a.empty() || !items || items->empty() || classes.empty() || !detail::TypedNumbersOn()) return false;
    for (const V& x : *items) if (!detail::IsClassInstance(x)) return false;
    detail::IntroSort(*items, [this](const V& x, const V& y) {   // as natively: SortItems (design note 226)
        V less;
        return ClassOperator(Tok::Lt, x, y, less) && less.AsBool();
    });
    return true;
}
template <class V> bool BasicRuntime<V>::ListsInterface(const UserClass* c, const char* iface) {
    return c && std::find(c->interfaces.begin(), c->interfaces.end(), iface) != c->interfaces.end();
}
template <class V> bool BasicRuntime<V>::DerivedMethod(const V& inst, const UserClass* c, const std::string& method,
                                                     std::vector<V>& args, V& out) {
  if constexpr (!detail::HasInt<V>::value) {
    (void)inst; (void)c; (void)method; (void)args; (void)out;
    return false;
  } else {
    if (!detail::TypedNumbersOn() || !c) return false;
    auto obj = inst.AsMap();
    if (!obj) return false;
    auto field = [&](const V& o, const std::string& name) {
        auto m = o.AsMap();
        auto f = m ? m->find(name) : m->end();
        return m && f != m->end() ? f->second : V{};
    };
    // a field that is a struct without the method the interface needs: natively OS2132 when it compiles
    auto needs = [&](const V& x, const FieldDef& f, const char* m, const char* iface) {
        const UserClass* fc = detail::IsClassInstance(x) ? ClassOf(x) : nullptr;
        if (fc && !FindMethod(fc, m) && !ListsInterface(fc, iface))
            throw RuntimeError("error OS2132: " + c->name + "." + f.name + " is a " + fc->name + ", which has no `" + m +
                               "` (list " + iface + " on " + fc->name + ", or write " + m + ")", 0);
    };
    if (method == "Equals" && args.size() == 1 && ListsInterface(c, "Equality")) {   // every field equal
        for (const FieldDef& f : c->fields) {
            needs(field(inst, f.name), f, "Equals", "Equality");
            if (!BinarySlow(Tok::Eq, field(inst, f.name), field(args[0], f.name)).AsBool()) { out = V{false}; return true; }
        }
        out = V{true};
        return true;
    }
    if (method == "Compare" && args.size() == 1 && ListsInterface(c, "Ordered")) {   // the first field that differs
        int r = 0;
        for (const FieldDef& f : c->fields) {
            const V x = field(inst, f.name), y = field(args[0], f.name);
            needs(x, f, "Compare", "Ordered");
            if (detail::IsClassInstance(x)) {
                std::vector<V> one{y};
                r = (int)CallMethod(x, "Compare", one, true).AsNumber();
            } else {
                r = BinarySlow(Tok::Lt, x, y).AsBool() ? -1 : BinarySlow(Tok::Gt, x, y).AsBool() ? 1 : 0;
            }
            if (r != 0) break;
        }
        out = V::Int(r < 0 ? -1 : r > 0 ? 1 : 0, IntKind::I32);
        return true;
    }
    if (method == "Hash" && args.empty() && ListsInterface(c, "Hashing")) {   // h * 31 + each field's Hash, wrapping
        // a value's Hash as natively: a struct's own (or the one Hashing makes), a List's or array's (its count, then
        // h * 31 + each item's), a plain enum case's (its index), a number's, bool's, char's or text's (okay.hash)
        std::function<bool(const V&, std::uint64_t&)> hashOf = [&](const V& x, std::uint64_t& out) -> bool {
            if (detail::IsClassInstance(x)) {
                std::vector<V> none;
                const V r = CallMethod(x, "Hash", none, true);
                const std::int64_t* p = detail::IntOf(r);
                out = p ? (std::uint64_t)*p : 0;
                return true;
            }
            if (auto items = x.AsArray()) {
                std::uint64_t h = items->size();
                for (const V& item : *items) {
                    std::uint64_t ih = 0;
                    if (!hashOf(item, ih)) return false;
                    h = h * 31 + ih;
                }
                out = h;
                return true;
            }
            if (auto m = x.AsMap(); m && m->count("__enum")) {   // okay.core's EnumHash: the case's index, then its values
                std::uint64_t h = 0;
                if (auto v = m->find("value"); v != m->end())
                    if (const std::int64_t* p = detail::IntOf(v->second)) h = (std::uint64_t)*p;
                if (auto items = m->find("items"); items != m->end())
                    if (auto xs = items->second.AsArray())
                        for (const V& item : *xs) {
                            std::uint64_t ih = 0;
                            if (!hashOf(item, ih)) return false;
                            h = h * 31 + ih;
                        }
                out = h;
                return true;
            }
            return detail::NumberOrTextHash(x, out);
        };
        std::uint64_t h = 0;
        for (const FieldDef& f : c->fields) {
            needs(field(inst, f.name), f, "Hash", "Hashing");
            std::uint64_t fh = 0;
            if (!hashOf(field(inst, f.name), fh))
                throw RuntimeError("error OS2132: " + c->name + "." + f.name + " has no Hash, which Hashing needs", 0);
            h = h * 31 + fh;
        }
        out = V::Int((std::int64_t)h, IntKind::U64);
        return true;
    }
    if (method == "Copy" && args.empty() && ListsInterface(c, "Copying")) {   // each field copied
        V copy = V::MakeMap();
        for (const auto& kv : *obj) {
            V x = kv.second;
            if (detail::IsClassInstance(x) && ListsInterface(ClassOf(x), "Copying")) {
                std::vector<V> none;
                x = CallMethod(x, "Copy", none, true);
            } else if (auto items = x.AsArray()) {
                V list = V::MakeArray();
                *list.AsArray() = *items;
                x = list;
            }
            (*copy.AsMap())[kv.first] = x;
        }
        out = copy;
        return true;
    }
    return false;
  }
}
template <class V> std::string BasicRuntime<V>::Text(const V& v) {
    if (!classes.empty() && detail::IsClassInstance(v)) {
        const UserClass* k = ClassOf(v);
        // a struct that lists okay.core's Text (T-60, design note 224): its own AppendText, or `Name { field = value, .. }`
        // with each field's text, as natively
        if (k && detail::TypedNumbersOn() && std::find(k->interfaces.begin(), k->interfaces.end(), "Text") != k->interfaces.end()) {
            if (FindMethod(k, "AppendText")) {
                V mark = V::MakeMap();   // `ref out` (design note 139)
                (*mark.AsMap())["__ref"] = V{std::string()};
                std::vector<V> args{mark};
                const V r = CallMethod(v, "AppendText", args, true);
                if (auto m = r.AsMap()) {
                    auto out = m->find("__out");
                    if (out != m->end())
                        if (auto list = out->second.AsArray(); list && !list->empty()) return (*list)[0].AsString();
                }
                return std::string();
            }
            auto obj = v.AsMap();
            std::string t = k->name + " {";
            for (std::size_t i = 0; i < k->fields.size(); ++i) {
                t += i ? ", " : " ";
                t += k->fields[i].name + " = ";
                auto f = obj ? obj->find(k->fields[i].name) : obj->end();
                if (obj && f != obj->end()) t += Text(f->second);
            }
            return t + " }";
        }
        if (FindMethod(k, "ToString")) {
            std::vector<V> none;
            return CallMethod(v, "ToString", none, true).AsString();
        }
        if (k && k->isStruct && detail::TypedNumbersOn())   // natively refused while compiling (OS2002, OS2150)
            throw RuntimeError("error OS2150: " + k->name + " has no text form: list `Text` on the struct to have its text "
                               "made from its fields, or write AppendText", 0);
    }
    if (!classes.empty() && detail::TypedNumbersOn())
        if (auto items = v.AsArray()) {   // a List or tuple that holds struct values: each by its own text
            bool objects = false;
            for (const V& x : *items) if (detail::IsClassInstance(x)) { objects = true; break; }
            if (objects) {
                const bool tuple = detail::IsTupleArray(*items, 0);
                std::string t = tuple ? "(" : "[";
                for (std::size_t i = 0; i < items->size(); ++i) t += (i ? ", " : "") + Text((*items)[i]);
                return t + (tuple ? ")" : "]");
            }
        }
    return v.AsString();
}
template <class V> V BasicRuntime<V>::CallSuper(const std::string& name, std::vector<V>& args, int line) {
    const UserClass* here = methodClass;
    const UserClass* base = here ? BaseOf(*here) : nullptr;
    if (!base || !detail::IsClassInstance(self))
        throw RuntimeError("'" + name + "' only works in a method of a class that extends another", line);
    if (name == "super") {   // the base's constructor, on this object
        const UserClass* withCtors = base;
        while (withCtors && withCtors->ctors.empty() && !withCtors->base.empty()) withCtors = BaseOf(*withCtors);
        auto ct = withCtors ? withCtors->ctors.find((int)args.size()) : base->ctors.end();
        if (!withCtors || ct == withCtors->ctors.end()) {
            if (args.empty()) return V{};
            throw RuntimeError(base->name + " has no constructor that takes " + std::to_string(args.size()) +
                               (args.size() == 1 ? " value" : " values"), line);
        }
        detail::SelfScope<V> scope(*this, self, selfClass, withCtors);
        FunctionDecl& decl = const_cast<MethodDef&>(ct->second).decl;
        if (decl.name.empty()) decl.name = withCtors->name;
        return Invoke(decl, args, nullptr);
    }
    const std::string method = name.substr(6);   // super.Method
    const UserClass* owner = nullptr;
    const MethodDef* md = FindMethod(base, method, &owner);
    if (!md) throw RuntimeError(base->name + " has no method '" + method + "'", line);
    detail::SelfScope<V> scope(*this, self, selfClass, owner);
    FunctionDecl& decl = const_cast<MethodDef*>(md)->decl;
    if (decl.name.empty()) decl.name = owner->name + "." + method;
    return Invoke(decl, args, nullptr);
}

// ---- Events ------------------------------------------------------------------------------------------------------
namespace detail {
// An event's handlers (design notes 73 and 232): "__subs" the handlers in the order they were added, "__ids" their
// numbers (0: removed while an emit runs), "__last" the last number given, "__emitting" the emits running over it.
// While one runs a removed handler is blanked out, so the indexes stay; the outermost emit erases it.
template <class M> std::int64_t EventAdd(M& m, const typename M::mapped_type& fn) {
    using V = typename M::mapped_type;
    V& subs = m["__subs"];
    if (!subs.AsArray()) subs = V::MakeArray();
    V& ids = m["__ids"];
    if (!ids.AsArray()) {
        ids = V::MakeArray();
        for (std::size_t i = 0; i < subs.AsArray()->size(); ++i) ids.AsArray()->push_back(MakeInt<V>((std::int64_t)i + 1));
    }
    V& last = m["__last"];
    std::int64_t id = (std::int64_t)NumOf(last);
    if (id < (std::int64_t)ids.AsArray()->size()) id = (std::int64_t)ids.AsArray()->size();
    ++id;
    last = MakeInt<V>(id);
    subs.AsArray()->push_back(fn);
    ids.AsArray()->push_back(MakeInt<V>(id));
    return id;
}
template <class M> void EventDrop(M& m, std::size_t i) {
    using V = typename M::mapped_type;
    auto subs = m["__subs"].AsArray();
    auto ids = m["__ids"].AsArray();
    if (m.count("__emitting")) {
        (*subs)[i] = V{};
        if (ids && i < ids->size()) (*ids)[i] = MakeInt<V>(0);
        return;
    }
    subs->erase(subs->begin() + (std::ptrdiff_t)i);
    if (ids && i < ids->size()) ids->erase(ids->begin() + (std::ptrdiff_t)i);
}
template <class V> bool SameListener(const V& a, const V& b);
/// `-= f` and Unsubscribe(f): the most recently added handler that is the same function value; false when none is.
template <class M> bool EventUnsubscribe(M& m, const typename M::mapped_type& fn) {
    auto subs = m["__subs"].AsArray();
    if (!subs) return false;
    for (std::size_t i = subs->size(); i-- > 0;)
        if (IsCallableValue((*subs)[i]) && SameListener((*subs)[i], fn)) {
            EventDrop(m, i);
            return true;
        }
    return false;
}
template <class V> bool SameListener(const V& a, const V& b) {
    auto ma = a.AsMap(), mb = b.AsMap();
    if (!ma || !mb) return false;
    if (ma->count("__lambda") && mb->count("__lambda")) return (*ma)["__lambda"].AsFloat() == (*mb)["__lambda"].AsFloat();
    if (ma->count("__fn") && mb->count("__fn")) return (*ma)["__fn"].AsString() == (*mb)["__fn"].AsString();
    return false;
}
} // namespace detail
template <class V> void BasicRuntime<V>::AddSub(const std::string& event, const V& fn) { subs.push_back(Sub{event, fn}); }
template <class V> void BasicRuntime<V>::RemoveSub(const std::string& event, const V& fn) {
    auto canon = [&](const std::string& n) { return canonEvent ? canonEvent(n) : n; };
    const std::string c = canon(event);
    for (std::size_t i = subs.size(); i-- > 0;)   // the most recent one that is the same (design note 73)
        if (canon(subs[i].name) == c && detail::SameListener(subs[i].fn, fn)) {
            if (fireDepth > 0) subs[i].fn = V{};   // an emit is running: blanked out, erased when it ends
            else subs.erase(subs.begin() + (std::ptrdiff_t)i);
            return;
        }
}
template <class V> bool BasicRuntime<V>::HasSub(const std::string& event) const {
    auto canon = [&](const std::string& n) { return canonEvent ? canonEvent(n) : n; };
    const std::string c = canon(event);
    for (const auto& s : subs) if (canon(s.name) == c && detail::IsCallableValue(s.fn)) return true;
    return false;
}
template <class V> void BasicRuntime<V>::FireSubs(const std::string& event, std::vector<V>& args) {
    auto canon = [&](const std::string& n) { return canonEvent ? canonEvent(n) : n; };
    const std::string c = canon(event);
    // design note 73: one added while this runs is not called by it; one removed while it runs is blanked out (not
    // called if it has not run yet) and erased when the outermost run ends
    struct Depth {
        BasicRuntime& rt;
        explicit Depth(BasicRuntime& r) : rt(r) { ++rt.fireDepth; }
        ~Depth() {
            if (--rt.fireDepth > 0) return;
            auto& v = rt.subs;
            v.erase(std::remove_if(v.begin(), v.end(), [](const Sub& s) { return !detail::IsCallableValue(s.fn); }), v.end());
        }
    } depth(*this);
    const std::size_t n = subs.size();
    for (std::size_t i = 0; i < n && i < subs.size(); ++i) {
        const Sub s = subs[i];
        if (canon(s.name) != c || !detail::IsCallableValue(s.fn)) continue;
        auto m = s.fn.AsMap();
        if (!m) continue;
        if (m->count("__fn")) {
            const std::string fn = (*m)["__fn"].AsString();
            if (functions.count(fn)) CallFunction(fn, args);   // the script's own function, even when a builtin has its name
            continue;
        }
        if (IsLambda(s.fn)) CallLambda(s.fn, args);
    }
}

template <class V> void BasicRuntime<V>::CountIteration(long long& n, const char* what) const {
    detail::ChargeStep();
    if (limits.maxLoopIterations > 0 && ++n > limits.maxLoopIterations)
        throw LimitError(LimitError::Kind::LoopIterations, std::string(what) + " exceeded iteration limit", 0);
}

// ---- Dotted names ------------------------------------------------------------------------------------------------
template <class V> V BasicRuntime<V>::GetDotted(const std::string& name, bool& ok) {
    ok = true;
    V out;
    if (hooks && hooks->ReadName(*this, name, out)) return out;
    const auto dot = name.rfind('.');
    if (dot != std::string::npos) {
        const std::string base = name.substr(0, dot), prop = name.substr(dot + 1);
        if (base == "this" && detail::IsClassInstance(self)) return GetMember(self, prop, false);
        if (base.find('.') == std::string::npos) {
            if (!classes.empty() && !Has(base))   // ClassName.field: a static field
                if (const UserClass* c = FindClass(base)) if (V* sf = StaticField(c, prop)) return *sf;
            if (Has(base)) {
                const V bv = Get(base);
                if (detail::IsClassInstance(bv)) return GetMember(bv, prop, true);
                if (hooks && hooks->GetMember(*this, bv, prop, out)) return out;
                if (detail::ValueProperty<V>(bv, prop, out)) return out;
                if (hooks && hooks->GetMemberLast(*this, bv, prop, out)) return out;
            }
        } else {
            bool inner = false;
            const V bv = GetDotted(base, inner);
            if (inner && detail::IsClassInstance(bv)) return GetMember(bv, prop, true);
            if (inner && hooks && hooks->GetMember(*this, bv, prop, out)) return out;
            if (inner && detail::ValueProperty<V>(bv, prop, out)) return out;
            if (inner && hooks && hooks->GetMemberLast(*this, bv, prop, out)) return out;
        }
    }
    ok = false;
    return V{};
}
template <class V> bool BasicRuntime<V>::SetDotted(const std::string& name, const V& v) {
    const auto dot = name.rfind('.');
    if (dot == std::string::npos) return false;
    const std::string base = name.substr(0, dot), field = name.substr(dot + 1);
    if (base.find('.') == std::string::npos) {
        if (base == "this" && detail::IsClassInstance(self)) { SetMember(self, field, v, false); return true; }
        if (!classes.empty() && !Has(base))
            if (const UserClass* c = FindClass(base)) if (V* sf = StaticField(c, field)) { *sf = StaticValue(c, field, v); return true; }
        if (Has(base) && detail::IsClassInstance(Get(base))) { SetMember(Get(base), field, v, true); return true; }
    }
    if (hooks && hooks->WriteName(*this, name, v)) return true;
    V bv;
    if (base.find('.') == std::string::npos) {
        if (!Has(base)) return false;
        bv = Get(base);
    } else {
        bool ok = false;
        bv = GetDotted(base, ok);
        if (!ok) return false;
    }
    if (auto m = bv.AsMap()) { (*m)[field] = v; return true; }   // m.key = v
    // v.x = 3 on a variable holding a vector
    if (base.find('.') == std::string::npos && field.size() == 1 && (field[0] == 'x' || field[0] == 'y' || field[0] == 'z')) {
        auto vec = bv.AsVec3();
        if (field[0] == 'x') vec.x = v.AsFloat(); else if (field[0] == 'y') vec.y = v.AsFloat(); else vec.z = v.AsFloat();
        Assign(base, V{vec});
        return true;
    }
    return false;
}

// ---- Calls -------------------------------------------------------------------------------------------------------

template <class V> bool BasicRuntime<V>::IsLambda(const V& v) { return detail::IsLambdaValue(v); }

template <class V>
V BasicRuntime<V>::Invoke(const FunctionDecl& fn, std::vector<V>& args, const std::vector<std::string>* names) {
    return Invoke(fn, args.data(), args.size(), names);
}
namespace detail {
/// Parameter i of a call: its slot, value and (for `int dmg`) type rule. A parameter a lambda in the body keeps
/// (no slot) goes in the frame's box.
template <class V> void BindParam(BasicRuntime<V>& rt, const Chunk& code, Frame<V>& frame, std::size_t i, V&& v,
                                  unsigned char kind, const std::string& name) {
    const int at = code.paramSlot[i];
    if (at < 0) { BoxDeclare(rt.scopes.back(), name, v, kind); return; }
    if (!kind) { Settle(v); frame.slots[at] = std::move(v); frame.state[at] = kDeclared; return; }
    frame.slots[at] = (kind & 0x0F) ? CoerceToKind<V>(kind, v, name) : std::move(v);
    frame.state[at] = (unsigned char)(kDeclared | (kind & 0x1F));
}
/// Default argument i of a function (worked out in the called function's frame, so it sees the parameters before it).
template <class V> V DefaultArg(BasicRuntime<V>& rt, const FunctionDecl& fn, std::size_t i) {
    if (fn.defaultCode.size() <= i) fn.defaultCode.resize(fn.defaults.size() > i ? fn.defaults.size() : i + 1);
    return rt.EvalCode(i < fn.defaults.size() ? fn.defaults[i].get() : nullptr, fn.defaultCode[i]);
}
} // namespace detail

template <class V>
V BasicRuntime<V>::Invoke(const FunctionDecl& fn, const V* args, std::size_t argc, const std::vector<std::string>* names) {
    V ret = InvokeCall(fn, args, argc, names);
    RunDestructors();   // the call's locals have ended: objects only they held run their destructors now
    return ret;
}
template <class V>
V BasicRuntime<V>::InvokeCall(const FunctionDecl& fn, const V* args, std::size_t argc, const std::vector<std::string>* names) {
    auto what = [&fn] { return fn.name + "()"; };
    detail::CallDepthGuard depthGuard(CallDepth(), limits.maxCallDepth, what);
    const Chunk& code = CodeFor(fn.params, fn.body, fn.code, fn.isAsync, &fn);
    detail::Frame<V> frame(code);   // the locals: slots, not a scope map
    const int callerLine = curLine, callerCol = curCol;
    scopes.push_back(Env{});
    scopes.back().fnName = &fn.name; scopes.back().callerLine = callerLine; scopes.back().callerCol = callerCol;
    frame.Attach(scopes.back(), code);
    if (!code.boxNames.empty()) { scopes.back().env = V::MakeMap(); scopes.back().boxed = &code.boxNames; }
    BumpVars();
    detail::PopScope<V> pop{*this};
    const std::size_t np = fn.params.size();
    // A generic function's call (design note 153): its arguments in their places and the type `-> T` stands for. Kept
    // apart so a plain call builds none of it (design note 197: three empty containers per call were 1% of a call loop).
    struct GenericCall {
        std::string resultType;
        std::vector<char> present;
        std::vector<V> slot;
    };
    std::unique_ptr<GenericCall> generic;
    if (!fn.typeParams.empty()) {
        generic = std::make_unique<GenericCall>();
        std::vector<V> given(args, args + argc);
        detail::PlaceArgs<V>(fn.params, given, names, generic->present, generic->slot, what());
        generic->resultType = detail::BindTypeParams<V>(fn, generic->slot, generic->present, argc,
            [this](const std::string& t, const char* m) { return ClassHasMethod(t, m); },
            [this](const std::string& t, const std::string& i) { return ClassImplements(t, i); });
    }
    if (!fn.paramIface.empty())   // `Shape s` (design note 156): checked where the call is
        for (std::size_t i = 0, next = 0; i < argc; ++i) {
            const std::string nm = names && i < names->size() ? (*names)[i] : std::string();
            const std::size_t p = nm.empty() ? next++ : (std::size_t)(std::find(fn.params.begin(), fn.params.end(), nm) - fn.params.begin());
            if (p < fn.paramIface.size() && !fn.paramIface[p].empty()) IfaceValue(args[i], fn.paramIface[p]);
        }
    // A method of a generic struct (`struct Box<T>`, design note 213): its `T x` and `-> T` take the type its object
    // was made with (kept in the object as "__targs"), as natively each copy of the struct has its own methods
    std::vector<std::string> classTypes;
    if constexpr (detail::HasInt<V>::value) {
        if (fn.typeParams.empty() && (fn.resultTypeParam >= 0 || !fn.paramTypeParam.empty()) && detail::TypedNumbersOn())
            if (auto m = self.AsMap()) {
                auto t = m->find("__targs");
                if (t != m->end() && t->second.IsString()) {
                    const std::string all = t->second.AsString();
                    for (std::size_t a = 0, b; a <= all.size(); a = b + 1) {
                        b = all.find('\x1f', a);
                        if (b == std::string::npos) b = all.size();
                        classTypes.push_back(all.substr(a, b - a));
                    }
                }
            }
    }
    auto classTyped = [&](std::size_t i, V v) {
        if (classTypes.empty() || i >= fn.paramTypeParam.size()) return v;
        const signed char tp = fn.paramTypeParam[i];
        if (tp < 0 || (tp & 0x40) || (std::size_t)tp >= classTypes.size() || classTypes[(std::size_t)tp].empty()) return v;
        return detail::GenericArg<V>(classTypes[(std::size_t)tp], v);
    };
    if (!names && !generic) {
        // Positional arguments (nearly every call): bind them straight, no slot lists.
        for (std::size_t i = 0; i < np; ++i) {
            const unsigned char k = i < fn.paramKinds.size() ? fn.paramKinds[i] : 0;
            V v;
            if (i < argc) v = args[i].IsMap() || fn.IsRefParam(i) ? detail::RefArgument(fn, i, args[i], k) : args[i];
            else if (fn.IsRefParam(i)) detail::RefArgument(fn, i, V{}, k);   // a `ref` parameter left out
            else if (fn.HasDefault(i)) v = detail::DefaultArg(*this, fn, i);
            else if (k) v = DefaultForKind<V>(k);
            if (i < fn.paramItems.size() && fn.paramItems[i]) v = detail::TypedCollection<V>(std::move(v), fn.paramItems[i], true);
            if (!classTypes.empty()) v = classTyped(i, std::move(v));
            detail::BindParam(*this, code, frame, i, std::move(v), k, fn.params[i]);
        }
    } else {
        std::vector<char> present;
        std::vector<V> slot;
        if (generic) {
            present.swap(generic->present);
            slot.swap(generic->slot);
        } else {
            std::vector<V> given(args, args + argc);
            detail::PlaceArgs<V>(fn.params, given, names, present, slot, what());
        }
        for (std::size_t i = 0; i < np; ++i) {
            const unsigned char k = i < fn.paramKinds.size() ? fn.paramKinds[i] : 0;
            V v;
            if (present[i]) v = slot[i].IsMap() || fn.IsRefParam(i) ? detail::RefArgument(fn, i, slot[i], k) : slot[i];
            else if (fn.IsRefParam(i)) detail::RefArgument(fn, i, V{}, k);
            else if (fn.HasDefault(i)) v = detail::DefaultArg(*this, fn, i);
            else v = k ? DefaultForKind<V>(k) : V{};
            if (i < fn.paramItems.size() && fn.paramItems[i]) v = detail::TypedCollection<V>(std::move(v), fn.paramItems[i], true);
            if (!classTypes.empty()) v = classTyped(i, std::move(v));
            detail::BindParam(*this, code, frame, i, std::move(v), k, fn.params[i]);
        }
    }
    BumpVars();   // the parameters are new names in this scope
    if (code.generator) {   // a `yield value` in it: the call makes a generator, the body runs as it is asked
        curLine = callerLine; curCol = callerCol;
        return MakeGenerator(fn.code, frame.slots, frame.state, frame.n, scopes.back().env, scopes.back().boxed);
    }
    if (code.async) {   // an async function: the call makes a task, run by the scheduler (design note 73)
        curLine = callerLine; curCol = callerCol;
        return StartTask(NewGenerator(fn.code, frame.slots, frame.state, frame.n, scopes.back().env, scopes.back().boxed));
    }
    V ret;
    // A stray break/continue (no loop around it) ends the function, like return.
    if (RunChunk(code, frame.slots, frame.state) == Flow::Return) ret = std::move(retVal);
    curLine = callerLine; curCol = callerCol;
    if (fn.returnKind & 0x0F) ret = CoerceToKind<V>(fn.returnKind, ret, what());
    if (generic && !generic->resultType.empty()) ret = detail::GenericArg<V>(generic->resultType, ret);
    if (!classTypes.empty() && fn.resultTypeParam >= 0 && (std::size_t)fn.resultTypeParam < classTypes.size() &&
        !classTypes[(std::size_t)fn.resultTypeParam].empty())
        ret = detail::GenericArg<V>(classTypes[(std::size_t)fn.resultTypeParam], ret);
    if (fn.paramRef.empty()) return ret;
    // `ref` parameters (design note 139): their last values go back with the result, one per argument of the call,
    // for the caller's code to write into its places (__ref_result, __ref_out)
    V outs = V::MakeArray();
    outs.AsArray()->resize(argc);
    for (std::size_t i = 0; i < np; ++i) {
        if (!fn.IsRefParam(i)) continue;
        std::size_t at = i;
        if (names) {   // the argument that named it, or the one in its place
            std::size_t positional = 0;
            while (positional < names->size() && (*names)[positional].empty()) ++positional;
            if (i >= positional)
                for (at = positional; at < names->size() && (*names)[at] != fn.params[i]; ++at) {}
        }
        if (at >= argc) continue;
        const int s = i < code.paramSlot.size() ? code.paramSlot[i] : -1;
        V last;
        if (s >= 0) last = frame.slots[(std::size_t)s];
        else if (auto box = scopes.back().env.AsMap()) {
            auto f = box->find(fn.params[i]);
            if (f != box->end()) last = f->second;
        }
        (*outs.AsArray())[at] = std::move(last);
    }
    return detail::RefResult(std::move(ret), std::move(outs));
}

template <class V> V BasicRuntime<V>::ClosureOf(const V& f) const {
    if (closures.empty()) return V{};
    auto m = f.AsMap();
    if (!m) return V{};
    auto it = closures.find(m.get());
    if (it == closures.end() || it->second.fn.expired()) return V{};
    return it->second.env;
}

template <class V> V BasicRuntime<V>::CallFunction(const std::string& name, std::vector<V>& args,
                                                   const std::vector<std::string>* names) {
    auto f = functions.find(name);
    if (f != functions.end() && !HasMethod(name)) return Invoke(*f->second, args, names);
    return Call(name, args, names);
}

template <class V>
V BasicRuntime<V>::Call(const std::string& name, std::vector<V>& args, const std::vector<std::string>* names, int line) {
    line = Ln(line);
    if (methodClass && name.compare(0, 5, "super") == 0 && (name.size() == 5 || name[5] == '.'))
        return CallSuper(name, args, line);   // super(args) / super.Method(args)
    // The program's own names before the library's builtins, as natively (design note 140); a native the host
    // defined still comes first (the embedding API's rule).
    if (scriptFunctionsFirst && (natives.empty() || !natives.count(name))) {
        if (HasMethod(name)) return CallMethod(self, name, args, false);
        auto f = functions.find(name);
        if (f != functions.end()) return Invoke(*f->second, args, names);
        if (name.find('.') == std::string::npos && builtins.count(name) && Has(name)) {
            const V held = Get(name);   // `var sum = (a) => ..`: the variable, not the library's `sum`
            if (IsLambda(held)) return CallLambda(held, args, names);
            if (detail::IsCallableValue(held)) return CallValue(held, args, names);
            throw RuntimeError("'" + name + "' is " + detail::ValueKindName(held) + ", not a function, so it can't be called", line);
        }
    }
    {
        auto bi = builtins.find(name);
        if (bi != builtins.end() && (natives.empty() || !natives.count(name))) {
            if (detail::AnyNamed(names) && !namedArgBuiltins.count(name))
                throw RuntimeError("'" + name + "' doesn't take named arguments", line);
            const std::vector<std::string>* prev = activeArgNames;
            activeArgNames = names;
            struct Restore { const std::vector<std::string>*& p; const std::vector<std::string>* v; ~Restore() { p = v; } } restore{activeArgNames, prev};
            return bi->second(args);
        }
        auto nat = natives.empty() ? natives.end() : natives.find(name);
        if (nat != natives.end()) {
            if (detail::AnyNamed(names)) throw RuntimeError("'" + name + "' doesn't take named arguments", line);
            const BasicNative<V>& n = nat->second;
            if (!n.arity.Accepts(args.size()))
                throw RuntimeError(name + "() takes " + n.arity.Describe() + ", got " + std::to_string(args.size()), line);
            BasicArgs<V> a(*this, name, args, line);
            try {
                return n.fn(a);
            } catch (const ScriptError&) {
                throw;
            } catch (const std::exception& e) {   // a C++ error inside a native is a script error on this line
                throw RuntimeError(name + "(): " + e.what(), line);
            }
        }
        if (HasMethod(name)) return CallMethod(self, name, args, false);   // inside a method, its class's own first
        auto f = functions.find(name);
        if (f != functions.end()) return Invoke(*f->second, args, names);
        if (!selfClass.empty() && name.find('.') == std::string::npos && detail::IsClassInstance(self) && SelfField(name)) {
            // inside a method: a field holding a lambda or the object's own event (`Died(name)`)
            auto it = self.AsMap()->find(name);
            if (it != self.AsMap()->end() && detail::IsCallableValue(it->second)) { const V fv = it->second; return CallValue(fv, args, names); }
        }

        // `name.Method(...)` on a variable: s.ToUpper(), xs.Add(3), m.ContainsKey("a").
        const auto dot = name.rfind('.');
        if (dot != std::string::npos && dot > 0) {
            const std::string base = name.substr(0, dot), method = name.substr(dot + 1);
            bool ok = false;
            V obj;
            if (base.find('.') == std::string::npos) {
                if (base == "this" && detail::IsClassInstance(self)) { obj = self; ok = true; }
                else if (Has(base)) { obj = Get(base); ok = true; }
            }
            V out;
            if (!ok && !classes.empty() && base.find('.') == std::string::npos && CallStatic(base, method, args, out))
                return out;   // ClassName.Method(args)
            if (!ok) obj = GetDotted(base, ok);
            if (ok && QueryMethod(obj, method, args, out)) return out;   // a query step (design note 231)
            if (ok && EventMethod(obj, method, args, out)) return out;   // an event's Count, Subscribe .. (design note 232)
            if (ok && detail::IsClassInstance(obj)) return CallMethod(obj, method, args, true);
            if constexpr (detail::HasInt<V>::value) {   // okay.dynamic's methods (design note 236)
                if (ok && dyn::IsDynamic(obj) && detail::TypedNumbersOn()) {
                    try {
                        return dyn::Method(obj, method, args);
                    } catch (RuntimeError& e) {
                        if (e.line == 0) e.line = line;
                        throw;
                    }
                }
            }
            if (ok && hooks && hooks->CallMember(*this, obj, method, args, out)) return out;
            if (ok && GeneratorMethod(obj, method, args, out)) return out;
            if (ok && TaskMethod(obj, method, args, out)) return out;
            if (ok && !obj.IsString() && !obj.IsArray() && LibraryMethod(obj, method, args, out)) return out;
            if (ok && obj.AsMap()) {   // a lambda kept in a map (m.handler(1)), a module's function (mod.add(1, 2))
                auto it = obj.AsMap()->find(method);
                if (it != obj.AsMap()->end() && detail::IsCallableValue(it->second)) return CallValue(it->second, args, names);
            }
            detail::LambdaInvoker<V> inv = [this](const V& fv, std::vector<V>& xs) { return CallLambda(fv, xs); };
            if (ok && SortObjects(obj, method, args)) return V{};
            if (ok && detail::CallValueMethod<V>(obj, method, args, out, &inv)) return out;
            if (ok && (obj.IsString() || obj.IsArray()) && LibraryMethod(obj, method, args, out)) return out;   // after its own
            if (ok && !obj.IsObject() && base.find('.') == std::string::npos && Has(base)) {   // a script variable
                V hostOut;
                if (hooks && hooks->CallUnknown(*this, name, args, hostOut)) return hostOut;
                if (auto lm = obj.AsMap(); lm && lm->count("__okay"))   // a library module (`import okay.math`)
                    throw RuntimeError("`" + base + "." + method + "` is not in okay." + (*lm)["__okay"].AsString() +
                                       " (in the script VM)", line);
                throw RuntimeError("'" + method + "' isn't a method of " + base + " (" + detail::ValueKindName(obj) + ")", line);
            }
        }
        if (Has(name)) {   // Action f = () => ...; f(); a local function; an event (`event Hit` ... Hit(3))
            const V held = Get(name);
            if (IsLambda(held)) return CallLambda(held, args, names);
            if (detail::IsCallableValue(held)) return CallValue(held, args, names);
            V out;
            if (!(hooks && hooks->CallUnknown(*this, name, args, out)))
                throw RuntimeError("'" + name + "' is " + detail::ValueKindName(held) + ", not a function, so it can't be called", line);
            return out;
        }
        V out;
        if (hooks && hooks->CallUnknown(*this, name, args, out)) return out;
        if (name == "delay") return Delay(args, line);   // a task that ends after this many milliseconds (design note 73)
        if (name == "__iface_value" && args.size() == 2) return IfaceValue(args[0], args[1].AsString());
        throw RuntimeError("call to undefined function '" + name + "'", line);
    }
}
// `Shape s = v` and a parameter `Shape s` (design note 156): v must be an object that implements the interface (or
// nothing); natively OS2062 / OS2002.
template <class V> V BasicRuntime<V>::IfaceValue(const V& v, const std::string& iface) {
    const UserClass* c = detail::IsClassInstance(v) ? ClassOf(v) : nullptr;
    if (c && !IsType(v, iface))
        throw RuntimeError("error OS2062: expected " + iface + ", found " + c->name + ", which does not implement it (write `" +
                           (c->isStruct ? "struct " : "class ") + c->name + " : " + iface + "`)", 0);
    if (!detail::IsClassInstance(v) && !IsNullish(v) && !(v.AsMap() && v.AsMap()->count("__optional"))) {
        bool lit = false;
        const std::string t = detail::GenericTypeOf(v, lit);
        throw RuntimeError("error OS2002: expected " + iface + ", found " + (t.empty() ? std::string(detail::ValueKindName(v)) : t), 0);
    }
    return v;
}

template <class V> V BasicRuntime<V>::CallLambda(const V& f, std::vector<V>& args, const std::vector<std::string>* names) {
    V ret = CallLambdaBody(f, args, names);
    RunDestructors();   // as Invoke
    return ret;
}
template <class V> V BasicRuntime<V>::CallLambdaBody(const V& f, std::vector<V>& args, const std::vector<std::string>* names) {
    auto m = f.AsMap();
    if (!m) throw RuntimeError("not a function", 0);
    auto it = m->find("__lambda");
    if (it == m->end()) throw RuntimeError("not a function", 0);
    if (BasicRuntime* other = ModuleOf(f)) return other->CallLambda(f, args, names);   // made in another module
    auto lb = lambdas.find(detail::SafeInt(it->second.AsFloat()));
    if (lb == lambdas.end()) throw RuntimeError("lambda is no longer available", 0);
    detail::CallDepthGuard depthGuard(CallDepth(), limits.maxCallDepth, [] { return std::string("a lambda"); });
    const int callerLine = curLine, callerCol = curCol;
    const std::shared_ptr<const LambdaProto> proto = lb->second;   // kept alive while it runs
    const auto& ps = proto->params;
    std::vector<char> present;
    std::vector<V> slot;
    detail::PlaceArgs<V>(ps, args, names, present, slot, "lambda");
    const Chunk& code = *proto->body;
    detail::Frame<V> frame(code);
    V closure = ClosureOf(f);   // the box of the code it was made in (closures)
    scopes.push_back(Env{});
    scopes.back().fnName = &detail::LambdaScopeName();
    scopes.back().callerLine = callerLine; scopes.back().callerCol = callerCol;
    frame.Attach(scopes.back(), code);
    if (!code.boxNames.empty()) {
        scopes.back().env = V::MakeMap();
        if (closure.IsMap()) (*scopes.back().env.AsMap())["__up"] = closure;
        scopes.back().boxed = &code.boxNames;
    } else {
        scopes.back().env = std::move(closure);
    }
    BumpVars();
    detail::PopScope<V> pop{*this};
    for (std::size_t i = 0; i < ps.size(); ++i) {
        V v;
        if (present[i]) v = slot[i];
        else if (i < proto->defaults.size() && proto->defaults[i]) { RunChunk(*proto->defaults[i]); v = std::move(retVal); }
        if (detail::TypedNumbersOn()) {   // `(long n, List<int> xs) =>` (design note 135; the engine's rules: as before)
            if (i < proto->paramKinds.size() && proto->paramKinds[i]) v = CoerceToKind<V>(proto->paramKinds[i], v, ps[i]);
            if (i < proto->paramItems.size() && proto->paramItems[i]) v = detail::TypedCollection<V>(std::move(v), proto->paramItems[i], true);
        }
        Define(ps[i], v);
    }
    if (code.generator) {
        curLine = callerLine; curCol = callerCol;
        return MakeGenerator(proto->body, frame.slots, frame.state, frame.n, scopes.back().env, scopes.back().boxed);
    }
    V ret;
    if (RunChunk(code, frame.slots, frame.state) == Flow::Return) ret = std::move(retVal);
    curLine = callerLine; curCol = callerCol;
    return ret;
}

template <class V> V BasicRuntime<V>::CallValue(const V& fn, std::vector<V>& args, const std::vector<std::string>* names) {
    if (IsLambda(fn)) return CallLambda(fn, args, names);
    if (auto m = fn.AsMap()) {
        auto it = m->find("__fn");
        if (it != m->end()) {
            if (BasicRuntime* other = ModuleOf(fn)) return other->Call(it->second.AsString(), args, names);   // a module's
            return Call(it->second.AsString(), args, names);
        }
    }
    if (fn.IsString()) return Call(fn.AsString(), args, names);
    if (auto m = fn.AsMap()) {   // an event (`event Hit`): calling it raises it
        auto it = m->find("__event");
        if (it != m->end()) {
            EmitEvent(fn, args, curLine);   // the same as `emit` (design note 73)
            return V{};
        }
    }
    throw RuntimeError(std::string("not a function (") + detail::ValueKindName(fn) + ")", 0);
}

// ---- Natives -----------------------------------------------------------------------------------------------------
template <class V> void BasicArgs<V>::Fail(const std::string& message) const { throw RuntimeError(m_name + "(): " + message, m_line); }
template <class V> void BasicArgs<V>::Need(std::size_t i, const char* type) const {
    if (i >= m_values.size()) Fail("argument " + std::to_string(i + 1) + " is missing (" + type + " expected)");
    Fail("argument " + std::to_string(i + 1) + " must be " + type + ", got " + detail::ValueKindName(m_values[i]));
}
template <class V> double BasicArgs<V>::Number(std::size_t i) const {
    if (i >= m_values.size() || !m_values[i].IsNumber()) Need(i, "a number");
    return m_values[i].AsFloat();
}
template <class V> std::string BasicArgs<V>::String(std::size_t i) const {
    if (i >= m_values.size() || !m_values[i].IsString()) Need(i, "text");
    return m_values[i].AsString();
}
template <class V> bool BasicArgs<V>::Bool(std::size_t i) const {
    if (i >= m_values.size() || !m_values[i].IsBool()) Need(i, "true/false");
    return m_values[i].AsBool();
}
template <class V>
typename std::decay_t<decltype(std::declval<V>().AsArray())> BasicArgs<V>::List(std::size_t i) const {
    if (i >= m_values.size() || !m_values[i].AsArray()) Need(i, "a list");
    return m_values[i].AsArray();
}
template <class V>
typename std::decay_t<decltype(std::declval<V>().AsMap())> BasicArgs<V>::Map(std::size_t i) const {
    if (i >= m_values.size() || !m_values[i].AsMap()) Need(i, "a map");
    return m_values[i].AsMap();
}
template <class V> V BasicArgs<V>::Call(const V& fn, std::vector<V> args) const {
    try {
        return m_rt.CallValue(fn, args);
    } catch (ScriptError& e) {
        if (e.line == 0) e.line = m_rt.Ln(m_line);
        throw;
    }
}

} // namespace okayscript
