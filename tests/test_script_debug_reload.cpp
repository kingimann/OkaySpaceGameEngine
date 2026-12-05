// The shared script debugger (okay/Scripting/ScriptDebug.hpp) and script hot reload (okay/Scripting/ScriptHotReload.hpp).
//   * the debugger's rules, driven by a made-up language backend (a list of "statements" with lines and call depths, as a real
//     backend reports them): breakpoints by file and line (a relative and an absolute name match), a condition, pause, step
//     into / over / out by call depth, watches worked out at the stop, a stop at an error, nothing at all without a handler,
//     and a .okayvs breakpoint reaching the visual-script debugger;
//   * hot reload on a real OkayScript Script component in a real scene: the swapped-in version keeps the values whose names and
//     kinds match (the object goes on moving from where it was, its counter goes on counting), a broken save keeps the old version
//     running, and the file watch picks up a saved file during the frames;
//   * the Script component names the running file for the debugger (ScriptFileScope) while its script runs.
#include "test_framework.hpp"
#include "okay/Scripting/ScriptDebug.hpp"
#include "okay/Scripting/ScriptHotReload.hpp"
#include "okay/Components/ScriptComponent.hpp"
#include "okay/Components/VisualScriptComponent.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Transform.hpp"
#include "okay/VisualScript/VsDebug.hpp"
#include "okay/VisualScript/VsValue.hpp"

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace okay;
namespace dbg = okay::scriptdbg;
namespace fs = std::filesystem;

namespace {
// A pretend backend: runs "statements" (line, depth) and reports each to the debugger, as a language backend does.
struct Stmt { int line, depth; const char* fn; };
struct FakeTarget : dbg::IDebugTarget {
    std::vector<Stmt> prog;
    std::size_t at = 0;
    int x = 0;   // a local that each statement adds one to
    const char* Language() const override { return "fake"; }
    std::vector<dbg::StackFrame> CallStack() override {
        std::vector<dbg::StackFrame> out;
        for (int d = prog[at].depth; d >= 1; --d) out.push_back({d == prog[at].depth ? prog[at].fn : "Update", "Assets/Scripts/Fake.okay", prog[at].line});
        return out;
    }
    std::vector<dbg::Variable> Locals(int) override { return {{"x", std::to_string(x), "number"}}; }
    std::vector<dbg::Variable> Globals() override { return {}; }
    bool Evaluate(const std::string& e, int, dbg::Variable& out, std::string& err) override {
        if (e == "x") { out = {"x", std::to_string(x), "number"}; return true; }
        if (e == "x > 2") { out = {e, x > 2 ? "true" : "false", "bool"}; return true; }
        err = "unknown name '" + e + "'";
        return false;
    }
    void Run(const std::string& file) {
        for (at = 0; at < prog.size(); ++at) {
            if (dbg::ScriptDebugger::Get().Active()) dbg::ScriptDebugger::Get().AtLine(*this, file, prog[at].line, prog[at].depth);
            ++x;
        }
    }
};
// Update(): line 1, calls Helper() (lines 10, 11 at depth 2) from line 2, then line 3.
std::vector<Stmt> Program() { return {{1, 1, "Update"}, {2, 1, "Update"}, {10, 2, "Helper"}, {11, 2, "Helper"}, {3, 1, "Update"}}; }
}

int main() {
    RUN_SUITE("script debugger (one interface for every language) and script hot reload");
    dbg::ScriptDebugger& d = dbg::ScriptDebugger::Get();
    std::vector<int> stops;
    std::vector<dbg::StopEvent> events;
    dbg::Step next = dbg::Step::None;
    auto handler = [&](const dbg::StopEvent& ev) { stops.push_back(ev.line); events.push_back(ev); d.RequestStep(next); };

    // ---- file names ----
    CHECK(dbg::SameScriptFile("Assets/Scripts/Fake.okay", "C:\\Game\\Assets\\Scripts\\Fake.okay"));
    CHECK(dbg::SameScriptFile("./assets/scripts/fake.okay", "/home/me/Game/Assets/Scripts/Fake.okay"));
    CHECK(!dbg::SameScriptFile("Fake.okay", "NotFake.okay"));
    CHECK(!dbg::SameScriptFile("", "Fake.okay"));

    // ---- nothing stops without a handler ----
    {
        d.SetBreakpoint("Assets/Scripts/Fake.okay", 2, true);
        CHECK(!d.Active());
        FakeTarget t; t.prog = Program(); t.Run("Assets/Scripts/Fake.okay");
        CHECK(d.StopCount() == 0);
        d.ClearBreakpoints();
    }
    d.onStop = handler;
    // ---- a breakpoint, matched by an absolute file name; the locals and a watch at the stop ----
    {
        d.SetBreakpoint("/project/Assets/Scripts/Fake.okay", 11, true);
        d.AddWatch("x");
        d.AddWatch("nope");
        FakeTarget t; t.prog = Program(); t.Run("Assets/Scripts/Fake.okay");
        CHECK(stops == std::vector<int>({11}));
        CHECK(events.size() == 1 && events[0].reason == dbg::StopReason::Breakpoint);
        CHECK(events.size() == 1 && events[0].frames.size() == 2 && events[0].frames[0].function == "Helper");
        CHECK(events.size() == 1 && events[0].locals.size() == 1 && events[0].locals[0].value == "3");   // 3 statements ran before it
        CHECK(events.size() == 1 && events[0].watches.size() == 2 && events[0].watches[0].ok && events[0].watches[0].value.value == "3");
        CHECK(events.size() == 1 && !events[0].watches[1].ok && !events[0].watches[1].error.empty());
        CHECK(!d.Stopped());   // only while the handler runs
        d.ClearWatches();
        d.ClearBreakpoints();
        stops.clear(); events.clear();
    }
    // ---- step over (skips Helper's lines), step into (goes in), step out (comes back out) ----
    {
        d.SetBreakpoint("Assets/Scripts/Fake.okay", 2, true);
        next = dbg::Step::Over;
        FakeTarget t; t.prog = Program(); t.Run("Assets/Scripts/Fake.okay");
        CHECK(stops == std::vector<int>({2, 3}));   // 10 and 11 are deeper: stepped over
        stops.clear();
        d.RequestStep(dbg::Step::None);   // the step asked for at the last stop would carry into the next run
        next = dbg::Step::Into;
        FakeTarget t2; t2.prog = Program(); t2.Run("Assets/Scripts/Fake.okay");
        CHECK(stops == std::vector<int>({2, 10, 11, 3}));
        d.ClearBreakpoints();
        stops.clear();
        d.RequestStep(dbg::Step::None);
        d.SetBreakpoint("Assets/Scripts/Fake.okay", 10, true);
        next = dbg::Step::Out;
        FakeTarget t3; t3.prog = Program(); t3.Run("Assets/Scripts/Fake.okay");
        CHECK(stops == std::vector<int>({10, 3}));   // out of Helper: the next line of its caller
        d.ClearBreakpoints();
        stops.clear(); events.clear();
        next = dbg::Step::None;
    }
    // ---- a condition; a breakpoint switched off; pause ----
    {
        d.SetBreakpoint("Assets/Scripts/Fake.okay", 1, true, "x > 2");   // x is 0 at line 1: no stop
        d.SetBreakpoint("Assets/Scripts/Fake.okay", 3, true, "x > 2");   // x is 4 at line 3: stops
        d.SetBreakpoint("Assets/Scripts/Fake.okay", 10, true);
        d.EnableBreakpoint("Assets/Scripts/Fake.okay", 10, false);
        FakeTarget t; t.prog = Program(); t.Run("Assets/Scripts/Fake.okay");
        CHECK(stops == std::vector<int>({3}));
        CHECK(d.BreakpointLines("C:/x/Assets/Scripts/Fake.okay") == std::vector<int>({1, 3, 10}));
        d.ClearBreakpoints();
        stops.clear(); events.clear();
        d.RequestPause();
        FakeTarget t2; t2.prog = Program(); t2.Run("Other.okay");
        CHECK(stops == std::vector<int>({1}));
        CHECK(events.size() == 1 && events[0].reason == dbg::StopReason::Pause && events[0].file == "Other.okay");
        stops.clear(); events.clear();
    }
    // ---- an error stops at its line; the Script component's file name is used when the backend gives none ----
    {
        FakeTarget t; t.prog = Program(); t.at = 3;
        const std::string file = "Assets/Scripts/Boom.okay";
        dbg::ScriptFileScope scope(file);
        CHECK(dbg::ScriptDebugger::CurrentFile() == file);
        CHECK(d.AtError(t, "", 11, "division by zero"));
        CHECK(events.size() == 1 && events[0].reason == dbg::StopReason::Error && events[0].line == 11 &&
              events[0].file == file && events[0].message == "division by zero");
        d.stopOnErrors = false;
        CHECK(!d.AtError(t, "", 11, "again"));
        d.stopOnErrors = true;
        events.clear(); stops.clear();
    }
    CHECK(dbg::ScriptDebugger::CurrentFile().empty());
    // ---- a visual script's breakpoint goes to the visual-script debugger ----
    {
        d.SetBreakpoint("Assets/Graphs/Door.okayvs", 7, true);
        CHECK(okay::vs::VsDebugger::Get().HasBreakpoint("Assets/Graphs/Door.okayvs", 7));
        d.SetBreakpoint("Assets/Graphs/Door.okayvs", 7, false);
        CHECK(!okay::vs::VsDebugger::Get().HasBreakpoint("Assets/Graphs/Door.okayvs", 7));
    }
    // ---- the value text ----
    {
        CHECK(dbg::DescribeValue(vs::VsValue(2.5f)).value == "2.5");
        CHECK(dbg::DescribeValue(vs::VsValue(std::string("hi"))).value == "\"hi\"");
        CHECK(dbg::DescribeValue(vs::VsValue(Vec3{1, 2, 3})).value == "(1, 2, 3)");
        CHECK(dbg::DescribeValue(vs::VsValue(true)).type == "bool");
    }
    d.onStop = nullptr;

    // ---- the Script component names its file while its script runs ----
    {
        Scene scene("Names");
        GameObject* go = scene.CreateGameObject("Hero");
        auto* sc = go->AddComponent<ScriptComponent>("okayscript");
        sc->SetPath("Assets/Scripts/Hero.okay");
        sc->LoadSource("function on_update() { var a = 1 }");
        CHECK(sc->DebugFile() == "Assets/Scripts/Hero.okay");
        ScriptComponent* inl = go->AddComponent<ScriptComponent>("okayscript");
        CHECK(inl->DebugFile() == "scene:" + go->Guid() + "/1");   // the second Script component of the object, as the Script Editor keys it
    }

    // ---- hot reload: a real OkayScript component in a real scene ----
    {
        Scene scene("Reload");
        GameObject* go = scene.CreateGameObject("Mover");
        auto* sc = go->AddComponent<ScriptComponent>("okayscript");
        const char* v1 =
            "var count = 0\n"
            "var speed = 2\n"
            "var label = \"one\"\n"
            "function on_update(float dt) {\n"
            "    count = count + 1\n"
            "    Okay.Transform.move_by(vec3(speed * dt, 0, 0))\n"
            "}\n";
        std::string err;
        CHECK(sc->LoadSource(v1, &err));
        scene.Start();
        for (int i = 0; i < 5; ++i) scene.Update(0.1f);
        CHECK(sc->VM()->GetGlobal("count").AsFloat() == 5.0f);
        CHECK_NEAR(go->transform->localPosition.x, 1.0f, 0.01f);
        // v2: counts by ten, moves twice as fast; `label` is now a number (kind changed: its new default stays), `extra` is new
        const char* v2 =
            "var count = 0\n"
            "var speed = 2\n"
            "var label = 7\n"
            "var extra = 3\n"
            "function on_update(float dt) {\n"
            "    count = count + 10\n"
            "    Okay.Transform.move_by(vec3(speed * 2 * dt, 0, 0))\n"
            "}\n";
        HotReloadResult r;
        CHECK(sc->HotSwap(v2, &r));
        CHECK(r.ok);
        CHECK(sc->VM()->GetGlobal("count").AsFloat() == 5.0f);   // kept, not reset to the new version's 0
        CHECK(sc->VM()->GetGlobal("label").AsFloat() == 7.0f);   // a different kind: the new default
        CHECK(sc->VM()->GetGlobal("extra").AsFloat() == 3.0f);
        bool keptCount = false, droppedLabel = false, addedExtra = false;
        for (const auto& n : r.kept) keptCount = keptCount || n == "count";
        for (const auto& n : r.dropped) droppedLabel = droppedLabel || n == "label";
        for (const auto& n : r.added) addedExtra = addedExtra || n == "extra";
        CHECK(keptCount && droppedLabel && addedExtra);
        for (int i = 0; i < 5; ++i) scene.Update(0.1f);
        CHECK(sc->VM()->GetGlobal("count").AsFloat() == 55.0f);   // the new code runs on the kept value
        CHECK_NEAR(go->transform->localPosition.x, 3.0f, 0.01f);   // 1 + 5 * 0.4: the object went on from where it was
        // v3 does not compile: the old version keeps running
        HotReloadResult bad;
        CHECK(!sc->HotSwap("var count = \nvoid on_update( {", &bad));
        CHECK(!bad.ok && !bad.error.empty());
        scene.Update(0.1f);
        CHECK(sc->VM()->GetGlobal("count").AsFloat() == 65.0f);
        CHECK(!hotreload::History().empty() && !hotreload::History().back().result.ok);
    }
    // ---- the file watch during Play ----
    {
        const fs::path dir = fs::temp_directory_path() / "okay_script_hot_reload_test";
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir, ec);
        const fs::path file = dir / "Spin.okay";
        { std::ofstream(file) << "var turns = 0\nfunction on_update(float dt) { turns = turns + 1 }\n"; }
        Scene scene("Watch");
        GameObject* go = scene.CreateGameObject("Spinner");
        auto* sc = go->AddComponent<ScriptComponent>("okayscript");
        CHECK(sc->LoadFile(file.u8string()));
        hotreload::SetWatching(true);
        hotreload::SetInterval(0.2f);
        scene.Start();
        for (int i = 0; i < 3; ++i) scene.Update(0.1f);
        CHECK(sc->VM()->GetGlobal("turns").AsFloat() == 3.0f);
        { std::ofstream(file) << "var turns = 0\nfunction on_update(float dt) { turns = turns + 100 }\n"; }
        fs::last_write_time(file, fs::last_write_time(file) + std::chrono::seconds(5));   // a later time, whatever the clock's grain
        for (int i = 0; i < 3; ++i) scene.Update(0.1f);   // the watch looks within 0.2 s and swaps the saved version in
        const float turns = sc->VM()->GetGlobal("turns").AsFloat();
        CHECK(turns > 100.0f && turns < 400.0f);   // kept its 3+ turns, then counts by 100
        CHECK(sc->Source().find("+ 100") != std::string::npos);
        // ReloadFile: what the editor calls when the Script Editor saves during Play
        const auto results = hotreload::ReloadFile(scene, file.u8string(), "var turns = 0\nfunction on_update(float dt) { turns = turns - 1 }\n");
        CHECK(results.size() == 1 && results[0].ok);
        const float before = sc->VM()->GetGlobal("turns").AsFloat();
        scene.Update(0.1f);
        CHECK(sc->VM()->GetGlobal("turns").AsFloat() == before - 1.0f);
        // a visual script's graph file, watched the same way: its variable keeps counting from where it was
        const fs::path graph = dir / "count.okayvs";
        auto writeGraph = [&](int step) {
            std::ofstream(graph) << "node 1 OnUpdate\nentry OnUpdate 1\nnode 2 Const " << step << "\nnode 3 AddVar n\nexec 1 0 3\ndata 3 0 2 0\n";
        };
        writeGraph(1);
        GameObject* vgo = scene.CreateGameObject("Counter");
        auto* vsc = vgo->AddComponent<VisualScriptComponent>();
        CHECK(vsc->LoadFromFile(graph.u8string()));
        for (int i = 0; i < 3; ++i) scene.Update(0.1f);   // the first look notes the file's time
        const float n1 = vsc->GetVariable("n").AsFloat();
        CHECK(n1 >= 2.0f);
        writeGraph(10);
        fs::last_write_time(graph, fs::last_write_time(graph) + std::chrono::seconds(5));
        for (int i = 0; i < 4; ++i) scene.Update(0.1f);
        const float n2 = vsc->GetVariable("n").AsFloat();
        CHECK(n2 >= n1 + 10.0f && n2 < n1 + 45.0f);   // kept its count, then adds 10 a frame
        CHECK(!hotreload::History().empty() && hotreload::History().back().language == "visual" && hotreload::History().back().result.ok);
        hotreload::SetWatching(false);
        fs::remove_all(dir, ec);
    }
    TEST_MAIN_RESULT();
}
