// Visual Script (shared/VisualScriptApp.hpp): the one Visual Script editor that the Visual Script program (visualscript/main.cpp)
// draws over its window and the editor draws in a window of its own. Driven headless with the pointer and the keys, as a person
// would: a made-up folder with two graphs, the picture of the app over a whole window and inside a host's rectangle (goldens),
// opening a graph, the Add Block list (Space, typing, Enter), wiring two plugs by dragging, a refused wire and why, a wire dropped
// on empty space offering only the blocks that take it, moving a block (snapped to the grid), a selection box, Delete, Undo and
// Redo, Ctrl+S writing the file, Save As for a new graph, the "Save changes?" box and Reopen Closed Tab, the IDE tools (align,
// collapse to function, bookmarks, find references in both graphs, compare with the saved file, quick fixes), the OkayScript
// text, breakpoints and the paused bar's keys, the settings file, Quit; and the editor's hosting through a fake host (its save
// hook, Stop Play, its Window items). OKAY_SHOT_DIR=<folder> also writes pictures for a person to look at (never committed).
#include "test_framework.hpp"
#include "OkayUIAppTestKit.hpp"   // WriteFile, ReadFile, Picture (the apps' tests share them)
#include "OkayUI_SoftPainter.hpp"
#include "VisualScriptApp.hpp"
#include "VisualScriptAppImpl.hpp"   // the canvas's cut (FitAt) and Frame All's readable floor (UI round 22)
#include "VisualScriptModel.hpp"
#include "okay/Components/VisualScriptComponent.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/VisualScript/VsRefs.hpp"
#include "okay/VisualScript/Builder/OkayBuilder.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#if defined(__GLIBC__) && !defined(__SANITIZE_ADDRESS__)
#include <cstring>
#include <malloc.h>
// Crash 9189c5556c2cf192 (v2.904.0.781): a frame went on using the tab it started with after that tab was closed in the same
// frame. Freed memory usually still holds the old bytes, so the mistake goes unseen; while `g_poisonFreed` is on, every block
// given back is filled with 0xFF first (a freed string then points at 0xFFFFFFFFFFFFFFFF, as in the report), so a use after free
// crashes here every time. (Under AddressSanitizer its own checks do this.)
static bool g_poisonFreed = false;
void operator delete(void* p) noexcept {
    if (p && g_poisonFreed) std::memset(p, 0xFF, malloc_usable_size(p));
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept { ::operator delete(p); }
#define OKAY_TEST_POISON_FREED 1
#endif

using namespace okayuitest;
namespace UI = OkayUI;
namespace fs = std::filesystem;
namespace vsed = okay::editor::vsed;

static void Golden(const Sim& sim, const char* name) {
    std::string why;
    const bool same = MatchesGolden(name, Picture(sim, 24, 26, 31), &why);
    if (!same) std::cerr << "  golden " << name << ": " << why << "\n";
    CHECK(same);
    if (const char* dir = std::getenv("OKAY_SHOT_DIR")) WritePng(std::string(dir) + "/" + name + ".png", Picture(sim, 24, 26, 31));
}
static int CountType(const vsed::VsEditGraph& g, const char* type) {
    int n = 0;
    for (const auto& b : g.nodes) if (b.type == type) ++n;
    return n;
}
static void Tap(Sim& sim, UI::KeyId k, const std::function<void()>& ui, bool ctrl = false, bool shift = false) {
    sim.ctrl = ctrl; sim.shift = shift;
    sim.Hold(k, true); sim.Frame(ui); sim.Hold(k, false); sim.Frame(ui);
    sim.ctrl = false; sim.shift = false;
}
// A point of the canvas (inside x0..x1, y0..y1) that no drawn block covers, at least `margin` pixels from every block.
static bool EmptySpot(const vsapp::VisualScriptApp& app, const vsed::VsEditGraph& g, float x0, float y0, float x1, float y1, float& ox, float& oy,
                      float margin = 30.0f) {
    for (float y = y1; y >= y0; y -= 17.0f)
        for (float x = x0; x <= x1; x += 23.0f) {
            bool free = true;
            for (const auto& n : g.nodes) {
                float a = 0, b = 0, c = 0, d = 0;
                if (app.BlockOnScreen(n.id, a, b, c, d) && x > a - margin && x < c + margin && y > b - margin && y < d + margin) { free = false; break; }
            }
            if (free) { ox = x; oy = y; return true; }
        }
    return false;
}
static void Drag(Sim& sim, float x0, float y0, float x1, float y1, const std::function<void()>& ui) {
    sim.Move(x0, y0); sim.Frame(ui);
    sim.Down(); sim.Frame(ui);
    for (int i = 1; i <= 6; ++i) { sim.Move(x0 + (x1 - x0) * (float)i / 6.0f, y0 + (y1 - y0) * (float)i / 6.0f); sim.Frame(ui); }
    sim.Up(); sim.Frame(ui);
}

int main() {
    RUN_SUITE("okayui visual script app (the Visual Script program and the editor's Visual Script window)");
    Reset();
    UI::UseLauncherLook(true);
    UI::Style().caretBlink = false;

    const fs::path dir = fs::temp_directory_path() / "okay_visual_script_app_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    const fs::path proj = dir / "Space Run";
    okay::edtabs::UserFilesDir() = (dir / "user").u8string();   // the model's tab list, bookmarks, favourites: not the working folder
    {   // two graphs: the starter graph, and one with a Print and a block wired to nothing
        vsed::VsEditGraph a;
        vsed::SeedStarterGraph(a);
        WriteFile(proj / "Assets/Graphs/Player.okayvs", a.toText());
        vsed::VsEditGraph b;
        const int ev = b.add("OnStart", 40, 40), pr = b.add("Print", 300, 40);
        b.linkExec(ev, 0, pr);
        b.add("Wait", 300, 220);   // reached by nothing: the checker warns
        WriteFile(proj / "Assets/Graphs/Enemy.okayvs", b.toText());
    }
    const std::string player = (proj / "Assets/Graphs/Player.okayvs").u8string();
    const std::string enemy = (proj / "Assets/Graphs/Enemy.okayvs").u8string();

    // the "What is this?" card of the selected block sits over the canvas's bottom-right corner; these steps drag to blocks that may
    // be under it, so it starts folded (the round-2 part below opens it)
    vsed::VsPrefs().helpCardOpen = false;
    vsed::VsPrefs().hideStart = false;

    vsapp::VisualScriptApp::Config cfg;
    cfg.settingsPath = (dir / "settings" / "visual_script.json").u8string();
    cfg.idPrefix = "##test_vs";
    cfg.quitItem = true;

    // ---- the program: the app over the whole window ----
    {
        const float W = 1000, H = 640;
        Sim sim(W, H);
        vsapp::VisualScriptApp app(cfg);
        auto ui = [&] { app.Frame(0, 0, W, H); };
        CHECK(app.OpenPath(proj.u8string()));
        CHECK(app.Folder().find("Space Run") != std::string::npos);
        CHECK(app.OpenFile(player));
        sim.Frames(3, ui);
        CHECK(app.TabCount() == 1);
        CHECK(app.WindowTitle() == "Player.okayvs - Space Run - Visual Script");
        CHECK(!app.Active().g.dirty);
        CHECK(app.Active().g.nodes.size() == 12);
        // The block library is built over the first frames, and its loading bar shows once that has taken 250 ms of real time.
        // The bar takes a row off the canvas, so on a slow machine Frame All centred the graph higher and both pictures moved
        // (main went red on a loaded CI runner). The pictures are of the app once loaded: the library is finished first.
        app.FinishWork();
        CHECK(app.Work().empty());
        app.FrameAll();
        sim.Move(5, H - 5);
        sim.Frames(3, ui);
        Golden(sim, "visual_script_app");

        // the blocks were drawn and their plugs are where the pointer can grab them
        const vsed::VsEditGraph& g0 = app.Active().g;
        int onStart = -1, print = -1;
        for (const auto& n : g0.nodes) { if (n.type == "OnStart") onStart = n.id; if (n.type == "Print") print = n.id; }
        float bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;
        CHECK(app.BlockOnScreen(print, bx0, by0, bx1, by1));
        CHECK(bx1 > bx0 && by1 > by0);

        // ---- the Add Block list: a click on empty canvas, Space, type, Enter ----
        app.FinishWork();   // still the whole library (finished above): the picture is of the whole list
        float ex = 0, ey = 0;
        CHECK(EmptySpot(app, app.Active().g, 40, 90, W * 0.6f, H - 80, ex, ey));
        sim.Click(ex, ey, ui);
        CHECK(app.Active().sel.empty());
        sim.Hold(UI::KeyId_Space, true); sim.Frame(ui); sim.Hold(UI::KeyId_Space, false); sim.Frame(ui);
        CHECK(app.PaletteOpen());
        sim.Type("wait");
        sim.Frames(2, ui);
        const std::vector<std::string> rows = app.PaletteRows();
        CHECK(!rows.empty());
        CHECK(!rows.empty() && rows.front().find("Wait") != std::string::npos);
        Golden(sim, "visual_script_app_palette");
        const std::string added = app.PaletteTypes().empty() ? std::string() : app.PaletteTypes().front();   // the starter "Wait Then Continue"
        // the everyday "wait" block first: a Quick block or a starter one ranks first, as the editor's old list ranked them
        CHECK(added == "Delay" || added == "QbWaitThenDo");
        const vsed::VsDef* addedDef = vsed::FindDef(added);
        CHECK(addedDef && addedDef->execIn && !addedDef->execOut.empty());
        sim.Press(Key_Enter);
        Tap(sim, UI::KeyId_Enter, ui);
        CHECK(app.PaletteOpen());   // the list is a tab of the window (round 9): it stays open after a pick
        CHECK(CountType(app.Active().g, added.c_str()) == 1);
        CHECK(app.Active().g.dirty);
        CHECK(app.WindowTitle().rfind("*Player.okayvs", 0) == 0);
        int wait = -1;
        for (const auto& n : app.Active().g.nodes) if (n.type == added) wait = n.id;
        CHECK(app.Active().selected == wait);

        // ---- wiring: drag from Print's flow output to the Wait block's flow input ----
        sim.Frames(2, ui);
        float ax = 0, ay = 0, wx = 0, wy = 0;
        CHECK(app.PlugOnScreen(print, true, true, 0, ax, ay));
        CHECK(app.PlugOnScreen(wait, true, false, 0, wx, wy));
        Drag(sim, ax, ay, wx, wy, ui);
        bool wired = false;
        for (const auto& l : app.Active().g.execLinks) if (l.from == print && l.to == wait) wired = true;
        CHECK(wired);

        // ---- a refused wire: a flow plug dropped on a value plug says why ----
        float vx = 0, vy = 0;
        CHECK(app.PlugOnScreen(print, false, false, 0, vx, vy));   // Print's Text input (a value plug)
        float ox = 0, oy = 0;
        CHECK(app.PlugOnScreen(onStart, true, true, 0, ox, oy));
        const std::size_t before = app.Active().g.execLinks.size() + app.Active().g.dataLinks.size();
        Drag(sim, ox, oy, vx, vy, ui);
        CHECK(app.Active().g.execLinks.size() + app.Active().g.dataLinks.size() == before);
        CHECK(app.Active().refuseMsg == vsed::VsPlainFlowToValue());

        // ---- a wire dropped on empty space: the list shows only blocks that take a flow wire, and the pick is wired ----
        app.FrameAll();   // the block may sit near the edge: everything in view first
        app.Active().sel.clear(); app.Active().selected = -1;   // no help card over the canvas
        sim.Frames(2, ui);
        CHECK(app.PlugOnScreen(wait, true, true, 0, ax, ay));
        CHECK(EmptySpot(app, app.Active().g, 40, 90, W * 0.6f, H - 80, ex, ey));
        Drag(sim, ax, ay, ex, ey, ui);
        CHECK(app.PaletteOpen());

        const std::vector<std::string> types = app.PaletteTypes();
        CHECK(!types.empty());
        bool allTakeFlow = true;
        for (const std::string& t : types) { const vsed::VsDef* d = vsed::FindDef(t); if (!d || !d->execIn) allTakeFlow = false; }
        CHECK(allTakeFlow);
        app.SetPaletteQuery("print");
        CHECK(!app.PaletteRows().empty());
        CHECK(app.PickPaletteRow(0));
        int print2 = -1;
        for (const auto& n : app.Active().g.nodes) if (n.type == "Print" && n.id != print) print2 = n.id;
        wired = false;
        for (const auto& l : app.Active().g.execLinks) if (l.from == wait && l.to == print2) wired = true;
        CHECK(print2 >= 0 && wired);

        // ---- the Add Block list is a tab in the pane on the right, not a pop-up (the owner, 2026-11-29: "can you make add a block
        // menu a tab inside the visual script window instead of a pop up"): it stays open after a pick, a second pick adds another
        // block, the canvas still takes clicks, and the Details tab brings the block's fields back ----
        CHECK(app.PaletteOpen());
        CHECK(app.SideTab() == 1);
        {
            const std::size_t n0 = app.Active().g.nodes.size();
            CHECK(app.PickPaletteRow(0));
            CHECK(app.Active().g.nodes.size() == n0 + 1);
            const int extra = app.Active().selected;   // the new block is selected
            CHECK(extra >= 0);
            app.Active().g.removeNode(extra);          // (taken out again: the steps below count the blocks)
            app.Active().sel.clear(); app.Active().selected = -1;
            CHECK(app.Active().g.nodes.size() == n0);
            sim.Frames(2, ui);
            float qx = 0, qy = 0;
            CHECK(EmptySpot(app, app.Active().g, 40, 90, W * 0.5f, H - 80, qx, qy));
            sim.Click(qx, qy, ui);
            CHECK(app.PaletteOpen());          // a click on the canvas does not close the tab
            CHECK(app.Active().sel.empty());   // and the canvas took it (the selection was cleared)
            app.ShowSideTab(0);
            sim.Frames(2, ui);
            CHECK(!app.PaletteOpen() && app.SideTab() == 0);
        }

        // ---- moving a block: a drag by its header, then snapped to the 20-unit grid ----
        sim.Frames(2, ui);
        CHECK(app.BlockOnScreen(wait, bx0, by0, bx1, by1));
        const vsed::VsEditNode* wb = app.Active().g.find(wait);
        if (!wb) { std::cerr << "  the added block is gone\n"; return 1; }
        const float oldX = wb->x;
        Drag(sim, bx0 + 12, by0 + 6, bx0 + 12 + 90, by0 + 6 + 40, ui);
        const vsed::VsEditNode* wn = app.Active().g.find(wait);
        CHECK(wn && wn->x > oldX + 20);
        CHECK(wn && std::fmod(wn->x, 20.0f) == 0.0f && std::fmod(wn->y, 20.0f) == 0.0f);

        // ---- a selection box (Shift+drag on empty space) around the On Start and Print blocks ----
        float s0x = 0, s0y = 0, s1x = 0, s1y = 0, p0x = 0, p0y = 0, p1x = 0, p1y = 0;
        CHECK(app.BlockOnScreen(onStart, s0x, s0y, s1x, s1y));
        CHECK(app.BlockOnScreen(print, p0x, p0y, p1x, p1y));
        sim.shift = true;
        Drag(sim, std::min(s0x, p0x) - 8, std::min(s0y, p0y) - 8, std::max(s1x, p1x) + 8, std::max(s1y, p1y) + 8, ui);
        sim.shift = false;
        CHECK(app.Active().sel.count(onStart) == 1 && app.Active().sel.count(print) == 1);

        // ---- the IDE tools on the selection: align their left edges ----
        CHECK(app.RunCommand("vs.alignLeft"));
        CHECK(app.Active().g.find(onStart)->x == app.Active().g.find(print)->x);

        // ---- Delete, then Undo and Redo (one step each) ----
        sim.Frames(3, ui);   // the move is one undo step once the mouse is up
        const std::size_t blocks = app.Active().g.nodes.size(), selected = app.Active().sel.size();
        Tap(sim, UI::KeyId_Delete, ui);
        CHECK(selected >= 2 && app.Active().g.nodes.size() == blocks - selected);
        sim.Frames(2, ui);
        Tap(sim, UI::KeyId_Z, ui, true);
        CHECK(app.Active().g.nodes.size() == blocks);
        Tap(sim, UI::KeyId_Y, ui, true);
        CHECK(app.Active().g.nodes.size() == blocks - selected);
        Tap(sim, UI::KeyId_Z, ui, true);
        CHECK(app.Active().g.nodes.size() == blocks);

        // ---- Ctrl+S writes the file ----
        Tap(sim, UI::KeyId_S, ui, true);
        CHECK(!app.Active().g.dirty);
        CHECK(app.Notice() == "Saved Player.okayvs");
        {
            vsed::VsEditGraph back;
            CHECK(back.load(player));
            CHECK(CountType(back, added.c_str()) == 1 && CountType(back, "Print") == 2);
        }

        // ---- compare with the saved file: a new block shows as added ----
        app.AddBlock("Branch", 900, 40);
        CHECK(app.CompareWithSaved());
        bool addedRow = false;
        for (const std::string& r : app.CompareRows()) if (r.rfind("+ Branch", 0) == 0) addedRow = true;
        CHECK(addedRow);
        CHECK(app.Panel() == 4);
        sim.Frames(2, ui);

        // ---- the OkayScript text, a breakpoint and the paused debugger's keys ----
        CHECK(app.OkayScriptText().find("Okay.log(\"Ready!") != std::string::npos);   // the starter's Print

        app.Active().sel = {print}; app.Active().selected = print;
        CHECK(app.ToggleBreakpoint());
        CHECK(okay::vs::VsDebugger::Get().HasBreakpoint(player, print));
        {
            vsed::VsDebugView& dv = vsed::DebugView();
            dv.stopped = true; dv.key = player; dv.node = print; dv.nodeType = "Print"; dv.object = "Ship"; dv.event = "Start";
            dv.resume = false;
            sim.Frames(2, ui);
            Tap(sim, UI::KeyId_F10, ui);
            CHECK(dv.resume);
            CHECK(okay::vs::VsDebugger::Get().PendingStep() == okay::vs::VsDebugger::Step::Over);
            dv = vsed::VsDebugView{};
            okay::vs::VsDebugger::Get().RequestStep(okay::vs::VsDebugger::Step::None);
            okay::vs::VsDebugger::Get().ClearBreakpoints();
        }

        // ---- find references: Print is in both graphs ----
        app.Active().sel = {print}; app.Active().selected = print;
        CHECK(app.RunCommand("vs.findReferences"));
        bool inEnemy = false, inPlayer = false;
        for (const std::string& r : app.NavigatorRows()) { if (r.rfind("Enemy.okayvs", 0) == 0) inEnemy = true; if (r.rfind("Player.okayvs", 0) == 0) inPlayer = true; }
        CHECK(inEnemy && inPlayer);
        CHECK(app.RunCommand("vs.toggleBookmark"));
        CHECK(vsed::Bookmarks().has(player, print));

        // ---- collapse to function: the MoveByXYZ step becomes one Call Function block and a function body ----
        {
            int move = -1;
            for (const auto& n : app.Active().g.nodes) if (n.type == "MoveByXYZ") move = n.id;
            app.Active().sel = {move}; app.Active().selected = move;
            const bool collapsed = app.RunCommand("vs.collapseToFunction");
            CHECK(collapsed);
            CHECK(CountType(app.Active().g, "CallFunction") == 1);
            CHECK(CountType(app.Active().g, "FunctionStart") == 1);
        }

        // ---- the second graph: the checker's warning and its quick fix ----
        CHECK(app.OpenFile(enemy));
        CHECK(app.TabCount() == 2);
        CHECK(app.CheckNow() > 0);
        bool unreached = false;
        for (const std::string& l : app.ProblemLines()) if (l.rfind("Warning: ", 0) == 0) unreached = true;
        CHECK(unreached);
        const std::size_t problems = app.CheckNow();
        bool fixedOne = false;
        for (std::size_t i = 0; i < problems && !fixedOne; ++i) fixedOne = app.FixProblem(i);
        CHECK(fixedOne);
        CHECK(app.CheckNow() < problems);
        app.ShowPanel(1);
        sim.Frames(2, ui);

        // ---- closing a changed tab asks; Cancel keeps it, Don't Save closes it, Reopen brings the edits back ----
        CHECK(app.Active().g.dirty);
        Tap(sim, UI::KeyId_W, ui, true);
        CHECK(app.ClosePromptOpen());
        app.AnswerClosePrompt(2);
        CHECK(app.TabCount() == 2);
        app.RequestClose(app.ActiveTab());
        app.AnswerClosePrompt(1);
        CHECK(app.TabCount() == 1);
        CHECK(app.ReopenClosed());
        CHECK(app.TabCount() == 2 && app.Active().g.dirty);
        CHECK(app.Active().g.path == enemy);

        // ---- a new graph: Ctrl+S on an untitled one asks where; Save As writes it ----
        Tap(sim, UI::KeyId_N, ui, true);
        CHECK(app.TabCount() == 3);
        CHECK(app.Active().g.path.empty());
        CHECK(!app.Save());   // the Save As box opens
        const std::string fresh = (proj / "Assets/Graphs/Fresh").u8string();
        CHECK(app.SaveAs(fresh));
        CHECK(fs::exists(fs::u8path(fresh + ".okayvs")));
        CHECK(app.WindowTitle() == "Fresh.okayvs - Space Run - Visual Script");

        // ---- settings: the panel and View choices are kept for the next run ----
        app.Settings().showMinimap = false;
        app.SaveSettings();

        // ---- Quit with changed graphs asks first ----
        Tap(sim, UI::KeyId_Q, ui, true);
        CHECK(!app.WantsQuit());
        CHECK(app.ClosePromptOpen());
        app.AnswerClosePrompt(1);
        CHECK(app.WantsQuit());
    }
    {   // the settings file read back by a second app (the program and the editor's window share it)
        vsapp::VisualScriptApp again(cfg);
        CHECK(!again.Settings().showMinimap);
        CHECK(again.Settings().lastFolder.find("Space Run") != std::string::npos);
        CHECK(!again.Settings().recentFiles.empty());
        const vsapp::AppSettings bad = vsapp::AppSettings::Parse("{\"panel\": 9, \"showDetails\": \"yes\", \"recentFiles\": [1, \"a\", \"a\"]}");
        CHECK(bad.panel == 0 && bad.showDetails && bad.recentFiles.size() == 1);
        CHECK(vsapp::AppSettings::Parse("not json").snapGrid);
        const vsapp::AppSettings round = vsapp::AppSettings::Parse(again.Settings().Serialize());
        CHECK(round.recentFiles == again.Settings().recentFiles && round.showMinimap == again.Settings().showMinimap);
    }

    // ---- the editor's window: the app in a host's rectangle, with the host's hooks (a fake host) ----
    {
        vsed::Session() = vsed::VsSession{};   // the editor starts with its own open tabs
        const float W = 1100, H = 700;
        Sim sim(W, H);
        int saves = 0, stops = 0, floats = 0;
        std::string savedText;
        vsapp::VisualScriptApp::Config hc;
        hc.idPrefix = "##test_vs_host";
        hc.save = [&](vsed::VsEditState& tab, std::string&) { ++saves; savedText = tab.g.toText(); vsed::VsMarkClean(tab); return true; };
        hc.stopPlay = [&] { ++stops; };
        hc.windowCommands = [&] { return std::vector<vsapp::AppCommand>{{"Float Window", "", [&] { ++floats; }}}; };
        std::vector<std::string> logged;
        hc.log = [&](const std::string& line, int) { logged.push_back(line); };
        vsapp::VisualScriptApp host(hc);
        auto ui = [&] { UI::Panel(0, 0, W, H); host.Frame(60, 50, W - 120, H - 100); };
        CHECK(host.OpenPath(proj.u8string()));
        CHECK(host.OpenFile(enemy));
        host.FrameAll();
        sim.Move(3, 3);
        sim.Frames(3, ui);
        Golden(sim, "visual_script_app_hosted");
        // the block under a click inside the hosted rectangle is selected
        int pr = -1;
        for (const auto& n : host.Active().g.nodes) if (n.type == "Print") pr = n.id;
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        CHECK(host.BlockOnScreen(pr, x0, y0, x1, y1));
        CHECK(x0 >= 60 && y0 >= 50);
        sim.Click(x0 + 10, y0 + 6, ui);
        CHECK(host.Active().selected == pr);
        CHECK(host.WantsKeyboard());
        // Ctrl+S goes to the host's save: the app writes nothing itself
        host.AddBlock("Wait", 600, 300);
        const std::string disk = ReadFile(fs::u8path(enemy));
        Tap(sim, UI::KeyId_S, ui, true);
        CHECK(saves == 1);
        CHECK(savedText.find("Wait") != std::string::npos);
        CHECK(ReadFile(fs::u8path(enemy)) == disk);
        CHECK(!host.Active().g.dirty);
        CHECK(!logged.empty() && logged.back() == "Saved Enemy.okayvs");
        // the paused bar's Stop Play goes to the host
        vsed::VsDebugView& dv = vsed::DebugView();
        dv.stopped = true; dv.key = enemy; dv.node = pr; dv.nodeType = "Print";
        sim.Frames(2, ui);
        CHECK(host.WindowTitle().find("Enemy.okayvs") == 0);
        dv = vsed::VsDebugView{};
        (void)stops; (void)floats;
    }


    // ======================================================================================================================
    // Round 2: what moved from the editor's old Dear ImGui Visual Script window into the app (the window itself is deleted).
    // The editor is a real EditorState (its scene, the selected object, Play); the hooks the editor's main.cpp sets (Add
    // Component, the Actions step list, the earlier saves) are set here the same way.
    // ======================================================================================================================
    {
        vsed::Session() = vsed::VsSession{};
        vsed::VsPrefs() = vsed::VsUsagePrefs{};   // a person who has seen nothing yet: the start cards, the hints and the help card show
        vsed::VsStore() = vsed::VsPaletteStore{};
        vsed::VsStore().loaded = true;
        static int addCalls = 0;
        static std::string addedId;
        vsed::VsHasComponent = [](okay::GameObject*, const char* id) -> bool { return addedId == id; };
        vsed::VsAddComponentById = [](okay::GameObject*, const char* id) -> bool { ++addCalls; addedId = id; return true; };
        vsed::StepCatalog = [](bool cond) -> const std::vector<vsed::VsStepInfo>* {
            static const std::vector<vsed::VsStepInfo> acts = {{"log", "Print Message", "Debug", "Writes a line.", false, "text"},
                                                               {"move", "Move By", "Move", "Moves this object.", false, "x y z"}};
            static const std::vector<vsed::VsStepInfo> conds = {{"always", "Always", "Basic", "Always passes.", false, ""}};
            return cond ? &conds : &acts;
        };
        static std::string earlier;
        vsed::VsBackups = [](const std::string&) {
            return std::vector<std::pair<std::string, std::string>>{{"Earlier today", earlier}};
        };

        okay::editor::EditorState ed;
        ed.setProjectDir(proj.u8string());
        okay::GameObject* ship = ed.scene().CreateGameObject("Ship");
        okay::GameObject* rock = ed.scene().CreateGameObject("Rock");
        const float W = 1200, H = 760;
        Sim sim(W, H);
        vsapp::VisualScriptApp::Config rc;
        rc.idPrefix = "##test_vs_r2";
        rc.editor = [&ed]() { return &ed; };
        rc.liveGraph = [&](const std::string& path) -> const okay::vs::NodeGraph* {
            if (!ed.isPlaying()) return nullptr;
            for (auto* vc : ship->GetComponents<okay::VisualScriptComponent>()) if (vsed::VsSamePath(vc->Path(), path)) return vc->Graph();
            return nullptr;
        };
        vsapp::VisualScriptApp app(rc);
        bool externalOn = false, externalRelease = false;
        std::string externalType, externalData;
        auto ui = [&] {
            if (externalOn) UI::SetExternalDragDrop(externalType.c_str(), externalData.c_str(), (int)externalData.size() + 1, externalRelease);
            app.Frame(0, 0, W, H);
        };
        auto centre = [&](const std::string& id, float& x, float& y) {
            float a = 0, b = 0, c = 0, d = 0;
            if (!app.FieldOnScreen(id, a, b, c, d)) return false;
            x = (a + c) * 0.5f; y = (b + d) * 0.5f;
            return true;
        };
        auto dropOn = [&](const std::string& id, const std::string& type, const std::string& data) {
            float x = 0, y = 0;
            if (!centre(id, x, y)) return false;
            externalOn = true; externalRelease = false; externalType = type; externalData = data;
            sim.Move(x, y); sim.Frames(2, ui);
            externalRelease = true; sim.Frame(ui);
            externalOn = false; externalRelease = false; sim.Frame(ui);
            return true;
        };
        auto select = [&](int id) { app.Active().sel = {id}; app.Active().selected = id; sim.Frames(2, ui); };
        // the middle of a flow wire that no block covers (the curve's middle is the middle of its two plugs); false when none is free
        auto freeWireMiddle = [&](int from, float& wx, float& wy, int& wa, int& wb) {
            for (const auto& l : app.Active().g.execLinks) {
                if (from >= 0 && l.from != from) continue;
                float ax = 0, ay = 0, bx = 0, by = 0;
                if (!app.PlugOnScreen(l.from, true, true, l.pin, ax, ay) || !app.PlugOnScreen(l.to, true, false, 0, bx, by)) continue;
                const float x = (ax + bx) * 0.5f, y = (ay + by) * 0.5f;
                if (x < 20 || y < 70 || x > W - 340 || y > H - 60) continue;   // not under the Details pane
                bool covered = false;
                for (const auto& n : app.Active().g.nodes) {
                    float a = 0, b = 0, c = 0, d = 0;
                    if (app.BlockOnScreen(n.id, a, b, c, d) && x > a - 14 && x < c + 14 && y > b - 14 && y < d + 14) covered = true;
                }
                if (std::fabs(ax - bx) < 40.0f) covered = true;   // too short to hit the curve and not a plug
                if (!covered) { wx = x; wy = y; wa = l.from; wb = l.to; return true; }
            }
            return false;
        };
        CHECK(app.OpenFolder(proj.u8string()));

        // ---- the start cards over an empty graph: one click puts a small working graph on the canvas ----
        app.NewGraph(false);
        sim.Move(3, 3);
        sim.Frames(3, ui);
        CHECK(app.StartCardsShown());
        float c0 = 0, c1 = 0, c2 = 0, c3 = 0;
        CHECK(app.StartCardOnScreen(0, c0, c1, c2, c3));
        sim.Click((c0 + c2) * 0.5f, (c1 + c3) * 0.5f, ui);
        sim.Frames(2, ui);
        CHECK(!app.Active().g.nodes.empty());
        CHECK(!app.StartCardsShown());
        CHECK(!app.HintLine().empty());   // the next-step hint at the bottom of the canvas

        // ---- the "What is this?" card of the selected block: Next steps chips, Try this block ----
        const int firstBlock = app.Active().g.nodes.front().id;
        select(firstBlock);
        CHECK(app.HelpCardTitle().rfind("What is this?", 0) == 0);
        const std::size_t before = app.Active().g.nodes.size();
        if (!app.NextStepChips().empty()) {
            CHECK(app.AddNextStep(0));
            CHECK(app.Active().g.nodes.size() == before + 1);
        }
        select(firstBlock);
        const std::size_t beforeTry = app.Active().g.nodes.size();
        CHECK(app.TryThisBlock());
        CHECK(app.Active().g.nodes.size() > beforeTry);
        vsed::VsPrefs().helpCardOpen = false;   // folded from here on: the gestures below reach blocks and wires it would cover
        // a plain sentence under each block's title, and its badge
        sim.Frames(2, ui);
        CHECK(!app.BlockSentence(firstBlock).empty());
        const std::string badge = app.BlockBadge(firstBlock);
        CHECK(badge == "Ready" || badge == "Needs input" || badge == "Error");

        // ---- a graph on a file, attached to the selected object (Attach to Selected Object) ----
        const std::string shipGraph = (proj / "Assets/Graphs/ShipFields.okayvs").u8string();
        CHECK(app.SaveAs(shipGraph));
        ed.Select(ship);
        CHECK(app.AttachToSelected());
        bool attached = false;
        for (auto* vc : ship->GetComponents<okay::VisualScriptComponent>()) if (vsed::VsSamePath(vc->Path(), shipGraph)) attached = true;
        CHECK(attached);

        // ---- a block's fields: a key you press, an object dropped from the Hierarchy, a file dropped from the Project panel ----
        vsed::VsEditGraph& g = app.Active().g;
        const int onKey = g.add("OnKey", 900, 900);
        select(onKey);
        float kx = 0, ky = 0;
        CHECK(centre("key" + std::to_string(onKey), kx, ky));
        sim.Click(kx, ky, ui);
        Tap(sim, UI::KeyId_J, ui);
        CHECK(app.Active().g.find(onKey)->arg == "j");

        const int find = app.Active().g.add("FindObject", 900, 1100);
        select(find);
        CHECK(dropOn("arg" + std::to_string(find), "OBJECT_REF", okay::vs::VsGuidRef(rock->Guid())));
        CHECK(app.Active().g.find(find)->arg == okay::vs::VsGuidRef(rock->Guid()));

        const int spawn = app.Active().g.add("Spawn", 900, 1300);
        select(spawn);
        const std::string crate = (proj / "Assets/Prefabs/Crate.okayprefab").u8string();
        WriteFile(fs::u8path(crate), "prefab\n");
        CHECK(dropOn("arg" + std::to_string(spawn), "ASSET_PATH", crate));
        CHECK(app.Active().g.find(spawn)->arg.find("Crate.okayprefab") != std::string::npos);
        CHECK(dropOn("arg" + std::to_string(spawn), "ASSET_PATH", (proj / "Assets/boom.wav").u8string()));   // the wrong kind: refused, said
        CHECK(app.Active().g.find(spawn)->arg.find("Crate.okayprefab") != std::string::npos);
        CHECK(app.Active().refHint.find("Wrong file") == 0);

        // a Quick block's key field and number field
        const int jump = app.Active().g.add("QbJumpOnKey", 900, 1500);
        select(jump);
        CHECK(centre("qk" + std::to_string(jump) + "_0", kx, ky));
        sim.Click(kx, ky, ui);
        Tap(sim, UI::KeyId_K, ui);
        CHECK(app.Active().g.find(jump)->pinDefault[0] == "k");
        float nx = 0, ny = 0;
        CHECK(centre("q" + std::to_string(jump) + "_1", nx, ny));   // Strength: a number you drag
        const int flash = app.Active().g.add("QbFlashColour", 900, 1700);
        select(flash);
        CHECK(centre("q" + std::to_string(flash) + "_0", nx, ny));  // Colour: a swatch
        {
            float rgb[3] = {1.0f, 0.0f, 0.5f};
            CHECK(vsed::VsColourHex(rgb) == "#ff0080");
            float back[3];
            vsed::VsColourParts("#ff0080", back);
            CHECK(back[0] == 1.0f && back[1] == 0.0f && std::fabs(back[2] - 128.0f / 255.0f) < 1e-6f);
        }

        // the Action Steps editor inside a block, and Switch cases
        const int steps = app.Active().g.add("Actions", 900, 1900);
        select(steps);
        const std::size_t stepsBefore = okay::ActionList::DecodeItems(app.Active().g.find(steps)->arg).size();   // a new block has one step
        CHECK(centre("addstep" + std::to_string(steps), kx, ky));
        if (ky > H - 40) {   // below the pane's bottom edge (the Details tab's fields scroll): scroll the list down, as a person would
            sim.Move(kx, H * 0.5f); sim.wheel = -10; sim.Frames(2, ui);
            CHECK(centre("addstep" + std::to_string(steps), kx, ky));
        }
        sim.Click(kx, ky, ui);
        CHECK(okay::ActionList::DecodeItems(app.Active().g.find(steps)->arg).size() == stepsBefore + 1);
        const int sw = app.Active().g.add("SwitchCases", 900, 2100);
        app.Active().g.find(sw)->arg = "1, 2";
        select(sw);
        CHECK(centre("case" + std::to_string(sw), kx, ky));
        sim.Click(kx, ky, ui);
        CHECK(vsed::VsEditorSwitchCases(app.Active().g.find(sw)->arg).size() == 3);

        // ---- the saved values panel (nothing selected): a name typed and Add ----
        app.Active().sel.clear(); app.Active().selected = -1;
        sim.Frames(2, ui);
        CHECK(centre("newvar", kx, ky));
        sim.Click(kx, ky, ui);
        sim.Type("lives");
        sim.Frames(2, ui);
        CHECK(centre("addvar", kx, ky));
        sim.Click(kx, ky, ui);
        bool declared = false;
        for (const auto& v : app.Active().g.vars) if (v.name == "lives") declared = true;
        CHECK(declared);

        // ---- the outline: events, breakpoints, saved values ----
        app.Settings().showOutline = true;
        sim.Frames(2, ui);
        okay::vs::VsDebugger::Get().ToggleBreakpoint(app.Active().g.path, onKey);
        bool evRow = false, bpRow = false;
        for (const std::string& r : app.OutlineRows()) {
            if (r.rfind(std::string(vsed::kPanelEvents) + ": ", 0) == 0) evRow = true;
            if (r.rfind(std::string(vsed::kPanelStopPoints) + ": ", 0) == 0) bpRow = true;
        }
        CHECK(evRow && bpRow);
        okay::vs::VsDebugger::Get().ClearBreakpoints();
        app.Settings().showOutline = false;

        // ---- a block's missing component (the object running the graph lacks it) and Add Component ----
        int needy = -1;
        for (const vsed::VsDef& d : vsed::Registry()) {
            const vsed::VsNodeDoc* doc = d.type ? vsed::VsNodeDocFor(d.type) : nullptr;
            if (!doc || doc->component.empty() || doc->component.find('|') != std::string::npos || vsed::VsPaletteHidden(d)) continue;
            needy = app.Active().g.add(d.type, 1400, 900);
            break;
        }
        CHECK(needy >= 0);
        sim.Frames(2, ui);
        const std::string missing = app.MissingComponent(needy);
        CHECK(!missing.empty());
        CHECK(app.AddMissingComponent(needy));
        CHECK(addCalls == 1 && addedId == missing);
        CHECK(app.MissingComponent(needy).empty());

        // ---- Connect to...: a block's plug, then the blocks that fit it, the pick wired ----
        const int pr = app.Active().g.add("Print", 1400, 1200);
        sim.Frames(2, ui);
        const std::vector<std::string> plugsRows = app.ConnectRows(pr);
        std::size_t flowOut = plugsRows.size();
        for (std::size_t i = 0; i < plugsRows.size(); ++i) if (plugsRows[i].rfind("Flow out", 0) == 0) { flowOut = i; break; }
        CHECK(flowOut < plugsRows.size());
        CHECK(app.ConnectFrom(pr, flowOut));
        CHECK(app.PaletteOpen());
        app.SetPaletteQuery("print");
        CHECK(app.PickPaletteRow(0));
        bool connected = false;
        for (const auto& l : app.Active().g.execLinks) if (l.from == pr) connected = true;
        CHECK(connected);

        // ---- a block put on a wire: double-click the wire, pick; Shift+double-click: a knot; drag it; right-click takes it away ----
        app.Active().focusNode = pr;   // the view on that block, readable (the whole graph is spread too wide to fit)
        sim.Frames(3, ui);
        int wireFrom = -1, wireTo = -1;
        float mx = 0, my = 0;
        CHECK(freeWireMiddle(pr, mx, my, wireFrom, wireTo));
        sim.Click(mx, my, ui);
        sim.Click(mx, my, ui);
        CHECK(app.PaletteOpen());
        app.SetPaletteQuery("wait");
        const std::size_t blocksBefore = app.Active().g.nodes.size();
        CHECK(app.PickPaletteRow(0));
        CHECK(app.Active().g.nodes.size() == blocksBefore + 1);
        bool direct = false;
        for (const auto& l : app.Active().g.execLinks) if (l.from == wireFrom && l.to == wireTo) direct = true;
        CHECK(!direct);   // the new block sits between them now
        app.Active().focusNode = pr;
        sim.Frames(3, ui);
        int ka = -1, kb = -1;
        CHECK(freeWireMiddle(-1, mx, my, ka, kb));
        sim.shift = true;
        sim.Click(mx, my, ui);
        sim.Click(mx, my, ui);
        sim.shift = false;
        CHECK(app.Active().g.knots.size() == 1);
        sim.Frames(2, ui);
        float kx0 = 0, ky0 = 0;
        CHECK(app.KnotOnScreen(0, kx0, ky0));
        const float knotX = app.Active().g.knots.empty() ? 0.0f : app.Active().g.knots[0].x;
        Drag(sim, kx0, ky0, kx0 + 60, ky0 + 30, ui);
        CHECK(app.Active().g.knots.size() == 1 && app.Active().g.knots[0].x > knotX + 10);
        CHECK(app.KnotOnScreen(0, kx0, ky0));
        sim.Move(kx0, ky0); sim.Frame(ui);
        sim.rdown = true; sim.Frame(ui); sim.rdown = false; sim.Frame(ui);
        CHECK(app.Active().g.knots.empty());

        // ---- a comment frame: resized by its corner, coloured from its menu ----
        app.Active().sel = {pr};
        CHECK(app.CommentSelection());
        const int cm = (int)app.Active().g.comments.size() - 1;   // the new frame
        app.Active().focusNode = pr;
        sim.Frames(3, ui);
        float gx = 0, gy = 0;
        CHECK(app.CommentGripOnScreen(cm, gx, gy));
        const float cw = app.Active().g.comments[(std::size_t)cm].w;
        Drag(sim, gx, gy, gx + 80, gy + 50, ui);
        CHECK(app.Active().g.comments[(std::size_t)cm].w > cw + 20);
        {
            float t0 = 0, t1 = 0, t2 = 0, t3 = 0;
            CHECK(app.CommentOnScreen(cm, t0, t1, t2, t3));
            const float titleX = t0 + 30.0f, titleY = t1 + 6.0f;   // its title bar
            sim.Move(titleX, titleY); sim.Frame(ui);
            sim.rdown = true; sim.Frame(ui); sim.rdown = false; sim.Frame(ui);
            const float lh = UI::GetTextLineHeight() + 6;
            sim.Click(titleX + 30, titleY + 4 + lh + 7 + lh + lh * 0.5f, ui);   // Rename, a line, Colour: Blue, then Colour: Green
            CHECK(app.Active().g.comments[(std::size_t)cm].color == 1);
        }

        // ---- Restore Previous Version (the editor's earlier saves), and Undo takes it back ----
        vsed::VsEditGraph one;
        one.add("OnStart", 40, 40);
        earlier = one.toText();
        CHECK(app.PreviousVersions().size() == 1);
        const std::size_t nowBlocks = app.Active().g.nodes.size();
        CHECK(app.RestoreVersion(0));
        CHECK(app.Active().g.nodes.size() == 1);
        CHECK(app.Undo());
        CHECK(app.Active().g.nodes.size() == nowBlocks);

        // ---- Pick a Recipe and Templates ----
        CHECK(app.RecipeNames().size() == vsed::VsRecipes().size() + vsed::VsExtraRecipes().size());
        const std::size_t r0 = app.Active().g.nodes.size();
        CHECK(app.PickRecipe(app.RecipeNames().size() - 1));   // one of the "More recipes"
        CHECK(app.Active().g.nodes.size() > r0);
        const std::vector<std::string> tpl = app.TemplateNames("", 0);
        CHECK(!tpl.empty());
        app.NewGraph(false);
        CHECK(app.ApplyTemplate(tpl.front()));
        CHECK(!app.Active().g.nodes.empty() && app.Active().g.path.empty() && app.Active().g.dirty);

        // ---- the live run: Play runs a graph on the ship; the block that ran says what it did ----
        {
            vsed::VsEditGraph lg;
            const int ev = lg.add("OnStart", 40, 40), said = lg.add("Print", 300, 40);
            lg.linkExec(ev, 0, said);
            lg.find(said)->pinDefault[0] = "hello";
            const std::string liveFile = (proj / "Assets/Graphs/Live.okayvs").u8string();
            WriteFile(fs::u8path(liveFile), lg.toText());
            auto* vc = ship->AddComponent<okay::VisualScriptComponent>();
            std::string err;
            CHECK(vc->LoadFromFile(liveFile, &err));
            CHECK(app.OpenFile(liveFile));
            int printBlock = -1;
            for (const auto& n : app.Active().g.nodes) if (n.type == "Print") printBlock = n.id;
            okay::vs::NodeGraph::Tracing() = true;
            ed.Play();
            for (int i = 0; i < 10; ++i) ed.Tick(1.0f / 60.0f);
            sim.Frames(3, ui);
            CHECK(printBlock >= 0 && !app.LiveLine(printBlock).empty());
            if (printBlock >= 0) std::cerr << "  live line: " << app.LiveLine(printBlock) << "\n";
            ed.Stop();
            sim.Frames(1, ui);
        }

        // ---- Close Others / Close All (a changed tab asks first) ----
        app.NewGraph(true);
        app.Active().g.dirty = true;
        CHECK(app.TabCount() >= 3);
        app.CloseOthers(app.ActiveTab());
        CHECK(app.ClosePromptOpen());
        app.AnswerClosePrompt(1);   // close them without saving
        CHECK(app.TabCount() == 1);
        app.CloseAll();
        CHECK(app.ClosePromptOpen());   // the one left is changed
        app.AnswerClosePrompt(2);       // Cancel
        CHECK(app.TabCount() == 1);

        // ---- Density: the blocks grow with Spacious ----
        app.FrameAll();
        sim.Frames(3, ui);
        int anyBlock = app.Active().g.nodes.empty() ? -1 : app.Active().g.nodes.front().id;
        float d0 = 0, d1 = 0, d2 = 0, d3 = 0, e0 = 0, e1 = 0, e2 = 0, e3 = 0;
        CHECK(app.BlockOnScreen(anyBlock, d0, d1, d2, d3));
        const float z = app.Active().zoom;
        oked::scriptui::SetDensity(2);
        sim.Frames(2, ui);
        app.Active().zoom = z;
        sim.Frames(1, ui);
        CHECK(app.BlockOnScreen(anyBlock, e0, e1, e2, e3));
        CHECK(e3 - e1 > d3 - d1);
        oked::scriptui::SetDensity(0);
        (void)oked::scriptui::TakeDensityChanged();

        vsed::VsHasComponent = nullptr;
        vsed::VsAddComponentById = nullptr;
        vsed::StepCatalog = nullptr;
        vsed::VsBackups = nullptr;
    }

    // ---- custom nodes (feature map 24.3): the Custom group, Edit node and Make a custom version on the right-click menu ----
    {
        const fs::path cproj = dir / "Custom Nodes";
        WriteFile(cproj / "Assets/Nodes/math.okay",
                  "// @node Double It\n// @category Math\n// @help Doubles the number you give it.\n// @in Value: Number = 1\n"
                  "// @out Result: Number\nfunction double_it(value) {\n    return value * 2;\n}\n\n"
                  "// @node Shout\n// @flow\n// @in Word: Text\n// @out Loud: Text\nfunction shout(word) {\n    return word + \"!\";\n}\n");
        vsed::VsEditGraph g;
        const int ev = g.add("OnStart", 40, 40), pr = g.add("Print", 320, 40);
        g.linkExec(ev, 0, pr);
        WriteFile(cproj / "Assets/Graphs/Main.okayvs", g.toText());
        const float W = 1000, H = 640;
        Sim sim(W, H);
        std::string opened;
        vsapp::VisualScriptApp::Config ccfg = cfg;
        ccfg.idPrefix = "##test_vs_custom";
        ccfg.openScript = [&opened](const std::string& path, int line) { opened = path + ":" + std::to_string(line); };
        vsapp::VisualScriptApp app(ccfg);
        auto ui = [&] { app.Frame(0, 0, W, H); };
        CHECK(app.OpenPath(cproj.u8string()));
        CHECK(app.OpenFile((cproj / "Assets/Graphs/Main.okayvs").u8string()));
        sim.Frames(3, ui);   // the folder's custom-node scripts are found
        CHECK(vsed::FindDef("Custom.double_it") != nullptr);
        app.FrameAll();
        sim.Frames(2, ui);
        // the Add Block list's Custom group lists them
        app.OpenPalette(200, 300);
        CHECK(app.ShowPaletteTopic("Custom"));
        sim.Frames(2, ui);
        const std::vector<std::string> types = app.PaletteTypes();
        CHECK(std::find(types.begin(), types.end(), "Custom.double_it") != types.end());
        CHECK(std::find(types.begin(), types.end(), "Custom.shout") != types.end());
        if (const char* shots = std::getenv("OKAY_SHOT_DIR")) WritePng(std::string(shots) + "/vs_custom_palette.png", Picture(sim, 24, 26, 31));
        app.SetPaletteQuery("double");
        CHECK(!app.PaletteTypes().empty() && app.PaletteTypes().front() == "Custom.double_it");
        CHECK(app.PickPaletteRow(0));
        int dbl = -1;
        for (const auto& n : app.Active().g.nodes) if (n.type == "Custom.double_it") dbl = n.id;
        CHECK(dbl >= 0);
        sim.Frames(2, ui);
        // a custom node's menu: Edit node opens its script at the function
        const std::vector<std::string> crow = app.NodeMenuRows(dbl);
        CHECK(std::find(crow.begin(), crow.end(), "Edit node") != crow.end());
        CHECK(app.PickNodeMenuRow(dbl, "Edit node"));
        CHECK(opened.find("math.okay:6") != std::string::npos);
        // a built-in block's menu: Make a custom version, in each language
        const std::vector<std::string> prow = app.NodeMenuRows(pr);
        CHECK(std::find(prow.begin(), prow.end(), "Make a custom version (OkayScript)") != prow.end());
        CHECK(std::find(prow.begin(), prow.end(), "Make a custom version (Lua)") != prow.end());
        CHECK(std::find(prow.begin(), prow.end(), "Make a custom version (C#)") != prow.end());
        float bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;
        CHECK(app.BlockOnScreen(pr, bx0, by0, bx1, by1));
        app.OpenNodeMenu(pr, bx1 - 20, by0 + 20);
        sim.Frames(2, ui);
        if (const char* shots = std::getenv("OKAY_SHOT_DIR")) WritePng(std::string(shots) + "/vs_custom_menu.png", Picture(sim, 24, 26, 31));
        sim.Press(Key_Escape);
        sim.Frames(2, ui);
        const std::size_t wires = app.Active().g.execLinks.size();
        CHECK(app.PickNodeMenuRow(pr, "Make a custom version (Lua)"));
        const vsed::VsEditNode* pn = app.Active().g.find(pr);
        CHECK(pn && pn->type.rfind("Custom.", 0) == 0);
        CHECK(app.Active().g.execLinks.size() == wires);
        CHECK(opened.find(".lua:") != std::string::npos);
        CHECK(opened.find("Assets/Nodes/") != std::string::npos && fs::exists(fs::u8path(opened.substr(0, opened.rfind(':')))));
        sim.Frames(2, ui);
        CHECK(app.Undo());   // one step: the built-in block is back
        CHECK(app.Active().g.find(pr) && app.Active().g.find(pr)->type == "Print");
        // C# says why it can't take Print (its Message plug takes anything)
        CHECK(!app.MakeCustomVersion(pr, "cs"));
        CHECK(app.Notice().find("C#") != std::string::npos);
    }

    // ---- Frame All while a loading bar shows: the graph is still centred on the canvas once the bar has gone ----
    // The block library's bar (shown once the library has taken 250 ms) takes a row off the canvas. Frame All fitted the graph to
    // the shorter canvas and the view stayed there when the bar went, so the graph sat above the centre (PR #1583's goldens).
    {
        vsed::Session() = vsed::VsSession{};
        vsapp::VisualScriptApp::Config c = cfg;
        c.settingsPath = (dir / "settings" / "visual_script_frame.json").u8string();
        c.workBudgetMs = 0.001;   // the library takes many frames, so its bar is still there for the fit
        const float W = 1000, H = 640;
        Sim sim(W, H);
        vsapp::VisualScriptApp app(c);
        auto ui = [&] { app.Frame(0, 0, W, H); };
        CHECK(app.OpenPath(proj.u8string()));
        CHECK(app.OpenFile(player));
        sim.Move(5, H - 5);
        auto waitForBar = [&] {   // the library's bar shows once it has run 250 ms of real time
            sim.Frames(1, ui);
            const auto t0 = std::chrono::steady_clock::now();
            while (std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(300)) {}
            sim.Frames(1, ui);
            return !app.Work().empty();
        };
        auto box = [&](float& cx, float& cy, float& w, float& h) {   // the drawn graph's bounds on screen
            float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
            for (const auto& n : app.Active().g.nodes) {
                float a = 0, b = 0, cc = 0, d = 0;
                if (!app.BlockOnScreen(n.id, a, b, cc, d)) continue;
                x0 = std::min(x0, a); y0 = std::min(y0, b); x1 = std::max(x1, cc); y1 = std::max(y1, d);
            }
            cx = (x0 + x1) * 0.5f; cy = (y0 + y1) * 0.5f; w = x1 - x0; h = y1 - y0;
        };
        CHECK(waitForBar());
        app.FrameAll();
        sim.Frames(3, ui);
        CHECK(!app.Work().empty());   // fitted while the bar was there
        app.FinishWork();
        CHECK(app.Work().empty());
        sim.Frames(2, ui);            // the bar has gone: the canvas is a row taller
        float ax = 0, ay = 0, aw = 0, ah = 0;
        box(ax, ay, aw, ah);
        app.FrameAll();               // the same fit with no bar: where the graph belongs
        sim.Frames(3, ui);
        float bx = 0, by = 0, bw = 0, bh = 0;
        box(bx, by, bw, bh);
        std::cout << "  Frame All with the bar, after it went: centre " << ax << "," << ay << " size " << aw << "x" << ah
                  << "; Frame All with no bar: centre " << bx << "," << by << " size " << bw << "x" << bh << "\n";
        CHECK(std::fabs(ax - bx) <= 0.5f && std::fabs(ay - by) <= 0.5f);
        CHECK(std::fabs(aw - bw) <= 0.5f && std::fabs(ah - bh) <= 0.5f);
        // a pan by the person is kept: the view is only fitted again while it is still the one Frame All made
        app.RebuildLibrary();
        CHECK(waitForBar());   // the bar is back: the canvas is shorter again
        app.Active().pan.x += 37.0f;   // as a drag on empty canvas would
        const float panned = app.Active().pan.x, pannedY = app.Active().pan.y;
        app.FinishWork();
        sim.Frames(2, ui);
        CHECK(app.Active().pan.x == panned && app.Active().pan.y == pannedY);
    }

    // ---- UI round 22 (group 4 of the editor UI audit): the canvas and the Blocks list ----
    // VS-03: a new graph's starter blocks never overlap, at every Density, at 100% and 150%. VS-04: Frame All on it is readable
    // (zoom at or above the floor) and keeps its leftmost block on the canvas. Pictures at a narrow window and at 150%.
    {
        const float ww[2] = {1000.0f, 700.0f}, hh[2] = {640.0f, 560.0f}, scales[2] = {1.0f, 1.5f};
        for (int wi = 0; wi < 2; ++wi)
            for (int si = 0; si < 2; ++si) {
                vsed::Session() = vsed::VsSession{};
                const float W = ww[wi], H = hh[wi];
                Sim sim(W, H);
                vsapp::VisualScriptApp::Config c = cfg;
                c.settingsPath.clear();
                c.idPrefix = "##test_vs_round22";
                vsapp::VisualScriptApp app(c);
                app.SetUiScale(scales[si]);
                auto ui = [&] { app.Frame(0, 0, W, H); };
                app.NewGraph(true);
                app.FinishWork();
                sim.Move(5, H - 5);
                sim.Frames(2, ui);
                CHECK(app.Active().g.nodes.size() == 12);
                for (int d = 0; d < 3; ++d) {
                    oked::scriptui::SetDensity(d);
                    app.FrameAll();
                    sim.Frames(3, ui);
                    int overlaps = 0;
                    const auto& ns = app.Active().g.nodes;
                    for (std::size_t i = 0; i < ns.size(); ++i)
                        for (std::size_t j = i + 1; j < ns.size(); ++j) {
                            float a0 = 0, a1 = 0, a2 = 0, a3 = 0, b0 = 0, b1 = 0, b2 = 0, b3 = 0;
                            if (!app.BlockOnScreen(ns[i].id, a0, a1, a2, a3) || !app.BlockOnScreen(ns[j].id, b0, b1, b2, b3)) { ++overlaps; continue; }
                            if (a0 < b2 && b0 < a2 && a1 < b3 && b1 < a3) {
                                ++overlaps;
                                std::cout << "  starter blocks overlap: " << ns[i].type << " and " << ns[j].type << " (density " << d << ")\n";
                            }
                        }
                    CHECK(overlaps == 0);
                    // Frame All: readable, and the leftmost block (On Start's column) on the canvas
                    CHECK(app.Active().zoom >= vsapp::detail::FrameAllZoomFloor(scales[si]) - 1e-4f);
                    int leftmost = -1;
                    for (const auto& n : ns) if (leftmost < 0 || n.x < app.Active().g.find(leftmost)->x) leftmost = n.id;
                    float l0 = 0, l1 = 0, l2 = 0, l3 = 0;
                    CHECK(app.BlockOnScreen(leftmost, l0, l1, l2, l3));
                    CHECK(l0 >= 0.0f && l1 >= 40.0f && l2 <= W * 0.75f && l3 <= H);
                    if (d == 0 && std::getenv("OKAY_SHOT_DIR"))
                        WritePng(std::string(std::getenv("OKAY_SHOT_DIR")) + "/vs_starter_" + std::to_string((int)W) + "_" + std::to_string((int)(scales[si] * 100)) + ".png",
                                 Picture(sim, 24, 26, 31));
                }
                oked::scriptui::SetDensity(0);
                (void)oked::scriptui::TakeDensityChanged();

                // VS-01, VS-13: the Blocks list scrolls with the wheel (three rows a notch, stopping at both ends); the arrow keys keep
                // the highlighted row in view; the description under the list follows the row under the pointer
                app.OpenPalette(0, 0);
                app.SetPaletteQuery("");
                sim.Frames(3, ui);
                const int rows = (int)app.PaletteRows().size();
                CHECK(rows > 20);
                CHECK(app.PaletteFirstShown() == 0);
                const float qx0 = W - 80.0f, qy0 = H * 0.6f;   // a point on the list: the right pane, under its search field and dropdowns
                sim.Move(qx0, qy0);
                sim.Frame(ui);
                sim.wheel = -1.0f; sim.Frame(ui); sim.Frame(ui);
                CHECK(app.PaletteFirstShown() == 3);
                sim.wheel = 1.0f; sim.Frame(ui); sim.Frame(ui);
                CHECK(app.PaletteFirstShown() == 0);
                sim.wheel = 1.0f; sim.Frame(ui); sim.Frame(ui);
                CHECK(app.PaletteFirstShown() == 0);   // stops at the top
                for (int k = 0, was = -1; k < 400 && app.PaletteFirstShown() != was; ++k) { was = app.PaletteFirstShown(); sim.wheel = -5.0f; sim.Frame(ui); }
                const int last = app.PaletteFirstShown();
                CHECK(last > 0 && last < rows);
                sim.wheel = -1.0f; sim.Frame(ui); sim.Frame(ui);
                CHECK(app.PaletteFirstShown() == last);   // stops at the bottom
                // the keys: the highlighted row (the first) is brought back into view. The list opened with Space, as a person does
                // (its search field then has the keyboard, and the list's keys work while it has)
                app.ShowSideTab(0);
                sim.Frames(2, ui);
                Tap(sim, UI::KeyId_Space, ui);
                sim.Frames(1, ui);
                CHECK(app.PaletteOpen());
                CHECK(app.PaletteFirstShown() == 0);
                for (int k = 0; k < 30; ++k) { sim.Hold(UI::KeyId_Down, true); sim.Frame(ui); sim.Hold(UI::KeyId_Down, false); sim.Frame(ui); }
                CHECK(app.PaletteHighlight() == 30);
                CHECK(app.PaletteFirstShown() > 0 && app.PaletteFirstShown() <= 30);
                if (std::getenv("OKAY_SHOT_DIR"))
                    WritePng(std::string(std::getenv("OKAY_SHOT_DIR")) + "/vs_blocks_list_" + std::to_string((int)W) + "_" + std::to_string((int)(scales[si] * 100)) + ".png",
                             Picture(sim, 24, 26, 31));
            }
    }
    // VS-02: a block's words are cut at the size they are drawn. Zoomed out (0.43), a title with room for it is kept whole (the old cut,
    // measured at the UI font's size, cut it); zoomed in (1.5), a long title ends inside the room before the badge.
    {
        Sim sim(400, 200);
        sim.Frame([&] {
            const float base = UI::GetFontSize();
            const std::string title = "On Every Frame";
            const float small = base * 0.43f, room = vsapp::detail::TextW(small, title.c_str()) + 1.0f;
            CHECK(vsapp::detail::FitAt(title, room, small) == title);
            CHECK(vsapp::detail::Fit(title, room) != title);   // what the canvas did before
            const std::string longTitle = "Set The Speed Of Every Object Named Asteroid";
            const float big = base * 1.5f, room2 = vsapp::detail::TextW(big, "Set The Speed");
            const std::string cut = vsapp::detail::FitAt(longTitle, room2, big);
            CHECK(cut != longTitle && !cut.empty());
            CHECK(vsapp::detail::TextW(big, cut.c_str()) <= room2 + 0.01f);
        });
    }
    // the Blocks list's scroll rules (VisualScriptSearchNav.hpp): three rows a notch, clamped; a row brought into view moves it the least
    {
        namespace sn = vsed::searchnav;
        CHECK(sn::WheelFirstRow(0, -1.0f, 50, 10) == 3);
        CHECK(sn::WheelFirstRow(3, 1.0f, 50, 10) == 0);
        CHECK(sn::WheelFirstRow(0, 2.0f, 50, 10) == 0);
        CHECK(sn::WheelFirstRow(39, -1.0f, 50, 10) == 40);
        CHECK(sn::WheelFirstRow(40, -1.0f, 50, 10) == 40);
        CHECK(sn::WheelFirstRow(0, -1.0f, 5, 10) == 0);   // a list shorter than the room does not scroll
        CHECK(sn::RevealRow(0, 9, 50, 10) == 0);
        CHECK(sn::RevealRow(0, 10, 50, 10) == 1);
        CHECK(sn::RevealRow(20, 5, 50, 10) == 5);
        CHECK(sn::RevealRow(20, 25, 50, 10) == 20);
    }

    // ---- UI round 23 (group 5): the window's layout, the paused bar, the panel under the canvas, the counts ----
    // VS-06: the Outline, canvas and Details / Blocks pane never add up past the window; the canvas keeps 240 px times the scale unless
    // the panes are hidden; at 1600 px every width is what it was before.
    {
        auto oldWidths = [](float W, float sc, bool det, bool out, float& d, float& o) {   // the layout before round 23 (frame())
            auto p = [sc](float v) { return v * sc; };
            const float sideDefault = std::min(p(440.0f), std::max(p(320.0f), W * 0.32f));
            d = det ? std::clamp(sideDefault, std::min(p(260.0f), W * 0.4f), std::max(p(260.0f), W * 0.5f)) : 0.0f;
            o = out ? std::min(p(260.0f), std::max(p(170.0f), W * 0.2f)) : 0.0f;
        };
        const float widths[] = {600.0f, 700.0f, 1000.0f, 1600.0f}, scs[] = {1.0f, 1.5f};
        for (float W : widths)
            for (float sc : scs)
                for (int out = 0; out < 2; ++out)
                    for (int blocks = 0; blocks < 2; ++blocks) {
                        const vsapp::detail::VsPaneWidths r = vsapp::detail::LayVsPanes(W, sc, true, out == 1, blocks == 1, 0.0f);
                        CHECK(r.outline + r.canvas + r.side <= W + 0.01f);
                        CHECK(r.side > 0.0f || blocks == 0);   // the open Blocks list is never hidden
                        if (!blocks) CHECK(r.canvas >= 240.0f * sc - 0.01f || (r.side == 0.0f && r.outline == 0.0f));
                        float d = 0, o = 0;
                        oldWidths(W, sc, true, out == 1, d, o);
                        if (W - d - o >= 240.0f * sc) CHECK(r.side == d && r.outline == o);   // nothing moves where everything fitted
                        if (W == 1600.0f) CHECK(r.side == d && r.outline == o && r.canvas == W - d - o);
                    }
        // 600 px at 150%: the canvas had 600 - 390 - 255 = under 0; now the Outline and then the pane give way
        const vsapp::detail::VsPaneWidths n = vsapp::detail::LayVsPanes(600.0f, 1.5f, true, true, false, 0.0f);
        CHECK(n.outline == 0.0f && n.canvas >= 360.0f);
    }
    // VS-08: the paused bar's buttons stay inside it in a 600 px window (on the line's right, or wrapped onto a second row, the bar
    // growing to hold them); in a wide one they sit on the right of the line, with their keys
    {
        const std::vector<float> lw = {110, 100, 84, 112, 70, 74}, sw = {110, 70, 46, 76, 70, 74};
        const vsapp::detail::PausedBarFit wide = vsapp::detail::FitPausedBar(lw, sw, 6.0f, 1400.0f, 10.0f, 160.0f);
        CHECK(!wide.shortLabels && wide.rows == 1 && wide.x.back() + lw.back() <= 1400.0f - 10.0f + 0.01f && wide.x.front() > 160.0f);
        for (float W : {600.0f, 400.0f, 250.0f}) {
            const vsapp::detail::PausedBarFit f = vsapp::detail::FitPausedBar(lw, sw, 6.0f, W, 10.0f, 160.0f);
            CHECK(f.shortLabels && f.rows >= 1 && f.rows <= 4);
            for (std::size_t i = 0; i < f.x.size(); ++i) {
                const float w = f.shortLabels ? sw[i] : lw[i];
                CHECK(f.x[i] >= 10.0f - 0.01f && f.x[i] + w <= W - 10.0f + 0.01f);
                CHECK(f.row[i] < f.rows);
            }
        }
        // drawn: the app paused in a 600 px window at 150%; every button inside the window, the bar between the tabs and the canvas
        for (float sc : {1.0f, 1.5f}) {
            vsed::Session() = vsed::VsSession{};
            const float W = 600, H = 560;
            Sim sim(W, H);
            vsapp::VisualScriptApp::Config c = cfg;
            c.settingsPath.clear();
            c.idPrefix = "##test_vs_paused";
            c.stopPlay = [] {};
            vsapp::VisualScriptApp app(c);
            app.SetUiScale(sc);
            auto ui = [&] { app.Frame(0, 0, W, H); };
            CHECK(app.OpenFile(enemy));
            app.FinishWork();
            vsed::VsDebugView& dv = vsed::DebugView();
            dv.stopped = true; dv.key = enemy; dv.node = app.Active().g.nodes.front().id; dv.nodeType = "OnStart";
            dv.object = "A ship with a rather long name"; dv.event = "On Start"; dv.focusPending = false;
            sim.Move(5, H - 5);
            sim.Frames(3, ui);
            int shown = 0;
            float x0 = 0, y0 = 0, x1 = 0, y1 = 0, lowest = 0;
            for (int i = 0; i < 8; ++i)
                if (app.PausedButtonOnScreen(i, x0, y0, x1, y1)) {
                    ++shown;
                    CHECK(x0 >= 0.0f && x1 <= W);
                    lowest = std::max(lowest, y1);
                }
            CHECK(shown == 5);   // Continue, Step, Step Into, Step Out, Stop Play (the graph shown is the one it stopped in)
            CHECK(lowest <= H * 0.5f);   // the bar sits at the top, under the tabs (one or two rows)
            if (std::getenv("OKAY_SHOT_DIR"))
                WritePng(std::string(std::getenv("OKAY_SHOT_DIR")) + "/vs_paused_600_" + std::to_string((int)(sc * 100)) + ".png", Picture(sim, 24, 26, 31));
            dv = vsed::VsDebugView{};
            sim.Frames(1, ui);
        }
    }
    // VS-18: a count of one is said in the singular (the status line, the Details pane, Compare, Copied)
    CHECK(okayscriptide::CountOf(0, "wire", "wires") == "0 wires");
    CHECK(okayscriptide::CountOf(1, "wire", "wires") == "1 wire");
    CHECK(okayscriptide::CountOf(2, "wire", "wires") == "2 wires");

    // ---- UI round 24 (group 6): right-click menus, the slot pickers, the start cards, the Details pane ----
    // VS-09, VS-16: a menu stays inside the app; one taller than the app is cut to it and scrolls
    {
        const vsapp::detail::MenuBoxFit a = vsapp::detail::FitMenuBox(900.0f, 700.0f, 270.0f, 17 * 33.0f + 12.0f, 0, 0, 1000, 800, 6.0f);
        CHECK(a.x >= 6.0f && a.x + a.w <= 994.0f && a.y >= 6.0f && a.y + a.h <= 794.0f && !a.scrolls && a.h == 17 * 33.0f + 12.0f);
        const vsapp::detail::MenuBoxFit b = vsapp::detail::FitMenuBox(100.0f, 300.0f, 270.0f, 30 * 33.0f + 12.0f, 0, 0, 1000, 800, 6.0f);
        CHECK(b.y >= 6.0f && b.y + b.h <= 794.0f + 0.01f && b.scrolls);
        // drawn: a block's menu opened near the bottom of an 800 px tall app at 150%
        vsed::Session() = vsed::VsSession{};
        const float W = 1000, H = 800;
        Sim sim(W, H);
        vsapp::VisualScriptApp::Config c = cfg;
        c.settingsPath.clear();
        c.idPrefix = "##test_vs_menus";
        vsapp::VisualScriptApp app(c);
        app.SetUiScale(1.5f);
        auto ui = [&] { app.Frame(0, 0, W, H); };
        app.NewGraph(true);
        app.FinishWork();
        sim.Move(5, H - 5);
        sim.Frames(3, ui);
        const int blk = app.Active().g.nodes.front().id;
        CHECK(app.NodeMenuRows(blk).size() >= 12);
        app.OpenNodeMenu(blk, 300, H - 40);
        sim.Frames(2, ui);
        float m0 = 0, m1 = 0, m2 = 0, m3 = 0;
        bool scrolls = false;
        CHECK(app.MenuOnScreen(m0, m1, m2, m3, scrolls));
        CHECK(m0 >= 0 && m1 >= 0 && m2 <= W && m3 <= H);
        if (std::getenv("OKAY_SHOT_DIR")) WritePng(std::string(std::getenv("OKAY_SHOT_DIR")) + "/vs_block_menu_800_150.png", Picture(sim, 24, 26, 31));
        Tap(sim, UI::KeyId_Escape, ui);
        // a heading row (Connect to...'s first) cannot be picked: clicking it keeps the menu and opens nothing
        CHECK(app.PickNodeMenuRow(blk, "Connect to..."));
        sim.Frames(2, ui);
        CHECK(app.MenuOnScreen(m0, m1, m2, m3, scrolls));
        app.ShowSideTab(0);
        sim.Frames(1, ui);
        sim.Click(m0 + 40.0f, m1 + 4.0f * 1.5f + (UI::GetTextLineHeight() + 9.0f) * 0.5f, ui);
        CHECK(app.MenuOnScreen(m0, m1, m2, m3, scrolls));
        CHECK(!app.PaletteOpen());
        Tap(sim, UI::KeyId_Escape, ui);

        // VS-10: with no scene (the program) the object picker offers "Find ... by name" after typing; the next picker opened starts
        // with an empty search
        int move = -1;
        for (const auto& n : app.Active().g.nodes) if (n.type == "MoveByXYZ") move = n.id;
        CHECK(move >= 0);
        app.Active().sel = {move}; app.Active().selected = move;
        app.SetUiScale(1.0f);
        sim.Frames(3, ui);
        float f0 = 0, f1 = 0, f2 = 0, f3 = 0;
        std::string slot;
        for (int pin = 0; pin < 6 && slot.empty(); ++pin)
            if (app.FieldOnScreen("pin" + std::to_string(move) + "_" + std::to_string(pin), f0, f1, f2, f3) &&
                vsed::VsInPinType(app.Active().g, move, pin) == okay::vs::PinType::Object)
                slot = "pin" + std::to_string(move) + "_" + std::to_string(pin);
        CHECK(!slot.empty());
        if (!slot.empty()) {
            CHECK(app.FieldOnScreen(slot, f0, f1, f2, f3));
            sim.Click(f0 + 20.0f, (f1 + f3) * 0.5f, ui);
            sim.Frames(1, ui);
            sim.Type("ship");
            sim.Frames(2, ui);
            const std::vector<std::string> rows = app.PickerRows();
            bool find = false;
            for (const std::string& r : rows) if (r == "Find \"ship\" by name") find = true;
            CHECK(find);
            CHECK(app.PickerQuery() == "ship");
            sim.Click(W - 10.0f, H - 5.0f, ui);   // a click outside closes the picker
            sim.Frames(1, ui);
            CHECK(app.PickerRows().empty());
            CHECK(app.FieldOnScreen(slot, f0, f1, f2, f3));
            sim.Click(f0 + 20.0f, (f1 + f3) * 0.5f, ui);
            sim.Frames(1, ui);
            CHECK(app.PickerQuery().empty());   // opened again: an empty search, so every row shows
            CHECK(app.PickerRows().size() >= 2);
            Tap(sim, UI::KeyId_Escape, ui);
        }
    }
    // VS-22: the quick block's name field takes what its two measured buttons leave
    {
        Sim sim(400, 200);
        sim.Frame([&] {
            for (float sc : {1.0f, 1.5f}) {
                const float width = 300.0f * sc, gap = 4.0f * sc;
                const float a = vsapp::detail::SmallButtonWidth("v"), b = vsapp::detail::SmallButtonWidth("Only me");
                const float box = vsapp::detail::RestOfRow(width, {a, b}, gap);
                CHECK(std::fabs(box + a + b + 2.0f * gap - width) < 0.01f);
            }
        });
    }
    // VS-12: the start cards in a narrow window and at 150% (pictures only; the layout's numbers are in tests/test_vs_start.cpp)
    for (float sc : {1.0f, 1.5f}) {
        vsed::Session() = vsed::VsSession{};
        const float W = 640, H = 600;
        Sim sim(W, H);
        vsapp::VisualScriptApp::Config c = cfg;
        c.settingsPath.clear();
        c.idPrefix = "##test_vs_cards";
        vsapp::VisualScriptApp app(c);
        app.SetUiScale(sc);
        auto ui = [&] { app.Frame(0, 0, W, H); };
        app.NewGraph(false);
        app.FinishWork();
        sim.Move(5, H - 5);
        sim.Frames(3, ui);
        CHECK(app.StartCardsShown());
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        for (int i = 0; app.StartCardOnScreen(i, x0, y0, x1, y1); ++i) CHECK(x0 >= 0.0f && x1 <= W && x1 - x0 >= 60.0f * sc);
        if (std::getenv("OKAY_SHOT_DIR"))
            WritePng(std::string(std::getenv("OKAY_SHOT_DIR")) + "/vs_start_cards_640_" + std::to_string((int)(sc * 100)) + ".png", Picture(sim, 24, 26, 31));
    }

    // ---- closing the tab on screen with a click inside the frame (crash 9189c5556c2cf192) ----
    // The tab's x (or a middle click) closes it while the app draws the tabs; the end of that same frame then tracked undo on the
    // tab the frame started with, which was gone: freed memory read as a graph (the report: memcmp reading 0xFFFFFFFFFFFFFFFF in
    // VsEditGraph::toText > nodeLibText > IsCustomNodeType).
    {
        vsed::Session() = vsed::VsSession{};
        const float W = 1000, H = 640;
        Sim sim(W, H);
        vsapp::VisualScriptApp::Config ccfg = cfg;
        ccfg.idPrefix = "##test_vs_close_in_frame";
        vsapp::VisualScriptApp app(ccfg);
        auto ui = [&] { app.Frame(0, 0, W, H); };
        CHECK(app.OpenFile(player));
        CHECK(app.OpenFile(enemy));
        app.SetActiveTab(0);
        sim.Frames(3, ui);
        CHECK(app.TabCount() == 2 && app.ActiveTab() == 0 && !app.Active().g.dirty);
        CHECK(app.Active().g.path == player);
        // the first tab of the strip (menu bar 26 high, tabs 30 high below it): a middle click closes it, like its x
        sim.Move(20, 26 + 15);
        sim.Frame(ui);
#ifdef OKAY_TEST_POISON_FREED
        g_poisonFreed = true;
#endif
        sim.mdown = true; sim.Frame(ui);
        sim.mdown = false; sim.Frame(ui);
#ifdef OKAY_TEST_POISON_FREED
        g_poisonFreed = false;
#endif
        CHECK(app.TabCount() == 1);
        CHECK(app.Active().g.path == enemy);
        CHECK(!app.Active().g.dirty);
        sim.Frames(2, ui);
        CHECK(app.Undo() == false);   // closing a tab is not an edit of the tab that is left
    }

    // OkayBuilder (docs/design/okaybuilder.md, Stage 3): the graphs its first three rules make open in the app and Frame All shows
    // every block. OKAY_SHOT_DIR also writes a picture of each for a person to look at (never committed).
    // Open a graph saved by OkayBuilder in the app, Frame All, check every block is on screen (and the opening changed nothing), and
    // write its picture with OKAY_SHOT_DIR.
    auto showMade = [&](vsed::VsEditGraph& g, const std::string& name) {
        const std::string path = (dir / (name + ".okayvs")).u8string();
        CHECK(g.save(path));
        vsed::Session() = vsed::VsSession{};
        const float W = 1280, H = 800;
        Sim sim(W, H);
        vsapp::VisualScriptApp::Config bc = cfg;
        bc.settingsPath.clear();
        bc.idPrefix = "##test_vs_okaybuilder";
        vsapp::VisualScriptApp app(bc);
        auto ui = [&] { app.Frame(0, 0, W, H); };
        CHECK(app.OpenFile(path));
        app.FinishWork();
        sim.Frames(2, ui);
        app.FrameAll();
        sim.Frames(3, ui);
        int shown = 0;
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        for (const auto& n : app.Active().g.nodes) if (app.BlockOnScreen(n.id, x0, y0, x1, y1)) ++shown;
        CHECK(shown == (int)app.Active().g.nodes.size());
        CHECK(!app.Active().g.dirty);   // opening it changed nothing
        if (const char* shots = std::getenv("OKAY_SHOT_DIR")) WritePng(std::string(shots) + "/" + name + ".png", Picture(sim, 24, 26, 31));
    };
    {
        struct Made { const char* name; const char* setup; };
        for (const Made& m : {Made{"okaybuilder_score_keep", "okaybuilder 1 setup\nuse score okay.core/score.keep\nset score start 5\n"},
                              Made{"okaybuilder_move_keys", "okaybuilder 1 setup\nuse walk okay.core/move.keys\n"},
                              Made{"okaybuilder_pickup_score", "okaybuilder 1 setup\nuse coin okay.core/pickup.score\nset coin points 2\n"},
                              Made{"okaybuilder_all_three", "okaybuilder 1 setup\nuse coin okay.core/pickup.score\nset coin points 3\nuse walk okay.core/move.keys\n"}}) {
            vsed::VsEditGraph g;
            const okay::vs::builder::BuildResult r = okay::vs::builder::BuildSetup(g, m.setup);
            CHECK(r.ok);
            showMade(g, m.name);
        }
    }

    // OkayBuilder Stage 4 (design note 11.5): a generated script a person edited by hand (the points block gives 7, a Print block of
    // theirs after the hide, the frame's text), then rebuilt with new answers (only things with the tag Gem, 3 points): the hand edits
    // are still there, and the app shows every block. OKAY_SHOT_DIR writes the before and after pictures (never committed).
    {
        vsed::VsEditGraph g;
        CHECK(okay::vs::builder::BuildSetup(g, "okaybuilder 1 setup\nuse coin okay.core/pickup.score\nset coin points 2\n").ok);
        const okay::vs::builder::Records rec = okay::vs::builder::ReadRecords(g);
        const int add = rec.Node("s2", "add")->id, hide = rec.Node("s2", "hide")->id;
        g.find(add)->pinDefault[0] = "7";
        const int mine = g.add("Print", g.find(hide)->x, g.find(hide)->y + 200);
        g.find(mine)->pinDefault[0] = "Picked up!";
        g.linkExec(hide, 0, mine);
        g.comments[(std::size_t)rec.Frame("s2")->index].text = "My coin (edited by hand)";
        showMade(g, "okaybuilder_hand_edited");
        const okay::vs::builder::RegenResult r = okay::vs::builder::Regenerate(g, "s2", {{"who", "tag"}, {"tag", "Gem"}, {"points", "3"}});
        CHECK(r.ok);
        CHECK(g.find(add) && g.find(add)->pinDefault[0] == "7" && g.find(mine));
        bool wired = false;
        for (const auto& l : g.execLinks) if (l.from == hide && l.to == mine) wired = true;
        CHECK(wired);
        int tagged = 0;
        for (const auto& n : g.nodes) if (n.type == "OnTagEnter" && n.arg == "Gem") ++tagged;
        CHECK(tagged == 1);
        showMade(g, "okaybuilder_regenerated");
    }

    // OkayBuilder Stage 6 (design note 7, 11.6): "Build it for me", the page of the app. Driven through its hooks and its buttons as a
    // person would, in the editor (a real EditorState with a selected object, so the parts are added and paired with the undo step) at a
    // normal window, a narrow one and 150%: the start screen's button opens it; tick two behaviours; the questions (a question shows only
    // when its condition holds; "Also adds"; a wrong answer is a problem beside its card); the preview (the change list; the graph is not
    // touched); Apply (one undo step, the parts on the object in the same step; Undo gives the object and the graph back exactly, Redo
    // both again); the rows of "In this script" (change answers with a hand edit kept, rebuild, make selected blocks mine, make it mine,
    // remove, a part others need refused); saved setups; Check and Play. OKAY_SHOT_DIR writes a picture of each step (never committed).
    {
        const char* shots = std::getenv("OKAY_SHOT_DIR");
        struct Size { float w, h, scale; const char* name; };
        for (const Size& sz : {Size{1280, 800, 1.0f, "1280"}, Size{640, 720, 1.0f, "640"}, Size{1280, 800, 1.5f, "1280_150"}}) {
            vsed::Session() = vsed::VsSession{};
            vsed::VsPrefs() = vsed::VsUsagePrefs{};
            okay::editor::EditorState ed;
            ed.setProjectDir(proj.u8string());
            okay::GameObject* coin = ed.scene().CreateGameObject("Coin");
            ed.Select(coin);
            const float W = sz.w, H = sz.h;
            Sim sim(W, H);
            vsapp::VisualScriptApp::Config bc = cfg;
            bc.settingsPath.clear();
            bc.idPrefix = std::string("##test_vs_okb6_") + sz.name;
            bc.editor = [&ed]() { return &ed; };
            int plays = 0;
            bc.startPlay = [&plays] { ++plays; };
            vsapp::VisualScriptApp app(bc);
            app.SetUiScale(sz.scale);
            auto ui = [&] { app.Frame(0, 0, W, H); };
            auto shot = [&](const std::string& step) {
                if (shots) WritePng(std::string(shots) + "/okb6_" + sz.name + "_" + step + ".png", Picture(sim, 24, 26, 31));
            };
            // a field of the page as drawn last frame: on screen, inside the window, and clicked in its middle
            auto onScreen = [&](const std::string& id) {
                float a = 0, b = 0, c = 0, d = 0;
                return app.FieldOnScreen(id, a, b, c, d) && a >= 0 && b >= 0 && c <= W && d <= H && c > a && d > b;
            };
            auto click = [&](const std::string& id) {
                float a = 0, b = 0, c = 0, d = 0;
                if (!app.FieldOnScreen(id, a, b, c, d)) return false;
                sim.Click((a + c) * 0.5f, (b + d) * 0.5f, ui);
                sim.Frames(2, ui);
                return true;
            };
            CHECK(app.OpenFolder(proj.u8string()));
            app.NewGraph(false);
            app.FinishWork();
            sim.Move(3, 3);
            sim.Frames(3, ui);
            CHECK(app.StartCardsShown());
            CHECK(onScreen("okb.start"));
            shot("0_start");
            CHECK(click("okb.start"));
            CHECK(app.BuilderOpen() && app.BuilderStep() == 0);
            // step 1: what should this object do? every built-in rule is listed; tick Collect on touch with its box, Move with keys by its hook
            const std::vector<std::string> rules = app.BuilderRules();
            CHECK(std::find(rules.begin(), rules.end(), "okay.core/pickup.score") != rules.end());
            CHECK(std::find(rules.begin(), rules.end(), "okay.core/move.keys") != rules.end());
            CHECK(onScreen("okb.pick.okay.core/pickup.score"));
            CHECK(click("okb.pick.okay.core/pickup.score"));
            CHECK(app.BuilderPick("okay.core/move.keys", true));
            sim.Frames(2, ui);
            shot("1_pick");
            const std::vector<std::string> picked = app.BuilderPicked();
            CHECK(picked.size() == 2);
            const std::string coinL = picked.size() == 2 ? picked[0] : "", walkL = picked.size() == 2 ? picked[1] : "";
            CHECK(onScreen("okb.next"));
            CHECK(click("okb.next"));
            CHECK(app.BuilderStep() == 1);
            // step 2: the questions. "Which tag?" shows only for "Only things with a tag"; the four key questions only for "My own keys"
            auto has = [](const std::vector<std::string>& v, const char* x) { return std::find(v.begin(), v.end(), x) != v.end(); };
            std::vector<std::string> qs = app.BuilderQuestions(coinL);
            CHECK(has(qs, "points") && has(qs, "who") && has(qs, "sound") && !has(qs, "tag"));
            CHECK(app.BuilderAlsoAdds(coinL) == std::vector<std::string>{"Keep a score"});
            CHECK(onScreen("okb.q." + coinL + ".points"));
            CHECK(app.BuilderAnswer(coinL, "who", "tag"));
            CHECK(has(app.BuilderQuestions(coinL), "tag"));
            CHECK(app.BuilderAnswerOf(coinL, "tag") == "Player");   // its default
            CHECK(!has(app.BuilderQuestions(walkL), "right"));
            CHECK(app.BuilderAnswer(walkL, "keys", "own"));
            qs = app.BuilderQuestions(walkL);
            CHECK(has(qs, "right") && has(qs, "left") && has(qs, "up") && has(qs, "down"));
            CHECK(app.BuilderAnswer(walkL, "axes", "lr"));
            qs = app.BuilderQuestions(walkL);
            CHECK(has(qs, "right") && has(qs, "left") && !has(qs, "up") && !has(qs, "down"));
            CHECK(app.BuilderAnswer(walkL, "keys", "arrows"));
            CHECK(app.BuilderAnswer(coinL, "points", "lots"));   // not a number: a problem beside its card, and nothing can be made
            sim.Frames(2, ui);
            shot("2_questions_problem");
            const std::vector<std::string> probs = app.BuilderProblems();
            CHECK(!probs.empty() && probs.front().find("needs a number") != std::string::npos);
            CHECK(app.BuilderAnswerOf(coinL, "points") == "lots");
            CHECK(app.BuilderAnswer(coinL, "points", "3"));
            CHECK(app.BuilderProblems().empty());
            sim.Frames(2, ui);
            shot("2_questions");
            // step 3: look before you build. The change list in plain words; the graph is not touched
            const std::string before = app.Active().g.toText();
            CHECK(click("okb.next"));
            CHECK(app.BuilderStep() == 2);
            sim.Frames(2, ui);
            shot("3_preview");
            const std::vector<std::string> rows = app.BuilderPreviewRows();
            auto rowWith = [&](const char* t) { for (const auto& r : rows) if (r.find(t) != std::string::npos) return true; return false; };
            CHECK(rowWith("Adds \"Collect on touch\" (3, Only things with a tag, Player, yes)"));
            CHECK(rowWith("Also adds \"Keep a score\", which \"Collect on touch\" needs"));
            CHECK(rowWith("Adds \"Move with keys\""));
            CHECK(rowWith("Adds the saved value score"));
            CHECK(rowWith("needs: Audio, Trigger"));
            CHECK(app.Active().g.toText() == before);
            CHECK(onScreen("okb.sketch"));
            CHECK(onScreen("okb.apply"));
            // Apply: one undo step; the object gets the parts it lacked in the same step
            const std::size_t undoBefore = app.Active().undo.size();
            std::vector<okay::Component*> partsBefore;
            coin->CopyComponentPointers(partsBefore);
            CHECK(okay::vs::builder::PartsOn(*coin).empty());
            CHECK(click("okb.apply"));
            CHECK(app.BuilderStep() == 3);
            CHECK(app.Active().undo.size() == undoBefore + 1);
            CHECK(vsed::VsUndoName(app.Active()) == "Build it for me");
            const std::string after = app.Active().g.toText();
            CHECK(after != before);
            CHECK(okay::vs::builder::PartsOn(*coin) == (std::set<std::string>{"Audio", "Trigger"}));
            std::vector<std::string> secRows = app.BuilderSectionRows();
            CHECK(secRows.size() == 3);   // Keep a score, Collect on touch, Move with keys
            sim.Frames(2, ui);
            shot("4_in_this_script");
            // the built script on the canvas: every block shown
            app.CloseBuilder();
            app.FrameAll();
            sim.Frames(4, ui);
            int shown = 0;
            float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            for (const auto& n : app.Active().g.nodes) if (app.BlockOnScreen(n.id, x0, y0, x1, y1)) ++shown;
            CHECK(shown == (int)app.Active().g.nodes.size());
            shot("5_built_script");
            // Undo takes back the graph and the parts together; Redo gives both again
            CHECK(app.Undo());
            CHECK(app.Active().g.toText() == before);
            std::vector<okay::Component*> partsNow;
            coin->CopyComponentPointers(partsNow);
            CHECK(partsNow == partsBefore);
            CHECK(okay::vs::builder::PartsOn(*coin).empty());
            CHECK(app.Redo());
            CHECK(app.Active().g.toText() == after);
            CHECK(okay::vs::builder::PartsOn(*coin) == (std::set<std::string>{"Audio", "Trigger"}));
            // "In this script": change answers, with a value changed by hand kept
            app.OpenBuilder(3);
            sim.Frames(2, ui);
            const okay::vs::builder::Records rec = okay::vs::builder::ReadRecords(app.Active().g);
            std::string coinSec, walkSec, scoreSec;
            for (const auto& sr : rec.sections) {
                if (sr.rule == "okay.core/pickup.score") coinSec = sr.id;
                if (sr.rule == "okay.core/move.keys") walkSec = sr.id;
                if (sr.rule == "okay.core/score.keep") scoreSec = sr.id;
            }
            CHECK(!coinSec.empty() && !walkSec.empty() && !scoreSec.empty());
            const okay::vs::builder::NodeRecord* hideRec = rec.Node(coinSec, "hide");
            const okay::vs::builder::NodeRecord* addRec = rec.Node(coinSec, "add");
            CHECK(hideRec && addRec);
            if (!hideRec || !addRec) continue;
            const int hideId = hideRec->id, addId = addRec->id;
            app.Active().g.find(hideId)->x += 40.0f;              // a hand move: not an edit
            app.Active().g.find(addId)->pinDefault[0] = "7";      // a hand value: kept
            sim.Frames(2, ui);
            CHECK(onScreen("okb.section." + coinSec + ".change"));
            CHECK(click("okb.section." + coinSec + ".change"));
            CHECK(app.BuilderStep() == 1);
            CHECK(has(app.BuilderQuestions(""), "tag"));
            CHECK(app.BuilderAnswer("", "tag", "Gem"));
            CHECK(click("okb.next"));
            CHECK(app.BuilderStep() == 2);
            sim.Frames(2, ui);
            shot("6_change_preview");
            CHECK(!app.BuilderPreviewRows().empty());
            CHECK(click("okb.apply"));
            CHECK(app.BuilderStep() == 3);
            CHECK(vsed::VsUndoName(app.Active()) == "Change answers");
            CHECK(app.Active().g.find(addId) && app.Active().g.find(addId)->pinDefault[0] == "7");
            int gems = 0;
            for (const auto& n : app.Active().g.nodes) if (n.type == "OnTagEnter" && n.arg == "Gem") ++gems;
            CHECK(gems == 1);
            secRows = app.BuilderSectionRows();
            bool coinRow = false;
            for (const auto& r : secRows) if (r.rfind(coinSec + " ", 0) == 0 && r.find("Gem") != std::string::npos && r.find("changed by you") != std::string::npos) coinRow = true;
            CHECK(coinRow);
            sim.Frames(2, ui);
            shot("7_section_rows");
            // Rebuild keeps the hand value; Remove of the score is refused while the coin needs it
            CHECK(app.BuilderSection(coinSec, "rebuild"));
            CHECK(app.Active().g.find(addId) && app.Active().g.find(addId)->pinDefault[0] == "7");
            CHECK(!app.BuilderSection(scoreSec, "remove"));
            CHECK(!app.BuilderMessage().empty());
            // make the selected blocks of Move with keys mine, then make the whole part mine, then remove the coin's part
            CHECK(!app.BuilderSection(walkSec, "release"));   // nothing of it selected
            const okay::vs::builder::Records rec2 = okay::vs::builder::ReadRecords(app.Active().g);
            const okay::vs::builder::NodeRecord* moveRec = rec2.Node(walkSec, "t");
            CHECK(moveRec != nullptr);
            if (moveRec) { app.Active().sel = {moveRec->id}; app.Active().selected = moveRec->id; }
            CHECK(app.BuilderSection(walkSec, "release"));
            CHECK(app.BuilderSection(walkSec, "mine"));
            CHECK(app.BuilderSectionRows().size() == 2);
            const std::size_t blocksBefore = app.Active().g.nodes.size();
            CHECK(app.BuilderSection(coinSec, "remove"));
            CHECK(app.Active().g.find(addId) != nullptr);   // the block changed by hand stays, as the person's
            CHECK(app.Active().g.nodes.size() < blocksBefore);
            CHECK(app.Undo());   // Remove is one step
            CHECK(app.Active().g.nodes.size() == blocksBefore);
            // saved setups: the picks under a name, listed, and loaded again
            app.OpenBuilder(0);
            CHECK(app.BuilderPick("okay.core/pickup.score", true));
            CHECK(app.BuilderAnswer(app.BuilderPicked().front(), "points", "4"));
            CHECK(app.BuilderSaveSetup("Coin worth four"));
            CHECK(!app.BuilderSaveSetup("../outside"));
            const std::vector<std::string> setups = app.BuilderSetups();
            CHECK(has(setups, "Coin worth four"));
            CHECK(app.BuilderPick("okay.core/pickup.score", false));
            CHECK(app.BuilderPicked().empty());
            CHECK(app.BuilderLoadSetup("Coin worth four"));
            CHECK(app.BuilderPicked().size() == 1 && app.BuilderAnswerOf(app.BuilderPicked().front(), "points") == "4");
            sim.Frames(2, ui);
            shot("8_saved_setups");
            CHECK(app.BuilderPick("okay.core/pickup.score", false));
            // Check and Play
            app.OpenBuilder(3);
            sim.Frames(2, ui);
            CHECK(onScreen("okb.check") && onScreen("okb.play"));
            int errors = 0;
            for (const std::string& l : app.BuilderCheck()) if (l.rfind("Error:", 0) == 0) ++errors;
            CHECK(errors == 0);
            CHECK(app.BuilderPlay());
            CHECK(plays == 1);
            sim.Frames(2, ui);
            shot("9_check_play");
            CHECK(click("okb.close"));
            CHECK(!app.BuilderOpen());
        }
        // the Visual Script program (no editor): the page builds the script, says what the object will need, and Play says it needs the editor
        {
            vsed::Session() = vsed::VsSession{};
            const float W = 1000, H = 700;
            Sim sim(W, H);
            vsapp::VisualScriptApp::Config pc = cfg;
            pc.settingsPath.clear();
            pc.idPrefix = "##test_vs_okb6_program";
            vsapp::VisualScriptApp app(pc);
            auto ui = [&] { app.Frame(0, 0, W, H); };
            app.NewGraph(true);   // a starter graph: the new parts go below it, and nothing of it moves
            sim.Frames(2, ui);
            const std::string start = app.Active().g.toText();
            CHECK(app.OpenDialog("builder"));
            CHECK(app.BuilderPick("okay.core/move.waypoints", true));
            CHECK(app.BuilderPick("okay.core/move.keys", true));   // both move the object: a problem, before anything is made
            bool both = false;
            for (const std::string& p : app.BuilderProblems()) if (p.find("already used by") != std::string::npos) both = true;
            CHECK(both);
            CHECK(!app.BuilderApply());
            CHECK(app.Active().g.toText() == start);
            CHECK(app.BuilderPick("okay.core/move.keys", false));
            bool kept = false;
            for (const std::string& r : app.BuilderPreviewRows()) if (r.find("Nothing already in this script is moved") != std::string::npos) kept = true;
            CHECK(kept);
            CHECK(app.BuilderApply());
            const vsed::VsEditGraph& g = app.Active().g;
            vsed::VsEditGraph first;
            first.fromText(start);
            for (const auto& n : first.nodes) CHECK(g.find(n.id) && g.find(n.id)->x == n.x && g.find(n.id)->y == n.y);
            CHECK(!app.BuilderPlay());
            CHECK(app.BuilderMessage().find("needs the editor") != std::string::npos);
        }
    }

    fs::remove_all(dir, ec);
    UI::UseLauncherLook(false);
    TEST_MAIN_RESULT();
}
