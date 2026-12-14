#pragma once
// What each syntax-tree node does, for any value type V, once its operands are worked out: the stack machine
// (detail/Vm.ipp) runs these. Written for this project; the rules are the engine OkayScriptVM's: numbers and text mix
// with + as text, vectors do component maths, a division by zero gives 0, an index outside a list reads as 0, a name
// nobody set reads as 0. A runtime error without a line gets the line of the statement running (Stamp).
#include "okayscript/detail/Runtime.ipp"
#include "okayscript/detail/Vm.ipp"
#include "okayscript/detail/Query.ipp"
#include "okayscript/Parser.hpp"
#include "okayscript/BytecodeFile.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <thread>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>

namespace okayscript {

namespace detail {
// `this.hp` with no class object in play is the global `hp` (a script's fields are its globals).
// Returns `n` itself (no copy) unless it is stripped into `buf`.
template <class V> const std::string& StripThis(const std::string& n, const V& self, std::string& buf) {
    if (n.size() > 5 && n.compare(0, 5, "this.") == 0 && !IsClassInstance(self)) { buf = n.substr(5); return buf; }
    return n;
}

/// v as a whole number for integer maths: an Int, or a float with no fraction (so `n + 1` stays whole when n is an
/// Int). False for anything else, which then takes the float rules.
template <class V> inline bool WholeOf(const V& v, std::int64_t& out) {
    if (const std::int64_t* i = IntOf(v)) { out = *i; return true; }
    if (const auto* f = v.NumberPtr()) {
        const float x = *f;
        if (x == x && x > -9.2e18f && x < 9.2e18f && x == (float)(std::int64_t)x) { out = (std::int64_t)x; return true; }
    }
    return false;
}
/// Integer maths on two whole numbers, written for this project: + - * wrap around (two's complement, no undefined
/// behaviour), / truncates toward zero like C#'s long, and x / 0 and x % 0 give 0 as for floats. False: not an
/// integer operator.
/// Text that is not a number ("name", not "3"): a list can't be indexed by it.
template <class V> inline bool IsWordKey(const V& index) {
    if (!index.IsString()) return false;
    const std::string t = index.AsString();
    if (t.empty()) return true;
    char* end = nullptr;
    std::strtod(t.c_str(), &end);
    while (end && *end == ' ') ++end;
    return !end || *end != '\0';
}
template <class V> inline bool IntArith(Tok op, std::int64_t x, std::int64_t y, V& out) {
    using U = std::uint64_t;
    const std::int64_t kMin = std::numeric_limits<std::int64_t>::min();
    switch (op) {
        case Tok::Plus: out = MakeInt<V>((std::int64_t)((U)x + (U)y)); return true;
        case Tok::Minus: out = MakeInt<V>((std::int64_t)((U)x - (U)y)); return true;
        case Tok::Star: out = MakeInt<V>((std::int64_t)((U)x * (U)y)); return true;
        case Tok::Slash: out = MakeInt<V>(y == 0 ? 0 : (x == kMin && y == -1) ? x : x / y); return true;
        case Tok::Percent: out = MakeInt<V>((y == 0 || y == -1) ? 0 : x % y); return true;
        case Tok::BitAnd: out = MakeInt<V>(x & y); return true;
        case Tok::BitOr: out = MakeInt<V>(x | y); return true;
        case Tok::BitXor: out = MakeInt<V>(x ^ y); return true;
        case Tok::Shl: out = MakeInt<V>(y < 0 || y > 63 ? 0 : (std::int64_t)((U)x << y)); return true;
        case Tok::Shr: out = MakeInt<V>(y < 0 ? 0 : y > 63 ? (x < 0 ? -1 : 0) : (x >> y)); return true;
        case Tok::Lt: out = V{x < y}; return true;
        case Tok::Gt: out = V{x > y}; return true;
        case Tok::Le: out = V{x <= y}; return true;
        case Tok::Ge: out = V{x >= y}; return true;
        case Tok::Eq: out = V{x == y}; return true;
        case Tok::Ne: out = V{x != y}; return true;
        default: return false;
    }
}

template <class V> V Arith(Tok op, const V& a, const V& b);
/// Two tuples in order (T-26, design note 217): the first item that differs decides, then the shorter first; -1, 0, 1.
template <class V> int TupleOrder(const V& a, const V& b) {
    auto ta = a.AsArray(), tb = b.AsArray();
    const std::size_t n = ta->size() < tb->size() ? ta->size() : tb->size();
    for (std::size_t i = 0; i < n; ++i) {
        if (ValuesEqual((*ta)[i], (*tb)[i])) continue;
        return Arith<V>(Tok::Lt, (*ta)[i], (*tb)[i]).AsBool() ? -1 : 1;
    }
    return ta->size() < tb->size() ? -1 : ta->size() > tb->size() ? 1 : 0;
}
template <class V> V Arith(Tok op, const V& a, const V& b) {
    using Vec = VecOf<V>;
    if constexpr (HasInt<V>::value) {   // two tuples: `==` and order item by item (design note 217)
        auto ta = a.AsArray(), tb = b.AsArray();
        if (ta && tb && (ta->tuple || tb->tuple)) {
            switch (op) {
                case Tok::Eq: return V{ValuesEqual(a, b)};
                case Tok::Ne: return V{!ValuesEqual(a, b)};
                case Tok::Lt: return V{TupleOrder(a, b) < 0};
                case Tok::Gt: return V{TupleOrder(a, b) > 0};
                case Tok::Le: return V{TupleOrder(a, b) <= 0};
                case Tok::Ge: return V{TupleOrder(a, b) >= 0};
                default: break;
            }
        }
    }
    if constexpr (HasInt<V>::value) {   // the typed number model (detail/TypedNumbers.hpp): the native compiler's rules
        if (a.IsTypedNumber() || b.IsTypedNumber()) {
            V out;
            if (TypedBinary(op, a, b, out)) return out;
        }
    }
    if constexpr (HasInt<V>::value) {   // a dynamic on either side: okay.dynamic's operators (design note 236)
        if ((dyn::IsDynamic(a) || dyn::IsDynamic(b)) && TypedNumbersOn()) return dyn::Binary(op, a, b);
    }
    if constexpr (HasInt<V>::value) {   // an Int on either side: whole-number maths when both sides are whole
        if ((IntOf(a) || IntOf(b)) && !a.IsVec3() && !b.IsVec3() && !a.IsString() && !b.IsString()) {
            std::int64_t x = 0, y = 0;
            V out;
            if (WholeOf(a, x) && WholeOf(b, y) && IntArith<V>(op, x, y, out)) return out;
        }
    }
    // Vector maths: v + w, v - w, v * 2, 2 * v, v / 2, v * w (component-wise), v == w.
    if ((a.IsVec3() || b.IsVec3()) && !a.IsString() && !b.IsString()) {
        const Vec x = a.AsVec3(), y = b.AsVec3();
        const bool sa = !a.IsVec3(), sb = !b.IsVec3();   // which side is a plain number
        switch (op) {
            case Tok::Plus:  return sa ? V{Vec{a.AsFloat() + y.x, a.AsFloat() + y.y, a.AsFloat() + y.z}}
                                  : sb ? V{Vec{x.x + b.AsFloat(), x.y + b.AsFloat(), x.z + b.AsFloat()}} : V{x + y};
            case Tok::Minus: return sb ? V{Vec{x.x - b.AsFloat(), x.y - b.AsFloat(), x.z - b.AsFloat()}}
                                  : sa ? V{Vec{a.AsFloat() - y.x, a.AsFloat() - y.y, a.AsFloat() - y.z}} : V{x - y};
            case Tok::Star:  return sa ? V{y * a.AsFloat()} : sb ? V{x * b.AsFloat()} : V{Vec{x.x * y.x, x.y * y.y, x.z * y.z}};
            case Tok::Slash: {
                if (sb) { const float d = b.AsFloat(); return d != 0 ? V{x * (1.0f / d)} : V{Vec::Zero}; }
                auto dv = [](float n, float d) { return d != 0 ? n / d : 0.0f; };
                return sa ? V{Vec{dv(a.AsFloat(), y.x), dv(a.AsFloat(), y.y), dv(a.AsFloat(), y.z)}}
                          : V{Vec{dv(x.x, y.x), dv(x.y, y.y), dv(x.z, y.z)}};
            }
            case Tok::Eq: return V{!sa && !sb && x.x == y.x && x.y == y.y && x.z == y.z};
            case Tok::Ne: return V{!(!sa && !sb && x.x == y.x && x.y == y.y && x.z == y.z)};
            default: break;   // comparisons fall through to lengths below
        }
    }
    switch (op) {
        case Tok::Plus:
            if (a.IsString() || b.IsString()) return V{JoinText(a.AsString(), b.AsString())};
            return V{a.AsFloat() + b.AsFloat()};
        case Tok::Minus:   return V{a.AsFloat() - b.AsFloat()};
        case Tok::Star:    return V{a.AsFloat() * b.AsFloat()};
        case Tok::Slash:   { const float d = b.AsFloat(); return V{d != 0 ? a.AsFloat() / d : 0.0f}; }
        case Tok::Percent: { const float d = b.AsFloat(); return V{d != 0 ? std::fmod(a.AsFloat(), d) : 0.0f}; }
        case Tok::BitAnd: return V{(float)(SafeInt64(a.AsFloat()) & SafeInt64(b.AsFloat()))};
        case Tok::BitOr:  return V{(float)(SafeInt64(a.AsFloat()) | SafeInt64(b.AsFloat()))};
        case Tok::BitXor: return V{(float)(SafeInt64(a.AsFloat()) ^ SafeInt64(b.AsFloat()))};
        // Shifts work on the whole part, as & | ^ do; a shift by less than 0 or more than 63 gives 0 (or -1 for >>
        // of a negative number).
        case Tok::Shl: {
            const std::int64_t x = SafeInt64(a.AsFloat()), y = SafeInt64(b.AsFloat());
            return V{(float)(y < 0 || y > 63 ? 0 : (std::int64_t)((std::uint64_t)x << y))};
        }
        case Tok::Shr: {
            const std::int64_t x = SafeInt64(a.AsFloat()), y = SafeInt64(b.AsFloat());
            return V{(float)(y < 0 ? 0 : y > 63 ? (x < 0 ? -1 : 0) : (x >> y))};
        }
        default: break;
    }
    // Two texts compare by their characters (byte order: "Apple" < "apple" < "banana").
    if (a.IsString() && b.IsString()) {
        switch (op) {
            case Tok::Lt: return V{a.AsString() <  b.AsString()};
            case Tok::Gt: return V{a.AsString() >  b.AsString()};
            case Tok::Le: return V{a.AsString() <= b.AsString()};
            case Tok::Ge: return V{a.AsString() >= b.AsString()};
            default: break;
        }
    }
    switch (op) {
        case Tok::Lt: return V{a.AsFloat() <  b.AsFloat()};
        case Tok::Gt: return V{a.AsFloat() >  b.AsFloat()};
        case Tok::Le: return V{a.AsFloat() <= b.AsFloat()};
        case Tok::Ge: return V{a.AsFloat() >= b.AsFloat()};
        case Tok::Eq: return V{ValuesEqual(a, b)};
        case Tok::Ne: return V{!ValuesEqual(a, b)};
        default: return V{};
    }
}
} // namespace detail

// `a[i]` and `a[i] = val`. An index with side effects is only worked out when `a` can be indexed (the compiler puts
// SkipUnlessIndexable before it).
template <class V> V BasicRuntime<V>::IndexRead(const V& a, const V& index) {
    using detail::SafeInt;
    if (detail::IsClassInstance(a)) {
        // `x[i]` on a struct or class with a method Get is x.Get(i), as natively (design note 197); the engine's rules
        // keep reading a field by its name
        if (detail::TypedNumbersOn() && FindMethod(ClassOf(a), "Get")) {
            OperatorShape(ClassOf(a), "Get", "[ ]");
            std::vector<V> args{index};
            return CallMethod(a, "Get", args, true);
        }
        return GetMember(a, index.AsString(), true);
    }
    if constexpr (detail::HasInt<V>::value) {   // `d[i]`, `d["key"]` of a dynamic (design note 236)
        if (dyn::IsDynamic(a) && detail::TypedNumbersOn()) return dyn::IndexRead(a, index);
    }
    if (auto v = a.AsArray()) {
        if (detail::IsWordKey(index))
            throw RuntimeError("a list's places are numbered, so it has no key \"" + index.AsString() +
                               "\" (use a map for named keys)", 0);
        const int i = SafeInt(index.AsFloat());
        if (i < 0 || i >= (int)v->size()) {
            if (detail::TypedNumbersOn()) detail::IndexPanic(index, v->size());   // as natively
            return V{};
        }
        return (*v)[i];
    }
    if (auto m = a.AsMap()) {
        auto it = m->find(index.AsString());
        if (it == m->end() && detail::TypedNumbersOn()) throw PanicError("the Map has no such key", 0);   // as natively
        return it == m->end() ? V{} : it->second;
    }
    if (a.IsString()) {   // "hello"[1] is "e"; outside the text: ""
        const std::string s = a.AsString();
        const int i = SafeInt(index.AsFloat());
        if constexpr (detail::HasInt<V>::value) {
            // the typed number model (one language, design note 216): a byte, an `unsigned char`, as natively; past the
            // end the native panic
            if (detail::TypedNumbersOn()) {
                if (i < 0 || i >= (int)s.size()) detail::IndexPanic(index, s.size());
                return V::Int((std::int64_t)(unsigned char)s[(std::size_t)i], IntKind::U8);
            }
        }
        if (i < 0 || i >= (int)s.size()) return V{std::string()};
        return V{std::string(1, s[(std::size_t)i])};
    }
    return V{};
}
template <class V> void BasicRuntime<V>::IndexWrite(const V& a, const V& val, const V& index) {
    using detail::SafeInt;
    if constexpr (detail::HasInt<V>::value) {   // design note 236
        if (dyn::IsDynamic(a) && detail::TypedNumbersOn()) { dyn::IndexWrite(a, val, index); return; }
    }
    if (detail::IsClassInstance(a)) {
        if (detail::TypedNumbersOn() && (FindMethod(ClassOf(a), "At") || FindMethod(ClassOf(a), "Get")))
            throw RuntimeError("`x[i] = v` on " + ClassOf(a)->name + " changes the place its method At gives (a `ref` "
                               "result), which the script VM does not have yet: call a method that sets it", 0);
        SetMember(a, index.AsString(), val, true);
        return;
    }
    if (auto v = a.AsArray()) {
        if (detail::IsWordKey(index))
            throw RuntimeError("a list's places are numbered, so it can't take the key \"" + index.AsString() +
                               "\". For named keys make a map: var m = {\"" + index.AsString() + "\": value} or new Dictionary<string, int>()", 0);
        const int i = SafeInt(index.AsFloat());
        if (detail::TypedNumbersOn() && (i < 0 || i >= (int)v->size()))   // as natively: no place past the end
            detail::IndexPanic(index, v->size());
        if (i >= 0 && i < (int)v->size()) (*v)[i] = detail::ItemFor(a, val);
        else if (i == (int)v->size()) v->push_back(val);   // one past the end appends
    } else if (auto m = a.AsMap()) {
        // a key the map does not have is added (natively a panic: Set adds one; design note 126 lists it)
        (*m)[index.AsString()] = detail::ItemFor(a, val);
    }
}
// `v.Name(args)` once v and the arguments are worked out: a class method, the host's, then the value's own.
template <class V> V BasicRuntime<V>::CallMethodOn(const V& v, const std::string& name, int line, std::vector<V>& vals) {
    V out;
    if (name == "__with") return WithFields(v, vals);   // `v with { .. }` (design note 127)
    if (QueryMethod(v, name, vals, out)) return out;   // a query step (design note 231)
    if (EventMethod(v, name, vals, out)) return out;   // an event's Count, Subscribe .. (design note 232)
    if (detail::IsClassInstance(v)) return CallMethod(v, name, vals, true);
    if constexpr (detail::HasInt<V>::value) {   // okay.dynamic's methods (design note 236)
        if (dyn::IsDynamic(v) && detail::TypedNumbersOn()) return dyn::Method(v, name, vals);
    }
    if (hooks && hooks->CallMember(*this, v, name, vals, out)) return out;
    if (GeneratorMethod(v, name, vals, out)) return out;
    if (TaskMethod(v, name, vals, out)) return out;
    if (name == "Invoke" && detail::IsCallableValue(v)) return CallValue(v, vals);   // f(1)(2), fs[0](x)
    if (!v.IsString() && !v.IsArray() && LibraryMethod(v, name, vals, out)) return out;
    if (auto m = v.AsMap()) {   // a lambda kept in a map, a module's function: (mod).add(1, 2)
        auto it = m->find(name);
        if (it != m->end() && detail::IsCallableValue(it->second)) return CallValue(it->second, vals);
    }
    detail::LambdaInvoker<V> inv = [this](const V& f, std::vector<V>& xs) { return CallLambda(f, xs); };
    if (SortObjects(v, name, vals)) return V{};
    if (detail::CallValueMethod<V>(v, name, vals, out, &inv)) return out;
    if ((v.IsString() || v.IsArray()) && LibraryMethod(v, name, vals, out)) return out;   // the value's own first
    throw RuntimeError("no method '" + name + "' on this value", Ln(line));
}

// `x.M(args)` on a library object (a map with "__lib": its type's native name): the native "<type>.M" with x first.
template <class V>
bool BasicRuntime<V>::LibraryMethod(const V& obj, const std::string& method, std::vector<V>& args, V& out) {
    if (natives.empty()) return false;
    // An okay.text function is also a method of text (s.CountOf(t) is text.CountOf(s, t)), and a list has the
    // library's List methods the value's own table lacks (xs.Items()).
    if (obj.IsString() || obj.IsArray()) {
        const std::string full = (obj.IsString() ? "okay.text." : "okay.collections.List.") + method;
        if (!natives.count(full)) return false;
        std::vector<V> withSelf;
        withSelf.reserve(args.size() + 1);
        withSelf.push_back(obj);
        for (auto& a : args) withSelf.push_back(a);
        out = Call(full, withSelf);
        return true;
    }
    auto m = obj.AsMap();
    if (!m) return false;
    auto it = m->find("__lib");
    if (it == m->end() || !it->second.IsString()) return false;
    const std::string full = it->second.AsString() + "." + method;
    const std::string shown = it->second.AsString().substr(5);   // "random.Rng", without "okay."
    auto nat = natives.find(full);
    if (nat == natives.end()) throw RuntimeError("`" + method + "` is not a method of " + shown, 0);
    if (!nat->second.arity.Accepts(args.size() + 1)) {   // counted without the object itself
        const Arity& ar = nat->second.arity;
        throw RuntimeError("`" + shown + "." + method + "` takes " +
                           Arity{ar.min - 1, ar.max < 0 ? -1 : ar.max - 1}.Describe() + ", got " +
                           std::to_string(args.size()), 0);
    }
    std::vector<V> withSelf;
    withSelf.reserve(args.size() + 1);
    withSelf.push_back(obj);
    for (auto& a : args) withSelf.push_back(a);
    out = Call(full, withSelf);
    return true;
}

// ---- What the nodes do, once their operands are worked out (the stack machine's instructions call these) ----

// A plain name that is not in a slot or a cache: the scopes, then (in a method) `this` and the object's fields, then
// the host's bare names (such as `gameObject`); a name never set reads as 0, or is an error with
// Limits::unknownNamesAreErrors (UnknownNameMessage says what was meant where it can tell).
template <class V> void BasicRuntime<V>::LoadName(const std::string& n, NameCache* cache, V& out) {
    if (const V* p = Lookup(n, cache)) { out = *p; return; }
    if (!selfClass.empty()) {
        if (n == "this" && detail::IsClassInstance(self)) { out = self; return; }
        if (!limits.unknownNamesAreErrors || Has(n)) { out = Get(n); return; }   // a field of the object a method runs on
    }
    V v;
    if (hooks && hooks->ReadName(*this, n, v)) { out = std::move(v); return; }
    if (limits.nativeNumbers && functions.count(n)) {   // `f = Twice`: the function as a value, as natively (note 196)
        if (!functions.at(n)->typeParams.empty())
            throw RuntimeError("error OS2011: `" + n + "` cannot be used as a value: it is generic, and a value names one "
                               "copy of it: write its type arguments (`" + n + "<T>`), or wrap a call in a lambda", 0);
        out = V::MakeMap();
        (*out.AsMap())["__fn"] = V{n};
        return;
    }
    if (limits.unknownNamesAreErrors) {
        if (n == "null") { out = V{}; return; }   // the script word for no value (nothing declares it)
        throw RuntimeError(UnknownNameMessage(n), 0);
    }
    out = V{};
}
// The same from the machine's Load: an error points at the name's column (`col`, 0: the statement's).
template <class V> void BasicRuntime<V>::LoadNameAt(const std::string& n, NameCache* cache, V& out, int col,
                                                    bool emitTarget) {
    const int statementCol = curCol;
    if (col > 0) curCol = col;
    if (emitTarget && limits.unknownNamesAreErrors && !Has(n) && (functions.count(n) || natives.count(n)))
        throw RuntimeError("`emit` needs an event (declared with `event Name`), got the function `" + n + "`", 0);
    LoadName(n, cache, out);
    curCol = statementCol;
}
template <class V> std::string BasicRuntime<V>::UnknownNameMessage(const std::string& n) const {
    if (n == "try")
        return "`try` before a call (`try F(..)`) is not in script files yet: catch the error with "
               "`try { .. } catch (e) { .. }`";
    if (FindClass(n))
        return "`" + n + "` is a type, not a value: a script makes one with `new " + n + "(..)`";
    if (functions.count(n) || natives.count(n))
        return "`" + n + "` is a function: a script can't use a function as a value yet; call it (`" + n +
               "(..)`) or wrap the call in a lambda, such as `(x) => " + n + "(x)`";
    return "unknown name `" + n + "`: nothing called that is declared here (declare it first, such as `var " + n +
           " = 0`)";
}
// `xs.Count`, `Time.deltaTime`, `this.hp`: a property of a variable, the host's name, or (`this.` with no class
// object) the global.
template <class V> V BasicRuntime<V>::ReadQualified(const std::string& n) {
    std::string buf;
    const std::string& key = detail::StripThis(n, self, buf);
    if (key.find('.') != std::string::npos) {
        bool ok = false;
        V v = GetDotted(key, ok);
        if (ok) return v;
    }
    return Get(key);
}
template <class V> void BasicRuntime<V>::WriteQualified(const std::string& n, const V& v) {
    std::string buf;
    const std::string& key = detail::StripThis(n, self, buf);
    if (key.find('.') != std::string::npos && SetDotted(key, v)) return;
    Assign(key, v);
}
template <class V> V BasicRuntime<V>::ReadMember(const V& v, const std::string& name, int line) {
    V out;
    if (detail::IsClassInstance(v)) return GetMember(v, name, true);
    if (hooks && hooks->GetMember(*this, v, name, out)) return out;
    if (detail::ValueProperty<V>(v, name, out)) return out;
    throw RuntimeError("no property '" + name + "' on this value", Ln(line));
}
template <class V> void BasicRuntime<V>::WriteMember(const V& target, const std::string& name, int line, const V& v) {
    if (detail::IsClassInstance(target)) { SetMember(target, name, v, true); return; }
    if (hooks && hooks->SetMember(*this, target, name, v)) return;
    if (auto m = target.AsMap()) { (*m)[name] = v; return; }
    throw RuntimeError(target.IsNumber() && target.AsFloat() == 0.0f
        ? "can't set '" + name + "': the object is null"
        : "can't assign '" + name + "' on this value", Ln(line));
}
template <class V> V BasicRuntime<V>::CastValue(const std::string& type, const V& v) {
    using detail::SafeInt;
    if constexpr (detail::HasInt<V>::value) {   // the typed number model: the native compiler's `as`
        if (detail::TypedNumbersOn()) {
            if (v.IsMap() && dyn::IsDynamic(v)) return dyn::Cast(v, type);   // design note 236
            if (type == "dynamic") return dyn::From(v);
            V out;
            if (detail::TypedCast(type, v, out)) return out;
        }
    }
    // The type names are the C++-style ones (`unsigned int` is one name); a .okbc file with an old word in a cast has it
    // renamed when it is read (BytecodeFile.cpp), so only these reach here.
    if (type == "string" || type == "string_view") return V{v.AsString()};
    if (type == "bool") return V{v.AsBool()};
    // char: one Unicode character, as UTF-8 text (a number that is not a character gives U+FFFD).
    if (type == "char") {
        if (v.IsString()) return v;
        const long long cp = (long long)SafeInt(v.AsFloat());
        return V{detail::Utf8Encode(cp >= 0 && cp <= 0x10FFFF ? (std::uint32_t)cp : 0xFFFDu)};
    }
    if (type == "float" || type == "double") {
        if (v.IsString()) { try { return V{std::stof(v.AsString())}; } catch (...) { return V{0.0f}; } }
        return V{v.AsFloat()};
    }
    if (type == "long" || type == "unsigned long") {   // a 64-bit whole number where the value type has them (Value::Int)
        if (detail::IntOf(v)) return v;
        if constexpr (detail::HasInt<V>::value) {
            if (v.IsString()) {
                const std::string t = v.AsString();
                char* end = nullptr;
                errno = 0;
                const long long n = std::strtoll(t.c_str(), &end, 10);
                if (end != t.c_str() && errno == 0) return detail::MakeInt<V>((std::int64_t)n);
            }
        }
        const long ch = v.IsString() ? detail::CharCode(v.AsString()) : -1;
        const float lf = ch >= 0 ? (float)ch : v.AsFloat();
        return detail::MakeInt<V>(detail::SafeInt64(lf));
    }
    if (const std::int64_t* i = detail::IntOf(v)) return V{(float)*i};   // (int) of a whole number: the engine's int
    const long ch = v.IsString() ? detail::CharCode(v.AsString()) : -1;
    const float f = ch >= 0 ? (float)ch : v.AsFloat();
    return V{(float)(long long)f};   // integer casts truncate toward zero
}
// A lambda value: {"__lambda": id} ("__mod": the module that made it, when not the main program). Made in a body
// with a box (it captures, or runs in a lambda that does), it keeps that box: its variables stay alive and shared
// (closures by reference).
template <class V> V BasicRuntime<V>::MakeLambda(const std::shared_ptr<const LambdaProto>& proto, bool owning) {
    auto& slot = lambdas[proto->id];
    if (slot != proto) slot = proto;
    V v = V::MakeMap();
    (*v.AsMap())["__lambda"] = V{(float)proto->id};
    if (moduleId) (*v.AsMap())["__mod"] = V{(float)moduleId};
    const V& env = scopes.back().env;
    if (env.IsMap()) {
        if (closures.size() >= closureSweepAt) {   // forget the boxes of lambdas that are gone
            for (auto it = closures.begin(); it != closures.end();) it = it->second.fn.expired() ? closures.erase(it) : std::next(it);
            closureSweepAt = closures.size() * 2 > 64 ? closures.size() * 2 : 64;
        }
        auto m = v.AsMap();
        closures[m.get()] = ClosureRef{std::weak_ptr<const void>(std::shared_ptr<const void>(m)), owning ? OwnedEnv(env) : env};
    }
    return v;
}

// `own (..) => ..` (design note 232): the boxes of the names it can see copied, each value copied as natively an
// owning lambda keeps copies; a change after it was made is not seen, and its own changes stay in it.
template <class V> V BasicRuntime<V>::OwnedEnv(const V& env) {
    if (!env.IsMap()) return env;
    V out = V::MakeMap();
    for (auto& kv : *env.AsMap())
        (*out.AsMap())[kv.first] = kv.first == "__up" ? OwnedEnv(kv.second) : CopyKept(kv.second);
    return out;
}
// ---- Generators ----------------------------------------------------------------------------------------------------
template <class V>
V BasicRuntime<V>::MakeGenerator(ChunkPtr code, V* slots, unsigned char* state, std::size_t n, const V& env,
                                 const std::vector<std::string>* boxed) {
    auto g = NewGenerator(std::move(code), slots, state, n, env, boxed);
    if (generators.size() >= genSweepAt) {   // drop the state of generators no value refers to any more
        for (auto it = generators.begin(); it != generators.end();) it = it->second.owner.expired() ? generators.erase(it) : std::next(it);
        genSweepAt = generators.size() * 2 > 64 ? generators.size() * 2 : 64;
    }
    const long long id = nextGenerator++;
    V v = V::MakeMap();
    (*v.AsMap())["__gen"] = V{(float)id};
    generators[id] = GenEntry{std::weak_ptr<const void>(std::shared_ptr<const void>(v.AsMap())), std::move(g)};
    return v;
}
template <class V>
std::unique_ptr<Generator<V>> BasicRuntime<V>::NewGenerator(ChunkPtr code, V* slots, unsigned char* state, std::size_t n,
                                                            const V& env, const std::vector<std::string>* boxed) {
    auto g = std::make_unique<Generator<V>>();
    g->code = std::move(code);
    g->slots.assign(slots, slots + n);
    g->state.assign(state, state + n);
    g->env = env;
    g->boxed = boxed;
    g->self = self;
    g->selfClass = selfClass;
    g->methodClass = methodClass;
    return g;
}
template <class V> Generator<V>* BasicRuntime<V>::GeneratorOf(const V& v) {
    if (generators.empty()) return nullptr;
    auto m = v.AsMap();
    if (!m) return nullptr;
    auto it = m->find("__gen");
    if (it == m->end()) return nullptr;
    auto g = generators.find((long long)it->second.AsFloat());
    return g == generators.end() ? nullptr : g->second.gen.get();
}
template <class V> bool BasicRuntime<V>::Resume(Generator<V>& g, V& out) {
    if (g.done) return false;
    if (g.running) throw RuntimeError("a generator can't ask itself for its next value", 0);
    detail::CallDepthGuard depthGuard(CallDepth(), limits.maxCallDepth, [] { return std::string("a generator"); });
    const int callerLine = curLine, callerCol = curCol;
    scopes.push_back(Env{});
    scopes.back().fnName = &detail::GeneratorScopeName();
    scopes.back().callerLine = callerLine; scopes.back().callerCol = callerCol;
    Env& e = scopes.back();
    if (!g.slots.empty()) { e.chunk = g.code.get(); e.slots = g.slots.data(); e.slotState = g.state.data(); }
    e.env = g.env;
    e.boxed = g.boxed;
    BumpVars();
    detail::PopScope<V> pop{*this};
    std::unique_ptr<detail::SelfScope<V>> selfScope;
    if (!g.selfClass.empty()) selfScope.reset(new detail::SelfScope<V>(*this, g.self, g.selfClass, g.methodClass));
    struct Running { bool& r; ~Running() { r = false; } } running{g.running};
    g.running = true;
    Flow f;
    try {
        f = RunChunk(*g.code, g.slots.empty() ? nullptr : g.slots.data(), g.state.empty() ? nullptr : g.state.data(), &g.run);
    } catch (...) {
        g.done = true;
        curLine = callerLine; curCol = callerCol;
        throw;
    }
    curLine = callerLine; curCol = callerCol;
    if (f == Flow::Yield) { out = std::move(g.run.value); return true; }
    g.done = true;   // it returned: its frame is no longer needed
    g.result = f == Flow::Return ? std::move(retVal) : V{};   // (an async body's task keeps it)
    g.slots.clear();
    g.state.clear();
    g.run = GenRun<V>{};
    return false;
}
// g.next() (the next value, or 0 once it has finished), g.done() (true once it has finished: asking may run it to its
// next yield), g.to_list() (every value left). Iterator objects (MoveNext / Current) are used by foreach.
template <class V> bool BasicRuntime<V>::GeneratorMethod(const V& v, const std::string& name, std::vector<V>&, V& out) {
    Generator<V>* g = GeneratorOf(v);
    if (!g) return false;
    auto peeked = [&](V& val) {
        auto m = v.AsMap();
        auto it = m->find("__peek");
        if (it == m->end()) return false;
        val = it->second;
        m->erase(it);
        return true;
    };
    if (name == "next" || name == "Next") {
        if (!peeked(out) && !Resume(*g, out)) out = V{};
        return true;
    }
    if (name == "done" || name == "Done") {
        auto m = v.AsMap();
        if (m->count("__peek")) { out = V{false}; return true; }
        V val;
        if (Resume(*g, val)) { (*m)["__peek"] = val; out = V{false}; }
        else out = V{true};
        return true;
    }
    if (name == "to_list" || name == "ToList") {
        out = V::MakeArray();
        V val;
        if (peeked(val)) out.AsArray()->push_back(val);
        while (Resume(*g, val)) {
            out.AsArray()->push_back(val);
            if (out.AsArray()->size() > (std::size_t)1 << 24) throw RuntimeError("to_list: the generator gave more than 16777216 values", 0);
        }
        return true;
    }
    return false;
}

// ---- Tasks (design note 73) -----------------------------------------------------------------------------------------
// Our own design: a stackless resume of the async body (the generator machinery: its frame and operand stack are
// kept between runs), a first-in first-out queue of ready tasks, and a list of delays. A task stopped at `await t`
// is in t's waiter list and is queued again when t ends; Op::Await then runs again and finds t ended.
namespace detail {
inline long long SteadyMs() {
    return (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}
} // namespace detail
template <class V> long long BasicRuntime<V>::TaskNowMs() const {
    return gameClockMs >= 0 ? (long long)gameClockMs : detail::SteadyMs();
}
template <class V> V BasicRuntime<V>::StartTask(std::unique_ptr<Generator<V>> g, long long deadline) {
    if (tasks.size() >= taskSweepAt) {   // drop ended tasks no value refers to (a failed one stays until it is seen)
        for (auto it = tasks.begin(); it != tasks.end();) {
            const TaskEntry& t = *it->second;
            const bool gone = t.done && t.owner.expired() && t.waiters.empty() && (!t.failed || t.seen);
            it = gone ? tasks.erase(it) : std::next(it);
        }
        taskSweepAt = tasks.size() * 2 > 64 ? tasks.size() * 2 : 64;
    }
    const long long id = nextTask++;
    V v = V::MakeMap();
    (*v.AsMap())["__task"] = V{(float)id};
    auto t = std::make_unique<TaskEntry>();
    t->owner = std::weak_ptr<const void>(std::shared_ptr<const void>(v.AsMap()));
    t->gen = std::move(g);
    t->deadline = deadline;
    tasks[id] = std::move(t);
    if (deadline > 0) timerTasks.push_back(id);
    else readyTasks.push_back(id);   // it starts when the scheduler next runs (an await, wait(), or the end of Run)
    return v;
}
template <class V> typename BasicRuntime<V>::TaskEntry* BasicRuntime<V>::TaskOf(const V& v) {
    if (tasks.empty()) return nullptr;
    auto m = v.AsMap();
    if (!m) return nullptr;
    auto it = m->find("__task");
    if (it == m->end()) return nullptr;
    auto t = tasks.find((long long)it->second.AsFloat());
    return t == tasks.end() ? nullptr : t->second.get();
}
template <class V> GenRun<V>* BasicRuntime<V>::RunningTaskRun() {
    if (runningTask == 0) return nullptr;
    auto t = tasks.find(runningTask);
    return t == tasks.end() || !t->second->gen ? nullptr : &t->second->gen->run;
}
template <class V> void BasicRuntime<V>::FinishTask(TaskEntry& t) {
    t.done = true;
    t.gen.reset();   // its frame is no longer needed
    for (long long w : t.waiters) readyTasks.push_back(w);
    t.waiters.clear();
}
template <class V> void BasicRuntime<V>::StepTask(long long id) {
    auto it = tasks.find(id);
    if (it == tasks.end() || it->second->done || !it->second->gen) return;
    TaskEntry* t = it->second.get();   // stays put: entries are unique_ptrs, and none is erased while one runs
    const long long outer = runningTask;
    runningTask = id;
    struct Back { long long& r; long long v; ~Back() { r = v; } } back{runningTask, outer};
    V out;
    bool parked = false;
    try {
        parked = Resume(*t->gen, out);
    } catch (const LimitError&) {
        throw;   // a limit stops the whole script, not one task
    } catch (...) {
        t->failed = true;
        t->error = std::current_exception();
        FinishTask(*t);
        return;
    }
    if (parked) return;   // stopped at an await: in the waiter list of the task it waits for
    t->result = std::move(t->gen->result);
    FinishTask(*t);
}
template <class V> bool BasicRuntime<V>::FireTimers(bool wait) {
    if (timerTasks.empty()) return false;
    // the earliest deadline first; the first made first among equal ones
    std::size_t best = 0;
    for (std::size_t i = 1; i < timerTasks.size(); ++i) {
        const TaskEntry& a = *tasks.at(timerTasks[i]);
        const TaskEntry& b = *tasks.at(timerTasks[best]);
        if (a.deadline < b.deadline || (a.deadline == b.deadline && timerTasks[i] < timerTasks[best])) best = i;
    }
    TaskEntry& t = *tasks.at(timerTasks[best]);
    const long long now = TaskNowMs();
    if (t.deadline > now) {
        if (!wait) return false;
        if (gameClockMs >= 0)   // the game's clock moves between frames, never inside one
            throw RuntimeError("a delay ends on a later frame here: `await` it inside an async function (a top-level "
                               "await or wait() would stop the game)", Ln(curLine));
        std::this_thread::sleep_for(std::chrono::milliseconds(t.deadline - now));
    }
    timerTasks.erase(timerTasks.begin() + (std::ptrdiff_t)best);
    FinishTask(t);
    return true;
}
template <class V> void BasicRuntime<V>::RunTasksUntil(const V& task, int line) {
    // `okayscript script`: t.Wait() in a task runs the other tasks until t ends, as natively a worker sleeps while
    // another runs them (design note 239); the running task is not in the ready queue, so it is never stepped inside
    // itself, and a wait for a task that waits for this one ends as "can never end". The engine's rules refuse it.
    if (runningTask != 0 && !detail::TypedNumbersOn())
        throw RuntimeError("a task cannot wait for another with wait(): write `await` in its async function", line);
    TaskEntry* t = TaskOf(task);
    while (t && !t->done) {
        if (!readyTasks.empty()) {
            const long long id = readyTasks.front();
            readyTasks.pop_front();
            StepTask(id);
        } else if (!FireTimers(true)) {
            throw RuntimeError("this task can never end: every task left is waiting for another", line);
        }
        t = TaskOf(task);
    }
}
template <class V> void BasicRuntime<V>::RunTasks(bool waitTimers) {
    if (runningTask != 0) return;
    for (;;) {
        if (!readyTasks.empty()) {
            const long long id = readyTasks.front();
            readyTasks.pop_front();
            StepTask(id);
            continue;
        }
        if (!FireTimers(waitTimers)) break;
    }
    // an error nobody awaited: thrown now, the first task's first
    long long first = 0;
    for (auto& kv : tasks)
        if (kv.second->failed && !kv.second->seen && kv.second->owner.expired() && (first == 0 || kv.first < first)) first = kv.first;
    if (first == 0 && waitTimers)
        for (auto& kv : tasks)
            if (kv.second->failed && !kv.second->seen && (first == 0 || kv.first < first)) first = kv.first;
    if (first != 0) {
        TaskEntry& t = *tasks.at(first);
        t.seen = true;
        std::rethrow_exception(t.error);
    }
}
template <class V> V BasicRuntime<V>::Delay(std::vector<V>& args, int line) {
    if (args.size() != 1 || !args[0].IsNumber()) throw RuntimeError("delay(ms) takes a number of milliseconds", line);
    const double ms = args[0].AsFloat();
    const long long wait = ms > 0 ? (long long)std::ceil(ms) : 0;
    const long long at = TaskNowMs() + wait;
    return StartTask(nullptr, at > 0 ? at : 1);
}
template <class V> bool BasicRuntime<V>::TaskMethod(const V& v, const std::string& name, std::vector<V>&, V& out) {
    TaskEntry* t = TaskOf(v);
    if (!t) return false;
    if (name == "done" || name == "Done") {
        out = V{t->done};
        return true;
    }
    if (name == "wait" || name == "Wait") {   // the top level's await, as a method
        RunTasksUntil(v, curLine);
        t = TaskOf(v);
        t->seen = true;
        if (t->failed) std::rethrow_exception(t->error);
        out = t->result;
        return true;
    }
    return false;
}

// ---- Events (design note 73) ----------------------------------------------------------------------------------------
// An object's event keeps its handlers in "__subs"; "__emitting" counts the emits running over it. While one runs, -=
// writes null over the handler (BinarySlow) instead of erasing it, so the indexes stay; the outermost emit erases them.
template <class V> void BasicRuntime<V>::EmitEvent(const V& ev, std::vector<V>& args, int line) {
    auto m = ev.AsMap();
    auto tag = m ? m->find("__event") : decltype(m->end()){};
    if (!m || tag == m->end())
        throw RuntimeError(std::string("`emit` needs an event (declared with `event Name`), got ") + detail::ValueKindName(ev), line);
    auto own = m->find("__subs");
    if (own == m->end() || !own->second.AsArray()) {   // a global event: the runtime's list
        FireSubs(tag->second.AsString(), args);
        return;
    }
    auto list = own->second.AsArray();
    if (auto ar = m->find("__arity"); ar != m->end() && detail::TypedNumbersOn() && (std::size_t)detail::NumOf(ar->second) != args.size()) {
        const std::size_t want = (std::size_t)detail::NumOf(ar->second);
        throw RuntimeError("error OS2221: this event takes " + std::to_string(want) + (want == 1 ? " argument" : " arguments") +
                           ", got " + std::to_string(args.size()), line);
    }
    struct Depth {
        decltype(m) map;
        decltype(list) subs;
        Depth(decltype(m) mm, decltype(list) l) : map(mm), subs(l) { Bump(1); }
        float Bump(float d) {
            V& c = (*map)["__emitting"];
            const float n = (c.IsNumber() ? c.AsFloat() : 0.0f) + d;
            c = V{n};
            return n;
        }
        ~Depth() {
            if (Bump(-1) > 0) return;
            map->erase("__emitting");
            auto ids = map->count("__ids") ? (*map)["__ids"].AsArray() : nullptr;   // the handlers removed meanwhile
            for (std::size_t i = subs->size(); i-- > 0;)
                if (!detail::IsCallableValue((*subs)[i])) {
                    subs->erase(subs->begin() + (std::ptrdiff_t)i);
                    if (ids && i < ids->size()) ids->erase(ids->begin() + (std::ptrdiff_t)i);
                }
        }
    } depth(m, list);
    const std::size_t n = list->size();   // one added during this emit is not called by it
    for (std::size_t i = 0; i < n && i < list->size(); ++i) {
        const V fnv = (*list)[i];
        if (!detail::IsCallableValue(fnv)) continue;   // removed during this emit
        std::vector<V> a = args;
        CallValue(fnv, a);
    }
}

// An event's own methods, as natively okay.core's Event (design note 232): Count(), Clear(), Subscribe(f) (its
// number), Cancel(number) and Unsubscribe(f) (whether one was there). The typed number model only.
template <class V> bool BasicRuntime<V>::EventMethod(const V& ev, const std::string& name, std::vector<V>& args, V& out) {
  if constexpr (!detail::HasInt<V>::value) {
    (void)ev; (void)name; (void)args; (void)out;
    return false;
  } else {
    if (!detail::TypedNumbersOn() || !ev.IsMap()) return false;
    auto m = ev.AsMap();
    if (!m || !m->count("__event") || !m->count("__subs")) return false;
    auto need = [&](std::size_t n) {
        if (args.size() != n)
            throw RuntimeError("error OS2005: `" + name + "` takes " + std::to_string(n) + (n == 1 ? " argument" : " arguments") +
                               ", got " + std::to_string(args.size()), 0);
    };
    auto subs = (*m)["__subs"].AsArray();
    if (name == "Count") {
        need(0);
        std::int64_t n = 0;
        for (const V& f : *subs) if (detail::IsCallableValue(f)) ++n;
        out = V::Int(n, IntKind::U64);
        return true;
    }
    if (name == "Clear") {
        need(0);
        for (std::size_t i = subs->size(); i-- > 0;)
            if (detail::IsCallableValue((*subs)[i])) detail::EventDrop(*m, i);
        out = V{};
        return true;
    }
    if (name == "Subscribe") {
        need(1);
        if (!detail::IsCallableValue(args[0])) throw RuntimeError("`Subscribe` takes a function", 0);
        out = V::Int(detail::EventAdd(*m, args[0]), IntKind::U64);
        return true;
    }
    if (name == "Unsubscribe") {
        need(1);
        out = V{detail::EventUnsubscribe(*m, args[0])};
        return true;
    }
    if (name == "Cancel") {
        need(1);
        const std::int64_t id = (std::int64_t)detail::NumOf(args[0]);
        bool found = false;
        auto ids = m->count("__ids") ? (*m)["__ids"].AsArray() : nullptr;
        for (std::size_t i = 0; id != 0 && ids && i < ids->size(); ++i)
            if ((std::int64_t)detail::NumOf((*ids)[i]) == id && detail::IsCallableValue((*subs)[i])) {
                detail::EventDrop(*m, i);
                found = true;
                break;
            }
        out = V{found};
        return true;
    }
    return false;
  }
}

// ---- Modules -------------------------------------------------------------------------------------------------------
template <class V> void BasicRuntime<V>::AddProgram(const Program& prog, const std::string& source) {
    for (auto& kv : prog.functions) functions[kv.first] = &kv.second;
    BumpCalls();
    for (auto& kv : prog.classes) classes[kv.first] = &kv.second;
    localNames.insert(prog.localNames.begin(), prog.localNames.end());
    statics = SharedStatics(source);   // `static` variables are shared by every run of this source
}
template <class V> BasicRuntime<V>* BasicRuntime<V>::ModuleOf(const V& fn) {
    if (!modules) return nullptr;
    auto m = fn.AsMap();
    if (!m) return nullptr;
    auto it = m->find("__mod");
    const int id = it == m->end() ? 0 : detail::SafeInt(it->second.AsFloat());
    if (id == moduleId || id < 0 || id >= (int)modules->byId.size()) return nullptr;
    return modules->byId[(std::size_t)id];
}
// import "file.okay": the file runs once, in a runtime of its own (its own globals and functions) with this one's
// natives, builtins, host and limits. Its exports are a map of its globals and its functions ({"__fn", "__mod"}).
template <class V> V BasicRuntime<V>::Import(const std::string& path, int line, bool lib) {
    if (lib) {   // `import okay.<name>`: a copy of the library module's exports (a script can't change the library's)
        const std::string name = path.substr(5);
        if (library) {
            auto it = library->find(name);
            if (it != library->end()) {
                V ex = V::MakeMap();
                if (auto m = it->second.AsMap()) for (auto& kv : *m) (*ex.AsMap())[kv.first] = kv.second;
                return ex;
            }
        }
        std::string have;
        if (library) for (auto& kv : *library) have += (have.empty() ? "" : ", ") + std::string("okay.") + kv.first;
        throw RuntimeError("`import " + path + "`: the script VM does not have this library module" +
                           (have.empty() ? std::string() : " (it has " + have + ")") +
                           "; `okayscript run` compiles it", Ln(line));
    }
    if (!modules) {
        modules = std::make_shared<ModuleSystem<V>>();
        modules->byId.push_back(this);
    }
    if (!modules->load) throw RuntimeError("import: this program can't load modules", Ln(line));
    std::string resolved, source, error;
    if (!modules->load(path, currentFile, resolved, source, error))
        throw RuntimeError("import \"" + path + "\": " + (error.empty() ? std::string("can't read it") : error), Ln(line));
    for (const std::string& l : modules->loading)
        if (l == resolved) {
            std::string chain;
            for (const std::string& c : modules->loadingNames) chain += c + " -> ";
            throw RuntimeError("import cycle: " + chain + path, Ln(line));
        }
    auto found = modules->byPath.find(resolved);
    if (found != modules->byPath.end()) return found->second->exports;   // loaded once, then shared
    auto mod = std::make_unique<typename ModuleSystem<V>::Module>();
    mod->path = resolved;
    mod->rt = std::make_unique<BasicRuntime<V>>();
    BasicRuntime<V>& r = *mod->rt;
    r.natives = natives;
    r.builtins = builtins;
    r.namedArgBuiltins = namedArgBuiltins;
    r.library = library;
    r.scriptFunctionsFirst = scriptFunctionsFirst;
    r.hooks = hooks;
    r.limits = limits;
    r.out = out;
    r.in = in;
    r.canonEvent = canonEvent;
    r.modules = modules;
    r.moduleId = (int)modules->byId.size();
    r.currentFile = resolved;
    modules->byId.push_back(&r);
    mod->prog = std::make_unique<Program>();
    try {
        struct ModuleParse {   // its top-level variables are its own functions' (design note 237)
            bool saved = ParsingImportedModule();
            ModuleParse() { ParsingImportedModule() = true; }
            ~ModuleParse() { ParsingImportedModule() = saved; }
        } moduleParse;
        LoadProgram(source, *mod->prog);   // a module may be source or a bytecode file
    } catch (const ScriptError& e) {
        modules->byId.back() = nullptr;
        throw RuntimeError("in " + path + (e.line ? ":" + std::to_string(e.line) : std::string()) + ": " + e.what(), Ln(line));
    }
    r.AddProgram(*mod->prog, source);
    typename ModuleSystem<V>::Module& m = *mod;
    modules->byPath[resolved] = std::move(mod);
    modules->loading.push_back(resolved);
    modules->loadingNames.push_back(path);
    struct Done {
        ModuleSystem<V>& m;
        ~Done() { m.loading.pop_back(); m.loadingNames.pop_back(); }
    } done{*modules};
    try {
        r.RunBody(m.prog->top, m.prog->topCode);
    } catch (ExitRequest&) {
        throw;
    } catch (const ScriptError& e) {
        modules->byId[(std::size_t)r.moduleId] = nullptr;
        modules->byPath.erase(resolved);   // a failed module is not kept: importing it again tries again
        throw RuntimeError("in " + path + (e.line ? ":" + std::to_string(e.line) : std::string()) + ": " + e.what(), Ln(line));
    }
    V ex = V::MakeMap();
    for (auto& kv : r.Global().vars)
        if (kv.first.compare(0, 2, "__") != 0) (*ex.AsMap())[kv.first] = kv.second;
    for (auto& kv : m.prog->functions) {
        V fn = V::MakeMap();
        (*fn.AsMap())["__fn"] = V{kv.first};
        (*fn.AsMap())["__mod"] = V{(float)r.moduleId};
        (*ex.AsMap())[kv.first] = fn;
    }
    m.exports = ex;
    m.done = true;
    return ex;
}
// `a[i] op= rhs` on a class object, a list or a map (the caller has checked it is one of those).
template <class V>
V BasicRuntime<V>::IndexCompound(const V& a, const V& rhs, const V& index, Tok op) {
    using detail::SafeInt;
    if constexpr (detail::HasInt<V>::value) {   // design note 236
        if (dyn::IsDynamic(a) && detail::TypedNumbersOn()) return dyn::IndexCompound(a, index, rhs, op);
    }
    auto apply = [&](const V& cur) -> V {
        if (detail::IntOf(cur) || detail::IntOf(rhs) || detail::TypedNum(cur) || detail::TypedNum(rhs))
            return detail::Arith<V>(op, cur, rhs);   // whole numbers stay exact; the typed model's rules
        switch (op) {
            case Tok::Plus:  if (cur.IsString() || rhs.IsString()) return V{detail::JoinText(cur.AsString(), rhs.AsString())};
                             return V{cur.AsFloat() + rhs.AsFloat()};
            case Tok::Minus: return V{cur.AsFloat() - rhs.AsFloat()};
            case Tok::Star:  return V{cur.AsFloat() * rhs.AsFloat()};
            case Tok::Slash: { const float d = rhs.AsFloat(); return V{d != 0 ? cur.AsFloat() / d : 0.0f}; }
            case Tok::Percent: { const float d = rhs.AsFloat(); return V{d != 0 ? std::fmod(cur.AsFloat(), d) : 0.0f}; }
            default:         return rhs;
        }
    };
    if (detail::IsClassInstance(a)) {
        if (detail::TypedNumbersOn() && (FindMethod(ClassOf(a), "At") || FindMethod(ClassOf(a), "Get")))
            throw RuntimeError("`x[i] op= v` on " + ClassOf(a)->name + " changes the place its method At gives (a `ref` "
                               "result), which the script VM does not have yet: call a method that sets it", 0);
        const std::string k = index.AsString();
        V next = apply(GetMember(a, k, true));
        SetMember(a, k, next, true);
        return next;
    }
    if (auto v = a.AsArray()) {
        const int i = SafeInt(index.AsFloat());
        if (i >= 0 && i < (int)v->size()) { (*v)[i] = detail::ItemFor(a, apply((*v)[i])); return (*v)[i]; }
        if (detail::TypedNumbersOn()) detail::IndexPanic(index, v->size());
    } else if (auto m = a.AsMap()) {
        const std::string k = index.AsString();
        // `m[k] += v` changes a value that must be there, as natively (design note 216)
        if (!m->count(k) && detail::TypedNumbersOn()) throw PanicError("the Map has no such key", 0);
        V cur = m->count(k) ? (*m)[k] : V{};
        (*m)[k] = detail::ItemFor(a, apply(cur));
        return (*m)[k];
    }
    return V{};
}
// `name += f` / `name -= f`: subscribe or unsubscribe f for the event `name`.
template <class V> V BasicRuntime<V>::Subscribe(const std::string& event, bool remove, const V& fn) {
    // An object's own event (`enemy.Died += f`, or `Died += f` inside its methods): its own listener list.
    {
        std::string buf;
        const std::string& key = detail::StripThis(event, self, buf);
        V ev;
        bool ok = false;
        if (key.find('.') != std::string::npos) {
            ev = GetDotted(key, ok);
        } else if (!selfClass.empty() && detail::IsClassInstance(self) && SelfField(key)) {
            auto it = self.AsMap()->find(key);
            if (it != self.AsMap()->end()) { ev = it->second; ok = true; }
        }
        if (!ok && key.find('.') == std::string::npos && Has(key)) {   // a top-level event (design note 232)
            ev = Get(key);
            ok = true;
        }
        if (ok) if (auto m = ev.AsMap()) if (m->count("__subs") && m->count("__event")) {
            BinarySlow(remove ? Tok::Minus : Tok::Plus, ev, fn);
            return fn;
        }
    }
    if (remove) RemoveSub(event, fn); else AddSub(event, fn);
    return fn;
}
// The right side is a name: a variable holding a lambda, or a script function no variable hides. False: neither, so
// it is plain compound assignment.
template <class V> bool BasicRuntime<V>::SubscribeByName(const std::string& event, const std::string& n, bool remove, V& out) {
    if (Has(n) && IsLambda(Get(n))) { out = Subscribe(event, remove, Get(n)); return true; }
    if (!Has(n) && functions.count(n)) {
        V fn = V::MakeMap();
        (*fn.AsMap())["__fn"] = V{n};
        out = Subscribe(event, remove, fn);
        return true;
    }
    return false;
}
// The current value of the name `name op= rhs` changes (dotted names and `this.` included).
template <class V> V BasicRuntime<V>::CompoundCurrent(const std::string& name) {
    std::string buf;
    const std::string& key = detail::StripThis(name, self, buf);
    bool ok = false;
    V cur;
    if (key.find('.') != std::string::npos) cur = GetDotted(key, ok);
    if (!ok) cur = (key == "this" && detail::IsClassInstance(self)) ? self : Get(key);
    return cur;
}
template <class V> V BasicRuntime<V>::EvalCode(const Expr* e, ChunkPtr& code) {
    if (!code) {
        if (!e) return V{};
        code = CompileExpr(*e);
    }
    RunChunk(*code);
    return std::move(retVal);
}

} // namespace okayscript
#include "okayscript/detail/Debug.ipp"
