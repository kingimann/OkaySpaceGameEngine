#pragma once
// Small helpers of the OkayScript core, for any value type V with the script-value interface (okayscript::Value, or
// the engine's vs::VsValue): safe number casts, null, equality, typed-variable conversion. The rules are the engine
// OkayScriptVM's (written for this project).
#include "okayscript/Environment.hpp"
#include "okayscript/Error.hpp"
#include "okayscript/detail/TypedNumbers.hpp"   // the typed number model (standalone value only)
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <limits>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace okayscript {
namespace detail {

/// Whether a value type has 64-bit whole numbers (IntPtr / V::Int): the standalone okayscript::Value does, the
/// engine's value does not, so for the engine every integer path below compiles away and its rules stay the same.
template <class V, class = void> struct HasInt : std::false_type {};
template <class V> struct HasInt<V, std::void_t<decltype(std::declval<const V&>().IntPtr())>> : std::true_type {};
/// The whole number in v, or nullptr (always nullptr for a value type without them).
template <class V> inline const std::int64_t* IntOf(const V& v) {
    if constexpr (HasInt<V>::value) return v.IntPtr();
    else { (void)v; return nullptr; }
}
/// A whole number as a value: an Int where the value type has them, else the number (a 32-bit float).
template <class V> inline V MakeInt(std::int64_t i) {
    if constexpr (HasInt<V>::value) return V::Int(i);
    else return V{(float)i};
}
/// A number of the typed number model (a whole number with its type, or a Real); always false for the engine's value.
template <class V> inline bool TypedNum(const V& v) {
    if constexpr (HasInt<V>::value) return v.IsTypedNumber();
    else { (void)v; return false; }
}
/// A literal with no type yet, stored where no type is declared, settles (an int, a double): detail/TypedNumbers.hpp.
template <class V> inline void Settle(V& v) {
    if constexpr (HasInt<V>::value) { if (v.IsTypedNumber()) SettleLiteral(v); }
    else (void)v;
}

/// The two ends of `for i in lo..hi` and `repeat hi` (Op::RangeStart, design note 125): whole numbers, of one type in
/// the typed number model (TypedRange); under the engine's rules, numbers with no fraction.
template <class V> inline void RangeEnds(V& lo, V& hi, bool repeat) {
    if constexpr (HasInt<V>::value) {
        if (TypedNumbersOn() && TypedRange(lo, hi, repeat)) return;
    }
    for (const V* v : {&lo, &hi}) {
        if (IntOf(*v)) continue;
        const double d = v->IsNumber() ? (double)v->AsFloat() : 0.5;
        if (d != std::floor(d))
            throw RuntimeError(repeat ? "`repeat` needs a whole number of times" : "a range walks whole numbers", 0);
    }
}

// Number -> integer without undefined behaviour: NaN is 0, out-of-range values clamp.
inline int SafeInt(double v) {
    if (v != v) return 0;
    if (v >= 2147483648.0) return std::numeric_limits<int>::max();
    if (v <= -2147483649.0) return std::numeric_limits<int>::min();
    return static_cast<int>(v);
}
inline long long SafeInt64(double v) {
    if (v != v) return 0;
    if (v >= 9223372036854775808.0) return std::numeric_limits<long long>::max();
    if (v <= -9223372036854775808.0) return std::numeric_limits<long long>::min();
    return static_cast<long long>(v);
}
/// Negative values and NaN read as 0.
inline std::size_t SafeSize(double v) {
    if (!(v > 0.0)) return 0;
    if (v >= static_cast<double>(std::numeric_limits<std::size_t>::max())) return std::numeric_limits<std::size_t>::max();
    return static_cast<std::size_t>(v);
}

/// The longest text a script may build (64 Mi characters): `s + s` in a loop or PadLeft(1e9) is a runtime error
/// instead of using up all memory.
constexpr std::size_t kMaxTextLength = std::size_t(1) << 26;
inline void CheckTextLength(std::size_t n) {
    if (n > kMaxTextLength)
        throw RuntimeError("text too long (more than " + std::to_string(kMaxTextLength) + " characters)", 0);
}
/// a + b as text, refusing a result over kMaxTextLength.
inline std::string JoinText(const std::string& a, const std::string& b) {
    CheckTextLength(a.size() + b.size());
    return a + b;
}

/// The vector type of a value type (what AsVec3 returns).
template <class V> using VecOf = decltype(std::declval<const V&>().AsVec3());
/// Calls a lambda value with arguments.
template <class V> using LambdaInvoker = std::function<V(const V&, std::vector<V>&)>;

template <class V> bool IsLambdaValue(const V& v) {
    auto m = v.AsMap();
    return m && m->count("__lambda");
}
/// A new list of these values (the engine's value has no List constructor).
template <class V> V ListOf(std::initializer_list<V> items) {
    V v = V::MakeArray();
    for (const V& x : items) v.AsArray()->push_back(x);
    return v;
}
/// A value a call can run: a lambda, a named function {"__fn": name} (a module's has "__mod" too), or an event
/// {"__event": name} (calling it raises the event).
template <class V> bool IsCallableValue(const V& v) {
    auto m = v.AsMap();
    return m && (m->count("__lambda") || m->count("__fn") || m->count("__event"));
}
/// A plain-class object: a map tagged with the class that made it.
template <class V> bool IsClassInstance(const V& v) {
    auto m = v.AsMap();
    if (!m) return false;
    auto it = m->find("__class");
    return it != m->end() && it->second.IsString();
}

} // namespace detail

// ---- `T?` in the typed number model (design note 135): what `xs.Find(f)` gives, as natively an Optional<T>: a map
// {"__optional": has, "value": item}. It prints `Has(item)` or `None`; `??` and `?.` take the item out; `is None`.
template <class V> V MakeOptional(const V* item) {
    V m = V::MakeMap();
    auto& mp = *m.AsMap();
    mp["__optional"] = V{item != nullptr};
    if (item) mp["value"] = *item;
    return m;
}
/// 0: not an optional, 1: None, 2: Has(item).
template <class V> int OptionalState(const V& v) {
    if (!v.IsMap()) return 0;
    auto m = v.AsMap();
    if (!m) return 0;
    auto it = m->find("__optional");
    if (it == m->end()) return 0;
    return it->second.AsBool() ? 2 : 1;
}
template <class V> V OptionalItem(const V& v) {
    auto m = v.AsMap();
    auto it = m->find("value");
    return it == m->end() ? V{} : it->second;
}
/// The engine's null: the number 0, an empty list/map reference, or a handle to an object that is gone. A number of the
/// typed number model (`okayscript script`) is never null, as natively a number is never None: only the untyped 0
/// that stands for nothing is (an unset variable, `null`, a function that returns nothing, a missing item),
/// so `xs.Find(f) ?? other` gives a 0 that was found (design note 130); a `T?` None is null too (design note 135).
template <class V> bool IsNullish(const V& v) {
    if (v.IsBool() || v.IsString() || v.IsVec3()) return false;
    if constexpr (detail::HasInt<V>::value) {
        if (v.IsTypedNumber()) return false;
    }
    if (v.IsObject()) return !v.AsBool();
    if (v.IsArray()) return !v.AsArray();
    if (v.IsMap()) return !v.AsMap() || OptionalState(v) == 1;
    return v.IsNumber() && v.AsFloat() == 0.0f;
}

/// `==` in scripts. Class objects are equal only to themselves; a handle equals the same handle, its name as text, or
// null once its object is gone; text compares as text; anything else as numbers (so two lists of one length are equal).
template <class V> bool ValuesEqual(const V& a, const V& b) {
    if (a.IsMap() != b.IsMap()) {   // `Has(x) == y` is `x == y`, as natively (design note 146); None is only null
        const V& m = a.IsMap() ? a : b;
        const V& o = a.IsMap() ? b : a;
        if (OptionalState(m) == 2 && !IsNullish(o)) return ValuesEqual(OptionalItem(m), o);
    }
    if constexpr (detail::HasInt<V>::value) {   // the typed number model: by value, whatever the types
        if (a.IsTypedNumber() || b.IsTypedNumber()) {
            V r;
            if (detail::TypedBinary(Tok::Eq, a, b, r)) return r.AsBool();
        }
    }
    if (const std::int64_t* x = detail::IntOf(a)) {
        if (const std::int64_t* y = detail::IntOf(b)) return *x == *y;
        if (b.IsNumber() || b.IsBool()) return (double)*x == (double)b.AsFloat();
    } else if (const std::int64_t* y = detail::IntOf(b)) {
        if (a.IsNumber() || a.IsBool()) return (double)a.AsFloat() == (double)*y;
    }
    if (a.IsMap() || b.IsMap()) {   // `T?` (design note 135): None equals None and null; Has(x) only Has(y) with x == y
        const int oa = OptionalState(a), ob = OptionalState(b);
        if (oa || ob) {
            if (oa == 2 && ob == 2) return ValuesEqual(OptionalItem(a), OptionalItem(b));
            return IsNullish(a) && IsNullish(b);
        }
    }
    if (detail::IsClassInstance(a) || detail::IsClassInstance(b)) {
        if (detail::IsClassInstance(a) && detail::IsClassInstance(b)) return a.AsMap().get() == b.AsMap().get();
        return false;
    }
    if (a.IsObject() || b.IsObject()) {
        if (a.IsObject() && b.IsObject()) return a.AsObjectId() == b.AsObjectId() || (IsNullish(a) && IsNullish(b));
        const V& o = a.IsObject() ? a : b;
        const V& x = a.IsObject() ? b : a;
        if (x.IsString()) return o.AsString() == x.AsString();
        if (x.IsBool()) return o.AsBool() == x.AsBool();
        return IsNullish(o) && IsNullish(x);
    }
    if (a.IsString() || b.IsString()) return a.AsString() == b.AsString();
    return a.AsFloat() == b.AsFloat();
}

namespace detail {
template <class V> const char* ValueKindName(const V& v) {
    if (v.IsString()) return "text";
    if (v.IsBool()) return "true/false";
    if (v.IsNumber()) return "a number";
    if (v.IsVec3()) return "a vector";
    if (v.IsArray()) return "a list";
    if (auto m = v.AsMap(); m && m->count("__optional")) return "a `T?` (take its value out with `??` or `match`)";
    if (v.IsMap()) return "a map";
    return "that value";
}
} // namespace detail

/// Convert `v` for a variable `name` of `kind`, or throw a RuntimeError (line 0: the statement fills it in).
template <class V> V CoerceToKind(unsigned char kind, const V& v, const std::string& name) {
    if constexpr (detail::HasInt<V>::value) {   // the typed number model: the exact type, range-checked
        if (IsExactNumberKind(kind) && detail::TypedNumbersOn()) {
            V out;
            if (detail::TypedCoerce(kind, v, out)) return out;
            if (v.IsString() || v.IsBool() || v.IsArray() || v.IsMap() || v.IsVec3())
                throw RuntimeError("'" + name + "' is " + KindName(kind, true) + ", so it can't hold " + detail::ValueKindName(v), 0);
        }
    }
    auto fail = [&](const char* hint) -> V {
        throw RuntimeError("'" + name + "' is " + KindName(kind) + ", so it can't hold " + detail::ValueKindName(v) + hint, 0);
    };
    switch (CoarseKind(kind)) {
        case KInt:
            if (detail::IntOf(v)) return v;   // a whole number already
            if (v.IsNumber()) return V{(float)detail::SafeInt64(v.AsFloat())};   // drops the fraction, like (int)
            if (v.IsBool()) return V{v.AsBool() ? 1.0f : 0.0f};
            return fail(v.IsString() ? " (use int.Parse(text))" : "");
        case KFloat:
            if (detail::IntOf(v)) return V{v.AsFloat()};
            if (v.IsNumber()) return v;
            if (v.IsBool()) return V{v.AsBool() ? 1.0f : 0.0f};
            return fail(v.IsString() ? " (use float.Parse(text))" : "");
        case KBool:
            if (v.IsBool()) return v;
            if (v.IsNumber()) return V{v.AsFloat() != 0.0f};
            if (v.IsObject()) return V{v.AsBool()};   // an object reference: true while it exists
            return fail("");
        case KString:
            if (v.IsString()) return v;
            if (v.IsObject()) return v;   // keeps its identity and still reads as the object's name
            return fail(" (turn it into text with $\"{value}\" or .ToString())");
        default: return v;
    }
}
template <class V> V DefaultForKind(unsigned char kind) {
    if constexpr (detail::HasInt<V>::value) {   // the typed number model: a zero of the exact type
        if (IsExactNumberKind(kind) && detail::TypedNumbersOn()) {
            V out;
            if (detail::TypedCoerce(kind, V::Int(0, IntKind::Lit), out)) return out;
        }
    }
    switch (CoarseKind(kind)) { case KBool: return V{false}; case KString: return V{std::string()};
                                default: return V{}; }
}

namespace detail {
// ---- Lists and maps with a type for their items (design note 126, one language with the native compiler): the typed
// number model of `okayscript script` keeps the item type of `List<int> xs = ..` (or the value type of `Map<string,
// long> m = ..`) with the list (ValueList::itemKind, ValueMap::valueKind), so what is put in later is converted and
// checked as natively, where a List<T> holds only T. The engine's value has no such field: there all of this does
// nothing, and its rules are unchanged.

/// The type a list's items (or a map's values) must have: KAny when any value may go in.
template <class V> unsigned char ItemKindOf(const V& c) {
    if constexpr (HasInt<V>::value) {
        if (auto a = c.AsArray()) return a->itemKind;
        if (auto m = c.AsMap()) return m->valueKind;
    }
    (void)c;
    return KAny;
}
/// v as an item of a list (or a value of a map) whose items are `kind`: a number converted to that type (range-checked),
/// anything else only when it is of that kind. A RuntimeError (line 0: the statement fills it in) otherwise.
template <class V> V OptionalValue(V v, unsigned char kind);
template <class V> V AsItem(unsigned char kind, const V& v, bool ofMap = false) {
    if constexpr (HasInt<V>::value) {
        if ((kind & kOptionalItems) && TypedNumbersOn()) return OptionalValue(v, (unsigned char)(kind & 0x0F));   // a `T?` item
        const unsigned char k = (unsigned char)(kind & 0x0F);
        if (k == KAny || !TypedNumbersOn()) return v;
        auto refuse = [&]() -> V {
            throw RuntimeError(std::string(ofMap ? "a value of this map is " : "an item of this list is ") + KindName(k, true) +
                                   ", so it can't be " +
                                   (v.RealPtr() ? std::string("a float") : std::string(ValueKindName(v))), 0);
        };
        if (IsExactNumberKind(k)) {
            if (!v.IsNumber()) return refuse();
            if (k != KF32 && k != KF64) {   // a whole-number type takes no float (natively OS2002)
                if (v.RealPtr()) return refuse();
                if (const auto* f = v.NumberPtr(); f && *f != std::floor(*f)) return refuse();
            }
            V out;
            if (TypedCoerce(k, v, out)) return out;
            return refuse();
        }
        if (k == KString) return v.IsString() ? v : refuse();
        if (k == KBool) return v.IsBool() ? v : refuse();
    }
    (void)kind;
    return v;
}
/// v put into the list or map c (Add, Insert, `c[i] = v`): as AsItem for c's item type.
template <class V> V ItemFor(const V& c, const V& v) {
    const unsigned char k = ItemKindOf(c);
    return k == KAny ? v : AsItem(k, v, c.IsMap());
}
/// v given to a declaration, a parameter or a field of a `List<T>` or `Map<K, V>` (`items`: CollectionItems; design
/// notes 126 and 131), with the typed number model on: a list (map) with no item type yet gets T, each item (value)
/// converted and checked; one that has another item type already is refused, as natively (OS2002, "expected
/// List<int>, found List<long>"). An empty list where a map is wanted (`{}` is one) becomes an empty map. Anything
/// else is returned as it is. `ownCopy` (a parameter, design note 135): a list or map with no item type yet is not
/// typed in place, which would change the caller's own one; the parameter gets a typed copy (natively the caller's
/// list had its type already, and a parameter only reads it).
template <class V> V OptionalValue(V v, unsigned char kind);
template <class V> V TypedCollection(V v, unsigned char items, bool ownCopy = false) {
    if constexpr (HasInt<V>::value) {
        if (!items || !TypedNumbersOn()) return v;
        if (items & kOptionalItems) return OptionalValue(std::move(v), (unsigned char)(items & 0x0F));   // design note 138
        // a list's or map's items of a `T?` (design note 192) are kept as kOptionalItems with T's kind
        const unsigned char k = (items & kOptionalListItems) ? (unsigned char)(kOptionalItems | (items & 0x0F))
                                                             : (unsigned char)(items & 0x0F);
        const bool isMap = (items & 0x20) != 0;
        auto word = [](unsigned char kind) {
            std::string s = KindName((unsigned char)(kind & 0x0F), true);
            const std::size_t sp = s.find(' ');
            if (sp != std::string::npos) s = s.substr(sp + 1);
            return (kind & kOptionalItems) ? "Optional<" + s + ">" : s;
        };
        auto differ = [&](unsigned char had) {
            if (k == KAny || had == KAny || had == k) return;
            throw RuntimeError(isMap ? "expected a Map of " + word(k) + " values, found one of " + word(had) + " values"
                                     : "expected List<" + word(k) + ">, found List<" + word(had) + ">", 0);
        };
        if (isMap && v.IsArray() && v.AsArray() && v.AsArray()->empty()) v = V::MakeMap();
        if (auto arr = v.AsArray()) {
            if (isMap) return v;
            differ(arr->itemKind);
            if (arr->itemKind == k) return v;
            if (ownCopy) {
                V copy = V::MakeArray();
                auto out = copy.AsArray();
                out->reserve(arr->size());
                for (const V& x : *arr) out->push_back(AsItem(k, x));
                out->itemKind = k;
                return copy;
            }
            for (V& x : *arr) x = AsItem(k, x);
            arr->itemKind = k;
        } else if (auto m = v.AsMap()) {
            if (!isMap || IsClassInstance(v) || IsCallableValue(v)) return v;
            differ(m->valueKind);
            if (m->valueKind == k) return v;
            if (ownCopy) {
                V copy = V::MakeMap();
                auto out = copy.AsMap();
                for (const auto& kv : *m) (*out)[kv.first] = AsItem(k, kv.second, true);
                out->valueKind = k;
                return copy;
            }
            for (auto& kv : *m) kv.second = AsItem(k, kv.second, true);
            m->valueKind = k;
        }
    }
    (void)items;
    return v;
}
/// `List<int> xs = value` / `Map<string, int> m = value` (the parser wraps the value in a call of __typed_items with
/// the item kind, and 1 for a map): every item (value) converted and checked, and the kind kept with the list (map).
/// An empty list where a map is declared (`{}` is one) becomes an empty map. Anything else is returned as it is.
template <class V> V TypedItems(std::vector<V>& a) {
    if (a.empty()) return V{};
    if (a.size() < 3) return a[0];
    return TypedCollection(a[0], CollectionItems((unsigned char)SafeInt(a[1].AsFloat()), a[2].AsBool()));
}
/// v where a `T?` of `kind` is wanted (design note 138: `long? x = 5`, a `T?` parameter, field or result), with the
/// typed number model on, as natively: a `T?` stays one (its item converted to T), the VM's nothing (`None`, `null`, a
/// function that gave nothing) is None, and any other value becomes `Has(value)`, converted to T (a number to its
/// exact type; text where a number is wanted is refused, natively OS2002). The engine's rules: v as it is.
template <class V> V OptionalValue(V v, unsigned char kind) {
    if constexpr (HasInt<V>::value) {
        if (!TypedNumbersOn()) return v;
        auto item = [&](const V& x) -> V {
            if (kind == KAny) return x;
            const bool ok = IsExactNumberKind(kind) ? x.IsNumber() && !((kind != KF32 && kind != KF64) && x.RealPtr())
                                                    : kind == KString ? x.IsString() : kind == KBool ? x.IsBool() : true;
            V out;
            if (ok && !IsExactNumberKind(kind)) return x;
            if (ok && TypedCoerce(kind, x, out)) return out;
            std::string want = KindName(kind, true);
            want = want.substr(want.find(' ') + 1);
            throw RuntimeError("expected " + want + "?, found " + (x.RealPtr() ? std::string("a float") : std::string(ValueKindName(x))), 0);
        };
        const int st = OptionalState(v);
        if (st == 1) return v;
        if (st == 2) {
            const V had = OptionalItem(v);
            const V conv = item(had);
            return MakeOptional(&conv);
        }
        if (IsNullish(v)) return MakeOptional<V>(nullptr);
        const V conv = item(v);
        return MakeOptional(&conv);
    }
    (void)kind;
    return v;
}
/// The items of a list literal `[1, 2.5]` in the typed number model: a whole-number literal that fits an int becomes
/// an int and a float literal a double, as natively (an array's items have the type of its first); one that does not
/// fit stays as it is, for the declared type to convert (`List<long> xs = [3000000000]`).
template <class V> void SettleItem(V& v) {
    if constexpr (HasInt<V>::value) {
        if (!TypedNumbersOn()) return;
        if (const Int64* x = v.IntValuePtr()) {
            if (x->kind == IntKind::Lit && x->v >= INT32_MIN && x->v <= INT32_MAX) v = V::Int(x->v, IntKind::I32);
        } else if (const Real* r = v.RealPtr()) {
            if (r->kind == RealKind::Lit) v = V::MakeReal(r->v, RealKind::F64);
        }
    }
    (void)v;
}
/// The panics of the typed number model for lists and maps, worded as the native library's (okay.collections).
template <class V> [[noreturn]] void IndexPanic(const V& index, std::size_t n) {
    const std::int64_t* w = IntOf(index);
    const long long i = w ? (long long)*w : SafeInt64(index.AsFloat());
    throw PanicError("index out of bounds (index " + std::to_string(i) + ", length " + std::to_string(n) + ")", 0);
}

// What `new List<T>()`, `new Dictionary<K, V>()` and `new T[n]` turn into (the parser lowers them to calls of
// __new_list / __new_map / __new_array); the standalone interpreter and the engine both register these.
template <class V> V NewList(std::vector<V>& a) {
    V v = V::MakeArray();
    if (!a.empty()) if (auto src = a[0].AsArray()) *v.AsArray() = *src;   // initializer / copy
    return v;
}
template <class V> V NewArray(std::vector<V>& a) {
    V v = V::MakeArray();
    const int n = a.empty() ? 0 : SafeInt(a[0].AsFloat());
    if (n > 0) v.AsArray()->assign((std::size_t)(n < (1 << 20) ? n : (1 << 20)), V{0.0f});
    return v;
}
template <class V> V NewMap(std::vector<V>& a) {
    V v = V::MakeMap();
    if (a.empty()) return v;
    if (auto src = a[0].AsMap()) { *v.AsMap() = *src; return v; }
    if (auto pairs = a[0].AsArray())                          // { {"a", 1}, {"b", 2} }
        for (auto& pr : *pairs)
            if (auto kv = pr.AsArray(); kv && kv->size() >= 2) (*v.AsMap())[(*kv)[0].AsString()] = (*kv)[1];
    return v;
}
// ---- `ref` arguments (design note 139): `F(ref x)` passes x marked ({"__ref": x}); a function with `ref` parameters
// gives back {"__refcall": result, "__out": [last value of each `ref` argument, by argument]}, and the call's code
// writes each into its place (Parser.cpp, WithRefWrites).
template <class V> bool IsRefMark(const V& v) {
    auto m = v.AsMap();
    return m && m->count("__ref");
}
/// A List or Map value itself (not a class or struct object, a function value, an event or a `T?`).
template <class V> bool IsPlainCollection(const V& v) {
    if (v.IsArray()) return true;
    auto m = v.AsMap();
    return m && !IsClassInstance(v) && !IsCallableValue(v) && !m->count("__optional") && !m->count("__ref");
}
/// A List or Map method that changes it (natively one that takes `ref this`).
inline bool ChangesCollection(const std::string& m) {
    static const char* const kChanging[] = {"Add", "AddRange", "Clear", "Dequeue", "Enqueue", "Insert", "Pop", "Push",
        "Remove", "RemoveAll", "RemoveAt", "RemoveLast", "Reverse", "Set", "Sort", "TryAdd", "clear", "insert", "pop",
        "push", "remove", "remove_at", "reverse", "set", "sort"};
    for (const char* c : kChanging) if (m == c) return true;
    return false;
}
/// Argument i of a call of fn: unmarked for a `ref` parameter (one not written `ref` at the call is OS2048, as is
/// `ref` before an argument of another parameter); in the typed number model a `ref` argument has exactly the
/// parameter's number type (OS2002).
template <class V, class Fn> V RefArgument(const Fn& fn, std::size_t i, const V& v, unsigned char kind) {
    const std::string name = fn.name.substr(fn.name.rfind('.') + 1);
    const bool marked = IsRefMark(v);
    if (!fn.IsRefParam(i)) {
        if (marked) throw RuntimeError("error OS2048: this parameter of `" + name + "` is not `ref`: leave `ref` out", 0);
        return v;
    }
    if (!marked) throw RuntimeError("error OS2048: `" + name + "` changes this argument: write `ref` before it", 0);
    V item = v.AsMap()->at("__ref");
    if constexpr (HasInt<V>::value) {
        std::string had;
        if (TypedNumbersOn() && IsExactNumberKind(kind) && TypedTypeName(item, had)) {
            std::string want = KindName(kind, true);
            want = want.substr(want.find(' ') + 1);
            if (had != want)
                throw RuntimeError("error OS2002: expected " + want + ", found " + had +
                                   " (a `ref` argument has exactly the parameter's type)", 0);
        }
    }
    return item;
}
template <class V> V RefResult(V ret, V outs) {
    V m = V::MakeMap();
    (*m.AsMap())["__refcall"] = std::move(ret);
    (*m.AsMap())["__out"] = std::move(outs);
    return m;
}
/// The builtins the parser's lowerings call (the standalone interpreter and the engine register the same set):
/// `new List<T>()` and friends (__new_list, __new_array, __new_map), `List<int> xs = ..` (__typed_items, design note
/// 126), and `T?` and `match` (design note 138): __optional(v, kind) is OptionalValue, __none() is None (the engine's
/// rules: null), __item(o) the item of a Has (anything else as it is), __bound(x) true (an assignment inside a
/// condition: a pattern's name or `match`'s value), __no_arm() the error when no arm took the value.
template <class V, class Map> void InstallSyntaxBuiltins(Map& b) {
    b["__new_list"] = NewList<V>;
    b["__new_array"] = NewArray<V>;
    b["__new_map"] = NewMap<V>;
    b["__typed_items"] = TypedItems<V>;
    b["__optional"] = [](std::vector<V>& a) {
        if (a.empty()) return V{};
        return OptionalValue<V>(a[0], a.size() > 1 ? (unsigned char)(SafeInt(a[1].AsFloat()) & 0x0F) : (unsigned char)KAny);
    };
    b["__none"] = [](std::vector<V>&) {
        if constexpr (HasInt<V>::value) { if (TypedNumbersOn()) return MakeOptional<V>(nullptr); }
        return V{};
    };
    b["__item"] = [](std::vector<V>& a) { return a.empty() ? V{} : OptionalState(a[0]) == 2 ? OptionalItem(a[0]) : a[0]; };
    b["__bound"] = [](std::vector<V>&) { return V{true}; };
    b["__no_arm"] = [](std::vector<V>&) -> V { throw RuntimeError("no arm of this `match` takes the value", 0); };
    // `Color.Green` (design note 142): in the typed number model a case that prints its name, {"__enum": "Color",
    // "name": "Green", "value": 5} (its number for `as int`, `==`, `match` and `switch`); the engine's rules: 5
    b["__enum"] = [](std::vector<V>& a) -> V {
        if (a.size() < 3) return V{};
        if constexpr (HasInt<V>::value) {
            if (TypedNumbersOn()) {
                V m = V::MakeMap();
                auto& mp = *m.AsMap();
                mp["__enum"] = a[0];
                mp["name"] = a[1];
                mp["value"] = V::Int((std::int64_t)SafeInt64(a[2].AsNumber()), IntKind::I32);
                return m;
            }
        }
        return V{a[2].AsFloat()};
    };
    // a +% b, a -% b, a *% b (design note 142): the typed model wraps at the type's width; the engine's rules add
    auto wrapping = [](Tok op) {
        return [op](std::vector<V>& a) -> V {
            if (a.size() < 2) return V{};
            if constexpr (HasInt<V>::value) {
                V out;
                if (TypedNumbersOn() && TypedWrapping(op, a[0], a[1], out)) return out;
            }
            const float x = a[0].AsFloat(), y = a[1].AsFloat();
            return V{op == Tok::Plus ? x + y : op == Tok::Minus ? x - y : x * y};
        };
    };
    b["__wrap_add"] = wrapping(Tok::Plus);
    b["__wrap_sub"] = wrapping(Tok::Minus);
    b["__wrap_mul"] = wrapping(Tok::Star);
    // `panic("message")` (design note 143, as natively): stops the program with exit code 70 and the message; a
    // script's `try` does not catch it
    b["panic"] = [](std::vector<V>& a) -> V { throw PanicError(a.empty() ? std::string() : a[0].AsString(), 0); };
    b["__ref_mark"] = [](std::vector<V>& a) {   // `ref x` at a call (design note 139)
        V m = V::MakeMap();
        (*m.AsMap())["__ref"] = a.empty() ? V{} : a[0];
        return m;
    };
    // (earlier index, this index) of two `ref` arguments that are items of one List variable (design note 146): the
    // same item twice is the native panic; else this index
    b["__ref_index_check"] = [](std::vector<V>& a) -> V {
        if (a.size() < 2) return V{};
        if (a[0].AsNumber() == a[1].AsNumber())
            throw PanicError("the same List item is given twice to one call that changes it with `ref`", 0);
        return a[1];
    };
    b["__ref_out"] = [](std::vector<V>& a) -> V {   // (result, argument, function): that `ref` argument's last value
        auto m = a.size() >= 3 ? a[0].AsMap() : decltype(a[0].AsMap()){};
        if (!m || !m->count("__out"))
            throw RuntimeError("error OS2048: this parameter of `" + (a.size() >= 3 ? a[2].AsString() : std::string()) +
                                   "` is not `ref`: leave `ref` out", 0);
        auto list = m->at("__out").AsArray();
        const std::size_t i = (std::size_t)SafeInt(a[1].AsFloat());
        return list && i < list->size() ? (*list)[i] : V{};
    };
    b["__ref_result"] = [](std::vector<V>& a) -> V {
        if (a.empty()) return V{};
        auto m = a[0].AsMap();
        if (!m) return a[0];
        auto r = m->find("__refcall");
        return r == m->end() ? a[0] : r->second;
    };
}
} // namespace detail

} // namespace okayscript
