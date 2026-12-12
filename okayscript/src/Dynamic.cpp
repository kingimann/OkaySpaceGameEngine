// `dynamic` in the script VM (LANGUAGE_COMPLETENESS L-88, design note 236): okayscript/include/okayscript/Dynamic.hpp
// says what it is. Every rule and message here is the native okay.dynamic's (okayscript/okay/dynamic.okay) or its JSON
// reader's (okayscript/okay/json.okay Reader), so a script and a program agree; both/agree/dynamic_* and
// both/panic/dynamic_* run the two side by side. Written for this project from our own library and RFC 8259; no code of
// another project.
#include "okayscript/Dynamic.hpp"
#include "okayscript/CoreBuiltins.hpp"
#include "okayscript/Error.hpp"
#include "okayscript/Interpreter.hpp"
#include "okayscript/Runtime.hpp"
#include "okayscript/detail/Support.hpp"
#include "okayscript/detail/Text.hpp"
#include "okayscript/detail/TypedNumbers.hpp"
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace okayscript {
namespace dyn {

bool HoldsDynamic(const Value& v) { return IsDynamic(v); }
namespace {

using V = Value;
enum Kind : std::int64_t { kNull = 0, kBool = 1, kLong = 2, kDouble = 3, kString = 4, kList = 5, kMap = 6 };
const char* const kKindWords[] = {"null", "bool", "long", "double", "string", "list", "map"};
const char* const kKindCases[] = {"Null", "Bool", "Long", "Double", "Text", "List", "Map"};   // okay.dynamic's DynamicKind

V Box(std::int64_t kind, V payload = V{}) {
    V m = V::MakeMap();
    auto& mp = *m.AsMap();
    mp["__dynamic"] = V::Int(kind, IntKind::I64);
    if (kind != kNull) mp["v"] = std::move(payload);
    return m;
}
std::int64_t KindOf(const V& d) {
    auto m = d.AsMap();
    auto it = m->find("__dynamic");
    const std::int64_t* k = it->second.IntPtr();
    return k ? *k : kNull;
}
const V& Payload(const V& d) {
    static const V none;
    auto m = d.AsMap();
    auto it = m->find("v");
    return it == m->end() ? none : it->second;
}
V FromLong(std::int64_t v) { return Box(kLong, V::Int(v, IntKind::I64)); }
V FromDouble(double v) { return Box(kDouble, V::MakeReal(v, RealKind::F64)); }
V FromText(std::string s) { return Box(kString, V{std::move(s)}); }
std::int64_t Whole(const V& d) { return *Payload(d).IntPtr(); }
double Real(const V& d) { return Payload(d).RealPtr()->v; }
bool IsNumber(const V& d) { const std::int64_t k = KindOf(d); return k == kLong || k == kDouble; }
bool IsNan(const V& d) { return KindOf(d) == kDouble && std::isnan(Real(d)); }

[[noreturn]] void Panic(const std::string& m) { throw PanicError(m, 0); }
// The panic for a value of the wrong kind (okay.dynamic's NotKind).
[[noreturn]] void NotKind(std::int64_t kind) {
    static const char* const article[] = {"null", "a bool", "a long", "a double", "a string", "a list", "a map"};
    Panic(std::string("the dynamic value is ") + article[kind >= 0 && kind <= 6 ? kind : 0] + ", not the kind this needs");
}
// okay.core's CheckIndex: i read as an unsigned long.
void CheckIndex(std::int64_t i, std::size_t n) {
    if ((std::uint64_t)i >= (std::uint64_t)n)
        throw PanicError("index out of bounds (index " + std::to_string((std::uint64_t)i) + ", length " + std::to_string(n) + ")", 0);
}

Value::ArrayRef ListPart(const V& d) {
    if (KindOf(d) != kList) NotKind(KindOf(d));
    return Payload(d).AsArray();
}
struct MapParts { Value::MapRef values; Value::ArrayRef keys; };
MapParts MapPart(const V& d) {
    if (KindOf(d) != kMap) NotKind(KindOf(d));
    auto m = d.AsMap();
    return {(*m)["v"].AsMap(), (*m)["keys"].AsArray()};
}

std::int64_t AsLong(const V& d) {
    const std::int64_t k = KindOf(d);
    if (k == kLong) return Whole(d);
    if (k == kDouble) {
        const double r = Real(d);
        // -2^63 <= r < 2^63 and no fraction: exactly a long
        if (r >= -9223372036854775808.0 && r < 9223372036854775808.0 && std::trunc(r) == r) return (std::int64_t)r;
        Panic("the dynamic value is a double that is not a whole number a long can hold");
    }
    NotKind(k);
}
double AsDouble(const V& d) {
    const std::int64_t k = KindOf(d);
    if (k == kDouble) return Real(d);
    if (k == kLong) return (double)Whole(d);
    NotKind(k);
}
const std::string& AsText(const V& d) {
    if (KindOf(d) != kString) NotKind(KindOf(d));
    return *const_cast<V&>(Payload(d)).StringPtr();
}

int Sign3(bool less, bool more) { return less ? -1 : more ? 1 : 0; }
// A long and a double compared exactly (okay.dynamic's CompareLongDouble).
int CompareLongDouble(std::int64_t a, double b) {
    if (b >= 9223372036854775808.0) return -1;
    if (b < -9223372036854775808.0) return 1;
    const double t = std::trunc(b);
    const std::int64_t w = (std::int64_t)t;
    if (a < w) return -1;
    if (a > w) return 1;
    const double frac = b - t;
    return Sign3(frac > 0.0, frac < 0.0);
}
int CompareNumbers(const V& a, const V& b) {
    const std::int64_t ka = KindOf(a), kb = KindOf(b);
    if (ka == kLong && kb == kLong) return Sign3(Whole(a) < Whole(b), Whole(a) > Whole(b));
    if (ka == kDouble && kb == kDouble) return Sign3(Real(a) < Real(b), Real(a) > Real(b));
    if (ka == kLong) return CompareLongDouble(Whole(a), Real(b));
    return -CompareLongDouble(Whole(b), Real(a));
}

bool Equals(const V& a, const V& b);
V GetKeyOf(const MapParts& m, const std::string& key) {
    auto it = m.values->find(key);
    if (it == m.values->end()) Panic("the dynamic map has no such key");
    return it->second;
}
bool Equals(const V& a, const V& b) {
    if (IsNumber(a) && IsNumber(b)) return CompareNumbers(a, b) == 0 && !IsNan(a) && !IsNan(b);
    const std::int64_t k = KindOf(a);
    if (k != KindOf(b)) return false;
    switch (k) {
        case kNull: return true;
        case kBool: return Payload(a).AsBool() == Payload(b).AsBool();
        case kString: return AsText(a) == AsText(b);
        case kList: {
            auto x = ListPart(a), y = ListPart(b);
            if (x->size() != y->size()) return false;
            for (std::size_t i = 0; i < x->size(); ++i)
                if (!Equals((*x)[i], (*y)[i])) return false;
            return true;
        }
        default: {   // two maps: the same keys with equal values, in any order
            const MapParts x = MapPart(a), y = MapPart(b);
            if (x.keys->size() != y.keys->size()) return false;
            for (const auto& kv : *x.values) {
                auto o = y.values->find(kv.first);
                if (o == y.values->end() || !Equals(kv.second, o->second)) return false;
            }
            return true;
        }
    }
}
int Compare(const V& a, const V& b) {
    if (IsNumber(a) && IsNumber(b)) {
        if (IsNan(a) || IsNan(b)) Panic("a dynamic NaN cannot be compared with `<`, `<=`, `>` or `>=`");
        return CompareNumbers(a, b);
    }
    if (KindOf(a) == kString && KindOf(b) == kString) {
        const int c = AsText(a).compare(AsText(b));   // byte by byte (std::string compares as unsigned char)
        return Sign3(c < 0, c > 0);
    }
    Panic("`<`, `<=`, `>` and `>=` on dynamic values need two numbers or two strings");
}

// Two longs give a long (the language's long arithmetic, its panics included); a double on either side gives a double.
V Arithmetic(Tok op, const V& a, const V& b, const char* need) {
    if (KindOf(a) == kLong && KindOf(b) == kLong) {
        V out;
        detail::TypedBinary(op, Payload(a), Payload(b), out);
        return FromLong(*out.IntPtr());
    }
    if (op != Tok::Percent && IsNumber(a) && IsNumber(b)) {
        const double x = AsDouble(a), y = AsDouble(b);
        return FromDouble(op == Tok::Plus ? x + y : op == Tok::Minus ? x - y : op == Tok::Star ? x * y : x / y);
    }
    if (op == Tok::Plus && KindOf(a) == kString && KindOf(b) == kString) return FromText(AsText(a) + AsText(b));
    Panic(need);
}

V Copy(const V& d) {
    switch (KindOf(d)) {
        case kList: {
            V out = EmptyList();
            auto to = Payload(out).AsArray();
            for (const V& x : *ListPart(d)) to->push_back(Copy(x));
            return out;
        }
        case kMap: {
            V out = EmptyMap();
            const MapParts from = MapPart(d), to = MapPart(out);
            for (const V& k : *from.keys) {
                to.keys->push_back(k);
                (*to.values)[k.AsString()] = Copy((*from.values)[k.AsString()]);
            }
            return out;
        }
        default: return Box(KindOf(d), Payload(d));
    }
}

// The value of a key of a map, to change: a key the map does not have is added (as null) first; a null value is made
// an empty map first (okay.dynamic's AtKey). Returns the key's box.
V& AtKey(const V& d, const std::string& key) {
    if (KindOf(d) == kNull) {   // the box itself becomes the map, as natively `this = DynamicMap()`
        auto m = d.AsMap();
        (*m)["__dynamic"] = V::Int(kMap, IntKind::I64);
        (*m)["v"] = V::MakeMap();
        (*m)["keys"] = V::MakeArray();
    }
    const MapParts m = MapPart(d);
    auto it = m.values->find(key);
    if (it != m.values->end()) return it->second;
    m.keys->push_back(V{key});
    return (*m.values)[key] = Null();
}
V& ListItem(const V& d, const V& index) {
    auto l = ListPart(d);
    const std::int64_t* i = detail::IntOf(index);
    const std::int64_t at = i ? *i : (std::int64_t)index.AsNumber();
    CheckIndex(at, l->size());
    return (*l)[(std::size_t)at];
}
bool IsKey(const V& index, const V& d) {
    if (index.IsString()) return true;
    if (index.IsNumber()) return false;
    if (IsDynamic(index))
        throw RuntimeError("error OS2002: `[ ]` on a dynamic takes a whole number (an index of a list) or a string_view (a key "
                           "of a map), found dynamic", 0);
    throw RuntimeError(std::string("error OS2002: `[ ]` on a dynamic takes a whole number (an index of a list) or a "
                                   "string_view (a key of a map), found ") + detail::ValueKindName(index), 0);
    (void)d;
}

// ---- reading JSON text: the native reader's steps, places and messages (okay/json.okay Reader, okay/dynamic.okay)
struct JsonFail { std::size_t at; std::string reason; };
struct Reader {
    const std::string& s;
    std::size_t at = 0;
    long depth = 0;
    [[noreturn]] void Fail(const std::string& reason) const { throw JsonFail{at, reason}; }
    [[noreturn]] void FailAt(std::size_t where, const std::string& reason) const { throw JsonFail{where, reason}; }
    unsigned char C(std::size_t i) const { return (unsigned char)s[i]; }
    bool Digit(std::size_t i) const { return i < s.size() && C(i) >= '0' && C(i) <= '9'; }
    void SkipSpace() {
        while (at < s.size() && (C(at) == ' ' || C(at) == '\t' || C(at) == '\n' || C(at) == '\r')) ++at;
    }
    void SkipDigits() { while (Digit(at)) ++at; }
    void Enter() {
        if (++depth > 512) Fail("arrays and objects are nested more than 512 deep");
    }
    void Word(const char* w) {
        const std::size_t n = std::char_traits<char>::length(w);
        if (s.compare(at, n, w) != 0 || at + n > s.size())
            Fail("expected a value (an object, an array, a string, a number, true, false or null)");
        at += n;
    }
    // Steps over a number (RFC 8259 section 6); true when it has no fraction and no exponent.
    bool NumberEnd() {
        if (C(at) == '-') ++at;
        if (!Digit(at)) Fail("expected a digit after `-`");
        if (C(at) == '0') {
            ++at;
            if (Digit(at)) Fail("a number cannot start with 0 followed by more digits");
        } else {
            SkipDigits();
        }
        bool whole = true;
        if (at < s.size() && C(at) == '.') {
            ++at;
            if (!Digit(at)) Fail("expected a digit after `.`");
            SkipDigits();
            whole = false;
        }
        if (at < s.size() && (C(at) == 'e' || C(at) == 'E')) {
            ++at;
            if (at < s.size() && (C(at) == '+' || C(at) == '-')) ++at;
            if (!Digit(at)) Fail("expected a digit in the exponent");
            SkipDigits();
            whole = false;
        }
        if (at < s.size() && (C(at) & 192) == 128) Fail("the text is not valid UTF-8");
        return whole;
    }
    unsigned Hex4() {
        if (at + 4 > s.size()) Fail("\\u needs four hex digits");
        unsigned v = 0;
        for (std::size_t k = 0; k < 4; ++k) {
            const unsigned char c = C(at + k);
            unsigned d = 0;
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
            else { at += k; Fail("\\u needs four hex digits"); }
            v = v * 16 + d;
        }
        at += 4;
        return v;
    }
    void Escape(std::string& out) {
        if (at >= s.size()) Fail("this string has no closing quote");
        const unsigned char c = C(at++);
        switch (c) {
            case '"': case '\\': case '/': out += (char)c; return;
            case 'b': out += '\b'; return;
            case 'f': out += '\f'; return;
            case 'n': out += '\n'; return;
            case 'r': out += '\r'; return;
            case 't': out += '\t'; return;
            case 'u': {
                unsigned u = Hex4();
                if (u >= 0xDC00 && u <= 0xDFFF) {
                    at -= 6;
                    Fail("a \\u escape of a low surrogate without a high surrogate before it");
                }
                if (u >= 0xD800 && u <= 0xDBFF) {
                    if (at + 1 >= s.size() || C(at) != '\\' || C(at + 1) != 'u') {
                        at -= 6;
                        Fail("a \\u escape of a high surrogate without a low surrogate after it");
                    }
                    at += 2;
                    const unsigned low = Hex4();
                    if (low < 0xDC00 || low > 0xDFFF) {
                        at -= 12;
                        Fail("a \\u escape of a high surrogate without a low surrogate after it");
                    }
                    u = 0x10000 + ((u - 0xD800) << 10) + (low - 0xDC00);
                }
                out += detail::Utf8Encode(u);
                return;
            }
            default:
                --at;
                Fail("an unknown escape (one of \\\" \\\\ \\/ \\b \\f \\n \\r \\t \\uXXXX)");
        }
    }
    // One UTF-8 character of 2 to 4 bytes at `at` (Unicode table 3-7), stepped over.
    void Utf8() {
        const unsigned char c = C(at);
        std::size_t n = 0;
        unsigned char lo = 128, hi = 191;
        if (c >= 194 && c <= 223) n = 1;
        else if (c == 224) { n = 2; lo = 160; }
        else if ((c >= 225 && c <= 236) || c == 238 || c == 239) n = 2;
        else if (c == 237) { n = 2; hi = 159; }
        else if (c == 240) { n = 3; lo = 144; }
        else if (c >= 241 && c <= 243) n = 3;
        else if (c == 244) { n = 3; hi = 143; }
        else Fail("the text is not valid UTF-8");
        if (at + n >= s.size()) Fail("the text is not valid UTF-8");
        if (C(at + 1) < lo || C(at + 1) > hi) Fail("the text is not valid UTF-8");
        for (std::size_t k = 2; k <= n; ++k)
            if (C(at + k) < 128 || C(at + k) > 191) Fail("the text is not valid UTF-8");
        at += n + 1;
    }
    // A string in quotes, `at` on the opening quote.
    std::string Text() {
        std::string out;
        std::size_t i = at + 1, run = i;
        for (;;) {
            if (i >= s.size()) { at = i; Fail("this string has no closing quote"); }
            const unsigned char c = C(i);
            if (c == '"' || c == '\\') {
                out.append(s, run, i - run);
                at = ++i;
                if (c == '"') return out;
                Escape(out);
                i = run = at;
            } else if (c < 32) {
                at = i;
                Fail("a control character in a string must be written as an escape (\\n, \\t, \\u0001, ...)");
            } else if (c < 128) {
                ++i;
            } else {
                at = i;
                Utf8();
                i = at;
            }
        }
    }
    V ReadValue() {
        SkipSpace();
        if (at >= s.size()) Fail("expected a value, found the end of the text");
        const unsigned char c = C(at);
        if (c == '{') return Object();
        if (c == '[') return Array();
        if (c == '"') return FromText(Text());
        if (c == 't') { Word("true"); return Box(kBool, V{true}); }
        if (c == 'f') { Word("false"); return Box(kBool, V{false}); }
        if (c == 'n') { Word("null"); return Null(); }
        if (c == '-' || (c >= '0' && c <= '9')) {
            const std::size_t start = at;
            const bool whole = NumberEnd();
            const std::string t = s.substr(start, at - start);
            if (t == "-0") return FromDouble(-0.0);
            if (whole) {
                errno = 0;
                char* end = nullptr;
                const long long v = std::strtoll(t.c_str(), &end, 10);
                if (errno == 0 && end && *end == 0) return FromLong((std::int64_t)v);
            }
            errno = 0;
            const double d = std::strtod(t.c_str(), nullptr);   // the nearest double (correctly rounded)
            if (std::isinf(d)) { at = start; Fail("this number is too large for a double"); }
            return FromDouble(d);
        }
        Fail("expected a value (an object, an array, a string, a number, true, false or null)");
    }
    V Array() {
        Enter();
        ++at;
        V list = EmptyList();
        auto items = Payload(list).AsArray();
        SkipSpace();
        if (at < s.size() && C(at) == ']') { ++at; --depth; return list; }
        for (;;) {
            items->push_back(ReadValue());
            SkipSpace();
            if (at >= s.size()) Fail("expected `,` or `]`, found the end of the text");
            const unsigned char c = C(at++);
            if (c == ']') break;
            if (c != ',') { --at; Fail("expected `,` or `]`"); }
        }
        --depth;
        return list;
    }
    V Object() {
        Enter();
        ++at;
        V map = EmptyMap();
        const MapParts m = MapPart(map);
        SkipSpace();
        if (at < s.size() && C(at) == '}') { ++at; --depth; return map; }
        for (;;) {
            SkipSpace();
            if (at >= s.size() || C(at) != '"') Fail("expected a key in quotes");
            const std::size_t keyAt = at;
            std::string key = Text();
            SkipSpace();
            if (at >= s.size() || C(at) != ':') Fail("expected `:` after the key");
            ++at;
            V value = ReadValue();
            if (m.values->count(key)) FailAt(keyAt, "this key is already in the object (keys must be different)");
            m.keys->push_back(V{key});
            (*m.values)[key] = std::move(value);
            SkipSpace();
            if (at >= s.size()) Fail("expected `,` or `}`, found the end of the text");
            const unsigned char c = C(at++);
            if (c == '}') break;
            if (c != ',') { --at; Fail("expected `,` or `}`"); }
        }
        --depth;
        return map;
    }
};

// okay.dynamic's JsonError.Invalid(line, column, reason), as the parser's __enum_case makes a case with values.
V JsonErrorCase(const std::string& s, const JsonFail& f) {
    std::int64_t line = 1, column = 1;
    const std::size_t end = f.at < s.size() ? f.at : s.size();
    for (std::size_t i = 0; i < end; ++i) {   // the column counts characters (UTF-8 lead bytes)
        const unsigned char c = (unsigned char)s[i];
        if (c == '\n') { ++line; column = 1; }
        else if ((c & 192) != 128) ++column;
    }
    V m = V::MakeMap();
    auto& mp = *m.AsMap();
    mp["__enum"] = V{std::string("JsonError")};
    mp["name"] = V{std::string("Invalid")};
    mp["value"] = detail::MakeInt<V>(0);
    mp["items"] = V::List({V::Int(line, IntKind::I64), V::Int(column, IntKind::I64), V{f.reason}});
    return m;
}

V ParseJson(const std::string& s) {
    Reader r{s};
    try {
        V v = r.ReadValue();
        r.SkipSpace();
        if (r.at < s.size()) r.Fail("there is more text after the JSON value");
        return v;
    } catch (const JsonFail& f) {
        throw ThrownError<V>(JsonErrorCase(s, f), 0);
    }
}

} // namespace

Value Null() { return Box(kNull); }
Value EmptyList() { return Box(kList, V::MakeArray()); }
Value EmptyMap() {
    V d = Box(kMap, V::MakeMap());
    (*d.AsMap())["keys"] = V::MakeArray();
    return d;
}
Value From(const Value& v) {
    if (IsDynamic(v)) return v;
    if (v.IsBool()) return Box(kBool, V{v.AsBool()});
    if (v.IsString()) return FromText(v.AsString());
    if (const Int64* i = v.IntValuePtr()) {
        if (i->kind == IntKind::Char)
            throw RuntimeError("error OS2002: expected dynamic, found char: a dynamic is made from a bool, a whole number, a "
                               "float, a string_view or a string (lists and maps: DynamicList(), DynamicMap())", 0);
        if (i->kind == IntKind::U64 && i->v < 0) return FromDouble((double)(std::uint64_t)i->v);   // FromUnsigned
        return FromLong(i->v);
    }
    if (const okayscript::Real* r = v.RealPtr()) return FromDouble(r->v);
    if (const float* f = v.NumberPtr()) return FromDouble((double)*f);
    std::string found = detail::ValueKindName(v);
    if (auto m = v.AsMap()) {
        if (auto c = m->find("__class"); c != m->end()) found = c->second.AsString();
        else if (auto e = m->find("__enum"); e != m->end()) found = e->second.AsString();
    }
    throw RuntimeError("error OS2002: expected dynamic, found " + found + ": a dynamic is made from a bool, a whole number, "
                       "a float, a string_view or a string (lists and maps: DynamicList(), DynamicMap())", 0);
}

void AppendJson(const Value& d, std::string& out) {
    if (!IsDynamic(d)) { out += d.AsString(); return; }
    switch (KindOf(d)) {
        case kNull: out += "null"; return;
        case kBool: out += Payload(d).AsBool() ? "true" : "false"; return;
        case kLong: out += std::to_string(Whole(d)); return;
        case kDouble: {   // NaN and the infinities, which JSON cannot write, are null
            const double r = Real(d);
            out += std::isfinite(r) ? V::FormatReal(r, false) : std::string("null");
            return;
        }
        case kString: detail::JsonEscape(AsText(d), out); return;
        case kList: {
            out += '[';
            bool first = true;
            for (const V& x : *ListPart(d)) {
                if (!first) out += ',';
                first = false;
                AppendJson(x, out);
            }
            out += ']';
            return;
        }
        default: {
            const MapParts m = MapPart(d);
            out += '{';
            for (std::size_t i = 0; i < m.keys->size(); ++i) {
                if (i) out += ',';
                const std::string k = (*m.keys)[i].AsString();
                detail::JsonEscape(k, out);
                out += ':';
                AppendJson((*m.values)[k], out);
            }
            out += '}';
            return;
        }
    }
}

Value Binary(Tok op, const Value& a0, const Value& b0) {
    const V a = From(a0), b = From(b0);
    switch (op) {
        case Tok::Plus: return Arithmetic(op, a, b, "`+` on dynamic values needs two numbers or two strings");
        case Tok::Minus: return Arithmetic(op, a, b, "`-` on dynamic values needs two numbers");
        case Tok::Star: return Arithmetic(op, a, b, "`*` on dynamic values needs two numbers");
        case Tok::Slash: return Arithmetic(op, a, b, "`/` on dynamic values needs two numbers");
        case Tok::Percent: return Arithmetic(op, a, b, "`%` on dynamic values needs two longs");
        case Tok::Eq: return V{Equals(a, b)};
        case Tok::Ne: return V{!Equals(a, b)};
        case Tok::Lt: return V{Compare(a, b) < 0};
        case Tok::Le: return V{Compare(a, b) <= 0};
        case Tok::Gt: return V{Compare(a, b) > 0};
        case Tok::Ge: return V{Compare(a, b) >= 0};
        default: {   // natively the bit operators want integers (`&` needs integers, found dynamic)
            std::string word = TokName(op);
            if (word.size() > 2 && word.front() == '\'' && word.back() == '\'') word = word.substr(1, word.size() - 2);
            throw RuntimeError("error OS2012: `" + word + "` needs integers, found dynamic", 0);
        }
    }
}

Value Negate(const Value& d) {
    if (KindOf(d) == kLong) {
        V x = Payload(d);
        detail::TypedUnary(Tok::Minus, x);
        return FromLong(*x.IntPtr());
    }
    if (KindOf(d) == kDouble) return FromDouble(-Real(d));
    Panic("`-` on a dynamic value needs a number");
}

Value Cast(const Value& d, const std::string& type) {
    if (type == "dynamic") return d;
    if (type == "bool") {
        if (KindOf(d) != kBool) NotKind(KindOf(d));
        return V{Payload(d).AsBool()};
    }
    if (type == "string_view" || type == "string") return V{AsText(d)};
    if (type == "double") return V::MakeReal(AsDouble(d), RealKind::F64);
    if (type == "float") return V::MakeReal(AsDouble(d), RealKind::F32);
    if (type == "long") return V::Int(AsLong(d), IntKind::I64);
    static const struct { const char* name; IntKind kind; std::int64_t lo, hi; } kWhole[] = {
        {"signed char", IntKind::I8, -128, 127}, {"short", IntKind::I16, -32768, 32767},
        {"int", IntKind::I32, -2147483647LL - 1, 2147483647}, {"unsigned char", IntKind::U8, 0, 255},
        {"unsigned short", IntKind::U16, 0, 65535}, {"unsigned int", IntKind::U32, 0, 4294967295LL},
        {"unsigned long", IntKind::U64, 0, INT64_MAX}};
    for (const auto& w : kWhole)
        if (type == w.name) {   // AsWholeIn: the type's range
            const std::int64_t v = AsLong(d);
            if (v < w.lo || v > w.hi) Panic("the dynamic value does not fit the integer type it is converted to");
            return V::Int(v, w.kind);
        }
    throw RuntimeError("error OS2016: cannot convert dynamic to " + type + " with `as`: a dynamic converts to a whole number "
                       "type, float, double, bool or string_view (Kind() says what it holds)", 0);
}

Value IndexRead(const Value& d, const Value& index, bool place) {
    if (IsKey(index, d)) {
        const std::string key = index.AsString();
        if (place) return AtKey(d, key);
        return GetKeyOf(MapPart(d), key);
    }
    return ListItem(d, index);
}
void IndexWrite(const Value& d, const Value& v, const Value& index) {
    V item = From(v);
    if (IsKey(index, d)) AtKey(d, index.AsString()) = std::move(item);
    else ListItem(d, index) = std::move(item);
}
Value IndexCompound(const Value& d, const Value& index, const Value& rhs, Tok op) {
    V& place = IsKey(index, d) ? AtKey(d, index.AsString()) : ListItem(d, index);
    place = Binary(op, place, rhs);
    return place;
}
Value LoopItems(const Value& d) {
    const std::int64_t k = KindOf(d);
    if (k == kList) return Payload(d);
    if (k == kMap) {
        const MapParts m = MapPart(d);
        V out = V::MakeArray();
        for (const V& key : *m.keys) out.AsArray()->push_back((*m.values)[key.AsString()]);
        return out;
    }
    Panic("foreach needs a dynamic list or map");
}

Value Method(const Value& d, const std::string& name, std::vector<Value>& a) {
    auto need = [&](std::size_t n) {
        if (a.size() != n)
            throw RuntimeError("error OS2005: `" + name + "` takes " + std::to_string(n) + (n == 1 ? " argument" : " arguments") +
                               ", got " + std::to_string(a.size()), 0);
    };
    auto text = [&](std::size_t i) {
        if (!a[i].IsString())
            throw RuntimeError(std::string("error OS2002: expected string_view, found ") + detail::ValueKindName(a[i]), 0);
        return a[i].AsString();
    };
    auto whole = [&](std::size_t i) -> std::int64_t {
        if (const std::int64_t* p = detail::IntOf(a[i])) return *p;
        throw RuntimeError(std::string("error OS2002: expected long, found ") + detail::ValueKindName(a[i]), 0);
    };
    const std::int64_t k = KindOf(d);
    if (name == "Kind") {
        need(0);
        V m = V::MakeMap();
        auto& mp = *m.AsMap();
        mp["__enum"] = V{std::string("DynamicKind")};
        mp["name"] = V{std::string(kKindCases[k])};
        mp["value"] = V::Int(k, IntKind::I32);
        return m;
    }
    if (name == "KindName") { need(0); return V{std::string(kKindWords[k])}; }
    if (name == "IsNull") { need(0); return V{k == kNull}; }
    if (name == "IsBool") { need(0); return V{k == kBool}; }
    if (name == "IsLong") { need(0); return V{k == kLong}; }
    if (name == "IsDouble") { need(0); return V{k == kDouble}; }
    if (name == "IsNumber") { need(0); return V{k == kLong || k == kDouble}; }
    if (name == "IsString") { need(0); return V{k == kString}; }
    if (name == "IsList") { need(0); return V{k == kList}; }
    if (name == "IsMap") { need(0); return V{k == kMap}; }
    if (name == "AsBool") { need(0); return Cast(d, "bool"); }
    if (name == "AsLong") { need(0); return Cast(d, "long"); }
    if (name == "AsDouble") { need(0); return Cast(d, "double"); }
    if (name == "AsString") { need(0); return Cast(d, "string_view"); }
    if (name == "AsWholeIn") {
        need(2);
        const std::int64_t v = AsLong(d);
        if (v < whole(0) || v > whole(1)) Panic("the dynamic value does not fit the integer type it is converted to");
        return V::Int(v, IntKind::I64);
    }
    if (name == "Count") {
        need(0);
        if (k == kList) return V::Int((std::int64_t)ListPart(d)->size(), IntKind::U64);
        if (k == kMap) return V::Int((std::int64_t)MapPart(d).keys->size(), IntKind::U64);
        Panic("Count needs a dynamic list or map");
    }
    if (name == "Push") {
        need(1);
        if (k != kList) Panic("Push needs a dynamic list");
        ListPart(d)->push_back(From(a[0]));
        return V{};
    }
    if (name == "Pop") {
        need(0);
        if (k != kList) Panic("Pop needs a dynamic list");
        auto l = ListPart(d);
        if (l->empty()) Panic("Pop on an empty List");
        V last = l->back();
        l->pop_back();
        return last;
    }
    if (name == "RemoveAt") {
        need(1);
        auto l = ListPart(d);
        const std::int64_t i = whole(0);
        CheckIndex(i, l->size());
        V item = (*l)[(std::size_t)i];
        l->erase(l->begin() + (std::ptrdiff_t)i);
        return item;
    }
    if (name == "Get" || name == "At") { need(1); return ListItem(d, a[0]); }
    if (name == "Has") {
        need(1);
        return V{k == kMap && MapPart(d).values->count(text(0)) > 0};
    }
    if (name == "GetKey") { need(1); return GetKeyOf(MapPart(d), text(0)); }
    if (name == "AtKey") { need(1); return AtKey(d, text(0)); }
    if (name == "Set") {
        need(2);
        AtKey(d, text(0)) = From(a[1]);
        return V{};
    }
    if (name == "Remove") {
        need(1);
        const MapParts m = MapPart(d);
        const std::string key = text(0);
        if (!m.values->erase(key)) return V{false};
        for (std::size_t i = 0; i < m.keys->size(); ++i)
            if ((*m.keys)[i].AsString() == key) { m.keys->erase(m.keys->begin() + (std::ptrdiff_t)i); break; }
        return V{true};
    }
    if (name == "KeyAt") {
        need(1);
        const MapParts m = MapPart(d);
        const std::int64_t i = whole(0);
        CheckIndex(i, m.keys->size());
        return (*m.keys)[(std::size_t)i];
    }
    if (name == "Copy") { need(0); return Copy(d); }
    if (name == "Equals") { need(1); return V{Equals(d, From(a[0]))}; }
    if (name == "Compare") { need(1); return V::Int(Compare(d, From(a[0])), IntKind::I32); }
    if (name == "Plus") { need(1); return Binary(Tok::Plus, d, a[0]); }
    if (name == "Minus") { need(1); return Binary(Tok::Minus, d, a[0]); }
    if (name == "Times") { need(1); return Binary(Tok::Star, d, a[0]); }
    if (name == "Divide") { need(1); return Binary(Tok::Slash, d, a[0]); }
    if (name == "Remainder") { need(1); return Binary(Tok::Percent, d, a[0]); }
    if (name == "Negate") { need(0); return Negate(d); }
    if (name == "ToJson") {
        need(0);
        std::string out;
        AppendJson(d, out);
        return V{out};
    }
    throw RuntimeError("error OS2011: dynamic has no method `" + name + "`", 0);
}

} // namespace dyn

// Builtins, not natives: a file's own function of the same name comes first (FromLong, ParseJson), as natively a file's
// names come before okay.dynamic's (Runtime::scriptFunctionsFirst).
void InstallDynamic(BasicInterpreter<Value>& in) {
    using V = Value;
    BasicRuntime<V>& rt = in.Rt();
    auto& b = rt.builtins;
    auto count = [](std::vector<V>& a, std::size_t n, const char* name) {
        if (a.size() != n)
            throw RuntimeError(std::string("error OS2005: `") + name + "` takes " + std::to_string(n) +
                               (n == 1 ? " argument" : " arguments") + ", got " + std::to_string(a.size()), 0);
    };
    b["ParseJson"] = [count](std::vector<V>& a) {
        count(a, 1, "ParseJson");
        if (!a[0].IsString())
            throw RuntimeError(std::string("error OS2002: expected string_view, found ") + detail::ValueKindName(a[0]), 0);
        return dyn::ParseJson(a[0].AsString());
    };
    b["DescribeJsonError"] = [count](std::vector<V>& a) {
        count(a, 1, "DescribeJsonError");
        auto m = a[0].AsMap();
        if (!m || !m->count("__enum") || (*m)["__enum"].AsString() != "JsonError" || !m->count("items") ||
            !(*m)["items"].AsArray() || (*m)["items"].AsArray()->size() != 3)
            throw RuntimeError("error OS2002: expected JsonError, found " + std::string(detail::ValueKindName(a[0])), 0);
        const auto& it = *(*m)["items"].AsArray();
        return V{"line " + it[0].AsString() + ", column " + it[1].AsString() + ": " + it[2].AsString()};
    };
    b["DynamicList"] = [count](std::vector<V>& a) { count(a, 0, "DynamicList"); return dyn::EmptyList(); };
    b["DynamicMap"] = [count](std::vector<V>& a) { count(a, 0, "DynamicMap"); return dyn::EmptyMap(); };
    // `dynamic()` (null) and the parser's __dynamic(v): v where a dynamic is wanted (a declaration, a parameter, a field,
    // a `-> dynamic` result)
    b["dynamic"] = [count](std::vector<V>& a) { count(a, 0, "dynamic"); return dyn::Null(); };
    b["__dynamic"] = [](std::vector<V>& a) { return a.empty() ? dyn::Null() : dyn::From(a[0]); };
    b["PrintDynamic"] = [count, &rt](std::vector<V>& a) {
        count(a, 1, "PrintDynamic");
        std::string out;
        dyn::AppendJson(dyn::From(a[0]), out);
        std::vector<V> line{V{out}};
        return rt.CallFunction("print", line);
    };
    for (const char* f : {"FromBool", "FromLong", "FromUnsigned", "FromDouble", "FromText", "FromString"})
        b[f] = [count, f](std::vector<V>& a) { count(a, 1, f); return dyn::From(a[0]); };
}

} // namespace okayscript
