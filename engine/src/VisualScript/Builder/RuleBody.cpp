// OkayBuilder (docs/design/okaybuilder.md 3.2): the one body language that Quick blocks and rules share. The placeholder filler
// moved here from QuickBlocks.hpp (Stage 3) and learnt answers by name; IF, FN and REPEAT are new. Written for this project.
#include "okay/VisualScript/Builder/RuleBody.hpp"
#include "okay/VisualScript/QuickBlocks.hpp"
#include "okay/Core/StringUtil.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace okay::vs::builder {

using qb_detail::Trim;
using qb_detail::Unquote;
using qb_detail::Word;
using qb_detail::Words;
using qb_detail::Quote;
using qb_detail::IsNumberOrBool;

namespace {

std::string Literal(const std::string& v) { return IsNumberOrBool(v) ? v : Quote(v); }
std::string Part(const std::string& v, int index) {
    std::vector<std::string> parts;
    std::string cur;
    for (char c : v) { if (c == ',') { parts.push_back(Trim(cur)); cur.clear(); } else cur += c; }
    parts.push_back(Trim(cur));
    return index >= 0 && index < (int)parts.size() ? parts[(std::size_t)index] : std::string();
}
/// "#rrggbb" -> one colour component (0 red, 1 green, 2 blue) as a number text; anything else is 1 (white).
std::string ColourPart(const std::string& v, int which) {
    if (v.size() != 7 || v[0] != '#') return "1";
    for (std::size_t i = 1; i < 7; ++i) if (!std::isxdigit((unsigned char)v[i])) return "1";
    const int n = (int)std::strtol(v.substr(1 + (std::size_t)which * 2, 2).c_str(), nullptr, 16);
    char buf[16];
    std::snprintf(buf, sizeof buf, "%.3f", n / 255.0);
    return buf;
}
/// The key for a direction (l r u d) from the Keys choice: arrows, W A S D, or both (the second key is the other set).
std::string MoveKey(const std::string& choice, char dir, bool second) {
    const bool arrows = choice != "wasd";
    const bool both = choice == "both";
    const bool useArrows = both ? !second : arrows;
    switch (dir) {
        case 'l': return useArrows ? "left" : "a";
        case 'r': return useArrows ? "right" : "d";
        case 'u': return useArrows ? "up" : "w";
        default:  return useArrows ? "down" : "s";
    }
}
bool AllDigits(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s) if (!std::isdigit((unsigned char)c)) return false;
    return true;
}
std::string Lookup(const std::map<std::string, std::string>& m, const std::string& k) {
    auto it = m.find(k);
    return it == m.end() ? std::string() : it->second;
}
bool ToNumber(const std::string& s, double& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    out = std::strtod(s.c_str(), &end);
    return end && *end == '\0';
}

} // namespace

std::string FillPlaceholders(const std::string& tmpl, const BodyValues& v) {
    const std::vector<std::string>& f = v.fields;
    std::string out;
    for (std::size_t i = 0; i < tmpl.size(); ++i) {
        if (tmpl[i] != '{') { out += tmpl[i]; continue; }
        const std::size_t e = tmpl.find('}', i);
        if (e == std::string::npos) { out += tmpl[i]; continue; }
        std::string key = tmpl.substr(i + 1, e - i - 1);
        i = e;
        // ---- by name (rules)
        if (key.compare(0, 5, "slot:") == 0) { out += Word(Lookup(v.slots, key.substr(5))); continue; }
        if (key.compare(0, 4, "var:") == 0) { out += Word(Lookup(v.vars, key.substr(4))); continue; }
        if (key.compare(0, 3, "fn:") == 0) { out += Lookup(v.fns, key.substr(3)); continue; }
        if (key.size() > 2 && (key[0] == 'v' || key[0] == 'q') && key[1] == ':') {
            const std::string a = Lookup(v.answers, key.substr(2));
            out += key[0] == 'v' ? Literal(a) : Quote(a);
            continue;
        }
        if (key.size() > 4 && key[0] == 'k' && key[3] == ':') {   // {kl1:0} / {kl1:keys}: a movement key from the Keys choice
            const std::string src = key.substr(4);
            std::string choice;
            if (AllDigits(src)) { const std::size_t fk = (std::size_t)std::atoi(src.c_str()); choice = fk < f.size() ? f[fk] : std::string("arrows"); }
            else choice = v.answers.count(src) ? v.answers.at(src) : std::string("arrows");
            out += MoveKey(choice, key[1], key[2] == '2');
            continue;
        }
        if (auto it = v.answers.find(key); it != v.answers.end()) { out += Word(it->second); continue; }
        // ---- by field number (Quick blocks, as before)
        if (key.size() >= 2 && (key[0] == 'G' || key[0] == 'S' || key[0] == 'n') && std::isdigit((unsigned char)key[1])) {
            // A saved-value name: {n0} the name, {G0} the node that reads it, {S0} the node that sets it.
            const std::size_t fk = (std::size_t)std::atoi(key.c_str() + 1);
            const std::string nm = fk < f.size() ? f[fk] : std::string();
            const bool shared = !nm.empty() && nm[0] == '*';
            if (key[0] == 'G') out += shared ? "GetSceneVar" : "GetVar";
            else if (key[0] == 'S') out += shared ? "SetSceneVar" : "SetVar";
            else out += Word(shared ? nm.substr(1) : nm);
            continue;
        }
        char mode = 'w';
        if (!key.empty() && (key[0] == 'v' || key[0] == 'q' || key[0] == 'r' || key[0] == 'g' || key[0] == 'b')) { mode = key[0]; key = key.substr(1); }
        int part = -1;
        if (!key.empty() && key[0] == 'p') {
            key = key.substr(1);
            const std::size_t dot = key.find('.');
            if (dot != std::string::npos) { part = std::atoi(key.c_str() + dot + 1); key = key.substr(0, dot); }
        }
        const std::size_t k = (std::size_t)std::atoi(key.c_str());
        std::string val = k < f.size() ? f[k] : std::string();
        if (part >= 0) val = Part(val, part);
        if (mode == 'r') out += ColourPart(val, 0);
        else if (mode == 'g') out += ColourPart(val, 1);
        else if (mode == 'b') out += ColourPart(val, 2);
        else out += mode == 'v' ? Literal(val) : mode == 'q' ? Quote(val) : Word(val);
    }
    return out;
}

namespace {

/// `s` with every `word` (" and ", " or ") replaced by one \x01, so okay::str::SplitExact can cut it there.
std::string MarkWord(std::string s, const std::string& word) {
    for (std::size_t p = s.find(word); p != std::string::npos; p = s.find(word, p + 1)) s.replace(p, word.size(), "\x01");
    return s;
}

bool EvalTerm(const std::string& term, const BodyValues& v, std::string* error) {
    auto fail = [&](const std::string& why) { if (error && error->empty()) *error = why; return false; };
    if (term.empty()) return fail("an empty condition");
    if (term.compare(0, 11, "object has ") == 0) return v.objectParts.count(Trim(term.substr(11))) > 0;
    if (term.compare(0, 4, "has ") == 0) return v.has.count(Trim(term.substr(4))) > 0;
    static const char* const kOps[] = {">=", "<=", "==", "!=", ">", "<"};
    for (const char* op : kOps) {
        const std::size_t p = term.find(op);
        if (p == std::string::npos) continue;
        const std::string lhs = Trim(term.substr(0, p));
        const std::string rhs = Unquote(Trim(term.substr(p + std::string(op).size())));
        auto it = v.answers.find(lhs);
        if (it == v.answers.end()) return fail("the condition '" + term + "' reads '" + lhs + "', which is not a question");
        const std::string& val = it->second;
        const std::string o = op;
        double a = 0, b = 0;
        const bool nums = ToNumber(val, a) && ToNumber(rhs, b);
        if (o == "==") return nums ? a == b : val == rhs;
        if (o == "!=") return nums ? a != b : val != rhs;
        if (!nums) return fail("the condition '" + term + "' compares something that is not a number");
        if (o == ">") return a > b;
        if (o == "<") return a < b;
        if (o == ">=") return a >= b;
        return a <= b;
    }
    return fail("'" + term + "' is not a condition (use name==value, has <capability>, object has <Part>)");
}

struct Src { int line; std::string text; };

/// The words of an op that name locals, so REPEAT can number them.
std::vector<std::string*> LocalsOf(BodyOp& op) {
    switch (op.kind) {
        case 'N': case 'D': case 'I': case 'O': return {&op.a};
        case 'X': case 'W': return {&op.a, &op.c};
        case 'E': return {&op.b};
        default: return {};
    }
}

struct Expander {
    std::vector<BodyOp>& out;
    std::string* error;
    std::string fn;   // inside FN ... ENDFN
    bool Fail(int line, const std::string& why) {
        if (error && error->empty()) *error = "line " + std::to_string(line) + ": " + why;
        return false;
    }
    /// One filled line as an op. `skip` true for a line that makes nothing (a `!Value` line left out, an empty line).
    bool MakeOp(const Src& s, const BodyValues& v, BodyOp& op, bool& skip) {
        skip = false;
        std::string l = FillPlaceholders(s.text, v);
        if (!l.empty() && l[0] == '!') {   // "!Value line": left out when the first field is Value (a dropdown choice)
            std::string tail;
            const auto head = Words(l.substr(1), 1, &tail);
            if (head.empty() || (!v.fields.empty() && v.fields[0] == head[0])) { skip = true; return true; }
            l = tail;
        }
        std::string rest;
        const auto w = Words(l, 1, &rest);
        if (w.empty()) { skip = true; return true; }
        const std::string& k = w[0];
        op = BodyOp{};
        op.line = s.line;
        op.fn = fn;
        if (k == "N") {
            std::string args;
            const auto n = Words(rest, 2, &args);
            if (n.size() < 2) return Fail(s.line, "N needs a local name and a block type");
            op.kind = 'N'; op.a = n[0]; op.b = n[1]; op.rest = args;
        } else if (k == "D") {
            std::string val;
            const auto n = Words(rest, 2, &val);
            if (n.size() < 2) return Fail(s.line, "D needs a local name, a pin and a value");
            op.kind = 'D'; op.a = n[0]; op.b = n[1]; op.rest = val;
        } else if (k == "X") {
            const auto n = Words(rest, 3, nullptr);
            if (n.size() < 3) return Fail(s.line, "X needs a block, an exit and a block");
            op.kind = 'X'; op.a = n[0]; op.b = n[1]; op.c = n[2];
        } else if (k == "W") {
            const auto n = Words(rest, 4, nullptr);
            if (n.size() < 4) return Fail(s.line, "W needs a reader, its input, a block and its output");
            op.kind = 'W'; op.a = n[0]; op.b = n[1]; op.c = n[2]; op.d = n[3];
        } else if (k == "E") {
            const auto n = Words(rest, 2, nullptr);
            if (n.size() < 2) return Fail(s.line, "E needs an entry name and a block");
            op.kind = 'E'; op.a = n[0]; op.b = n[1];
        } else if (k == "IN") {
            op.kind = 'I'; op.a = Trim(rest);
            if (op.a.empty()) return Fail(s.line, "IN needs a block");
        } else if (k == "OUT") {
            const auto n = Words(rest, 2, nullptr);
            if (n.empty()) return Fail(s.line, "OUT needs a block");
            op.kind = 'O'; op.a = n[0]; op.b = n.size() > 1 ? n[1] : std::string("0");
        } else if (k == "NOTE") {
            op.kind = 'T'; op.rest = Unquote(Trim(rest));
        } else {
            return Fail(s.line, "'" + k + "' is not a body line (N, D, X, W, E, IN, OUT, NOTE, IF, ELSE, END, FN, ENDFN, REPEAT, ENDREPEAT)");
        }
        return true;
    }
    bool Push(BodyOp op, int line) {
        if ((int)out.size() >= kMaxBodyOps) return Fail(line, "the body makes more than " + std::to_string(kMaxBodyOps) + " lines");
        out.push_back(std::move(op));
        return true;
    }
    /// Lines with IF / ELSE / END (one level) and FN / ENDFN, no REPEAT. `rename` numbers locals inside a REPEAT pass.
    bool Flat(const std::vector<Src>& lines, const BodyValues& v, const std::map<std::string, std::string>& rename,
              const std::map<std::string, std::string>& after, bool firstPass, bool inRepeat) {
        int ifState = 0;    // 0 outside, 1 in IF, 2 in ELSE
        bool take = true;
        int ifLine = 0;
        for (const Src& s : lines) {
            const std::string t = Trim(s.text);
            std::string rest;
            const auto w = Words(t, 1, &rest);
            const std::string k = w.empty() ? std::string() : w[0];
            if (k == "IF") {
                if (ifState) return Fail(s.line, "IF inside IF (one level only)");
                std::string err;
                take = EvalCondition(rest, v, &err);
                if (!err.empty()) return Fail(s.line, err);
                ifState = 1; ifLine = s.line;
                continue;
            }
            if (k == "ELSE") {
                if (ifState != 1) return Fail(s.line, "ELSE with no IF");
                ifState = 2; take = !take;
                continue;
            }
            if (k == "END" && rest.empty() && ifState) { ifState = 0; take = true; continue; }
            if (k == "END") return Fail(s.line, "END with no IF");
            if (!take) continue;
            if (k == "FN") {
                if (!fn.empty()) return Fail(s.line, "FN inside FN");
                if (inRepeat) return Fail(s.line, "FN inside REPEAT");
                const std::string sig = Trim(FillPlaceholders(rest, v));
                const std::size_t paren = sig.find('(');
                const std::string name = Trim(paren == std::string::npos ? sig : sig.substr(0, paren));
                if (name.empty()) return Fail(s.line, "FN needs a signature, Name(a: Number)");
                BodyOp op; op.kind = 'F'; op.a = name; op.rest = sig; op.line = s.line; op.fn = name;
                fn = name;
                if (!Push(op, s.line)) return false;
                continue;
            }
            if (k == "ENDFN") {
                if (fn.empty()) return Fail(s.line, "ENDFN with no FN");
                BodyOp op; op.kind = 'f'; op.a = fn; op.line = s.line; op.fn = fn;
                fn.clear();
                if (!Push(op, s.line)) return false;
                continue;
            }
            if (k.empty() || k[0] == '#') continue;
            BodyOp op;
            bool skip = false;
            if (!MakeOp(s, v, op, skip)) return false;
            if (skip) continue;
            bool drop = false;
            for (std::string* name : LocalsOf(op)) {
                const std::size_t at = name->find('@');
                if (at != std::string::npos) {
                    const std::string base = name->substr(0, at), which = name->substr(at + 1);
                    if (which == "prev" && inRepeat) {
                        if (firstPass) { drop = true; break; }
                        auto it = rename.find(base + "@prev");
                        if (it == rename.end()) return Fail(s.line, "'" + *name + "' names a block not made in this REPEAT");
                        *name = it->second;
                    } else if ((which == "first" || which == "last") && !inRepeat) {
                        auto it = after.find(*name);
                        if (it == after.end()) { drop = true; break; }   // the REPEAT made nothing (an empty list)
                        *name = it->second;
                    } else {
                        return Fail(s.line, "'" + *name + "' is not a block name here");
                    }
                    continue;
                }
                if (auto it = rename.find(*name); it != rename.end()) *name = it->second;
            }
            if (drop) continue;
            if (!Push(op, s.line)) return false;
        }
        if (ifState) return Fail(ifLine, "IF with no END");
        return true;
    }
};

} // namespace

bool EvalCondition(const std::string& condition, const BodyValues& v, std::string* error) {
    bool any = false;
    for (const std::string& alt : okay::str::SplitExact(MarkWord(" " + Trim(condition) + " ", " or "), '\x01')) {
        bool all = true;
        for (const std::string& rawTerm : okay::str::SplitExact(MarkWord(" " + Trim(alt) + " ", " and "), '\x01')) {
            const std::string term = Trim(rawTerm);
            std::string err;
            const bool r = EvalTerm(term, v, &err);
            if (!err.empty()) { if (error) *error = err; return false; }
            all = all && r;
        }
        any = any || all;
    }
    return any;
}

std::vector<std::string> ListItems(const std::string& value) { return okay::str::SplitTrimmed(value, ';'); }

std::vector<std::string> ConditionTerms(const std::string& condition) {
    std::vector<std::string> out;
    for (const std::string& alt : okay::str::SplitExact(MarkWord(" " + Trim(condition) + " ", " or "), '\x01'))
        for (const std::string& term : okay::str::SplitExact(MarkWord(" " + Trim(alt) + " ", " and "), '\x01')) out.push_back(Trim(term));
    return out;
}

bool ExpandBody(const std::string& body, const BodyValues& v, std::vector<BodyOp>& out, std::string* error) {
    std::vector<Src> lines;
    {
        std::istringstream in(body);
        std::string l;
        int n = 0;
        while (std::getline(in, l)) {
            ++n;
            if (!l.empty() && l.back() == '\r') l.pop_back();
            lines.push_back({n, l});
        }
    }
    Expander x{out, error, {}};
    // Cut the body at REPEAT blocks: flat parts go straight through; a REPEAT block is expanded once per item.
    std::map<std::string, std::string> after;   // x@first / x@last of the REPEATs so far
    std::vector<Src> flat;
    auto flush = [&]() {
        const bool ok = x.Flat(flat, v, {}, after, false, false);
        flat.clear();
        return ok;
    };
    for (std::size_t i = 0; i < lines.size(); ++i) {
        std::string rest;
        const auto w = Words(Trim(lines[i].text), 1, &rest);
        if (w.empty() || w[0] != "REPEAT") {
            if (!w.empty() && w[0] == "ENDREPEAT") return x.Fail(lines[i].line, "ENDREPEAT with no REPEAT");
            flat.push_back(lines[i]);
            continue;
        }
        // REPEAT <list answer> AS <name>
        const int at = lines[i].line;
        const auto r = Words(rest, 3, nullptr);
        if (r.size() < 3 || r[1] != "AS") return x.Fail(at, "write REPEAT <list answer> AS <name>");
        // An IF still open before the REPEAT would cross it: Flat reports it when the part before is flushed.
        if (!flush()) return false;
        if (!x.fn.empty()) return x.Fail(at, "REPEAT inside FN");
        std::vector<Src> block;
        std::size_t j = i + 1;
        for (; j < lines.size(); ++j) {
            const auto bw = Words(Trim(lines[j].text), 1, nullptr);
            if (!bw.empty() && bw[0] == "ENDREPEAT") break;
            if (!bw.empty() && bw[0] == "REPEAT") return x.Fail(lines[j].line, "REPEAT inside REPEAT");
            block.push_back(lines[j]);
        }
        if (j >= lines.size()) return x.Fail(at, "REPEAT with no ENDREPEAT");
        auto ans = v.answers.find(r[0]);
        if (ans == v.answers.end()) return x.Fail(at, "REPEAT reads '" + r[0] + "', which is not a question");
        const std::vector<std::string> items = ListItems(ans->second);
        if ((int)items.size() > kMaxRepeatItems) return x.Fail(at, "more than " + std::to_string(kMaxRepeatItems) + " items to repeat");
        // The locals this block makes (N lines), numbered per pass.
        std::set<std::string> made;
        for (const Src& s : block) {
            const auto bw = Words(Trim(s.text), 2, nullptr);
            if (bw.size() == 2 && bw[0] == "N") made.insert(bw[1]);
        }
        for (std::size_t k = 0; k < items.size(); ++k) {
            BodyValues pv = v;
            pv.answers[r[2]] = items[k];
            pv.answers[r[2] + ".n"] = std::to_string(k + 1);
            std::map<std::string, std::string> rename;
            for (const std::string& m : made) {
                rename[m] = m + "_" + std::to_string(k + 1);
                if (k > 0) rename[m + "@prev"] = m + "_" + std::to_string(k);
            }
            if (!x.Flat(block, pv, rename, {}, k == 0, true)) return false;
        }
        for (const std::string& m : made)
            if (!items.empty()) { after[m + "@first"] = m + "_1"; after[m + "@last"] = m + "_" + std::to_string(items.size()); }
            else { after.erase(m + "@first"); after.erase(m + "@last"); }
        i = j;
    }
    if (!flush()) return false;
    if (!x.fn.empty()) return x.Fail((int)lines.size(), "FN with no ENDFN");
    return true;
}

} // namespace okay::vs::builder
