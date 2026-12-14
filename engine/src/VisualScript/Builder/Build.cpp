// OkayBuilder (docs/design/okaybuilder.md 4, 5, 6.1, 7.1): the resolver (a setup becomes a plan), the writer (a plan becomes
// blocks, wires, variables and functions through VsEditGraph's checked edits), the layout (one framed lane per section), the
// `#ob` records, and the gate (4.1). Pure: no clock, no random, sorted containers, so a setup always gives the same text.
// Written for this project from the design note.
#include "BuildDetail.hpp"
#include "okay/Core/StringId.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace okay::vs::builder {

using qb_detail::Trim;
using qb_detail::Unquote;
using qb_detail::Words;

namespace {

std::string CapLabel(const std::string& cap) {
    const auto& n = CapabilityNames();
    auto it = n.find(cap);
    return it == n.end() ? cap : it->second;
}
/// A claim in plain words: key:up -> "the key up", moves:position -> "moving this object".
std::string ClaimWords(const std::string& c) {
    if (c.compare(0, 4, "key:") == 0) return "The key " + c.substr(4);
    if (c == "moves:position") return "Moving this object";
    return "'" + c + "'";
}
/// The key a key-reading block reads ("right exact" -> right); "" for any other block.
std::string KeyRead(const std::string& type, const std::string& arg) {
    if (type != "OnKey" && type != "OnKeyUp" && type != "Key" && type != "KeyDown" && type != "KeyUp") return {};
    std::string k = Trim(Unquote(Trim(arg)));
    if (const std::size_t sp = k.find(' '); sp != std::string::npos) k = k.substr(0, sp);
    for (char& c : k) c = (char)std::tolower((unsigned char)c);
    return k;
}

} // namespace

namespace detail {
std::string Join(const std::vector<std::string>& v, const char* sep) {
    std::string s;
    for (const std::string& x : v) s += (s.empty() ? "" : sep) + x;
    return s;
}
BodyValues ValuesFor(const PlanSection& ps, const Plan& plan, const std::set<std::string>& objectParts) {
    BodyValues v;
    for (const Question& q : ps.rule->asks) v.answers[q.name] = q.def;   // hidden questions keep their defaults (a hidden answer changes nothing)
    for (const Question& q : ps.rule->asks) if (q.kind == "Bool") { std::string n, w; if (CheckAnswer(q, q.def, n, w)) v.answers[q.name] = n; }
    for (const auto& kv : ps.answers) v.answers[kv.first] = kv.second;
    for (const auto& sp : plan.slotProvider) {
        v.has.insert(sp.first);
        for (const PlanSection& o : plan.sections)
            if (o.label == sp.second && &o != &ps)
                for (const auto& kv : o.answers) v.answers[sp.first + "." + kv.first] = kv.second;
    }
    v.objectParts = objectParts;
    return v;
}
} // namespace detail
using detail::Join;
using detail::ValuesFor;

Plan Resolve(const Setup& setup, const std::set<std::string>& objectParts) {
    Plan plan;
    auto problem = [&](const std::string& code, const std::string& msg, const std::string& label = {}) { plan.problems.push_back({code, msg, label, {}}); };
    if ((int)setup.uses.size() > kMaxSections) { problem("setup.read", "more than " + std::to_string(kMaxSections) + " rules in one setup"); return plan; }
    // ---- The sections: chosen, then the providers requirements add (step 2)
    std::vector<PlanSection> all;
    std::map<std::string, std::map<std::string, std::string>> given;
    for (const SetupUse& u : setup.uses) {
        const Rule* r = FindRule(u.rule);
        if (!r) { problem("rule.unknown", "There is no rule '" + u.rule + "'.", u.label); continue; }
        if (u.version > r->version) problem("rule.version", "'" + r->title + "' was saved with version " + std::to_string(u.version) + "; this engine has version " + std::to_string(r->version) + ".", u.label);
        PlanSection ps; ps.label = u.label; ps.rule = r;
        all.push_back(ps);
        given[u.label] = u.answers;
    }
    for (std::size_t i = 0; i < all.size(); ++i) {   // grows while providers are added
        for (const Requirement& q : all[i].rule->requirements) {
            bool have = false;
            for (const PlanSection& s : all)
                for (const std::string& p : s.rule->provides) if (p == q.cap) have = true;
            if (have) continue;
            const Rule* ar = q.autoRule.empty() ? nullptr : FindRule(q.autoRule);
            if (!ar) {
                problem("requires.missing", "'" + all[i].rule->title + "' needs " + CapLabel(q.cap) + ". Add a rule that gives it.", all[i].label);
                continue;
            }
            if ((int)all.size() >= kMaxSections) { problem("setup.read", "too many rules"); break; }
            PlanSection ps; ps.label = "auto:" + ar->id; ps.rule = ar; ps.addedFor = all[i].label;
            all.push_back(ps);
        }
    }
    // Two providers of one capability.
    std::map<std::string, std::string> provider;
    for (const PlanSection& s : all)
        for (const std::string& p : s.rule->provides) {
            if (provider.count(p)) {
                const PlanSection* o = nullptr;
                for (const PlanSection& x : all) if (x.label == provider[p]) o = &x;
                problem("slot.twice", "'" + s.rule->title + "' and '" + (o ? o->rule->title : provider[p]) + "' both give " + CapLabel(p) + ". Keep one.", s.label);
            } else provider[p] = s.label;
        }
    plan.slotProvider = provider;
    // ---- Order (step 6): providers before users, after / before, then order, rule id, label. Never click order.
    {
        const std::size_t n = all.size();
        std::vector<std::set<std::size_t>> preds(n);
        auto providersOf = [&](const std::string& cap) {
            std::vector<std::size_t> out;
            for (std::size_t j = 0; j < n; ++j) for (const std::string& p : all[j].rule->provides) if (p == cap) out.push_back(j);
            return out;
        };
        for (std::size_t i = 0; i < n; ++i) {
            for (const Requirement& q : all[i].rule->requirements) for (std::size_t j : providersOf(q.cap)) if (j != i) preds[i].insert(j);
            for (const std::string& c : all[i].rule->after) for (std::size_t j : providersOf(c)) if (j != i) preds[i].insert(j);
            for (const std::string& c : all[i].rule->before) for (std::size_t j : providersOf(c)) if (j != i) preds[j].insert(i);
        }
        std::vector<bool> placed(n, false);
        std::vector<PlanSection> ordered;
        for (std::size_t round = 0; round < n; ++round) {
            int best = -1;
            for (std::size_t i = 0; i < n; ++i) {
                if (placed[i]) continue;
                bool ready = true;
                for (std::size_t p : preds[i]) if (!placed[p]) ready = false;
                if (!ready) continue;
                if (best < 0) { best = (int)i; continue; }
                const PlanSection& a = all[i]; const PlanSection& b = all[(std::size_t)best];
                if (a.rule->order != b.rule->order ? a.rule->order < b.rule->order
                    : a.rule->id != b.rule->id ? a.rule->id < b.rule->id : a.label < b.label) best = (int)i;
            }
            if (best < 0) { problem("order.cycle", "These rules each wait for another to go first; remove one of them."); break; }
            placed[(std::size_t)best] = true;
            ordered.push_back(all[(std::size_t)best]);
        }
        if (ordered.size() == n) all = ordered;
    }
    // ---- Answers (step 1), in plan order so `default from` can read a provider's answer
    for (PlanSection& ps : all) {
        const Rule& r = *ps.rule;
        const std::map<std::string, std::string>& g = given[ps.label];
        for (const auto& kv : g)
            if (!r.Find(kv.first)) problem("answer.unknown", "'" + r.title + "' has no question '" + kv.first + "'.", ps.label);
        BodyValues v;
        for (const auto& sp : provider) {
            v.has.insert(sp.first);
            for (const PlanSection& o : all) if (o.label == sp.second && &o != &ps) for (const auto& kv : o.answers) v.answers[sp.first + "." + kv.first] = kv.second;
        }
        v.objectParts = objectParts;
        std::map<std::string, std::string> full;
        for (const Question& q : r.asks) {
            std::string value = q.def;
            if (!q.defaultFrom.empty()) {
                const std::string& d = q.defaultFrom;
                std::string key = provider.count(d) ? d + "." + q.name : d;
                if (v.answers.count(key)) value = v.answers[key];
            }
            if (auto it = g.find(q.name); it != g.end()) value = it->second;
            std::string norm, why;
            if (!CheckAnswer(q, value, norm, why)) { problem("answer.kind", "'" + r.title + "': " + why + ".", ps.label); norm = q.def; CheckAnswer(q, q.def, norm, why); }
            full[q.name] = norm;
            v.answers[q.name] = norm;
        }
        for (const Question& q : r.asks) {
            bool shown = true;
            if (!q.when.empty()) {
                std::string err;
                shown = EvalCondition(q.when, v, &err);
                if (!err.empty()) { problem("answer.kind", "'" + r.title + "': " + err + ".", ps.label); shown = false; }
            }
            if (shown) ps.answers[q.name] = full[q.name];
        }
    }
    // ---- Parts, claims, conflicts, footprints (steps 3, 4, 7)
    std::map<std::string, std::string> claimedBy;   // claim -> label
    std::set<std::string> parts;
    for (PlanSection& ps : all) {
        const Rule& r = *ps.rule;
        const BodyValues v = ValuesFor(ps, plan, objectParts);
        for (const CondText& p : r.parts) {
            std::string err;
            if (p.when.empty() || EvalCondition(p.when, v, &err)) ps.parts.push_back(p.text);
        }
        std::set<std::string> mine;
        for (const CondText& c : r.claims) {
            std::string err;
            if (!c.when.empty() && !EvalCondition(c.when, v, &err)) continue;
            const std::string filled = FillPlaceholders(c.text, v);
            if (mine.insert(filled).second) ps.claims.push_back(filled);
        }
        for (const std::string& c : ps.claims) {
            auto it = claimedBy.find(c);
            if (it != claimedBy.end()) {
                const PlanSection* o = nullptr;
                for (const PlanSection& x : all) if (x.label == it->second) o = &x;
                problem("claims.clash", ClaimWords(c) + " is already used by '" + (o ? o->rule->title : it->second) + "'.", ps.label);
            } else claimedBy[c] = ps.label;
        }
        // The keys the body reads must be keys the rule claims (a rule's own mistake, found before anything is made).
        if (r.hasBody) {
            std::vector<BodyOp> ops;
            BodyValues ev = v;
            for (const auto& sp : provider) ev.slots[sp.first] = "x";
            std::string err;
            if (ExpandBody(r.body, ev, ops, &err)) {
                for (const BodyOp& op : ops) {
                    if (op.kind != 'N') continue;
                    const std::string k = KeyRead(op.b, op.rest);
                    if (!k.empty() && !mine.count("key:" + k))
                        problem("footprint.undeclared", "'" + r.title + "' reads the key " + k + " but does not claim it (claims key:...).", ps.label);
                }
            }
        }
        for (const std::string& p : ps.parts) parts.insert(p);
    }
    for (const PlanSection& ps : all)
        for (const Conflict& c : ps.rule->conflicts)
            for (const PlanSection& o : all) {
                if (&o == &ps) continue;
                bool hit = o.rule->id == c.what;
                for (const std::string& p : o.rule->provides) if (p == c.what) hit = true;
                if (hit) problem("conflicts", "'" + ps.rule->title + "' and '" + o.rule->title + "' cannot be used together: " + c.reason, ps.label);
            }
    for (const std::string& a : parts)
        for (const std::string& b : parts)
            if (a < b && PartsClash(a, b)) problem("parts.clash", "This object cannot be both " + a + " and " + b + ": a " + a + " lets things pass through.");
    plan.parts.assign(parts.begin(), parts.end());
    plan.sections = std::move(all);
    return plan;
}

// ---- The writer's parts (BuildDetail.hpp)
namespace detail {

std::string ShortHash(const std::string& s) {
    const okay::StringId::Value h = okay::StringId::HashOf(s);
    char buf[8];
    std::snprintf(buf, sizeof buf, "%04x", (unsigned)((h ^ (h >> 16) ^ (h >> 32) ^ (h >> 48)) & 0xffffu));
    return buf;
}
std::string FrameLine(const VsComment& c) {
    return "comment " + std::to_string(VsCoord(c.x)) + " " + std::to_string(VsCoord(c.y)) + " " + std::to_string(VsCoord(c.w)) + " " +
           std::to_string(VsCoord(c.h)) + " " + std::to_string(c.color) + " " + VsQuoted(c.text);
}
/// Measured from the Visual Script app's drawing of the first rules' blocks (a title, a text field when the block has one, one row
/// for flow, then a row per input; the outputs sit beside them): Key Held 101 units high, Add Scene Var 142, On Area Entered 86, all
/// 230 wide or less.
VsBlockSize EstSize(const VsEditGraph& g, const VsEditNode& n) {
    const int ins = std::max(0, VsValuePinCount(g, n, false)), outs = std::max(0, VsValuePinCount(g, n, true));
    const int exits = std::max(0, VsExitCount(n));
    const bool flow = exits > 0 || VsHasFlowIn(n);
    const int rows = std::max({(flow ? 1 : 0) + ins, outs, exits, 1});
    const BlockInfo* b = FindBlock(n.type);
    const bool field = (b && b->param != 0) || !n.arg.empty();
    return {230.0f, 64.0f + (field ? 30.0f : 0.0f) + 26.0f * (float)rows};
}
std::string Pairs(const std::map<std::string, std::string>& m) {
    std::string s;
    for (const auto& kv : m) {
        if (!s.empty()) s += ';';
        for (const std::string* part : {&kv.first, &kv.second}) {
            for (char c : *part) { if (c == ';' || c == '=' || c == '\\') s += '\\'; s += c; }
            if (part == &kv.first) s += '=';
        }
    }
    return s;
}
std::map<std::string, std::string> ReadPairs(const std::string& s) {
    std::map<std::string, std::string> m;
    std::string k, v;
    std::string* cur = &k;
    bool any = false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '\\' && i + 1 < s.size()) { *cur += s[++i]; any = true; continue; }
        if (c == '=' && cur == &k) { cur = &v; any = true; continue; }
        if (c == ';') { if (any) m[k] = v; k.clear(); v.clear(); cur = &k; any = false; continue; }
        *cur += c;
        any = true;
    }
    if (any) m[k] = v;
    return m;
}
std::string PinLabel(const std::string& type, int pin) {
    if (const BlockInfo* b = FindBlock(type); b && pin >= 0 && pin < (int)b->ins.size() && !b->ins[(std::size_t)pin].label.empty())
        return b->ins[(std::size_t)pin].label;
    return std::to_string(pin);
}
int PinFromLabel(const std::string& type, const std::string& label) {
    if (!label.empty() && std::all_of(label.begin(), label.end(), [](char c) { return std::isdigit((unsigned char)c) != 0; }))
        return std::atoi(label.c_str());
    if (const BlockInfo* b = FindBlock(type))
        for (std::size_t i = 0; i < b->ins.size(); ++i) if (b->ins[i].label == label) return (int)i;
    return -1;
}
std::string FillNames(const std::string& base, const std::map<std::string, std::string>& slots, const std::map<std::string, std::string>& vars) {
    if (base.find('{') == std::string::npos) return base;
    std::string out;
    for (std::size_t i = 0; i < base.size(); ++i) {
        const bool slot = base.compare(i, 6, "{slot:") == 0, var = base.compare(i, 5, "{var:") == 0;
        const std::size_t e = (slot || var) ? base.find('}', i) : std::string::npos;
        if (e == std::string::npos) { out += base[i]; continue; }
        const std::string key = base.substr(i + (slot ? 6 : 5), e - i - (slot ? 6 : 5));
        const auto& m = slot ? slots : vars;
        auto it = m.find(key);
        if (it == m.end()) { out += base[i]; continue; }
        out += it->second;
        i = e;
    }
    return out;
}
std::string CanonLiteral(const VsEditGraph& g, const std::string& type, const std::string& literal) {
    VsEditGraph t;
    t.structs = g.structs;
    if (!t.declare("v", type, "object") || !t.setVarDefault(0, literal)) return literal;
    return t.vars[0].value;
}
std::string SectionLabel(const std::string& sid) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "#s%06d", SectionNumber(sid));
    return buf;
}
std::string SectionOfLabel(const std::string& label) {
    if (label.size() < 3 || label.compare(0, 2, "#s") != 0) return {};
    return "s" + std::to_string(std::atoi(label.c_str() + 2));
}
int SectionNumber(const std::string& sid) { return sid.size() > 1 && sid[0] == 's' ? std::atoi(sid.c_str() + 1) : 0; }
std::string DraftWire::Key() const {
    return kind == 'x' ? "x " + a + " " + std::to_string(pin) + " " + c : "w " + a + " " + std::to_string(pin) + " " + c + " " + std::to_string(outPin);
}

bool MakeDraft(const VsEditGraph& g, const PlanSection& ps, const Plan& plan, const std::set<std::string>& objectParts,
               const DraftNames& names, Draft& d, std::vector<Problem>& problems) {
    d = Draft{};
    const Rule& r = *ps.rule;
    auto Fail = [&](const std::string& code, const std::string& msg, int line = 0) {
        problems.push_back({code, msg, ps.label, r.file + (line > 0 ? ":" + std::to_string(line) : std::string())});
        return false;
    };
    BodyValues v = ValuesFor(ps, plan, objectParts);
    // Private variables: the name they have, or their plain name with a number only on a clash.
    std::set<std::string> taken;
    for (const auto& x : g.vars) taken.insert(x.name);
    for (const auto& kv : names.vars) taken.insert(kv.second);
    for (const PrivateVar& pv : r.vars) {
        std::string name;
        if (auto it = names.vars.find(pv.local); it != names.vars.end()) name = it->second;
        else {
            const std::string base = PrivateVarName(pv.plain);
            name = base;
            for (int k = 2; taken.count(name) && k < 1000; ++k) name = base + "_" + std::to_string(k);
        }
        taken.insert(name);
        d.vars.push_back({pv.local, name, pv.type, pv.scope, FillPlaceholders(pv.def, v)});
        v.vars[pv.local] = name;
    }
    // Functions: the name they have, or a name no Function block has yet.
    {
        std::istringstream in(r.body);
        VsEditGraph probe = g;
        for (std::string l; std::getline(in, l);) {
            const auto w = Words(Trim(l), 2, nullptr);
            if (w.size() < 2 || w[0] != "FN") continue;
            const std::string name = Trim(w[1].substr(0, w[1].find('(')));
            auto it = names.fns.find(name);
            const std::string unique = it != names.fns.end() ? it->second : VsUniqueFunctionName(probe, name);
            v.fns[name] = unique;
            VsEditNode fake; fake.id = -1; fake.type = "FunctionStart"; fake.arg = unique + "()";
            probe.nodes.push_back(fake);
        }
    }
    d.fns = v.fns;
    std::map<std::string, std::string> slots = names.slots;
    for (const Slot& s : r.slots) {
        if (s.what == "function") slots[s.cap] = v.fns.count(s.name) ? v.fns[s.name] : s.name;
        else if (!slots.count(s.cap)) slots[s.cap] = s.name;
    }
    for (const auto& kv : slots) v.slots[kv.first] = kv.second;
    std::vector<BodyOp> ops, baseOps;
    std::string err;
    if (r.hasBody) {
        if (!ExpandBody(r.body, v, ops, &err)) return Fail("write.body", "'" + r.title + "': " + err);
        BodyValues bv = v;   // the same lines with each shared thing as {slot:...} and {var:...}: the base values of the records (6.1)
        for (auto& kv : bv.slots) kv.second = "{slot:" + kv.first + "}";
        for (auto& kv : bv.vars) kv.second = "{var:" + kv.first + "}";
        ExpandBody(r.body, bv, baseOps, &err);
        if (baseOps.size() != ops.size()) baseOps = ops;
    }
    // The blocks, in the scratch graph, through the checked edits.
    VsEditGraph& s = d.s;
    std::string note;
    auto idOf = [&](const std::string& name, const BodyOp& op) {
        auto it = d.local.find(name);
        if (it == d.local.end()) { Fail("write.local", "'" + r.title + "': '" + name + "' is not a block made above.", r.bodyLine + op.line - 1); return -1; }
        return it->second;
    };
    for (std::size_t i = 0; i < ops.size(); ++i) {
        const BodyOp& op = ops[i];
        const BodyOp& bop = baseOps[i];
        const int fileLine = r.bodyLine + op.line - 1;
        switch (op.kind) {
            case 'N': case 'F': {
                const std::string type = op.kind == 'F' ? "FunctionStart" : op.b;
                if (IsBannedBlock(type)) return Fail("write.banned", "'" + r.title + "' uses '" + type + "', which rules may not use.", fileLine);
                if (d.local.count(op.a)) return Fail("write.local", "'" + r.title + "': two blocks are called '" + op.a + "'.", fileLine);
                const VsEditResult made = VsAddChecked(s, type, 0, 0);
                if (!made.ok()) return Fail("write." + made.code, "'" + r.title + "': " + made.message + ".", fileLine);
                VsEditNode* n = s.find(made.id);
                std::string arg = op.rest, barg = bop.rest;
                if (op.kind == 'F') {   // the signature, with the function's name in the graph
                    const std::string unique = v.fns.count(op.a) ? v.fns[op.a] : op.a;
                    arg = unique + op.rest.substr(op.rest.find('(') == std::string::npos ? op.rest.size() : op.rest.find('('));
                    okay::vs::FunctionSig sig;
                    if (!okay::vs::ParseFunctionSignature(arg, sig, &err)) return Fail("write.function", "'" + r.title + "': " + err, fileLine);
                    barg = arg;
                }
                n->arg = Unquote(Trim(arg));
                d.local[op.a] = made.id;
                d.order.push_back(op.a);
                d.baseArg[op.a] = Unquote(Trim(barg));
                d.basePins[op.a];
                break;
            }
            case 'D': {
                const int id = idOf(op.a, op); if (id < 0) return false;
                VsEditNode* n = s.find(id);
                const int pin = std::atoi(op.b.c_str());
                int ins = VsValuePinCount(s, *n, false);
                if (n->type == "CallFunction" && ins <= 0) {   // a function another section provides (or the person deleted: not known)
                    okay::vs::FunctionSig sig;
                    ins = VsSigFor(g, *n, sig) ? VsValuePinCount(g, *n, false) : -1;
                }
                if (pin < 0 || (ins >= 0 && pin >= ins)) return Fail("write.pin", "'" + r.title + "': '" + n->type + "' has no input #" + std::to_string(pin + 1) + ".", fileLine);
                n->pinDefault[pin] = Unquote(Trim(op.rest));
                d.basePins[op.a][pin] = Unquote(Trim(bop.rest));
                break;
            }
            case 'X': case 'W': {
                const int a = idOf(op.a, op), c = idOf(op.c, op);
                if (a < 0 || c < 0) return false;
                const VsEditResult w = op.kind == 'X' ? VsLinkExecChecked(s, a, std::atoi(op.b.c_str()), c)
                                                      : VsLinkDataChecked(s, a, std::atoi(op.b.c_str()), c, std::atoi(op.d.c_str()));
                if (!w.ok()) return Fail("write." + w.code, "'" + r.title + "': " + w.message + ".", fileLine);
                DraftWire dw;
                dw.kind = op.kind == 'X' ? 'x' : 'w';
                dw.a = op.a; dw.c = op.c; dw.pin = std::atoi(op.b.c_str()); dw.outPin = op.kind == 'W' ? std::atoi(op.d.c_str()) : 0;
                d.wires.push_back(dw);
                break;
            }
            case 'E': {
                const int id = idOf(op.b, op); if (id < 0) return false;
                const VsEditNode* n = s.find(id);
                const std::string want = VsEntryName(n->type, n->arg);
                if (Unquote(op.a) != want) return Fail("write.entry", "'" + r.title + "': the entry '" + op.a + "' should be '" + want + "'.", fileLine);
                break;
            }
            case 'T': note = op.rest; break;
            default: break;
        }
    }
    // Layout: arranged by flow from the order the blocks were made, whole numbers, framed.
    if (!s.nodes.empty()) {
        std::set<int> ids;
        for (std::size_t i = 0; i < s.nodes.size(); ++i) { s.nodes[i].x = 0; s.nodes[i].y = (float)i * 10.0f; ids.insert(s.nodes[i].id); }
        // A call of a function another section provides has its pins in the graph, not in the scratch graph: sized from there.
        auto size = [&](const VsEditNode& n) {
            okay::vs::FunctionSig sig;
            return n.type == "CallFunction" && !VsSigFor(s, n, sig) ? EstSize(g, n) : EstSize(s, n);
        };
        VsArrangeBlocks(s, ids, size, 60.0f, 24.0f);
        float maxH = 0;
        for (auto& n : s.nodes) { n.x = std::round(n.x); n.y = std::round(n.y); maxH = std::max(maxH, size(n).h); }
        bool ok = false;
        VsComment frame = VsFrameAround(s, ids, &ok, 230.0f, maxH);
        frame.x = std::round(frame.x); frame.y = std::round(frame.y); frame.w = std::round(frame.w); frame.h = std::round(frame.h);
        frame.text = note.empty() ? r.title : note;
        frame.color = (int)(std::strtoul(ShortHash(r.topic).c_str(), nullptr, 16) % 6u);
        s.comments.push_back(frame);
        d.frame = frame;
        d.hasFrame = true;
    }
    return true;
}

Setup GraphSetup(const Records& r, const std::string& section, const std::map<std::string, std::string>& answersFor) {
    Setup s;
    for (const SectionRecord& sr : r.sections) {
        SetupUse u;
        u.label = SectionLabel(sr.id);
        u.rule = sr.rule;
        u.version = sr.version;
        u.answers = sr.answers;
        if (sr.id == section) for (const auto& kv : answersFor) u.answers[kv.first] = kv.second;
        s.uses.push_back(u);
    }
    return s;
}

std::map<std::string, std::string> SlotNamesInGraph(const VsEditGraph& g, const Records& r, const Plan& plan) {
    std::map<std::string, std::string> out;
    for (const auto& sp : plan.slotProvider) {
        const PlanSection* prov = nullptr;
        for (const PlanSection& ps : plan.sections) if (ps.label == sp.second) prov = &ps;
        const std::string sid = SectionOfLabel(sp.second);
        if (!prov || sid.empty()) continue;
        for (const Slot& s : prov->rule->slots) {
            if (s.cap != sp.first) continue;
            std::string name = s.name;
            if (s.what == "var") {
                for (const VarRecord& v : r.vars)
                    if (v.key == s.cap && v.flag != "private" && std::find(v.users.begin(), v.users.end(), sid) != v.users.end()) { name = v.name; break; }
            } else if (s.what == "function") {
                if (const NodeRecord* n = r.Node(sid, s.name); n && n->state != "deleted")
                    if (const VsEditNode* b = g.find(n->id)) name = okay::vs::FunctionNameOf(b->arg);
            }
            out[s.cap] = name;
        }
    }
    return out;
}

void CanonicalOrder(VsEditGraph& g, const Records& r, const std::vector<std::string>& sectionOrder) {
    // Blocks: every live made block ranked by (section in plan order, its place in the section's records).
    std::map<int, std::pair<int, int>> rank;
    std::map<std::string, int> secRank;
    for (std::size_t i = 0; i < sectionOrder.size(); ++i) secRank[sectionOrder[i]] = (int)i;
    int k = 0;
    for (const NodeRecord& n : r.nodes) {
        if (n.state != "live") continue;
        auto it = secRank.find(n.section);
        if (it != secRank.end()) rank[n.id] = {it->second, k++};
    }
    std::vector<std::size_t> slots;
    std::vector<VsEditNode> owned;
    for (std::size_t i = 0; i < g.nodes.size(); ++i) if (rank.count(g.nodes[i].id)) { slots.push_back(i); owned.push_back(g.nodes[i]); }
    std::stable_sort(owned.begin(), owned.end(), [&](const VsEditNode& a, const VsEditNode& b) { return rank[a.id] < rank[b.id]; });
    bool moved = false;
    for (std::size_t i = 0; i < slots.size(); ++i) {
        if (g.nodes[slots[i]].id != owned[i].id) moved = true;
        g.nodes[slots[i]] = owned[i];
    }
    // Flow wires: on one exit, the made ones (in rule order) before the person's.
    std::map<std::string, int> wireRank;   // "from pin to" -> rank
    {
        std::map<std::pair<std::string, std::string>, int> idOf;
        for (const NodeRecord& n : r.nodes) if (n.state != "deleted") idOf[{n.section, n.local}] = n.id;
        int w = 0;
        for (const WireRecord& wr : r.wires) {
            if (wr.kind != 'x' || wr.state != "live") continue;
            auto a = idOf.find({wr.section, wr.a}), c = idOf.find({wr.section, wr.c});
            if (a == idOf.end() || c == idOf.end()) continue;
            wireRank[std::to_string(a->second) + " " + std::to_string(wr.pin) + " " + std::to_string(c->second)] = w++;
        }
    }
    std::map<std::pair<int, int>, std::vector<std::size_t>> byExit;
    for (std::size_t i = 0; i < g.execLinks.size(); ++i) byExit[{g.execLinks[i].from, g.execLinks[i].pin}].push_back(i);
    for (const auto& kv : byExit) {
        if (kv.second.size() < 2) continue;
        std::vector<VsExecLink> ws;
        for (std::size_t i : kv.second) ws.push_back(g.execLinks[i]);
        auto rk = [&](const VsExecLink& l) {
            auto it = wireRank.find(std::to_string(l.from) + " " + std::to_string(l.pin) + " " + std::to_string(l.to));
            return it == wireRank.end() ? 1 << 30 : it->second;
        };
        std::stable_sort(ws.begin(), ws.end(), [&](const VsExecLink& a, const VsExecLink& b) { return rk(a) < rk(b); });
        for (std::size_t j = 0; j < ws.size(); ++j) g.execLinks[kv.second[j]] = ws[j];
    }
    if (moved) g.dirty = true;
}

void Gate(const std::string& before, const std::string& after, const std::string& path, const std::set<int>& owned,
          const std::vector<std::set<int>>& entryGroups, std::vector<Problem>& out) {
    auto gate = [&](const std::string& code, const std::string& msg) { out.push_back({code, msg, {}, {}}); };
    // 1. The game reads it.
    std::string perr;
    if (!okay::vs::NodeGraph::Parse(after, &perr)) gate("gate.parse", "The game cannot read the result: " + perr);
    // 2. No new problem on a block OkayBuilder owns (or on the whole graph); old problems and the person's blocks never block. A made
    // block's problem is known by its section and local name, so a block rebuilt as another type (a new id) that has the problem its
    // predecessor had (an event whose wire the person cut does nothing, before and after) is not a new problem.
    {
        auto keys = [&](const std::string& text) {
            VsEditGraph m;
            m.path = path;
            m.fromText(text);
            std::map<int, std::string> k;
            for (const NodeRecord& n : ReadRecords(m).nodes) if (n.state != "deleted") k[n.id] = n.section + "/" + n.local;
            return k;
        };
        const std::map<int, std::string> kb = keys(before), ka = keys(after);
        auto key = [](const std::map<int, std::string>& k, const okay::vs::VsIssue& i) {
            auto it = k.find(i.node);
            return it != k.end() ? it->second + "|" + i.code : std::to_string(i.node) + "|" + i.code + "|" + i.message;
        };
        std::set<std::string> was;
        for (const okay::vs::VsIssue& i : okay::vs::ValidateGraphText(before)) was.insert(key(kb, i));
        for (const okay::vs::VsIssue& i : okay::vs::ValidateGraphText(after)) {
            if (was.count(key(ka, i))) continue;
            if (i.node < 0 || owned.count(i.node)) gate("gate.problem", "A made block has a problem" + (i.code.empty() ? std::string() : " (" + i.code + ")") +
                                                                       ": #" + std::to_string(i.node) + " " + i.message);
        }
    }
    VsEditGraph work;
    work.path = path;
    work.fromText(after);
    // 3. No banned block among the made ones.
    for (int id : owned) if (const VsEditNode* n = work.find(id); n && IsBannedBlock(n->type)) gate("gate.banned", "'" + n->type + "' was made, and rules may not use it.");
    // 4. Save, load, save gives the same text.
    {
        const std::string back = work.toText();
        if (back != after) {
            std::istringstream a(after), b(back);
            std::string la, lb;
            int line = 0;
            while (true) { ++line; const bool ga = (bool)std::getline(a, la), gb = (bool)std::getline(b, lb); if ((!ga && !gb) || la != lb || ga != gb) break; }
            gate("gate.roundtrip", "Saving, loading and saving the result does not give the same text (line " + std::to_string(line) + ": '" + la + "' became '" + lb + "').");
        }
    }
    // 6. Event blocks in plan order.
    {
        std::map<int, std::size_t> sectionOf;
        for (std::size_t k = 0; k < entryGroups.size(); ++k) for (int id : entryGroups[k]) sectionOf[id] = k;
        std::size_t last = 0;
        for (const VsEditNode& n : work.nodes) {
            auto it = sectionOf.find(n.id);
            if (it == sectionOf.end() || VsEntryName(n.type, n.arg).empty()) continue;
            if (it->second < last) { gate("gate.order", "The event blocks are not in the plan's order."); break; }
            last = it->second;
        }
    }
}

} // namespace detail

namespace {
using namespace detail;

struct Writer {
    VsEditGraph& g;
    const Plan& plan;
    const std::set<std::string>& objectParts;
    BuildResult& res;
    Records& rec;
    std::map<std::string, std::string> slotNames;   // capability -> its name in the graph
    std::set<std::string> adopted;
    std::map<std::string, std::string> sidOf;       // plan label -> section id
    bool Fail(const std::string& code, const std::string& msg, const PlanSection& ps, int line = 0) {
        res.problems.push_back({code, msg, ps.label, ps.rule->file + (line > 0 ? ":" + std::to_string(line) : std::string())});
        return false;
    }
    float Bottom() const {
        float b = -1e9f;
        for (const auto& n : g.nodes) b = std::max(b, n.y + EstSize(g, n).h);
        for (const auto& c : g.comments) b = std::max(b, c.y + c.h);
        return b;
    }
    float Left() const {
        float l = 1e9f;
        for (const auto& n : g.nodes) l = std::min(l, n.x);
        for (const auto& c : g.comments) l = std::min(l, c.x);
        return l > 1e8f ? 40.0f : l;
    }
    int VarIndex(const std::string& name, const std::string& scope) const {
        for (std::size_t i = 0; i < g.vars.size(); ++i) if (g.vars[i].name == name && (scope.empty() || g.vars[i].scope == scope)) return (int)i;
        return -1;
    }
    bool Declare(const std::string& name, const std::string& type, const std::string& scope, const std::string& literal, const PlanSection& ps,
                 bool& wasAdopted) {
        wasAdopted = false;
        for (const auto& v : g.vars)
            if (v.name == name) {
                if (v.type == type && v.scope == scope) { wasAdopted = true; return true; }   // the person's own: adopted, never overwritten
                return Fail("write.var.clash", "This graph already has a " + v.scope + " " + v.type + " variable '" + name + "'; '" + ps.rule->title +
                                               "' needs a " + scope + " " + type + " one with that name.", ps);
            }
        std::string err;
        if (!g.declare(name, type, scope, &err)) return Fail("write.var", "'" + ps.rule->title + "': " + err, ps);
        if (!literal.empty() && !g.setVarDefault(g.vars.size() - 1, literal, &err)) return Fail("write.var", "'" + ps.rule->title + "': the start value: " + err, ps);
        return true;
    }

    bool Section(const PlanSection& ps, const std::string& sid) {
        const Rule& r = *ps.rule;
        BodyValues v = ValuesFor(ps, plan, objectParts);
        // Shared variables this section provides: declared once (an equal variable of the person's is adopted).
        for (const Slot& s : r.slots) {
            if (s.what != "var") continue;
            const std::string lit = FillPlaceholders(s.def, v);
            bool ad = false;
            if (!Declare(s.name, s.type, s.scope, lit, ps, ad)) return false;
            if (ad) adopted.insert(s.cap);
            slotNames[s.cap] = s.name;
        }
        DraftNames names;
        names.slots = slotNames;
        Draft d;
        if (!MakeDraft(g, ps, plan, objectParts, names, d, res.problems)) return false;
        for (const DraftVar& dv : d.vars) {
            bool ad = false;
            if (!Declare(dv.name, dv.type, dv.scope, dv.literal, ps, ad)) return false;
            rec.vars.push_back({dv.local, dv.scope, dv.name, {sid}, dv.literal, "private"});
        }
        for (const Slot& s : r.slots) {
            if (s.what == "function") slotNames[s.cap] = d.fns.count(s.name) ? d.fns[s.name] : s.name;
            else if (s.what == "event") slotNames[s.cap] = s.name;
        }
        BuiltSection bs; bs.id = sid; bs.label = ps.label; bs.rule = r.id;
        rec.sections.push_back({sid, r.id, r.version, ps.answers, ps.parts});
        if (!d.s.nodes.empty()) {
            const float top = g.nodes.empty() && g.comments.empty() ? 40.0f : std::round(Bottom() + 80.0f);
            const VsMergeResult m = VsMergeFragment(g, d.s, d.frame.x, d.frame.y, Left(), top, false);
            const VsComment& placed = g.comments.back();
            bs.frameText = placed.text;
            for (const std::string& name : d.order) {
                const int gid = m.ids.at(d.local[name]);
                bs.blocks.push_back(gid);
                NodeRecord nr;
                nr.id = gid; nr.section = sid; nr.local = name; nr.type = g.find(gid)->type; nr.state = "live";
                nr.baseArg = d.baseArg[name]; nr.basePins = d.basePins[name];
                rec.nodes.push_back(nr);
            }
            for (const DraftWire& w : d.wires) {
                WireRecord wr;
                wr.section = sid; wr.kind = w.kind; wr.a = w.a; wr.c = w.c; wr.pin = w.pin; wr.outPin = w.outPin; wr.state = "live";
                rec.wires.push_back(wr);
            }
            FrameRecord fr;
            fr.section = sid; fr.index = (int)g.comments.size() - 1;
            fr.x = VsCoord(placed.x); fr.y = VsCoord(placed.y); fr.w = VsCoord(placed.w); fr.h = VsCoord(placed.h);
            fr.text = placed.text; fr.hash = ShortHash(FrameLine(placed));
            rec.frames.push_back(fr);
        }
        g.dirty = true;
        res.sections.push_back(bs);
        return true;
    }

    bool All() {
        slotNames = SlotNamesInGraph(g, rec, plan);
        for (const PlanSection& ps : plan.sections) {
            if (const std::string old = SectionOfLabel(ps.label); !old.empty()) { sidOf[ps.label] = old; continue; }   // already in the graph
            const std::string sid = "s" + std::to_string(g.nextSection++);
            sidOf[ps.label] = sid;
            if (!Section(ps, sid)) return false;
        }
        // One `var` record per shared variable: its capability, scope, name, the sections using it and its start value.
        for (const auto& sp : plan.slotProvider) {
            const PlanSection* prov = nullptr;
            for (const PlanSection& ps : plan.sections) if (ps.label == sp.second) prov = &ps;
            if (!prov) continue;
            for (const Slot& s : prov->rule->slots) {
                if (s.cap != sp.first || s.what != "var") continue;
                std::vector<std::string> users;
                for (const PlanSection& ps : plan.sections) {
                    bool uses = ps.label == sp.second;
                    for (const Requirement& q : ps.rule->requirements) if (q.cap == s.cap) uses = true;
                    if (uses) users.push_back(sidOf[ps.label]);
                }
                const std::string provSid = sidOf[sp.second];
                VarRecord* old = nullptr;
                for (VarRecord& v : rec.vars)
                    if (v.key == s.cap && v.flag != "private" && std::find(v.users.begin(), v.users.end(), provSid) != v.users.end()) old = &v;
                if (old) {   // a provider already in the graph: new users join its record
                    for (const std::string& u : users) if (std::find(old->users.begin(), old->users.end(), u) == old->users.end()) old->users.push_back(u);
                    continue;
                }
                const int vi = VarIndex(slotNames.count(s.cap) ? slotNames[s.cap] : s.name, s.scope);
                VarRecord vr;
                vr.key = s.cap; vr.scope = s.scope; vr.name = slotNames.count(s.cap) ? slotNames[s.cap] : s.name; vr.users = users;
                vr.def = vi >= 0 ? g.vars[(std::size_t)vi].value : std::string();
                vr.flag = adopted.count(s.cap) ? "adopted" : "";
                rec.vars.push_back(vr);
            }
        }
        return true;
    }
};

std::vector<std::string> PlanSids(const Plan& plan, const std::map<std::string, std::string>& sidOf) {
    std::vector<std::string> out;
    for (const PlanSection& ps : plan.sections) if (auto it = sidOf.find(ps.label); it != sidOf.end()) out.push_back(it->second);
    return out;
}

/// Write the whole plan into a graph made from `startText`. The graph's text after it is in `res.text`.
bool WriteFrom(const std::string& startText, const std::string& path, const Plan& plan, const std::set<std::string>& objectParts,
               VsEditGraph& out, BuildResult& res, Records& rec, std::vector<std::string>& order) {
    out = VsEditGraph();
    out.path = path;
    out.fromText(startText);
    rec = ReadRecords(out);
    Writer w{out, plan, objectParts, res, rec, {}, {}, {}};
    if (!w.All()) return false;
    order = PlanSids(plan, w.sidOf);
    WriteRecords(out, rec);
    CanonicalOrder(out, rec, order);
    res.text = out.toText();
    return true;
}

} // namespace

BuildResult Build(VsEditGraph& g, const Plan& plan, const std::set<std::string>& objectParts) {
    BuildResult res;
    if (!plan.ok()) { res.problems = plan.problems; return res; }
    const std::string before = g.toText();
    VsEditGraph work;
    Records rec;
    std::vector<std::string> order;
    if (!WriteFrom(before, g.path, plan, objectParts, work, res, rec, order)) return res;
    // ---- The gate (4.1). Nothing is kept unless every check passes.
    std::set<int> owned;
    std::map<std::string, std::set<int>> bySection;
    for (const NodeRecord& n : rec.nodes) if (n.state == "live") { owned.insert(n.id); bySection[n.section].insert(n.id); }
    std::vector<std::set<int>> groups;
    for (const std::string& sid : order) groups.push_back(bySection[sid]);
    Gate(before, res.text, g.path, owned, groups, res.problems);
    // 5. The same build twice gives the same text.
    {
        BuildResult second;
        VsEditGraph twice;
        Records r2;
        std::vector<std::string> o2;
        if (!WriteFrom(before, g.path, plan, objectParts, twice, second, r2, o2) || second.text != res.text)
            res.problems.push_back({"gate.repeat", "Building the same setup twice gave two different graphs.", {}, {}});
    }
    if (!res.problems.empty()) { res.sections.clear(); res.text.clear(); return res; }
    const std::string path = g.path;
    g.fromText(res.text);
    g.path = path;
    g.dirty = true;
    res.ok = true;
    res.parts = plan.parts;
    return res;
}

BuildResult BuildSetup(VsEditGraph& g, const std::string& setupText, const std::set<std::string>& objectParts) {
    BuildResult res;
    Setup setup;
    if (!ParseSetup(setupText, setup, res.problems)) return res;
    // The graph's own sections take part, so a capability they give is not added twice and their claims count.
    Setup full = GraphSetup(ReadRecords(g));
    for (const SetupUse& u : setup.uses) full.uses.push_back(u);
    const Plan plan = Resolve(full, objectParts);
    return Build(g, plan, objectParts);
}

} // namespace okay::vs::builder
