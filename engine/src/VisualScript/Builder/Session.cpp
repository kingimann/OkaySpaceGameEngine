// OkayBuilder (docs/design/okaybuilder.md 7.2, 7.3, 7.5): the page's session and saved setups. What a person picked and answered
// is kept as setup lines; the cards are read from Resolve, the preview is BuildSetup on a scratch copy, Apply is BuildSetup on the
// graph, so the page has no logic of its own and no second copy of a rule. Saved setups are `okaybuilder 1 setup` text files.
// Written for this project from the design note (no outside code).
#include "okay/VisualScript/Builder/OkayBuilder.hpp"
#include "okay/VisualScript/QuickBlocks.hpp"
#include "okay/VisualScript/VsEditGraph.hpp"
#include "okay/VisualScript/VsTypes.hpp"
#include "BuildDetail.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace okay::vs::builder {

namespace fs = std::filesystem;

namespace {

/// A setup label from a rule id: its last part, dots as _ ("okay.core/move.keys" -> move_keys), `_2` ... when it is taken.
std::string NewLabel(const std::vector<SetupUse>& uses, const std::string& ruleId) {
    std::string base;
    const std::size_t slash = ruleId.rfind('/');
    for (char c : ruleId.substr(slash == std::string::npos ? 0 : slash + 1)) base += std::isalnum((unsigned char)c) ? c : '_';
    if (base.empty() || !std::isalpha((unsigned char)base[0])) base = "r" + base;
    auto taken = [&](const std::string& l) { for (const SetupUse& u : uses) if (u.label == l) return true; return false; };
    std::string label = base;
    for (int n = 2; taken(label); ++n) label = base + "_" + std::to_string(n);
    return label;
}

/// The full setup Resolve sees: the graph's own sections first, then the picks.
Setup FullSetup(const VsEditGraph* g, const std::vector<SetupUse>& uses) {
    Setup s = g ? detail::GraphSetup(ReadRecords(*g)) : Setup{};
    for (const SetupUse& u : uses) s.uses.push_back(u);
    return s;
}

std::string Quote(const std::string& t) { return "\"" + t + "\""; }

/// "8 Key Held, 4 Or, Every Frame": the blocks of a section by their table titles, most first.
std::string BlockSummary(const VsEditGraph& g, const std::vector<int>& ids) {
    std::map<std::string, int> count;
    std::vector<std::string> order;
    for (int id : ids) {
        const VsEditNode* n = g.find(id);
        if (!n) continue;
        const BlockInfo* b = FindBlock(n->type);
        const std::string title = b && !b->title.empty() ? b->title : n->type;
        if (!count[title]++) order.push_back(title);
    }
    std::stable_sort(order.begin(), order.end(), [&](const std::string& a, const std::string& b) { return count[a] > count[b]; });
    std::string out;
    for (const std::string& t : order) out += (out.empty() ? "" : ", ") + (count[t] > 1 ? std::to_string(count[t]) + " " : std::string()) + t;
    return out;
}

bool PlainName(const std::string& name) {
    if (name.empty() || name.size() > 60 || name.front() == ' ' || name.back() == ' ') return false;
    for (char c : name) if (!std::isalnum((unsigned char)c) && c != ' ' && c != '-' && c != '_') return false;
    return true;
}

} // namespace

// ---- Session ------------------------------------------------------------------------------------------------------------------

std::string Session::Add(const std::string& ruleId) {
    const Rule* r = FindRule(ruleId);
    if (!r || (int)uses.size() >= kMaxSections) return {};
    SetupUse u;
    u.label = NewLabel(uses, ruleId);
    u.rule = ruleId;
    uses.push_back(u);
    return u.label;
}

bool Session::Remove(const std::string& label) {
    for (std::size_t i = 0; i < uses.size(); ++i)
        if (uses[i].label == label) { uses.erase(uses.begin() + (std::ptrdiff_t)i); return true; }
    return false;
}

std::string Session::LabelOf(const std::string& ruleId) const {
    for (const SetupUse& u : uses) if (u.rule == ruleId) return u.label;
    return {};
}

bool Session::Set(const std::string& label, const std::string& question, const std::string& value) {
    for (SetupUse& u : uses) {
        if (u.label != label) continue;
        const Rule* r = FindRule(u.rule);
        if (!r || !r->Find(question) || value.size() > kMaxAnswerBytes) return false;
        u.answers[question] = value;
        return true;
    }
    return false;
}

std::string Session::Text() const {
    Setup s;
    s.uses = uses;
    return SetupText(s);
}

bool Session::Load(const std::string& text, std::vector<Problem>& problems) {
    Setup s;
    if (!ParseSetup(text, s, problems)) return false;
    uses = s.uses;
    return true;
}

std::vector<SessionCard> Session::Cards(const VsEditGraph* g, const std::set<std::string>& objectParts) const {
    const Plan plan = Resolve(FullSetup(g, uses), objectParts);
    std::vector<SessionCard> out;
    for (const SetupUse& u : uses) {
        SessionCard c;
        c.label = u.label;
        c.rule = FindRule(u.rule);
        const PlanSection* ps = nullptr;
        for (const PlanSection& s : plan.sections) if (s.label == u.label) ps = &s;
        if (c.rule) {
            for (const Question& q : c.rule->asks) {
                // what the person typed wins (a wrong answer stays in its box with its problem, so typing is never undone);
                // else the plan's (a provider's default), else the question's default
                std::string v = q.def;
                if (ps) if (auto it = ps->answers.find(q.name); it != ps->answers.end()) v = it->second;
                if (auto it = u.answers.find(q.name); it != u.answers.end()) v = it->second;
                std::string norm, why;
                c.answers[q.name] = CheckAnswer(q, v, norm, why) ? norm : v;
                if (!ps || ps->answers.count(q.name)) c.shown.push_back(&q);
            }
        }
        for (const PlanSection& s : plan.sections)
            if (s.addedFor == u.label && s.rule) c.alsoAdds.push_back(s.rule->title);
        for (const Problem& p : plan.problems) {
            bool mine = p.section == u.label;
            for (const PlanSection& s : plan.sections) if (s.label == p.section && s.addedFor == u.label) mine = true;
            if (mine) c.problems.push_back(p);
        }
        out.push_back(std::move(c));
    }
    return out;
}

SessionPreview Session::Preview(const VsEditGraph& g, const std::set<std::string>& objectParts) const {
    SessionPreview pv;
    if (uses.empty()) { pv.problems.push_back({"setup.empty", "Pick at least one thing for this object to do.", "", ""}); return pv; }
    VsEditGraph scratch;
    scratch.fromText(g.toText());
    scratch.path = g.path;
    const Plan plan = Resolve(FullSetup(&g, uses), objectParts);
    const BuildResult r = BuildSetup(scratch, Text(), objectParts);
    pv.ok = r.ok;
    pv.problems = r.problems;
    if (!r.ok) return pv;
    pv.sections = r.sections;
    pv.parts = r.parts;
    for (const std::string& p : r.parts) if (!objectParts.count(p)) pv.needs.push_back(p);
    pv.text = scratch.toText();
    // the rows, in plain words
    auto ruleTitle = [](const std::string& id) { const Rule* x = FindRule(id); return x ? x->title : id; };
    for (const BuiltSection& s : r.sections) {
        const Rule* rule = FindRule(s.rule);
        const PlanSection* ps = nullptr;
        for (const PlanSection& x : plan.sections) if (x.label == s.label) ps = &x;
        std::string row;
        if (ps && !ps->addedFor.empty()) {
            const PlanSection* forWhom = nullptr;
            for (const PlanSection& x : plan.sections) if (x.label == ps->addedFor) forWhom = &x;
            row = "Also adds " + Quote(ruleTitle(s.rule)) + ", which " + Quote(forWhom && forWhom->rule ? forWhom->rule->title : ps->addedFor) + " needs";
        } else {
            row = "Adds " + Quote(ruleTitle(s.rule));
            if (rule && ps) { const std::string w = AnswerWords(*rule, ps->answers); if (!w.empty()) row += " (" + w + ")"; }
        }
        if (s.blocks.empty()) row += ": no blocks, only a saved value the other parts share";
        else row += ": " + std::to_string(s.blocks.size()) + (s.blocks.size() == 1 ? " block" : " blocks") + " in one frame";
        pv.rows.push_back(row);
        if (!s.blocks.empty()) pv.rows.push_back("    " + BlockSummary(scratch, s.blocks));
    }
    // a provider the picks alone would add but the graph already has is used, not made again
    Setup alone;
    alone.uses = uses;
    for (const PlanSection& ps : Resolve(alone, objectParts).sections) {
        if (ps.addedFor.empty() || !ps.rule) continue;
        bool made = false;
        for (const BuiltSection& s : r.sections) if (s.rule == ps.rule->id) made = true;
        if (!made) pv.rows.push_back("Uses the " + Quote(ps.rule->title) + " this script already has (not made twice)");
    }
    for (const auto& v : scratch.vars) {
        bool had = false;
        for (const auto& o : g.vars) if (o.name == v.name) had = true;
        if (had) continue;
        pv.rows.push_back("Adds the saved value " + v.name + " (" + v.type + (v.scope == "scene" ? ", shared by the whole scene" : v.scope == "global" ? ", kept between scenes" : ", this object's own") +
                          (v.value.empty() ? std::string() : ", starts at " + v.value) + ")");
    }
    if (!g.nodes.empty()) pv.rows.push_back("Nothing already in this script is moved or changed; the new parts go below it");
    if (!pv.needs.empty()) pv.rows.push_back("The object that runs it needs: " + detail::Join(pv.needs, ", "));
    return pv;
}

BuildResult Session::Apply(VsEditGraph& g, const std::set<std::string>& objectParts) const {
    if (uses.empty()) {
        BuildResult r;
        r.problems.push_back({"setup.empty", "Pick at least one thing for this object to do.", "", ""});
        return r;
    }
    return BuildSetup(g, Text(), objectParts);
}

// ---- Words for the page ---------------------------------------------------------------------------------------------------------

std::vector<const Rule*> PageRules() {
    std::vector<const Rule*> out;
    for (const auto& kv : Rules()) if (kv.second.owner != "test") out.push_back(&kv.second);
    std::stable_sort(out.begin(), out.end(), [](const Rule* a, const Rule* b) {
        if (a->topic != b->topic) return a->topic < b->topic;
        if (a->order != b->order) return a->order < b->order;
        return a->title < b->title;
    });
    return out;
}

std::vector<std::pair<std::string, std::string>> ChoiceOptions(const Question& q) { return okay::vs::QbChoices(q.choices.c_str()); }

std::string AnswerWords(const Rule& r, const std::map<std::string, std::string>& answers) {
    std::vector<std::string> words;
    for (const Question& q : r.asks) {
        auto it = answers.find(q.name);
        if (it == answers.end()) continue;
        std::string v = it->second;
        if (q.kind == "Choice" || q.kind == "Preset")
            for (const auto& c : ChoiceOptions(q)) if (c.second == v) v = c.first;
        if (v.empty()) continue;
        words.push_back(v);
    }
    return detail::Join(words, ", ");
}

// ---- Saved setups -------------------------------------------------------------------------------------------------------------

std::string SetupFolder(const std::string& projectDir) {
    if (projectDir.empty()) return {};
    return (fs::u8path(projectDir) / "Assets" / "Builder" / "setups").u8string();
}

std::vector<std::string> SavedSetups(const std::string& folder) {
    std::vector<std::string> out;
    std::error_code ec;
    if (folder.empty() || !fs::is_directory(fs::u8path(folder), ec)) return out;
    for (const auto& e : fs::directory_iterator(fs::u8path(folder), ec)) {
        if (!e.is_regular_file(ec) || e.path().extension() != ".okayrule") continue;
        if (e.file_size(ec) > kMaxSetupBytes) continue;
        std::ifstream in(e.path(), std::ios::binary);
        std::string first;
        std::getline(in, first);
        if (!first.empty() && first.back() == '\r') first.pop_back();
        if (okay::vs::TokenizeLine(first) != std::vector<std::string>{"okaybuilder", "1", "setup"}) continue;
        out.push_back(e.path().stem().u8string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool SaveSetup(const std::string& folder, const std::string& name, const std::string& text, std::string& why) {
    if (folder.empty()) { why = "there is no folder to keep setups in"; return false; }
    if (!PlainName(name)) { why = "a setup's name is letters, numbers, spaces, - and _ (at most 60)"; return false; }
    Setup s;
    std::vector<Problem> problems;
    if (!ParseSetup(text, s, problems)) { why = problems.empty() ? "that is not a setup" : problems.front().message; return false; }
    std::error_code ec;
    fs::create_directories(fs::u8path(folder), ec);
    const fs::path path = fs::u8path(folder) / fs::u8path(name + ".okayrule");
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) { why = "the file could not be written"; return false; }
    out << SetupText(s);
    out.close();
    if (!out) { why = "the file could not be written"; return false; }
    return true;
}

bool ReadSetup(const std::string& folder, const std::string& name, std::string& text, std::string& why) {
    if (folder.empty() || !PlainName(name)) { why = "there is no setup '" + name + "'"; return false; }
    const fs::path path = fs::u8path(folder) / fs::u8path(name + ".okayrule");
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) { why = "there is no setup '" + name + "'"; return false; }
    if (fs::file_size(path, ec) > kMaxSetupBytes) { why = "the setup is too large"; return false; }
    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    text = ss.str();
    return true;
}

std::string GraphSetupText(const VsEditGraph& g) {
    Setup s = detail::GraphSetup(ReadRecords(g));
    // the graph's section labels ("#s000004") are not setup labels: each gets a plain one
    std::vector<SetupUse> plain;
    for (SetupUse u : s.uses) { u.label = NewLabel(plain, u.rule); plain.push_back(u); }
    s.uses = plain;
    return SetupText(s);
}

} // namespace okay::vs::builder
