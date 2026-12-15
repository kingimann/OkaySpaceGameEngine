// Script Editor loading bars (shared/ScriptIdeAppWork.cpp): every bar counts real work and the frame is not blocked.
//   * a large generated script (about 700 KB, 25 000 lines) opens over several frames: its "KB" count goes from 0 to the file's
//     size in KB, then its "lines" count goes from 0 to its line count (each line's colouring worked out), and only then is
//     the tab open with the whole text; no single frame of that work takes long; cancelling the read opens nothing;
//   * many script files (400) are indexed on a worker: "n of 400 files" rises to 400, Go to Definition then finds a function
//     in one of them; a cancelled index hands nothing over;
//   * Check All Scripts checks one file per step: the count rises by one per step to N, the files with mistakes are listed;
//     cancelling it stops it with nothing listed;
//   * F11 and Shift+F11 step the debugger while a script is paused and are the bookmark keys otherwise.
#include "test_framework.hpp"
#include "OkayUIAppTestKit.hpp"
#include "ScriptIdeApp.hpp"
#include "ScriptIdeRows.hpp"   // CheckAllNotice: the status line after Check All Scripts

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

using namespace okayuitest;
namespace UI = OkayUI;
namespace fs = std::filesystem;
namespace si = scriptide;

namespace {
double Ms(std::chrono::steady_clock::time_point a) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
}
const si::WorkProgress* Find(const std::vector<si::WorkProgress>& w, const std::string& titleStart) {
    for (const auto& p : w) if (p.title.rfind(titleStart, 0) == 0) return &p;
    return nullptr;
}
}

int main() {
    RUN_SUITE("Script Editor loading bars (large file, project index, Check All Scripts)");
    Reset();
    const fs::path dir = fs::temp_directory_path() / "okay_script_ide_work_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    const fs::path proj = dir / "Big Project";

    // ---- a large generated script ----
    std::string big;
    for (int i = 0; i < 25000; ++i)
        big += "var value" + std::to_string(i) + " = " + std::to_string(i) + " * 2 + 1   // line " + std::to_string(i + 1) + "\n";
    WriteFile(proj / "Assets/Scripts/Huge.okay", big);
    WriteFile(proj / "Assets/Scripts/Huge2.okay", big);
    std::size_t lines = 1;   // the editor's lines: one more than the newlines (the empty line after the last one)
    for (char c : big) lines += c == '\n';
    // ---- many script files, a few with a mistake ----
    const int kFiles = 400;
    for (int i = 0; i < kFiles; ++i) {
        std::string text = "var hp" + std::to_string(i) + " = 10\n\nfunction Unit" + std::to_string(i) + "Tick(dt) {\n    hp" +
                           std::to_string(i) + " = hp" + std::to_string(i) + " - dt\n}\n";
        if (i % 50 == 7) text += "function Broken" + std::to_string(i) + "( {\n";   // a syntax error the checker reports
        WriteFile(proj / "Assets/Scripts/Units" / ("Unit" + std::to_string(i) + ".okay"), text);
    }
    const int kScripts = kFiles + 2;

    Sim sim(1000, 640);
    si::ScriptIdeApp::Config cfg;
    cfg.idPrefix = "##test_work";
    cfg.useCodeFont = false;
    cfg.languageServer = false;   // no okayscript lsp started by an okayscript on PATH (tests/test_script_ide_compiled.cpp tests it)
    cfg.workBudgetMs = 2.0;
    cfg.largeFileBytes = 64 * 1024;
    si::ScriptIdeApp app(cfg);
    auto ui = [&] { app.Frame(0, 0, 1000, 640); };

    // ---- the project index (worker thread) ----
    CHECK(app.OpenFolder(proj.u8string()));
    CHECK((int)app.ProjectScripts().size() == kScripts);
    {
        std::vector<std::size_t> seen;
        for (int guard = 0; guard < 100000; ++guard) {
            const si::WorkProgress p = app.IndexProgress();
            seen.push_back(p.done);
            CHECK(p.total == (std::size_t)kScripts);
            if (p.finished) break;
            sim.Frame(ui);   // the frame goes on while the worker reads
        }
        bool rising = true;
        for (std::size_t i = 1; i < seen.size(); ++i) rising = rising && seen[i] >= seen[i - 1];
        CHECK(rising);
        CHECK(seen.front() <= seen.back());
        CHECK(app.IndexProgress().done == (std::size_t)kScripts);   // ends at N
        sim.Frame(ui);   // the finished index is picked up
        CHECK(app.IndexReady());
        std::cout << "  index: " << seen.size() << " looks, from " << seen.front() << " to " << seen.back() << " of " << kScripts << "\n";
    }
    // Go to Definition uses it: a function defined only in Unit321.okay
    CHECK(app.OpenFile((proj / "Assets/Scripts/Units/Unit0.okay").u8string()));
    CHECK(app.GoToDefinition("Unit321Tick"));
    CHECK(app.ActivePath().find("Unit321.okay") != std::string::npos);

    // ---- a cancelled index hands nothing over ----
    {
        si::ScriptIdeApp other(cfg);
        CHECK(other.OpenFolder(proj.u8string()));   // starts the build
        other.CancelWork("Indexing scripts");
        CHECK(other.IndexProgress().cancelled);
        CHECK(other.IndexProgress().done <= (std::size_t)kScripts);
        other.PumpWork(1.0);
        CHECK(!other.IndexReady());
    }

    // ---- a large file opens over several frames ----
    {
        const std::string path = (proj / "Assets/Scripts/Huge.okay").u8string();
        CHECK(app.OpenFile(path));
        CHECK(app.ActivePath().find("Huge.okay") == std::string::npos);   // not open yet: it is being read
        const si::WorkProgress* r = Find(app.Work(), "Opening Huge.okay");
        CHECK(r != nullptr);
        const std::size_t kb = (big.size() + 1023) / 1024;
        if (r) { CHECK(r->total == kb); CHECK(r->done == 0); CHECK(r->unit == "KB"); }
        std::vector<std::size_t> readCounts, lineCounts;
        double worst = 0.0, total = 0.0;
        int frames = 0;
        for (int guard = 0; guard < 100000; ++guard) {
            const auto w = app.Work();
            const si::WorkProgress* o = Find(w, "Opening Huge");
            const si::WorkProgress* c = Find(w, "Colouring Huge");
            if (!o && !c) break;
            if (o) readCounts.push_back(o->done);
            if (c) { lineCounts.push_back(c->done); CHECK(c->total == lines); CHECK(c->unit == "lines"); }
            const auto t = std::chrono::steady_clock::now();
            sim.Frame(ui);
            const double ms = Ms(t);
            worst = std::max(worst, ms);
            total += ms;
            ++frames;
        }
        CHECK(readCounts.size() > 3);   // spread over frames, not one
        CHECK(lineCounts.size() > 3);
        bool rising = true;
        for (std::size_t i = 1; i < readCounts.size(); ++i) rising = rising && readCounts[i] > readCounts[i - 1];
        for (std::size_t i = 1; i < lineCounts.size(); ++i) rising = rising && lineCounts[i] > lineCounts[i - 1];
        CHECK(rising);
        CHECK(!readCounts.empty() && readCounts.front() == 0);
        CHECK(!lineCounts.empty() && lineCounts.front() == 0);
        CHECK(app.ActivePath().find("Huge.okay") != std::string::npos);   // ...and now it is open
        CHECK(app.ActiveText() == big);
        // no frame was blocked by the whole job (the work's slice is 2 ms; drawing a frame is the rest). A busy shared CI machine can
        // stall one frame past 250 ms (main, 2026-12-15); a frame that did the whole job would also hold most of the total time
        CHECK(worst < 250.0 || worst < 0.5 * total);
        std::cout << "  large file: " << frames << " frames, read counts " << readCounts.size() << ", line counts "
                  << lineCounts.size() << ", slowest frame " << worst << " ms\n";
    }
    // ---- cancelling the read opens nothing ----
    {
        const std::string path = (proj / "Assets/Scripts/Huge2.okay").u8string();
        CHECK(app.OpenFile(path));
        CHECK(app.PumpWork(0.0));   // one piece
        const si::WorkProgress* o = Find(app.Work(), "Opening Huge2");
        CHECK(o && o->done == 1);
        app.CancelWork("Opening Huge2.okay");
        CHECK(Find(app.Work(), "Opening Huge2") == nullptr);
        sim.Frames(3, ui);
        bool open = false;
        for (const auto& f : app.OpenFiles()) open = open || f.find("Huge2") != std::string::npos;
        CHECK(!open);
    }

    // ---- Check All Scripts: one file per step ----
    {
        CHECK(app.CheckAllScripts());
        std::vector<std::size_t> counts;
        for (int guard = 0; guard < 100000; ++guard) {
            const si::WorkProgress* p = Find(app.Work(), "Checking project scripts");
            if (!p) break;
            CHECK(p->total == (std::size_t)kScripts);
            counts.push_back(p->done);
            app.PumpWork(0.0);   // a zero budget still does one item
        }
        CHECK(counts.size() == (std::size_t)kScripts);
        bool byOne = true;
        for (std::size_t i = 0; i < counts.size(); ++i) byOne = byOne && counts[i] == i;
        CHECK(byOne);   // 0, 1, 2, ... N-1, then done at N
        int broken = 0;
        for (const auto& kv : app.ProjectProblems()) broken += kv.first.find("Unit") != std::string::npos;
        CHECK(broken == kFiles / 50);   // Unit7, Unit57, ... each has one syntax error
        int errors = 0, warnings = 0;
        for (const auto& kv : app.ProjectProblems())
            for (const auto& d : kv.second) (d.severity == 0 ? errors : warnings)++;
        // the status line counts them, one of each in the singular (okayscriptide::CheckAllNotice; it said "1 warnings in 1 files")
        CHECK(app.Notice() == okayscriptide::CheckAllNotice(kScripts, errors, warnings, (int)app.ProjectProblems().size()));
        CHECK(app.Notice().find("Checked " + std::to_string(kScripts) + " scripts: ") == 0);
        std::cout << "  check all: " << counts.size() << " steps, " << app.ProjectProblems().size() << " files with problems\n";
    }
    {   // cancelled part way: stops, keeps nothing
        CHECK(app.CheckAllScripts());
        app.PumpWork(0.0); app.PumpWork(0.0); app.PumpWork(0.0);
        const si::WorkProgress* p = Find(app.Work(), "Checking project scripts");
        CHECK(p && p->done == 3);
        app.CancelWork("Checking project scripts");
        CHECK(Find(app.Work(), "Checking project scripts") == nullptr);
        CHECK(app.ProjectProblems().empty());
    }

    // ---- F11 and Shift+F11: the debugger's step keys while a script is paused, the bookmark keys otherwise (UI round 19) ----
    // The Run menu and the Debugger panel have always said "Step Into (F11)" and "Step Out (Shift+F11)", but the bookmark keys were
    // looked at first, so while paused F11 put a mark on the line and Shift+F11 opened the Bookmarks list; neither stepped.
    {
        Sim ksim(1000, 640);
        si::ScriptIdeApp::Config kc = cfg;
        kc.idPrefix = "##test_work_keys";
        kc.settingsPath.clear();
        std::vector<std::string> debugCalls;
        kc.debug = [&debugCalls](const std::string& c) { debugCalls.push_back(c); };
        si::ScriptIdeApp keys(kc);
        auto kui = [&] { keys.Frame(0, 0, 1000, 640); };
        si::DocumentSpec spec;
        spec.key = "scene:keys/0";
        spec.label = "Keys.lua";
        spec.language = "lua";
        spec.text = "local a = 1\nlocal b = 2\nlocal c = a + b\nprint(c)\n";
        CHECK(keys.OpenDocument(spec));
        ksim.Frames(2, kui);
        UI::CodeEdit* e = keys.ActiveEdit();
        CHECK(e != nullptr);
        if (e) {
            auto keyOf = [&](const char* title) {   // the key the command list (Ctrl+Shift+P) shows beside a command
                for (const si::AppCommand& c : keys.Commands()) if (c.title == title) return c.shortcut;
                return std::string("(no such command)");
            };
            auto pressF9 = [&] { ksim.Hold(UI::KeyId_F9, true); ksim.Frame(kui); ksim.Hold(UI::KeyId_F9, false); ksim.Frame(kui); };
            auto press = [&](bool shift) {
                ksim.shift = shift;
                ksim.Hold(UI::KeyId_F11, true); ksim.Frame(kui); ksim.Hold(UI::KeyId_F11, false);
                ksim.shift = false;
                ksim.Frame(kui);
            };
            e->Focus();
            e->SetCaret(UI::CodePos{1, 0});
            // not paused: F11 marks the caret's line and Shift+F11 lists the marks, as before; the debugger hears nothing
            press(false);
            CHECK(keys.Breakpoints(spec.key) == std::vector<int>{2});
            press(true);
            CHECK(keys.PickerOpen() != 0);
            ksim.Hold(UI::KeyId_Escape, true); ksim.Frame(kui); ksim.Hold(UI::KeyId_Escape, false); ksim.Frame(kui);
            CHECK(keys.PickerOpen() == 0);
            CHECK(debugCalls.empty());
            // paused on line 3: F11 steps into, Shift+F11 steps out; no mark is added or taken away and no list opens
            CHECK(keys.SetExecutionLine(spec.key, 3));
            ksim.Frames(40, kui);   // over 0.45 s since the last Shift: a second Shift sooner is "Shift twice" (Search Everywhere)
            press(false);
            CHECK(debugCalls == std::vector<std::string>{"into"});
            CHECK(keys.Breakpoints(spec.key) == std::vector<int>{2});
            press(true);
            CHECK(debugCalls == (std::vector<std::string>{"into", "out"}));
            CHECK(keys.PickerOpen() == 0);
            CHECK(keys.Breakpoints(spec.key) == std::vector<int>{2});
            // while paused F9 still takes away and adds the mark on the caret's line (the marks are the breakpoints), and the
            // command list shows the keys that work now, as the Go menu does: F9, and no key for the Bookmarks list
            CHECK(keyOf("Toggle Bookmark") == "F9" && keyOf("Bookmarks...").empty());
            e->SetCaret(UI::CodePos{1, 0});
            pressF9();
            CHECK(keys.Breakpoints(spec.key).empty());
            pressF9();
            CHECK(keys.Breakpoints(spec.key) == std::vector<int>{2});
            CHECK(debugCalls.size() == 2);
            // running again: the same keys are the bookmark keys again
            CHECK(keys.SetExecutionLine(spec.key, 0));
            ksim.Frames(2, kui);
            CHECK(keyOf("Toggle Bookmark") == "F11" && keyOf("Bookmarks...") == "Shift+F11");
            e->SetCaret(UI::CodePos{3, 0});
            press(false);
            CHECK(keys.Breakpoints(spec.key) == (std::vector<int>{2, 4}));
            CHECK(debugCalls.size() == 2);
        }
    }

    fs::remove_all(dir, ec);
    TEST_MAIN_RESULT();
}
