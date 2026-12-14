#pragma once
// Small helpers of the OkayScript core, for any value type V with the script-value interface (okayscript::Value, or
// the engine's vs::VsValue): safe number casts, null, equality, typed-variable conversion. The rules are the engine
// OkayScriptVM's (written for this project).
#include "okayscript/Environment.hpp"
#include "okayscript/Error.hpp"
#include "okayscript/detail/TypedNumbers.hpp"   // the typed number model (standalone value only)
#include "okayscript/Dynamic.hpp"   // `dynamic` (design note 236)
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
/// The number in v as a double: the VM value's AsNumber() (whole numbers too); the engine's value keeps a float.
template <class V, class = void> struct HasAsNumber : std::false_type {};
template <class V> struct HasAsNumber<V, std::void_t<decltype(std::declval<const V&>().AsNumber())>> : std::true_type {};
template <class V> inline double NumOf(const V& v) {
    if constexpr (HasAsNumber<V>::value) return (double)v.AsNumber();
    else return v.IsNumber() ? (double)v.AsFloat() : 0.0;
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
/// okay.collections' sort (List.Sort, SortBy, PartialSort of everything; design note 226), the same steps as the
/// native code so items equal by the order end in the same places on both sides: introsort with the median of three
/// moved to the front, Hoare's split, insertion sort for runs of 16 or fewer, heapsort past 2 * log2(n) levels.
/// Our own code, from collections.okay's SortItems (a textbook algorithm).
template <class T, class Before> void SiftDownRange(std::vector<T>& a, std::size_t first, std::size_t at, std::size_t n,
                                                    const Before& before) {
    std::size_t root = at;
    while (root * 2 + 1 < n) {
        std::size_t child = root * 2 + 1;
        if (child + 1 < n && before(a[first + child], a[first + child + 1])) ++child;
        if (!before(a[first + root], a[first + child])) return;
        std::swap(a[first + root], a[first + child]);
        root = child;
    }
}
template <class T, class Before> void SortRange(std::vector<T>& a, std::size_t first, std::size_t n, std::size_t depth,
                                                const Before& before) {
    while (n > 16) {
        if (depth == 0) {   // heapsort
            for (std::size_t start = n / 2; start > 0;) SiftDownRange(a, first, --start, n, before);
            for (std::size_t end = n; end > 1;) { --end; std::swap(a[first], a[first + end]); SiftDownRange(a, first, 0, end, before); }
            return;
        }
        --depth;
        const std::size_t mid = first + n / 2, last = first + n - 1;
        if (before(a[mid], a[first])) std::swap(a[mid], a[first]);
        if (before(a[last], a[first])) std::swap(a[last], a[first]);
        if (before(a[last], a[mid])) std::swap(a[last], a[mid]);
        std::swap(a[first], a[mid]);
        std::size_t i = first, j = first + n;
        while (true) {
            ++i;
            while (before(a[i], a[first])) ++i;
            --j;
            while (before(a[first], a[j])) --j;
            if (i >= j) break;
            std::swap(a[i], a[j]);
        }
        std::swap(a[first], a[j]);
        const std::size_t left = j - first, right = n - left - 1;
        if (left < right) { SortRange(a, first, left, depth, before); first = j + 1; n = right; }
        else { SortRange(a, j + 1, right, depth, before); n = left; }
    }
    for (std::size_t k = first + 1; k < first + n; ++k)   // insertion sort, stable
        for (std::size_t m = k; m > first && before(a[m], a[m - 1]); --m) std::swap(a[m], a[m - 1]);
}
template <class T, class Before> void IntroSort(std::vector<T>& a, const Before& before) {
    std::size_t depth = 0;
    for (std::size_t n = a.size(); n > 1; n /= 2) depth += 2;
    SortRange(a, 0, a.size(), depth, before);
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
    if (a.IsMap() && b.IsMap()) {   // two enum cases (design note 154): the same enum and case, and equal values
        auto ma = a.AsMap(), mb = b.AsMap();
        auto ea = ma->find("__enum"), eb = mb->find("__enum");
        if (ea != ma->end() && eb != mb->end()) {
            if (ea->second.AsString() != eb->second.AsString()) return false;
            auto ia = ma->find("items"), ib = mb->find("items");
            if (ia == ma->end() && ib == mb->end()) return ma->at("value").AsFloat() == mb->at("value").AsFloat();
            if (ia == ma->end() || ib == mb->end() || ma->at("name").AsString() != mb->at("name").AsString()) return false;
            auto xa = ia->second.AsArray(), xb = ib->second.AsArray();
            if (!xa || !xb || xa->size() != xb->size()) return false;
            for (std::size_t i = 0; i < xa->size(); ++i)
                if (!ValuesEqual((*xa)[i], (*xb)[i])) return false;
            return true;
        }
    }
    if constexpr (detail::HasInt<V>::value) {   // two tuples (T-26, design note 217): item by item
        auto ta = a.AsArray(), tb = b.AsArray();
        if (ta && tb && (ta->tuple || tb->tuple)) {
            if (ta->size() != tb->size()) return false;
            for (std::size_t i = 0; i < ta->size(); ++i)
                if (!ValuesEqual((*ta)[i], (*tb)[i])) return false;
            return true;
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
        if (kind == kDynamicItems && TypedNumbersOn()) return dyn::From(v);   // `List<dynamic>` (design note 241)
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
        if (items == kDynamicValue) return dyn::From(v);   // `dynamic d = 5` (design note 236)
        const bool dynamicItems = (items & 0xD0) == kDynamicItems;   // `List<dynamic>`, `Map<K, dynamic>` (note 241)
        if ((items & kOptionalItems) && !dynamicItems) return OptionalValue(std::move(v), (unsigned char)(items & 0x0F));   // design note 138
        // a list's or map's items of a `T?` (design note 192) are kept as kOptionalItems with T's kind
        const unsigned char k = dynamicItems ? kDynamicItems
                              : (items & kOptionalListItems) ? (unsigned char)(kOptionalItems | (items & 0x0F))
                                                             : (unsigned char)(items & 0x0F);
        const bool isMap = (items & 0x20) != 0;
        auto word = [](unsigned char kind) {
            if (kind == kDynamicItems) return std::string("dynamic");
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

// ---- Queries (L-60, design note 231; detail/Query.ipp has the steps) ----
/// A view: {"__query": [[step, argument], ..], "__src": the source}.
template <class V> bool IsQueryView(const V& v) {
    auto m = v.IsMap() ? v.AsMap() : nullptr;
    return m && m->count("__query");
}
/// A Map of the program (not a library object, an optional, an enum case, a function value or a view: those are
/// maps with a "__" key).
template <class V> bool IsPlainMap(const V& v) {
    auto m = v.IsMap() ? v.AsMap() : nullptr;
    if (!m || IsClassInstance(v)) return false;
    for (auto& kv : *m)
        if (kv.first.compare(0, 2, "__") == 0) return false;
    return true;
}
template <class V> V QueryView(const V& src) {
    V view = V::MakeMap();
    (*view.AsMap())["__query"] = V::MakeArray();
    (*view.AsMap())["__src"] = src;
    return view;
}
/// One query's items as one value: the item, or a tuple of an index or a key and the item (natively QValue).
template <class V> V QueryItemValue(const std::vector<V>& item) {
    if (item.size() == 1) return item[0];
    V t = V::MakeArray();
    *t.AsArray() = item;
    if constexpr (HasInt<V>::value) t.AsArray()->tuple = true;
    return t;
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
// ---- generics (design note 153; LANGUAGE_COMPLETENESS T-17, T-30, T-47): the VM keeps one body of a generic function
// or struct; a call works out the type each type parameter stands for (its name as text, held in the hidden parameter
// "__tp_<name>") and checks and converts the arguments as the native compiler's copy for those types would. All of it
// is the typed number model's (`okayscript script`); the engine's rules leave generics erased, as they were.
/// The type a value has as a type argument names it ("int", "long", "double", "char", "bool", "string_view", a
/// struct's, class's or enum's name), and whether it is a bare literal (`3`, `2.5`: it takes the type its place
/// wants). "" when the VM cannot name it (a list, a map, a function value, a `T?`).
template <class V> std::string GenericTypeOf(const V& v, bool& literal) {
    literal = false;
    if constexpr (HasInt<V>::value) {
        if (const auto* x = v.IntValuePtr()) {
            literal = x->kind == IntKind::Lit;
            return literal ? "int" : InfoOf(x->kind).name;
        }
        if (const auto* r = v.RealPtr()) {
            literal = r->kind == RealKind::Lit;
            return r->kind == RealKind::F32 ? "float" : "double";
        }
    }
    if (v.IsBool()) return "bool";
    if (v.IsString()) return "string_view";
    if (auto m = v.AsMap()) {
        if (auto c = m->find("__class"); c != m->end() && c->second.IsString()) return c->second.AsString();
        if (auto e = m->find("__enum"); e != m->end() && e->second.IsString()) return e->second.AsString();
    }
    return "";
}
/// A type argument as values are compared with it: `string` and `string_view` are the VM's one text type, and a
/// generic type's arguments are left out (`Box<long>` is a Box).
inline std::string GenericBase(std::string t) {
    if (t == "string") return "string_view";
    const std::size_t lt = t.find('<');
    if (lt != std::string::npos) t.resize(lt);
    return t;
}
/// v given where the type `want` stands (a parameter or field written as a type parameter, `T x = v`, a `-> T`
/// result): accepted as natively (the same type; a bare literal that fits it; a whole number widened to a larger one
/// of the same signedness) and converted to it; anything else is OS2002, as natively.
template <class V> V GenericArg(const std::string& wantIn, const V& v) {
    if constexpr (HasInt<V>::value) {
        if (!TypedNumbersOn()) return v;
        const std::string want = GenericBase(wantIn);
        bool lit = false;
        const std::string have = GenericTypeOf(v, lit);
        if (want.empty() || have.empty()) return v;
        const unsigned char wk = (unsigned char)(TypeKind(want) & 0x0F), hk = (unsigned char)(TypeKind(have) & 0x0F);
        bool ok = have == want;
        if (!ok && lit && IsExactNumberKind(wk) && wk != KChar) ok = have == "int" || wk == KF32 || wk == KF64;
        if (!ok && wk >= KI8 && wk <= KU64 && hk >= KI8 && hk <= KU64 && (wk <= KI64) == (hk <= KI64) && wk > hk) ok = true;
        if (!ok) throw RuntimeError("error OS2002: expected " + want + ", found " + have, 0);
        V out;
        if (IsExactNumberKind(wk) && TypedCoerce(wk, v, out)) return out;
    }
    return v;
}
/// What a type meets of a type parameter's constraint (natively Check.cpp, BuiltinMeets): Ordered (numbers, char and
/// text, and structs with Compare), math.Number (the integer types, float and double), math.Integer, math.Floating.
/// `hasMethod(type, name)` says whether a struct or class has a method; `implements(type, iface)` whether it
/// implements an interface. A function type is checked where the argument is called.
template <class HasMethod, class Implements>
void CheckGenericConstraint(const std::string& tname, const std::string& constraint, int line, int column,
                            const std::string& type, const std::string& fname, HasMethod hasMethod, Implements implements) {
    if (constraint.empty() || type.empty() || constraint[0] == '(') return;
    if (const std::size_t plus = constraint.find('+'); plus != std::string::npos) {   // `T: Shape + Named` (note 156)
        CheckGenericConstraint(tname, constraint.substr(0, plus), line, column, type, fname, hasMethod, implements);
        CheckGenericConstraint(tname, constraint.substr(plus + 1), line, column, type, fname, hasMethod, implements);
        return;
    }
    const std::string t = GenericBase(type);
    const unsigned char k = (unsigned char)(TypeKind(t) & 0x0F);
    const bool isInt = k >= KI8 && k <= KU64, isFloat = k == KF32 || k == KF64;
    bool ok = false;
    const char* which = "";
    if (constraint == "Ordered") {
        ok = isInt || isFloat || k == KChar || k == KString || (k == KAny && hasMethod(t, "Compare"));
        which = " (numbers, char and text, and structs with Compare)";
    } else if (constraint == "math.Number") {
        ok = isInt || isFloat;
        which = " (the integer types, float and double)";
    } else if (constraint == "math.Integer") {
        ok = isInt;
        which = " (signed char ... unsigned long)";
    } else if (constraint == "math.Floating") {
        ok = isFloat;
        which = " (float and double)";
    } else {
        ok = implements(t, constraint);
    }
    if (!ok)
        throw RuntimeError("error OS2062: " + t + " does not implement " + constraint + which + ", which " + fname +
                           " needs of `" + tname + "`", line, column);
}
/// The items' type of a list given for `T[] xs` or `List<T> xs`: its first item's ("" for an empty list or another value).
template <class V> std::string GenericItemsOf(const V& v) {
    auto a = v.AsArray();
    if (!a || a->empty()) return "";
    bool lit = false;
    return GenericTypeOf((*a)[0], lit);
}
/// A call of a generic function: `slot` and `present` hold its arguments by parameter (the hidden "__tp_" ones
/// last). Each type parameter's type is the one written (`Max<long>(..)`) or, as natively, the type of the first
/// argument of it that is not a bare literal, else of the first literal (`Max(3, 7)`: int); a type parameter no
/// argument shows is OS2053. Its constraint is checked; each argument written as it is converted (GenericArg). More
/// arguments than parameters is OS2005. Returns the type `-> T` stands for ("" for none).
template <class V, class Fn, class HasMethod, class Implements>
std::string BindTypeParams(const Fn& fn, std::vector<V>& slot, std::vector<char>& present, std::size_t argc,
                           HasMethod hasMethod, Implements implements) {
    const std::size_t nt = fn.typeParams.size(), np = fn.params.size() - nt;
    const std::string fname = fn.name.substr(fn.name.rfind('.') + 1);
    std::string list;
    for (std::size_t t = 0; t < nt; ++t) list += (t ? ", " : "") + fn.typeParams[t].name;
    for (std::size_t t = 0; t < nt; ++t)
        if (present[np + t] && !slot[np + t].IsString())
            throw RuntimeError("error OS2005: `" + fname + "` takes " + std::to_string(np) +
                               (np == 1 ? " argument" : " arguments") + ", got " + std::to_string(argc), 0);
    if constexpr (HasInt<V>::value) {
        if (!TypedNumbersOn()) return "";
        for (std::size_t t = 0; t < nt; ++t) {
            std::string type, literal;
            bool shown = false;
            if (present[np + t]) {
                type = slot[np + t].AsString();
                shown = true;
            } else {
                for (std::size_t i = 0; i < np && i < fn.paramTypeParam.size(); ++i) {
                    const signed char tp = fn.paramTypeParam[i];
                    if (tp < 0 || (std::size_t)(tp & 0x3F) != t || !present[i]) continue;
                    shown = true;
                    bool lit = false;
                    const std::string have = (tp & 0x40) ? GenericItemsOf(slot[i]) : GenericTypeOf(slot[i], lit);
                    if (have.empty()) continue;
                    if (!lit) { type = have; break; }
                    if (literal.empty()) literal = have;
                }
                if (type.empty()) type = literal;
            }
            if (!shown)
                throw RuntimeError("error OS2053: cannot tell what `" + fn.typeParams[t].name + "` is for `" + fname +
                                   "`: write " + fname + "<" + list + ">(..)", 0);
            slot[np + t] = V{type};
            present[np + t] = 1;
            const auto& tp = fn.typeParams[t];
            CheckGenericConstraint(tp.name, tp.constraint, tp.line, tp.column, type, fname, hasMethod, implements);
        }
        for (std::size_t i = 0; i < np && i < fn.paramTypeParam.size(); ++i) {
            const signed char tp = fn.paramTypeParam[i];
            if (tp < 0 || !present[i]) continue;
            const std::string type = slot[np + (std::size_t)(tp & 0x3F)].AsString();
            if (!(tp & 0x40)) { slot[i] = GenericArg(type, slot[i]); continue; }
            if (auto a = slot[i].AsArray())   // `T[] xs`: every item has T's type
                for (const V& item : *a) (void)GenericArg(type, item);
        }
        return fn.resultTypeParam >= 0 ? slot[np + (std::size_t)fn.resultTypeParam].AsString() : std::string();
    }
    return "";
}
/// `T()` / `T x` (the zero of the type T stands for) and `v as T` in a generic function's body.
template <class V> V GenericZero(const std::string& type) {
    const std::string t = GenericBase(type);
    const unsigned char k = (unsigned char)(TypeKind(t) & 0x0F);
    if (IsExactNumberKind(k)) return DefaultForKind<V>(k);
    if (k == KBool) return V{false};
    if (k == KString) return V{std::string()};
    return V{};
}
template <class V> V GenericCast(const V& v, const std::string& type) {
    if constexpr (HasInt<V>::value) {
        V out;
        if (TypedNumbersOn() && TypedCast(GenericBase(type), v, out)) return out;
    }
    (void)type;
    return v;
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
    // `T x = v`, `T()`, `v as T` in a generic function (design note 153); the type is "" when it is not known
    auto typeArg = [](const V& t) { return t.IsString() ? t.AsString() : std::string(); };
    b["__tp_as"] = [typeArg](std::vector<V>& a) { return a.size() < 2 ? V{} : GenericArg<V>(typeArg(a[1]), a[0]); };
    b["__tp_zero"] = [typeArg](std::vector<V>& a) { return a.empty() ? V{} : GenericZero<V>(typeArg(a[0])); };
    b["__tp_cast"] = [typeArg](std::vector<V>& a) { return a.size() < 2 ? V{} : GenericCast<V>(a[0], typeArg(a[1])); };
    b["__item"] = [](std::vector<V>& a) { return a.empty() ? V{} : OptionalState(a[0]) == 2 ? OptionalItem(a[0]) : a[0]; };
    b["__bound"] = [](std::vector<V>&) { return V{true}; };
    b["__no_arm"] = [](std::vector<V>&) -> V { throw RuntimeError("no arm of this `match` takes the value", 0); };
    // __tuple(a, b, ..): a tuple (T-26, design note 217): a list marked so, printed `(a, b)`, compared item by item
    b["__tuple"] = [](std::vector<V>& a) -> V {
        V t = V::MakeArray();
        *t.AsArray() = a;
        if constexpr (HasInt<V>::value) t.AsArray()->tuple = true;
        return t;
    };
    // __tuple_as(t, "long", "double"): the tuple with each item converted to the type written (checked: OS2002), as
    // natively a `(long, double)` holds those (design note 218)
    b["__tuple_as"] = [](std::vector<V>& a) -> V {
        if (a.empty()) return V{};
        auto items = a[0].AsArray();
        if (!items) return a[0];
        if (items->size() != a.size() - 1)
            throw RuntimeError("error OS2002: expected a tuple of " + std::to_string(a.size() - 1) + " items, found " +
                               std::to_string(items->size()), 0);
        V t = V::MakeArray();
        for (std::size_t k = 0; k < items->size(); ++k)
            t.AsArray()->push_back(GenericArg<V>(a[k + 1].AsString(), (*items)[k]));
        if constexpr (HasInt<V>::value) t.AsArray()->tuple = true;
        return t;
    };
    // __unpack_tuple(t, n): t, when it is a tuple of n items (OS2162 as natively; design note 218)
    b["__unpack_tuple"] = [](std::vector<V>& a) -> V {
        if (a.size() < 2) return a.empty() ? V{} : a[0];
        if constexpr (HasInt<V>::value) {
            auto items = a[0].AsArray();
            const std::size_t n = (std::size_t)NumOf(a[1]);
            if (items && items->tuple && items->size() != n)
                throw RuntimeError("error OS2162: this tuple has " + std::to_string(items->size()) + " items, and " +
                                   std::to_string(n) + " names are given", 0);
        }
        return a[0];
    };
    // Queries (design note 231): `(a..b).Convert(..)` is __query_range(a, b), `Iterate(start, step)` is
    // __query_iterate(start, step): views with no steps yet. `foreach (a, b in x)` walks __foreach_pairs(x, 2) (a
    // Map's keys and values, or a view) and unpacks each item with __foreach_item(item, 2).
    b["__query_range"] = [](std::vector<V>& a) -> V {
        if (a.size() != 2) throw RuntimeError("a range is `a..b`", 0);
        V lo = a[0], hi = a[1];
        RangeEnds<V>(lo, hi, false);
        V r = V::MakeMap();
        (*r.AsMap())["__range"] = V{true};
        (*r.AsMap())["lo"] = lo;
        (*r.AsMap())["hi"] = hi;
        return QueryView<V>(r);
    };
    b["__query_iterate"] = [](std::vector<V>& a) -> V {
        if (a.size() != 2)
            throw RuntimeError("error OS2005: `Iterate(start, step)` takes 2 arguments, got " + std::to_string(a.size()), 0);
        V r = V::MakeMap();
        (*r.AsMap())["__iterate"] = V{true};
        (*r.AsMap())["start"] = a[0];
        (*r.AsMap())["step"] = a[1];
        return QueryView<V>(r);
    };
    b["__foreach_pairs"] = [](std::vector<V>& a) -> V {
        if (a.empty()) return V{};
        if (IsQueryView(a[0])) return a[0];
        if (IsPlainMap(a[0])) return QueryView<V>(a[0]);
        const std::size_t n = a.size() > 1 ? (std::size_t)NumOf(a[1]) : 2;
        if constexpr (HasInt<V>::value) {   // `foreach (i, v in d)` of a dynamic: each item's position and the item (note 236)
            if (n == 2 && dyn::IsDynamic(a[0]) && TypedNumbersOn()) {
                const V items = dyn::LoopItems(a[0]);
                V out = V::MakeArray();
                for (std::size_t i = 0; i < items.AsArray()->size(); ++i) {
                    V pair = V::List({V::Int((std::int64_t)i, IntKind::U64), (*items.AsArray())[i]});
                    pair.AsArray()->tuple = true;
                    out.AsArray()->push_back(std::move(pair));
                }
                return out;
            }
        }
        throw RuntimeError("error OS2163: this value gives 1 value per turn, and the foreach names " + std::to_string(n) +
                           " (an index comes from `.Indexed()`)", 0);
    };
    b["__foreach_item"] = [](std::vector<V>& a) -> V {
        if (a.size() < 2) return a.empty() ? V{} : a[0];
        const std::size_t n = (std::size_t)NumOf(a[1]);
        auto items = a[0].AsArray();
        std::size_t has = 1;
        if constexpr (HasInt<V>::value) if (items && items->tuple) has = items->size();
        if (has != n)
            throw RuntimeError("error OS2163: this query gives " + std::to_string(has) + (has == 1 ? " value" : " values") +
                               " per turn, and the foreach names " + std::to_string(n), 0);
        return a[0];
    };
    // __lend(x): x itself, not copied where it is kept: an array lent to a slice parameter (design note 212)
    b["__lend"] = [](std::vector<V>& a) -> V { return a.empty() ? V{} : a[0]; };
    // __error_of(e, "E"): whether a caught error is a case of the enum E ("" matches any): which `catch (E e)` clause of
    // several takes it (design note 211)
    // __error_from(e, "E", "W", "Case", n): the error e of a `try` call made W's case `Case(from E e)` (number n), which
    // the code then throws (design note 234); an error of another type is given back as it was (and thrown again), and
    // an error of the VM itself goes on as it was
    b["__error_from"] = [](std::vector<V>& a) -> V {
        if (a.size() < 5) return a.empty() ? V{} : a[0];
        auto m = a[0].AsMap();
        auto en = m ? m->find("__enum") : decltype(m->end()){};
        if (!m || en == m->end() || en->second.AsString() != a[1].AsString()) {
            if (m && !m->count("__enum") && m->count("message") && m->count("line"))
                throw RuntimeError((*m)["message"].AsString(), (int)NumOf((*m)["line"]));
            return a[0];
        }
        V c = V::MakeMap();
        auto& cm = *c.AsMap();
        cm["__enum"] = a[2];
        cm["name"] = a[3];
        cm["value"] = MakeInt<V>((std::int64_t)SafeInt64(NumOf(a[4])));
        cm["items"] = ListOf<V>({a[0]});
        return c;
    };
    // __rethrow_error(e): a caught error of the VM itself (the record {line, message, value} a `catch` gets for it, not
    // a thrown value) raised again as it was, when no typed clause took it (design note 234)
    b["__rethrow_error"] = [](std::vector<V>& a) -> V {
        auto m = a.empty() ? nullptr : a[0].AsMap();
        if (!m || m->count("__enum") || !m->count("message") || !m->count("line")) return V{};
        const auto value = m->find("value");
        if (value != m->end() && !(value->second.IsString() && value->second.AsString() == (*m)["message"].AsString())) return V{};
        throw RuntimeError((*m)["message"].AsString(), (int)NumOf((*m)["line"]));
    };
    b["__error_of"] = [](std::vector<V>& a) -> V {
        if (a.size() < 2) return V{false};
        const std::string want = a[1].AsString();
        if (want.empty()) return V{true};
        auto m = a[0].AsMap();
        if (!m) return V{false};
        auto e = m->find("__enum");
        return V{e != m->end() && e->second.IsString() && e->second.AsString() == want};
    };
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
                mp["value"] = V::Int((std::int64_t)SafeInt64(NumOf(a[2])), IntKind::I32);
                return m;
            }
        }
        return V{a[2].AsFloat()};
    };
    // `Shape.Rect(2, 3)` (design note 154): a case with values, {"__enum": "Shape", "name": "Rect", "value": 1,
    // "items": [2, 3]}: each value converted to the type the case declares (types joined by \x1f; "" unchecked).
    // __enum_is(x, "Shape", "Rect") tests the case, __enum_item(x, i) takes value i out (a pattern `Rect(w, h)`).
    b["__enum_case"] = [](std::vector<V>& a) -> V {
        if (a.size() < 4) return V{};
        V m = V::MakeMap();
        auto& mp = *m.AsMap();
        mp["__enum"] = a[0];
        mp["name"] = a[1];
        mp["value"] = MakeInt<V>((std::int64_t)SafeInt64(NumOf(a[2])));
        V items = V::MakeArray();
        const std::string types = a[3].AsString();
        std::size_t from = 0;
        for (std::size_t i = 4; i < a.size(); ++i) {
            std::size_t to = types.find('\x1f', from);
            if (to == std::string::npos) to = types.size();
            const std::string t = from <= types.size() ? types.substr(from, to - from) : std::string();
            from = to + 1;
            items.AsArray()->push_back(t.empty() ? a[i] : GenericArg<V>(t, a[i]));
        }
        mp["items"] = std::move(items);
        return m;
    };
    b["__enum_is"] = [](std::vector<V>& a) -> V {
        if (a.size() < 3) return V{false};
        auto m = a[0].AsMap();
        if (!m) return V{false};
        auto e = m->find("__enum"), n = m->find("name");
        return V{e != m->end() && n != m->end() && e->second.AsString() == a[1].AsString() && n->second.AsString() == a[2].AsString()};
    };
    b["__enum_item"] = [](std::vector<V>& a) -> V {
        if (a.size() < 2) return V{};
        auto m = a[0].AsMap();
        if (!m) return V{};
        auto it = m->find("items");
        if (it == m->end() || !it->second.AsArray()) return V{};
        const std::size_t i = (std::size_t)SafeInt(a[1].AsFloat());
        auto& items = *it->second.AsArray();
        return i < items.size() ? items[i] : V{};
    };
    // `long[3] cells`, `double[Stat] stats` (design note 154; T-29): __fixed_array(n, kind, "long[3]"[, value]): n zeros
    // of the item type, or the value given, which must have n items (natively OS2002); its items keep the type.
    b["__fixed_array"] = [](std::vector<V>& a) -> V {
        if (a.size() < 3) return V{};
        const std::size_t n = (std::size_t)SafeInt(a[0].AsFloat());
        const unsigned char kind = (unsigned char)(SafeInt(a[1].AsFloat()) & 0x0F);
        // a fixed array is a value: marked so that it is copied where it is kept (T-29, design note 212)
        auto fixedOf = [](V v) {
            if constexpr (HasInt<V>::value)
                if (auto arr = v.AsArray()) arr->fixed = true;
            return v;
        };
        if (a.size() > 3) {
            if (auto arr = a[3].AsArray(); arr && arr->size() != n)
                throw RuntimeError("error OS2002: expected " + a[2].AsString() + " (" + std::to_string(n) + " values), found " +
                                   std::to_string(arr->size()) + (arr->size() == 1 ? " value" : " values"), 0);
            return fixedOf(kind ? TypedCollection<V>(a[3], CollectionItems(kind, false)) : a[3]);
        }
        V v = V::MakeArray();
        v.AsArray()->assign(n < (1u << 20) ? n : (1u << 20), kind ? DefaultForKind<V>(kind) : V{});
        return fixedOf(kind ? TypedCollection<V>(std::move(v), CollectionItems(kind, false)) : v);
    };
    // `const assert(condition, "message")` (design note 155, as natively): a condition that is not a bool is OS2012, a
    // false one OS2262 with the message
    b["__const_assert"] = [](std::vector<V>& a) -> V {
        if (a.empty()) return V{};
        if (!a[0].IsBool()) {
            bool lit = false;
            const std::string t = GenericTypeOf(a[0], lit);
            throw RuntimeError("error OS2012: `const assert` needs a bool condition, found " +
                               (t.empty() ? std::string(ValueKindName(a[0])) : t), 0);
        }
        if (!a[0].AsBool())
            throw RuntimeError("error OS2262: const assert failed" + (a.size() > 1 ? ": " + a[1].AsString() : std::string()), 0);
        return V{};
    };
    // `Color.FromValue(n)` (design note 154): __enum_from(n, "Color", "Red", 0, "Green", 1, ..): the case whose number
    // is n as a `Color?` (None when none is); the engine's rules: n itself, or null
    b["__enum_from"] = [](std::vector<V>& a) -> V {
        if (a.size() < 2) return V{};
        for (std::size_t i = 2; i + 1 < a.size(); i += 2)
            if (ValuesEqual(a[0], a[i + 1])) {
                if constexpr (HasInt<V>::value) {
                    if (TypedNumbersOn()) {
                        V c = V::MakeMap();
                        auto& mp = *c.AsMap();
                        mp["__enum"] = a[1];
                        mp["name"] = a[i];
                        mp["value"] = V::Int((std::int64_t)SafeInt64(a[i + 1].AsNumber()), IntKind::I32);
                        return MakeOptional(&c);
                    }
                }
                return a[i + 1];
            }
        if constexpr (HasInt<V>::value) { if (TypedNumbersOn()) return MakeOptional<V>(nullptr); }
        return V{};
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
        if (NumOf(a[0]) == NumOf(a[1]))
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
