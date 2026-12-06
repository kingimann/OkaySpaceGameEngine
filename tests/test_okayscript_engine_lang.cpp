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

// Async in the engine (design note 74): a task moves the cube one unit every second of game time and raises an event
// when it lands; another task fails with nobody awaiting it, and its error reaches the Console with its line.
const char* kHopper = R"(
event Landed
var hops = 0
var lastLanded = 0
var landings = 0

function OnLanded(n) { lastLanded = n; landings += 1 }

async function Hop() {
    while (hops < 3) {
        await delay(1000)
        Okay.Transform.move_by(vec3(1, 0, 0))
        hops += 1
        emit Landed(hops)
    }
}

async function Boom() {
    await delay(500)
    throw "boom"
}

function on_start() {
    Landed += OnLanded
    Hop()
    Boom()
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
    // ---- 4. Async: script tasks run once a frame on the game's clock (design note 74) ----
    {
        errs.clear();
        Scene s4("Async");
        GameObject* cube = s4.CreateGameObject("Cube");
        auto* hop = cube->AddComponent<ScriptComponent>("okayscript");
        std::string e4;
        CHECK(hop->LoadSource(kHopper, &e4));
        if (!e4.empty()) std::printf("load error: %s\n", e4.c_str());
        s4.Start();
        IScriptVM* hv = hop->VM();
        CHECK(hv != nullptr);
        auto hops = [&]() { return hv ? hv->GetGlobal("hops").AsFloat() : -1.0f; };
        for (int i = 0; i < 3; ++i) s4.Update(0.25f);   // 0.75 s: the first delay(1000) has not ended
        CHECK_NEAR(hops(), 0.0f, 1e-6f);
        CHECK_NEAR(cube->transform->localPosition.x, 0.0f, 1e-6f);
        // Boom's delay(500) ended at 0.5 s: its error, awaited by nobody, is in the Console with its line
        bool boom = false;
        for (const auto& m : errs) boom = boom || (m.find("OkayScript task") != std::string::npos &&
                                                   m.find("boom") != std::string::npos && m.find("line 20") != std::string::npos);
        CHECK(boom);
        if (!boom) for (const auto& m : errs) std::printf("  error: %s\n", m.c_str());
        s4.Update(0.25f);   // 1.0 s: the first hop
        CHECK_NEAR(hops(), 1.0f, 1e-6f);
        CHECK_NEAR(cube->transform->localPosition.x, 1.0f, 1e-4f);
        if (hv) {
            CHECK_NEAR(hv->GetGlobal("lastLanded").AsFloat(), 1.0f, 1e-6f);   // the event fired when it landed
            CHECK_NEAR(hv->GetGlobal("landings").AsFloat(), 1.0f, 1e-6f);
        }
        for (int i = 0; i < 10; ++i) s4.Update(0.0f);   // paused (no game time passes): the task waits
        CHECK_NEAR(hops(), 1.0f, 1e-6f);
        for (int i = 0; i < 8; ++i) s4.Update(0.25f);   // 3.0 s: two more hops, then the loop ends
        CHECK_NEAR(hops(), 3.0f, 1e-6f);
        CHECK_NEAR(cube->transform->localPosition.x, 3.0f, 1e-4f);
        if (hv) CHECK_NEAR(hv->GetGlobal("landings").AsFloat(), 3.0f, 1e-6f);
        // A reload ends the old program's tasks: a hopper that has not landed yet is gone with it.
        errs.clear();
        GameObject* c2 = s4.CreateGameObject("Cube2");
        auto* h2 = c2->AddComponent<ScriptComponent>("okayscript");
        CHECK(h2->LoadSource(kHopper, &e4));
        s4.Update(0.25f);   // starts it: its tasks wait for 1 s
        CHECK(h2->LoadSource("var quiet = 1", &e4));
        for (int i = 0; i < 8; ++i) s4.Update(0.25f);
        CHECK_NEAR(c2->transform->localPosition.x, 0.0f, 1e-6f);
        CHECK(errs.empty());   // Boom went with the old program too: no error from it
        for (const auto& m : errs) std::printf("  error: %s\n", m.c_str());
        // An object destroyed with a task still waiting: nothing more runs and nothing breaks.
        GameObject* c3 = s4.CreateGameObject("Cube3");
        auto* h3 = c3->AddComponent<ScriptComponent>("okayscript");
        CHECK(h3->LoadSource(kHopper, &e4));
        s4.Update(0.25f);
        s4.Destroy(c3);
        s4.Update(0.25f);   // the engine's rule: an object destroyed between frames gets this frame, then is freed
        CHECK(s4.Find("Cube3") == nullptr);
        errs.clear();
        for (int i = 0; i < 8; ++i) s4.Update(0.25f);
        CHECK(errs.empty());   // nothing of its tasks runs once it is gone
        for (const auto& m : errs) std::printf("  after destroy: %s\n", m.c_str());
        // A top-level wait() for a delay would stop the frame: refused with a message that says what to write.
        std::string e5;
        GameObject* c4 = s4.CreateGameObject("Cube4");
        auto* h4 = c4->AddComponent<ScriptComponent>("okayscript");
        CHECK(!h4->LoadSource("var t = delay(100)\nt.wait()", &e5));
        CHECK(e5.find("later frame") != std::string::npos);
        if (e5.find("later frame") == std::string::npos) std::printf("  wait error: %s\n", e5.c_str());
    }
    TEST_MAIN_RESULT();
}
