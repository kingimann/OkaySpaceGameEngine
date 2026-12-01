#pragma once
// The Visual Script editor's loading bars (shared/VisualScriptAppWork.cpp draws them). Each job counts real items:
//   * VsGraphLoadJob: a graph file built node by node ("n of N nodes"), then its wires, values and settings line by line, through
//     the same per-line steps VsEditGraph::fromText uses (beginText / textLine / endText), so the result is the same graph;
//   * VsValidateJob: the checks of a graph, one node per step (its block exists, the wires into it fit its pins, the files its
//     fields name exist), then the whole-graph rules (the engine's checker) and the OkayScript export, one step each;
//   * VsLibraryJob: the block library built from the node registry (the engine API description included: one block per bound
//     property and method), one block per step, each with its search words, help and place worked out.
// Headless (no UI), so tests drive them directly. Written for this project.
#include "VisualScriptModel.hpp"
#include "../shared/WorkProgress.hpp"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace okay::editor::vsed {

using okay::work::SlicedJob;
using okay::work::WorkProgress;

class VsGraphLoadJob {
public:
    VsGraphLoadJob(const VsGraphLoadJob&) = delete;
    VsGraphLoadJob& operator=(const VsGraphLoadJob&) = delete;
    /// Load `path` (read now; Failed() when it cannot be). The result is a new graph; nothing on screen changes until the host
    /// takes it with Graph() once Done().
    explicit VsGraphLoadJob(const std::string& path) : m_path(path) {
        std::ifstream f(path, std::ios::binary);
        if (!f) { m_failed = true; return; }
        std::stringstream ss;
        ss << f.rdbuf();
        Begin(ss.str());
    }
    /// Load from text (paste, a test).
    VsGraphLoadJob(const std::string& path, const std::string& text) : m_path(path) { Begin(text); }

    /// Work for `budgetMs` (at least one line). False once done, failed or cancelled.
    /// Work for `budgetMs` (and at most `maxItems` nodes or wires; 0 = no cap). False once done, failed or cancelled.
    bool Pump(double budgetMs, std::size_t maxItems = 0) {
        if (m_failed || m_done || m_cancelled) return false;
        if (m_nodes->Running()) { m_nodes->Pump(budgetMs, maxItems); return true; }
        if (m_rest->Running()) { m_rest->Pump(budgetMs, maxItems); if (m_rest->Running()) return true; }
        if (!m_rest->Progress().finished) return false;
        m_graph.endText(m_state);
        m_graph.path = m_path;
        m_graph.dirty = false;
        m_done = true;
        return false;
    }
    void Finish() { while (Pump(1e9)) {} }
    void Cancel() { m_cancelled = true; if (m_nodes) m_nodes->Cancel(); if (m_rest) m_rest->Cancel(); }
    bool Done() const { return m_done; }
    bool Failed() const { return m_failed; }
    bool Cancelled() const { return m_cancelled; }
    /// The bar: the nodes first ("n of N nodes"), then the rest ("n of M lines").
    WorkProgress Progress() const {
        if (!m_nodes) { WorkProgress p; p.title = "Loading graph"; return p; }
        if (m_nodes->Running() || !m_rest || m_rest->Progress().done == 0) {
            WorkProgress p = m_nodes->Progress();
            if (m_cancelled) p.cancelled = true;
            return p;
        }
        WorkProgress p = m_rest->Progress();
        if (m_cancelled) p.cancelled = true;
        return p;
    }
    const WorkProgress& NodeProgress() const { return m_nodes->Progress(); }
    const WorkProgress& WireProgress() const { return m_rest->Progress(); }
    std::size_t NodeCount() const { return m_nodeLines.size(); }
    VsEditGraph& Graph() { return m_graph; }
    const std::string& Path() const { return m_path; }

private:
    void Begin(const std::string& text) {
        std::istringstream in(text);
        std::string line;
        while (std::getline(in, line)) (VsEditGraph::IsNodeLine(line) ? m_nodeLines : m_otherLines).push_back(line);
        m_graph.path = m_path;   // a graph's custom-node scripts are found beside it
        m_graph.beginText(text);
        const std::string name = m_path.empty() ? std::string("graph") : std::filesystem::u8path(m_path).filename().u8string();
        m_nodes.reset(new SlicedJob("Loading " + name, "nodes", m_nodeLines.size(),
                                    [this](std::size_t i) { m_graph.textLine(m_nodeLines[i], m_state); }));
        m_rest.reset(new SlicedJob("Wiring " + name, "lines", m_otherLines.size(),
                                   [this](std::size_t i) { m_graph.textLine(m_otherLines[i], m_state); }));
    }
    std::string m_path;
    std::vector<std::string> m_nodeLines, m_otherLines;
    VsEditGraph m_graph;
    VsEditGraph::LoadState m_state;
    std::unique_ptr<SlicedJob> m_nodes, m_rest;
    bool m_failed = false, m_done = false, m_cancelled = false;
};

/// The checks of a graph spread over steps: one per node, then the whole-graph rules, then the export. The issues are the same
/// kind the Problems list shows (okay::vs::VsIssue); repeats (the same node and message) are kept once.
class VsValidateJob {
public:
    VsValidateJob(const VsValidateJob&) = delete;
    VsValidateJob& operator=(const VsValidateJob&) = delete;
    VsValidateJob(const VsEditGraph& g, std::string baseDir) : m_graph(g), m_baseDir(std::move(baseDir)) {
        m_text = m_graph.toText();
        const std::size_t n = m_graph.nodes.size();
        m_job.reset(new SlicedJob("Checking graph", "steps", n + 2, [this, n](std::size_t i) {
            if (i < n) CheckNode(m_graph.nodes[i]);
            else if (i == n) for (const auto& is : okay::vs::ValidateGraphText(m_text, m_baseDir)) Add(is);
            else { std::vector<okay::vs::VsIssue> exp; CompileToOkayScript(m_graph, &exp); m_export = std::move(exp); }
        }));
    }
    bool Pump(double budgetMs, std::size_t maxItems = 0) { return m_job->Pump(budgetMs, maxItems); }
    void Finish() { m_job->Finish(); }
    void Cancel() { m_job->Cancel(); }
    const WorkProgress& Progress() const { return m_job->Progress(); }
    bool Done() const { return m_job->Progress().finished; }
    const std::vector<okay::vs::VsIssue>& Issues() const { return m_issues; }
    const std::vector<okay::vs::VsIssue>& ExportIssues() const { return m_export; }
    /// The text the checks were made for (VsCheckKey of it is what the editor compares).
    const std::string& Text() const { return m_text; }

private:
    void Add(const okay::vs::VsIssue& is) {
        const std::string key = std::to_string(is.node) + "|" + is.message;
        if (m_seen.insert(key).second) m_issues.push_back(is);
    }
    void CheckNode(const VsEditNode& n) {
        const VsDef* d = FindDef(n.type);
        if (!d) { Add({0, n.id, "unknown block '" + n.type + "' (its node script may be missing)"}); return; }
        // the wires into it: each producer's output must fit this input
        for (const VsDataLink& l : m_graph.dataLinks) {
            if (l.consumer != n.id) continue;
            const okay::vs::PinType from = VsOutPinType(m_graph, l.producer, l.outPin);
            const okay::vs::PinType to = VsInPinType(m_graph, n.id, l.inPin);
            if (!okay::vs::PinCompatible(from, to))
                Add({0, n.id, std::string("a ") + okay::vs::PinTypeName(from) + " is wired into a " + okay::vs::PinTypeName(to) + " input", l.inPin, 1});
        }
        // files its fields name (prefabs, scenes, sounds, graphs, scripts): they must exist beside the project
        auto checkFile = [&](const std::string& v, int pin) {
            static const char* kExt[] = {".okayprefab", ".okayscene", ".okayvs", ".wav", ".okay", ".lua", ".js", ".cs", ".png"};
            bool named = false;
            for (const char* e : kExt) {
                const std::size_t el = std::strlen(e);
                if (v.size() > el && v.compare(v.size() - el, el, e) == 0) named = true;
            }
            if (!named || v.find('\n') != std::string::npos) return;
            std::error_code ec;
            const std::filesystem::path p = std::filesystem::u8path(v);
            const bool ok = std::filesystem::exists(p, ec) ||
                            (!m_baseDir.empty() && std::filesystem::exists(std::filesystem::u8path(m_baseDir) / p, ec));
            if (!ok) Add({1, n.id, "the file '" + v + "' was not found", pin, pin >= 0 ? 1 : 0});
        };
        checkFile(n.arg, -1);
        for (const auto& kv : n.pinDefault) checkFile(kv.second, kv.first);
    }
    VsEditGraph m_graph;
    std::string m_baseDir, m_text;
    std::unique_ptr<SlicedJob> m_job;
    std::vector<okay::vs::VsIssue> m_issues, m_export;
    std::set<std::string> m_seen;
};

/// One row of the block library: a block (or an Actions step) with what the Add Block list searches and shows.
struct VsLibraryRow {
    const VsDef* def = nullptr;
    std::string title, help, place, key, keywords;
    int catIndex = -1;
    bool browse = true;
    VsLevel level = VsLevel::Intermediate;
};

/// The block library built from the registry (VsBuiltinRegistry: the hand-made blocks, one block per text-script builtin and
/// one per bound engine API property and method), one block per step.
class VsLibraryJob {
public:
    VsLibraryJob(const VsLibraryJob&) = delete;
    VsLibraryJob& operator=(const VsLibraryJob&) = delete;
    VsLibraryJob() {
        const std::vector<VsDef>& reg = Registry();
        m_job.reset(new SlicedJob("Building block library", "blocks", reg.size(), [this, &reg](std::size_t i) {
            const VsDef& d = reg[i];
            if (!d.type || okay::vs::VsNodeSuppressed(d.type) || VsPaletteHidden(d)) return;
            VsLibraryRow r;
            r.def = &d;
            r.title = d.title ? d.title : d.type;
            const char* help = VsNodeHelp(d.type);
            r.help = help ? help : "";
            const okay::vs::VsApiEntry* api = okay::vs::VsApiFind(d.type);
            const VsPlace place = api ? VsPlaceForApi(api->apiType.c_str(), api->member.c_str()) : VsPlaceForNode(d.type);
            r.place = place.category ? place.category : "";
            r.catIndex = VsPaletteCategoryIndex(place.category);
            r.browse = place.browse;
            r.key = VsPaletteNodeKey(d.type);
            r.keywords = VsPaletteKeywords(d);
            r.level = d.level;
            if (api) ++m_api;
            m_rows.push_back(std::move(r));
        }));
    }
    bool Pump(double budgetMs) { return m_job->Pump(budgetMs); }
    void Finish() { m_job->Finish(); }
    void Cancel() { m_job->Cancel(); }
    const WorkProgress& Progress() const { return m_job->Progress(); }
    bool Done() const { return m_job->Progress().finished; }
    const std::vector<VsLibraryRow>& Rows() const { return m_rows; }
    /// How many of the rows are engine API blocks (made from the binding table).
    std::size_t ApiRows() const { return m_api; }

private:
    std::unique_ptr<SlicedJob> m_job;
    std::vector<VsLibraryRow> m_rows;
    std::size_t m_api = 0;
};

} // namespace okay::editor::vsed
