// OkayBuilder (docs/design/okaybuilder.md 6.1): the `#ob` records read back from a graph and reconciled with it ("trust on load"),
// and written back in their one order. The records are comment lines every reader skips. Written for this project from the design
// note.
#include "BuildDetail.hpp"

#include <algorithm>
#include <cstdlib>

namespace okay::vs::builder {

using namespace detail;

std::string WireRecord::Key() const {
    return kind == 'x' ? "x " + a + " " + std::to_string(pin) + " " + c : "w " + a + " " + std::to_string(pin) + " " + c + " " + std::to_string(outPin);
}
const SectionRecord* Records::Section(const std::string& id) const {
    for (const SectionRecord& s : sections) if (s.id == id) return &s;
    return nullptr;
}
const NodeRecord* Records::Node(const std::string& section, const std::string& local) const {
    for (const NodeRecord& n : nodes) if (n.section == section && n.local == local) return &n;
    return nullptr;
}
const FrameRecord* Records::Frame(const std::string& section) const {
    for (const FrameRecord& f : frames) if (f.section == section) return &f;
    return nullptr;
}

namespace {

/// True for the record lines this file reads and writes (the first record, `#ob 1 ids ...`, is the graph model's own).
bool IsRecordLine(const std::string& l) {
    for (const char* k : {"#ob section ", "#ob node ", "#ob wire ", "#ob var ", "#ob frame "})
        if (l.compare(0, std::char_traits<char>::length(k), k) == 0) return true;
    return false;
}
std::string Unq(const std::string& t) {
    if (t.size() >= 2 && t.front() == '"' && t.back() == '"') return t.substr(1, t.size() - 2);
    return t;
}
bool Int(const std::string& s, long long& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    out = std::strtoll(s.c_str(), &end, 10);
    return end && *end == '\0';
}
std::vector<std::string> Split(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) { if (c == sep) { if (!cur.empty()) out.push_back(cur); cur.clear(); } else cur += c; }
    if (!cur.empty()) out.push_back(cur);
    return out;
}
std::string Join(const std::vector<std::string>& v, const char* sep) {
    std::string s;
    for (const std::string& x : v) s += (s.empty() ? "" : sep) + x;
    return s;
}

} // namespace

Records ReadRecords(const VsEditGraph& g) {
    Records r;
    std::vector<NodeRecord> nodes;
    std::vector<WireRecord> wires;
    std::vector<FrameRecord> frames;
    for (const std::string& line : g.keptLines) {
        if (!IsRecordLine(line)) continue;
        const std::vector<std::string> t = okay::vs::TokenizeLine(line.substr(1));   // "ob <kind> ..." (a '#' starts a comment)
        if (t.size() < 3 || t[0] != "ob") continue;
        const std::string& k = t[1];
        long long n = 0, m = 0;
        if (k == "section" && t.size() == 8 && t[6] == "parts" && Int(t[4], n)) {
            SectionRecord s;
            s.id = t[2]; s.rule = t[3]; s.version = (int)n; s.answers = ReadPairs(Unq(t[5]));
            if (t[7] != "-") s.parts = Split(t[7], ',');
            if (SectionNumber(s.id) > 0 && !r.Section(s.id)) r.sections.push_back(s);
        } else if (k == "node" && t.size() == 9 && Int(t[2], n)) {
            NodeRecord nr;
            nr.id = (int)n; nr.section = t[3]; nr.local = t[4]; nr.type = t[5]; nr.state = t[6]; nr.baseArg = Unq(t[7]);
            for (const auto& kv : ReadPairs(Unq(t[8]))) {
                const int pin = PinFromLabel(okay::vs::CanonicalNodeType(nr.type), kv.first);
                if (pin >= 0) nr.basePins[pin] = kv.second;
            }
            nodes.push_back(nr);
        } else if (k == "wire" && t.size() >= 8) {
            WireRecord w;
            w.section = t[2];
            if (t[3] == "x" && t.size() == 8 && Int(t[5], n)) { w.kind = 'x'; w.a = t[4]; w.pin = (int)n; w.c = t[6]; w.state = t[7]; }
            else if (t[3] == "w" && t.size() == 9 && Int(t[5], n) && Int(t[7], m)) { w.kind = 'w'; w.a = t[4]; w.pin = (int)n; w.c = t[6]; w.outPin = (int)m; w.state = t[8]; }
            else continue;
            wires.push_back(w);
        } else if (k == "var" && (t.size() == 7 || t.size() == 8)) {
            VarRecord v;
            v.key = t[2]; v.scope = t[3]; v.name = t[4]; v.users = Split(t[5], ','); v.def = Unq(t[6]);
            if (t.size() == 8) v.flag = t[7];
            r.vars.push_back(v);
        } else if (k == "frame" && t.size() == 10 && Int(t[3], n)) {
            FrameRecord f;
            f.section = t[2]; f.index = (int)n;
            long long x = 0, y = 0, w = 0, h = 0;
            if (!Int(t[4], x) || !Int(t[5], y) || !Int(t[6], w) || !Int(t[7], h)) continue;
            f.x = x; f.y = y; f.w = w; f.h = h; f.text = Unq(t[8]); f.hash = t[9];
            frames.push_back(f);
        }
    }
    // ---- Blocks: a mark is trusted only if it reconciles (6.1).
    std::set<int> claimedIds;
    std::set<std::pair<std::string, std::string>> seen;
    for (NodeRecord nr : nodes) {
        if (!r.Section(nr.section) || !seen.insert({nr.section, nr.local}).second) {
            r.dropped.push_back("a record of block '" + nr.local + "' in " + nr.section + " that has no section or is there twice");
            continue;
        }
        const VsEditNode* b = g.find(nr.id);
        if (nr.state == "live" || nr.state == "released") {
            if (!b) nr.state = "deleted";   // ids are never given twice: the person deleted it
            else if (okay::vs::CanonicalNodeType(nr.type) != b->type || claimedIds.count(nr.id)) {
                r.dropped.push_back("block #" + std::to_string(nr.id) + " ('" + nr.local + "' in " + nr.section + ") is not the " + nr.type + " that was made");
                continue;
            } else nr.type = b->type;   // an old name loaded under its current one: re-based, not a hand edit
            claimedIds.insert(nr.id);
        } else if (nr.state == "deleted") {
            nr.type = okay::vs::CanonicalNodeType(nr.type);
        } else {
            r.dropped.push_back("block #" + std::to_string(nr.id) + " has an unknown state '" + nr.state + "'");
            continue;
        }
        r.nodes.push_back(nr);
    }
    // ---- Wires: one the person removed between two blocks that are still there is `cut`.
    for (WireRecord w : wires) {
        if (!r.Section(w.section) || (w.state != "live" && w.state != "cut")) continue;
        const NodeRecord* a = r.Node(w.section, w.a);
        const NodeRecord* c = r.Node(w.section, w.c);
        if (w.state == "live" && a && c && a->state != "deleted" && c->state != "deleted") {
            bool there = false;
            if (w.kind == 'x') { for (const auto& l : g.execLinks) if (l.from == a->id && l.pin == w.pin && l.to == c->id) there = true; }
            else for (const auto& l : g.dataLinks) if (l.consumer == a->id && l.inPin == w.pin && l.producer == c->id && l.outPin == w.outPin) there = true;
            if (!there) w.state = "cut";
        }
        r.wires.push_back(w);
    }
    // ---- Frames: by place and hash; else the one frame with that hash; else the frame at that place in the list when its text, its
    // size or where it sits is still as made; else the one frame with that text; else dropped.
    std::vector<bool> taken(g.comments.size(), false);
    std::vector<int> found(frames.size(), -1);
    auto hashAt = [&](int i) { return ShortHash(FrameLine(g.comments[(std::size_t)i])); };
    const int nc = (int)g.comments.size();
    for (std::size_t k = 0; k < frames.size(); ++k) {
        const FrameRecord& f = frames[k];
        if (f.index >= 0 && f.index < nc && !taken[(std::size_t)f.index] && hashAt(f.index) == f.hash) { found[k] = f.index; taken[(std::size_t)f.index] = true; }
    }
    for (std::size_t k = 0; k < frames.size(); ++k) {
        if (found[k] >= 0) continue;
        const FrameRecord& f = frames[k];
        auto only = [&](auto pred) {
            int hit = -1, count = 0;
            for (int i = 0; i < nc; ++i) if (!taken[(std::size_t)i] && pred(i)) { hit = i; ++count; }
            return count == 1 ? hit : -1;
        };
        int i = only([&](int j) { return hashAt(j) == f.hash; });
        if (i < 0 && f.index >= 0 && f.index < nc && !taken[(std::size_t)f.index]) {
            const VsComment& c = g.comments[(std::size_t)f.index];
            if (c.text == f.text || (VsCoord(c.w) == f.w && VsCoord(c.h) == f.h) || (VsCoord(c.x) == f.x && VsCoord(c.y) == f.y)) i = f.index;
        }
        if (i < 0) i = only([&](int j) { return g.comments[(std::size_t)j].text == f.text; });
        if (i >= 0) { found[k] = i; taken[(std::size_t)i] = true; }
    }
    for (std::size_t k = 0; k < frames.size(); ++k) {
        if (!r.Section(frames[k].section) || r.Frame(frames[k].section)) continue;
        if (found[k] < 0) { r.dropped.push_back("the frame of " + frames[k].section + " (\"" + frames[k].text + "\") was not found"); continue; }
        FrameRecord f = frames[k];
        f.index = found[k];
        r.frames.push_back(f);
    }
    return r;
}

void WriteRecords(VsEditGraph& g, const Records& r) {
    std::vector<std::string> kept;
    for (const std::string& l : g.keptLines) if (!IsRecordLine(l)) kept.push_back(l);
    // Sections in the graph's plan order (the order its event blocks run in); the records' order when the plan cannot be made.
    std::vector<const SectionRecord*> order;
    {
        const Plan plan = Resolve(GraphSetup(r));
        if (plan.ok())
            for (const PlanSection& ps : plan.sections)
                if (const SectionRecord* s = r.Section(SectionOfLabel(ps.label))) order.push_back(s);
        if (order.size() != r.sections.size()) { order.clear(); for (const SectionRecord& s : r.sections) order.push_back(&s); }
    }
    for (const SectionRecord* s : order) {
        kept.push_back("#ob section " + s->id + " " + s->rule + " " + std::to_string(s->version) + " " + okay::vs::QuoteText(Pairs(s->answers)) +
                       " parts " + (s->parts.empty() ? std::string("-") : Join(s->parts, ",")));
        for (const VarRecord& v : r.vars)
            if (v.flag == "private" && v.users.size() == 1 && v.users[0] == s->id)
                kept.push_back("#ob var " + v.key + " " + v.scope + " " + v.name + " " + s->id + " " + okay::vs::QuoteText(v.def) + " private");
        for (const NodeRecord& n : r.nodes) {
            if (n.section != s->id) continue;
            std::map<std::string, std::string> pins;
            for (const auto& kv : n.basePins) pins[PinLabel(n.type, kv.first)] = kv.second;
            kept.push_back("#ob node " + std::to_string(n.id) + " " + s->id + " " + n.local + " " + n.type + " " + n.state + " " +
                           okay::vs::QuoteText(n.baseArg) + " " + okay::vs::QuoteText(Pairs(pins)));
        }
        for (const WireRecord& w : r.wires) if (w.section == s->id) kept.push_back("#ob wire " + s->id + " " + w.Key() + " " + w.state);
        if (const FrameRecord* f = r.Frame(s->id))
            kept.push_back("#ob frame " + s->id + " " + std::to_string(f->index) + " " + std::to_string(f->x) + " " + std::to_string(f->y) + " " +
                           std::to_string(f->w) + " " + std::to_string(f->h) + " " + okay::vs::QuoteText(f->text) + " " + f->hash);
    }
    for (const VarRecord& v : r.vars) {
        if (v.flag == "private") continue;
        kept.push_back("#ob var " + v.key + " " + v.scope + " " + v.name + " " + Join(v.users, ",") + " " + okay::vs::QuoteText(v.def) +
                       (v.flag.empty() ? "" : " " + v.flag));
    }
    g.keptLines = std::move(kept);
}

} // namespace okay::vs::builder
