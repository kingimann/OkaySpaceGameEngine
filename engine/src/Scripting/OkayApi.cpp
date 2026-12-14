// The OkayEngine script API: names and letter case, hooks, the removed-name checker, setting lines and the helpers
// every entry body uses (docs/scripting/okay_api.md). Written for this engine; no other engine's code or text.
#include "OkayApiInternal.hpp"
#include "okay/Core/Log.hpp"
#include "../Script/CheckerInternal.hpp"   // EditDistance for "did you mean"
#include "okay/Scene/PropertyRegistry.hpp"   // CheckOkayApiCalls: component types
#include "okay/Scripting/ScriptBindings.hpp"
#include <cstdio>
#include <map>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <unordered_set>
#include "okay/Core/StringUtil.hpp"

namespace okay {

// ---- letter case ----
std::string OkayApiCased(const std::string& snake, ApiCase c) {
    if (c == ApiCase::Snake) return snake;
    std::string out;
    bool up = c == ApiCase::Pascal;
    for (char ch : snake) {
        if (ch == '_') { up = true; continue; }
        out += up ? (char)std::toupper((unsigned char)ch) : ch;
        up = false;
    }
    return out;
}

std::string OkayApiName(const ScriptApiEntry& e, ApiCase c) {
    if (e.area.empty()) return "";
    const std::string member = OkayApiCased(e.apiName, c);
    return e.area == "Okay" ? "Okay." + member : "Okay." + e.area + "." + member;
}

ApiCase ApiCaseFor(const std::string& language) {
    if (language == "javascript" || language == "js") return ApiCase::Camel;
    if (language == "csharp" || language == "cs" || language == "okayscript-next") return ApiCase::Pascal;
    return ApiCase::Snake;
}

std::vector<const ScriptApiEntry*> OkayApiEntries() {
    std::vector<const ScriptApiEntry*> out;
    for (const ScriptApiEntry& e : ScriptApis())
        if (!e.area.empty()) out.push_back(&e);
    return out;
}

// ---- hooks ----
std::string OkayApiHookFor(const std::string& ev, ApiCase c) {
    std::string snake;
    for (std::size_t i = 0; i < ev.size(); ++i) {   // "OnEnable" -> "on_enable"
        const char ch = ev[i];
        if (std::isupper((unsigned char)ch)) {
            if (i > 0 && ev[i - 1] != '_') snake += '_';
            snake += (char)std::tolower((unsigned char)ch);
        } else snake += ch;
    }
    for (const OkayApiHook& h : OkayApiHooks())
        if (ev == h.event || snake == h.event) return OkayApiCased(h.hook, c);
    return ev;
}

bool IsOkayApiHook(const std::string& name, ApiCase c) {
    for (const OkayApiHook& h : OkayApiHooks())
        if (name == OkayApiCased(h.hook, c)) return true;
    return false;
}

// ---- removed names ----
namespace {
bool LanguageListed(const char* list, const std::string& language) {
    if (!list || !*list) return true;
    std::string l = list;
    std::size_t at = 0;
    while (at <= l.size()) {
        std::size_t comma = l.find(',', at);
        if (comma == std::string::npos) comma = l.size();
        if (l.compare(at, comma - at, language) == 0) return true;
        at = comma + 1;
    }
    return false;
}
// "Okay.Transform.move_by" in the language's case; any other text (an explanation) as it is.
std::string CasedUse(const std::string& use, ApiCase c) {
    if (use.compare(0, 5, "Okay.") == 0 && use.find(' ') == std::string::npos) {
        std::size_t dot = use.rfind('.');
        return use.substr(0, dot + 1) + OkayApiCased(use.substr(dot + 1), c);
    }
    if (use.compare(0, 3, "on_") == 0 && use.find(' ') == std::string::npos) return OkayApiCased(use, c);
    return use;
}
} // namespace

const OkayApiRemoved* FindRemovedApiName(const std::string& old, const std::string& kind, const std::string& language) {
    for (const OkayApiRemoved& r : OkayApiRemovedNames())
        if (old == r.old && kind == r.kind && LanguageListed(r.languages, language)) return &r;
    return nullptr;
}

std::string RemovedApiMessage(const std::string& oldName, const OkayApiRemoved& r, ApiCase c) {
    return "'" + oldName + "' is not part of the OkayEngine API; use '" + CasedUse(r.use, c) + "'";
}

namespace {
bool IdStart(char ch) { return std::isalpha((unsigned char)ch) || ch == '_' || ch == '$'; }
bool IdChar(char ch) { return std::isalnum((unsigned char)ch) || ch == '_' || ch == '$'; }

struct Tok { std::string text; std::size_t pos; int line, col; char kind; std::string str; };   // kind: 'i' identifier chain, 'p' punctuation, 's' text, 'n' number

// A script's source as tokens, for the API checks (any of our languages: comments //, /* */, -- and --[[ ]] are
// skipped; text in '', "" and `` becomes one 's' token holding its content; a dotted name is one 'i' token).
std::vector<Tok> ApiTokens(const std::string& src, const std::string& language) {
    const bool lua = language == "lua";
    std::vector<Tok> toks;
    int line = 1;
    std::size_t lineStart = 0;
    auto colAt = [&](std::size_t p) { return (int)(p - lineStart) + 1; };
    const std::size_t n = src.size();
    for (std::size_t i = 0; i < n;) {
        const char ch = src[i];
        if (ch == '\n') { ++line; lineStart = i + 1; ++i; continue; }
        if (std::isspace((unsigned char)ch)) { ++i; continue; }
        // comments
        const bool luaComment = lua && ch == '-' && i + 1 < n && src[i + 1] == '-';
        if (luaComment && i + 3 < n && src[i + 2] == '[' && src[i + 3] == '[') {
            std::size_t e = src.find("]]", i + 4);
            e = e == std::string::npos ? n : e + 2;
            for (std::size_t k = i; k < e; ++k) if (src[k] == '\n') { ++line; lineStart = k + 1; }
            i = e;
            continue;
        }
        if (luaComment || (!lua && ch == '/' && i + 1 < n && src[i + 1] == '/') || (ch == '#' && language == "okayscript-bare")) {
            while (i < n && src[i] != '\n') ++i;
            continue;
        }
        if (!lua && ch == '/' && i + 1 < n && src[i + 1] == '*') {
            std::size_t e = src.find("*/", i + 2);
            e = e == std::string::npos ? n : e + 2;
            for (std::size_t k = i; k < e; ++k) if (src[k] == '\n') { ++line; lineStart = k + 1; }
            i = e;
            continue;
        }
        // strings
        if (ch == '"' || ch == '\'' || ch == '`') {
            const int sLine = line, sCol = colAt(i);
            std::size_t k = i + 1;
            std::string content;
            while (k < n && src[k] != ch) {
                if (src[k] == '\\') { if (k + 1 < n) content += src[k + 1]; ++k; }
                else if (src[k] == '\n') { ++line; lineStart = k + 1; if (ch != '`') break; content += '\n'; }
                else content += src[k];
                ++k;
            }
            i = k < n ? k + 1 : n;
            toks.push_back({"\"", i, sLine, sCol, 's', std::move(content)});
            continue;
        }
        if (IdStart(ch)) {
            const std::size_t start = i;
            std::string chain;
            for (;;) {
                std::size_t s = i;
                while (i < n && IdChar(src[i])) ++i;
                chain += src.substr(s, i - s);
                if (i + 1 < n && src[i] == '.' && IdStart(src[i + 1])) { chain += '.'; ++i; continue; }
                break;
            }
            toks.push_back({chain, start, line, colAt(start), 'i', {}});
            continue;
        }
        if (std::isdigit((unsigned char)ch)) {
            while (i < n && (std::isalnum((unsigned char)src[i]) || src[i] == '.')) ++i;
            toks.push_back({"0", i, line, 0, 'n', {}});
            continue;
        }
        toks.push_back({std::string(1, ch), i, line, colAt(i), 'p', {}});
        ++i;
    }
    return toks;
}
} // namespace

std::vector<ScriptDiagnostic> FindRemovedApiUses(const std::string& src, const std::string& language) {
    const ApiCase c = ApiCaseFor(language);
    const std::vector<Tok> toks = ApiTokens(src, language);

    std::vector<ScriptDiagnostic> out;
    auto report = [&](const Tok& t, const std::string& name, const OkayApiRemoved& r) {
        ScriptDiagnostic d;
        d.line = t.line;
        d.column = t.col;
        d.severity = 0;
        d.message = RemovedApiMessage(name, r, c);
        out.push_back(std::move(d));
    };
    // Where a parenthesised list that starts at token `open` ends (the token after ')'), or npos.
    auto afterParens = [&](std::size_t open) -> std::size_t {
        int depth = 0;
        for (std::size_t k = open; k < toks.size(); ++k) {
            if (toks[k].kind != 'p') continue;
            if (toks[k].text == "(") ++depth;
            else if (toks[k].text == ")" && --depth == 0) return k + 1;
        }
        return std::string::npos;
    };
    static const char* const kDefWords[] = {"function", "void", "IEnumerator", "def", "func", "async", "fn"};
    for (std::size_t k = 0; k < toks.size(); ++k) {
        const Tok& t = toks[k];
        if (t.kind != 'i') continue;
        const Tok* prev = k > 0 ? &toks[k - 1] : nullptr;
        const bool afterDot = prev && prev->kind == 'p' && prev->text == "." && k > 1;
        // [Header("..")] / [Range(0, 1)]: an attribute right after '['.
        if (prev && prev->kind == 'p' && prev->text == "[") {
            if (const OkayApiRemoved* r = FindRemovedApiName(t.text, "attribute", language)) { report(t, t.text, *r); continue; }
        }
        // A hook defined as a function: `void Update()`, `function Script:Update(dt)`, `update(dt) {`, `Update() {`.
        std::string last = t.text.substr(t.text.rfind('.') == std::string::npos ? 0 : t.text.rfind('.') + 1);
        const bool luaMethod = prev && prev->kind == 'p' && prev->text == ":" && k > 1 && toks[k - 2].kind == 'i' &&
                               k > 2 && toks[k - 3].kind == 'i' && toks[k - 3].text == "function";
        bool defined = false;
        if (prev && prev->kind == 'i')
            for (const char* w : kDefWords) if (prev->text == w) defined = true;
        if (prev && prev->kind == 'i' && t.text.find('.') == std::string::npos && !defined) {
            // A type before the name: `public void Update`, `float Speed()`; `override void`, `private IEnumerator` too.
            static const char* const kTypes[] = {"int", "float", "bool", "string", "double", "var", "object"};
            for (const char* w : kTypes) if (prev->text == w && k + 1 < toks.size() && toks[k + 1].text == "(") defined = true;
        }
        if (luaMethod || (t.text.find('.') != std::string::npos && prev && prev->kind == 'i' && prev->text == "function")) defined = true;
        if (!defined && !afterDot && k + 1 < toks.size() && toks[k + 1].text == "(") {
            // name(...) { at the start of a line (OkayScript, JavaScript class methods)
            const bool lineStart = !prev || prev->line != t.line || (prev->kind == 'p' && (prev->text == "}" || prev->text == "{" || prev->text == ";"));
            if (lineStart) {
                std::size_t after = afterParens(k + 1);
                if (after != std::string::npos && after < toks.size() && toks[after].kind == 'p' && toks[after].text == "{") defined = true;
            }
        }
        if (defined) {
            if (const OkayApiRemoved* r = FindRemovedApiName(last, "hook", language)) { report(t, last, *r); continue; }
        }
        // A member of an object that copies the other engine (other.SetActive, door.GetComponent<T>): any segment after
        // the first of a dotted chain, or the whole token after a '.'.
        {
            bool reported = false;
            std::size_t from = afterDot ? 0 : t.text.find('.');
            while (!reported && from != std::string::npos) {
                const std::size_t s0 = afterDot && from == 0 ? 0 : from + 1;
                const std::size_t e0 = t.text.find('.', s0);
                const std::string seg = t.text.substr(s0, e0 == std::string::npos ? std::string::npos : e0 - s0);
                if (const OkayApiRemoved* r = FindRemovedApiName(seg, "member", language)) {
                    ScriptDiagnostic d;
                    d.line = t.line;
                    d.column = t.col + (int)s0;
                    d.message = RemovedApiMessage(seg, *r, c);
                    out.push_back(std::move(d));
                    reported = true;
                }
                from = e0;
                if (afterDot && s0 == 0 && e0 == std::string::npos) break;
            }
            if (reported) continue;
        }
        // A name used anywhere: Debug.Log, Mathf.Clamp, KeyCode.Space, GetComponent<T>, Instantiate(..).
        if (afterDot) continue;   // obj.Destroy: some other object's member, not ours to judge
        // The longest dotted prefix that is a removed name: "Input.GetKeyDown" before "Input".
        std::string name = t.text;
        for (;;) {
            if (const OkayApiRemoved* r = FindRemovedApiName(name, "name", language)) { report(t, name, *r); break; }
            const std::size_t dot = name.rfind('.');
            if (dot == std::string::npos) break;
            name.resize(dot);
        }
    }
    return out;
}

const char* OkayApiKindWord(ScriptApiType t, const char* listWord) {
    switch (t) {
        case ScriptApiType::Bool: return "boolean";
        case ScriptApiType::Int: return "whole number";
        case ScriptApiType::Float: return "number";
        case ScriptApiType::String: return "string";
        case ScriptApiType::Vector3: return "Vector3";
        case ScriptApiType::Object: return "object";
        case ScriptApiType::List: return listWord;
        case ScriptApiType::Any: return "any value";
        default: return "nothing";
    }
}

std::string OkayApiAreaSummary(const std::string& area, ApiCase c) {
    std::string fns;
    for (const ScriptApiEntry* e : OkayApiEntries())
        if (e->area == area) fns += (fns.empty() ? "" : ", ") + OkayApiCased(e->apiName, c);
    return "Okay." + area + ": " + fns;
}

std::string NearestApiName(const std::string& word, const std::vector<std::string>& names) {
    std::string best;
    int bestD = 3;
    for (const std::string& n : names) {
        const int d = script::checker_detail::EditDistance(word, n);
        if (d < bestD) { bestD = d; best = n; }
    }
    return best;
}

std::string OkayApiUnknownName(const std::string& first, const std::string& second, ApiCase c, bool& onSecond) {
    const auto& nearest = NearestApiName;
    std::vector<std::string> areas;
    for (const ScriptApiEntry* e : OkayApiEntries())
        if (e->area != "Okay" && std::find(areas.begin(), areas.end(), e->area) == areas.end()) areas.push_back(e->area);
    onSecond = false;
    if (std::find(areas.begin(), areas.end(), first) != areas.end()) {
        if (second.empty()) return "";
        std::vector<std::string> fns;
        for (const ScriptApiEntry* e : OkayApiEntries())
            if (e->area == first) fns.push_back(OkayApiCased(e->apiName, c));
        if (std::find(fns.begin(), fns.end(), second) != fns.end()) return "";
        onSecond = true;
        const std::string best = nearest(second, fns);
        return "'Okay." + first + "." + second + "' is not part of the OkayEngine API" +
               (best.empty() ? "" : "; did you mean 'Okay." + first + "." + best + "'?");
    }
    std::vector<std::string> roots = areas;
    for (const ScriptApiEntry* e : OkayApiEntries())
        if (e->area == "Okay") {
            roots.push_back(OkayApiCased(e->apiName, c));
            if (roots.back() == first) return "";
        }
    const std::string best = nearest(first, roots);
    return "'Okay." + first + "' is not part of the OkayEngine API" + (best.empty() ? "" : "; did you mean 'Okay." + best + "'?");
}

bool WarnApiCallOnce(std::set<std::string>& warnedAt, const ScriptApiEntry& e, int line, const std::string& objectName,
                     const std::string& spelled, const std::string& err) {
    if (!warnedAt.insert(e.area + "." + e.apiName + ":" + std::to_string(line)).second) return false;
    Log::Warning("Script on '", objectName, "', line ", line, ": ", spelled, ": ", err);
    return true;
}

bool RemovedApiNamesOk(const std::string& source, const std::string& language, std::string* error) {
    const std::vector<ScriptDiagnostic> uses = FindRemovedApiUses(source, language);
    if (uses.empty()) return true;
    if (error) {
        const ScriptDiagnostic& d = uses[0];
        *error = "line " + std::to_string(d.line) + (d.column > 0 ? ", column " + std::to_string(d.column) : std::string()) +
                 ": " + d.message;
        if (uses.size() > 1) *error += " (and " + std::to_string(uses.size() - 1) + " more)";
    }
    return false;
}

// ---- signatures and the static check of API calls ----
const char* OkayApiTypeWord(ScriptApiType t) {
    switch (t) {
        case ScriptApiType::Bool: return "bool";
        case ScriptApiType::Int: return "int";
        case ScriptApiType::Float: return "number";
        case ScriptApiType::String: return "text";
        case ScriptApiType::Vector3: return "vector";
        case ScriptApiType::Object: return "object";
        case ScriptApiType::List: return "list";
        case ScriptApiType::Any: return "any";
        default: return "none";
    }
}

namespace {
// A parameter's default as the description writes it ("self", "0", "\"\"", "true").
std::string DefaultWords(const ScriptApiParam& p) {
    if (okayapi::IsDefaultTarget(p.def)) return "self";
    switch (p.type) {
        case ScriptApiType::Bool: return p.def.AsBool() ? "true" : "false";
        case ScriptApiType::String: return "\"" + p.def.AsString() + "\"";
        case ScriptApiType::Int: case ScriptApiType::Float: {
            char b[32];
            std::snprintf(b, sizeof b, "%g", (double)p.def.AsFloat());
            return b;
        }
        case ScriptApiType::Vector3: { const Vec3 v = p.def.AsVec3(); return v.x == 0 && v.y == 0 && v.z == 0 ? "0" : "(" + std::to_string(v.x) + ", " + std::to_string(v.y) + ", " + std::to_string(v.z) + ")"; }
        default: return p.def.AsString().empty() ? "none" : p.def.AsString();
    }
}
} // namespace

std::string OkayApiSignature(const ScriptApiEntry& e, ApiCase c) {
    std::string s = OkayApiName(e, c) + "(";
    for (std::size_t i = 0; i < e.params.size(); ++i) {
        const ScriptApiParam& p = e.params[i];
        // parameters as a language names its own variables: snake_case, and camelCase in C# and JavaScript
        s += (i ? ", " : "") + OkayApiCased(p.name, c == ApiCase::Snake ? ApiCase::Snake : ApiCase::Camel) + ": " + OkayApiTypeWord(p.type);
        if (p.optional) s += " = " + DefaultWords(p);
    }
    return s + ") -> " + OkayApiTypeWord(e.ret);
}

const ScriptApiEntry* FindOkayApi(const std::string& full) {
    for (const ScriptApiEntry* e : OkayApiEntries())
        for (ApiCase c : {ApiCase::Snake, ApiCase::Pascal, ApiCase::Camel})
            if (OkayApiName(*e, c) == full) return e;
    return nullptr;
}

std::vector<ScriptDiagnostic> CheckOkayApiCalls(const std::string& src, const std::string& language, const std::vector<std::string>& builtins,
                                                std::vector<OkayApiCallUse>* uses) {
    const ApiCase c = ApiCaseFor(language);
    const std::vector<Tok> toks = ApiTokens(src, language);
    std::map<std::string, const ScriptApiEntry*> byName;
    for (const ScriptApiEntry* e : OkayApiEntries()) byName[OkayApiName(*e, c)] = e;
    std::vector<ScriptDiagnostic> out;
    auto problem = [&](int line, int col, std::string msg) {
        ScriptDiagnostic d;
        d.line = line;
        d.column = col;
        d.severity = 0;
        d.message = std::move(msg);
        out.push_back(std::move(d));
    };
    // The arguments of a call whose '(' is token `open`: how many, and each one that is a single text literal.
    auto countArgs = [&](std::size_t open, std::vector<std::string>& texts) {
        int depth = 0, args = 0, tokensInArg = 0;
        std::string lit;
        bool litOnly = false;
        auto endArg = [&] {
            if (tokensInArg == 0) return;
            texts.push_back(tokensInArg == 1 && litOnly ? lit : std::string());
            ++args;
            tokensInArg = 0;
            litOnly = false;
            lit.clear();
        };
        for (std::size_t k = open; k < toks.size(); ++k) {
            const Tok& t = toks[k];
            const bool opens = t.kind == 'p' && (t.text == "(" || t.text == "[" || t.text == "{");
            const bool closes = t.kind == 'p' && (t.text == ")" || t.text == "]" || t.text == "}");
            if (opens && depth++ == 0) continue;
            if (closes && --depth == 0) { endArg(); return args; }
            if (depth == 1 && t.kind == 'p' && t.text == ",") { endArg(); continue; }
            if (++tokensInArg == 1 && t.kind == 's') { litOnly = true; lit = t.str; }
        }
        endArg();
        return args;
    };
    for (std::size_t k = 0; k < toks.size(); ++k) {
        const Tok& t = toks[k];
        if (t.kind != 'i' || (t.text != "Okay" && t.text.compare(0, 5, "Okay.") != 0)) continue;
        if (k > 0 && toks[k - 1].kind == 'p' && (toks[k - 1].text == "." || toks[k - 1].text == ":")) continue;   // a member of something else
        std::vector<std::string> seg;
        for (std::size_t a = 0;;) {
            const std::size_t dot = t.text.find('.', a);
            seg.push_back(t.text.substr(a, dot == std::string::npos ? std::string::npos : dot - a));
            if (dot == std::string::npos) break;
            a = dot + 1;
        }
        if (seg.size() < 2) continue;   // `Okay` alone (passed around or stored)
        bool onSecond = false;
        std::string msg = OkayApiUnknownName(seg[1], seg.size() > 2 ? seg[2] : std::string(), c, onSecond);
        if (!msg.empty()) {
            // No near name: the area's calls, so the right one can be picked without another lookup.
            if (onSecond && msg.find("did you mean") == std::string::npos) msg += " " + OkayApiAreaSummary(seg[1], c);
            problem(t.line, onSecond ? t.col + 6 + (int)seg[1].size() : t.col + 5, msg);
            if (uses) uses->push_back({t.text, nullptr, t.line, t.col, -1, {}});
            continue;
        }
        std::string full = "Okay." + seg[1];
        auto it = byName.find(full);
        if (it == byName.end() && seg.size() > 2) it = byName.find(full += "." + seg[2]);
        if (it == byName.end()) continue;   // an area alone (Okay.Transform kept in a variable)
        const ScriptApiEntry& e = *it->second;
        OkayApiCallUse use{full, &e, t.line, t.col, -1, {}};
        if (k + 1 < toks.size() && toks[k + 1].kind == 'p' && toks[k + 1].text == "(") {
            use.args = countArgs(k + 1, use.texts);
            int least = 0, most = 0;
            for (const ScriptApiParam& p : e.params) {
                if (!p.optional) ++least;
                most += p.type == ScriptApiType::Vector3 ? 3 : 1;   // a vector may be given as three numbers
            }
            if (use.args < least)
                problem(t.line, t.col, full + " needs " + std::to_string(least) + " argument" + (least == 1 ? "" : "s") + ", but " +
                                           std::to_string(use.args) + " " + (use.args == 1 ? "is" : "are") + " given: " + OkayApiSignature(e, c));
            else if (use.args > most)
                problem(t.line, t.col, full + " takes at most " + std::to_string(e.params.size()) + " argument" + (e.params.size() == 1 ? "" : "s") +
                                           ", but " + std::to_string(use.args) + " are given: " + OkayApiSignature(e, c));
            // A component type written as text must be a type the engine has.
            const bool typeArg = e.area == "Objects" && (e.apiName == "component" || e.apiName == "has_component" || e.apiName == "add_component");
            const std::string type = use.Text(0);
            if (typeArg && !type.empty() && !PropertyRegistry::FindByName(type) && !scriptbind::FindClass(type)) {
                std::vector<std::string> types;
                for (const scriptbind::ClassBinding& b : scriptbind::AllClasses()) types.push_back(b.name);
                const std::string best = NearestApiName(type, types);
                problem(t.line, t.col, "There is no component type called '" + type + "'" + (best.empty() ? std::string() : "; did you mean '" + best + "'?"));
            }
        }
        if (uses) uses->push_back(std::move(use));
    }
    if (language != "okayscript") return out;

    // OkayScript: a plain call of a function that is defined nowhere. The names the script declares (functions, classes,
    // variables, parameters, loop variables, imports) and anything it assigns count as defined.
    static const char* const kDeclWords[] = {"function", "fn", "class", "struct", "enum", "var", "let", "const", "import", "for", "catch", "interface", "type", "async",
                                             "event", "emit", "await"};   // await: the language's task helpers (delay ...)
    static const char* const kKeywords[] = {"if", "while", "for", "switch", "match", "return", "catch", "function", "fn", "new", "typeof", "not",
                                            "and", "or", "await", "yield", "throw", "assert", "super", "this", "self", "print", "elif", "else"};
    std::set<std::string> declared(builtins.begin(), builtins.end());
    for (std::size_t k = 0; k < toks.size(); ++k) {
        const Tok& t = toks[k];
        if (t.kind != 'i') continue;
        const std::string first = t.text.substr(0, t.text.find('.'));
        const Tok* prev = k > 0 ? &toks[k - 1] : nullptr;
        bool decl = false;
        if (prev && prev->kind == 'i') for (const char* w : kDeclWords) if (prev->text == w) decl = true;
        if (k + 1 < toks.size() && toks[k + 1].kind == 'p' && (toks[k + 1].text == "=" || toks[k + 1].text == ":") &&
            !(k + 2 < toks.size() && toks[k + 2].text == "=")) decl = true;   // name = ..., name: Type (a parameter or field)
        if (k + 1 < toks.size() && toks[k + 1].kind == 'p' && (toks[k + 1].text == "," || toks[k + 1].text == ")")) {
            // a parameter list: `(a, b) =>`, `function f(a, b)`; harmless when it is a call's argument (it is then defined anyway)
            decl = true;
        }
        if (decl) declared.insert(first);
    }
    for (const ScriptApiEntry& e : ScriptApis()) {
        declared.insert(e.name);
        for (const std::string& a : e.aliases) declared.insert(a);
        if (!e.typedType.empty()) declared.insert(e.typedType.substr(0, e.typedType.find('.')));
    }
    for (std::size_t k = 0; k + 1 < toks.size(); ++k) {
        const Tok& t = toks[k];
        if (t.kind != 'i' || t.text.find('.') != std::string::npos) continue;
        if (!(toks[k + 1].kind == 'p' && toks[k + 1].text == "(")) continue;
        const Tok* prev = k > 0 ? &toks[k - 1] : nullptr;
        if (prev && prev->kind == 'p' && (prev->text == "." || prev->text == ":")) continue;
        bool skip = declared.count(t.text) > 0;
        for (const char* w : kKeywords) if (t.text == w) skip = true;
        if (prev && prev->kind == 'i') for (const char* w : kDeclWords) if (prev->text == w) skip = true;
        if (skip) continue;
        std::vector<std::string> names(declared.begin(), declared.end());
        const std::string best = NearestApiName(t.text, names);
        problem(t.line, t.col, "'" + t.text + "' is not defined: it is not in this script, not an OkayScript built-in and not an engine function" +
                                   (best.empty() ? std::string(" (api.functions lists them)") : "; did you mean '" + best + "'?"));
    }
    return out;
}

// ---- setting lines ----
ScriptSettingInfo ParseSettingLine(const std::string& rawLine) {
    ScriptSettingInfo s;
    std::size_t i = rawLine.find_first_not_of(" \t");
    if (i == std::string::npos) return s;
    if (rawLine.compare(i, 2, "//") == 0 || rawLine.compare(i, 2, "--") == 0) i += 2;
    else if (rawLine.compare(i, 1, "#") == 0) i += 1;
    else return s;
    i = rawLine.find_first_not_of(" \t", i);
    if (i == std::string::npos || rawLine.compare(i, 7, "setting") != 0) return s;
    i += 7;
    if (i < rawLine.size() && IdChar(rawLine[i])) return s;   // "settings ..." is a plain comment
    s.ok = true;
    const std::size_t n = rawLine.size();
    while (i < n) {
        while (i < n && std::isspace((unsigned char)rawLine[i])) ++i;
        std::size_t k = i;
        while (k < n && IdChar(rawLine[k])) ++k;
        const std::string key = rawLine.substr(i, k - i);
        if (key.empty() || k >= n || rawLine[k] != '=') break;
        ++k;
        std::string val;
        if (k < n && rawLine[k] == '"') {
            std::size_t e = rawLine.find('"', k + 1);
            if (e == std::string::npos) e = n;
            val = rawLine.substr(k + 1, e - k - 1);
            i = e < n ? e + 1 : n;
        } else {
            std::size_t e = k;
            while (e < n && !std::isspace((unsigned char)rawLine[e])) ++e;
            val = rawLine.substr(k, e - k);
            i = e;
        }
        if (key == "group") s.group = val;
        else if (key == "label") s.label = val;
        else if (key == "tip") s.tip = val;
        else if (key == "unit") s.unit = val;
        else if (key == "range") {
            const std::size_t dots = val.find("..");
            if (dots != std::string::npos) {
                char* e1 = nullptr;
                char* e2 = nullptr;
                const std::string a = val.substr(0, dots), b = val.substr(dots + 2);
                const float lo = std::strtof(a.c_str(), &e1), hi = std::strtof(b.c_str(), &e2);
                if (e1 && *e1 == '\0' && e2 && *e2 == '\0' && std::isfinite(lo) && std::isfinite(hi) && lo <= hi) {
                    s.hasRange = true;
                    s.low = lo;
                    s.high = hi;
                }
            }
        }
    }
    return s;
}

// ---- a script's settings (Object Settings) ----
namespace {

bool IsIdent(const std::string& t) {
    if (t.empty() || !(std::isalpha((unsigned char)t[0]) || t[0] == '_')) return false;
    for (char c : t) if (!IdChar(c)) return false;
    return true;
}

// One source line with its comments and quoted text blanked out (quotes kept, contents removed), so neither a `{` in a
// string nor a `// x = 1` comment is read as code. `inBlock` carries a `/* */` comment over lines.
std::string CodeOnly(const std::string& line, bool& inBlock) {
    std::string out;
    char quote = 0;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (inBlock) {
            if (c == '*' && i + 1 < line.size() && line[i + 1] == '/') { inBlock = false; ++i; }
            continue;
        }
        if (quote) {
            if (c == '\\') { ++i; continue; }
            if (c == quote) { quote = 0; out += c; }
            continue;
        }
        if (c == '"' || c == '\'') { quote = c; out += c; continue; }
        if (c == '/' && i + 1 < line.size() && line[i + 1] == '/') break;
        if (c == '#') break;
        if (c == '/' && i + 1 < line.size() && line[i + 1] == '*') { inBlock = true; ++i; continue; }
        out += c;
    }
    return out;
}

std::vector<std::string> SplitLines(const std::string& s) {
    std::vector<std::string> lines;
    std::string cur;
    for (char c : s) {
        if (c == '\n') { if (!cur.empty() && cur.back() == '\r') cur.pop_back(); lines.push_back(cur); cur.clear(); }
        else cur += c;
    }
    if (!cur.empty()) lines.push_back(cur);
    return lines;
}

// The setting line directly above line index `i` (blank lines between are allowed; any other line ends the search).
ScriptSettingInfo SettingAbove(const std::vector<std::string>& lines, std::size_t i) {
    while (i > 0) {
        --i;
        const std::string& l = lines[i];
        if (l.find_first_not_of(" \t") == std::string::npos) continue;
        return ParseSettingLine(l);
    }
    return {};
}

}  // namespace

std::vector<ScriptSettingDecl> OkayScriptSettings(const std::string& source) {
    static const std::unordered_set<std::string> kStatements = {
        "return", "if", "else", "while", "for", "switch", "case", "do", "break", "continue", "function", "class",
        "import", "module", "yield", "await", "new", "struct", "enum"};
    static const std::unordered_set<std::string> kModifiers = {"var", "let", "public", "export", "readonly", "unsafe"};
    static const std::unordered_set<std::string> kHidden = {"private", "static", "const", "internal"};
    std::vector<ScriptSettingDecl> out;
    std::unordered_set<std::string> seen;
    const std::vector<std::string> lines = SplitLines(source);
    bool inBlock = false;
    int depth = 0;
    std::vector<bool> classAt;   // per open brace: true when it opened a class body
    bool pendingClass = false;   // "class Foo" seen, its "{" not yet
    for (std::size_t li = 0; li < lines.size(); ++li) {
        const std::string code = CodeOnly(lines[li], inBlock);
        const int startDepth = depth;
        const bool inClass = startDepth == 1 && !classAt.empty() && classAt.back();
        // The declaration part: up to the first `{`, `(` or `;` that is not after `=`.
        if (startDepth == 0 || inClass) {
            std::string stmt = code;
            if (auto sc = stmt.find(';'); sc != std::string::npos) stmt = stmt.substr(0, sc);
            std::size_t eq = std::string::npos;
            for (std::size_t k = 0; k < stmt.size(); ++k) {
                if (stmt[k] != '=') continue;
                const char before = k > 0 ? stmt[k - 1] : ' ', after = k + 1 < stmt.size() ? stmt[k + 1] : ' ';
                if (after == '=' || std::strchr("=!<>+-*/%&|^", before)) { if (after == '=') ++k; continue; }
                eq = k;
                break;
            }
            const std::string lhs = eq == std::string::npos ? stmt : stmt.substr(0, eq);
            if (lhs.find_first_of("({}[.") == std::string::npos) {
                std::vector<std::string> toks;
                {
                    std::istringstream ls(lhs);
                    std::string t;
                    while (ls >> t) toks.push_back(t);
                }
                bool hidden = false, isPublic = false, statement = false, typed = true;
                for (const std::string& t : toks) {
                    if (kHidden.count(t)) hidden = true;
                    if (t == "public") isPublic = true;
                    if (kStatements.count(t)) statement = true;
                    if (!IsIdent(t) && t.back() != '>' && t.back() != ']') typed = false;
                }
                // `name = v` needs no keyword; a bare `name` (no `=`) is a declaration only with a keyword or a type.
                const bool declares = !toks.empty() && typed && !statement && !hidden && IsIdent(toks.back()) &&
                                      (eq != std::string::npos || toks.size() >= 2) && (!inClass || isPublic);
                if (declares && !seen.count(toks.back())) {
                    ScriptSettingDecl d;
                    d.name = toks.back();
                    for (std::size_t k = 0; k + 1 < toks.size(); ++k)
                        if (!kModifiers.count(toks[k])) d.type = toks[k];
                    if (eq != std::string::npos) {
                        std::string rhs = stmt.substr(eq + 1);
                        // the value as written in the original line (CodeOnly emptied its quotes)
                        const std::string& raw = lines[li];
                        const std::size_t req = raw.find('=', raw.find(d.name) == std::string::npos ? 0 : raw.find(d.name));
                        if (req != std::string::npos) {
                            std::string tail = raw.substr(req + 1);
                            // cut a trailing comment, keeping quoted text
                            std::string kept;
                            char q = 0;
                            for (std::size_t k = 0; k < tail.size(); ++k) {
                                const char c = tail[k];
                                if (q) { kept += c; if (c == '\\' && k + 1 < tail.size()) kept += tail[++k]; else if (c == q) q = 0; continue; }
                                if (c == '"' || c == '\'') { q = c; kept += c; continue; }
                                if (c == ';' || (c == '/' && k + 1 < tail.size() && (tail[k + 1] == '/' || tail[k + 1] == '*')) || c == '#') break;
                                kept += c;
                            }
                            rhs = kept;
                        }
                        d.defaultText = str::Trim(rhs);
                    }
                    d.line = (int)li + 1;
                    d.info = SettingAbove(lines, li);
                    seen.insert(d.name);
                    out.push_back(std::move(d));
                }
            }
        }
        // Braces: a `class` line's brace opens a class body.
        {
            std::istringstream ws(code);
            std::string w;
            while (ws >> w) if (w == "class") pendingClass = true;
        }
        for (char c : code) {
            if (c == '{') { classAt.push_back(pendingClass); pendingClass = false; ++depth; }
            else if (c == '}') { if (!classAt.empty()) classAt.pop_back(); if (depth > 0) --depth; }
        }
    }
    return out;
}

ScriptSettingInfo SettingLineFor(const std::string& source, const std::string& name) {
    if (!IsIdent(name)) return {};
    const std::vector<std::string> lines = SplitLines(source);
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const std::string& l = lines[i];
        std::size_t p = 0;
        while ((p = l.find(name, p)) != std::string::npos) {
            const bool startOk = p == 0 || !IdChar(l[p - 1]);
            const std::size_t e = p + name.size();
            const bool endOk = e >= l.size() || !IdChar(l[e]);
            if (startOk && endOk) {
                // a declaration: the name is followed (after spaces) by `=` (not `==`) or ends the code
                std::size_t k = l.find_first_not_of(" \t", e);
                const bool assign = k != std::string::npos && l[k] == '=' && (k + 1 >= l.size() || l[k + 1] != '=');
                const bool bare = k == std::string::npos || l[k] == ';';
                const std::string lead = str::Trim(l.substr(0, p));
                const bool notComment = lead.rfind("//", 0) != 0 && lead.rfind("--", 0) != 0 && lead.rfind("#", 0) != 0;
                if ((assign || bare) && notComment) return SettingAbove(lines, i);
            }
            p = e;
        }
    }
    return {};
}

namespace okayapi {

ScriptApiEntry Entry(const char* area, const char* name, std::vector<ScriptApiParam> params, T ret, ScriptApiFn fn,
                     bool pure, const char* doc, const char* engine) {
    ScriptApiEntry e;
    e.area = area;
    e.apiName = name;
    e.name = OkayApiName(e, ApiCase::Snake);
    e.typedType = e.area == "Okay" ? std::string("Okay") : "Okay." + e.area;
    e.typedName = OkayApiCased(name, ApiCase::Pascal);
    e.kind = ScriptApiKind::Function;
    int required = 0;
    for (const ScriptApiParam& p : params) if (!p.optional) ++required;
    e.typedMinParams = required;
    e.params = std::move(params);
    e.ret = ret;
    e.fn = std::move(fn);
    e.pure = pure;
    e.doc = doc;
    e.engineCall = engine;
    return e;
}

Scene* SceneOf(GameObject* self) { return self ? self->scene() : nullptr; }

Scene& NeedScene(GameObject* self) {
    Scene* s = SceneOf(self);
    if (!s) throw ScriptApiError("this needs a script running on an object in a scene");
    return *s;
}

GameObject* ObjectArg(GameObject* self, const V& v, GameObject* fallback) {
    if (IsDefaultTarget(v)) return fallback;
    if (v.IsObject()) return v.AsObjectId() ? GameObject::FromInstanceId(v.AsObjectId()) : nullptr;
    if (v.IsString()) {
        const std::string n = v.AsString();
        Scene* s = SceneOf(self);
        if (n.empty() || !s) return nullptr;
        if (GameObject* g = s->Find(n)) return g;
        return n.find('/') != std::string::npos ? s->FindByPath(n) : nullptr;
    }
    return nullptr;
}

GameObject* NeedObject(GameObject* self, const V& v, GameObject* fallback, const char* what) {
    GameObject* g = ObjectArg(self, v, fallback);
    if (g) return g;
    if (IsDefaultTarget(v)) throw ScriptApiError(std::string("there's no ") + what + " (this script has no object)");
    if (v.IsObject() && v.AsObjectId()) throw ScriptApiError(std::string("the ") + what + " was removed");
    if (v.IsString() && !v.AsString().empty()) throw ScriptApiError("there's no object called '" + v.AsString() + "'");
    throw ScriptApiError(std::string("the ") + what + " is none (no object)");
}

int IntArg(const V& v) {
    const float f = v.AsFloat();
    return std::isfinite(f) ? (int)f : 0;
}

Contact& CurrentContact() { static Contact c; return c; }

namespace { thread_local float t_scriptDelta = -1.0f; }
void SetScriptDelta(float dt) { t_scriptDelta = dt; }
float ScriptDelta() { return t_scriptDelta; }

} // namespace okayapi

void okayapi::SetContact(const Vec3& point, const Vec3& normal, float impactSpeed) {
    Contact& c = CurrentContact();
    c.point = point;
    c.normal = normal;
    c.speed = impactSpeed;
}

} // namespace okay
