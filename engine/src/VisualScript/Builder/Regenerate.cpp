// OkayBuilder (docs/design/okaybuilder.md 6.2 - 6.5, 7.1): regeneration that keeps the person's changes. A section is rebuilt by a
// three-way comparison per unit (one block's type, its text field, one typed value, one generated wire, one variable's start value,
// the frame's text, the frame's size): MINE is the graph now, BASE the stored record, NEW a fresh generation in a scratch graph.
// Deleted blocks stay deleted (tombstones), released blocks are never made twice, a block with a wire of the person's on any side is
// never removed silently, shared variables are found by their capability, frames only grow, and new blocks are placed with the
// fresh layout's collision rule. Every result passes the same gate as a fresh build before it is kept. Written for this project from
// the design note (three-way comparison is a general published idea; no outside code).
#include "BuildDetail.hpp"

#include <algorithm>
#include <cmath>

namespace okay::vs::builder {

using namespace detail;
using qb_detail::Trim;
using qb_detail::Unquote;

int Analysis::EditedUnits() const {
    int n = 0;
    for (const SectionState& s : sections) n += (int)s.edits.size();
    return n;
}

namespace {

std::string Title(const std::string& type) {
    const BlockInfo* b = FindBlock(type);
    return b && !b->title.empty() ? b->title : type;
}
std::string Shown(const std::string& v) { return v.empty() ? "(empty)" : v; }

/// A variable record whose name is not in the graph any more, found again by what its blocks name now (a rename made by an
/// editor that keeps but does not maintain the records). The record follows; nothing in the graph changes.
void FollowRenames(const VsEditGraph& g, Records& rec) {
    for (VarRecord& v : rec.vars) {
        bool there = false;
        for (const auto& x : g.vars) if (x.name == v.name && x.scope == v.scope) there = true;
        if (there) continue;
        const std::string want = v.flag == "private" ? "{var:" + v.key + "}" : "{slot:" + v.key + "}";
        std::set<std::string> now;
        for (const NodeRecord& n : rec.nodes) {
            if (n.state != "live" || n.baseArg != want) continue;
            if (v.flag == "private" && (v.users.empty() || n.section != v.users[0])) continue;
            if (const VsEditNode* b = g.find(n.id)) now.insert(b->arg);
        }
        if (now.size() != 1) continue;
        for (const auto& x : g.vars) if (x.name == *now.begin() && x.scope == v.scope) v.name = x.name;
    }
}

/// The graph with its records, plan and names.
struct Loaded {
    Records rec;
    Plan plan;
    std::vector<std::string> order;                                   // section ids in plan order
    std::map<std::string, std::string> slots;                         // capability -> name now
    std::map<std::string, std::map<std::string, std::string>> vars;   // section -> private local -> name now
};
Loaded Load(const VsEditGraph& g, const std::string& section = {}, const std::map<std::string, std::string>& answers = {},
            const std::set<std::string>& objectParts = {}) {
    Loaded L;
    L.rec = ReadRecords(g);
    FollowRenames(g, L.rec);
    L.plan = Resolve(GraphSetup(L.rec, section, answers), objectParts);
    for (const PlanSection& ps : L.plan.sections) if (const std::string sid = SectionOfLabel(ps.label); !sid.empty()) L.order.push_back(sid);
    if (!L.plan.ok() || L.order.size() != L.rec.sections.size()) { L.order.clear(); for (const SectionRecord& s : L.rec.sections) L.order.push_back(s.id); }
    L.slots = SlotNamesInGraph(g, L.rec, L.plan);
    for (const VarRecord& v : L.rec.vars) if (v.flag == "private" && v.users.size() == 1) L.vars[v.users[0]][v.key] = v.name;
    return L;
}
const PlanSection* PlanOf(const Plan& plan, const std::string& sid) {
    for (const PlanSection& ps : plan.sections) if (ps.label == SectionLabel(sid)) return &ps;
    return nullptr;
}

/// One section's view of the graph: which block each local is, which wires are its own, and the person's changes on each block.
struct View {
    const VsEditGraph& g;
    const Loaded& L;
    std::string sid;
    std::map<std::string, int> idOf;   // local -> block id (live and released blocks that exist)
    std::set<std::string> own;         // "x <from> <pin> <to>" / "w <consumer> <in> <producer> <out>" of the section's live wires
    View(const VsEditGraph& gg, const Loaded& l, const std::string& s) : g(gg), L(l), sid(s) {
        for (const NodeRecord& n : L.rec.nodes) if (n.section == sid && n.state != "deleted" && g.find(n.id)) idOf[n.local] = n.id;
        for (const WireRecord& w : L.rec.wires) {
            if (w.section != sid || w.state != "live" || !idOf.count(w.a) || !idOf.count(w.c)) continue;
            own.insert(w.kind == 'x' ? "x " + std::to_string(idOf[w.a]) + " " + std::to_string(w.pin) + " " + std::to_string(idOf[w.c])
                                     : "w " + std::to_string(idOf[w.a]) + " " + std::to_string(w.pin) + " " + std::to_string(idOf[w.c]) + " " + std::to_string(w.outPin));
        }
    }
    std::string Fill(const std::string& base) const {
        auto it = L.vars.find(sid);
        static const std::map<std::string, std::string> none;
        return FillNames(base, L.slots, it == L.vars.end() ? none : it->second);
    }
    std::string Name(int id) const { const VsEditNode* n = g.find(id); return n ? "'" + Title(n->type) + "' (#" + std::to_string(id) + ")" : "#" + std::to_string(id); }
    /// The wires on block `id` that are not the section's own (a wire with an end of the person's, or one they drew), in words.
    std::vector<std::string> HandWires(int id) const {
        std::vector<std::string> out;
        for (const auto& l : g.execLinks) {
            if (l.from != id && l.to != id) continue;
            if (own.count("x " + std::to_string(l.from) + " " + std::to_string(l.pin) + " " + std::to_string(l.to))) continue;
            out.push_back(l.from == id ? "the flow from " + Name(id) + " into " + Name(l.to) : "the flow from " + Name(l.from) + " into " + Name(id));
        }
        for (const auto& l : g.dataLinks) {
            if (l.consumer != id && l.producer != id) continue;
            if (own.count("w " + std::to_string(l.consumer) + " " + std::to_string(l.inPin) + " " + std::to_string(l.producer) + " " + std::to_string(l.outPin))) continue;
            out.push_back(l.consumer == id ? Name(id) + "'s input from " + Name(l.producer) : Name(l.consumer) + "'s input from " + Name(id));
        }
        return out;
    }
    /// The units of a live block that differ from the record: its text field and typed values.
    std::vector<Change> Edits(const NodeRecord& n) const {
        std::vector<Change> out;
        const VsEditNode* b = g.find(n.id);
        if (!b) return out;
        const std::string base = Fill(n.baseArg);
        if (b->arg != base) out.push_back({"edited", n.local + ".field", sid, n.local, n.id, base, b->arg, "", "You changed the text of " + Name(n.id) + " from " + Shown(base) + " to " + Shown(b->arg) + "."});
        std::set<int> pins;
        for (const auto& kv : n.basePins) pins.insert(kv.first);
        for (const auto& kv : b->pinDefault) if (!kv.second.empty()) pins.insert(kv.first);
        for (int p : pins) {
            const auto bi = n.basePins.find(p);
            const std::string bv = bi == n.basePins.end() ? std::string() : Fill(bi->second);
            const auto mi = b->pinDefault.find(p);
            const std::string mv = mi == b->pinDefault.end() ? std::string() : mi->second;
            if (bv == mv) continue;
            const std::string label = PinLabel(n.type, p);
            out.push_back({"edited", n.local + ".pin." + label, sid, n.local, n.id, bv, mv, "", "You changed " + label + " on " + Name(n.id) + " from " + Shown(bv) + " to " + Shown(mv) + "."});
        }
        return out;
    }
};

/// The type and scope a section expects of the variables it uses (its private ones, the shared ones it provides or needs), and
/// whether the graph still has them as that: problems in plain words when not (6.3: "a hand-changed type or scope of a slot is a
/// problem on the page, not a silent second variable").
void CheckVars(const VsEditGraph& g, const Loaded& L, const std::string& sid, const PlanSection& ps, std::vector<Problem>& out) {
    struct Want { std::string what, name, type, scope; };
    std::vector<Want> wants;
    for (const PrivateVar& pv : ps.rule->vars) {
        auto it = L.vars.find(sid);
        if (it != L.vars.end() && it->second.count(pv.local)) wants.push_back({"'" + pv.plain + "'", it->second.at(pv.local), pv.type, pv.scope});
    }
    std::set<std::string> caps;
    for (const Slot& s : ps.rule->slots) caps.insert(s.cap);
    for (const Requirement& q : ps.rule->requirements) caps.insert(q.cap);
    for (const std::string& cap : caps) {
        auto prov = L.plan.slotProvider.find(cap);
        if (prov == L.plan.slotProvider.end()) continue;
        for (const PlanSection& o : L.plan.sections) {
            if (o.label != prov->second) continue;
            for (const Slot& s : o.rule->slots)
                if (s.cap == cap && s.what == "var" && L.slots.count(cap)) {
                    auto cl = CapabilityNames().find(cap);
                    wants.push_back({cl == CapabilityNames().end() ? cap : "'" + cl->second + "'", L.slots.at(cap), s.type, s.scope});
                }
        }
    }
    for (const Want& w : wants) {
        const VsEditGraph::Exposed* found = nullptr;
        const VsEditGraph::Exposed* other = nullptr;
        for (const auto& v : g.vars) { if (v.name == w.name && v.scope == w.scope) found = &v; else if (v.name == w.name) other = &v; }
        if (!found && other)
            out.push_back({"var.changed", "The variable " + w.name + " (" + w.what + ") is now a " + other->scope + " variable; this part needs a " + w.scope +
                                          " one. Change it back, or make this part yours.", sid, {}});
        else if (!found)
            out.push_back({"var.missing", "The variable " + w.name + " (" + w.what + ") that this part uses is gone. Add it back, or remove this part.", sid, {}});
        else if (found->type != w.type)
            out.push_back({"var.changed", "The variable " + w.name + " (" + w.what + ") is now " + found->type + "; this part needs " + w.type +
                                          ". Change it back, or make this part yours.", sid, {}});
    }
}

/// A pin of `from` as the pin with the same label on `to` (a released block of another type keeps its wires by label); -1 when it
/// has none.
int MapPin(const std::string& from, const std::string& to, PinSide side, int pin) {
    if (from == to) return pin;
    const BlockInfo* a = FindBlock(from);
    const BlockInfo* b = FindBlock(to);
    if (!a || !b || pin < 0) return -1;
    std::string label;
    if (side == PinSide::Exit) { if (pin >= (int)a->exits.size()) return -1; label = a->exits[(std::size_t)pin]; }
    else {
        const auto& v = side == PinSide::Input ? a->ins : a->outs;
        if (pin >= (int)v.size()) return -1;
        label = v[(std::size_t)pin].label;
    }
    if (label.empty()) {
        if (side == PinSide::Exit && b->exits.size() == 1 && b->exits[0].empty() && a->exits.size() == 1) return 0;
        return -1;
    }
    return PinIndex(to, side, label);
}

bool Overlaps(float ax, float ay, float aw, float ah, float bx, float by, float bw, float bh, float gap) {
    return ax < bx + bw + gap && bx < ax + aw + gap && ay < by + bh + gap && by < ay + ah + gap;
}

/// The person's answers that sit directly on one pin or text field (`D add Amount {v:points}`), found by filling each answer with
/// a marker: a hand value there is "changed on the block" (6.3, answers read back).
std::vector<ReadBack> ReadBacks(const VsEditGraph& g, const Loaded& L, const std::string& sid, const PlanSection& ps, const View& view) {
    std::vector<ReadBack> out;
    const Rule& r = *ps.rule;
    if (!r.hasBody) return out;
    for (const Question& q : r.asks) {
        if (q.kind != "Number" && q.kind != "Text" && q.kind != "Tag" && q.kind != "Name" && q.kind != "Key") continue;
        auto shown = ps.answers.find(q.name);
        if (shown == ps.answers.end()) continue;
        BodyValues v = ValuesFor(ps, L.plan, {});
        const std::string mark = "\x01" + q.name + "\x01";
        v.answers[q.name] = mark;
        for (const auto& kv : L.slots) v.slots[kv.first] = kv.second;
        if (auto it = L.vars.find(sid); it != L.vars.end()) v.vars = it->second;
        std::vector<BodyOp> ops;
        std::string err;
        if (!ExpandBody(r.body, v, ops, &err)) continue;
        for (const BodyOp& op : ops) {
            const bool field = op.kind == 'N' && Unquote(Trim(op.rest)) == mark;
            const bool pin = op.kind == 'D' && Unquote(Trim(op.rest)) == mark;
            if (!field && !pin) continue;
            auto id = view.idOf.find(op.a);
            if (id == view.idOf.end()) continue;
            const VsEditNode* b = g.find(id->second);
            std::string mine = field ? b->arg : std::string();
            if (pin) { auto it = b->pinDefault.find(std::atoi(op.b.c_str())); if (it != b->pinDefault.end()) mine = it->second; }
            if (mine != shown->second && !mine.empty()) out.push_back({q.name, mine, op.a, b->id});
        }
    }
    return out;
}

} // namespace

// ---- Analyze
Analysis Analyze(const VsEditGraph& g) {
    Analysis a;
    const Loaded L = Load(g);
    a.dropped = L.rec.dropped;
    for (const std::string& sid : L.order) {
        const SectionRecord* sr = L.rec.Section(sid);
        SectionState st;
        st.id = sid; st.rule = sr->rule; st.version = sr->version; st.answers = sr->answers; st.parts = sr->parts;
        const Rule* rule = FindRule(sr->rule);
        st.title = rule ? rule->title : sr->rule;
        st.ruleVersion = rule ? rule->version : 0;
        View view(g, L, sid);
        for (const NodeRecord& n : L.rec.nodes) {
            if (n.section != sid) continue;
            if (n.state == "deleted") { ++st.deleted; st.edits.push_back({"deleted", n.local + ".type", sid, n.local, n.id, n.type, "", "", "You deleted '" + Title(n.type) + "'."}); continue; }
            if (n.state == "released") { ++st.released; st.edits.push_back({"released", n.local + ".type", sid, n.local, n.id, n.type, n.type, "", view.Name(n.id) + " is yours now."}); continue; }
            ++st.live;
            for (Change& c : view.Edits(n)) st.edits.push_back(c);
            for (const std::string& w : view.HandWires(n.id)) st.edits.push_back({"hand", "wire.hand", sid, n.local, n.id, "", w, "", "Your wire: " + w + "."});
        }
        for (const WireRecord& w : L.rec.wires)
            if (w.section == sid && w.state == "cut") st.edits.push_back({"cut", "wire." + w.Key(), sid, w.a, -1, "", "", "", "You removed the wire " + w.Key() + "."});
        if (const FrameRecord* f = L.rec.Frame(sid)) {
            st.frame = true;
            const VsComment& c = g.comments[(std::size_t)f->index];
            if (c.text != f->text) st.edits.push_back({"frame", "frame.text", sid, "", -1, f->text, c.text, "", "You changed the frame's text."});
            if (VsCoord(c.w) != f->w || VsCoord(c.h) != f->h) st.edits.push_back({"frame", "frame.size", sid, "", -1, "", "", "", "You resized the frame."});
        }
        // Start values of the variables this section owns.
        for (const VarRecord& v : L.rec.vars) {
            const bool mineVar = (v.flag == "private" && v.users.size() == 1 && v.users[0] == sid) ||
                                 (v.flag == "" && rule && std::any_of(rule->slots.begin(), rule->slots.end(), [&](const Slot& s) { return s.cap == v.key && s.what == "var"; }) &&
                                  std::find(v.users.begin(), v.users.end(), sid) != v.users.end());
            if (!mineVar) continue;
            for (const auto& x : g.vars)
                if (x.name == v.name && x.scope == v.scope && CanonLiteral(g, x.type, v.def) != x.value)
                    st.edits.push_back({"var", "var." + v.key, sid, "", -1, v.def, x.value, "", "You changed the start value of " + v.name + " to " + Shown(x.value) + "."});
        }
        if (const PlanSection* ps = PlanOf(L.plan, sid)) {
            CheckVars(g, L, sid, *ps, a.problems);
            st.readBack = ReadBacks(g, L, sid, *ps, view);
        }
        a.sections.push_back(st);
    }
    return a;
}

std::vector<std::string> SectionIds(const VsEditGraph& g) { return Load(g).order; }
std::pair<float, float> EstimatedBlockSize(const VsEditGraph& g, int id) {
    const VsEditNode* n = g.find(id);
    if (!n) return {0.0f, 0.0f};
    const VsBlockSize s = EstSize(g, *n);
    return {s.w, s.h};
}

// ---- Regenerate
namespace {

enum class Fate { Keep, Tomb, Held, Make, Replace, ReleaseOld, Remove, ReleaseGone, Skip };

struct Regen {
    VsEditGraph& g;
    const std::string sid;
    const RegenOptions& opt;
    RegenResult& res;
    Loaded L;
    const PlanSection* ps = nullptr;
    Draft d;
    std::map<std::string, Fate> fate;
    std::vector<std::string> baseOnly;              // locals with a record that the new generation does not make
    std::map<std::string, int> idAfter;             // local -> block id after
    std::set<std::string> bring;

    void Row(const std::string& kind, const std::string& key, const std::string& local, int block, const std::string& base,
             const std::string& mine, const std::string& now, const std::string& words) {
        res.rows.push_back({kind, key, sid, local, block, base, mine, now, words});
    }
    std::string Choice(const std::string& key) const {
        auto it = opt.choices.find(key);
        return it == opt.choices.end() ? std::string() : it->second;
    }
    /// One unit, three ways (6.3). `apply` writes the new value. Returns true when the result is the new value.
    template <class F>
    bool Merge3(const std::string& key, const std::string& local, int block, const std::string& base, const std::string& mine,
                const std::string& now, const std::string& what, F apply) {
        if (mine == base) {
            if (now != base) { apply(); Row("take", key, local, block, base, mine, now, what + ": " + Shown(base) + " becomes " + Shown(now) + "."); }
            return true;
        }
        ++res.editedUnits;
        if (now == base) { Row("keep", key, local, block, base, mine, now, what + ": your " + Shown(mine) + " is kept."); return false; }
        if (now == mine) { Row("same", key, local, block, base, mine, now, what + ": the rule now gives your " + Shown(mine) + " too."); return true; }
        if (Choice(key) == "new") {
            apply();
            Row("ask", key, local, block, base, mine, now, what + ": you have " + Shown(mine) + ", the rule now gives " + Shown(now) + ". Using the new " + Shown(now) + ".");
            return true;
        }
        Row("ask", key, local, block, base, mine, now, what + ": you have " + Shown(mine) + ", the rule now gives " + Shown(now) + ". Keeping yours (choose Use new to change it).");
        return false;
    }

    /// Phase A: what happens to each local, without touching the graph.
    void Plan(const View& view) {
        fate.clear(); baseOnly.clear();
        for (const std::string& l : d.order) {
            const VsEditNode* dn = d.s.find(d.local[l]);
            const NodeRecord* nr = L.rec.Node(sid, l);
            if (!nr || (nr->state == "deleted" && bring.count(l))) { fate[l] = Fate::Make; continue; }
            if (nr->state == "deleted") { fate[l] = Fate::Tomb; continue; }
            if (nr->state == "released") { fate[l] = Fate::Held; continue; }
            const VsEditNode* b = g.find(nr->id);
            if (b->type == dn->type) { fate[l] = Fate::Keep; continue; }
            const bool touched = !view.Edits(*nr).empty() || !view.HandWires(nr->id).empty();
            fate[l] = !touched || Choice(l + ".type") == "new" ? Fate::Replace : Fate::ReleaseOld;
        }
        for (const NodeRecord& n : L.rec.nodes) {
            if (n.section != sid || d.local.count(n.local)) continue;
            baseOnly.push_back(n.local);
            if (n.state == "live") {
                const bool touched = !view.Edits(n).empty() || !view.HandWires(n.id).empty();
                fate[n.local] = touched ? Fate::ReleaseGone : Fate::Remove;
            } else fate[n.local] = n.state == "deleted" ? Fate::Tomb : Fate::Held;
        }
        // A new block whose source is gone (6.3): made only when something that will be there runs it (or reads it).
        for (bool changed = true; changed;) {
            changed = false;
            auto there = [&](const std::string& l) {
                auto f = fate.find(l);
                return f != fate.end() && (f->second == Fate::Keep || f->second == Fate::Held || f->second == Fate::Make ||
                                           f->second == Fate::Replace || f->second == Fate::ReleaseOld);
            };
            for (const std::string& l : d.order) {
                if (fate[l] != Fate::Make || L.rec.Node(sid, l)) continue;   // only blocks with no record (a deleted one brought back is wanted)
                const VsEditNode* dn = d.s.find(d.local[l]);
                if (dn->type == "FunctionStart" || !VsEntryName(dn->type, dn->arg).empty()) continue;
                bool fed = false, flowIn = false;
                for (const DraftWire& w : d.wires) {
                    if (w.kind == 'x' && w.c == l) {
                        flowIn = true;
                        bool cut = false;
                        for (const WireRecord& wr : L.rec.wires) if (wr.section == sid && wr.Key() == w.Key() && wr.state == "cut") cut = true;
                        if (there(w.a) && !cut) fed = true;
                    }
                }
                if (!flowIn) for (const DraftWire& w : d.wires) if (w.kind == 'w' && w.c == l && there(w.a)) fed = true;
                if (!flowIn && !VsHasFlowIn(*dn)) {
                    bool any = false;
                    for (const DraftWire& w : d.wires) if (w.kind == 'w' && w.c == l) any = true;
                    if (!any) fed = true;   // a value block nothing reads was made by the rule itself; it is not "reached" through anything
                }
                if (!fed) { fate[l] = Fate::Skip; changed = true; }
            }
        }
    }

    bool Run(const std::map<std::string, std::string>& answers, const std::set<std::string>& objectParts) {
        L = Load(g, sid, answers, objectParts);
        const SectionRecord* sr = L.rec.Section(sid);
        if (!sr) { res.problems.push_back({"section.unknown", "This script has no part " + sid + " that OkayBuilder made.", sid, {}}); return false; }
        for (const std::string& dr : L.rec.dropped) Row("dropped", "", "", -1, "", "", "", "This is no longer OkayBuilder's: " + dr + ".");
        if (!L.plan.ok()) { res.problems = L.plan.problems; return false; }
        for (const PlanSection& p : L.plan.sections)
            if (SectionOfLabel(p.label).empty()) {
                res.problems.push_back({"requires.missing", "'" + p.rule->title + "' would have to be added for this; add it first.", sid, {}});
                return false;
            }
        ps = PlanOf(L.plan, sid);
        if (!ps) { res.problems.push_back({"section.unknown", "The part " + sid + " is not in this script's plan.", sid, {}}); return false; }
        CheckVars(g, L, sid, *ps, res.problems);
        if (!res.problems.empty()) return false;
        DraftNames names;
        names.slots = L.slots;
        if (auto it = L.vars.find(sid); it != L.vars.end()) names.vars = it->second;
        for (const NodeRecord& n : L.rec.nodes)
            if (n.section == sid && n.state != "deleted" && n.type == "FunctionStart")
                if (const VsEditNode* b = g.find(n.id)) names.fns[n.local] = okay::vs::FunctionNameOf(b->arg);
        if (!MakeDraft(g, *ps, L.plan, objectParts, names, d, res.problems)) return false;

        // ---- Phase A: fates (again with the blocks a "restore" choice brings back).
        bring = opt.bringBack;
        {
            const View view(g, L, sid);
            for (int round = 0; round < 8; ++round) {
                Plan(view);
                bool grew = false;
                for (const std::string& l : d.order) {
                    if (fate[l] != Fate::Skip || Choice("source:" + l) != "restore") continue;
                    for (const DraftWire& w : d.wires)
                        if (w.kind == 'x' && w.c == l)
                            if (const NodeRecord* nr = L.rec.Node(sid, w.a); nr && nr->state == "deleted" && bring.insert(w.a).second) grew = true;
                }
                if (!grew) break;
            }
        }
        const View view(g, L, sid);   // before anything changes: the person's wires and edits
        const Rule& r = *ps->rule;
        Records out = L.rec;          // the records after
        std::vector<NodeRecord> secNodes;
        std::vector<int> removeIds;
        std::vector<std::string> made;

        // ---- Phase B: blocks.
        auto recFor = [&](const std::string& l, int id) {
            NodeRecord nr;
            nr.id = id; nr.section = sid; nr.local = l; nr.type = d.s.find(d.local[l])->type; nr.state = "live";
            nr.baseArg = d.baseArg[l]; nr.basePins = d.basePins[l];
            return nr;
        };
        for (const std::string& l : d.order) {
            const VsEditNode* dn = d.s.find(d.local[l]);
            const NodeRecord* nr = L.rec.Node(sid, l);
            switch (fate[l]) {
                case Fate::Tomb:
                    secNodes.push_back(*nr);
                    Row("keep", l + ".type", l, nr->id, "", "", "", "'" + Title(nr->type) + "' stays deleted (you deleted it; Bring back makes it again).");
                    break;
                case Fate::Held:
                    secNodes.push_back(*nr);
                    if (g.find(nr->id)) idAfter[l] = nr->id;
                    Row("keep", l + ".type", l, nr->id, "", "", "", view.Name(nr->id) + " is yours; it is not made again.");
                    break;
                case Fate::Keep: {
                    VsEditNode* b = g.find(nr->id);
                    idAfter[l] = b->id;
                    const std::string name = view.Name(b->id);
                    Merge3(l + ".field", l, b->id, view.Fill(nr->baseArg), b->arg, dn->arg, "The text of " + name, [&] { b->arg = dn->arg; });
                    std::set<int> pins;
                    for (const auto& kv : nr->basePins) pins.insert(kv.first);
                    for (const auto& kv : b->pinDefault) if (!kv.second.empty()) pins.insert(kv.first);
                    for (const auto& kv : dn->pinDefault) if (!kv.second.empty()) pins.insert(kv.first);
                    for (int p : pins) {
                        auto bi = nr->basePins.find(p);
                        auto mi = b->pinDefault.find(p);
                        auto ni = dn->pinDefault.find(p);
                        const std::string bv = bi == nr->basePins.end() ? std::string() : view.Fill(bi->second);
                        const std::string mv = mi == b->pinDefault.end() ? std::string() : mi->second;
                        const std::string nv = ni == dn->pinDefault.end() ? std::string() : ni->second;
                        Merge3(l + ".pin." + PinLabel(b->type, p), l, b->id, bv, mv, nv, PinLabel(b->type, p) + " on " + name, [&] {
                            if (nv.empty()) b->pinDefault.erase(p); else b->pinDefault[p] = nv;
                        });
                    }
                    secNodes.push_back(recFor(l, b->id));
                    break;
                }
                case Fate::Replace: {
                    const VsEditNode* b = g.find(nr->id);
                    const std::vector<std::string> hand = view.HandWires(nr->id);
                    if (!hand.empty() || !view.Edits(*nr).empty())
                        Row("ask", l + ".type", l, nr->id, nr->type, b->type, dn->type, view.Name(nr->id) + " becomes '" + Title(dn->type) + "' (Use new was chosen); your changes on it go.");
                    else Row("take", l + ".type", l, nr->id, nr->type, b->type, dn->type, view.Name(nr->id) + " becomes '" + Title(dn->type) + "'.");
                    for (const std::string& w : hand) Row("wire.lost", "wire.hand", l, nr->id, "", w, "", "Your wire goes: " + w + ".");
                    removeIds.push_back(nr->id);
                    made.push_back(l);
                    break;
                }
                case Fate::ReleaseOld: {
                    NodeRecord k = *nr;
                    k.state = "released";
                    secNodes.push_back(k);
                    idAfter[l] = nr->id;
                    ++res.editedUnits;
                    res.released.push_back(nr->id);
                    Row("ask", l + ".type", l, nr->id, nr->type, nr->type, dn->type, view.Name(nr->id) + ": the rule now makes a '" + Title(dn->type) +
                        "' here, and you changed this block. Keeping yours, as your own block (choose Use new to replace it).");
                    break;
                }
                case Fate::Make:
                    made.push_back(l);
                    break;
                case Fate::Skip:
                    Row("nosource", "source:" + l, l, -1, "", "", dn->type, "The new '" + Title(dn->type) + "' would have nothing to run it (what ran it was deleted or "
                        "cut). Skipped; choose Restore to bring back what ran it.");
                    break;
                default: break;
            }
        }
        for (const std::string& l : baseOnly) {
            const NodeRecord* nr = L.rec.Node(sid, l);
            switch (fate[l]) {
                case Fate::Remove:
                    removeIds.push_back(nr->id);
                    Row("remove", l + ".type", l, nr->id, nr->type, nr->type, "", view.Name(nr->id) + " is not made by the rule any more; it goes.");
                    break;
                case Fate::ReleaseGone: {
                    NodeRecord k = *nr;
                    k.state = "released";
                    secNodes.push_back(k);
                    idAfter[l] = nr->id;
                    res.released.push_back(nr->id);
                    std::string why;
                    for (const Change& c : view.Edits(*nr)) why += " " + c.words;
                    for (const std::string& w : view.HandWires(nr->id)) why += " Your wire: " + w + ".";
                    Row("release", l + ".type", l, nr->id, nr->type, nr->type, "", view.Name(nr->id) + " is not made by the rule any more, but you changed it; it stays, as yours." + why);
                    break;
                }
                default:
                    secNodes.push_back(*nr);
                    if (nr->state == "released" && g.find(nr->id)) idAfter[l] = nr->id;
                    break;
            }
        }
        for (int id : removeIds) { g.removeNode(id); res.removed.push_back(id); }
        for (const std::string& l : made) {
            VsEditNode n = *d.s.find(d.local[l]);
            n.id = g.nextId++;
            g.nodes.push_back(n);
            idAfter[l] = n.id;
            res.made.push_back(n.id);
            Row("add", l + ".type", l, n.id, "", "", n.type, "A new '" + Title(n.type) + "' is made.");
        }
        // Records of the section's blocks: the new generation's order, then the ones it no longer makes.
        {
            std::vector<NodeRecord> ordered;
            for (const std::string& l : d.order) {
                const Fate f = fate[l];
                if (f == Fate::Make || f == Fate::Replace) ordered.push_back(recFor(l, idAfter[l]));
                else for (const NodeRecord& n : secNodes) if (n.local == l) ordered.push_back(n);
            }
            for (const std::string& l : baseOnly) for (const NodeRecord& n : secNodes) if (n.local == l) ordered.push_back(n);
            std::vector<NodeRecord> all;
            bool placed = false;
            for (const NodeRecord& n : out.nodes) {
                if (n.section != sid) { all.push_back(n); continue; }
                if (!placed) { for (const NodeRecord& x : ordered) all.push_back(x); placed = true; }
            }
            if (!placed) for (const NodeRecord& x : ordered) all.push_back(x);
            out.nodes = std::move(all);
        }

        // ---- Wires: as sets, by local names.
        {
            std::vector<WireRecord> wires;
            std::set<std::string> newKeys;
            for (const DraftWire& w : d.wires) newKeys.insert(w.Key());
            auto oldRec = [&](const std::string& key) -> const WireRecord* {
                for (const WireRecord& wr : L.rec.wires) if (wr.section == sid && wr.Key() == key) return &wr;
                return nullptr;
            };
            const VsEditNode* none = nullptr;
            for (const DraftWire& w : d.wires) {
                WireRecord wr;
                wr.section = sid; wr.kind = w.kind; wr.a = w.a; wr.c = w.c; wr.pin = w.pin; wr.outPin = w.outPin; wr.state = "live";
                const WireRecord* old = oldRec(w.Key());
                auto ia = idAfter.find(w.a), ic = idAfter.find(w.c);
                if (ia == idAfter.end() || ic == idAfter.end() || !g.find(ia->second) || !g.find(ic->second)) {   // an end is deleted or skipped
                    if (old) wires.push_back(*old);
                    continue;
                }
                if (old && old->state == "cut") {
                    wr.state = "cut";
                    wires.push_back(wr);
                    Row("keep", "wire." + w.Key(), w.a, ia->second, "", "", "", "The wire you removed (" + w.Key() + ") stays removed.");
                    continue;
                }
                // A released block of another type keeps the rule's wires by pin label.
                const VsEditNode* A = g.find(ia->second);
                const VsEditNode* C = g.find(ic->second);
                const std::string ta = d.s.find(d.local[w.a])->type, tc = d.s.find(d.local[w.c])->type;
                const int pin = MapPin(ta, A->type, w.kind == 'x' ? PinSide::Exit : PinSide::Input, w.pin);
                const int outPin = w.kind == 'w' ? MapPin(tc, C->type, PinSide::Output, w.outPin) : 0;
                if (pin < 0 || outPin < 0 || (w.kind == 'x' && tc != C->type && !VsHasFlowIn(*C))) {
                    wr.state = "cut";
                    wires.push_back(wr);
                    Row("skip", "wire." + w.Key(), w.a, A->id, "", "", "", "The rule's wire " + w.Key() + " will not be connected: " + view.Name(A->id) + " has no such pin.");
                    continue;
                }
                if (w.kind == 'x') {
                    bool there = false;
                    for (const auto& l : g.execLinks) if (l.from == A->id && l.pin == pin && l.to == C->id) there = true;
                    if (!there) {
                        const VsEditResult e = VsLinkExecChecked(g, A->id, pin, C->id);
                        if (!e.ok()) { wr.state = "cut"; Row("skip", "wire." + w.Key(), w.a, A->id, "", "", "", "The rule's wire " + w.Key() + " will not be connected: " + e.message + "."); }
                        else if (!old) Row("add", "wire." + w.Key(), w.a, A->id, "", "", "", "A new flow wire from " + view.Name(A->id) + " to " + view.Name(C->id) + ".");
                    }
                } else {
                    const VsDataLink* in = nullptr;
                    for (const auto& l : g.dataLinks) if (l.consumer == A->id && l.inPin == pin) in = &l;
                    if (in && in->producer == C->id && in->outPin == outPin) { /* there */ }
                    else if (in && Choice("wire." + w.Key()) != "new") {   // a wire of the person's already feeds that input
                        ++res.editedUnits;
                        wr.state = "cut";
                        Row("ask", "wire." + w.Key(), w.a, A->id, "", view.Name(in->producer), view.Name(C->id), PinLabel(A->type, pin) + " on " + view.Name(A->id) +
                            ": your wire from " + view.Name(in->producer) + " is kept; the rule's wire from " + view.Name(C->id) + " is not made (choose Use new to change it).");
                    } else {
                        if (in) Row("wire.lost", "wire." + w.Key(), w.a, A->id, "", "", "", "Your wire goes: " + view.Name(A->id) + "'s input from " + view.Name(in->producer) + " (Use new was chosen).");
                        const VsEditResult e = VsLinkDataChecked(g, A->id, pin, C->id, outPin);
                        if (!e.ok()) { wr.state = "cut"; Row("skip", "wire." + w.Key(), w.a, A->id, "", "", "", "The rule's wire " + w.Key() + " will not be connected: " + e.message + "."); }
                        else if (!old || in) Row("add", "wire." + w.Key(), w.a, A->id, "", "", "", "A new value wire into " + view.Name(A->id) + " from " + view.Name(C->id) + ".");
                    }
                }
                wires.push_back(wr);
            }
            (void)none;
            // Wires the rule no longer makes: removed when they are still as made. One on a block that is the person's now stays, as
            // theirs (taking it would leave what they kept cut off).
            auto releasedAfter = [&](const std::string& l) {
                auto f = fate.find(l);
                return f != fate.end() && (f->second == Fate::ReleaseGone || f->second == Fate::ReleaseOld || f->second == Fate::Held);
            };
            for (const WireRecord& old : L.rec.wires) {
                if (old.section != sid || newKeys.count(old.Key())) continue;
                if (old.state != "live") continue;
                auto ia = idAfter.find(old.a), ic = idAfter.find(old.c);
                const NodeRecord* ra = L.rec.Node(sid, old.a);
                const NodeRecord* rc = L.rec.Node(sid, old.c);
                if (!ra || !rc) continue;
                const int a = ia != idAfter.end() ? ia->second : ra->id, c = ic != idAfter.end() ? ic->second : rc->id;
                if (releasedAfter(old.a) || releasedAfter(old.c)) {
                    if (g.find(a) && g.find(c)) Row("keep", "wire." + old.Key(), old.a, a, "", "", "", "The wire between " + view.Name(a) + " and " + view.Name(c) + " stays, as yours.");
                    continue;
                }
                if (old.kind == 'x') { if (g.unlinkExec(a, old.pin, c)) Row("remove", "wire." + old.Key(), old.a, a, "", "", "", "The flow wire from " + view.Name(a) + " to " + view.Name(c) + " goes."); }
                else {
                    const std::size_t before = g.dataLinks.size();
                    g.dataLinks.erase(std::remove_if(g.dataLinks.begin(), g.dataLinks.end(), [&](const VsDataLink& l) {
                        return l.consumer == a && l.inPin == old.pin && l.producer == c && l.outPin == old.outPin; }), g.dataLinks.end());
                    if (g.dataLinks.size() != before) { g.dirty = true; Row("remove", "wire." + old.Key(), old.a, a, "", "", "", "The value wire into " + view.Name(a) + " from " + view.Name(c) + " goes."); }
                }
            }
            std::vector<WireRecord> all;
            bool placed = false;
            for (const WireRecord& w : out.wires) {
                if (w.section != sid) { all.push_back(w); continue; }
                if (!placed) { for (const WireRecord& x : wires) all.push_back(x); placed = true; }
            }
            if (!placed) for (const WireRecord& x : wires) all.push_back(x);
            out.wires = std::move(all);
            g.pruneKnots();
        }

        // ---- A new block that nothing would run (its chain starts at a block the person deleted, or runs through a wire they cut) is
        // not made: the preview says so (6.3, "a new block whose source is gone").
        for (bool again = true; again;) {
            again = false;
            std::set<int> reached;
            std::vector<int> todo;
            for (const auto& n : g.nodes)
                if (!VsEntryName(n.type, n.arg).empty() || n.type == "FunctionStart" || VsStartsOnItsOwn(n.type)) { reached.insert(n.id); todo.push_back(n.id); }
            while (!todo.empty()) {
                const int id = todo.back();
                todo.pop_back();
                for (const auto& l : g.execLinks) if (l.from == id && reached.insert(l.to).second) todo.push_back(l.to);
            }
            for (bool grew = true; grew;) {   // a value block counts when it feeds a block that runs
                grew = false;
                for (const auto& l : g.dataLinks) if (reached.count(l.consumer) && reached.insert(l.producer).second) grew = true;
            }
            for (const std::string& l : made) {
                if (L.rec.Node(sid, l) || fate[l] != Fate::Make) continue;   // only a block that is new to this section
                const int id = idAfter[l];
                if (!g.find(id) || reached.count(id)) continue;
                const VsEditNode* n = g.find(id);
                Row("nosource", "source:" + l, l, -1, "", "", n->type, "The new '" + Title(n->type) + "' would have nothing to run it (what would run it was "
                    "deleted or cut). It is not made; choose Restore to bring back what ran it.");
                g.removeNode(id);
                res.made.erase(std::remove(res.made.begin(), res.made.end(), id), res.made.end());
                for (Change& c : res.rows) if (c.kind == "add" && c.block == id) c.kind = "skip";
                fate[l] = Fate::Skip;
                idAfter.erase(l);
                out.nodes.erase(std::remove_if(out.nodes.begin(), out.nodes.end(), [&](const NodeRecord& n2) { return n2.section == sid && n2.local == l; }), out.nodes.end());
                out.wires.erase(std::remove_if(out.wires.begin(), out.wires.end(), [&](const WireRecord& w) {
                    return w.section == sid && (w.a == l || w.c == l) && !std::any_of(L.rec.wires.begin(), L.rec.wires.end(), [&](const WireRecord& o) { return o.section == sid && o.Key() == w.Key(); }); }),
                    out.wires.end());
                again = true;
            }
        }
        made.erase(std::remove_if(made.begin(), made.end(), [&](const std::string& l) { return fate[l] == Fate::Skip; }), made.end());
        g.pruneKnots();

        // ---- Variables: private ones (new ones declared), and the start value of each one this section owns.
        BodyValues v = ValuesFor(*ps, L.plan, objectParts);
        for (const DraftVar& dv : d.vars) {
            VarRecord* vr = nullptr;
            for (VarRecord& x : out.vars) if (x.flag == "private" && x.users.size() == 1 && x.users[0] == sid && x.key == dv.local) vr = &x;
            if (!vr) {
                std::string err;
                if (!g.declare(dv.name, dv.type, dv.scope, &err) || (!dv.literal.empty() && !g.setVarDefault(g.vars.size() - 1, dv.literal, &err))) {
                    res.problems.push_back({"write.var", "'" + r.title + "': " + err, sid, {}});
                    return false;
                }
                out.vars.push_back({dv.local, dv.scope, dv.name, {sid}, dv.literal, "private"});
                Row("add", "var." + dv.local, "", -1, "", "", dv.literal, "A new variable " + dv.name + ".");
                continue;
            }
            for (std::size_t i = 0; i < g.vars.size(); ++i) {
                if (g.vars[i].name != vr->name || g.vars[i].scope != vr->scope) continue;
                const std::string base = CanonLiteral(g, g.vars[i].type, vr->def), now = CanonLiteral(g, g.vars[i].type, dv.literal);
                Merge3("var." + dv.local, "", -1, base, g.vars[i].value, now, "The start value of " + vr->name, [&] { g.setVarDefault(i, dv.literal); });
            }
            vr->def = dv.literal;
        }
        for (const Slot& s : r.slots) {
            if (s.what != "var") continue;
            for (VarRecord& vr : out.vars) {
                if (vr.key != s.cap || vr.flag == "private" || std::find(vr.users.begin(), vr.users.end(), sid) == vr.users.end()) continue;
                if (vr.flag == "adopted") break;   // the person's own variable: its start value is never overwritten
                for (std::size_t i = 0; i < g.vars.size(); ++i) {
                    if (g.vars[i].name != vr.name || g.vars[i].scope != vr.scope) continue;
                    const std::string lit = FillPlaceholders(s.def, v);
                    const std::string base = CanonLiteral(g, g.vars[i].type, vr.def), now = CanonLiteral(g, g.vars[i].type, lit);
                    Merge3("var." + s.cap, "", -1, base, g.vars[i].value, now, "The start value of " + vr.name, [&] { g.setVarDefault(i, lit); });
                    vr.def = now;
                }
                break;
            }
        }

        // ---- Frame text, then layout of the new blocks, then the frame's size (it only grows, and only when not resized by hand).
        const FrameRecord* fr = L.rec.Frame(sid);
        bool hadFrameRecord = false;
        for (const std::string& dr : L.rec.dropped) if (dr.find("the frame of " + sid + " ") == 0) hadFrameRecord = true;
        int frameIdx = fr ? fr->index : -1;
        bool sizeIsBase = false;
        if (fr) {
            VsComment& c = g.comments[(std::size_t)frameIdx];
            const std::string now = d.hasFrame ? d.frame.text : c.text;
            Merge3("frame.text", "", -1, fr->text, c.text, now, "The frame's text", [&] { c.text = now; });
            sizeIsBase = VsCoord(c.w) == fr->w && VsCoord(c.h) == fr->h;
            if (!sizeIsBase) { ++res.editedUnits; Row("keep", "frame.size", "", -1, "", "", "", "You resized the frame; its size is kept."); }
        }
        std::set<int> secIds;
        for (const NodeRecord& n : out.nodes) if (n.section == sid && n.state != "deleted" && g.find(n.id)) secIds.insert(n.id);
        std::vector<int> newIds;
        for (const std::string& l : made) newIds.push_back(idAfter[l]);
        if (!newIds.empty()) {
            // Where the fresh layout puts the section, in this graph: from the frame, else from a block that stayed.
            float ax = 0, ay = 0;
            bool anchored = false;
            if (fr && d.hasFrame) { ax = g.comments[(std::size_t)frameIdx].x - d.frame.x; ay = g.comments[(std::size_t)frameIdx].y - d.frame.y; anchored = true; }
            else for (const std::string& l : d.order)
                if (fate[l] == Fate::Keep) { const VsEditNode* b = g.find(idAfter[l]); const VsEditNode* dn = d.s.find(d.local[l]); ax = b->x - dn->x; ay = b->y - dn->y; anchored = true; break; }
            const bool lane = !anchored;
            if (lane) {   // nothing of the section is left to place it by: a new lane below everything, as a fresh build does
                float bottom = -1e9f, left = 1e9f;
                for (const auto& n : g.nodes) if (std::find(newIds.begin(), newIds.end(), n.id) == newIds.end()) { bottom = std::max(bottom, n.y + EstSize(g, n).h); left = std::min(left, n.x); }
                for (const auto& c : g.comments) { bottom = std::max(bottom, c.y + c.h); left = std::min(left, c.x); }
                const float top = bottom < -1e8f ? 40.0f : std::round(bottom + 80.0f);
                ax = (left > 1e8f ? 40.0f : left) - d.frame.x; ay = top - d.frame.y;
            }
            std::set<int> placedNew;
            for (const std::string& l : made) {
                VsEditNode* n = g.find(idAfter[l]);
                const VsEditNode* dn = d.s.find(d.local[l]);
                const VsBlockSize sz = EstSize(g, *n);
                auto free = [&](float x, float y) {
                    for (const auto& o : g.nodes) {
                        if (o.id == n->id || (std::find(newIds.begin(), newIds.end(), o.id) != newIds.end() && !placedNew.count(o.id))) continue;
                        const VsBlockSize os = EstSize(g, o);
                        if (Overlaps(x, y, sz.w, sz.h, o.x, o.y, os.w, os.h, 12.0f)) return false;
                    }
                    for (int i = 0; i < (int)g.comments.size(); ++i) {
                        if (i == frameIdx) continue;
                        const VsComment& c = g.comments[(std::size_t)i];
                        if (Overlaps(x, y, sz.w, sz.h, c.x, c.y, c.w, c.h, 12.0f)) return false;
                    }
                    return true;
                };
                float x = std::round(dn->x + ax), y = std::round(dn->y + ay);
                bool ok = free(x, y);
                for (int k = 1; k <= 16 && !ok; ++k) { if (free(x + 290.0f * (float)k, y)) { x += 290.0f * (float)k; ok = true; } }
                if (!ok) {   // below the section
                    float bottom = y;
                    for (int id : secIds) if (const VsEditNode* o = g.find(id); o && !std::count(newIds.begin(), newIds.end(), id)) bottom = std::max(bottom, o->y + EstSize(g, *o).h);
                    for (int id : placedNew) if (const VsEditNode* o = g.find(id)) bottom = std::max(bottom, o->y + EstSize(g, *o).h);
                    y = std::round(bottom + 24.0f);
                    for (int k = 0; k <= 32 && !free(x, y); ++k) x += 290.0f;
                }
                n->x = x; n->y = y;
                placedNew.insert(n->id);
            }
            if (lane && d.hasFrame && !hadFrameRecord) {   // the section's frame, as a fresh build makes it (not when the person's took its place)
                VsComment c = d.frame;
                c.x += ax; c.y += ay;
                g.comments.push_back(c);
                frameIdx = (int)g.comments.size() - 1;
                sizeIsBase = true;
                Row("add", "frame.text", "", -1, "", "", c.text, "A frame \"" + c.text + "\" around the part.");
            }
        }
        if (frameIdx >= 0 && sizeIsBase && !secIds.empty() && !newIds.empty()) {   // it grows only to hold new blocks
            VsComment& c = g.comments[(std::size_t)frameIdx];
            float maxH = 0;
            for (int id : secIds) if (const VsEditNode* n = g.find(id)) maxH = std::max(maxH, EstSize(g, *n).h);
            bool ok = false;
            const VsComment need = VsFrameAround(g, secIds, &ok, 230.0f, maxH);
            if (ok) {
                const float x0 = std::min(c.x, std::round(need.x)), y0 = std::min(c.y, std::round(need.y));
                const float x1 = std::max(c.x + c.w, std::round(need.x + need.w)), y1 = std::max(c.y + c.h, std::round(need.y + need.h));
                const float oldBottom = c.y + c.h;
                if (x0 != c.x || y0 != c.y || x1 != c.x + c.w || y1 != c.y + c.h) {
                    c.x = x0; c.y = y0; c.w = x1 - x0; c.h = y1 - y0;
                    Row("frame", "frame.size", "", -1, "", "", "", "The frame grows to hold the new blocks.");
                }
                const float dy = (c.y + c.h) - oldBottom;
                if (dy > 0.5f) {   // what was below moves down as a whole, so nothing overlaps (7.1)
                    int moved = 0;
                    for (auto& n : g.nodes) if (!secIds.count(n.id) && n.y >= oldBottom) { n.y += dy; ++moved; }
                    for (int i = 0; i < (int)g.comments.size(); ++i) if (i != frameIdx && g.comments[(std::size_t)i].y >= oldBottom) { g.comments[(std::size_t)i].y += dy; ++moved; }
                    if (moved) Row("move", "", "", -1, "", "", "", std::to_string(moved) + " block(s) and frame(s) below will move down.");
                }
            }
        }
        // The frame's record: where it is now; its text and size as generated (a size or text of the person's stays theirs).
        {
            std::vector<FrameRecord> frames;
            for (const FrameRecord& f : out.frames) if (f.section != sid) frames.push_back(f);
            if (frameIdx >= 0 && (fr || !hadFrameRecord)) {
                const VsComment& c = g.comments[(std::size_t)frameIdx];
                FrameRecord f;
                f.section = sid; f.index = frameIdx;
                f.x = VsCoord(c.x); f.y = VsCoord(c.y);
                f.w = sizeIsBase ? VsCoord(c.w) : fr->w; f.h = sizeIsBase ? VsCoord(c.h) : fr->h;
                f.text = d.hasFrame ? d.frame.text : c.text;
                f.hash = ShortHash(FrameLine(c));
                frames.push_back(f);
            }
            out.frames = std::move(frames);
        }
        // ---- The section's own line, and the records in their order.
        for (SectionRecord& s : out.sections)
            if (s.id == sid) { s.answers = ps->answers; s.version = r.version; s.parts = ps->parts; }
        res.parts = ps->parts;
        WriteRecords(g, out);
        CanonicalOrder(g, out, L.order);
        g.dirty = true;
        return true;
    }
};

std::set<int> LiveOwned(const VsEditGraph& g, std::vector<std::set<int>>* groups) {
    const Records rec = ReadRecords(g);
    std::set<int> owned;
    std::map<std::string, std::set<int>> by;
    for (const NodeRecord& n : rec.nodes) if (n.state == "live") { owned.insert(n.id); by[n.section].insert(n.id); }
    if (groups) { groups->clear(); for (const std::string& sid : SectionIds(g)) groups->push_back(by[sid]); }
    return owned;
}

} // namespace

RegenResult Regenerate(VsEditGraph& g, const std::string& section, const std::map<std::string, std::string>& answers,
                       const RegenOptions& options, bool apply, const std::set<std::string>& objectParts) {
    RegenResult res;
    const std::string before = g.toText();
    VsEditGraph work;
    work.path = g.path;
    work.fromText(before);
    Regen run{work, section, options, res, {}, nullptr, {}, {}, {}, {}, {}};
    if (!run.Run(answers, objectParts)) { res.ok = false; return res; }
    res.text = work.toText();
    // ---- The gate (4.1), as for a fresh build: on the result as a whole.
    std::vector<std::set<int>> groups;
    const std::set<int> owned = LiveOwned(work, &groups);
    Gate(before, res.text, g.path, owned, groups, res.problems);
    {   // 5. The same regeneration twice gives the same text.
        RegenResult again;
        VsEditGraph twice;
        twice.path = g.path;
        twice.fromText(before);
        Regen run2{twice, section, options, again, {}, nullptr, {}, {}, {}, {}, {}};
        if (!run2.Run(answers, objectParts) || twice.toText() != res.text)
            res.problems.push_back({"gate.repeat", "Rebuilding the same part twice gave two different graphs.", section, {}});
    }
    if (!res.problems.empty()) { res.text.clear(); return res; }
    res.ok = true;
    if (apply) {
        const std::string path = g.path;
        g.fromText(res.text);
        g.path = path;
        g.dirty = true;
    }
    return res;
}

RegenResult RemoveSection(VsEditGraph& g, const std::string& section, bool apply) {
    RegenResult res;
    const std::string before = g.toText();
    VsEditGraph work;
    work.path = g.path;
    work.fromText(before);
    Loaded L = Load(work);
    const SectionRecord* sr = L.rec.Section(section);
    if (!sr) { res.problems.push_back({"section.unknown", "This script has no part " + section + " that OkayBuilder made.", section, {}}); return res; }
    // A part others need stays until they go.
    {
        Records without = L.rec;
        without.sections.erase(std::remove_if(without.sections.begin(), without.sections.end(), [&](const SectionRecord& s) { return s.id == section; }), without.sections.end());
        const Plan p = Resolve(GraphSetup(without));
        for (const PlanSection& x : p.sections)
            if (SectionOfLabel(x.label).empty()) {
                const Rule* rr = FindRule(sr->rule);
                res.problems.push_back({"requires.missing", "Other parts of this script need '" + (rr ? rr->title : sr->rule) + "'. Remove them first.", section, {}});
                return res;
            }
    }
    const View view(work, L, section);
    std::vector<int> gone;
    for (const NodeRecord& n : L.rec.nodes) {
        if (n.section != section || n.state != "live" || !work.find(n.id)) continue;
        const auto edits = view.Edits(n);
        const auto hand = view.HandWires(n.id);
        if (edits.empty() && hand.empty()) { gone.push_back(n.id); res.rows.push_back({"remove", n.local + ".type", section, n.local, n.id, "", "", "", view.Name(n.id) + " goes."}); }
        else {
            res.released.push_back(n.id);
            std::string why;
            for (const Change& c : edits) why += " " + c.words;
            for (const std::string& w : hand) why += " Your wire: " + w + ".";
            res.rows.push_back({"release", n.local + ".type", section, n.local, n.id, "", "", "", view.Name(n.id) + " stays, as yours." + why});
        }
    }
    for (int id : gone) { work.removeNode(id); res.removed.push_back(id); }
    work.pruneKnots();
    // The frame goes when it is still as made.
    if (const FrameRecord* f = L.rec.Frame(section)) {
        const VsComment& c = work.comments[(std::size_t)f->index];
        if (c.text == f->text && VsCoord(c.w) == f->w && VsCoord(c.h) == f->h) {
            work.comments.erase(work.comments.begin() + f->index);
            for (FrameRecord& o : L.rec.frames) if (o.index > f->index) --o.index;
            res.rows.push_back({"remove", "frame.text", section, "", -1, "", "", "", "The frame \"" + c.text + "\" goes."});
        } else res.rows.push_back({"keep", "frame.text", section, "", -1, "", "", "", "You changed the frame; it stays, as yours."});
    }
    // Variables: private ones go when nothing names them any more; a shared one this part provides goes when nothing names it and it
    // was not the person's to begin with (adopted).
    auto named = [&](const std::string& name, const std::string& scope) {
        for (const auto& n : work.nodes) if (n.arg == name && VsEditGraph::VarBlockScope(n.type) == scope) return true;
        return false;
    };
    auto dropVar = [&](const std::string& name, const std::string& scope) {
        for (std::size_t i = 0; i < work.vars.size(); ++i) if (work.vars[i].name == name && work.vars[i].scope == scope) { work.removeVar(i); return; }
    };
    std::vector<VarRecord> vars;
    const Rule* rule = FindRule(sr->rule);
    for (VarRecord v : L.rec.vars) {
        const bool mine = std::find(v.users.begin(), v.users.end(), section) != v.users.end();
        if (!mine) { vars.push_back(v); continue; }
        const bool provider = v.flag == "private" ||
                              (rule && std::any_of(rule->slots.begin(), rule->slots.end(), [&](const Slot& s) { return s.cap == v.key && s.what == "var"; }));
        v.users.erase(std::remove(v.users.begin(), v.users.end(), section), v.users.end());
        if (!provider) { vars.push_back(v); continue; }
        if (v.flag != "adopted" && !named(v.name, v.scope)) {
            dropVar(v.name, v.scope);
            res.rows.push_back({"remove", "var." + v.key, section, "", -1, "", "", "", "The variable " + v.name + " goes."});
        } else res.rows.push_back({"keep", "var." + v.key, section, "", -1, "", "", "", "The variable " + v.name + " stays (something still uses it, or it was yours)."});
    }
    L.rec.vars = std::move(vars);
    L.rec.sections.erase(std::remove_if(L.rec.sections.begin(), L.rec.sections.end(), [&](const SectionRecord& s) { return s.id == section; }), L.rec.sections.end());
    L.rec.nodes.erase(std::remove_if(L.rec.nodes.begin(), L.rec.nodes.end(), [&](const NodeRecord& n) { return n.section == section; }), L.rec.nodes.end());
    L.rec.wires.erase(std::remove_if(L.rec.wires.begin(), L.rec.wires.end(), [&](const WireRecord& w) { return w.section == section; }), L.rec.wires.end());
    L.rec.frames.erase(std::remove_if(L.rec.frames.begin(), L.rec.frames.end(), [&](const FrameRecord& f) { return f.section == section; }), L.rec.frames.end());
    WriteRecords(work, L.rec);
    work.dirty = true;
    res.text = work.toText();
    std::vector<std::set<int>> groups;
    const std::set<int> owned = LiveOwned(work, &groups);
    Gate(before, res.text, g.path, owned, groups, res.problems);
    if (!res.problems.empty()) { res.text.clear(); return res; }
    res.ok = true;
    if (apply) { const std::string path = g.path; g.fromText(res.text); g.path = path; g.dirty = true; }
    return res;
}

bool MakeSectionMine(VsEditGraph& g, const std::string& section) {
    Records rec = ReadRecords(g);
    const SectionRecord* sr = rec.Section(section);
    if (!sr) return false;
    // A part other parts need (it gives them a shared variable or function) stays OkayBuilder's while they do.
    {
        Records without = rec;
        without.sections.erase(std::remove_if(without.sections.begin(), without.sections.end(), [&](const SectionRecord& s) { return s.id == section; }), without.sections.end());
        for (const PlanSection& x : Resolve(GraphSetup(without)).sections) if (SectionOfLabel(x.label).empty()) return false;
    }
    const Rule* rule = FindRule(sr->rule);
    std::vector<VarRecord> vars;
    for (VarRecord v : rec.vars) {
        if (std::find(v.users.begin(), v.users.end(), section) == v.users.end()) { vars.push_back(v); continue; }
        if (v.flag == "private") continue;   // the person's variable now
        const bool provider = rule && std::any_of(rule->slots.begin(), rule->slots.end(), [&](const Slot& s) { return s.cap == v.key && s.what == "var"; });
        if (provider) continue;
        v.users.erase(std::remove(v.users.begin(), v.users.end(), section), v.users.end());
        vars.push_back(v);
    }
    rec.vars = std::move(vars);
    rec.sections.erase(std::remove_if(rec.sections.begin(), rec.sections.end(), [&](const SectionRecord& s) { return s.id == section; }), rec.sections.end());
    rec.nodes.erase(std::remove_if(rec.nodes.begin(), rec.nodes.end(), [&](const NodeRecord& n) { return n.section == section; }), rec.nodes.end());
    rec.wires.erase(std::remove_if(rec.wires.begin(), rec.wires.end(), [&](const WireRecord& w) { return w.section == section; }), rec.wires.end());
    rec.frames.erase(std::remove_if(rec.frames.begin(), rec.frames.end(), [&](const FrameRecord& f) { return f.section == section; }), rec.frames.end());
    WriteRecords(g, rec);
    g.dirty = true;
    return true;
}

int ReleaseBlocks(VsEditGraph& g, const std::set<int>& ids) {
    Records rec = ReadRecords(g);
    int n = 0;
    for (NodeRecord& r : rec.nodes) if (r.state == "live" && ids.count(r.id)) { r.state = "released"; ++n; }
    if (n) { WriteRecords(g, rec); g.dirty = true; }
    return n;
}

} // namespace okay::vs::builder
