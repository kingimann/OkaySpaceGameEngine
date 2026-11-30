// The OkayEngine script API: names and letter case, hooks, the removed-name checker, setting lines and the helpers
// every entry body uses (docs/scripting/okay_api.md). Written for this engine; no other engine's code or text.
#include "OkayApiInternal.hpp"
#include "okay/Core/Log.hpp"
#include "../Script/CheckerInternal.hpp"   // EditDistance for "did you mean"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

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

struct Tok { std::string text; std::size_t pos; int line, col; char kind; };   // kind: 'i' identifier chain, 'p' punctuation
} // namespace

std::vector<ScriptDiagnostic> FindRemovedApiUses(const std::string& src, const std::string& language) {
    const ApiCase c = ApiCaseFor(language);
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
            std::size_t k = i + 1;
            while (k < n && src[k] != ch) {
                if (src[k] == '\\') ++k;
                else if (src[k] == '\n') { ++line; lineStart = k + 1; if (ch != '`') break; }
                ++k;
            }
            i = k < n ? k + 1 : n;
            toks.push_back({"\"", i, line, 0, 's'});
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
            toks.push_back({chain, start, line, colAt(start), 'i'});
            continue;
        }
        if (std::isdigit((unsigned char)ch)) {
            while (i < n && (std::isalnum((unsigned char)src[i]) || src[i] == '.')) ++i;
            toks.push_back({"0", i, line, 0, 'n'});
            continue;
        }
        toks.push_back({std::string(1, ch), i, line, colAt(i), 'p'});
        ++i;
    }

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
