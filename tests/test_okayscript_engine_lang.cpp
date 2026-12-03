#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Scripting/ScriptDebug.hpp"
#include "okay/Scripting/ScriptHotReload.hpp"
#include <algorithm>
#include <string>
#include <vector>

using namespace okay;

// OkayScript inside the engine: scripts on objects in a scene run for frames and change real engine state (the
// object's position), using the whole language (a class, an event, closures, a map, try/catch, a generator); the
// engine's script debugger stops in OkayScript at a breakpoint and sees its stack and locals; hot reload swaps a new
// version in and keeps the values, statics and listeners that still fit. Written for this test.
namespace {

const char* kMover = R"(
// A walker (OkayEngine API): moves +x by `speed` units a second, counts its steps, reports every 10th through an event.
public var speed = 2
var steps = 0
var visits = {}
event Milestone
static var made = 0

class Counter {
    public var n = 0
    public function Add(k) { n += k; return n }
}
var counter = new Counter()

function makeScale(f) { return x => x * f }
var double = makeScale(2)

function OnMilestone(at) { visits["m" + at] = at }

function on_start() {
    made += 1
    Milestone += OnMilestone
}

function on_update(dt) {
    steps += 1
    counter.Add(1)
    Okay.Transform.move_by(vec3(speed * dt, 0, 0))
    if (steps % 10 == 0) Milestone(steps)
    try {
        if (steps == 5) throw "five"
    } catch (e) {
        visits["caught"] = e
    }
}
)";

} // namespace

int main() {
    RUN_SUITE("okayscript_engine_lang");
    std::vector<std::string> errs;
    Log::sink = [&](Log::Level l, const std::string& m) { if (l >= Log::Level::Error) errs.push_back(m); };

    // ---- 1. A scene runs an OkayScript for 30 frames ----
    Scene scene("S");
    GameObject* go = scene.CreateGameObject("Walker");
    auto* sc = go->AddComponent<ScriptComponent>("okayscript");
    std::string error;
    CHECK(sc->LoadSource(kMover, &error));
    if (!error.empty()) std::printf("load error: %s\n", error.c_str());
    scene.Start();
    for (int i = 0; i < 30; ++i) scene.Update(0.1f);
    CHECK(errs.empty());
    for (auto& e : errs) std::printf("  error: %s\n", e.c_str());
    CHECK_NEAR(go->transform->localPosition.x, 6.0f, 1e-3f);   // 30 frames * 0.1 s * 2 units/s
    IScriptVM* vm = sc->VM();
    CHECK(vm != nullptr);
    if (vm) {
        CHECK_NEAR(vm->GetGlobal("steps").AsFloat(), 30.0f, 1e-6f);
        auto visits = vm->GetGlobal("visits");
        CHECK(visits.IsMap() && visits.AsMap());
        if (visits.AsMap()) {
            CHECK(visits.AsMap()->count("m10") && visits.AsMap()->count("m20") && visits.AsMap()->count("m30"));
            CHECK(visits.AsMap()->count("caught") && (*visits.AsMap())["caught"].AsString() == "five");
        }
        auto counter = vm->GetGlobal("counter");
        CHECK(counter.AsMap() && (*counter.AsMap())["n"].AsFloat() == 30.0f);
    }

    // ---- 2. The engine's script debugger stops inside OkayScript ----
    {
        auto& dbg = scriptdbg::ScriptDebugger::Get();
        dbg.ClearBreakpoints();
        int stops = 0;
        std::string fn, localsText, watch;
        int line = 0;
        dbg.onStop = [&](const scriptdbg::StopEvent& ev) {
            ++stops;
            line = ev.line;
            if (!ev.frames.empty()) fn = ev.frames[0].function;
            for (const auto& v : ev.locals) localsText += v.name + "=" + v.value + " ";
            scriptdbg::Variable out;
            std::string err;
            if (ev.target && ev.target->Evaluate("steps * 10", 0, out, err)) watch = out.value;
            dbg.ClearBreakpoints();   // stop once
            dbg.Continue();
        };
        // line 32 of kMover is `steps += 1` inside on_update (the raw string starts with a line break)
        int updateLine = 0;
        {
            int l = 1;
            const std::string src = kMover;
            for (std::size_t p = 0; p < src.size(); ++p) {
                if (src.compare(p, 14, "    steps += 1") == 0) { updateLine = l; break; }
                if (src[p] == '\n') ++l;
            }
        }
        CHECK(updateLine > 0);
        dbg.SetBreakpoint(sc->DebugFile(), updateLine, true);
        scene.Update(0.1f);
        CHECK(stops == 1);
        CHECK(line == updateLine);
        CHECK(fn == "on_update");
        CHECK(localsText.find("dt=0.1") != std::string::npos);
        CHECK(watch == "300");   // steps is still 30: the stop is before the statement
        dbg.onStop = nullptr;
        if (vm) CHECK_NEAR(vm->GetGlobal("steps").AsFloat(), 31.0f, 1e-6f);   // and the frame went on
    }

    // ---- 3. Hot reload: a new version keeps steps, the static, the counter object and the listener ----
    {
        std::string v2 = kMover;
        const std::string from = "Okay.Transform.move_by(vec3(speed * dt, 0, 0))";
        v2.replace(v2.find(from), from.size(), "Okay.Transform.move_by(vec3(speed * dt * 10, 0, 0))");   // ten times faster
        HotReloadResult r;
        CHECK(sc->HotSwap(v2, &r));
        auto kept = [&](const std::string& n) { return std::find(r.kept.begin(), r.kept.end(), n) != r.kept.end(); };
        CHECK(kept("steps"));
        CHECK(kept("static made") || kept("made"));   // a static is listed with the globals when its value carries over by name
        if (!kept("static made") && !kept("made")) { std::printf("  kept:"); for (const auto& k : r.kept) std::printf(" [%s]", k.c_str()); std::printf("\n"); }
        CHECK(kept("Milestone += OnMilestone"));
        const float x0 = go->transform->localPosition.x;
        for (int i = 0; i < 9; ++i) scene.Update(0.1f);   // steps 32..40: the 40th raises Milestone
        CHECK_NEAR(go->transform->localPosition.x - x0, 18.0f, 1e-3f);   // 9 frames * 0.1 * 2 * 10
        IScriptVM* nvm = sc->VM();
        if (nvm) {
            CHECK_NEAR(nvm->GetGlobal("steps").AsFloat(), 40.0f, 1e-6f);
            auto visits = nvm->GetGlobal("visits");
            CHECK(visits.AsMap() && visits.AsMap()->count("m40"));   // the listener came across
        }
        // a version that does not compile keeps the running one
        HotReloadResult bad;
        CHECK(!sc->HotSwap("function on_update(dt) { steps += }", &bad));
        CHECK(!bad.error.empty());
        scene.Update(0.1f);
        if (sc->VM()) CHECK_NEAR(sc->VM()->GetGlobal("steps").AsFloat(), 41.0f, 1e-6f);
    }
    TEST_MAIN_RESULT();
}
