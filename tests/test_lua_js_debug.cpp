#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Lua/LuaScriptVM.hpp"
#include "okay/JavaScript/JavaScriptVM.hpp"
#include "okay/Scripting/ScriptDebug.hpp"
#include "okay/Scripting/ScriptHotReload.hpp"
#include <algorithm>
#include <string>
#include <vector>

using namespace okay;
using scriptdbg::ScriptDebugger;
using scriptdbg::StopEvent;

// Lua and JavaScript on the shared script debugger (okay/Scripting/ScriptDebug.hpp) and hot reload
// (okay/Scripting/ScriptHotReload.hpp): breakpoints stop at the right line with the right locals, step over / into / out
// follow the call depth, watches read the frame's variables, a runtime error stops before its frame is gone, errors carry
// a stack, and a hot swap keeps the running values (tables and objects too) while the new code runs.

static std::vector<std::string> g_errs;
static const float kDt = 1.0f / 60.0f;

namespace {

struct World {
    Scene scene{"W"};
    GameObject* obj = nullptr;
    ScriptComponent* sc = nullptr;
    bool loaded = false;
    std::string error;
    World(const std::string& lang, const std::string& src) {
        obj = scene.CreateGameObject("Thing");
        sc = obj->AddComponent<ScriptComponent>(lang);
        loaded = sc->LoadSource(src, &error);
        scene.Start();
    }
    void Frames(int n) { for (int i = 0; i < n; ++i) scene.Update(kDt); }
    vs::VsValue Get(const char* n) { return sc->VM()->GetGlobal(n); }
};

const scriptdbg::Variable* Find(const std::vector<scriptdbg::Variable>& vs, const std::string& name) {
    for (const auto& v : vs) if (v.name == name) return &v;
    return nullptr;
}

struct Recorder {
    std::vector<StopEvent> stops;
    std::vector<std::string> evals;   // watch results asked for at each stop
    std::string evalExpr;
    std::function<void(Recorder&, const StopEvent&)> then;   // what to do (step ...) after recording
    void Install() {
        ScriptDebugger& d = ScriptDebugger::Get();
        d.onStop = [this](const StopEvent& e) {
            stops.push_back(e);
            stops.back().target = nullptr;
            if (!evalExpr.empty() && e.target) {
                scriptdbg::Variable v;
                std::string err;
                evals.push_back(e.target->Evaluate(evalExpr, 0, v, err) ? v.value : "ERR " + err);
            }
            if (then) then(*this, e);
            else ScriptDebugger::Get().Continue();
        };
    }
};

void Reset() {
    ScriptDebugger& d = ScriptDebugger::Get();
    d.ClearBreakpoints();
    d.ClearWatches();
    d.Continue();
    d.onStop = nullptr;
    d.stopOnErrors = true;
    d.enabled = true;
}

// The same program in both languages: line numbers match so one test drives both.
//   line 1..: helper(n) adds; Update calls it
const char* kLuaProgram =
    "local Thing = { count = 0, label = 'box' }\n"          // 1
    "local function helper(n)\n"                            // 2
    "    local doubled = n * 2\n"                           // 3
    "    return doubled + 1\n"                              // 4
    "end\n"                                                 // 5
    "function Thing:on_update(dt)\n"                           // 6
    "    local step = 3\n"                                  // 7
    "    local got = helper(step)\n"                        // 8
    "    self.count = self.count + got\n"                   // 9
    "end\n"                                                 // 10
    "return Thing\n";                                       // 11

const char* kJsProgram =
    "export default class Thing { count = 0; label = 'box';\n"   // 1
    "    helper(n) {\n"                                        // 2
    "        const doubled = n * 2;\n"                          // 3
    "        return doubled + 1;\n"                             // 4
    "    }\n"                                                   // 5
    "    onUpdate(dt) {\n"                                        // 6
    "        const step = 3;\n"                                 // 7
    "        const got = this.helper(step);\n"                  // 8
    "        this.count = this.count + got;\n"                  // 9
    "    }\n"                                                   // 10
    "}\n";                                                      // 11

void Breakpoints(const std::string& lang, const char* program) {
    const std::string upd = lang == "lua" ? "on_update" : "onUpdate";
    Reset();
    World w(lang, program);
    CHECK(w.loaded);
    if (!w.loaded) { std::cerr << "  load: " << w.error << "\n"; return; }
    const std::string file = w.sc->DebugFile();
    ScriptDebugger& d = ScriptDebugger::Get();
    Recorder rec;
    rec.Install();
    rec.evalExpr = "step * 10";

    // a breakpoint on line 9 stops once per frame with the frame's locals
    d.SetBreakpoint(file, 9, true);
    w.Frames(2);
    CHECK(rec.stops.size() == 2);
    if (!rec.stops.empty()) {
        const StopEvent& e = rec.stops[0];
        CHECK(e.language == lang);
        CHECK(e.line == 9);
        CHECK(scriptdbg::SameScriptFile(e.file, file));
        CHECK(e.reason == scriptdbg::StopReason::Breakpoint);
        const scriptdbg::Variable* got = Find(e.locals, "got");
        const scriptdbg::Variable* step = Find(e.locals, "step");
        CHECK(got && got->value == "7");
        CHECK(step && step->value == "3");
        CHECK(!e.frames.empty() && e.frames[0].function == upd && e.frames[0].line == 9);
    }
    CHECK(rec.evals.size() == 2 && rec.evals[0] == "30");
    CHECK(w.Get("count").AsFloat() == 14.0f);   // the stops did not change what ran
    d.ClearBreakpoints();

    // step into from line 8 reaches line 3 inside helper (two frames deep); step out comes back to Update
    rec.stops.clear();
    rec.evals.clear();
    rec.evalExpr.clear();
    d.SetBreakpoint(file, 8, true);
    int n = 0;
    rec.then = [&](Recorder&, const StopEvent&) {
        ++n;
        if (n == 1) { ScriptDebugger::Get().ClearBreakpoints(); ScriptDebugger::Get().RequestStep(scriptdbg::Step::Into); }
        else if (n == 2) ScriptDebugger::Get().RequestStep(scriptdbg::Step::Out);
        else ScriptDebugger::Get().Continue();
    };
    w.Frames(1);
    CHECK(rec.stops.size() == 3);
    if (rec.stops.size() >= 3) {
        CHECK(rec.stops[1].line == 3);
        CHECK(rec.stops[1].frames.size() >= 2 && rec.stops[1].frames[0].function == "helper");
        const scriptdbg::Variable* nv = Find(rec.stops[1].locals, "n");
        CHECK(nv && nv->value == "3");
        CHECK(rec.stops[2].frames.size() >= 1 && rec.stops[2].frames[0].function == upd);
        CHECK(rec.stops[2].line == 8 || rec.stops[2].line == 9);
    }

    // step over from line 7 stays in Update (never inside helper)
    rec.stops.clear();
    n = 0;
    d.SetBreakpoint(file, 7, true);
    rec.then = [&](Recorder&, const StopEvent&) {
        ++n;
        if (n == 1) ScriptDebugger::Get().ClearBreakpoints();
        if (n < 4) ScriptDebugger::Get().RequestStep(scriptdbg::Step::Over);
        else ScriptDebugger::Get().Continue();
    };
    w.Frames(1);
    CHECK(rec.stops.size() >= 3);
    bool allInUpdate = true;
    for (const auto& s : rec.stops) if (s.frames.empty() || s.frames[0].function != upd) allInUpdate = false;
    CHECK(allInUpdate);
    if (rec.stops.size() >= 3) {
        CHECK(rec.stops[0].line == 7);
        CHECK(rec.stops[1].line == 8);
        CHECK(rec.stops[2].line == 9);
    }

    // globals: the script's fields
    rec.stops.clear();
    rec.then = nullptr;
    d.SetBreakpoint(file, 9, true);
    std::vector<scriptdbg::Variable> globals;
    d.onStop = [&](const StopEvent& e) { globals = e.target->Globals(); ScriptDebugger::Get().Continue(); };
    w.Frames(1);
    const scriptdbg::Variable* label = Find(globals, "label");
    CHECK(label && label->value == "\"box\"");
    CHECK(Find(globals, "count") != nullptr);
    Reset();

    // nothing set: no stop and no hook cost
    int before = d.StopCount();
    w.Frames(3);
    CHECK(d.StopCount() == before);
}

void ErrorStop(const std::string& lang, const std::string& src, int line) {
    Reset();
    g_errs.clear();
    World w(lang, src);
    CHECK(w.loaded);
    ScriptDebugger& d = ScriptDebugger::Get();
    std::vector<StopEvent> stops;
    std::string localText;
    d.onStop = [&](const StopEvent& e) {
        stops.push_back(e);
        if (const scriptdbg::Variable* v = Find(e.locals, "secret")) localText = v->value;
    };
    w.Frames(1);
    CHECK(stops.size() == 1);
    if (!stops.empty()) {
        CHECK(stops[0].reason == scriptdbg::StopReason::Error);
        CHECK(stops[0].line == line);
        CHECK(stops[0].message.find("boom") != std::string::npos || stops[0].message.find("nil") != std::string::npos);
        CHECK(stops[0].frames.size() >= 2);   // the faulting function and its caller are still there
    }
    CHECK(localText == "42");   // read while the faulting frame was alive
    // a caught error does not stop
    Reset();
}

void LuaErrorsCarryStack() {
    Reset();
    g_errs.clear();
    World w("lua", "local T = {}\n"
                   "local function inner(t) return t.missing.x end\n"
                   "local function outer() local r = inner({}) return r end\n"
                   "function T:on_update() outer() end\n"
                   "return T\n");
    w.Frames(1);
    auto* vm = dynamic_cast<LuaScriptVM*>(w.sc->VM());
    CHECK(vm != nullptr);
    if (!vm) return;
    CHECK(vm->LastError().find("script:2:") != std::string::npos);
    const std::string& tb = vm->LastTraceback();
    CHECK(tb.find("stack traceback:") == 0);
    CHECK(tb.find("in function 'inner'") != std::string::npos);
    CHECK(tb.find("in function 'outer'") != std::string::npos);
    CHECK(tb.find("in function 'on_update'") != std::string::npos);
    bool logged = false;
    for (const auto& e : g_errs) if (e.find("stack traceback:") != std::string::npos && e.find(w.sc->DebugFile()) != std::string::npos) logged = true;
    CHECK(logged);   // the Console line names the file and shows the stack

    // pcall catches: no stop, no traceback
    ScriptDebugger& d = ScriptDebugger::Get();
    int stops = 0;
    d.onStop = [&](const StopEvent&) { ++stops; };
    World w2("lua", "local T = {}\nfunction T:on_update() ok = pcall(function() error('x') end) end\nreturn T\n");
    w2.Frames(1);
    CHECK(stops == 0);
    CHECK(!w2.Get("ok").AsBool());
    Reset();
}

void HotReload(const std::string& lang, const std::string& v1, const std::string& v2) {
    Reset();
    World w(lang, v1);
    CHECK(w.loaded);
    w.Frames(3);
    CHECK(w.Get("hits").AsFloat() == 3.0f);
    HotReloadResult r;
    CHECK(w.sc->HotSwap(v2, &r));
    CHECK(r.ok);
    CHECK(std::find(r.kept.begin(), r.kept.end(), "hits") != r.kept.end());
    CHECK(std::find(r.kept.begin(), r.kept.end(), "bag") != r.kept.end());     // a table / array crosses
    CHECK(std::find(r.dropped.begin(), r.dropped.end(), "mode") != r.dropped.end());   // number became text
    CHECK(std::find(r.added.begin(), r.added.end(), "extra") != r.added.end());
    w.Frames(1);
    CHECK(w.Get("hits").AsFloat() == 13.0f);   // new code (+10) on the kept value
    CHECK(w.Get("bagSize").AsFloat() == 4.0f);  // the kept list, plus one in the new version
    CHECK(w.Get("mode").AsString() == "new");
    // a version that does not compile keeps the old one
    HotReloadResult bad;
    CHECK(!w.sc->HotSwap(lang == "lua" ? "function (" : "class {", &bad));
    CHECK(!bad.error.empty());
    w.Frames(1);
    CHECK(w.Get("hits").AsFloat() == 23.0f);
}

} // namespace

int main() {
    RUN_SUITE("lua_js_debug");
    Log::sink = [](Log::Level l, const std::string& m) { if (l >= Log::Level::Error) g_errs.push_back(m); };

    Breakpoints("lua", kLuaProgram);
    Breakpoints("javascript", kJsProgram);

    ErrorStop("lua",
              "local T = {}\n"
              "local function fail(x)\n"
              "    local secret = 42\n"
              "    return x.y.z\n"
              "end\n"
              "function T:on_update() fail({}) end\n"
              "return T\n",
              4);
    ErrorStop("javascript",
              "function fail(x) {\n"
              "    const secret = 42;\n"
              "    throw new Error('boom ' + x);\n"
              "}\n"
              "function onUpdate(dt) { fail(1); }\n",
              3);
    LuaErrorsCarryStack();

    HotReload("lua",
              "local T = { hits = 0, mode = 1, bag = {'a', 'b', 'c'} }\n"
              "function T:on_update() self.hits = self.hits + 1 end\n"
              "return T\n",
              "local T = { hits = 0, mode = 'new', bag = {}, extra = true, bagSize = 0 }\n"
              "function T:on_update() self.hits = self.hits + 10; self.bag[#self.bag + 1] = 'd'; self.bagSize = #self.bag end\n"
              "return T\n");
    HotReload("javascript",
              "export default class T { hits = 0; mode = 1; bag = ['a', 'b', 'c'];\n"
              "  onUpdate() { this.hits += 1; } }\n",
              "export default class T { hits = 0; mode = 'new'; bag = []; extra = true; bagSize = 0;\n"
              "  onUpdate() { this.hits += 10; this.bag.push('d'); this.bagSize = this.bag.length; } }\n");

    Reset();
    TEST_MAIN_RESULT();
}
