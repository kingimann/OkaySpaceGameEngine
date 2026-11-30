// The C# binding table's value types (EngineApi::CSharp): the members game scripts call on text (s.Length,
// s.Substring(1), string.Format, string.Join), on numbers (x.ToString("F2"), int.Parse, float.TryParse(s, out f)),
// on bool and char, on Vector2, Quaternion and Color, and on exceptions (e.Message); and C# number formats.
//
// Written from the C# language specification (ECMA-334) and the documented behaviour of these members and of the
// standard and custom numeric format strings (what each one returns), in our own code and words. The maths
// underneath is the engine's own (okay/Math: Vec2, Quat, Color, Mathf). No code from .NET, Mono, Roslyn, Unity
// or any other project. Text is UTF-8 and these members count bytes, so they are exact for ASCII text.
#include "EngineApiInternal.hpp"
#include "okay/Math/Vec2.hpp"
#include "okay/Math/Color.hpp"
#include <cctype>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace okay::script {

namespace {

std::string Fixed(double x, int decimals) {
    char buf[400];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, x);
    return buf;
}
// "1234567.5" -> "1,234,567.5" (the integer part in groups of three; a leading minus stays in front).
std::string Grouped(const std::string& s) {
    std::size_t start = (!s.empty() && s[0] == '-') ? 1 : 0;
    std::size_t dot = s.find('.');
    if (dot == std::string::npos) dot = s.size();
    std::string out = s.substr(0, start);
    const std::string digits = s.substr(start, dot - start);
    for (std::size_t i = 0; i < digits.size(); ++i) {
        if (i > 0 && (digits.size() - i) % 3 == 0) out += ',';
        out += digits[i];
    }
    return out + s.substr(dot);
}
bool StandardSpec(const std::string& spec, char& kind, int& precision) {
    if (spec.empty() || !std::isalpha((unsigned char)spec[0]) || spec.size() > 3) return false;
    for (std::size_t i = 1; i < spec.size(); ++i) if (!std::isdigit((unsigned char)spec[i])) return false;
    kind = spec[0];
    precision = spec.size() > 1 ? std::atoi(spec.c_str() + 1) : -1;
    return true;
}
// A custom pattern of 0 (a digit that is always shown), # (a digit shown when it counts), one '.' and ','
// (groups of three): "0.00", "#,##0", "000", "0.##".
bool CustomFormat(double x, const std::string& spec, std::string& out, std::string& err) {
    const std::size_t dot = spec.find('.');
    const std::string ip = spec.substr(0, dot), fp = dot == std::string::npos ? std::string() : spec.substr(dot + 1);
    for (char ch : ip) if (ch != '0' && ch != '#' && ch != ',') { err = "the format '" + spec + "' isn't one C# scripts know yet"; return false; }
    for (char ch : fp) if (ch != '0' && ch != '#') { err = "the format '" + spec + "' isn't one C# scripts know yet"; return false; }
    int minInt = 0, minFrac = 0;
    for (char ch : ip) if (ch == '0') ++minInt;
    for (std::size_t i = 0; i < fp.size(); ++i) if (fp[i] == '0') minFrac = (int)i + 1;
    const int maxFrac = (int)fp.size();
    std::string s = Fixed(std::fabs(x), maxFrac);
    std::string in = s, fr;
    if (const std::size_t d = s.find('.'); d != std::string::npos) { in = s.substr(0, d); fr = s.substr(d + 1); }
    while ((int)fr.size() > minFrac && fr.back() == '0') fr.pop_back();
    if (in == "0" && minInt == 0) in.clear();
    while ((int)in.size() < minInt) in = "0" + in;
    if (ip.find(',') != std::string::npos) in = Grouped(in);
    bool nonZero = false;
    for (char ch : in + fr) if (ch >= '1' && ch <= '9') nonZero = true;
    out = (x < 0 && nonZero ? "-" : "") + in + (fr.empty() ? "" : "." + fr);
    if (out.empty() || out == "-") out += "0";
    return true;
}

} // namespace

bool FormatNumber(const Value& v, const std::string& spec, std::string& out, std::string& err) {
    const auto* iv = std::get_if<std::int32_t>(&v);
    const double x = iv ? (double)*iv : (double)engine_api::F(v);
    char kind = 0;
    int prec = -1;
    if (spec.empty()) { out = ValueToString(v); return true; }
    if (!StandardSpec(spec, kind, prec)) return CustomFormat(x, spec, out, err);
    const char k = (char)std::toupper((unsigned char)kind);
    if (!std::isfinite(x) && k != 'X' && k != 'D') { out = ValueToString(v); return true; }
    switch (k) {
        case 'G': case 'R': {
            if (prec <= 0 || k == 'R') { out = ValueToString(v); return true; }
            char buf[96];
            std::snprintf(buf, sizeof buf, kind == 'g' ? "%.*g" : "%.*G", prec, x);
            out = buf;
            return true;
        }
        case 'F': out = Fixed(x, prec < 0 ? 2 : prec); return true;
        case 'N': out = Grouped(Fixed(x, prec < 0 ? 2 : prec)); return true;
        case 'P': out = Grouped(Fixed(x * 100.0, prec < 0 ? 2 : prec)) + " %"; return true;
        case 'E': {
            char buf[96];
            std::snprintf(buf, sizeof buf, kind == 'e' ? "%.*e" : "%.*E", prec < 0 ? 6 : prec, x);
            std::string s = buf;   // C# writes the exponent with at least three digits: 1.5E+003
            const std::size_t at = s.find_first_of("eE");
            if (at != std::string::npos && at + 2 < s.size()) {
                std::string exp = s.substr(at + 2);
                while (exp.size() < 3) exp = "0" + exp;
                s = s.substr(0, at + 2) + exp;
            }
            out = s;
            return true;
        }
        case 'D': case 'X': {
            if (!iv) { err = std::string("the format ") + kind + " only works on whole numbers (an int)"; return false; }
            std::string digits;
            if (k == 'D') digits = std::to_string(*iv < 0 ? -(long long)*iv : (long long)*iv);
            else {
                char buf[16];
                std::snprintf(buf, sizeof buf, kind == 'x' ? "%x" : "%X", (unsigned)*iv);   // negative: the 32-bit pattern
                digits = buf;
            }
            while ((int)digits.size() < prec) digits = "0" + digits;
            out = (k == 'D' && *iv < 0 ? "-" : "") + digits;
            return true;
        }
        default:
            err = "the format '" + spec + "' isn't one C# scripts know yet (F, N, D, P, E, X, G, or a pattern like 0.00)";
            return false;
    }
}

std::string FormatProblem(const std::string& spec, bool forInt) {
    std::string out, err;
    if (!FormatNumber(forInt ? Value{std::int32_t{1}} : Value{1.5f}, spec, out, err)) return err;
    return "";
}

namespace engine_api {

namespace {

const char* const kSpace = " \t\r\n\f\v";
std::string Trim(const std::string& s, bool front, bool back) {
    std::size_t a = 0, b = s.size();
    if (front) while (a < b && std::strchr(kSpace, s[a]) && s[a]) ++a;
    if (back) while (b > a && std::strchr(kSpace, s[b - 1]) && s[b - 1]) --b;
    return s.substr(a, b - a);
}
std::string Upper(std::string s) { for (char& ch : s) ch = (char)std::toupper((unsigned char)ch); return s; }
std::string Lower(std::string s) { for (char& ch : s) ch = (char)std::tolower((unsigned char)ch); return s; }
Value Strings(const std::vector<std::string>& items) {
    auto a = std::make_shared<ArrayObj>();
    a->typeName = "string[]";
    for (const std::string& s : items) a->items.push_back(Value{s});
    return Value{std::move(a)};
}
// A position or a length in the text, or a runtime error naming the call.
std::size_t At(std::int32_t i, std::size_t limit, const char* what, CallContext& c, std::size_t len) {
    if (i < 0 || (std::size_t)i > limit)
        throw RuntimeError(std::string(what) + ": " + std::to_string(i) + " goes past the end of the text (length " + std::to_string(len) + ")", c.loc);
    return (std::size_t)i;
}
bool ParseInt(const std::string& text, std::int32_t& out) {
    const std::string s = Trim(text, true, true);
    std::size_t i = 0;
    bool neg = false;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) neg = s[i++] == '-';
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
bool FitsInt(const std::string& text) {   // a whole number, but too big for an int
    const std::string s = Trim(text, true, true);
    std::size_t i = (!s.empty() && (s[0] == '+' || s[0] == '-')) ? 1 : 0;
    if (i >= s.size()) return false;
    for (; i < s.size(); ++i) if (!std::isdigit((unsigned char)s[i])) return false;
    return true;
}
bool ParseFloat(const std::string& text, float& out) {
    const std::string s = Trim(text, true, true);
    if (s == "NaN") { out = std::numeric_limits<float>::quiet_NaN(); return true; }
    if (s == "Infinity" || s == "+Infinity") { out = std::numeric_limits<float>::infinity(); return true; }
    if (s == "-Infinity") { out = -std::numeric_limits<float>::infinity(); return true; }
    // [sign] digits [. digits] [e [sign] digits], with digits on at least one side of the point
    std::size_t i = 0;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
    std::size_t digits = 0;
    while (i < s.size() && std::isdigit((unsigned char)s[i])) { ++i; ++digits; }
    if (i < s.size() && s[i] == '.') { ++i; while (i < s.size() && std::isdigit((unsigned char)s[i])) { ++i; ++digits; } }
    if (digits == 0) return false;
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
        ++i;
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
        std::size_t e = 0;
        while (i < s.size() && std::isdigit((unsigned char)s[i])) { ++i; ++e; }
        if (e == 0) return false;
    }
    if (i != s.size()) return false;
    out = (float)std::strtod(s.c_str(), nullptr);   // too big: infinity, as C# gives
    return true;
}
std::string Quoted(const std::string& s) { return "\"" + (s.size() > 40 ? s.substr(0, 40) + "..." : s) + "\""; }

// string.Format's text: {index[,width][:format]}, with {{ and }} for the braces themselves. On a bad text
// `err` says what is wrong (args = nullptr: only check the text).
std::string FormatText(const std::string& fmt, const std::vector<Value>* args, std::string& err) {
    std::string out;
    for (std::size_t i = 0; i < fmt.size(); ++i) {
        const char ch = fmt[i];
        if (ch == '}') {
            if (i + 1 < fmt.size() && fmt[i + 1] == '}') { out += '}'; ++i; continue; }
            err = "The format text has a } on its own: write }} for the character";
            return out;
        }
        if (ch != '{') { out += ch; continue; }
        if (i + 1 < fmt.size() && fmt[i + 1] == '{') { out += '{'; ++i; continue; }
        const std::size_t close = fmt.find('}', i);
        if (close == std::string::npos) { err = "The format text has a { that is never closed"; return out; }
        const std::string hole = fmt.substr(i + 1, close - i - 1);
        i = close;
        std::size_t p = 0;
        while (p < hole.size() && hole[p] == ' ') ++p;
        std::size_t start = p;
        while (p < hole.size() && std::isdigit((unsigned char)hole[p])) ++p;
        if (p == start || p - start > 3) { err = "The format text's {" + hole + "} needs a number first, like {0}"; return out; }
        const int index = std::atoi(hole.substr(start, p - start).c_str());
        int width = 0;
        while (p < hole.size() && hole[p] == ' ') ++p;
        if (p < hole.size() && hole[p] == ',') {
            ++p;
            const std::size_t ws = p;
            if (p < hole.size() && hole[p] == '-') ++p;
            while (p < hole.size() && std::isdigit((unsigned char)hole[p])) ++p;
            if (p == ws || (p == ws + 1 && hole[ws] == '-')) { err = "The format text's {" + hole + "} needs a width after the comma, like {0,5}"; return out; }
            width = std::atoi(hole.substr(ws, p - ws).c_str());
        }
        std::string spec;
        if (p < hole.size() && hole[p] == ':') spec = hole.substr(p + 1);
        else if (p < hole.size()) { err = "The format text's {" + hole + "} isn't {index}, {index,width} or {index:format}"; return out; }
        std::string text;
        if (args) {
            if (index >= (int)args->size()) {
                err = "The format text uses {" + std::to_string(index) + "} but only " + std::to_string(args->size()) + " value" + (args->size() == 1 ? " was" : "s were") + " given";
                return out;
            }
            const Value& v = (*args)[(std::size_t)index];
            if (!spec.empty() && (std::holds_alternative<float>(v) || std::holds_alternative<std::int32_t>(v))) {
                std::string ferr;
                if (!FormatNumber(v, spec, text, ferr)) { err = "The format text's {" + hole + "}: " + ferr; return out; }
            } else text = ValueToString(v);
        } else if (!spec.empty()) {
            std::string ferr = FormatProblem(spec, false);
            if (!ferr.empty() && FormatProblem(spec, true).empty()) ferr.clear();   // D / X: fine for an int
            if (!ferr.empty()) { err = "The format text's {" + hole + "}: " + ferr; return out; }
        }
        const std::size_t w = (std::size_t)std::abs(width);
        if (text.size() < w) text = width > 0 ? std::string(w - text.size(), ' ') + text : text + std::string(w - text.size(), ' ');
        out += text;
    }
    return out;
}

} // namespace

void BindCSharpValues(Ctx& ctx) {
    EngineApi& api = ctx.api;
    const Type tFloat = ctx.tFloat, tInt = ctx.tInt, tBool = ctx.tBool, tString = ctx.tString, tVoid = ctx.tVoid, tAny = ctx.tAny, tVec = ctx.tVec;
    const Type tV2{TK::Small, (int)SmallKind::Vector2}, tQ{TK::Small, (int)SmallKind::Quaternion}, tC{TK::Small, (int)SmallKind::Color};
    const Type tStrings = Type::ApiStrings();
    using A = std::vector<Value>;
    auto add = [&](ApiType t) { api.types.push_back(std::move(t)); return (int)api.types.size() - 1; };
    auto pure = [](ApiType& t) { for (auto& m : t.methods) m.pure = true; for (auto& m : t.staticMethods) m.pure = true; };

    // ---- string ----
    {
        ApiType s; s.name = "string"; s.isValueType = true;
        s.doc = "Text. A char ('a') is a one-letter string here.";
        s.props.push_back(Ctx::ro("Length", tInt, [](const Value& v, CallContext&) { return Value{(std::int32_t)S(v).size()}; }, "How many letters the text has."));
        s.staticProps.push_back(Ctx::ro("Empty", tString, [](const Value&, CallContext&) { return Value{std::string()}; }, "The empty text, \"\"."));
        auto m = [&](const char* n, std::vector<Type> ps, std::vector<std::string> names, Type ret, auto fn, const char* doc) {
            s.methods.push_back(Ctx::method(n, std::move(ps), std::move(names), ret, fn, doc));
        };
        m("Substring", {tInt}, {"start"}, tString, [](const Value& v, A& a, CallContext& c) {
            const std::string& t = S(v);
            return Value{t.substr(At(I(a[0]), t.size(), "Substring", c, t.size()))};
        }, "The text from start to the end.");
        m("Substring", {tInt, tInt}, {"start", "length"}, tString, [](const Value& v, A& a, CallContext& c) {
            const std::string& t = S(v);
            const std::size_t at = At(I(a[0]), t.size(), "Substring", c, t.size());
            if (I(a[1]) < 0) throw RuntimeError("Substring: the length can't be negative (" + std::to_string(I(a[1])) + ")", c.loc);
            At((std::int32_t)(at + (std::size_t)I(a[1])), t.size(), "Substring", c, t.size());
            return Value{t.substr(at, (std::size_t)I(a[1]))};
        }, "length letters of the text, from start.");
        m("IndexOf", {tString}, {"value"}, tInt, [](const Value& v, A& a, CallContext&) {
            const std::size_t p = S(v).find(S(a[0])); return Value{p == std::string::npos ? -1 : (std::int32_t)p};
        }, "Where value first appears in the text, or -1.");
        m("IndexOf", {tString, tInt}, {"value", "start"}, tInt, [](const Value& v, A& a, CallContext& c) {
            const std::string& t = S(v);
            const std::size_t p = t.find(S(a[0]), At(I(a[1]), t.size(), "IndexOf", c, t.size()));
            return Value{p == std::string::npos ? -1 : (std::int32_t)p};
        }, "Where value first appears from start on, or -1.");
        m("LastIndexOf", {tString}, {"value"}, tInt, [](const Value& v, A& a, CallContext&) {
            const std::size_t p = S(v).rfind(S(a[0])); return Value{p == std::string::npos ? -1 : (std::int32_t)p};
        }, "Where value last appears in the text, or -1.");
        m("Contains", {tString}, {"value"}, tBool, [](const Value& v, A& a, CallContext&) { return Value{S(v).find(S(a[0])) != std::string::npos}; },
          "True when value is somewhere in the text.");
        m("StartsWith", {tString}, {"value"}, tBool, [](const Value& v, A& a, CallContext&) { return Value{S(v).rfind(S(a[0]), 0) == 0}; },
          "True when the text begins with value.");
        m("EndsWith", {tString}, {"value"}, tBool, [](const Value& v, A& a, CallContext&) {
            const std::string& t = S(v); const std::string& e = S(a[0]);
            return Value{e.size() <= t.size() && t.compare(t.size() - e.size(), e.size(), e) == 0};
        }, "True when the text ends with value.");
        m("ToUpper", {}, {}, tString, [](const Value& v, A&, CallContext&) { return Value{Upper(S(v))}; }, "The text in capitals (A to Z).");
        m("ToLower", {}, {}, tString, [](const Value& v, A&, CallContext&) { return Value{Lower(S(v))}; }, "The text in small letters (a to z).");
        m("Trim", {}, {}, tString, [](const Value& v, A&, CallContext&) { return Value{Trim(S(v), true, true)}; }, "The text without spaces at either end.");
        m("TrimStart", {}, {}, tString, [](const Value& v, A&, CallContext&) { return Value{Trim(S(v), true, false)}; }, "The text without spaces at the start.");
        m("TrimEnd", {}, {}, tString, [](const Value& v, A&, CallContext&) { return Value{Trim(S(v), false, true)}; }, "The text without spaces at the end.");
        m("Split", {tString}, {"separator"}, tStrings, [](const Value& v, A& a, CallContext& c) {
            const std::string& t = S(v); const std::string& sep = S(a[0]);
            if (sep.empty()) throw RuntimeError("Split needs a separator that isn't empty", c.loc);
            std::vector<std::string> parts;
            std::size_t from = 0;
            for (std::size_t p; (p = t.find(sep, from)) != std::string::npos; from = p + sep.size()) parts.push_back(t.substr(from, p - from));
            parts.push_back(t.substr(from));
            return Strings(parts);
        }, "The pieces of the text between each separator (\"a,b\".Split(',') is { \"a\", \"b\" }).");
        m("Split", {}, {}, tStrings, [](const Value& v, A&, CallContext&) {
            const std::string& t = S(v);
            std::vector<std::string> parts(1);
            for (char ch : t) { if (std::strchr(kSpace, ch) && ch) parts.emplace_back(); else parts.back() += ch; }
            return Strings(parts);
        }, "The pieces of the text between each space, tab or new line.");
        m("Replace", {tString, tString}, {"oldValue", "newValue"}, tString, [](const Value& v, A& a, CallContext& c) {
            std::string t = S(v); const std::string& from = S(a[0]); const std::string& to = S(a[1]);
            if (from.empty()) throw RuntimeError("Replace needs text to look for that isn't empty", c.loc);
            std::string out;
            std::size_t at = 0;
            for (std::size_t p; (p = t.find(from, at)) != std::string::npos; at = p + from.size()) out += t.substr(at, p - at) + to;
            return Value{out + t.substr(at)};
        }, "The text with every oldValue changed to newValue.");
        m("Insert", {tInt, tString}, {"start", "value"}, tString, [](const Value& v, A& a, CallContext& c) {
            std::string t = S(v); t.insert(At(I(a[0]), t.size(), "Insert", c, t.size()), S(a[1])); return Value{t};
        }, "The text with value put in at start.");
        m("Remove", {tInt}, {"start"}, tString, [](const Value& v, A& a, CallContext& c) {
            const std::string& t = S(v); return Value{t.substr(0, At(I(a[0]), t.size(), "Remove", c, t.size()))};
        }, "The text without everything from start on.");
        m("Remove", {tInt, tInt}, {"start", "count"}, tString, [](const Value& v, A& a, CallContext& c) {
            std::string t = S(v);
            const std::size_t at = At(I(a[0]), t.size(), "Remove", c, t.size());
            if (I(a[1]) < 0) throw RuntimeError("Remove: the count can't be negative", c.loc);
            At((std::int32_t)(at + (std::size_t)I(a[1])), t.size(), "Remove", c, t.size());
            t.erase(at, (std::size_t)I(a[1]));
            return Value{t};
        }, "The text without count letters from start.");
        m("PadLeft", {tInt}, {"totalWidth"}, tString, [](const Value& v, A& a, CallContext&) {
            std::string t = S(v); const std::int32_t w = I(a[0]); if ((std::int32_t)t.size() < w) t = std::string((std::size_t)w - t.size(), ' ') + t; return Value{t};
        }, "The text with spaces in front, so it is at least totalWidth long.");
        m("PadRight", {tInt}, {"totalWidth"}, tString, [](const Value& v, A& a, CallContext&) {
            std::string t = S(v); const std::int32_t w = I(a[0]); if ((std::int32_t)t.size() < w) t += std::string((std::size_t)w - t.size(), ' '); return Value{t};
        }, "The text with spaces after it, so it is at least totalWidth long.");
        m("Equals", {tString}, {"value"}, tBool, [](const Value& v, A& a, CallContext&) { return Value{S(v) == S(a[0])}; }, "True when the texts are the same.");
        m("CompareTo", {tString}, {"value"}, tInt, [](const Value& v, A& a, CallContext&) { const int r = S(v).compare(S(a[0])); return Value{(std::int32_t)(r < 0 ? -1 : r > 0 ? 1 : 0)}; },
          "-1, 0 or 1: whether the text sorts before, with or after value (letter codes).");
        auto sm = [&](const char* n, std::vector<Type> ps, std::vector<std::string> names, Type ret, auto fn, const char* doc) {
            s.staticMethods.push_back(Ctx::method(n, std::move(ps), std::move(names), ret, fn, doc));
        };
        sm("IsNullOrEmpty", {tString}, {"value"}, tBool, [](const Value&, A& a, CallContext&) { return Value{S(a[0]).empty()}; }, "True when the text is empty (or null).");
        sm("IsNullOrWhiteSpace", {tString}, {"value"}, tBool, [](const Value&, A& a, CallContext&) { return Value{Trim(S(a[0]), true, true).empty()}; },
           "True when the text is empty or only spaces.");
        sm("Join", {tString, tAny}, {"separator", "values"}, tString, [](const Value&, A& a, CallContext& c) {
            const ArrayRef* l = std::get_if<ArrayRef>(&a[1]);
            if (!l || !*l) throw RuntimeError("string.Join needs an array or a List of the values to join", c.loc);
            std::string out;
            for (std::size_t i = 0; i < (*l)->items.size(); ++i) out += (i ? S(a[0]) : std::string()) + ValueToString((*l)->items[i]);
            return Value{out};
        }, "The values of an array or List as one text, with separator between them.");
        sm("Equals", {tString, tString}, {"a", "b"}, tBool, [](const Value&, A& a, CallContext&) { return Value{S(a[0]) == S(a[1])}; }, "True when the texts are the same.");
        sm("Compare", {tString, tString}, {"a", "b"}, tInt, [](const Value&, A& a, CallContext&) { const int r = S(a[0]).compare(S(a[1])); return Value{(std::int32_t)(r < 0 ? -1 : r > 0 ? 1 : 0)}; },
           "-1, 0 or 1: whether a sorts before, with or after b (letter codes).");
        for (int n = 2; n <= 4; ++n) {
            std::vector<Type> ps(n, tAny);
            std::vector<std::string> names;
            for (int i = 0; i < n; ++i) names.push_back("value" + std::to_string(i));
            sm("Concat", ps, names, tString, [](const Value&, A& a, CallContext&) { std::string o; for (auto& x : a) o += ValueToString(x); return Value{o}; },
               "The values one after the other as text.");
        }
        for (int n = 1; n <= 6; ++n) {   // string.Format(format, arg0 ... arg5)
            std::vector<Type> ps{tString};
            std::vector<std::string> names{"format"};
            for (int i = 0; i < n; ++i) { ps.push_back(tAny); names.push_back("arg" + std::to_string(i)); }
            ApiMethod f = Ctx::method("Format", ps, names, tString, [](const Value&, A& a, CallContext& c) {
                const std::vector<Value> args(a.begin() + 1, a.end());
                std::string err;
                std::string out = FormatText(S(a[0]), &args, err);
                if (!err.empty()) throw RuntimeError(err, c.loc);
                return Value{out};
            }, "The format text with {0}, {1}... replaced by the values ({0:F2} with a number format, {0,5} padded to 5).");
            f.checkLiteral = [](int i, const std::string& lit) { std::string err; if (i == 0) FormatText(lit, nullptr, err); return err; };
            s.staticMethods.push_back(std::move(f));
        }
        pure(s);
        api.text = add(std::move(s));
    }
    // ---- int, float, bool, char ----
    auto toStringFmt = [&](ApiType& t, bool forInt) {
        ApiMethod f = Ctx::method("ToString", {tString}, {"format"}, tString, [](const Value& v, A& a, CallContext& c) {
            std::string out, err;
            if (!FormatNumber(v, S(a[0]), out, err)) throw RuntimeError("ToString: " + err, c.loc);
            return Value{out};
        }, "The number as text in a format: \"F2\" (2 decimals), \"N0\" (1,234), \"D3\" (007), \"P0\" (50 %), \"0.00\"...");
        f.checkLiteral = [forInt](int, const std::string& lit) { return FormatProblem(lit, forInt); };
        t.methods.push_back(std::move(f));
    };
    {
        ApiType t; t.name = "int"; t.isValueType = true; t.doc = "A whole number.";
        t.staticProps.push_back(Ctx::ro("MaxValue", tInt, [](const Value&, CallContext&) { return Value{std::int32_t{INT32_MAX}}; }, "The biggest int, 2147483647."));
        t.staticProps.push_back(Ctx::ro("MinValue", tInt, [](const Value&, CallContext&) { return Value{std::int32_t{INT32_MIN}}; }, "The smallest int, -2147483648."));
        t.staticMethods.push_back(Ctx::method("Parse", {tString}, {"text"}, tInt, [](const Value&, A& a, CallContext& c) {
            std::int32_t n = 0;
            if (!ParseInt(S(a[0]), n))
                throw RuntimeError(Quoted(S(a[0])) + (FitsInt(S(a[0])) ? " doesn't fit in an int" : " isn't a whole number"), c.loc);
            return Value{n};
        }, "The whole number written in the text (an error if it isn't one)."));
        ApiMethod tp = Ctx::method("TryParse", {tString, tInt}, {"text", "result"}, tBool, [](const Value&, A& a, CallContext&) {
            std::int32_t n = 0;
            const bool ok = ParseInt(S(a[0]), n);
            a[1] = Value{ok ? n : 0};
            return Value{ok};
        }, "True and the number in result when the text is a whole number, else false (and 0): int.TryParse(text, out int n).");
        tp.outMask = 2;
        t.staticMethods.push_back(std::move(tp));
        toStringFmt(t, true);
        t.methods.push_back(Ctx::method("CompareTo", {tInt}, {"value"}, tInt, [](const Value& v, A& a, CallContext&) {
            return Value{(std::int32_t)(I(v) < I(a[0]) ? -1 : I(v) > I(a[0]) ? 1 : 0)}; }, "-1, 0 or 1: whether the number is less than, equal to or more than value."));
        t.methods.push_back(Ctx::method("Equals", {tInt}, {"value"}, tBool, [](const Value& v, A& a, CallContext&) { return Value{I(v) == I(a[0])}; }, "True when the numbers are equal."));
        pure(t);
        api.intType = add(std::move(t));
    }
    {
        ApiType t; t.name = "float"; t.isValueType = true; t.doc = "A number with decimals (double is the same here).";
        auto k = [&](const char* n, float v, const char* doc) { t.staticProps.push_back(Ctx::ro(n, tFloat, [v](const Value&, CallContext&) { return Value{v}; }, doc)); };
        k("MaxValue", std::numeric_limits<float>::max(), "The biggest float, about 3.4e38.");
        k("MinValue", -std::numeric_limits<float>::max(), "The smallest float, about -3.4e38.");
        k("Epsilon", std::numeric_limits<float>::denorm_min(), "The smallest float above 0, about 1.4e-45.");
        k("PositiveInfinity", std::numeric_limits<float>::infinity(), "Infinity.");
        k("NegativeInfinity", -std::numeric_limits<float>::infinity(), "-Infinity.");
        k("NaN", std::numeric_limits<float>::quiet_NaN(), "Not a number (0f / 0f).");
        t.staticMethods.push_back(Ctx::method("Parse", {tString}, {"text"}, tFloat, [](const Value&, A& a, CallContext& c) {
            float f = 0;
            if (!ParseFloat(S(a[0]), f)) throw RuntimeError(Quoted(S(a[0])) + " isn't a number (write it with a point: 2.5)", c.loc);
            return Value{f};
        }, "The number written in the text, with a point for decimals (an error if it isn't one)."));
        ApiMethod tp = Ctx::method("TryParse", {tString, tFloat}, {"text", "result"}, tBool, [](const Value&, A& a, CallContext&) {
            float f = 0;
            const bool ok = ParseFloat(S(a[0]), f);
            a[1] = Value{ok ? f : 0.0f};
            return Value{ok};
        }, "True and the number in result when the text is a number, else false (and 0): float.TryParse(text, out float f).");
        tp.outMask = 2;
        t.staticMethods.push_back(std::move(tp));
        t.staticMethods.push_back(Ctx::method("IsNaN", {tFloat}, {"f"}, tBool, [](const Value&, A& a, CallContext&) { return Value{std::isnan(F(a[0]))}; }, "True when f is NaN (not a number)."));
        t.staticMethods.push_back(Ctx::method("IsInfinity", {tFloat}, {"f"}, tBool, [](const Value&, A& a, CallContext&) { return Value{std::isinf(F(a[0]))}; }, "True when f is Infinity or -Infinity."));
        toStringFmt(t, false);
        t.methods.push_back(Ctx::method("CompareTo", {tFloat}, {"value"}, tInt, [](const Value& v, A& a, CallContext&) {
            return Value{(std::int32_t)(F(v) < F(a[0]) ? -1 : F(v) > F(a[0]) ? 1 : 0)}; }, "-1, 0 or 1: whether the number is less than, equal to or more than value."));
        pure(t);
        api.floatType = add(std::move(t));
    }
    {
        ApiType t; t.name = "bool"; t.isValueType = true; t.doc = "true or false.";
        auto parse = [](const std::string& text, bool& out) {
            const std::string s = Lower(Trim(text, true, true));
            if (s == "true") { out = true; return true; }
            if (s == "false") { out = false; return true; }
            return false;
        };
        t.staticMethods.push_back(Ctx::method("Parse", {tString}, {"text"}, tBool, [parse](const Value&, A& a, CallContext& c) {
            bool b = false;
            if (!parse(S(a[0]), b)) throw RuntimeError(Quoted(S(a[0])) + " isn't true or false", c.loc);
            return Value{b};
        }, "true or false from the text \"true\" / \"false\" (any capitals)."));
        ApiMethod tp = Ctx::method("TryParse", {tString, tBool}, {"text", "result"}, tBool, [parse](const Value&, A& a, CallContext&) {
            bool b = false;
            const bool ok = parse(S(a[0]), b);
            a[1] = Value{ok && b};
            return Value{ok};
        }, "True and the value in result when the text is true or false.");
        tp.outMask = 2;
        t.staticMethods.push_back(std::move(tp));
        pure(t);
        api.boolType = add(std::move(t));
    }
    {
        ApiType t; t.name = "char"; t.isValueType = true; t.isStatic = false;
        t.doc = "One letter. Here a char is a one-letter string: 'a' == \"a\", and s[i] is one.";
        auto test = [&](const char* n, int (*fn)(int), const char* doc) {
            t.staticMethods.push_back(Ctx::method(n, {tString}, {"c"}, tBool, [fn](const Value&, A& a, CallContext&) {
                const std::string& s = S(a[0]);
                return Value{!s.empty() && fn((unsigned char)s[0]) != 0};
            }, doc));
        };
        test("IsDigit", [](int ch) { return std::isdigit(ch); }, "True for 0 to 9.");
        test("IsLetter", [](int ch) { return std::isalpha(ch); }, "True for a to z and A to Z.");
        test("IsLetterOrDigit", [](int ch) { return std::isalnum(ch); }, "True for a letter or a digit.");
        test("IsWhiteSpace", [](int ch) { return std::isspace(ch); }, "True for a space, tab or new line.");
        test("IsUpper", [](int ch) { return std::isupper(ch); }, "True for A to Z.");
        test("IsLower", [](int ch) { return std::islower(ch); }, "True for a to z.");
        test("IsPunctuation", [](int ch) { return std::ispunct(ch); }, "True for . , ! ? and the other punctuation marks.");
        t.staticMethods.push_back(Ctx::method("ToUpper", {tString}, {"c"}, tString, [](const Value&, A& a, CallContext&) { return Value{Upper(S(a[0]))}; }, "The letter as a capital."));
        t.staticMethods.push_back(Ctx::method("ToLower", {tString}, {"c"}, tString, [](const Value&, A& a, CallContext&) { return Value{Lower(S(a[0]))}; }, "The letter as a small letter."));
        pure(t);
        api.charType = add(std::move(t));
    }
    // ---- Vector2 ----
    auto V2 = [](const Value& v) { const SmallVal s = SV(v); return Vec2{s.x, s.y}; };
    auto MV2 = [](const Vec2& v) { return Value{Sv(SmallKind::Vector2, v.x, v.y)}; };
    {
        ApiType t; t.name = "Vector2"; t.isValueType = true; t.doc = "A 2D point or direction: x, y.";
        t.props.push_back(Ctx::ro("magnitude", tFloat, [V2](const Value& s, CallContext&) { return Value{V2(s).Magnitude()}; }, "The length."));
        t.props.push_back(Ctx::ro("sqrMagnitude", tFloat, [V2](const Value& s, CallContext&) { return Value{V2(s).SqrMagnitude()}; }, "The length squared (quicker to compare)."));
        t.props.push_back(Ctx::ro("normalized", tV2, [V2, MV2](const Value& s, CallContext&) { return MV2(V2(s).Normalized()); }, "The same direction with length 1."));
        auto k = [&](const char* n, Vec2 c, const char* doc) { t.staticProps.push_back(Ctx::ro(n, tV2, [c, MV2](const Value&, CallContext&) { return MV2(c); }, doc)); };
        k("zero", Vec2::Zero, "(0, 0)"); k("one", Vec2::One, "(1, 1)"); k("up", Vec2::Up, "(0, 1)"); k("down", Vec2::Down, "(0, -1)");
        k("left", Vec2::Left, "(-1, 0)"); k("right", Vec2::Right, "(1, 0)");
        auto f2 = [&](const char* n, Type ret, auto fn, const char* doc) {
            t.staticMethods.push_back(Ctx::method(n, {tV2, tV2}, {"a", "b"}, ret, fn, doc));
        };
        f2("Distance", tFloat, [V2](const Value&, A& a, CallContext&) { return Value{Vec2::Distance(V2(a[0]), V2(a[1]))}; }, "Distance between two points.");
        f2("Dot", tFloat, [V2](const Value&, A& a, CallContext&) { return Value{Vec2::Dot(V2(a[0]), V2(a[1]))}; }, "Dot product.");
        f2("Angle", tFloat, [V2](const Value&, A& a, CallContext&) { return Value{Vec2::Angle(V2(a[0]), V2(a[1]))}; }, "The angle between two directions, in degrees (0 to 180).");
        f2("SignedAngle", tFloat, [V2](const Value&, A& a, CallContext&) { return Value{Vec2::SignedAngle(V2(a[0]), V2(a[1]))}; }, "The angle from a to b in degrees, counter-clockwise positive.");
        f2("Scale", tV2, [V2, MV2](const Value&, A& a, CallContext&) { return MV2(Vec2::Scale(V2(a[0]), V2(a[1]))); }, "a and b multiplied part by part.");
        f2("Min", tV2, [V2, MV2](const Value&, A& a, CallContext&) { return MV2(Vec2::Min(V2(a[0]), V2(a[1]))); }, "The smaller of each part.");
        f2("Max", tV2, [V2, MV2](const Value&, A& a, CallContext&) { return MV2(Vec2::Max(V2(a[0]), V2(a[1]))); }, "The larger of each part.");
        f2("Reflect", tV2, [V2, MV2](const Value&, A& a, CallContext&) { return MV2(Vec2::Reflect(V2(a[0]), V2(a[1]))); }, "a bounced off a surface with normal b.");
        t.staticMethods.push_back(Ctx::method("Lerp", {tV2, tV2, tFloat}, {"a", "b", "t"}, tV2,
            [V2, MV2](const Value&, A& a, CallContext&) { return MV2(Vec2::Lerp(V2(a[0]), V2(a[1]), F(a[2]))); }, "Blend from a (t = 0) to b (t = 1)."));
        t.staticMethods.push_back(Ctx::method("LerpUnclamped", {tV2, tV2, tFloat}, {"a", "b", "t"}, tV2,
            [V2, MV2](const Value&, A& a, CallContext&) { return MV2(Vec2::LerpUnclamped(V2(a[0]), V2(a[1]), F(a[2]))); }, "Blend from a to b; t may go past 0 and 1."));
        t.staticMethods.push_back(Ctx::method("MoveTowards", {tV2, tV2, tFloat}, {"current", "target", "maxDistance"}, tV2,
            [V2, MV2](const Value&, A& a, CallContext&) { return MV2(Vec2::MoveTowards(V2(a[0]), V2(a[1]), F(a[2]))); }, "Step from current toward target, moving at most maxDistance."));
        t.staticMethods.push_back(Ctx::method("ClampMagnitude", {tV2, tFloat}, {"vector", "maxLength"}, tV2,
            [V2, MV2](const Value&, A& a, CallContext&) { return MV2(Vec2::ClampMagnitude(V2(a[0]), F(a[1]))); }, "The vector, made shorter if it is longer than maxLength."));
        t.staticMethods.push_back(Ctx::method("Perpendicular", {tV2}, {"direction"}, tV2,
            [V2, MV2](const Value&, A& a, CallContext&) { return MV2(Vec2::Perpendicular(V2(a[0]))); }, "The direction turned 90 degrees counter-clockwise."));
        ApiMethod sd = Ctx::method("SmoothDamp", {tV2, tV2, tV2, tFloat}, {"current", "target", "currentVelocity", "smoothTime"}, tV2,
            [V2, MV2](const Value&, A& a, CallContext& c) {
                Vec2 vel = V2(a[2]);
                const Vec2 r = Vec2::SmoothDamp(V2(a[0]), V2(a[1]), vel, F(a[3]), c.deltaTime);
                a[2] = MV2(vel);
                return MV2(r);
            }, "Move smoothly toward target over about smoothTime seconds; velocity is kept in currentVelocity (pass it with ref).");
        sd.refMask = 4;
        t.staticMethods.push_back(std::move(sd));
        pure(t);
        api.small[(int)SmallKind::Vector2] = add(std::move(t));
    }
    // ---- Quaternion ----
    auto Q = [](const Value& v) { const SmallVal s = SV(v); return Quat{s.x, s.y, s.z, s.w}; };
    auto MQ = [](const Quat& q) { return Value{Sv(SmallKind::Quaternion, q.x, q.y, q.z, q.w)}; };
    {
        ApiType t; t.name = "Quaternion"; t.isValueType = true; t.doc = "A rotation. Make one with Quaternion.Euler(x, y, z); q * v turns a Vector3.";
        t.props.push_back(Ctx::ro("eulerAngles", tVec, [Q](const Value& s, CallContext&) { return Value{Q(s).ToEuler()}; }, "The rotation as X / Y / Z angles in degrees."));
        t.props.push_back(Ctx::ro("normalized", tQ, [Q, MQ](const Value& s, CallContext&) { return MQ(Q(s).Normalized()); }, "The same rotation with length 1."));
        t.staticProps.push_back(Ctx::ro("identity", tQ, [MQ](const Value&, CallContext&) { return MQ(Quat::Identity); }, "No rotation."));
        auto sm = [&](const char* n, std::vector<Type> ps, std::vector<std::string> names, Type ret, auto fn, const char* doc) {
            t.staticMethods.push_back(Ctx::method(n, std::move(ps), std::move(names), ret, fn, doc));
        };
        sm("Euler", {tFloat, tFloat, tFloat}, {"x", "y", "z"}, tQ, [MQ](const Value&, A& a, CallContext&) { return MQ(Quat::Euler(F(a[0]), F(a[1]), F(a[2]))); },
           "A rotation of z degrees around Z, then x around X, then y around Y.");
        sm("Euler", {tVec}, {"euler"}, tQ, [MQ](const Value&, A& a, CallContext&) { return MQ(Quat::Euler(V(a[0]))); }, "A rotation from X / Y / Z angles in degrees.");
        sm("AngleAxis", {tFloat, tVec}, {"angle", "axis"}, tQ, [MQ](const Value&, A& a, CallContext&) { return MQ(Quat::AngleAxis(F(a[0]), V(a[1]))); },
           "A rotation of angle degrees around axis.");
        sm("LookRotation", {tVec}, {"forward"}, tQ, [MQ](const Value&, A& a, CallContext&) { return MQ(Quat::LookRotation(V(a[0]))); },
           "The rotation that faces forward (with up as near to world up as it can).");
        sm("LookRotation", {tVec, tVec}, {"forward", "upwards"}, tQ, [MQ](const Value&, A& a, CallContext&) { return MQ(Quat::LookRotation(V(a[0]), V(a[1]))); },
           "The rotation that faces forward with its top toward upwards.");
        sm("Slerp", {tQ, tQ, tFloat}, {"a", "b", "t"}, tQ, [Q, MQ](const Value&, A& a, CallContext&) { return MQ(Quat::Slerp(Q(a[0]), Q(a[1]), F(a[2]))); },
           "Turn from a (t = 0) to b (t = 1) at an even speed.");
        sm("Lerp", {tQ, tQ, tFloat}, {"a", "b", "t"}, tQ, [Q, MQ](const Value&, A& a, CallContext&) { return MQ(Quat::Lerp(Q(a[0]), Q(a[1]), F(a[2]))); },
           "Blend from a (t = 0) to b (t = 1); quicker than Slerp.");
        sm("Inverse", {tQ}, {"rotation"}, tQ, [Q, MQ](const Value&, A& a, CallContext&) { return MQ(Q(a[0]).Inverse()); }, "The rotation that undoes this one.");
        sm("Angle", {tQ, tQ}, {"a", "b"}, tFloat, [Q](const Value&, A& a, CallContext&) { return Value{Quat::Angle(Q(a[0]), Q(a[1]))}; }, "The angle between two rotations, in degrees.");
        sm("Dot", {tQ, tQ}, {"a", "b"}, tFloat, [Q](const Value&, A& a, CallContext&) { return Value{Quat::Dot(Q(a[0]), Q(a[1]))}; }, "Dot product of two rotations.");
        sm("RotateTowards", {tQ, tQ, tFloat}, {"from", "to", "maxDegreesDelta"}, tQ,
           [Q, MQ](const Value&, A& a, CallContext&) { return MQ(Quat::RotateTowards(Q(a[0]), Q(a[1]), F(a[2]))); }, "Turn from toward to by at most maxDegreesDelta.");
        sm("FromToRotation", {tVec, tVec}, {"fromDirection", "toDirection"}, tQ,
           [MQ](const Value&, A& a, CallContext&) { return MQ(Quat::FromToRotation(V(a[0]), V(a[1]))); }, "The rotation that turns fromDirection into toDirection.");
        pure(t);
        api.small[(int)SmallKind::Quaternion] = add(std::move(t));
    }
    // ---- Color ----
    auto Cl = [](const Value& v) { const SmallVal s = SV(v); return Color{s.x, s.y, s.z, s.w}; };
    auto MC = [](const Color& c) { return Value{Sv(SmallKind::Color, c.r, c.g, c.b, c.a)}; };
    {
        ApiType t; t.name = "Color"; t.isValueType = true; t.doc = "A colour: r, g, b and a (opacity), each from 0 to 1.";
        auto k = [&](const char* n, Color c, const char* doc) { t.staticProps.push_back(Ctx::ro(n, tC, [c, MC](const Value&, CallContext&) { return MC(c); }, doc)); };
        k("red", Color::Red, "Red (1, 0, 0, 1)."); k("green", Color::Green, "Green."); k("blue", Color::Blue, "Blue."); k("white", Color::White, "White.");
        k("black", Color::Black, "Black."); k("yellow", Color::Yellow, "Yellow."); k("cyan", Color::Cyan, "Cyan."); k("magenta", Color::Magenta, "Magenta.");
        k("clear", Color::Clear, "See-through (0, 0, 0, 0)."); k("gray", Color{0.5f, 0.5f, 0.5f, 1.0f}, "Middle grey (0.5, 0.5, 0.5, 1).");
        k("grey", Color{0.5f, 0.5f, 0.5f, 1.0f}, "Middle grey (0.5, 0.5, 0.5, 1).");
        t.staticMethods.push_back(Ctx::method("Lerp", {tC, tC, tFloat}, {"a", "b", "t"}, tC,
            [Cl, MC](const Value&, A& a, CallContext&) { return MC(Color::Lerp(Cl(a[0]), Cl(a[1]), F(a[2]))); }, "Blend from a (t = 0) to b (t = 1)."));
        t.props.push_back(Ctx::ro("grayscale", tFloat, [Cl](const Value& s, CallContext&) { return Value{Cl(s).Luminance()}; }, "How bright the colour looks, 0 to 1."));
        pure(t);
        api.small[(int)SmallKind::Color] = add(std::move(t));
    }
    // ---- Exception ----
    {
        ApiType t; t.name = "Exception"; t.isValueType = true;
        t.doc = "An error a script throws (throw new InvalidOperationException(\"...\")) or catches (catch (Exception e)).";
        t.props.push_back(Ctx::ro("Message", tString, [](const Value& s, CallContext&) {
            auto* o = std::get_if<ObjPtr>(&s);
            if (!o || !*o || (*o)->fields.empty()) return Value{std::string()};
            return Value{ValueToString((*o)->fields[0])};
        }, "What went wrong, as text."));
        api.exception = add(std::move(t));
    }
    (void)tVoid;
}

} // namespace engine_api

} // namespace okay::script
