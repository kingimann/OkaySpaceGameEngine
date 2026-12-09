// OkayBuilder (docs/design/okaybuilder.md 4, 5, 6.1, 7.1): the resolver (a setup becomes a plan), the writer (a plan becomes
// blocks, wires, variables and functions through VsEditGraph's checked edits), the layout (one framed lane per section), the
// `#ob` records, and the gate (4.1). Pure: no clock, no random, sorted containers, so a setup always gives the same text.
// Written for this project from the design note.
#include "okay/VisualScript/Builder/OkayBuilder.hpp"
#include "okay/VisualScript/VsEditGraph.hpp"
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

std::string Join(const std::vector<std::string>& v, const char* sep) {
    std::string s;
    for (const std::string& x : v) s += (s.empty() ? "" : sep) + x;
    return s;
}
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

/// The values a section's body and claims are filled from.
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

} // namespace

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

// ---- The writer
namespace {

/// A short hash of a text as four hex digits (the frame record's check, 6.1), from the engine's one string hash.
std::string ShortHash(const std::string& s) {
    const okay::StringId::Value h = okay::StringId::HashOf(s);
    char buf[8];
    std::snprintf(buf, sizeof buf, "%04x", (unsigned)((h ^ (h >> 16) ^ (h >> 32) ^ (h >> 48)) & 0xffffu));
    return buf;
}
/// The estimated size of a block on the canvas; every generated layout uses these numbers. Measured from the Visual Script app's
/// drawing of the first rules' blocks (a title, a text field when the block has one, one row for flow, then a row per input; the
/// outputs sit beside them): Key Held 101 units high, Add Scene Var 142, On Area Entered 86, all 230 wide or less.
VsBlockSize EstSize(const VsEditGraph& g, const VsEditNode& n) {
    const int ins = std::max(0, VsValuePinCount(g, n, false)), outs = std::max(0, VsValuePinCount(g, n, true));
    const int exits = std::max(0, VsExitCount(n));
    const bool flow = exits > 0 || VsHasFlowIn(n);
    const int rows = std::max({(flow ? 1 : 0) + ins, outs, exits, 1});
    const BlockInfo* b = FindBlock(n.type);
    const bool field = (b && b->param != 0) || !n.arg.empty();
    return {230.0f, 64.0f + (field ? 30.0f : 0.0f) + 26.0f * (float)rows};
}
/// One `key=value;...` text with \ escapes for ; = and \.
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
std::string PinLabel(const std::string& type, int pin) {
    if (const BlockInfo* b = FindBlock(type); b && pin >= 0 && pin < (int)b->ins.size() && !b->ins[(std::size_t)pin].label.empty())
        return b->ins[(std::size_t)pin].label;
    return std::to_string(pin);
}

struct Writer {
    VsEditGraph& g;
    const Plan& plan;
    const std::set<std::string>& objectParts;
    BuildResult& res;
    std::map<std::string, std::string> slotNames;   // capability -> its name in the graph
    std::set<std::string> adopted;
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
        std::vector<std::string> markLines;
        // Shared variables this section provides: declared once (an equal variable of the person's is adopted).
        for (const Slot& s : r.slots) {
            if (s.what == "var") {
                const std::string lit = FillPlaceholders(s.def, v);
                bool ad = false;
                if (!Declare(s.name, s.type, s.scope, lit, ps, ad)) return false;
                if (ad) adopted.insert(s.cap);
                slotNames[s.cap] = s.name;
            } else if (s.what == "event") slotNames[s.cap] = s.name;
        }
        // Private variables: named from the rule's own words, a number only on a clash.
        for (const PrivateVar& pv : r.vars) {
            const std::string base = PrivateVarName(pv.plain);
            std::string name = base;
            for (int k = 2; VarIndex(name, "") >= 0 && k < 1000; ++k) name = base + "_" + std::to_string(k);
            bool ad = false;
            std::string lit = FillPlaceholders(pv.def, v);
            if (!Declare(name, pv.type, pv.scope, lit, ps, ad)) return false;
            v.vars[pv.local] = name;
            markLines.push_back("#ob var " + pv.local + " " + pv.scope + " " + name + " " + sid + " " + okay::vs::QuoteText(lit) + " private");
        }
        // Functions: each FN gets a name no Function block has yet.
        {
            std::istringstream in(r.body);
            VsEditGraph probe = g;
            for (std::string l; std::getline(in, l);) {
                const auto w = Words(Trim(l), 2, nullptr);
                if (w.size() < 2 || w[0] != "FN") continue;
                const std::string name = Trim(w[1].substr(0, w[1].find('(')));
                const std::string unique = VsUniqueFunctionName(probe, name);
                v.fns[name] = unique;
                VsEditNode fake; fake.id = -1; fake.type = "FunctionStart"; fake.arg = unique + "()";
                probe.nodes.push_back(fake);
            }
            for (const Slot& s : r.slots) if (s.what == "function") slotNames[s.cap] = v.fns.count(s.name) ? v.fns[s.name] : s.name;
        }
        for (const auto& kv : slotNames) v.slots[kv.first] = kv.second;
        std::vector<BodyOp> ops, baseOps;
        std::string err;
        if (r.hasBody) {
            if (!ExpandBody(r.body, v, ops, &err)) return Fail("write.body", "'" + r.title + "': " + err, ps);
            BodyValues bv = v;   // the same lines with each shared thing as {slot:...} and {var:...}: the base values of the records (6.1)
            for (auto& kv : bv.slots) kv.second = "{slot:" + kv.first + "}";
            for (auto& kv : bv.vars) kv.second = "{var:" + kv.first + "}";
            ExpandBody(r.body, bv, baseOps, &err);
            if (baseOps.size() != ops.size()) baseOps = ops;
        }
        // The blocks, in a scratch graph, through the checked edits.
        VsEditGraph s;
        std::map<std::string, int> local;    // local name -> scratch id
        std::vector<std::string> order;      // locals in the order they were made
        std::string note;
        auto idOf = [&](const std::string& name, const BodyOp& op) {
            auto it = local.find(name);
            if (it == local.end()) { Fail("write.local", "'" + r.title + "': '" + name + "' is not a block made above.", ps, r.bodyLine + op.line - 1); return -1; }
            return it->second;
        };
        struct Wire { char kind; std::string a, b, c, d; };
        std::vector<Wire> wires;
        std::map<std::string, std::pair<std::string, std::map<int, std::string>>> base;   // local -> (base arg, base pins)
        for (std::size_t i = 0; i < ops.size(); ++i) {
            const BodyOp& op = ops[i];
            const BodyOp& bop = baseOps[i];
            const int fileLine = r.bodyLine + op.line - 1;
            switch (op.kind) {
                case 'N': case 'F': {
                    const std::string type = op.kind == 'F' ? "FunctionStart" : op.b;
                    if (IsBannedBlock(type)) return Fail("write.banned", "'" + r.title + "' uses '" + type + "', which rules may not use.", ps, fileLine);
                    if (local.count(op.a)) return Fail("write.local", "'" + r.title + "': two blocks are called '" + op.a + "'.", ps, fileLine);
                    const VsEditResult made = VsAddChecked(s, type, 0, 0);
                    if (!made.ok()) return Fail("write." + made.code, "'" + r.title + "': " + made.message + ".", ps, fileLine);
                    VsEditNode* n = s.find(made.id);
                    std::string arg = op.rest, barg = bop.rest;
                    if (op.kind == 'F') {   // the signature, with the function's name in the graph
                        const std::string unique = v.fns.count(op.a) ? v.fns[op.a] : op.a;
                        arg = unique + op.rest.substr(op.rest.find('(') == std::string::npos ? op.rest.size() : op.rest.find('('));
                        okay::vs::FunctionSig sig;
                        if (!okay::vs::ParseFunctionSignature(arg, sig, &err)) return Fail("write.function", "'" + r.title + "': " + err, ps, fileLine);
                        barg = arg;
                    }
                    n->arg = Unquote(Trim(arg));
                    local[op.a] = made.id;
                    order.push_back(op.a);
                    base[op.a].first = Unquote(Trim(barg));
                    break;
                }
                case 'D': {
                    const int id = idOf(op.a, op); if (id < 0) return false;
                    VsEditNode* n = s.find(id);
                    const int pin = std::atoi(op.b.c_str());
                    const int ins = VsValuePinCount(s, *n, false);
                    if (pin < 0 || (ins >= 0 && pin >= ins)) return Fail("write.pin", "'" + r.title + "': '" + n->type + "' has no input #" + std::to_string(pin + 1) + ".", ps, fileLine);
                    n->pinDefault[pin] = Unquote(Trim(op.rest));
                    base[op.a].second[pin] = Unquote(Trim(bop.rest));
                    break;
                }
                case 'X': case 'W': {
                    const int a = idOf(op.a, op), c = idOf(op.c, op);
                    if (a < 0 || c < 0) return false;
                    const VsEditResult w = op.kind == 'X' ? VsLinkExecChecked(s, a, std::atoi(op.b.c_str()), c)
                                                          : VsLinkDataChecked(s, a, std::atoi(op.b.c_str()), c, std::atoi(op.d.c_str()));
                    if (!w.ok()) return Fail("write." + w.code, "'" + r.title + "': " + w.message + ".", ps, fileLine);
                    wires.push_back({op.kind, op.a, op.b, op.c, op.d});
                    break;
                }
                case 'E': {
                    const int id = idOf(op.b, op); if (id < 0) return false;
                    const VsEditNode* n = s.find(id);
                    const std::string want = VsEntryName(n->type, n->arg);
                    if (Unquote(op.a) != want) return Fail("write.entry", "'" + r.title + "': the entry '" + op.a + "' should be '" + want + "'.", ps, fileLine);
                    break;
                }
                case 'T': note = op.rest; break;
                default: break;
            }
        }
        // Layout: arranged by flow from the order the blocks were made, whole numbers, framed.
        BuiltSection bs; bs.id = sid; bs.label = ps.label; bs.rule = r.id;
        if (!s.nodes.empty()) {
            std::set<int> ids;
            for (std::size_t i = 0; i < s.nodes.size(); ++i) { s.nodes[i].x = 0; s.nodes[i].y = (float)i * 10.0f; ids.insert(s.nodes[i].id); }
            VsArrangeBlocks(s, ids, [&](const VsEditNode& n) { return EstSize(s, n); }, 60.0f, 24.0f);
            float maxH = 0;
            for (auto& n : s.nodes) { n.x = std::round(n.x); n.y = std::round(n.y); maxH = std::max(maxH, EstSize(s, n).h); }
            bool ok = false;
            VsComment frame = VsFrameAround(s, ids, &ok, 230.0f, maxH);
            frame.x = std::round(frame.x); frame.y = std::round(frame.y); frame.w = std::round(frame.w); frame.h = std::round(frame.h);
            frame.text = note.empty() ? r.title : note;
            frame.color = (int)(std::strtoul(ShortHash(r.topic).c_str(), nullptr, 16) % 6u);
            s.comments.push_back(frame);
            const float top = g.nodes.empty() && g.comments.empty() ? 40.0f : std::round(Bottom() + 80.0f);
            const VsMergeResult m = VsMergeFragment(g, s, frame.x, frame.y, Left(), top, false);
            const VsComment& placed = g.comments.back();
            const std::string frameLine = "comment " + std::to_string(VsCoord(placed.x)) + " " + std::to_string(VsCoord(placed.y)) + " " +
                                          std::to_string(VsCoord(placed.w)) + " " + std::to_string(VsCoord(placed.h)) + " " +
                                          std::to_string(placed.color) + " " + VsQuoted(placed.text);
            bs.frameText = placed.text;
            for (const std::string& name : order) {
                const int gid = m.ids.at(local[name]);
                bs.blocks.push_back(gid);
                const VsEditNode* n = g.find(gid);
                std::map<std::string, std::string> pins;
                for (const auto& pv : base[name].second) pins[PinLabel(n->type, pv.first)] = pv.second;
                markLines.push_back("#ob node " + std::to_string(gid) + " " + sid + " " + name + " " + n->type + " live " +
                                    okay::vs::QuoteText(base[name].first) + " " + okay::vs::QuoteText(Pairs(pins)));
            }
            for (const Wire& w : wires)
                markLines.push_back(w.kind == 'X' ? "#ob wire " + sid + " x " + w.a + " " + w.b + " " + w.c + " live"
                                                  : "#ob wire " + sid + " w " + w.a + " " + w.b + " " + w.c + " " + w.d + " live");
            markLines.push_back("#ob frame " + sid + " " + std::to_string(g.comments.size() - 1) + " " + std::to_string(VsCoord(placed.x)) + " " +
                                std::to_string(VsCoord(placed.y)) + " " + std::to_string(VsCoord(placed.w)) + " " + std::to_string(VsCoord(placed.h)) + " " +
                                okay::vs::QuoteText(placed.text) + " " + ShortHash(frameLine));
        }
        std::vector<std::string> sectionLine = {"#ob section " + sid + " " + r.id + " " + std::to_string(r.version) + " " + okay::vs::QuoteText(Pairs(ps.answers)) +
                                                " parts " + (ps.parts.empty() ? std::string("-") : Join(ps.parts, ","))};
        for (const std::string& l : sectionLine) g.keptLines.push_back(l);
        for (const std::string& l : markLines) g.keptLines.push_back(l);
        g.dirty = true;
        res.sections.push_back(bs);
        return true;
    }

    bool All() {
        std::map<std::string, std::string> sectionIdOf;   // label -> sN
        for (const PlanSection& ps : plan.sections) {
            const std::string sid = "s" + std::to_string(g.nextSection++);
            sectionIdOf[ps.label] = sid;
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
                    if (uses) users.push_back(sectionIdOf[ps.label]);
                }
                const int vi = VarIndex(s.name, s.scope);
                const std::string def = vi >= 0 ? g.vars[(std::size_t)vi].value : std::string();
                g.keptLines.push_back("#ob var " + s.cap + " " + s.scope + " " + s.name + " " + Join(users, ",") + " " + okay::vs::QuoteText(def) +
                                      (adopted.count(s.cap) ? " adopted" : ""));
            }
        }
        return true;
    }
};

/// Write the whole plan into a graph made from `startText`. The graph's text after it is in `res.text`.
bool WriteFrom(const std::string& startText, const std::string& path, const Plan& plan, const std::set<std::string>& objectParts,
               VsEditGraph& out, BuildResult& res) {
    out = VsEditGraph();
    out.path = path;
    out.fromText(startText);
    Writer w{out, plan, objectParts, res, {}, {}};
    if (!w.All()) return false;
    res.text = out.toText();
    return true;
}

} // namespace

BuildResult Build(VsEditGraph& g, const Plan& plan, const std::set<std::string>& objectParts) {
    BuildResult res;
    if (!plan.ok()) { res.problems = plan.problems; return res; }
    const std::string before = g.toText();
    VsEditGraph work;
    if (!WriteFrom(before, g.path, plan, objectParts, work, res)) return res;
    // ---- The gate (4.1). Nothing is kept unless every check passes.
    auto gate = [&](const std::string& code, const std::string& msg) { res.problems.push_back({code, msg, {}, {}}); };
    std::set<int> owned;
    for (const BuiltSection& s : res.sections) owned.insert(s.blocks.begin(), s.blocks.end());
    // 1. The game reads it.
    std::string perr;
    if (!okay::vs::NodeGraph::Parse(res.text, &perr)) gate("gate.parse", "The game cannot read the result: " + perr);
    // 2. No new problem on a block OkayBuilder made (or on the whole graph); old problems and the person's blocks never block.
    {
        std::set<std::string> was;
        for (const okay::vs::VsIssue& i : okay::vs::ValidateGraphText(before)) was.insert(std::to_string(i.node) + "|" + i.code + "|" + i.message);
        for (const okay::vs::VsIssue& i : okay::vs::ValidateGraphText(res.text)) {
            if (was.count(std::to_string(i.node) + "|" + i.code + "|" + i.message)) continue;
            if (i.node < 0 || owned.count(i.node)) gate("gate.problem", "A made block has a problem" + (i.code.empty() ? std::string() : " (" + i.code + ")") +
                                                                       ": #" + std::to_string(i.node) + " " + i.message);
        }
    }
    // 3. No banned block among the made ones.
    for (int id : owned) if (const VsEditNode* n = work.find(id); n && IsBannedBlock(n->type)) gate("gate.banned", "'" + n->type + "' was made, and rules may not use it.");
    // 4. Save, load, save gives the same text.
    {
        VsEditGraph again; again.path = g.path; again.fromText(res.text);
        const std::string back = again.toText();
        if (back != res.text) {
            std::istringstream a(res.text), b(back);
            std::string la, lb;
            int line = 0;
            while (true) { ++line; const bool ga = (bool)std::getline(a, la), gb = (bool)std::getline(b, lb); if ((!ga && !gb) || la != lb || ga != gb) break; }
            gate("gate.roundtrip", "Saving, loading and saving the result does not give the same text (line " + std::to_string(line) + ": '" + la + "' became '" + lb + "').");
        }
    }
    // 5. The same build twice gives the same text.
    {
        BuildResult second;
        VsEditGraph twice;
        if (!WriteFrom(before, g.path, plan, objectParts, twice, second) || second.text != res.text) gate("gate.repeat", "Building the same setup twice gave two different graphs.");
    }
    // 6. Event blocks in plan order.
    {
        std::map<int, std::size_t> sectionOf;
        for (std::size_t k = 0; k < res.sections.size(); ++k) for (int id : res.sections[k].blocks) sectionOf[id] = k;
        std::size_t last = 0;
        for (const VsEditNode& n : work.nodes) {
            auto it = sectionOf.find(n.id);
            if (it == sectionOf.end() || VsEntryName(n.type, n.arg).empty()) continue;
            if (it->second < last) { gate("gate.order", "The event blocks are not in the plan's order."); break; }
            last = it->second;
        }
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
    const Plan plan = Resolve(setup, objectParts);
    return Build(g, plan, objectParts);
}

} // namespace okay::vs::builder
