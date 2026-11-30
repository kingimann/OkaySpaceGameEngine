// The members of C# values that aren't objects - string, int, float, bool, char - and Math, for C# scripts
// (EngineApi::CSharp's valueTypes): s.Length, s.ToUpper(), s.Split(','), x.ToString("F2"), int.Parse, int.TryParse,
// string.Join, string.Format, char.IsDigit, Math.Max... and the number formats ({x:F2}, "N0", "D3", "P1", "0.00").
//
// Written from the C# language specification (ECMA-334: 8.2.5 the string type, 8.3.6 char, 12.8.19 checked arithmetic
// for Parse's overflow) and the general description of standard numeric format strings (a letter for the kind, a
// number for the precision; custom formats of 0, # , and .). Text is UTF-8 bytes here: a letter outside ASCII counts
// as its bytes (docs/scripting/csharp.md). No code from .NET, Mono or any other runtime.
#include "EngineApiInternal.hpp"
#include <cctype>
#include <climits>
#include <cstdlib>
#include <cstring>

namespace okay::script {

namespace {
using namespace engine_api;

std::int32_t Ch(const Value& v) { if (auto* i = std::get_if<std::int32_t>(&v)) return *i; return (std::int32_t)F(v); }

// Digits with a ',' every three, counted from the right.
std::string Group(const std::string& digits) {
    std::string out;
    const std::size_t n = digits.size();
    for (std::size_t i = 0; i < n; ++i) {
        out += digits[i];
        const std::size_t left = n - 1 - i;
        if (left > 0 && left % 3 == 0) out += ',';
    }
    return out;
}

// value fixed to `decimals` places, with or without groups.
std::string Fixed(double x, int decimals, bool groups, int minInt = 1) {
    if (std::isnan(x)) return "NaN";
    if (std::isinf(x)) return x > 0 ? "Infinity" : "-Infinity";
    char buf[400];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, x);
    std::string s = buf;
    bool neg = false;
    if (!s.empty() && s[0] == '-') { neg = true; s.erase(0, 1); }
    std::string ip = s, fp;
    if (std::size_t d = s.find('.'); d != std::string::npos) { ip = s.substr(0, d); fp = s.substr(d + 1); }
    while ((int)ip.size() < minInt) ip = "0" + ip;
    if (minInt == 0 && ip == "0") ip.clear();
    if (groups) ip = Group(ip);
    std::string out = ip + (fp.empty() ? "" : "." + fp);
    if (neg && out.find_first_not_of("0.,") != std::string::npos) out = "-" + out;   // no "-0.00"
    return out;
}

bool ParseSpec(const std::string& spec, char& kind, int& prec) {
    if (spec.empty()) { kind = 'G'; prec = -1; return true; }
    if (!std::isalpha((unsigned char)spec[0])) return false;
    kind = (char)std::toupper((unsigned char)spec[0]);
    prec = -1;
    if (spec.size() > 1) {
        if (spec.size() > 3) return false;
        for (std::size_t i = 1; i < spec.size(); ++i) if (!std::isdigit((unsigned char)spec[i])) return false;
        prec = std::atoi(spec.c_str() + 1);
    }
    return true;
}

bool IsCustom(const std::string& spec) {
    if (spec.empty()) return false;
    for (char c : spec) if (c != '0' && c != '#' && c != '.' && c != ',') return false;
    return spec.find('0') != std::string::npos || spec.find('#') != std::string::npos;
}

// 0.00, #,##0, 0.## (the number of 0s after '.' is the fixed decimals; #s after it are extra decimals shown when not 0).
std::string Custom(double x, const std::string& spec) {
    const std::size_t dot = spec.find('.');
    const std::string ip = spec.substr(0, dot), fp = dot == std::string::npos ? "" : spec.substr(dot + 1);
    const bool groups = ip.find(',') != std::string::npos;
    int minInt = 0, req = 0, opt = 0;
    for (char c : ip) if (c == '0') ++minInt;
    for (char c : fp) { if (c == '0') ++req; else if (c == '#') ++opt; }
    std::string s = Fixed(x, req + opt, groups, minInt);
    if (opt > 0 && s.find('.') != std::string::npos) {   // drop the optional decimals that are 0
        int drop = 0;
        while (drop < opt && s.back() == '0') { s.pop_back(); ++drop; }
        if (s.back() == '.') s.pop_back();
    }
    if (s.empty() || s == "-") s = "0";
    return s;
}
} // namespace

std::string CharText(std::int32_t c) {
    std::string out;
    if (c < 0) c = 0xFFFD;
    if (c < 0x80) out += (char)c;
    else if (c < 0x800) { out += (char)(0xC0 | (c >> 6)); out += (char)(0x80 | (c & 0x3F)); }
    else if (c < 0x10000) { out += (char)(0xE0 | (c >> 12)); out += (char)(0x80 | ((c >> 6) & 0x3F)); out += (char)(0x80 | (c & 0x3F)); }
    else { out += (char)(0xF0 | ((c >> 18) & 0x07)); out += (char)(0x80 | ((c >> 12) & 0x3F)); out += (char)(0x80 | ((c >> 6) & 0x3F)); out += (char)(0x80 | (c & 0x3F)); }
    return out;
}

std::string FormatProblem(const std::string& spec, bool forInt) {
    if (IsCustom(spec)) return "";
    char kind = 0; int prec = -1;
    if (!ParseSpec(spec, kind, prec)) return "'" + spec + "' isn't a number format: use F2, N0, D3, P1, E2, X, G or a pattern like 0.00";
    if (prec > 30) return "At most 30 digits in a format: '" + spec + "'";
    switch (kind) {
        case 'F': case 'N': case 'P': case 'E': case 'G': return "";
        case 'D': case 'X': return forInt ? "" : std::string("The ") + kind + " format works on an int, not a float: use F or N";
        case 'C': return "The C (currency) format isn't supported: use N2 and add the money sign yourself";
        default: return "'" + spec + "' isn't a number format: use F2, N0, D3, P1, E2, X, G or a pattern like 0.00";
    }
}

bool FormatNumber(const Value& v, const std::string& spec, std::string& out) {
    const auto* iv = std::get_if<std::int32_t>(&v);
    const double x = iv ? (double)*iv : (double)F(v);
    if (IsCustom(spec)) { out = Custom(x, spec); return true; }
    char kind = 0; int prec = -1;
    if (!ParseSpec(spec, kind, prec) || !FormatProblem(spec, iv != nullptr).empty()) return false;
    switch (kind) {
        case 'G': out = prec < 0 ? ValueToString(v) : [&] { char b[64]; std::snprintf(b, sizeof b, "%.*g", prec == 0 ? 1 : prec, x); return std::string(b); }(); return true;
        case 'F': out = Fixed(x, prec < 0 ? 2 : prec, false); return true;
        case 'N': out = Fixed(x, prec < 0 ? 2 : prec, true); return true;
        case 'P': out = Fixed(x * 100.0, prec < 0 ? 2 : prec, true) + "%"; return true;
        case 'D': {
            const long long n = *iv;
            std::string d = std::to_string(n < 0 ? -n : n);
            while ((int)d.size() < prec) d = "0" + d;
            out = (n < 0 ? "-" : "") + d;
            return true;
        }
        case 'X': {
            char b[32];
            std::snprintf(b, sizeof b, std::isupper((unsigned char)spec[0]) ? "%X" : "%x", (unsigned)*iv);
            std::string h = b;
            while ((int)h.size() < prec) h = "0" + h;
            out = h;
            return true;
        }
        case 'E': {
            char b[96];
            std::snprintf(b, sizeof b, "%.*e", prec < 0 ? 6 : prec, x);
            std::string s = b;   // 1.5e+02 -> 1.5E+002 (three exponent digits)
            const std::size_t e = s.find('e');
            if (e != std::string::npos) {
                std::string mant = s.substr(0, e), ex = s.substr(e + 2);
                const char sign = s[e + 1];
                while (ex.size() < 3) ex = "0" + ex;
                s = mant + (std::isupper((unsigned char)spec[0]) ? "E" : "e") + sign + ex;
            }
            out = s;
            return true;
        }
        default: return false;
    }
}

namespace engine_api {

namespace {
bool ParseInt(const std::string& s0, std::int32_t& out) {
    std::string s = s0;
    while (!s.empty() && std::isspace((unsigned char)s.front())) s.erase(0, 1);
    while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
    if (s.empty()) return false;
    std::size_t i = 0;
    bool neg = false;
    if (s[0] == '-' || s[0] == '+') { neg = s[0] == '-'; i = 1; }
    if (i >= s.size()) return false;
    long long v = 0;
    for (; i < s.size(); ++i) {
        if (!std::isdigit((unsigned char)s[i])) return false;
        v = v * 10 + (s[i] - '0');
        if (v > 2147483648LL) return false;
    }
    if (neg) v = -v;
    if (v < INT32_MIN || v > INT32_MAX) return false;
    out = (std::int32_t)v;
    return true;
}
bool ParseFloat(const std::string& s0, float& out) {
    std::string s = s0;
    while (!s.empty() && std::isspace((unsigned char)s.front())) s.erase(0, 1);
    while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
    if (s.empty()) return false;
    for (char c : s) if (!(std::isdigit((unsigned char)c) || c == '.' || c == '-' || c == '+' || c == 'e' || c == 'E')) return false;
    char* end = nullptr;
    const double d = std::strtod(s.c_str(), &end);
    if (!end || *end) return false;
    out = (float)d;
    return true;
}
std::string Trimmed(const std::string& s, bool front, bool back) {
    std::size_t a = 0, b = s.size();
    if (front) while (a < b && std::isspace((unsigned char)s[a])) ++a;
    if (back) while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}
std::string Cased(std::string s, bool upper) {
    for (char& c : s) c = (char)(upper ? std::toupper((unsigned char)c) : std::tolower((unsigned char)c));
    return s;
}
RuntimeError OutOfRange(const std::string& what, CallContext& c) { return RuntimeError(what, c.loc, "ArgumentOutOfRangeException"); }
// "{0} has {1:F1} hp": string.Format's holes, each an index and an optional number format.
std::string FormatText(const std::string& fmt, const std::vector<Value>& a, std::size_t first, CallContext& c) {
    std::string out;
    for (std::size_t i = 0; i < fmt.size(); ++i) {
        const char ch = fmt[i];
        if (ch == '{' && i + 1 < fmt.size() && fmt[i + 1] == '{') { out += '{'; ++i; continue; }
        if (ch == '}' && i + 1 < fmt.size() && fmt[i + 1] == '}') { out += '}'; ++i; continue; }
        if (ch != '{') { out += ch; continue; }
        const std::size_t close = fmt.find('}', i);
        if (close == std::string::npos) throw RuntimeError("string.Format: a { is never closed in \"" + fmt + "\"", c.loc, "FormatException");
        std::string hole = fmt.substr(i + 1, close - i - 1), spec;
        if (std::size_t colon = hole.find(':'); colon != std::string::npos) { spec = hole.substr(colon + 1); hole = hole.substr(0, colon); }
        std::int32_t idx = 0;
        if (!ParseInt(hole, idx) || idx < 0 || first + (std::size_t)idx >= a.size())
            throw RuntimeError("string.Format: {" + hole + "} has no value (there are " + std::to_string(a.size() - first) + ")", c.loc, "FormatException");
        const Value& v = a[first + (std::size_t)idx];
        std::string piece;
        if (!spec.empty() && (std::holds_alternative<std::int32_t>(v) || std::holds_alternative<float>(v))) {
            if (!FormatNumber(v, spec, piece)) throw RuntimeError("string.Format: '" + spec + "' isn't a number format", c.loc, "FormatException");
        } else piece = ValueToString(v);
        out += piece;
        i = close;
    }
    return out;
}
} // namespace

void BindCSharpValueTypes(EngineApi& api) {
    const Type tF = Type::Of(TK::Float), tI = Type::Of(TK::Int), tB = Type::Of(TK::Bool), tS = Type::Of(TK::String),
               tC = Type::Of(TK::Char), tAny = Type::Of(TK::Any), tStrs = Type::ApiStrings();
    using M = Ctx;
    auto add = [&](ApiType t, int slot) { api.valueTypes[slot] = (int)api.types.size(); api.types.push_back(std::move(t)); };
    auto pure = [](ApiType& t) { for (auto& m : t.methods) m.pure = true; for (auto& m : t.staticMethods) m.pure = true; };

    // ---- string ----
    {
        ApiType t;
        t.name = "string";
        t.isStatic = true;
        t.isValueType = true;
        t.doc = "Text. Its members: s.Length, s.ToUpper(), s.Substring(1, 2), s.Split(','), string.Join(\", \", parts)...";
        t.props.push_back(M::ro("Length", tI, [](const Value& s, CallContext&) { return Value{(std::int32_t)S(s).size()}; }, "How many letters the text has."));
        t.methods.push_back(M::method("ToUpper", {}, {}, tS, [](const Value& s, std::vector<Value>&, CallContext&) { return Value{Cased(S(s), true)}; }, "The text in capitals."));
        t.methods.push_back(M::method("ToLower", {}, {}, tS, [](const Value& s, std::vector<Value>&, CallContext&) { return Value{Cased(S(s), false)}; }, "The text in small letters."));
        t.methods.push_back(M::method("Trim", {}, {}, tS, [](const Value& s, std::vector<Value>&, CallContext&) { return Value{Trimmed(S(s), true, true)}; }, "Without spaces at the start and end."));
        t.methods.push_back(M::method("TrimStart", {}, {}, tS, [](const Value& s, std::vector<Value>&, CallContext&) { return Value{Trimmed(S(s), true, false)}; }, "Without spaces at the start."));
        t.methods.push_back(M::method("TrimEnd", {}, {}, tS, [](const Value& s, std::vector<Value>&, CallContext&) { return Value{Trimmed(S(s), false, true)}; }, "Without spaces at the end."));
        t.methods.push_back(M::method("Substring", {tI}, {"start"}, tS, [](const Value& s, std::vector<Value>& a, CallContext& c) {
            const std::string& x = S(s); const std::int32_t st = I(a[0]);
            if (st < 0 || (std::size_t)st > x.size()) throw OutOfRange("Substring(" + std::to_string(st) + ") is outside the text (length " + std::to_string(x.size()) + ")", c);
            return Value{x.substr((std::size_t)st)}; }, "The text from `start` to the end."));
        t.methods.push_back(M::method("Substring", {tI, tI}, {"start", "length"}, tS, [](const Value& s, std::vector<Value>& a, CallContext& c) {
            const std::string& x = S(s); const std::int32_t st = I(a[0]), n = I(a[1]);
            if (st < 0 || n < 0 || (std::size_t)st + (std::size_t)n > x.size())
                throw OutOfRange("Substring(" + std::to_string(st) + ", " + std::to_string(n) + ") is outside the text (length " + std::to_string(x.size()) + ")", c);
            return Value{x.substr((std::size_t)st, (std::size_t)n)}; }, "`length` letters from `start`."));
        t.methods.push_back(M::method("Contains", {tS}, {"part"}, tB, [](const Value& s, std::vector<Value>& a, CallContext&) { return Value{S(s).find(S(a[0])) != std::string::npos}; }, "True when the text has `part` in it."));
        t.methods.push_back(M::method("Contains", {tC}, {"letter"}, tB, [](const Value& s, std::vector<Value>& a, CallContext&) { return Value{S(s).find(CharText(Ch(a[0]))) != std::string::npos}; }, "True when the text has `letter` in it."));
        t.methods.push_back(M::method("StartsWith", {tS}, {"part"}, tB, [](const Value& s, std::vector<Value>& a, CallContext&) { return Value{S(s).rfind(S(a[0]), 0) == 0}; }, "True when the text starts with `part`."));
        t.methods.push_back(M::method("EndsWith", {tS}, {"part"}, tB, [](const Value& s, std::vector<Value>& a, CallContext&) {
            const std::string& x = S(s); const std::string& p = S(a[0]);
            return Value{x.size() >= p.size() && x.compare(x.size() - p.size(), p.size(), p) == 0}; }, "True when the text ends with `part`."));
        t.methods.push_back(M::method("IndexOf", {tS}, {"part"}, tI, [](const Value& s, std::vector<Value>& a, CallContext&) {
            const std::size_t i = S(s).find(S(a[0])); return Value{i == std::string::npos ? -1 : (std::int32_t)i}; }, "Where `part` first is, or -1."));
        t.methods.push_back(M::method("IndexOf", {tC}, {"letter"}, tI, [](const Value& s, std::vector<Value>& a, CallContext&) {
            const std::size_t i = S(s).find(CharText(Ch(a[0]))); return Value{i == std::string::npos ? -1 : (std::int32_t)i}; }, "Where `letter` first is, or -1."));
        t.methods.push_back(M::method("LastIndexOf", {tS}, {"part"}, tI, [](const Value& s, std::vector<Value>& a, CallContext&) {
            const std::size_t i = S(s).rfind(S(a[0])); return Value{i == std::string::npos ? -1 : (std::int32_t)i}; }, "Where `part` last is, or -1."));
        t.methods.push_back(M::method("Replace", {tS, tS}, {"old", "with"}, tS, [](const Value& s, std::vector<Value>& a, CallContext& c) {
            std::string x = S(s); const std::string& from = S(a[0]); const std::string& to = S(a[1]);
            if (from.empty()) throw RuntimeError("Replace: the text to replace is empty", c.loc, "ArgumentException");
            for (std::size_t p = x.find(from); p != std::string::npos; p = x.find(from, p + to.size())) x.replace(p, from.size(), to);
            return Value{x}; }, "Every `old` replaced by `with`."));
        t.methods.push_back(M::method("Replace", {tC, tC}, {"old", "with"}, tS, [](const Value& s, std::vector<Value>& a, CallContext&) {
            std::string x = S(s); const std::string from = CharText(Ch(a[0])), to = CharText(Ch(a[1]));
            for (std::size_t p = x.find(from); p != std::string::npos; p = x.find(from, p + to.size())) x.replace(p, from.size(), to);
            return Value{x}; }, "Every `old` letter replaced by `with`."));
        t.methods.push_back(M::method("Split", {tC}, {"separator"}, tStrs, [](const Value& s, std::vector<Value>& a, CallContext&) {
            auto arr = std::make_shared<ArrayObj>(); arr->typeName = "string[]";
            const std::string& x = S(s); const std::string sep = CharText(Ch(a[0]));
            std::size_t from = 0;
            for (std::size_t p = x.find(sep); p != std::string::npos; p = x.find(sep, from)) { arr->items.push_back(Value{x.substr(from, p - from)}); from = p + sep.size(); }
            arr->items.push_back(Value{x.substr(from)});
            return Value{std::move(arr)}; }, "The parts between each `separator`."));
        t.methods.push_back(M::method("Split", {tS}, {"separator"}, tStrs, [](const Value& s, std::vector<Value>& a, CallContext& c) {
            auto arr = std::make_shared<ArrayObj>(); arr->typeName = "string[]";
            const std::string& x = S(s); const std::string& sep = S(a[0]);
            if (sep.empty()) { arr->items.push_back(Value{x}); return Value{std::move(arr)}; }
            (void)c;
            std::size_t from = 0;
            for (std::size_t p = x.find(sep); p != std::string::npos; p = x.find(sep, from)) { arr->items.push_back(Value{x.substr(from, p - from)}); from = p + sep.size(); }
            arr->items.push_back(Value{x.substr(from)});
            return Value{std::move(arr)}; }, "The parts between each `separator`."));
        t.methods.push_back(M::method("Insert", {tI, tS}, {"at", "text"}, tS, [](const Value& s, std::vector<Value>& a, CallContext& c) {
            std::string x = S(s); const std::int32_t at = I(a[0]);
            if (at < 0 || (std::size_t)at > x.size()) throw OutOfRange("Insert(" + std::to_string(at) + ") is outside the text", c);
            x.insert((std::size_t)at, S(a[1])); return Value{x}; }, "`text` put in at `at`."));
        t.methods.push_back(M::method("Remove", {tI}, {"start"}, tS, [](const Value& s, std::vector<Value>& a, CallContext& c) {
            const std::string& x = S(s); const std::int32_t st = I(a[0]);
            if (st < 0 || (std::size_t)st > x.size()) throw OutOfRange("Remove(" + std::to_string(st) + ") is outside the text", c);
            return Value{x.substr(0, (std::size_t)st)}; }, "The text without everything from `start`."));
        t.methods.push_back(M::method("Remove", {tI, tI}, {"start", "count"}, tS, [](const Value& s, std::vector<Value>& a, CallContext& c) {
            std::string x = S(s); const std::int32_t st = I(a[0]), n = I(a[1]);
            if (st < 0 || n < 0 || (std::size_t)st + (std::size_t)n > x.size()) throw OutOfRange("Remove(" + std::to_string(st) + ", " + std::to_string(n) + ") is outside the text", c);
            x.erase((std::size_t)st, (std::size_t)n); return Value{x}; }, "The text without `count` letters from `start`."));
        t.methods.push_back(M::method("PadLeft", {tI}, {"width"}, tS, [](const Value& s, std::vector<Value>& a, CallContext&) {
            std::string x = S(s); while ((std::int32_t)x.size() < I(a[0])) x = " " + x; return Value{x}; }, "Spaces in front until it is `width` long."));
        t.methods.push_back(M::method("PadRight", {tI}, {"width"}, tS, [](const Value& s, std::vector<Value>& a, CallContext&) {
            std::string x = S(s); while ((std::int32_t)x.size() < I(a[0])) x += " "; return Value{x}; }, "Spaces after it until it is `width` long."));
        t.methods.push_back(M::method("Equals", {tS}, {"other"}, tB, [](const Value& s, std::vector<Value>& a, CallContext&) { return Value{S(s) == S(a[0])}; }, "True when both texts are the same."));
        t.methods.push_back(M::method("CompareTo", {tS}, {"other"}, tI, [](const Value& s, std::vector<Value>& a, CallContext&) {
            const int r = S(s).compare(S(a[0])); return Value{(std::int32_t)(r < 0 ? -1 : r > 0 ? 1 : 0)}; }, "-1, 0 or 1: which comes first in order."));
        t.staticProps.push_back(M::ro("Empty", tS, [](const Value&, CallContext&) { return Value{std::string()}; }, "The empty text, \"\"."));
        t.staticMethods.push_back(M::method("IsNullOrEmpty", {tS}, {"text"}, tB, [](const Value&, std::vector<Value>& a, CallContext&) {
            return Value{std::holds_alternative<std::monostate>(a[0]) || S(a[0]).empty()}; }, "True when the text is null or \"\"."));
        t.staticMethods.push_back(M::method("IsNullOrWhiteSpace", {tS}, {"text"}, tB, [](const Value&, std::vector<Value>& a, CallContext&) {
            return Value{std::holds_alternative<std::monostate>(a[0]) || Trimmed(S(a[0]), true, true).empty()}; }, "True when the text is null, \"\" or only spaces."));
        t.staticMethods.push_back(M::method("Join", {tS, tStrs}, {"separator", "parts"}, tS, [](const Value&, std::vector<Value>& a, CallContext& c) {
            const auto* arr = std::get_if<ArrayRef>(&a[1]);
            if (!arr || !*arr) throw RuntimeError("string.Join got null instead of the parts", c.loc, "ArgumentNullException");
            std::string out;
            for (std::size_t i = 0; i < (*arr)->items.size(); ++i) out += (i ? S(a[0]) : std::string()) + ValueToString((*arr)->items[i]);
            return Value{out}; }, "The parts joined into one text with `separator` between them."));
        for (int n = 1; n <= 4; ++n) {   // string.Format("{0} has {1:F1}", a, b): up to four values
            std::vector<Type> ps{tS};
            std::vector<std::string> names{"format"};
            for (int i = 0; i < n; ++i) { ps.push_back(tAny); names.push_back("value" + std::to_string(i)); }
            t.staticMethods.push_back(M::method("Format", ps, names, tS, [](const Value&, std::vector<Value>& a, CallContext& c) { return Value{FormatText(S(a[0]), a, 1, c)}; },
                                                 "Text with each {0}, {1:F2}... replaced by the values after it."));
        }
        t.staticMethods.push_back(M::method("Concat", {tAny, tAny}, {"a", "b"}, tS, [](const Value&, std::vector<Value>& a, CallContext&) { return Value{ValueToString(a[0]) + ValueToString(a[1])}; }, "The two values joined as text."));
        pure(t);
        add(std::move(t), 0);
    }
    // ---- int ----
    {
        ApiType t;
        t.name = "int";
        t.isStatic = true;
        t.isValueType = true;
        t.doc = "Whole numbers: int.Parse(\"12\"), int.TryParse(text, out n), int.MaxValue, n.ToString(\"D3\").";
        t.methods.push_back(M::method("ToString", {tS}, {"format"}, tS, [](const Value& s, std::vector<Value>& a, CallContext& c) {
            std::string out; if (!FormatNumber(s, S(a[0]), out)) throw RuntimeError("'" + S(a[0]) + "' isn't a number format", c.loc, "FormatException");
            return Value{out}; }, "The number as text in a format: \"D3\" (007), \"N0\" (1,000), \"X\" (hex)."));
        t.methods.push_back(M::method("CompareTo", {tI}, {"other"}, tI, [](const Value& s, std::vector<Value>& a, CallContext&) { return Value{(std::int32_t)(I(s) < I(a[0]) ? -1 : I(s) > I(a[0]) ? 1 : 0)}; }, "-1, 0 or 1."));
        t.methods.push_back(M::method("Equals", {tI}, {"other"}, tB, [](const Value& s, std::vector<Value>& a, CallContext&) { return Value{I(s) == I(a[0])}; }, "True when both are the same number."));
        t.staticProps.push_back(M::ro("MaxValue", tI, [](const Value&, CallContext&) { return Value{(std::int32_t)INT32_MAX}; }, "The biggest int, 2147483647."));
        t.staticProps.push_back(M::ro("MinValue", tI, [](const Value&, CallContext&) { return Value{(std::int32_t)INT32_MIN}; }, "The smallest int, -2147483648."));
        t.staticMethods.push_back(M::method("Parse", {tS}, {"text"}, tI, [](const Value&, std::vector<Value>& a, CallContext& c) {
            std::int32_t v = 0;
            if (!ParseInt(S(a[0]), v)) throw RuntimeError("int.Parse: \"" + S(a[0]) + "\" isn't a whole number", c.loc, "FormatException");
            return Value{v}; }, "The whole number written in the text (a FormatException when it isn't one)."));
        ApiMethod tp = M::method("TryParse", {tS, tI}, {"text", "result"}, tB, [](const Value&, std::vector<Value>& a, CallContext&) {
            std::int32_t v = 0; const bool ok = ParseInt(S(a[0]), v); a[1] = Value{ok ? v : 0}; return Value{ok}; },
            "True and `result` set when the text is a whole number: int.TryParse(text, out int n).");
        tp.outMask = 2u;
        t.staticMethods.push_back(std::move(tp));
        pure(t);
        add(std::move(t), 1);
    }
    // ---- float (and double) ----
    {
        ApiType t;
        t.name = "float";
        t.isStatic = true;
        t.isValueType = true;
        t.doc = "Numbers with decimals: float.Parse(\"2.5\"), float.TryParse(text, out f), x.ToString(\"F2\"), float.IsNaN(x).";
        t.methods.push_back(M::method("ToString", {tS}, {"format"}, tS, [](const Value& s, std::vector<Value>& a, CallContext& c) {
            std::string out; if (!FormatNumber(s, S(a[0]), out)) throw RuntimeError("'" + S(a[0]) + "' isn't a number format", c.loc, "FormatException");
            return Value{out}; }, "The number as text in a format: \"F2\" (2 decimals), \"N1\", \"P0\" (a percentage), \"0.00\"."));
        t.methods.push_back(M::method("CompareTo", {tF}, {"other"}, tI, [](const Value& s, std::vector<Value>& a, CallContext&) { return Value{(std::int32_t)(F(s) < F(a[0]) ? -1 : F(s) > F(a[0]) ? 1 : 0)}; }, "-1, 0 or 1."));
        t.methods.push_back(M::method("Equals", {tF}, {"other"}, tB, [](const Value& s, std::vector<Value>& a, CallContext&) { return Value{F(s) == F(a[0])}; }, "True when both are the same number."));
        t.staticProps.push_back(M::ro("MaxValue", tF, [](const Value&, CallContext&) { return Value{3.40282347e38f}; }, "The biggest float."));
        t.staticProps.push_back(M::ro("MinValue", tF, [](const Value&, CallContext&) { return Value{-3.40282347e38f}; }, "The most negative float."));
        t.staticProps.push_back(M::ro("Epsilon", tF, [](const Value&, CallContext&) { return Value{1.401298e-45f}; }, "The smallest float above 0."));
        t.staticProps.push_back(M::ro("PositiveInfinity", tF, [](const Value&, CallContext&) { return Value{INFINITY}; }, "Infinity."));
        t.staticProps.push_back(M::ro("NegativeInfinity", tF, [](const Value&, CallContext&) { return Value{-INFINITY}; }, "Minus infinity."));
        t.staticProps.push_back(M::ro("NaN", tF, [](const Value&, CallContext&) { return Value{NAN}; }, "Not a number (0 / 0)."));
        t.staticMethods.push_back(M::method("Parse", {tS}, {"text"}, tF, [](const Value&, std::vector<Value>& a, CallContext& c) {
            float v = 0; if (!ParseFloat(S(a[0]), v)) throw RuntimeError("float.Parse: \"" + S(a[0]) + "\" isn't a number", c.loc, "FormatException");
            return Value{v}; }, "The number written in the text (a FormatException when it isn't one)."));
        ApiMethod tp = M::method("TryParse", {tS, tF}, {"text", "result"}, tB, [](const Value&, std::vector<Value>& a, CallContext&) {
            float v = 0; const bool ok = ParseFloat(S(a[0]), v); a[1] = Value{ok ? v : 0.0f}; return Value{ok}; },
            "True and `result` set when the text is a number: float.TryParse(text, out float f).");
        tp.outMask = 2u;
        t.staticMethods.push_back(std::move(tp));
        t.staticMethods.push_back(M::method("IsNaN", {tF}, {"x"}, tB, [](const Value&, std::vector<Value>& a, CallContext&) { return Value{std::isnan(F(a[0]))}; }, "True when x is NaN."));
        t.staticMethods.push_back(M::method("IsInfinity", {tF}, {"x"}, tB, [](const Value&, std::vector<Value>& a, CallContext&) { return Value{std::isinf(F(a[0]))}; }, "True when x is infinite."));
        pure(t);
        add(std::move(t), 2);
    }
    // ---- bool ----
    {
        ApiType t;
        t.name = "bool";
        t.isStatic = true;
        t.isValueType = true;
        t.doc = "true or false: bool.Parse(\"true\"), bool.TryParse(text, out b).";
        t.methods.push_back(M::method("Equals", {tB}, {"other"}, tB, [](const Value& s, std::vector<Value>& a, CallContext&) { return Value{std::get<bool>(s) == std::get<bool>(a[0])}; }, "True when both are the same."));
        t.staticMethods.push_back(M::method("Parse", {tS}, {"text"}, tB, [](const Value&, std::vector<Value>& a, CallContext& c) {
            const std::string x = Cased(Trimmed(S(a[0]), true, true), false);
            if (x == "true") return Value{true};
            if (x == "false") return Value{false};
            throw RuntimeError("bool.Parse: \"" + S(a[0]) + "\" isn't true or false", c.loc, "FormatException"); }, "true or false written in the text."));
        ApiMethod tp = M::method("TryParse", {tS, tB}, {"text", "result"}, tB, [](const Value&, std::vector<Value>& a, CallContext&) {
            const std::string x = Cased(Trimmed(S(a[0]), true, true), false);
            const bool ok = x == "true" || x == "false"; a[1] = Value{x == "true"}; return Value{ok}; }, "True and `result` set when the text is true or false.");
        tp.outMask = 2u;
        t.staticMethods.push_back(std::move(tp));
        pure(t);
        add(std::move(t), 3);
    }
    // ---- char ----
    {
        ApiType t;
        t.name = "char";
        t.isStatic = true;
        t.isValueType = true;
        t.doc = "One letter, 'a': char.IsDigit(c), char.ToUpper(c), (int)c is its code.";
        auto test = [&](const char* n, int (*fn)(int), const char* doc) {
            t.staticMethods.push_back(M::method(n, {tC}, {"c"}, tB, [fn](const Value&, std::vector<Value>& a, CallContext&) {
                const std::int32_t c = Ch(a[0]); return Value{c >= 0 && c < 128 && fn(c) != 0}; }, doc));
        };
        test("IsDigit", [](int c) { return std::isdigit(c); }, "True for 0 to 9.");
        test("IsLetter", [](int c) { return std::isalpha(c); }, "True for a letter (a-z, A-Z).");
        test("IsLetterOrDigit", [](int c) { return std::isalnum(c); }, "True for a letter or a digit.");
        test("IsWhiteSpace", [](int c) { return std::isspace(c); }, "True for a space, tab or new line.");
        test("IsUpper", [](int c) { return std::isupper(c); }, "True for a capital letter.");
        test("IsLower", [](int c) { return std::islower(c); }, "True for a small letter.");
        test("IsPunctuation", [](int c) { return std::ispunct(c); }, "True for . , ! ? and the like.");
        t.staticMethods.push_back(M::method("ToUpper", {tC}, {"c"}, tC, [](const Value&, std::vector<Value>& a, CallContext&) {
            const std::int32_t c = Ch(a[0]); return Value{(std::int32_t)(c >= 0 && c < 128 ? std::toupper(c) : c)}; }, "The capital of the letter."));
        t.staticMethods.push_back(M::method("ToLower", {tC}, {"c"}, tC, [](const Value&, std::vector<Value>& a, CallContext&) {
            const std::int32_t c = Ch(a[0]); return Value{(std::int32_t)(c >= 0 && c < 128 ? std::tolower(c) : c)}; }, "The small letter."));
        t.methods.push_back(M::method("Equals", {tC}, {"other"}, tB, [](const Value& s, std::vector<Value>& a, CallContext&) { return Value{Ch(s) == Ch(a[0])}; }, "True when both are the same letter."));
        pure(t);
        add(std::move(t), 4);
    }
    // ---- Math (whole-number and decimal forms; the int form first so Math.Max(1, 2) is an int) ----
    {
        ApiType t;
        t.name = "Math";
        t.isStatic = true;
        t.doc = "Maths: Math.Abs, Math.Max, Math.Min, Math.Sqrt, Math.Pow, Math.Floor, Math.Round, Math.Clamp, Math.PI...";
        auto f1 = [&](const char* n, double (*fn)(double), const char* doc) {
            t.staticMethods.push_back(M::method(n, {tF}, {"x"}, tF, [fn](const Value&, std::vector<Value>& a, CallContext&) { return Value{(float)fn((double)F(a[0]))}; }, doc));
        };
        t.staticMethods.push_back(M::method("Abs", {tI}, {"x"}, tI, [](const Value&, std::vector<Value>& a, CallContext& c) {
            if (I(a[0]) == INT32_MIN) throw RuntimeError("Math.Abs of the smallest int doesn't fit in an int", c.loc, "OverflowException");
            return Value{(std::int32_t)std::abs(I(a[0]))}; }, "x without its minus sign."));
        f1("Abs", [](double x) { return std::fabs(x); }, "x without its minus sign.");
        t.staticMethods.push_back(M::method("Max", {tI, tI}, {"a", "b"}, tI, [](const Value&, std::vector<Value>& a, CallContext&) { return Value{std::max(I(a[0]), I(a[1]))}; }, "The bigger one."));
        t.staticMethods.push_back(M::method("Max", {tF, tF}, {"a", "b"}, tF, [](const Value&, std::vector<Value>& a, CallContext&) { return Value{std::max(F(a[0]), F(a[1]))}; }, "The bigger one."));
        t.staticMethods.push_back(M::method("Min", {tI, tI}, {"a", "b"}, tI, [](const Value&, std::vector<Value>& a, CallContext&) { return Value{std::min(I(a[0]), I(a[1]))}; }, "The smaller one."));
        t.staticMethods.push_back(M::method("Min", {tF, tF}, {"a", "b"}, tF, [](const Value&, std::vector<Value>& a, CallContext&) { return Value{std::min(F(a[0]), F(a[1]))}; }, "The smaller one."));
        t.staticMethods.push_back(M::method("Clamp", {tI, tI, tI}, {"x", "min", "max"}, tI, [](const Value&, std::vector<Value>& a, CallContext&) { return Value{std::max(I(a[1]), std::min(I(a[2]), I(a[0])))}; }, "x kept between min and max."));
        t.staticMethods.push_back(M::method("Clamp", {tF, tF, tF}, {"x", "min", "max"}, tF, [](const Value&, std::vector<Value>& a, CallContext&) { return Value{std::max(F(a[1]), std::min(F(a[2]), F(a[0])))}; }, "x kept between min and max."));
        t.staticMethods.push_back(M::method("Sign", {tF}, {"x"}, tI, [](const Value&, std::vector<Value>& a, CallContext&) { const float x = F(a[0]); return Value{(std::int32_t)(x > 0 ? 1 : x < 0 ? -1 : 0)}; }, "1, 0 or -1."));
        f1("Sqrt", [](double x) { return std::sqrt(x); }, "The square root.");
        f1("Floor", [](double x) { return std::floor(x); }, "Rounded down.");
        f1("Ceiling", [](double x) { return std::ceil(x); }, "Rounded up.");
        f1("Round", [](double x) { return std::nearbyint(x); }, "Rounded to the nearest whole number (halves to the even one).");
        f1("Truncate", [](double x) { return std::trunc(x); }, "The decimals dropped.");
        f1("Sin", [](double x) { return std::sin(x); }, "The sine of an angle in radians.");
        f1("Cos", [](double x) { return std::cos(x); }, "The cosine of an angle in radians.");
        f1("Tan", [](double x) { return std::tan(x); }, "The tangent of an angle in radians.");
        f1("Asin", [](double x) { return std::asin(x); }, "The angle (radians) whose sine is x.");
        f1("Acos", [](double x) { return std::acos(x); }, "The angle (radians) whose cosine is x.");
        f1("Atan", [](double x) { return std::atan(x); }, "The angle (radians) whose tangent is x.");
        f1("Exp", [](double x) { return std::exp(x); }, "e to the power x.");
        f1("Log", [](double x) { return std::log(x); }, "The natural logarithm.");
        f1("Log10", [](double x) { return std::log10(x); }, "The base-10 logarithm.");
        t.staticMethods.push_back(M::method("Round", {tF, tI}, {"x", "decimals"}, tF, [](const Value&, std::vector<Value>& a, CallContext&) {
            const double p = std::pow(10.0, (double)std::max(0, std::min(15, I(a[1])))); return Value{(float)(std::nearbyint((double)F(a[0]) * p) / p)}; }, "Rounded to that many decimals."));
        t.staticMethods.push_back(M::method("Pow", {tF, tF}, {"x", "power"}, tF, [](const Value&, std::vector<Value>& a, CallContext&) { return Value{(float)std::pow((double)F(a[0]), (double)F(a[1]))}; }, "x to the power."));
        t.staticMethods.push_back(M::method("Atan2", {tF, tF}, {"y", "x"}, tF, [](const Value&, std::vector<Value>& a, CallContext&) { return Value{(float)std::atan2((double)F(a[0]), (double)F(a[1]))}; }, "The angle (radians) of the point (x, y)."));
        t.staticProps.push_back(M::ro("PI", tF, [](const Value&, CallContext&) { return Value{3.14159265f}; }, "The circle number, 3.14159..."));
        t.staticProps.push_back(M::ro("E", tF, [](const Value&, CallContext&) { return Value{2.71828183f}; }, "The number e, 2.71828..."));
        pure(t);
        add(std::move(t), 5);
    }
}

} // namespace engine_api

} // namespace okay::script
