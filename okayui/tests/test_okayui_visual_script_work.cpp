// Visual Script editor loading bars (shared/VisualScriptAppWork.cpp, editor/VisualScriptLoad.hpp): every bar counts real work.
//   * a large generated graph (3000 blocks) loads over frames: "n of 3000 nodes" rises from 0 to 3000, then its wires and values
//     line by line, and only then does its tab open, with exactly the graph the one-shot loader makes; no frame is blocked;
//     cancelling a load opens nothing;
//   * that graph's checks run one node per step ("n of 3002 steps") and give at least every problem the engine's checker gives;
//   * the block library is built from the node registry (the engine API's bound members included) one block per step, from 0 to
//     the registry's size; cancelling it stops it part way.
#include "test_framework.hpp"
#include "OkayUIAppTestKit.hpp"
#include "VisualScriptApp.hpp"
#include "VisualScriptLoad.hpp"

#include <chrono>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

using namespace okayuitest;
namespace UI = OkayUI;
namespace fs = std::filesystem;
namespace vsed = okay::editor::vsed;

namespace {
const okay::work::WorkProgress* Find(const std::vector<okay::work::WorkProgress>& w, const std::string& start) {
    for (const auto& p : w) if (p.title.rfind(start, 0) == 0) return &p;
    return nullptr;
}
std::string BigGraph(int n) {
    std::string t = "node 0 OnStart\nentry OnStart 0\npos 0 0 0\n";   // the entry line: the chain runs (as a saved graph has it)
    for (int i = 1; i <= n; ++i) {
        t += "node " + std::to_string(i) + " Print\n";
        t += "default " + std::to_string(i) + " 0 \"step " + std::to_string(i) + "\"\n";
        t += "pos " + std::to_string(i) + " " + std::to_string(300 * (i % 40)) + " " + std::to_string(120 * (i / 40)) + "\n";
        t += "exec " + std::to_string(i - 1) + " 0 " + std::to_string(i) + "\n";
    }
    return t;
}
}

int main() {
    RUN_SUITE("Visual Script loading bars (large graph, its checks, the block library)");
    Reset();
    const fs::path dir = fs::temp_directory_path() / "okay_vs_work_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    const int kNodes = 3000;
    const std::string text = BigGraph(kNodes);
    WriteFile(dir / "Assets/Big.okayvs", text);
    WriteFile(dir / "Assets/Big2.okayvs", text);
    const std::string big = (dir / "Assets/Big.okayvs").u8string(), big2 = (dir / "Assets/Big2.okayvs").u8string();

    // the one-shot loader's graph, to compare with
    vsed::VsEditGraph oneShot;
    oneShot.path = big;
    oneShot.fromText(text);
    CHECK((int)oneShot.nodes.size() == kNodes + 1);

    {   // ---- the job alone: counts from 0 to N, the same graph ----
        vsed::VsGraphLoadJob job(big);
        CHECK(!job.Failed());
        CHECK(job.NodeCount() == (std::size_t)kNodes + 1);
        std::vector<std::size_t> nodeCounts;
        while (job.Pump(0.0)) if (job.NodeProgress().done < job.NodeProgress().total) nodeCounts.push_back(job.NodeProgress().done);
        CHECK(job.Done());
        CHECK(job.NodeProgress().done == (std::size_t)kNodes + 1);   // ends at N
        CHECK(job.WireProgress().done == job.WireProgress().total);
        CHECK(job.Graph().toText() == oneShot.toText());
        CHECK(job.Graph().execLinks.size() == oneShot.execLinks.size());
    }

    Sim sim(1100, 700);
    vsapp::VisualScriptApp::Config cfg;
    cfg.idPrefix = "##test_vswork";
    cfg.workBudgetMs = 2.0;
    vsapp::VisualScriptApp app(cfg);
    auto ui = [&] { app.Frame(0, 0, 1100, 700); };
    CHECK(app.OpenFolder(dir.u8string()));
    sim.Frames(2, ui);
    const int tabsBefore = app.TabCount();

    {   // ---- a large graph opens over frames ----
        CHECK(app.BeginOpenFile(big));
        CHECK(app.TabCount() == tabsBefore);   // not yet: it is being built
        std::vector<std::size_t> nodes, wires;
        double worst = 0.0;
        for (int guard = 0; guard < 100000; ++guard) {
            const auto w = app.Work();
            const auto* l = Find(w, "Loading Big.okayvs");
            const auto* r = Find(w, "Wiring Big.okayvs");
            if (!l && !r) break;
            if (l) { nodes.push_back(l->done); CHECK(l->total == (std::size_t)kNodes + 1); CHECK(l->unit == "nodes"); }
            if (r) wires.push_back(r->done);
            const auto t = std::chrono::steady_clock::now();
            sim.Frame(ui);
            worst = std::max(worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
        }
        CHECK(nodes.size() > 3);   // spread over frames
        CHECK(!nodes.empty() && nodes.front() == 0);
        bool rising = true;
        for (std::size_t i = 1; i < nodes.size(); ++i) rising = rising && nodes[i] > nodes[i - 1];
        for (std::size_t i = 1; i < wires.size(); ++i) rising = rising && wires[i] > wires[i - 1];
        CHECK(rising);
        CHECK(app.TabCount() == tabsBefore + 1);   // ...and now it is open
        CHECK(app.Active().g.toText() == oneShot.toText());
        CHECK(!app.Active().g.dirty);
        CHECK(worst < 400.0);
        std::cout << "  load: " << nodes.size() << " node counts, " << wires.size() << " wire counts, slowest frame " << worst << " ms\n";
    }
    {   // ---- its checks, one node per step ----
        std::vector<std::size_t> steps;
        for (int guard = 0; guard < 100000; ++guard) {
            const auto* c = Find(app.Work(), "Checking graph");
            if (!c) { if (!steps.empty()) break; sim.Frame(ui); continue; }
            CHECK(c->total == (std::size_t)kNodes + 3);   // every node, then the whole-graph rules, then the export
            steps.push_back(c->done);
            sim.Frame(ui);
        }
        CHECK(steps.size() > 3);
        bool rising = true;
        for (std::size_t i = 1; i < steps.size(); ++i) rising = rising && steps[i] > steps[i - 1];
        CHECK(rising);
        std::set<std::string> got;
        for (const auto& is : app.Active().issues) got.insert(is.message);
        bool all = true;
        // the engine's checker on the text the window holds (the editor writes the entry lines and defaults its own way)
        for (const auto& is : okay::vs::ValidateGraphText(app.Active().g.toText(), dir.u8string())) {
            if (!got.count(is.message)) std::cout << "  the window's check is missing: node " << is.node << ": " << is.message << "\n";
            all = all && got.count(is.message);
        }
        CHECK(all);   // at least what the engine's checker says
        std::cout << "  check: " << steps.size() << " frames, " << app.Active().issues.size() << " problems\n";
    }
    {   // ---- cancelling a load opens nothing ----
        const int tabs = app.TabCount();
        CHECK(app.BeginOpenFile(big2));
        CHECK(app.PumpWork(0.0));
        const auto* l = Find(app.Work(), "Loading Big2.okayvs");
        CHECK(l && l->done == 1);
        app.CancelWork("Loading Big2.okayvs");
        CHECK(Find(app.Work(), "Loading Big2") == nullptr);
        sim.Frames(3, ui);
        CHECK(app.TabCount() == tabs);
    }
    {   // ---- the block library ----
        app.RebuildLibrary();
        const okay::work::WorkProgress p0 = app.LibraryProgress();
        CHECK(p0.total == vsed::Registry().size());
        CHECK(p0.done == 0);
        CHECK(p0.unit == "blocks");
        std::vector<std::size_t> counts;
        for (int guard = 0; guard < 100000 && !app.LibraryProgress().finished; ++guard) {
            counts.push_back(app.LibraryProgress().done);
            sim.Frame(ui);
        }
        CHECK(app.LibraryProgress().finished);
        CHECK(app.LibraryProgress().done == vsed::Registry().size());   // ends at N
        CHECK(counts.size() > 1);
        CHECK(app.LibraryApiBlocks() > 0);   // blocks made from the engine API's binding table
        CHECK(!app.PaletteRows().empty());
        std::cout << "  library: " << app.LibraryProgress().total << " blocks (" << app.LibraryApiBlocks() << " from the engine API), "
                  << counts.size() << " frames\n";
        // cancelled part way
        app.RebuildLibrary();
        app.PumpWork(0.0); app.PumpWork(0.0);
        CHECK(app.LibraryProgress().done == 2);
        app.CancelWork("Building block library");
        CHECK(app.LibraryProgress().cancelled);
        app.PumpWork(0.0);
        CHECK(app.LibraryProgress().done == 2);   // stopped
    }

    // ---- UI round 23 (VS-19): the keys work before the first click; a text field keeps its own keys ----
    {
        vsed::Session() = vsed::VsSession{};
        Sim ks(1000, 640);
        vsapp::VisualScriptApp::Config kc;
        kc.idPrefix = "##test_vskeys";
        vsapp::VisualScriptApp kapp(kc);
        auto kui = [&] { kapp.Frame(0, 0, 1000, 640); };
        kapp.NewGraph(true);
        kapp.FinishWork();
        ks.Move(500, 300);   // over the canvas, but never clicked
        ks.Frames(2, kui);
        CHECK(!kapp.PaletteOpen());
        CHECK(kapp.WantsKeyboard());
        ks.Hold(UI::KeyId_Space, true); ks.Frame(kui); ks.Hold(UI::KeyId_Space, false); ks.Frame(kui);
        CHECK(kapp.PaletteOpen());   // Space opened Add Block with no click on the canvas
        // the Blocks list's search field has the keyboard: Delete edits its text and leaves the selected block alone
        const std::size_t blocks = kapp.Active().g.nodes.size();
        kapp.Active().sel = {kapp.Active().g.nodes.front().id};
        ks.Type("wait");
        ks.Frames(2, kui);
        ks.Hold(UI::KeyId_Delete, true); ks.Frame(kui); ks.Hold(UI::KeyId_Delete, false); ks.Frame(kui);
        ks.Hold(UI::KeyId_Backspace, true); ks.Frame(kui); ks.Hold(UI::KeyId_Backspace, false); ks.Frame(kui);
        CHECK(kapp.Active().g.nodes.size() == blocks);
        CHECK(!kapp.PaletteRows().empty());
        // a new graph gives the canvas the keys back: Delete takes the selected block away
        kapp.ShowSideTab(0);
        kapp.NewGraph(true);
        ks.Frames(2, kui);
        const std::size_t before = kapp.Active().g.nodes.size();
        kapp.Active().sel = {kapp.Active().g.nodes.back().id};
        ks.Hold(UI::KeyId_Delete, true); ks.Frame(kui); ks.Hold(UI::KeyId_Delete, false); ks.Frame(kui);
        CHECK(kapp.Active().g.nodes.size() + 1 == before);
    }

    fs::remove_all(dir, ec);
    TEST_MAIN_RESULT();
}
