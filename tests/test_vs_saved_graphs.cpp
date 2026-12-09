// Saved graphs keep loading: every graph under examples/ and assets/ still names only node types that exist
// (directly or through the alias table), and each one loads and runs a few frames. Display names changed in the
// plain-words pass; the saved identifiers did not, and this test is what proves it.
// Every graph in the repository (tests/ too), every recipe and every template also: saves, loads and saves again as the same text
// in the editor's model, holds no line of a kind the editor does not know, and has no wire to a pin its block does not have
// (the checker's wire.input.missing / wire.output.missing / flow.exit.missing / value.type.mismatch / wire.loop; docs/design/okaybuilder.md,
// Stages 0 to 2).
#include "test_framework.hpp"
#include "test_sandbox.hpp"
#include "VisualScriptModel.hpp"
#include "VsEditorActions.hpp"   // VsExtraRecipes
#include "okay/Components/VisualScriptComponent.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/VisualScript/NodeAliases.hpp"
#include "okay/VisualScript/NodeGraph.hpp"
#include "okay/VisualScript/VsTypes.hpp"
#include <Okay.hpp>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>

using namespace okay;
using namespace okay::editor::vsed;
namespace fs = std::filesystem;

namespace {
int g_keepChecked = 0, g_commentsKept = 0;
// What the editor does to a graph's text: load, save, load, save. The second save must equal the first (nothing is lost or
// reordered by a round trip), no line is of an unknown kind, no `ids` line appears where none is needed, and no wire names a pin
// its block does not have.
void CheckKeeps(const std::string& what, const std::string& text, const std::string& path) {
    ++g_keepChecked;
    VsEditGraph g; g.path = path; g.fromText(text);
    const std::string once = g.toText();
    VsEditGraph again; again.path = path; again.fromText(once);
    const bool same = again.toText() == once;
    CHECK(same);
    if (!same) std::printf("  %s: saving twice gives different text\n", what.c_str());
    for (const std::string& l : g.keptLines) {   // comments are kept; nothing else in these files is unknown to the editor
        const std::size_t first = l.find_first_not_of(" \t");
        const bool comment = first != std::string::npos && l[first] == '#';
        CHECK(comment);
        if (!comment) std::printf("  %s: a line of a kind the editor does not know: %s\n", what.c_str(), l.c_str());
        else ++g_commentsKept;
    }
    CHECK(g.idsLineValue() == 0 && once.find("#ob ids") == std::string::npos && once.find("\nids ") == std::string::npos);
    for (const std::string& t : {text, once})
        for (const okay::vs::VsIssue& is : okay::vs::ValidateGraphText(t, path.empty() ? std::string() : fs::path(path).parent_path().string())) {
            // Stage 0's three codes and Stage 2's new rules (a typed value that does not fit its pin, a value wire loop): none of the
            // repository's graphs, recipes or templates may get one.
            const bool pinGone = is.code == "wire.input.missing" || is.code == "wire.output.missing" || is.code == "flow.exit.missing" ||
                                 is.code == "value.type.mismatch" || is.code == "wire.loop";
            CHECK(!pinGone);
            if (pinGone) std::printf("  %s: block #%d: %s\n", what.c_str(), is.node, is.message.c_str());
        }
}
} // namespace

int main() {
    // The graphs are read from the checkout by absolute path, but run in a sandbox: some of them save
    // (save.okaysave) or write files relative to the current folder, and those must not land in the
    // checkout (they did, and a test running beside this one that guards the source tree failed).
    const fs::path source = fs::absolute(OKAY_SOURCE_DIR);
    okaytest::Sandbox sandbox("vs_saved_graphs", OKAY_SOURCE_DIR);
    RUN_SUITE("vs_saved_graphs");
    auto sink = okay::Log::sink;
    okay::Log::sink = [](okay::Log::Level, const std::string&) {};
    std::set<std::string> known;
    for (const VsDef& d : Registry()) known.insert(d.type);
    int graphs = 0, nodes = 0, retired = 0;
    for (const char* sub : {"examples", "assets"}) {
        const fs::path root = source / sub;
        if (!fs::exists(root)) continue;
        for (const auto& e : fs::recursive_directory_iterator(root)) {
            if (!e.is_regular_file() || e.path().extension() != ".okayvs") continue;
            std::ifstream in(e.path());
            std::stringstream ss; ss << in.rdbuf();
            const std::string text = ss.str();
            ++graphs;
            std::istringstream lines(text);
            std::string line;
            while (std::getline(lines, line)) {
                if (line.rfind("node ", 0) != 0) continue;
                std::istringstream w(line);
                std::string kw, id, type;
                w >> kw >> id >> type;
                ++nodes;
                const std::string canon = okay::vs::CanonicalNodeType(type);
                if (canon != type) ++retired;
                const bool ok = known.count(canon) > 0 || okay::vs::MakeNode(canon, {}, nullptr) != nullptr;
                CHECK(ok);
                if (!ok) std::printf("  %s: unknown saved id '%s'\n", e.path().string().c_str(), type.c_str());
            }
            Scene scene("Saved");
            auto* vs = scene.CreateGameObject("A")->AddComponent<VisualScriptComponent>();
            std::string err;
            const bool loaded = vs->LoadFromText(text, &err);
            CHECK(loaded);
            if (!loaded) std::printf("  %s did not load: %s\n", e.path().string().c_str(), err.c_str());
            scene.Start();
            scene.Update(0.016f);
            scene.Update(0.016f);
        }
    }
    CHECK(graphs >= 30);
    // The editor's round trip, for the same graphs and the ones under tests/ (those are not run here: some are test data
    // that needs its own scene), then every ready-made graph the editor can insert.
    for (const char* sub : {"examples", "assets", "tests"}) {
        const fs::path root = source / sub;
        if (!fs::exists(root)) continue;
        for (const auto& e : fs::recursive_directory_iterator(root)) {
            if (!e.is_regular_file() || e.path().extension() != ".okayvs") continue;
            std::ifstream in(e.path(), std::ios::binary);
            std::stringstream ss; ss << in.rdbuf();
            CheckKeeps(fs::relative(e.path(), source).generic_string(), ss.str(), e.path().string());
        }
    }
    const int files = g_keepChecked;
    CHECK(files >= 70);   // 72 on 2026-12-09
    for (const VsRecipe& r : VsRecipes()) CheckKeeps(std::string("recipe ") + r.name, r.graph, "");
    for (const VsExtraRecipe& r : VsExtraRecipes()) CheckKeeps(std::string("recipe ") + r.name, r.text, "");
    for (const VsTemplate& t : VsTemplates()) CheckKeeps(std::string("template ") + t.name, t.graph, "");
    std::printf("  save, load, save gives the same text: %d graph files, %d recipes and templates; %d comment lines kept\n", files, g_keepChecked - files, g_commentsKept);
    // The missing-pin warnings count value pins from the engine's pin-type table; the editor draws pins from its own list. If the two
    // disagreed about how many pins a block has, a wire the editor let someone make would get a warning.
    int disagree = 0;
    for (const VsDef& d : Registry()) {
        const okay::vs::NodeSignature* sig = okay::vs::SignatureFor(d.type);
        if (!sig || IsFunctionNode(d.type) || okay::vs::FindQuickBlock(d.type) || okay::vs::IsCustomNodeType(d.type)) continue;
        if (sig->ins.size() == d.dataIn.size() && sig->outs.size() == d.dataOut.size()) continue;
        ++disagree;
        std::printf("  %s: the editor has %d inputs and %d outputs, the pin-type table %d and %d\n", d.type, (int)d.dataIn.size(),
                    (int)d.dataOut.size(), (int)sig->ins.size(), (int)sig->outs.size());
    }
    CHECK(disagree == 0);
    std::printf("  saved graphs loaded and run: %d graphs, %d nodes, %d through the alias table\n", graphs, nodes, retired);
    okay::Log::sink = sink;
    CHECK(sandbox.Verify());   // nothing was written into the source tree
    TEST_MAIN_RESULT();
}
