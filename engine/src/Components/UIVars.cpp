// UI variable access and the small condition language (okay/Components/UIVars.hpp).
#include "okay/Components/UIVars.hpp"
#include "okay/Components/ActionList.hpp"
#include "okay/Core/Prefs.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/VisualScript/VsVariables.hpp"
#include <cctype>
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

namespace okay {
namespace uivars {

std::string FormatNumber(float f) {
    if (std::fabs(f - (float)(long long)f) < 1e-4f && std::fabs(f) < 1e15f) return std::to_string((long long)f);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.3f", f);
    std::string s = buf;
    s.erase(s.find_last_not_of('0') + 1);
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}

namespace {

bool ParseNumber(const std::string& s, float& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    if (!end || end == s.c_str() || *end != '\0' || !std::isfinite(v)) return false;
    out = v;
    return true;
}

Value FromVs(const vs::VsValue& v) {
    Value r;
    r.found = true;
    if (v.IsNumber()) { r.isNumber = true; r.number = v.AsFloat(); r.text = FormatNumber(r.number); }
    else if (v.IsBool()) { r.isNumber = true; r.number = v.AsBool() ? 1.0f : 0.0f; r.text = v.AsBool() ? "true" : "false"; }
    else r.text = v.AsString();
    return r;
}

const vs::VarMap* SceneVars(const GameObject* go) {
    const Scene* s = go ? go->scene() : nullptr;
    return s ? &vs::SceneVariables(s) : nullptr;
}

} // namespace

Value Read(const GameObject* go, const std::string& name) {
    Value r;
    if (name.empty()) return r;
    if (const vs::VarMap* sv = SceneVars(go)) {
        auto it = sv->find(name);
        if (it != sv->end()) return FromVs(it->second);
    }
    {
        auto& gv = vs::GlobalVariables();
        auto it = gv.find(name);
        if (it != gv.end()) return FromVs(it->second);
    }
    {
        auto& sv = ActionList::StrVars();
        auto it = sv.find(name);
        if (it != sv.end()) { r.found = true; r.text = it->second; r.isNumber = ParseNumber(r.text, r.number); return r; }
    }
    {
        auto& v = ActionList::Vars();
        auto it = v.find(name);
        if (it != v.end()) { r.found = r.isNumber = true; r.number = it->second; r.text = FormatNumber(r.number); return r; }
    }
    if (Prefs::Has(name)) {
        r.found = true;
        r.text = Prefs::GetString(name, "");
        r.isNumber = ParseNumber(r.text, r.number);
    }
    return r;
}

bool ReadNumber(const GameObject* go, const std::string& name, float& out) {
    const Value v = Read(go, name);
    if (!v.found || !v.isNumber) return false;
    out = v.number;
    return true;
}

void WriteNumber(GameObject* go, const std::string& name, float v) {
    if (name.empty()) return;
    if (Scene* s = go ? go->scene() : nullptr) {
        auto& sv = vs::SceneVariables(s);
        auto it = sv.find(name);
        if (it != sv.end()) { it->second = vs::VsValue(v); return; }
    }
    {
        auto& gv = vs::GlobalVariables();
        auto it = gv.find(name);
        if (it != gv.end()) { it->second = vs::VsValue(v); return; }
    }
    ActionList::Vars()[name] = v;
    ActionList::StrVars().erase(name);   // a text variable of the same name would hide the number
}

void WriteText(GameObject* go, const std::string& name, const std::string& text) {
    (void)go;
    if (name.empty()) return;
    ActionList::StrVars()[name] = text;
}

std::string FillTemplate(const std::string& format, const std::map<std::string, std::string>& fields) {
    std::string out;
    out.reserve(format.size());
    for (std::size_t i = 0; i < format.size(); ++i) {
        const char c = format[i];
        if (c == '{') {
            if (i + 1 < format.size() && format[i + 1] == '{') { out += '{'; ++i; continue; }
            const std::size_t end = format.find('}', i + 1);
            if (end == std::string::npos) { out += c; continue; }
            std::string key = format.substr(i + 1, end - i - 1), fallback;
            const std::size_t bar = key.find('|');
            if (bar != std::string::npos) { fallback = key.substr(bar + 1); key.erase(bar); }
            auto it = fields.find(key);
            out += (it != fields.end() && !it->second.empty()) ? it->second : fallback;
            i = end;
        } else if (c == '}' && i + 1 < format.size() && format[i + 1] == '}') {
            out += '}'; ++i;
        } else out += c;
    }
    return out;
}

// ---- the condition language -----------------------------------------------------------------------------------------
namespace {

struct Tok { enum K { End, Num, Str, Name, Op, LP, RP, Comma } k = End; std::string s; float n = 0.0f; };

// A hand-written recursive-descent evaluator. Values are Value (found / number / text).
// Precedence, lowest first: || ; && ; ! ; comparisons ; + - ; * / % ; unary - ; a value, a (group) or a call f(a, b).
class Parser {
public:
    Parser(const std::string& s, const std::function<Value(const std::string&)>& lk, const CallFn* call = nullptr, bool strict = false)
        : m_src(s), m_lookup(lk), m_call(call), m_strict(strict) { Advance(); }
    Value RunValue(std::string* err) {
        const Value v = Or();
        if (m_error.empty() && m_tok.k != Tok::End) m_error = "unexpected text after the expression";
        if (err) *err = m_error;
        return v;
    }
    bool Run(std::string* err) { return Truthy(RunValue(err)); }
    static bool Truthy(const Value& v) {
        if (!v.found) return false;
        if (v.isNumber) return v.number != 0.0f;
        std::string t;
        for (char c : v.text) t += (char)std::tolower((unsigned char)c);
        return !(t.empty() || t == "0" || t == "false" || t == "no" || t == "off");
    }
private:
    std::string m_src;
    std::function<Value(const std::string&)> m_lookup;
    const CallFn* m_call = nullptr;
    bool m_strict = false;   ///< numbers wanted: a name nobody set, or text in arithmetic, is an error
    std::size_t m_pos = 0;
    Tok m_tok;
    std::string m_error;

    void Fail(const std::string& why) { if (m_error.empty()) m_error = why; }
    void Advance() {
        // Re-lex from m_pos each time (a tiny state machine; expressions are short).
        std::size_t i = m_pos;
        const std::string& s = m_src;
        while (i < s.size() && std::isspace((unsigned char)s[i])) ++i;
        Tok t;
        if (i >= s.size()) { m_pos = i; m_tok = t; return; }
        const char c = s[i];
        auto two = [&](const char* op) { return s.compare(i, 2, op) == 0; };
        if (c == '(') { t.k = Tok::LP; ++i; }
        else if (c == ')') { t.k = Tok::RP; ++i; }
        else if (c == ',') { t.k = Tok::Comma; ++i; }
        else if (c == '"' || c == '\'') {
            const char q = c; ++i;
            while (i < s.size() && s[i] != q) t.s += s[i++];
            if (i >= s.size()) Fail("a quote is not closed"); else ++i;
            t.k = Tok::Str;
        } else if (two("==") || two("!=") || two("<=") || two(">=") || two("&&") || two("||")) { t.k = Tok::Op; t.s = s.substr(i, 2); i += 2; }
        else if (c == '<' || c == '>' || c == '!' || c == '+' || c == '-' || c == '*' || c == '/' || c == '%') { t.k = Tok::Op; t.s = std::string(1, c); ++i; }
        else if (std::isdigit((unsigned char)c) || (c == '.' && i + 1 < s.size() && std::isdigit((unsigned char)s[i + 1]))) {
            char* end = nullptr;
            t.n = std::strtof(s.c_str() + i, &end);
            i = (std::size_t)(end - s.c_str());
            t.k = Tok::Num;
        } else if (std::isalpha((unsigned char)c) || c == '_') {
            while (i < s.size() && (std::isalnum((unsigned char)s[i]) || s[i] == '_' || s[i] == '.' || s[i] == ':')) t.s += s[i++];
            t.k = Tok::Name;
        } else { Fail(std::string("a character the expression language does not know: '") + c + "'"); ++i; t.k = Tok::End; m_pos = i; m_tok = t; return; }
        m_pos = i;
        m_tok = t;
    }
    static Value Num(float v) { Value r; r.found = r.isNumber = true; r.number = v; r.text = FormatNumber(v); return r; }
    bool IsOp(const char* op) const { return m_tok.k == Tok::Op && m_tok.s == op; }
    // A side of an arithmetic step: a number, or an error naming what it is instead.
    float Number(const Value& v, const char* op) {
        if (v.found && v.isNumber) return v.number;
        if (!v.found) Fail(std::string("a value is missing next to '") + op + "'");
        else Fail("'" + v.text + "' is text, not a number, next to '" + op + "'");
        return 0.0f;
    }
    Value Or() {
        Value l = And();
        while (IsOp("||")) { Advance(); Value r = And(); l = Num((Truthy(l) || Truthy(r)) ? 1.0f : 0.0f); }
        return l;
    }
    Value And() {
        Value l = Not();
        while (IsOp("&&")) { Advance(); Value r = Not(); l = Num((Truthy(l) && Truthy(r)) ? 1.0f : 0.0f); }
        return l;
    }
    Value Not() {
        if (IsOp("!")) { Advance(); return Num(Truthy(Not()) ? 0.0f : 1.0f); }
        return Compare();
    }
    Value Compare() {
        Value l = Add();
        if (m_tok.k == Tok::Op && (m_tok.s == "==" || m_tok.s == "!=" || m_tok.s == "<" || m_tok.s == ">" || m_tok.s == "<=" || m_tok.s == ">=")) {
            const std::string op = m_tok.s;
            Advance();
            Value r = Add();
            bool res = false;
            if (!l.found || !r.found) res = (op == "!=");   // a name nobody set equals nothing
            else if (l.isNumber && r.isNumber) {
                const float a = l.number, b = r.number;
                res = op == "==" ? a == b : op == "!=" ? a != b : op == "<" ? a < b : op == ">" ? a > b : op == "<=" ? a <= b : a >= b;
            } else {
                const int c = l.text.compare(r.text);
                res = op == "==" ? c == 0 : op == "!=" ? c != 0 : op == "<" ? c < 0 : op == ">" ? c > 0 : op == "<=" ? c <= 0 : c >= 0;
            }
            return Num(res ? 1.0f : 0.0f);
        }
        return l;
    }
    Value Add() {
        Value l = Mul();
        while (IsOp("+") || IsOp("-")) {
            const std::string op = m_tok.s;
            Advance();
            Value r = Mul();
            const float a = Number(l, op.c_str()), b = Number(r, op.c_str());
            l = Num(op == "+" ? a + b : a - b);
        }
        return l;
    }
    Value Mul() {
        Value l = Unary();
        while (IsOp("*") || IsOp("/") || IsOp("%")) {
            const std::string op = m_tok.s;
            Advance();
            Value r = Unary();
            const float a = Number(l, op.c_str()), b = Number(r, op.c_str());
            if ((op == "/" || op == "%") && b == 0.0f) { Fail("division by zero"); l = Num(0.0f); continue; }
            l = Num(op == "*" ? a * b : op == "/" ? a / b : std::fmod(a, b));
        }
        return l;
    }
    Value Unary() {
        if (IsOp("-")) { Advance(); Value v = Unary(); return Num(-Number(v, "-")); }
        if (IsOp("+")) { Advance(); return Unary(); }
        if (IsOp("!")) { Advance(); return Num(Truthy(Unary()) ? 0.0f : 1.0f); }
        return Operand();
    }
    // The functions every expression has (angles in degrees); `m_call` may add more (or answer these first).
    bool Builtin(const std::string& f, const std::vector<float>& a, float& out) {
        const std::size_t n = a.size();
        const float kDeg = 3.14159265358979f / 180.0f;
        auto want = [&](std::size_t k) { if (n != k) Fail(f + "() takes " + std::to_string(k) + " value" + (k == 1 ? "" : "s")); return n == k; };
        if (f == "min" || f == "max") {
            if (n == 0) { Fail(f + "() needs a value"); return true; }
            out = a[0];
            for (float x : a) out = f == "min" ? std::min(out, x) : std::max(out, x);
            return true;
        }
        if (f == "abs") { if (want(1)) out = std::fabs(a[0]); return true; }
        if (f == "floor") { if (want(1)) out = std::floor(a[0]); return true; }
        if (f == "ceil") { if (want(1)) out = std::ceil(a[0]); return true; }
        if (f == "round") { if (want(1)) out = std::round(a[0]); return true; }
        if (f == "sqrt") { if (want(1)) { if (a[0] < 0) Fail("sqrt() of a number below 0"); else out = std::sqrt(a[0]); } return true; }
        if (f == "sin") { if (want(1)) out = std::sin(a[0] * kDeg); return true; }
        if (f == "cos") { if (want(1)) out = std::cos(a[0] * kDeg); return true; }
        if (f == "tan") { if (want(1)) out = std::tan(a[0] * kDeg); return true; }
        if (f == "atan2") { if (want(2)) out = std::atan2(a[0], a[1]) / kDeg; return true; }
        if (f == "pow") { if (want(2)) out = std::pow(a[0], a[1]); return true; }
        if (f == "clamp") { if (want(3)) out = std::min(std::max(a[0], a[1]), a[2]); return true; }
        if (f == "lerp") { if (want(3)) out = a[0] + (a[1] - a[0]) * a[2]; return true; }
        if (f == "if") { if (want(3)) out = a[0] != 0.0f ? a[1] : a[2]; return true; }
        return false;
    }
    Value Call(const std::string& f) {
        Advance();   // the '('
        std::vector<float> args;
        if (m_tok.k != Tok::RP) {
            for (;;) {
                Value v = Or();
                args.push_back(Number(v, ","));
                if (m_tok.k == Tok::Comma) { Advance(); continue; }
                break;
            }
        }
        if (m_tok.k == Tok::RP) Advance(); else Fail("a ) is missing after " + f + "(");
        float out = 0.0f;
        std::string why;
        if (m_call && *m_call && (*m_call)(f, args, out, why)) { if (!why.empty()) Fail(why); return Num(out); }
        if (!why.empty()) { Fail(why); return Num(0.0f); }
        if (Builtin(f, args, out)) return Num(std::isfinite(out) ? out : 0.0f);
        Fail("there is no function '" + f + "'");
        return Num(0.0f);
    }
    Value Operand() {
        Value r;
        switch (m_tok.k) {
            case Tok::Num: r = Num(m_tok.n); Advance(); return r;
            case Tok::Str: r.found = true; r.text = m_tok.s; r.isNumber = ParseNumber(r.text, r.number); Advance(); return r;
            case Tok::Name: {
                const std::string name = m_tok.s;
                Advance();
                if (m_tok.k == Tok::LP) return Call(name);
                if (name == "true") return Num(1.0f);
                if (name == "false") return Num(0.0f);
                if (name == "pi") return Num(3.14159265358979f);
                r = m_lookup ? m_lookup(name) : Value();
                if (m_strict && !r.found) Fail("unknown name '" + name + "'");
                return r;
            }
            case Tok::LP: {
                Advance();
                r = Or();
                if (m_tok.k == Tok::RP) Advance(); else Fail("a ) is missing");
                return r;
            }
            case Tok::Op:
                Fail("a value was expected before '" + m_tok.s + "'"); Advance(); return r;
            default: Fail("the expression ends too early"); return r;
        }
    }
};

} // namespace

bool EvaluateWith(const std::function<Value(const std::string&)>& lookup, const std::string& condition, std::string* error) {
    if (condition.find_first_not_of(" \t\r\n") == std::string::npos) { if (error) error->clear(); return true; }   // no condition: always true
    Parser p(condition, lookup);
    std::string err;
    const bool v = p.Run(&err);
    if (error) *error = err;
    return err.empty() ? v : false;
}

bool EvaluateNumberWith(const std::function<Value(const std::string&)>& lookup, const std::string& expression, float& out,
                        std::string* error, const CallFn& call) {
    if (expression.find_first_not_of(" \t\r\n") == std::string::npos) { if (error) *error = "the expression is empty"; return false; }
    Parser p(expression, lookup, &call, true);
    std::string err;
    const Value v = p.RunValue(&err);
    if (err.empty() && !v.isNumber) err = "'" + v.text + "' is text, not a number";
    if (err.empty() && !std::isfinite(v.number)) err = "the result is not a real number";
    if (error) *error = err;
    if (!err.empty()) return false;
    out = v.number;
    return true;
}

Value EvaluateValueWith(const std::function<Value(const std::string&)>& lookup, const std::string& expression, std::string* error, const CallFn& call) {
    Parser p(expression, lookup, &call, true);
    std::string err;
    Value v = p.RunValue(&err);
    if (error) *error = err;
    return err.empty() ? v : Value();
}

bool Evaluate(const GameObject* go, const std::string& condition, std::string* error) {
    return EvaluateWith([go](const std::string& n) { return Read(go, n); }, condition, error);
}

} // namespace uivars
} // namespace okay
