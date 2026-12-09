// OkayBuilder (docs/design/okaybuilder.md 3, 7.5): the rule loader, the registry with the built-in rules, the capability names,
// the part table, and the setup format. A rule is data: reading one runs nothing, and every file has size limits. Written for
// this project from the design note.
#include "okay/VisualScript/Builder/OkayBuilder.hpp"
#include "okay/VisualScript/VsEditGraph.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <sstream>

namespace okay::vs::builder {

/// The rule files compiled into the engine (engine/CMakeLists.txt writes this table from engine/src/VisualScript/Builder/rules/).
struct EmbeddedRuleFile { const char* path; const char* text; };
const EmbeddedRuleFile* EmbeddedRuleFiles(int& count);

using qb_detail::Trim;
using qb_detail::Words;

namespace {

std::string Unq(const std::string& t) {
    std::string s;
    if (okay::vs::ParseQuoted(t, s)) return s;
    if (t.size() >= 2 && t.front() == '"' && t.back() == '"') return t.substr(1, t.size() - 2);
    return t;
}
bool IsIdent(const std::string& s) {
    if (s.empty() || !std::isalpha((unsigned char)s[0])) return false;
    for (char c : s) if (!std::isalnum((unsigned char)c) && c != '_') return false;
    return true;
}
/// An answer name may not look like a Quick block's numbered placeholder ({v0}, {kr1:0}, {p0.1} ...).
bool LooksNumbered(const std::string& s) {
    std::size_t i = 0;
    while (i < s.size() && i < 3 && std::isalpha((unsigned char)s[i])) ++i;
    return i < s.size() && std::isdigit((unsigned char)s[i]) && i <= 2;
}
bool IsCapName(const std::string& s) {
    if (s.empty() || s.size() > 64) return false;
    for (char c : s) if (!std::islower((unsigned char)c) && !std::isdigit((unsigned char)c) && c != '.' && c != '_') return false;
    return std::isalpha((unsigned char)s[0]);
}
bool IsRuleId(const std::string& s) {
    const std::size_t slash = s.find('/');
    if (slash == std::string::npos || slash == 0 || slash + 1 >= s.size() || s.find('/', slash + 1) != std::string::npos || s.size() > 96) return false;
    for (char c : s) if (!std::islower((unsigned char)c) && !std::isdigit((unsigned char)c) && c != '.' && c != '_' && c != '-' && c != '/') return false;
    return true;
}
bool IsKind(const std::string& k) {
    for (const char* x : {"Text", "Number", "Key", "Object", "Choice", "Colour", "Preset", "Name", "Bool", "Tag", "File", "Variable", "List"})
        if (k == x) return true;
    return false;
}
bool IsVarType(const std::string& t) {
    for (const char* x : {"Number", "Bool", "Text", "Vector3", "Color", "Object", "List"}) if (t == x) return true;
    return false;
}
bool IsScope(const std::string& s) { return s == "object" || s == "scene" || s == "global"; }
bool ToNum(const std::string& s, double& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    out = std::strtod(s.c_str(), &end);
    return end && *end == '\0' && std::isfinite(out);
}
bool AllDigits(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s) if (!std::isdigit((unsigned char)c)) return false;
    return true;
}
/// Blocks that change where the object is: a rule with one claims `moves:position`.
bool MovesObject(const std::string& t) {
    for (const char* x : {"MoveByXYZ", "MoveBy", "GlMoveToPosition", "GlMoveBackAndForth", "MoveTowards", "SetPosition", "Teleport",
                          "AddImpulse", "AddForce", "SetVelocity", "GlMoveForward", "GlMoveSideways", "GlMoveInCircle", "GlRiseAtSpeed",
                          "FollowPath", "Patrol", "TweenPosition", "GlHop", "GlJump"})
        if (t == x) return true;
    return false;
}
bool SendsEvent(const std::string& t) { return t == "SendEvent" || t == "BroadcastEvent" || t == "OnEvent"; }

/// The `{...}` names in a text.
std::vector<std::string> Placeholders(const std::string& s) {
    std::vector<std::string> out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '{') continue;
        const std::size_t e = s.find('}', i);
        if (e == std::string::npos) break;
        out.push_back(s.substr(i + 1, e - i - 1));
        i = e;
    }
    return out;
}

struct Names {
    std::map<std::string, std::string> labels;
    std::vector<Problem> problems;
    bool loaded = false;
};
Names& NameStore() { static Names n; return n; }

struct Registry {
    std::map<std::string, Rule> rules;
    std::vector<Problem> builtInProblems;
    bool builtIns = false;
};
Registry& Store() { static Registry r; return r; }

void LoadNamesText(const std::string& text, const std::string& file) {
    Names& n = NameStore();
    std::istringstream in(text);
    std::string l;
    int line = 0;
    bool head = false;
    while (std::getline(in, l)) {
        ++line;
        if (!l.empty() && l.back() == '\r') l.pop_back();
        const std::vector<std::string> t = okay::vs::TokenizeLine(l);
        if (t.empty()) continue;
        if (!head) {
            head = true;
            if (t.size() != 3 || t[0] != "okaybuilder" || t[1] != "1" || t[2] != "names")
                n.problems.push_back({"rule.load", "the first line must be: okaybuilder 1 names", "", file + ":" + std::to_string(line)});
            continue;
        }
        if (t[0] != "name" || t.size() < 3 || !IsCapName(t[1])) {
            n.problems.push_back({"rule.load", "write: name <capability> \"<plain label>\" \"<meaning>\"", "", file + ":" + std::to_string(line)});
            continue;
        }
        n.labels[t[1]] = Unq(t[2]);
    }
}

void EnsureBuiltIns() {
    Registry& r = Store();
    if (r.builtIns) return;
    r.builtIns = true;
    int count = 0;
    const EmbeddedRuleFile* files = EmbeddedRuleFiles(count);
    // The names first: every rule's capabilities are checked against them.
    for (int i = 0; i < count; ++i) {
        const std::string path = files[i].path;
        if (path.size() >= 14 && path.compare(path.size() - 14, 14, "names.okayrule") == 0) LoadNamesText(files[i].text, path);
    }
    NameStore().loaded = true;
    for (const Problem& p : NameStore().problems) r.builtInProblems.push_back(p);
    for (int i = 0; i < count; ++i) {
        const std::string path = files[i].path;
        if (path.size() >= 14 && path.compare(path.size() - 14, 14, "names.okayrule") == 0) continue;
        std::vector<Problem> ps;
        Rule rule;
        if (!LoadRule(files[i].text, "okay.core", path, rule, ps) || r.rules.count(rule.id)) {
            if (ps.empty()) ps.push_back({"rule.load", "the rule id '" + rule.id + "' is used twice", "", path});
            for (const Problem& p : ps) r.builtInProblems.push_back(p);
            continue;
        }
        r.rules[rule.id] = std::move(rule);
    }
}

} // namespace

const Question* Rule::Find(const std::string& name) const {
    for (const Question& q : asks) if (q.name == name) return &q;
    return nullptr;
}

bool IsKnownPart(const std::string& part) {
    for (const char* x : {"Trigger", "Solid", "Rigidbody", "Text", "Bar", "Audio", "Particles", "Health"}) if (part == x) return true;
    return false;
}
bool PartsClash(const std::string& a, const std::string& b) {
    return (a == "Trigger" && b == "Solid") || (a == "Solid" && b == "Trigger");
}
bool IsBannedBlock(const std::string& type) {
    for (const char* x : {"RunSnippet", "CallMethod", "GetProperty", "SetProperty", "SendMessage", "Broadcast"}) if (type == x) return true;
    return type.compare(0, 3, "Fn.") == 0 || okay::vs::FindQuickBlock(type) != nullptr;
}

const std::map<std::string, std::string>& CapabilityNames() { EnsureBuiltIns(); return NameStore().labels; }
const std::map<std::string, Rule>& Rules() { EnsureBuiltIns(); return Store().rules; }
const Rule* FindRule(const std::string& id) {
    const auto& all = Rules();
    auto it = all.find(id);
    return it == all.end() ? nullptr : &it->second;
}
const std::vector<Problem>& BuiltInProblems() { EnsureBuiltIns(); return Store().builtInProblems; }

bool RegisterRuleText(const std::string& text, const std::string& owner, const std::string& file, std::vector<Problem>* problems) {
    EnsureBuiltIns();
    Registry& r = Store();
    std::vector<Problem> ps;
    Rule rule;
    bool ok = LoadRule(text, owner, file, rule, ps);
    if (ok && r.rules.count(rule.id)) { ps.push_back({"rule.load", "there is already a rule '" + rule.id + "'", "", file}); ok = false; }
    if (ok && (int)r.rules.size() >= kMaxRules) { ps.push_back({"rule.load", "too many rules", "", file}); ok = false; }
    if (problems) *problems = ps;
    if (!ok) return false;
    r.rules[rule.id] = std::move(rule);
    return true;
}

// ---- Answers (used by the loader for defaults and by the resolver)
bool CheckAnswer(const Question& q, const std::string& value, std::string& normalized, std::string& why) {
    normalized = value;
    if (value.size() > kMaxAnswerBytes) { why = "the answer to '" + q.name + "' is too long"; return false; }
    if (value.find('\n') != std::string::npos || value.find('\r') != std::string::npos) { why = "the answer to '" + q.name + "' has a line break"; return false; }
    const std::string& k = q.kind;
    if (k == "Number") {
        double d = 0;
        if (!ToNum(Trim(value), d)) { why = "'" + q.name + "' needs a number, not '" + value + "'"; return false; }
        if ((q.hasMin && d < q.min) || (q.hasMax && d > q.max)) {
            std::ostringstream o; o << "'" << q.name << "' must be between " << q.min << " and " << q.max;
            why = o.str();
            return false;
        }
        normalized = okay::vs::QbNormalize(okay::vs::QbKind::Number, Trim(value));
        return true;
    }
    if (k == "Bool") {
        const std::string v = Trim(value);
        if (v == "yes" || v == "true" || v == "1") { normalized = "yes"; return true; }
        if (v == "no" || v == "false" || v == "0") { normalized = "no"; return true; }
        why = "'" + q.name + "' is yes or no";
        return false;
    }
    if (k == "Choice" || k == "Preset") {
        for (const auto& c : okay::vs::QbChoices(q.choices.c_str())) if (c.second == value) return true;
        why = "'" + value + "' is not one of the choices for '" + q.name + "'";
        return false;
    }
    if (k == "Key") {
        if (!okay::vs::QbValidate(okay::vs::QbKind::Key, value)) { why = "'" + value + "' is not a key name"; return false; }
        normalized = okay::vs::QbNormalize(okay::vs::QbKind::Key, value);
        return true;
    }
    if (k == "Colour") {
        if (!okay::vs::QbValidate(okay::vs::QbKind::Colour, value)) { why = "'" + value + "' is not a colour (#rrggbb)"; return false; }
        normalized = okay::vs::QbNormalize(okay::vs::QbKind::Colour, value);
        return true;
    }
    if (k == "File") {
        const std::string v = Trim(value);
        if (v.empty() || v[0] == '/' || v[0] == '\\' || v.find(':') != std::string::npos || v.find("..") != std::string::npos || v.find('\\') != std::string::npos) {
            why = "'" + q.name + "' must be a file inside the project, written like Assets/coin.okayprefab";
            return false;
        }
        normalized = v;
        return true;
    }
    if (k == "List") {
        if ((int)ListItems(value).size() > kMaxRepeatItems) { why = "'" + q.name + "' has more than " + std::to_string(kMaxRepeatItems) + " items"; return false; }
        return true;
    }
    if (k == "Tag" || k == "Object" || k == "Name" || k == "Variable") {
        if (Trim(value).empty() || value.find('"') != std::string::npos) { why = "'" + q.name + "' needs a name"; return false; }
        normalized = Trim(value);
        return true;
    }
    return true;   // Text
}

namespace {

/// A condition's names must be questions of this rule, `<capability>.<answer>`, or `has` / `object has` forms.
bool CheckCondition(const std::string& cond, const Rule& r, const std::set<std::string>& extra, std::string& why) {
    std::string c = " " + cond + " ";
    std::vector<std::string> terms;
    for (const char* sep : {" or ", " and "}) {
        std::string out;
        std::size_t at = 0;
        for (;;) {
            const std::size_t p = c.find(sep, at);
            if (p == std::string::npos) { out += c.substr(at); break; }
            out += c.substr(at, p - at) + "\x01";
            at = p + std::string(sep).size() - 1;
        }
        c = out;
    }
    std::string cur;
    for (char ch : c + "\x01") { if (ch == '\x01') { terms.push_back(Trim(cur)); cur.clear(); } else cur += ch; }
    for (const std::string& t : terms) {
        if (t.empty()) { why = "an empty part in the condition '" + cond + "'"; return false; }
        if (t.compare(0, 11, "object has ") == 0) {
            if (!IsKnownPart(Trim(t.substr(11)))) { why = "'" + Trim(t.substr(11)) + "' is not a part"; return false; }
            continue;
        }
        if (t.compare(0, 4, "has ") == 0) {
            if (!CapabilityNames().count(Trim(t.substr(4)))) { why = "'" + Trim(t.substr(4)) + "' is not a capability name"; return false; }
            continue;
        }
        std::size_t p = std::string::npos;
        for (const char* op : {">=", "<=", "==", "!=", ">", "<"}) if ((p = t.find(op)) != std::string::npos) break;
        if (p == std::string::npos) { why = "'" + t + "' is not a condition (name==value, has <capability>, object has <Part>)"; return false; }
        const std::string lhs = Trim(t.substr(0, p));
        if (r.Find(lhs) || extra.count(lhs)) continue;
        const std::size_t dot = lhs.rfind('.');
        if (dot != std::string::npos && CapabilityNames().count(lhs.substr(0, dot))) continue;
        why = "the condition '" + cond + "' reads '" + lhs + "', which is not a question";
        return false;
    }
    return true;
}

/// Everything after the keyword `word` up to the keyword `stop` (both as whole tokens), joined with spaces.
std::string JoinFrom(const std::vector<std::string>& t, std::size_t from, const char* stop = nullptr, std::size_t* stopAt = nullptr) {
    std::string s;
    std::size_t i = from;
    for (; i < t.size(); ++i) {
        if (stop && t[i] == stop) break;
        s += (s.empty() ? "" : " ") + Unq(t[i]);
    }
    if (stopAt) *stopAt = i;
    return s;
}

} // namespace

bool LoadRule(const std::string& text, const std::string& owner, const std::string& file, Rule& r, std::vector<Problem>& problems) {
    r = Rule{};
    r.owner = owner;
    r.file = file;
    const std::size_t before = problems.size();
    auto fail = [&](int line, const std::string& why) {
        problems.push_back({"rule.load", why, "", file + (line > 0 ? ":" + std::to_string(line) : std::string())});
        return false;
    };
    if (text.size() > kMaxRuleBytes) return fail(0, "the rule file is larger than " + std::to_string(kMaxRuleBytes / 1024) + " KB");
    std::vector<std::string> lines;
    {
        std::istringstream in(text);
        std::string l;
        while (std::getline(in, l)) {
            if (!l.empty() && l.back() == '\r') l.pop_back();
            if (l.size() > kMaxLineBytes) return fail((int)lines.size() + 1, "a line is longer than " + std::to_string(kMaxLineBytes) + " characters");
            lines.push_back(l);
            if ((int)lines.size() > kMaxRuleLines) return fail((int)lines.size(), "the rule has more than " + std::to_string(kMaxRuleLines) + " lines");
        }
    }
    // ---- Read the lines
    bool head = false;
    std::vector<std::pair<int, std::string>> bodyLines;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const int ln = (int)i + 1;
        const std::vector<std::string> t = okay::vs::TokenizeLine(lines[i]);
        if (t.empty()) continue;
        if (!head) {
            head = true;
            if (t.size() != 3 || t[0] != "okaybuilder" || t[1] != "1" || t[2] != "rule") return fail(ln, "the first line must be: okaybuilder 1 rule");
            continue;
        }
        const std::string& k = t[0];
        auto need = [&](std::size_t n, const char* form) { if (t.size() < n) { fail(ln, std::string("write: ") + form); return false; } return true; };
        if (k == "id") { if (need(2, "id <pack>/<name>")) r.id = t[1]; }
        else if (k == "version") { if (need(2, "version <n>")) r.version = std::atoi(t[1].c_str()); }
        else if (k == "title") { if (need(2, "title \"<words>\"")) r.title = Unq(t[1]); }
        else if (k == "says") { if (need(2, "says \"<one sentence>\"")) r.says = Unq(t[1]); }
        else if (k == "topic") { if (need(2, "topic \"<heading>\"")) r.topic = Unq(t[1]); }
        else if (k == "order") { if (need(2, "order <n>")) r.order = std::atoi(t[1].c_str()); }
        else if (k == "ask") {
            if (!need(5, "ask <name> <Kind> <default> \"<question>\" [choices \"...\"] [min n] [max n] [when ...] [default from ...]")) continue;
            Question q;
            q.name = t[1]; q.kind = t[2]; q.def = Unq(t[3]); q.text = Unq(t[4]); q.line = ln;
            for (std::size_t j = 5; j < t.size(); ++j) {
                if (t[j] == "choices" && j + 1 < t.size()) q.choices = Unq(t[++j]);
                else if (t[j] == "min" && j + 1 < t.size()) { q.hasMin = ToNum(t[++j], q.min); if (!q.hasMin) fail(ln, "min needs a number"); }
                else if (t[j] == "max" && j + 1 < t.size()) { q.hasMax = ToNum(t[++j], q.max); if (!q.hasMax) fail(ln, "max needs a number"); }
                else if (t[j] == "when") { std::size_t stop = 0; q.when = JoinFrom(t, j + 1, "default", &stop); j = stop - 1; }
                else if (t[j] == "default" && j + 2 < t.size() && t[j + 1] == "from") { q.defaultFrom = t[j + 2]; j += 2; }
                else fail(ln, "'" + t[j] + "' is not part of an ask line");
            }
            r.asks.push_back(q);
        }
        else if (k == "provides") { if (need(2, "provides <capability>")) r.provides.push_back(t[1]); }
        else if (k == "requires") {
            if (!need(2, "requires <capability> [auto <rule id>]")) continue;
            Requirement q{t[1], ""};
            if (t.size() >= 4 && t[2] == "auto") q.autoRule = t[3];
            else if (t.size() != 2) { fail(ln, "write: requires <capability> [auto <rule id>]"); continue; }
            r.requirements.push_back(q);
        }
        else if (k == "after") { if (need(2, "after <capability>")) r.after.push_back(t[1]); }
        else if (k == "before") { if (need(2, "before <capability>")) r.before.push_back(t[1]); }
        else if (k == "slot") {
            if (!need(4, "slot <capability> = var|function|event ...") || t[2] != "=") { if (t.size() >= 4) fail(ln, "write: slot <capability> = ..."); continue; }
            Slot s; s.cap = t[1]; s.what = t[3];
            if (s.what == "var") {
                if (t.size() != 9 || t[7] != "default") { fail(ln, "write: slot <capability> = var <scope> <Type> <name> default <value>"); continue; }
                s.scope = t[4]; s.type = t[5]; s.name = t[6]; s.def = Unq(t[8]);
            } else if (s.what == "function") {
                s.signature = JoinFrom(t, 4);
                s.name = okay::vs::FunctionNameOf(s.signature);
            } else if (s.what == "event") {
                if (t.size() != 5) { fail(ln, "write: slot <capability> = event <name>"); continue; }
                s.name = t[4];
            } else { fail(ln, "a slot is a var, a function or an event"); continue; }
            r.slots.push_back(s);
        }
        else if (k == "var") {
            if (t.size() != 6) { fail(ln, "write: var <local> <Type> <scope> <default> \"<plain name>\""); continue; }
            r.vars.push_back({t[1], t[2], t[3], Unq(t[4]), Unq(t[5])});
        }
        else if (k == "part") {
            if (!need(2, "part <Part> [when ...]")) continue;
            CondText c{t[1], ""};
            if (t.size() > 2) { if (t[2] != "when") { fail(ln, "write: part <Part> [when ...]"); continue; } c.when = JoinFrom(t, 3); }
            r.parts.push_back(c);
        }
        else if (k == "needs") { if (t.size() == 3 && t[1] == "other") r.needsOther.push_back(t[2]); else fail(ln, "write: needs other <Part>"); }
        else if (k == "claims") {
            if (!need(2, "claims <resource> [when ...]")) continue;
            CondText c{t[1], ""};
            if (t.size() > 2) { if (t[2] != "when") { fail(ln, "write: claims <resource> [when ...]"); continue; } c.when = JoinFrom(t, 3); }
            r.claims.push_back(c);
        }
        else if (k == "conflicts") { if (t.size() == 3) r.conflicts.push_back({t[1], Unq(t[2])}); else fail(ln, "write: conflicts <rule id or capability> \"<plain reason>\""); }
        else if (k == "graph") {
            if (r.hasBody) { fail(ln, "a rule has one graph"); continue; }
            r.hasBody = true;
            r.bodyLine = ln + 1;
            std::size_t j = i + 1;
            for (; j < lines.size() && Trim(lines[j]) != "end"; ++j) bodyLines.push_back({(int)j + 1, lines[j]});
            if (j >= lines.size()) return fail(ln, "graph with no end");
            i = j;
        }
        else if (k == "scenario") {
            std::string s = lines[i] + "\n";
            std::size_t j = i + 1;
            for (; j < lines.size() && Trim(lines[j]) != "end"; ++j) s += lines[j] + "\n";
            if (j >= lines.size()) return fail(ln, "scenario with no end");
            r.scenarios.push_back(s + "end\n");
            i = j;
        }
        else fail(ln, "'" + k + "' is not a rule line");
    }
    if (!head) return fail(0, "the file is empty");
    // ---- Check the header
    if (!IsRuleId(r.id)) fail(0, "the rule needs an id like okay.core/pickup.score (lower case, one /)");
    else if (r.id.compare(0, owner.size() + 1, owner + "/") != 0) fail(0, "a rule of '" + owner + "' must have an id starting '" + owner + "/'");
    if (r.version < 1) fail(0, "the rule needs a version of 1 or more");
    if (r.title.empty() || r.says.empty() || r.topic.empty()) fail(0, "the rule needs a title, a says sentence and a topic");
    const auto& caps = CapabilityNames();
    auto capKnown = [&](const std::string& c, int ln) { if (!caps.count(c)) fail(ln, "'" + c + "' is not in the capability names (names.okayrule)"); };
    for (const std::string& c : r.provides) capKnown(c, 0);
    for (const std::string& c : r.after) capKnown(c, 0);
    for (const std::string& c : r.before) capKnown(c, 0);
    for (const Requirement& q : r.requirements) { capKnown(q.cap, 0); if (!q.autoRule.empty() && !IsRuleId(q.autoRule)) fail(0, "'" + q.autoRule + "' is not a rule id"); }
    std::set<std::string> qnames;
    for (const Question& q : r.asks) {
        if (!IsIdent(q.name) || LooksNumbered(q.name) || q.name.size() > 40) fail(q.line, "'" + q.name + "' is not a question name (a word like points or jumpKey)");
        if (!qnames.insert(q.name).second) fail(q.line, "two questions are called '" + q.name + "'");
        if (!IsKind(q.kind)) { fail(q.line, "'" + q.kind + "' is not a question kind"); continue; }
        if ((q.kind == "Choice" || q.kind == "Preset") && q.choices.empty()) fail(q.line, "a Choice question needs choices \"Label~value|...\"");
        std::string norm, why;
        if (!CheckAnswer(q, q.def, norm, why)) fail(q.line, "the default does not fit: " + why);
        if (!q.defaultFrom.empty()) {
            const std::size_t dot = q.defaultFrom.rfind('.');
            if (!caps.count(q.defaultFrom) && (dot == std::string::npos || !caps.count(q.defaultFrom.substr(0, dot))))
                fail(q.line, "default from '" + q.defaultFrom + "' does not name a capability");
        }
    }
    for (const Question& q : r.asks) {
        std::string why;
        if (!q.when.empty() && !CheckCondition(q.when, r, {}, why)) fail(q.line, why);
    }
    std::set<std::string> provided(r.provides.begin(), r.provides.end()), named = provided;
    for (const Requirement& q : r.requirements) named.insert(q.cap);
    std::map<std::string, const Slot*> slotOf;
    for (const Slot& s : r.slots) {
        if (!provided.count(s.cap)) fail(0, "the slot '" + s.cap + "' is not one this rule provides");
        if (s.what == "var" && (!IsScope(s.scope) || !IsVarType(s.type) || !IsIdent(s.name)))
            fail(0, "the slot '" + s.cap + "' needs a scope (object, scene, global), a type and a variable name");
        if (s.what == "function") {
            okay::vs::FunctionSig sig; std::string err;
            if (!okay::vs::ParseFunctionSignature(s.signature, sig, &err)) fail(0, "the slot '" + s.cap + "': " + err);
        }
        if (s.what == "event" && !IsIdent(s.name)) fail(0, "the slot '" + s.cap + "' needs an event name");
        slotOf[s.cap] = &s;
    }
    std::set<std::string> varLocals;
    for (const PrivateVar& v : r.vars) {
        if (!IsIdent(v.local) || !IsVarType(v.type) || !IsScope(v.scope) || v.plain.empty()) fail(0, "the variable '" + v.local + "' needs a type, a scope and a plain name");
        if (!varLocals.insert(v.local).second) fail(0, "two variables are called '" + v.local + "'");
    }
    for (const CondText& p : r.parts) {
        if (!IsKnownPart(p.text)) fail(0, "'" + p.text + "' is not a part (Trigger, Solid, Rigidbody, Text, Bar, Audio, Particles, Health)");
        std::string why;
        if (!p.when.empty() && !CheckCondition(p.when, r, {}, why)) fail(0, why);
    }
    for (const std::string& p : r.needsOther) if (!IsKnownPart(p)) fail(0, "'" + p + "' is not a part");
    bool claimsMoves = false;
    for (const CondText& c : r.claims) {
        const std::size_t colon = c.text.find(':');
        if (colon == std::string::npos || colon == 0 || colon + 1 >= c.text.size()) fail(0, "a claim is <kind>:<what>, like key:{jumpKey} or moves:position");
        if (c.text == "moves:position") claimsMoves = true;
        std::string why;
        if (!c.when.empty() && !CheckCondition(c.when, r, {}, why)) fail(0, why);
    }
    for (const Conflict& c : r.conflicts)
        if (!IsRuleId(c.what) && !caps.count(c.what)) fail(0, "conflicts '" + c.what + "' names no rule or capability");

    // ---- The body: names, labels to numbers, what it writes
    std::set<std::string> fnNames, repeatNames;
    for (const auto& bl : bodyLines) {
        const auto w = Words(Trim(bl.second), 4, nullptr);
        if (w.size() >= 2 && w[0] == "FN") fnNames.insert(Trim(w[1].substr(0, w[1].find('('))));
        if (w.size() >= 4 && w[0] == "REPEAT" && w[2] == "AS") { repeatNames.insert(w[3]); repeatNames.insert(w[3] + ".n"); }
    }
    for (const Slot& s : r.slots) if (s.what == "function" && !fnNames.count(s.name)) fail(0, "the function slot '" + s.cap + "' names no FN in the graph");
    auto checkPlaceholders = [&](const std::string& s, int ln) {
        for (const std::string& p : Placeholders(s)) {
            std::string name = p;
            if (p.compare(0, 5, "slot:") == 0) {
                if (!named.count(p.substr(5))) fail(ln, "{" + p + "}: this rule neither provides nor requires '" + p.substr(5) + "'");
                continue;
            }
            if (p.compare(0, 4, "var:") == 0) { if (!varLocals.count(p.substr(4))) fail(ln, "{" + p + "}: no variable '" + p.substr(4) + "'"); continue; }
            if (p.compare(0, 3, "fn:") == 0) { if (!fnNames.count(p.substr(3))) fail(ln, "{" + p + "}: no FN '" + p.substr(3) + "'"); continue; }
            if (p.size() > 2 && (p[0] == 'v' || p[0] == 'q') && p[1] == ':') name = p.substr(2);
            else if (p.size() > 4 && p[0] == 'k' && p[3] == ':') name = p.substr(4);
            if (r.Find(name) || repeatNames.count(name)) continue;
            fail(ln, "{" + p + "} is not an answer of this rule (rules name their answers: {points}, {v:points})");
        }
    };
    for (const Slot& s : r.slots) checkPlaceholders(s.def, 0);
    for (const CondText& c : r.claims) checkPlaceholders(c.text, 0);
    std::map<std::string, std::set<std::string>> localTypes;   // every type a local is made with (IF branches may differ)
    for (const auto& bl : bodyLines) {
        const std::string t = Trim(bl.second);
        const auto w = Words(t, 4, nullptr);
        if (w.empty()) continue;
        if (w[0][0] == '!') { fail(bl.first, "a rule's lines cannot start with ! (use IF)"); continue; }
        if (w[0] == "N" && w.size() >= 3) localTypes[w[1]].insert(w[2]);
        if (w[0] == "FN" && w.size() >= 2) localTypes[Trim(w[1].substr(0, w[1].find('(')))].insert("FunctionStart");
        if (w[0] == "IF" || w[0] == "REPEAT") {
            std::string rest;
            Words(t, 1, &rest);
            if (w[0] == "IF") {
                std::string why;
                if (!CheckCondition(rest, r, repeatNames, why)) fail(bl.first, why);
            }
        } else {
            checkPlaceholders(t, bl.first);
        }
    }
    std::string body;
    for (const auto& bl : bodyLines) {
        std::string line = bl.second;
        const std::string t = Trim(line);
        std::string rest;
        std::vector<std::string> w = Words(t, 5, &rest);
        auto label = [&](std::size_t localAt, std::size_t pinAt, okay::vs::PinSide side) {
            if (w.size() <= pinAt || AllDigits(w[pinAt])) return true;
            std::string base = w[localAt];
            if (const std::size_t at = base.find('@'); at != std::string::npos) base = base.substr(0, at);
            auto it = localTypes.find(base);
            if (it == localTypes.end()) return fail(bl.first, "'" + w[localAt] + "' is not a block made in this graph");
            int found = -2;
            for (const std::string& ty : it->second) {
                if (ty.find('{') != std::string::npos) return fail(bl.first, "the pin '" + w[pinAt] + "' needs a block whose type is written out");
                const int idx = okay::vs::PinIndex(ty, side, w[pinAt]);
                if (idx < 0) return fail(bl.first, "'" + w[pinAt] + "' is not a " + (side == okay::vs::PinSide::Exit ? "flow exit" : side == okay::vs::PinSide::Input ? "input" : "output") + " of " + ty);
                if (found != -2 && found != idx) return fail(bl.first, "'" + w[pinAt] + "' is a different pin on the blocks '" + base + "' can be");
                found = idx;
            }
            w[pinAt] = std::to_string(found);
            return true;
        };
        if (!w.empty() && (w[0] == "D" || w[0] == "X" || w[0] == "W")) {
            bool ok = true;
            if (w[0] == "D") ok = label(1, 2, okay::vs::PinSide::Input);
            if (w[0] == "X") ok = label(1, 2, okay::vs::PinSide::Exit);
            if (w[0] == "W") ok = label(1, 2, okay::vs::PinSide::Input) && label(3, 4, okay::vs::PinSide::Output);
            if (ok) {
                // Rebuild the line with numbers (D keeps its value text as written).
                std::string tail;
                if (w[0] == "D") { Words(t, 3, &tail); line = w[0] + " " + w[1] + " " + w[2] + (tail.empty() ? "" : " " + tail); }
                else { line.clear(); for (const std::string& x : w) line += (line.empty() ? "" : " ") + x; if (!rest.empty()) line += " " + rest; }
            }
        }
        body += line + "\n";
    }
    r.body = body;
    // Blocks: known, not banned; variables and events only through slots or the rule's own variables.
    for (const auto& lt : localTypes)
        for (const std::string& ty : lt.second) {
            if (ty.find('{') != std::string::npos) continue;
            if (IsBannedBlock(ty)) fail(r.bodyLine, "'" + ty + "' cannot be used in a rule (an escape hatch, an untyped Fn block or a Quick block)");
            else if (!okay::vs::VsKnownBlockType(ty)) fail(r.bodyLine, "there is no block called '" + ty + "'");
            if (MovesObject(ty)) r.movesObject = true;
        }
    if (r.movesObject && !claimsMoves) fail(r.bodyLine, "the graph moves this object, so the rule must say: claims moves:position");
    for (const auto& bl : bodyLines) {
        std::string args;
        const auto w = Words(Trim(bl.second), 3, &args);
        if (w.size() < 3 || w[0] != "N") continue;
        const std::string ty = w[2];
        const char* scope = okay::vs::VsEditGraph::VarBlockScope(ty);
        const bool varBlock = scope && *scope;
        if (!varBlock && !SendsEvent(ty)) continue;
        const std::string a = Trim(args);
        if (a.compare(0, 6, "{slot:") == 0 && a.back() == '}') {
            const std::string cap = a.substr(6, a.size() - 7);
            const Slot* s = nullptr;
            if (auto it = slotOf.find(cap); it != slotOf.end()) s = it->second;
            if (varBlock && s && (s->what != "var" || s->scope != scope)) fail(bl.first, "'" + ty + "' names a " + scope + " variable, but the slot '" + cap + "' is not one");
            if (SendsEvent(ty) && s && s->what != "event") fail(bl.first, "'" + ty + "' needs an event slot, and '" + cap + "' is not one");
            const bool writes = ty.compare(0, 3, "Set") == 0 || ty.compare(0, 3, "Add") == 0 || ty == "ToggleVar" || ty == "SendEvent" || ty == "BroadcastEvent";
            if (writes) r.footprintSlots.insert(cap);
            continue;
        }
        if (varBlock && a.compare(0, 5, "{var:") == 0 && a.back() == '}') {
            const std::string local = a.substr(5, a.size() - 6);
            for (const PrivateVar& v : r.vars) if (v.local == local && v.scope != scope) fail(bl.first, "'" + ty + "' names a " + scope + " variable, but '" + local + "' is " + v.scope);
            continue;
        }
        fail(bl.first, std::string("'") + ty + "' must name " + (varBlock ? "a variable" : "an event") + " the rule declares: {slot:<capability>}" + (varBlock ? " or {var:<local>}" : ""));
    }
    // The body must expand with the defaults, and with each choice and yes / no answer changed on its own.
    if (r.hasBody && problems.size() == before) {
        BodyValues base;
        for (const Question& q : r.asks) base.answers[q.name] = q.kind == "Bool" ? (q.def == "yes" || q.def == "true" || q.def == "1" ? "yes" : "no") : q.def;
        for (const auto& ns : CapabilityNames()) base.has.insert(ns.first);
        auto tryOnce = [&](const BodyValues& v) {
            std::vector<BodyOp> ops;
            std::string err;
            if (ExpandBody(r.body, v, ops, &err)) return true;
            // "line N: ..." of the body -> the file's line
            int bl = 0;
            if (err.compare(0, 5, "line ") == 0) bl = std::atoi(err.c_str() + 5);
            const std::size_t colon = err.find(": ");
            return fail(bl > 0 ? r.bodyLine + bl - 1 : r.bodyLine, colon == std::string::npos ? err : err.substr(colon + 2));
        };
        if (tryOnce(base)) {
            for (const Question& q : r.asks) {
                std::vector<std::string> vals;
                if (q.kind == "Bool") vals = {"yes", "no"};
                else if (q.kind == "Choice") for (const auto& c : okay::vs::QbChoices(q.choices.c_str())) vals.push_back(c.second);
                for (const std::string& val : vals) {
                    BodyValues v = base;
                    v.answers[q.name] = val;
                    if (!tryOnce(v)) break;
                }
            }
        }
    }
    return problems.size() == before;
}

// ---- Quick blocks a rule covers (RuleBody.hpp)
const std::string& RuleBodyForQuickBlock(const std::string& ruleId) {
    static const std::string none;
    const Rule* r = FindRule(ruleId);
    return r ? r->body : none;
}

namespace {
/// The name a slot has when its provider rule is used with its defaults.
std::string SlotDefaultName(const std::string& cap, const std::string& preferRule) {
    const Rule* pref = preferRule.empty() ? nullptr : FindRule(preferRule);
    auto from = [&](const Rule& rr) -> std::string {
        for (const Slot& s : rr.slots) if (s.cap == cap) return s.name;
        return {};
    };
    if (pref) { const std::string n = from(*pref); if (!n.empty()) return n; }
    for (const auto& kv : Rules()) { const std::string n = from(kv.second); if (!n.empty()) return n; }
    return {};
}
/// A private variable's name in a graph: its plain name in lower case with _ between words.
std::string PlainVarName(const std::string& plain) {
    std::string s;
    for (char c : plain) {
        if (std::isalnum((unsigned char)c)) s += (char)std::tolower((unsigned char)c);
        else if (!s.empty() && s.back() != '_') s += '_';
    }
    while (!s.empty() && s.back() == '_') s.pop_back();
    if (s.empty() || std::isdigit((unsigned char)s[0])) s = "v_" + s;
    return s;
}
} // namespace

std::string PrivateVarName(const std::string& plain) { return PlainVarName(plain); }

bool QuickBlockValues(const std::string& ruleId, const std::vector<std::string>& fieldNames, const std::vector<std::string>& fieldValues,
                      BodyValues& out) {
    out = BodyValues{};
    const Rule* r = FindRule(ruleId);
    if (!r) return false;
    for (const Question& q : r->asks) {
        std::string v = q.def;
        for (std::size_t i = 0; i < fieldNames.size() && i < fieldValues.size(); ++i) {
            std::string lower;
            for (char c : fieldNames[i]) lower += (char)std::tolower((unsigned char)c);
            if (lower == q.name) v = fieldValues[i];
        }
        std::string norm, why;
        out.answers[q.name] = CheckAnswer(q, v, norm, why) ? norm : q.def;
    }
    for (const Requirement& q : r->requirements) { out.slots[q.cap] = SlotDefaultName(q.cap, q.autoRule); out.has.insert(q.cap); }
    for (const Slot& s : r->slots) { out.slots[s.cap] = s.name; out.has.insert(s.cap); }
    for (const PrivateVar& v : r->vars) out.vars[v.local] = PlainVarName(v.plain);
    std::istringstream in(r->body);
    for (std::string l; std::getline(in, l);) {
        const auto w = Words(Trim(l), 2, nullptr);
        if (w.size() == 2 && w[0] == "FN") { const std::string n = Trim(w[1].substr(0, w[1].find('('))); out.fns[n] = n; }
    }
    return true;
}

// ---- Setups (7.5)
bool ParseSetup(const std::string& text, Setup& out, std::vector<Problem>& problems) {
    out = Setup{};
    const std::size_t before = problems.size();
    auto fail = [&](int line, const std::string& why) { problems.push_back({"setup.read", why, "", "setup:" + std::to_string(line)}); };
    if (text.size() > kMaxSetupBytes) { fail(0, "the setup is larger than " + std::to_string(kMaxSetupBytes / 1024) + " KB"); return false; }
    std::istringstream in(text);
    std::string l;
    int line = 0;
    bool head = false;
    while (std::getline(in, l)) {
        ++line;
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (l.size() > kMaxLineBytes) { fail(line, "a line is too long"); continue; }
        const std::vector<std::string> t = okay::vs::TokenizeLine(l);
        if (t.empty()) continue;
        if (!head) {
            head = true;
            if (t.size() != 3 || t[0] != "okaybuilder" || t[1] != "1" || t[2] != "setup") { fail(line, "the first line must be: okaybuilder 1 setup"); return false; }
            continue;
        }
        if (t[0] == "use") {
            if (t.size() < 3 || t.size() > 4 || !IsIdent(t[1]) || !IsRuleId(t[2])) { fail(line, "write: use <label> <rule id> [version]"); continue; }
            for (const SetupUse& u : out.uses) if (u.label == t[1]) fail(line, "the label '" + t[1] + "' is used twice");
            if ((int)out.uses.size() >= kMaxSections) { fail(line, "more than " + std::to_string(kMaxSections) + " rules in one setup"); continue; }
            SetupUse u; u.label = t[1]; u.rule = t[2]; u.version = t.size() > 3 ? std::atoi(t[3].c_str()) : 0;
            out.uses.push_back(u);
        } else if (t[0] == "set") {
            if (t.size() != 4) { fail(line, "write: set <label> <question> <value> (quote a value with spaces)"); continue; }
            SetupUse* u = nullptr;
            for (SetupUse& x : out.uses) if (x.label == t[1]) u = &x;
            if (!u) { fail(line, "'" + t[1] + "' is not a label from a use line above"); continue; }
            if ((int)u->answers.size() >= 256) { fail(line, "too many answers"); continue; }
            const std::string v = Unq(t[3]);
            if (v.size() > kMaxAnswerBytes) { fail(line, "the answer is too long"); continue; }
            u->answers[t[2]] = v;
        } else fail(line, "'" + t[0] + "' is not a setup line (use, set)");
    }
    if (!head) fail(0, "the setup is empty");
    return problems.size() == before;
}

std::string SetupText(const Setup& s) {
    std::string out = "okaybuilder 1 setup\n";
    for (const SetupUse& u : s.uses) {
        out += "use " + u.label + " " + u.rule + (u.version > 0 ? " " + std::to_string(u.version) : std::string()) + "\n";
        for (const auto& kv : u.answers) out += "set " + u.label + " " + kv.first + " " + okay::vs::QuoteIfNeeded(kv.second) + "\n";
    }
    return out;
}

} // namespace okay::vs::builder
