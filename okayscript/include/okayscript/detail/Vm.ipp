#pragma once
// The OkayScript stack machine: runs a Chunk (Bytecode.hpp) for any value type V. Written for this project. It is the
// only way OkayScript runs: each instruction does what its node means (the helpers in detail/Eval.ipp). Calls,
// return, break and continue are plain control flow, no C++ exceptions; a runtime error is a RuntimeError, and one
// raised inside a try body goes to its catch through the handler TryBegin set up.
#include "okayscript/detail/Runtime.ipp"
#include "okayscript/detail/Text.hpp"
#include <cmath>
#include <cstring>
#include <exception>
#include <memory>

namespace okayscript {

namespace detail {

/// Number maths on two numbers, the part of Arith (Eval.ipp) the hot loops use. False: not handled here.
template <class V> inline bool NumberArith(Tok op, float x, float y, V& out) {
    switch (op) {
        case Tok::Plus: out.SetNumber(x + y); return true;
        case Tok::Minus: out.SetNumber(x - y); return true;
        case Tok::Star: out.SetNumber(x * y); return true;
        case Tok::Slash: out.SetNumber(y != 0 ? x / y : 0.0f); return true;
        case Tok::Percent: out.SetNumber(y != 0 ? std::fmod(x, y) : 0.0f); return true;
        case Tok::Lt: out.SetBool(x < y); return true;
        case Tok::Gt: out.SetBool(x > y); return true;
        case Tok::Le: out.SetBool(x <= y); return true;
        case Tok::Ge: out.SetBool(x >= y); return true;
        case Tok::Eq: out.SetBool(x == y); return true;
        case Tok::Ne: out.SetBool(x != y); return true;
        default: return false;
    }
}
/// A comparison of two numbers (the fused compare-and-jump).
inline bool NumberCompare(Tok op, float x, float y) {
    switch (op) {
        case Tok::Lt: return x < y;
        case Tok::Gt: return x > y;
        case Tok::Le: return x <= y;
        case Tok::Ge: return x >= y;
        case Tok::Eq: return x == y;
        default: return x != y;
    }
}
/// Copy a value into a stack slot or a variable, numbers without the general copy.
template <class V> inline void CopyValue(V& to, const V& from) {
    if (const auto* f = from.NumberPtr()) to.SetNumber(*f);
    else to = from;
}

template <class V> V Arith(Tok op, const V& a, const V& b);

} // namespace detail

template <class V>
V BasicRuntime<V>::AppendSum(bool declared, const V& cur, const V& add, const std::string& name, NameCache* cache, int column) {
    V sum;
    if (declared) sum = cur;   // (not detail::CopyValue: the machine's loop keeps that one inlined)
    else LoadNameAt(name, cache, sum, column, false);
    const bool dynamicAdd = [&] {
        if constexpr (detail::HasInt<V>::value) return detail::TypedNumbersOn() && dyn::HoldsDynamic(add);
        else return false;
    }();
    if (std::string* s = sum.StringPtr(); s && !dynamicAdd) {
        const std::string t = Text(add);
        detail::CheckTextLength(s->size() + t.size());
        s->append(t);
        return sum;
    }
    const auto* x = sum.NumberPtr();
    const auto* y = add.NumberPtr();
    if (!(x && y && detail::NumberArith<V>(Tok::Plus, *x, *y, sum))) sum = BinarySlow(Tok::Plus, sum, add);
    return sum;
}

template <class V> Flow BasicRuntime<V>::RunChunk(const Chunk& c, V* const slots, unsigned char* const state, GenRun<V>* const gen) {
    // Without an instruction budget (nearly always) the machine runs with no counting at all.
    if (Budgets().instructions < 0) return RunChunkLoop<false>(c, slots, state, gen);
    return RunChunkLoop<true>(c, slots, state, gen);
}

template <class V> template <bool Counted>
Flow BasicRuntime<V>::RunChunkLoop(const Chunk& c, V* const slots, unsigned char* const state, GenRun<V>* const gen) {
    auto& stack = detail::ValueStack<V>::ForThisThread();
    detail::StackSlots<V> frameSlots{stack, stack.Take((std::size_t)c.maxStack), (std::size_t)(c.maxStack ? c.maxStack : 1)};
    V* const bp = frameSlots.p;
    long long fixedCounters[8] = {};
    std::unique_ptr<long long[]> moreCounters;
    long long* counters = fixedCounters;
    if (c.loops > 8) { moreCounters.reset(new long long[(std::size_t)c.loops]); counters = moreCounters.get(); }
    std::unique_ptr<ForEachState<V>[]> iters;
    if (c.iterators) iters.reset(new ForEachState<V>[(std::size_t)c.iterators]);
    // try bodies open now: where their catch starts, the stack depth to go back to, and what the catch takes
    std::vector<TryHandler> handlers;
    // However this body ends (return, error, a generator's yield), the handlers it still has are no longer open.
    struct OpenTries {
        int& n;
        const std::vector<TryHandler>& h;
        ~OpenTries() { n -= (int)h.size(); }
    } openGuard{openTries, handlers};
    std::vector<std::exception_ptr> pending;   // errors a finally runs for, rethrown at its end
    NameCache* const caches = c.caches.data();
    const Instr* const code = c.code.data();
    const std::string* const strs = c.strings.data();
    int sp = 0;
    int pc = 0;
    bool guardOn = false;   // Op::PlaceGuard: the place being walked belongs to a struct that can only be read
    if (gen && gen->started) {   // a generator going on after its `yield`: everything it had in flight
        pc = gen->pc;
        sp = gen->sp;
        for (int k = 0; k < sp; ++k) bp[k] = std::move(gen->stack[(std::size_t)k]);
        handlers = std::move(gen->handlers);
        openTries += (int)handlers.size();
        pending = std::move(gen->pending);
        for (int k = 0; k < c.iterators; ++k) iters[(std::size_t)k] = std::move(gen->iters[(std::size_t)k]);
        for (int k = 0; k < c.loops; ++k) counters[k] = gen->counters[(std::size_t)k];
    }
    // A generator or async body stopping (a `yield`, or an `await` of a task not done yet): park everything in flight
    // in gen so the next Resume carries on at resumePc. The handlers go with it until it resumes.
    auto park = [&](int resumePc) {
        gen->started = true;
        gen->pc = resumePc;
        gen->sp = sp;
        gen->stack.resize((std::size_t)sp);
        for (int k = 0; k < sp; ++k) gen->stack[(std::size_t)k] = std::move(bp[k]);
        gen->handlers = std::move(handlers);
        handlers.clear();
        openTries -= (int)gen->handlers.size();
        gen->pending = std::move(pending);
        gen->iters.resize((std::size_t)c.iterators);
        for (int k = 0; k < c.iterators; ++k) gen->iters[(std::size_t)k] = std::move(iters[(std::size_t)k]);
        gen->counters.assign(counters, counters + c.loops);
    };
    // The typed number model (Limits::nativeNumbers) is on for this run: a literal with no type yet that is stored
    // where no type is declared settles (detail::Settle). Read once here, so the engine's rules pay one test of a local.
    const bool settle = detail::HasInt<V>::value && detail::TypedNumbersOn();
    // A local's declaration: the slot holds v from now on, with no type rule (as `var` always was).
    // A dynamic beside text: okay.dynamic's `+` (`"x" + d` is a dynamic string), not a join of its JSON text (note 241).
    auto DynamicOperand = [&](const V& v) -> bool {
        if constexpr (detail::HasInt<V>::value) return settle && dyn::HoldsDynamic(v);
        else return false;
    };
    auto declare = [&](int i, V&& v) {
        if (settle) detail::Settle(v);   // a literal with no type yet: an int or a double (the typed number model)
        slots[i] = std::move(v);
        if (state[i] != kDeclared) { state[i] = kDeclared; BumpVars(); }
    };
    // An assignment to a local slot: its type rule, or by name while its declaration has not run.
    auto assignSlot = [&](int i, const V& v, const std::string& name) {
        if (state[i] == kDeclared) slots[i] = v;
        else if (state[i] & kDeclared) detail::StoreTypedSlot<V>(slots[i], state[i], v, name);
        else Assign(name, v);
    };
    for (;;) {
        try {
            for (;;) {
                if constexpr (Counted) detail::ChargeInstruction();
                const Instr& in = code[pc++];
                switch (in.op) {
                    case Op::Line:
                        curLine = in.a;
                        curCol = in.b;
                        if (debug && in.a > 0 && debug->Active()) debug->AtLine(*this, in.a, DebugDepth());   // (line 0: a part with no line of its own)
                        break;
                    case Op::PushNum: bp[sp++].SetNumber(in.f); break;
                    case Op::PushInt:
                        if constexpr (detail::HasInt<V>::value) {
                            if (in.a != 0) { bp[sp++] = V::Int(c.ints[(std::size_t)in.k], (IntKind)in.a); break; }
                        }
                        bp[sp++] = detail::MakeInt<V>(c.ints[(std::size_t)in.k]);
                        break;
                    case Op::PushReal: {
                        double d = 0.0;
                        const std::int64_t bits = c.ints[(std::size_t)in.k];
                        std::memcpy(&d, &bits, sizeof d);
                        if constexpr (detail::HasInt<V>::value) bp[sp++] = V::MakeReal(d, (RealKind)in.a);
                        else bp[sp++] = V{(float)d};
                        break;
                    }
                    case Op::PushBool: bp[sp++].SetBool(in.a != 0); break;
                    case Op::PushStr: bp[sp++] = V{strs[in.k]}; break;
                    case Op::PushNull: bp[sp++] = V{}; break;
                    case Op::PushDefault: bp[sp++] = DefaultForKind<V>((unsigned char)in.a); break;
                    case Op::Pop: --sp; break;
                    case Op::Load: {
                        NameCache& nc = caches[in.b];
                        if (CacheGood(nc)) { detail::CopyValue(bp[sp++], *static_cast<const V*>(nc.value)); break; }
                        LoadNameAt(strs[in.k], &nc, bp[sp++], in.d, in.c == 1);
                        break;
                    }
                    case Op::LoadSlot:
                        if (state[in.a] & kDeclared) { detail::CopyValue(bp[sp++], slots[in.a]); break; }
                        LoadNameAt(strs[in.k], &caches[in.b], bp[sp++], in.d, in.c == 1);   // not declared yet
                        break;
                    case Op::Store:
                    case Op::StorePop: {
                        NameCache& nc = caches[in.b];
                        V& v = bp[sp - 1];
                        if (settle) detail::Settle(v);
                        if (CacheGood(nc) && nc.writable) {
                            V& to = *static_cast<V*>(nc.value);
                            if (const auto* f = v.NumberPtr()) to.SetNumber(*f);
                            else if (in.op == Op::StorePop) to = std::move(v);
                            else to = v;
                        } else {
                            AssignCached(strs[in.k], v, nc);
                        }
                        if (in.op == Op::StorePop) --sp;
                        break;
                    }
                    case Op::AppendSlot: {   // `s.Append(x)` on a local (design note 241)
                        V& v = bp[sp - 1];
                        if (state[in.a] & kDeclared) {
                            if (std::string* s = slots[in.a].StringPtr()) {
                                if (const std::string* t = v.StringPtr()) {
                                    detail::CheckTextLength(s->size() + t->size());
                                    s->append(*t);   // std::string's room grows by a factor: amortised
                                    --sp;
                                    break;
                                }
                            }
                        }
                        // anything else: the long form, LoadSlot, Binary +, StoreSlotPop
                        v = AppendSum((state[in.a] & kDeclared) != 0, slots[in.a], v, strs[in.k], &caches[in.b], in.d);
                    }
                        [[fallthrough]];
                    case Op::StoreSlot:
                    case Op::StoreSlotPop: {
                        V& v = bp[sp - 1];
                        if (state[in.a] == kDeclared) {
                            if (settle) detail::Settle(v);
                            V& to = slots[in.a];
                            if (const auto* f = v.NumberPtr()) to.SetNumber(*f);
                            else if (in.op != Op::StoreSlot) to = std::move(v);
                            else to = v;
                        } else if (state[in.a] & kDeclared) {
                            detail::StoreTypedSlot<V>(slots[in.a], state[in.a], v, strs[in.k]);
                        } else {
                            AssignCached(strs[in.k], v, caches[in.b]);
                        }
                        if (in.op != Op::StoreSlot) --sp;
                        break;
                    }
                    case Op::Define:
                        if (settle) detail::Settle(bp[sp - 1]);
                        Define(strs[in.k], bp[sp - 1]);
                        --sp;
                        break;
                    case Op::DefineSlot: --sp; declare(in.a, std::move(bp[sp])); break;
                    case Op::DefineTyped: {
                        const std::string& name = strs[in.k];
                        const unsigned char kind = (unsigned char)in.b;
                        V& v = bp[--sp];
                        if (settle && !(kind & 0x0F)) detail::Settle(v);   // `const x = 5`: no type, an int
                        if (in.a < 0) { DefineTyped(name, v, kind); break; }
                        slots[in.a] = (kind & 0x0F) ? CoerceToKind<V>(kind, v, name) : v;
                        state[in.a] = (unsigned char)(kDeclared | (kind & 0x1F));
                        BumpVars();
                        break;
                    }
                    case Op::StaticSetJump:
                        if (statics && statics->vars.count(strs[in.k])) pc = in.a;
                        break;
                    case Op::DefineStatic:
                        --sp;
                        DefineStatic(strs[in.k], bp[sp], (unsigned char)in.b);
                        break;
                    case Op::LoadQualified: bp[sp] = ReadQualified(strs[in.k]); ++sp; break;
                    case Op::AssignQualified: WriteQualified(strs[in.k], bp[sp - 1]); break;
                    case Op::GetName: bp[sp] = Get(strs[in.k]); ++sp; break;
                    case Op::AssignName: Assign(strs[in.k], bp[sp - 1]); break;
                    case Op::Binary: {
                        V& a = bp[sp - 2];
                        V& b = bp[sp - 1];
                        if (in.tok == Tok::Plus) {
                            if (std::string* s = a.StringPtr()) {   // text + anything: append in place (JoinText's rule)
                                if (const std::string* t = b.StringPtr()) {
                                    detail::CheckTextLength(s->size() + t->size());
                                    s->append(*t);
                                    --sp;
                                    break;
                                }
                                if (!DynamicOperand(b)) {   // text + a dynamic is a dynamic (design note 241): below
                                    const std::string t2 = Text(b);
                                    detail::CheckTextLength(s->size() + t2.size());
                                    s->append(t2);
                                    --sp;
                                    break;
                                }
                            }
                        }
                        const auto* x = a.NumberPtr();
                        const auto* y = b.NumberPtr();
                        if (!(x && y && detail::NumberArith<V>(in.tok, *x, *y, a))) a = BinarySlow(in.tok, a, b);
                        --sp;
                        break;
                    }
                    case Op::BinaryK: {
                        V& a = bp[sp - 1];
                        if (in.tok == Tok::Plus) {
                            if (std::string* s = a.StringPtr()) {
                                const std::string t = V{in.f}.AsString();
                                detail::CheckTextLength(s->size() + t.size());
                                s->append(t);
                                break;
                            }
                        }
                        const auto* x = a.NumberPtr();
                        if (!(x && detail::NumberArith<V>(in.tok, *x, in.f, a))) a = BinarySlow(in.tok, a, V{in.f});
                        break;
                    }
                    case Op::CompareJump: {
                        sp -= 2;
                        const V& a = bp[sp];
                        const V& b = bp[sp + 1];
                        const auto* x = a.NumberPtr();
                        const auto* y = b.NumberPtr();
                        const bool yes = x && y ? detail::NumberCompare(in.tok, *x, *y) : BinarySlow(in.tok, a, b).AsBool();
                        if (!yes) pc = in.a;
                        break;
                    }
                    case Op::CompareJumpK: {
                        const V& a = bp[--sp];
                        const auto* x = a.NumberPtr();
                        const bool yes = x ? detail::NumberCompare(in.tok, *x, in.f) : BinarySlow(in.tok, a, V{in.f}).AsBool();
                        if (!yes) pc = in.a;
                        break;
                    }
                    case Op::Unary: {
                        V& v = bp[sp - 1];
                        if constexpr (detail::HasInt<V>::value) {   // the typed number model's - and ~
                            if (detail::TypedUnary(in.tok, v)) break;
                        }
                        if (in.tok == Tok::Minus) {
                            if (v.IsVec3()) v = V{v.AsVec3() * -1.0f};
                            else if (!v.IsNumber() && NegateObject(v)) {}   // a.Negate() (design note 191)
                            else if (const std::int64_t* i = detail::IntOf(v)) v = detail::MakeInt<V>((std::int64_t)(0 - (std::uint64_t)*i));
                            else v.SetNumber(-v.AsFloat());
                        } else if (in.tok == Tok::Not) v.SetBool(!v.AsBool());
                        else if (in.tok == Tok::BitNot) {   // ~x: the bits of the whole part, flipped
                            if (const std::int64_t* i = detail::IntOf(v)) v = detail::MakeInt<V>(~*i);
                            else v.SetNumber((float)~detail::SafeInt64(v.AsFloat()));
                        }
                        break;
                    }
                    case Op::ToBool: { V& v = bp[sp - 1]; if (!v.IsBool()) v.SetBool(v.AsBool()); break; }
                    case Op::Jump: pc = in.a; break;
                    case Op::JumpIfFalse: --sp; if (!bp[sp].AsBool()) pc = in.a; break;
                    case Op::JumpIfTrue: --sp; if (bp[sp].AsBool()) pc = in.a; break;
                    case Op::JumpIfFalseKeep: if (!bp[sp - 1].AsBool()) pc = in.a; else --sp; break;
                    case Op::JumpIfTrueKeep: if (bp[sp - 1].AsBool()) pc = in.a; else --sp; break;
                    case Op::JumpIfNullishNull:
                        if (IsNullish(bp[sp - 1])) { bp[sp - 1] = V{}; pc = in.a; }
                        else if (OptionalState(bp[sp - 1]) == 2) bp[sp - 1] = OptionalItem(bp[sp - 1]);   // design note 135
                        break;
                    case Op::JumpUnlessNullishKeep:
                        if (IsNullish(bp[sp - 1])) { --sp; break; }
                        if (OptionalState(bp[sp - 1]) == 2) bp[sp - 1] = OptionalItem(bp[sp - 1]);   // `Has(x) ?? y` is x
                        pc = in.a;
                        break;
                    case Op::SkipUnlessIndexable: {
                        const V& a = bp[sp - in.b];
                        if (a.AsArray() || a.AsMap()) break;
                        V r = in.c == 1 ? std::move(bp[sp - 1]) : V{};
                        sp -= in.b;
                        bp[sp++] = std::move(r);
                        pc = in.a;
                        break;
                    }
                    case Op::Call: {
                        const std::string& name = strs[in.k];
                        const int argc = in.a;
                        CallCache& cc = c.calls[(std::size_t)in.b];
                        if (cc.fn && cc.epoch == callEpoch && cc.builtins == builtins.size() && cc.natives == natives.size() &&
                            selfClass.empty()) {
                            // The same script function as last time: no lookups, no argument list.
                            V r = Invoke(*cc.fn, bp + sp - argc, (std::size_t)argc, nullptr);
                            sp -= argc;
                            bp[sp++] = std::move(r);
                            break;
                        }
                        if (selfClass.empty() && (scriptFunctionsFirst || !builtins.count(name)) && !natives.count(name)) {
                            auto f = functions.find(name);
                            if (f != functions.end() && (std::size_t)argc > f->second->params.size()) {
                                const std::size_t np = f->second->params.size();
                                throw RuntimeError(name + "() takes " + std::to_string(np) + (np == 1 ? " value" : " values") +
                                                   ", but this call gives it " + std::to_string(argc), in.d);
                            }
                            if (f != functions.end()) {
                                cc.fn = f->second;
                                cc.epoch = callEpoch;
                                cc.builtins = builtins.size();
                                cc.natives = natives.size();
                            }
                        }
                        std::vector<V> vals;
                        vals.reserve((std::size_t)argc);
                        for (int i = sp - argc; i < sp; ++i) vals.push_back(std::move(bp[i]));
                        sp -= argc;
                        bp[sp] = Call(name, vals, nullptr, in.d);
                        ++sp;
                        break;
                    }
                    case Op::CallNamed: {
                        const std::vector<std::string>& argNames = c.lists[(std::size_t)in.b];
                        std::vector<V> vals;
                        std::vector<std::string> names;
                        vals.reserve((std::size_t)in.a);
                        for (int i = 0; i < in.a; ++i) {
                            names.push_back(i < (int)argNames.size() ? argNames[(std::size_t)i] : std::string());
                            vals.push_back(std::move(bp[sp - in.a + i]));
                        }
                        sp -= in.a;
                        bp[sp] = Call(strs[in.k], vals, &names, in.d);
                        ++sp;
                        break;
                    }
                    case Op::Index: {
                        V& a = bp[sp - 2];
                        if constexpr (detail::HasInt<V>::value) {   // the object of an assignment (design note 236)
                            if (in.a == 1 && dyn::IsDynamic(a) && detail::TypedNumbersOn()) {
                                V r = dyn::IndexRead(a, bp[sp - 1], true);
                                a = std::move(r);
                                --sp;
                                break;
                            }
                        }
                        V r = IndexRead(a, bp[sp - 1]);
                        a = std::move(r);
                        --sp;
                        break;
                    }
                    case Op::IndexStore: {
                        IndexWrite(bp[sp - 3], bp[sp - 2], bp[sp - 1]);
                        bp[sp - 3] = std::move(bp[sp - 2]);
                        sp -= 2;
                        break;
                    }
                    case Op::IndexCompound: {
                        V r = IndexCompound(bp[sp - 3], bp[sp - 2], bp[sp - 1], in.tok);
                        sp -= 3;
                        bp[sp++] = std::move(r);
                        break;
                    }
                    case Op::Member: {
                        V r = ReadMember(bp[sp - 1], strs[in.k], in.d);
                        bp[sp - 1] = std::move(r);
                        break;
                    }
                    case Op::MemberSet: {
                        WriteMember(bp[sp - 2], strs[in.k], in.d, bp[sp - 1]);
                        bp[sp - 2] = std::move(bp[sp - 1]);
                        --sp;
                        break;
                    }
                    case Op::Cast: bp[sp - 1] = CastValue(strs[in.k], bp[sp - 1]); break;
                    case Op::RangeStart: detail::RangeEnds<V>(bp[sp - 1], bp[sp - 2], in.a == 1); break;
                    case Op::CopyValue: if (bp[sp - 1].IsMap() || bp[sp - 1].IsArray()) bp[sp - 1] = CopyKept(bp[sp - 1]); break;
                    case Op::PlaceGuard: {   // design note 134
                        if (in.a & 1) {
                            V walked;
                            guardOn = GuardWalk(strs[in.k], in.b, walked);
                            if (in.a & 4) GuardEnd(guardOn, walked, strs[in.k], in.b, nullptr, in.d);
                            if (in.a & 8) GuardEnd(guardOn, walked, strs[in.k], in.b, &strs[in.c], in.d);
                            break;
                        }
                        if ((in.a & 2) && guardOn) {
                            const UserClass* k = ClassOf(bp[sp - 1]);
                            if (k && !k->isStruct) guardOn = false;
                        }
                        if (in.a & 4) GuardEnd(guardOn, bp[sp - 1], strs[in.k], in.b, nullptr, in.d);
                        if (in.a & 8) GuardEnd(guardOn, bp[sp - 1], strs[in.k], in.b, &strs[in.c], in.d);
                        break;
                    }
                    case Op::MethodCall: {
                        const int argc = in.a;
                        std::vector<V> vals;
                        vals.reserve((std::size_t)argc);
                        for (int k = sp - argc; k < sp; ++k) vals.push_back(std::move(bp[k]));
                        sp -= argc;
                        V r = CallMethodOn(bp[sp - 1], strs[in.k], in.d, vals);
                        bp[sp - 1] = std::move(r);
                        break;
                    }
                    case Op::MakeList: {
                        V v = V::MakeArray();
                        auto arr = v.AsArray();
                        arr->reserve((std::size_t)in.a);
                        for (int k = sp - in.a; k < sp; ++k) {
                            detail::SettleItem<V>(bp[k]);   // the typed number model: 1 is an int item (design note 126)
                            arr->push_back(std::move(bp[k]));
                        }
                        sp -= in.a;
                        bp[sp++] = std::move(v);
                        break;
                    }
                    case Op::MakeMap: {
                        V v = V::MakeMap();
                        auto m = v.AsMap();
                        const auto& keys = c.lists[(std::size_t)in.k];
                        for (int k = 0; k < in.a; ++k) (*m)[keys[(std::size_t)k]] = std::move(bp[sp - in.a + k]);
                        sp -= in.a;
                        bp[sp++] = std::move(v);
                        break;
                    }
                    case Op::MakeLambda: bp[sp] = MakeLambda(c.lambdas[(std::size_t)in.k], in.a != 0); ++sp; break;
                    case Op::New: {
                        std::vector<V> vals;
                        vals.reserve((std::size_t)in.a);
                        for (int k = sp - in.a; k < sp; ++k) vals.push_back(std::move(bp[k]));
                        sp -= in.a;
                        if (in.c >= 0) {  // `new P(h: 3)` (design note 75)
                            const std::vector<std::string>& argNames = c.lists[(std::size_t)in.c];
                            std::vector<std::string> names;
                            for (int i = 0; i < in.a; ++i) names.push_back(i < (int)argNames.size() ? argNames[(std::size_t)i] : std::string());
                            bp[sp] = MakeInstance(strs[in.k], vals, &names);
                        } else {
                            bp[sp] = MakeInstance(strs[in.k], vals);
                        }
                        ++sp;
                        break;
                    }
                    case Op::AppendLit: {
                        std::string* s = bp[sp - 1].StringPtr();
                        const std::string& t = strs[in.k];
                        detail::CheckTextLength(s->size() + t.size());
                        s->append(t);
                        break;
                    }
                    case Op::AppendText: {
                        const std::string t = Text(bp[--sp]);
                        std::string* s = bp[sp - 1].StringPtr();
                        detail::CheckTextLength(s->size() + t.size());
                        s->append(t);
                        break;
                    }
                    case Op::EventVar: {
                        V fn;
                        if (SubscribeByName(strs[in.k], strs[in.b], in.c != 0, fn)) {
                            bp[sp++] = std::move(fn);
                            pc = in.a;
                        }
                        break;
                    }
                    case Op::Subscribe: Subscribe(strs[in.k], in.c != 0, bp[sp - 1]); break;
                    case Op::CompoundCur: bp[sp] = CompoundCurrent(strs[in.k]); ++sp; break;
                    case Op::CompoundStore: WriteQualified(strs[in.k], bp[sp - 1]); break;
                    case Op::SwitchCase: {
                        const V& m = bp[--sp];
                        const V& v = bp[sp - 1];
                        // the typed number model compares as `==` does (whole numbers exactly, design note 242); the
                        // engine's rules keep their float compare
                        const std::int64_t* x = settle ? detail::IntOf(v) : nullptr;
                        const std::int64_t* y = x ? detail::IntOf(m) : nullptr;
                        const bool eq = y ? *x == *y   // two whole numbers: their bits (the case has the subject's type)
                                        : settle ? ValuesEqual(v, m)
                                        : (v.IsString() || m.IsString()) ? v.AsString() == m.AsString() : v.AsFloat() == m.AsFloat();
                        if (eq) { --sp; pc = in.a; }
                        break;
                    }
                    case Op::Throw:
                        if (in.b) { --sp; throw ThrownError<V>(bp[sp], Ln(in.a)); }
                        throw RuntimeError("error", Ln(in.a));
                    case Op::TryBegin: handlers.push_back(TryHandler{in.a, sp, in.b}); ++openTries; break;
                    case Op::TryEnd: handlers.pop_back(); --openTries; break;
                    case Op::TryPop: handlers.resize(handlers.size() - (std::size_t)in.a); openTries -= in.a; break;
                    case Op::Rethrow: {
                        if (pending.empty()) break;
                        std::exception_ptr e = pending.back();
                        pending.pop_back();
                        std::rethrow_exception(e);
                    }
                    case Op::GenYield: {
                        if (!gen) throw RuntimeError("'yield' with a value only works in a function (it makes a generator)", Ln(in.a));
                        gen->value = std::move(bp[--sp]);
                        park(pc);
                        return Flow::Yield;
                    }
                    case Op::Unpack: {
                        const V& from = bp[sp - 1];
                        V item = in.k >= 0 ? IndexRead(from, V{strs[in.k]}) : IndexRead(from, V{(float)in.a});
                        bp[sp++] = std::move(item);
                        break;
                    }
                    case Op::Import: bp[sp] = Import(strs[in.k], in.a, in.b != 0); ++sp; break;
                    case Op::Await: {   // design note 73
                        TaskEntry* t = TaskOf(bp[sp - 1]);
                        if (!t)
                            throw RuntimeError(std::string("`await` needs a task (a call of an async function, or "
                                                           "delay(ms)), got ") + detail::ValueKindName(bp[sp - 1]), Ln(in.a));
                        if (!t->done) {
                            if (gen && gen == RunningTaskRun()) {
                                // the async body itself: stop here (the task stays on the stack) and run this op
                                // again once the task has ended and woken this one
                                t->waiters.push_back(runningTask);
                                gen->value = V{};
                                park(pc - 1);
                                return Flow::Yield;
                            }
                            RunTasksUntil(bp[sp - 1], Ln(in.a));   // the top level: run the tasks until it ends
                            t = TaskOf(bp[sp - 1]);
                        }
                        t->seen = true;
                        if (t->failed) std::rethrow_exception(t->error);
                        bp[sp - 1] = t->result;
                        break;
                    }
                    case Op::Emit: {   // design note 73
                        std::vector<V> args((std::size_t)in.a);
                        for (int k = in.a - 1; k >= 0; --k) args[(std::size_t)k] = std::move(bp[--sp]);
                        const V ev = std::move(bp[--sp]);
                        EmitEvent(ev, args, Ln(in.b));
                        bp[sp++] = V{};
                        break;
                    }
                    case Op::Yield: {
                        V v = std::move(bp[--sp]);
                        if (!hooks || !hooks->YieldValue(*this, v))
                            throw RuntimeError("'yield return' only works in a coroutine the host runs", Ln(in.a));
                        break;
                    }
                    case Op::Return: retVal = std::move(bp[--sp]); return Flow::Return;
                    case Op::ReturnNone: retVal = V{}; return Flow::Return;
                    case Op::EndFlow: return (Flow)in.a;
                    case Op::ForEachStart: {
                        auto& st = iters[(std::size_t)in.a];
                        st.coll = std::move(bp[--sp]);
                        st.i = 0;
                        st.keys.clear();
                        // the loop variable lives in the current scope
                        if (in.c >= 0) declare(in.c, V{}); else Define(strs[in.k], V{});
                        st.kind = 0;
                        st.query.reset();
                        if (GeneratorOf(st.coll)) { st.kind = 1; break; }
                        if (detail::IsQueryView(st.coll)) {   // a query view, walked item by item (design note 231)
                            st.query = QueryStart(st.coll);
                            st.kind = 3;
                            break;
                        }
                        if (!classes.empty() && detail::IsClassInstance(st.coll)) {   // an iterator object
                            const UserClass* k = ClassOf(st.coll);
                            if (!FindMethod(k, "MoveNext") && FindMethod(k, "GetEnumerator")) {
                                std::vector<V> none;
                                st.coll = CallMethod(st.coll, "GetEnumerator", none, true);
                            }
                            if (GeneratorOf(st.coll)) { st.kind = 1; break; }
                            if (FindMethod(ClassOf(st.coll), "MoveNext")) { st.kind = 2; break; }
                        }
                        if constexpr (detail::HasInt<V>::value)   // text: its characters, as natively (design note 222)
                            if (detail::TypedNumbersOn() && st.coll.IsString()) st.coll = detail::Utf8Chars<V>(st.coll.AsString());
                        if constexpr (detail::HasInt<V>::value)   // a dynamic list's items, a map's values (design note 236)
                            if (dyn::IsDynamic(st.coll) && detail::TypedNumbersOn()) st.coll = dyn::LoopItems(st.coll);
                        if (auto arr = st.coll.AsArray()) st.n = arr->size();
                        else if (auto m = st.coll.AsMap()) {
                            st.keys.reserve(m->size());
                            for (auto& kv : *m) st.keys.push_back(kv.first);
                            st.n = st.keys.size();
                        } else st.n = 0;
                        break;
                    }
                    case Op::ForEachNext: {
                        const std::string& var = strs[in.k];
                        auto& st = iters[(std::size_t)in.a];
                        auto put = [&](const V& v) { if (in.c >= 0) assignSlot(in.c, v, var); else Assign(var, v); };
                        if (st.kind == 3) {   // a query view: its next item (a tuple for two values or more)
                            std::vector<V> item;
                            if (!st.query || !QueryNext(*st.query, item)) { st.coll = V{}; st.query.reset(); pc = in.b; break; }
                            put(detail::QueryItemValue(item));
                        } else if (st.kind == 1) {   // a generator: its next value
                            V v;
                            Generator<V>* g = GeneratorOf(st.coll);
                            if (!g || !Resume(*g, v)) { st.coll = V{}; pc = in.b; break; }
                            put(v);
                        } else if (st.kind == 2) {   // MoveNext() then Current
                            std::vector<V> none;
                            if (!CallMethod(st.coll, "MoveNext", none, true).AsBool()) { st.coll = V{}; pc = in.b; break; }
                            put(FindMethod(ClassOf(st.coll), "Current") ? CallMethod(st.coll, "Current", none, true)
                                                                        : GetMember(st.coll, "Current", true));
                        } else if (auto arr = st.coll.AsArray()) {
                            if (st.i >= st.n || st.i >= arr->size()) { st.coll = V{}; pc = in.b; break; }
                            put((*arr)[st.i++]);
                        } else if (auto m = st.coll.AsMap()) {
                            if (st.i >= st.n) { st.coll = V{}; pc = in.b; break; }
                            const std::string& k = st.keys[st.i++];
                            if (in.d) {
                                V kv = V::MakeMap();
                                (*kv.AsMap())["Key"] = V{k};
                                auto f = m->find(k);
                                (*kv.AsMap())["Value"] = f != m->end() ? f->second : V{};
                                put(kv);
                            } else {
                                put(V{k});
                            }
                        } else {
                            pc = in.b;
                        }
                        break;
                    }
                    case Op::LoopInit: counters[in.a] = 0; break;
                    case Op::LoopCount: CountIteration(counters[in.a], strs[in.k].c_str()); break;
                    case Op::End: return Flow::Normal;
                    case Op::Count: return Flow::Normal;   // never in verified or compiled code
                }
            }
        } catch (const std::exception& ex) {
            // An error inside a try body: go to its catch (with what it takes), or past it when it has none, or to
            // its finally code (which rethrows it at its end).
            // a panic is never caught (as natively), nor in the typed number model a check the native compiler makes
            // while compiling ("error OS....", found only when the script runs: design note 242), so no `catch` turns
            // a mistake into a value
            const bool compileCheck = settle && !dynamic_cast<const ThrownError<V>*>(&ex) &&
                                      std::strncmp(ex.what(), "error OS", 8) == 0;
            if (handlers.empty() || dynamic_cast<const PanicError*>(&ex) || compileCheck) {
                // Nothing in the program will catch it: the debugger sees it first, while this frame is alive.
                if (debug && openTries == 0 && debug->ErrorsActive() && debugReported != std::current_exception()) {
                    debugReported = std::current_exception();
                    int line = curLine;
                    if (auto* se = dynamic_cast<const ScriptError*>(&ex)) if (se->line > 0) line = se->line;
                    debug->AtError(*this, line, ex.what());
                }
                throw;
            }
            const TryHandler h = handlers.back();
            handlers.pop_back();
            --openTries;
            sp = h.sp;
            pc = h.pc;
            if (h.mode == 3) { pending.push_back(std::current_exception()); continue; }
            if (h.mode == 0) continue;
            const auto* thrown = dynamic_cast<const ThrownError<V>*>(&ex);
            const auto* se = dynamic_cast<const ScriptError*>(&ex);
            if (h.mode == 1) {   // the value thrown (unless text), else the message
                if (thrown && !thrown->value.IsString()) bp[sp++] = thrown->value;
                else bp[sp++] = V{std::string(ex.what())};
                continue;
            }
            if (thrown) {   // catch (E e) of a thrown enum case: e is the case, as natively (design note 182)
                auto tm = thrown->value.AsMap();
                if (tm && tm->count("__enum")) { bp[sp++] = thrown->value; continue; }
            }
            V err = V::MakeMap();   // catch (Error e): {message, line, value}
            (*err.AsMap())["message"] = V{std::string(ex.what())};
            (*err.AsMap())["line"] = V{(float)(se && se->line ? se->line : Ln(curLine))};
            (*err.AsMap())["value"] = thrown ? thrown->value : V{std::string(ex.what())};
            bp[sp++] = std::move(err);
        }
    }
}

} // namespace okayscript
