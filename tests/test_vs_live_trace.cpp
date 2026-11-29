// The live run's trace from the editor to the Visual Script program (shared/VsTraceLink.hpp): the message's encode and decode, what the
// program makes of a series of messages (which blocks ran, whether the run is still coming in), the pulses on the wires (a spot travels,
// the glow fades) and the lit path taken from the trace values instead of a running graph (editor/VsDebugWatch.hpp VsLitPathBy).
#include "test_framework.hpp"
#include "test_sandbox.hpp"
#include "VisualScriptModel.hpp"
#include "VsTraceFile.hpp"

#include <cstdlib>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

using namespace okay::vstrace;
using namespace okay::editor::vsed;

int main() {
    RUN_SUITE("vs_live_trace");
    okaytest::Sandbox sandbox("vs_live_trace", OKAY_SOURCE_DIR);

    // ---- the message: encode, decode, the odd cases ----
    {
        Frame f;
        f.path = "Assets/enemy.okayvs"; f.seq = 7; f.playing = true;
        f.nodes.push_back({1, 3, {}});
        f.nodes.push_back({2, 12, {"5", "(1.00, 2.00, 3.00)"}});
        f.nodes.push_back({9, 1, {"a\tb\nc"}});   // a tab and a line break in a value would break the message: they become spaces
        const std::string text = Encode(f);
        CHECK(text.rfind("okay-vs-trace 1\n", 0) == 0);
        Frame g;
        CHECK(Decode(text, g));
        CHECK(g.path == f.path && g.seq == 7 && g.playing && g.nodes.size() == 3);
        CHECK(g.nodes[1].id == 2 && g.nodes[1].runs == 12 && g.nodes[1].out.size() == 2 && g.nodes[1].out[1] == "(1.00, 2.00, 3.00)");
        CHECK(g.nodes[2].out.size() == 1 && g.nodes[2].out[0] == "a b c");
        CHECK(Encode(g) == text);   // decoding then encoding gives the same message
        Frame stopped; stopped.path = "x.okayvs"; stopped.seq = 8;
        Frame s2;
        CHECK(Decode(Encode(stopped), s2) && !s2.playing && s2.nodes.empty());
        Frame untouched; untouched.seq = 99;
        CHECK(!Decode("something else\npath x\n", untouched) && untouched.seq == 99);   // not a trace message: nothing taken
        CHECK(!Decode("okay-vs-trace 2\npath x\n", untouched));                         // another version
        CHECK(!Decode("okay-vs-trace 1\nseq 3\n", untouched));                          // no graph named
        CHECK(Decode("okay-vs-trace 1\r\npath a.okayvs\r\nseq 4\r\nplaying 1\r\nn 5 2\r\nn x y\r\nbogus line\r\n", s2) && s2.nodes.size() == 1 && s2.seq == 4);
        Frame big; big.path = "p";
        for (int i = 0; i < 5000; ++i) big.nodes.push_back({i, 1, {std::string(200, 'v')}});
        Frame bigBack;
        CHECK(Decode(Encode(big), bigBack) && bigBack.nodes.size() == kMaxNodes && bigBack.nodes[0].out[0].size() == kMaxValueLen);   // kept small
    }

    // ---- the file link: written atomically, read when it changed ----
    {
        std::string last;
        Frame in;
        CHECK(!Receive("proj", last, in));   // no file yet
        Frame f; f.path = "a.okayvs"; f.seq = 1; f.playing = true; f.nodes.push_back({4, 2, {"1"}});
        CHECK(Send("proj", f));
        CHECK(Receive("proj", last, in) && in.seq == 1 && in.nodes.size() == 1);
        CHECK(!Receive("proj", last, in));   // unchanged: nothing new
        f.seq = 2;
        CHECK(Send("proj", f) && Receive("proj", last, in) && in.seq == 2);
        CHECK(!Send("", f) && !Receive("", last, in));   // no project: nothing
    }

    // ---- what the program makes of a series of messages ----
    {
        Tracker t;
        auto msg = [](unsigned seq, bool playing, std::vector<NodeTrace> nodes, const char* path = "g.okayvs") {
            Frame f; f.path = path; f.seq = seq; f.playing = playing; f.nodes = std::move(nodes); return f;
        };
        CHECK(!t.Fresh(0.0));
        // the first message only sets the counts: opening the program an hour into the run does not light everything
        CHECK(t.Apply(msg(1, true, {{1, 40, {}}, {2, 40, {"1"}}}), 10.0).empty());
        CHECK(t.Fresh(10.5) && t.Runs(1) == 40 && t.HasValue(2, 0) && !t.HasValue(1, 0) && !t.HasValue(3, 0));
        const auto ran = t.Apply(msg(2, true, {{1, 41, {}}, {2, 40, {"1"}}, {3, 1, {"x"}}}), 10.05);
        CHECK(ran == (std::set<int>{1, 3}));                      // block 1 ran again, block 3 ran for the first time, block 2 did not
        CHECK(t.Apply(msg(2, true, {{1, 99, {}}}), 10.06).empty());   // the same message again: ignored
        CHECK(t.Runs(1) == 41);
        CHECK(t.Apply(msg(3, true, {{1, 41, {}}, {2, 40, {"1"}}, {3, 1, {"x"}}}), 10.1).empty());   // nothing ran
        CHECK(t.Fresh(11.0) && !t.Fresh(12.5));                    // the messages stopped coming (the editor closed): stale after 2 s
        CHECK(t.Apply(msg(4, false, {}), 13.0).empty() && !t.Fresh(13.0));   // the game stopped
        CHECK(t.Apply(msg(5, true, {{1, 1, {}}}), 14.0).empty());   // a new play: it starts over, the first message only primes
        CHECK(t.Apply(msg(6, true, {{1, 2, {}}}), 14.05) == (std::set<int>{1}));
        t.Apply(msg(7, true, {{1, 9, {}}}, "other.okayvs"), 14.1);   // another graph: starts over, and says so
        CHECK(t.path == "other.okayvs" && t.Runs(1) == 9);
    }

    // ---- the pulses: a spot travels along the wire, the glow fades ----
    {
        Pulses p;
        CHECK(p.Glow(true, 0, 5.0) == 0.0f && p.Travel(true, 0, 5.0) < 0.0f);   // never lit
        p.Fire(true, 3, 5.0);
        CHECK(p.Glow(true, 3, 5.0) > 0.99f && p.Travel(true, 3, 5.0) == 0.0f);
        CHECK(p.Glow(false, 3, 5.0) == 0.0f);                                   // a value wire with the same number is another wire
        const float mid = p.Travel(true, 3, 5.0 + Pulses::kTravel * 0.5);
        CHECK(mid > 0.45f && mid < 0.55f);                                      // half way along
        CHECK(p.Travel(true, 3, 5.0 + Pulses::kTravel + 0.01) < 0.0f);          // arrived
        float last = 2.0f;
        for (double dt = 0.0; dt < Pulses::kFade; dt += 0.1) {                   // the glow only goes down
            const float g = p.Glow(true, 3, 5.0 + dt);
            CHECK(g <= last && g >= 0.0f);
            last = g;
        }
        CHECK(p.Glow(true, 3, 5.0 + Pulses::kFade * 0.5) > 0.4f && p.Glow(true, 3, 5.0 + Pulses::kFade * 0.5) < 0.6f);
        CHECK(p.Glow(true, 3, 5.0 + Pulses::kFade + 0.01) == 0.0f);             // gone
        p.Fire(true, 3, 7.0);                                                   // fired again: starts over
        CHECK(p.Glow(true, 3, 7.0) > 0.99f);
        p.Fire(false, 1, 7.0);
        p.Prune(7.0 + Pulses::kFade + 1.0);
        CHECK(p.litAt.empty());
        p.Fire(true, 0, 1.0); p.Clear();
        CHECK(p.litAt.empty());
    }

    // ---- the lit path from a trace: flow wires between blocks that ran, value wires from a block that has given a value ----
    {
        VsEditGraph g;
        const int ev = g.add("OnStart", 0, 0), set = g.add("SetVar", 200, 0), add = g.add("Add", 100, 150), c1 = g.add("Const", 0, 150), idle = g.add("Print", 400, 0);
        g.linkExec(ev, 0, set); g.linkExec(set, 0, idle);   // dup-allow: a test graph wired by hand
        g.linkData(add, 0, c1, 0); g.linkData(set, 0, add, 0);
        Tracker t;
        Frame f; f.path = "g"; f.seq = 1; f.playing = true;
        f.nodes = {{ev, 0, {}}, {set, 0, {}}};
        t.Apply(f, 1.0);
        f.seq = 2; f.nodes = {{ev, 1, {}}, {set, 1, {}}, {add, 1, {"5"}}, {c1, 1, {"2"}}};
        const std::set<int> ran = t.Apply(f, 1.05);
        CHECK(ran == (std::set<int>{ev, set, add, c1}));
        const VsLitWires lit = VsLitPathBy(g, ran, [&](int node, int pin) { return t.HasValue(node, pin); });
        CHECK(lit.exec.size() == 2 && lit.exec[0] == 1 && lit.exec[1] == 0);   // OnStart -> SetVar lit; SetVar -> Print: Print did not run
        CHECK(lit.data.size() == 2 && lit.data[0] == 1 && lit.data[1] == 1);   // the values travelled: Const -> Add, Add -> SetVar
        const VsLitWires none = VsLitPathBy(g, std::set<int>{}, [&](int, int) { return true; });
        CHECK(none.exec[0] == 0 && none.data[0] == 0);
        const VsLitWires noValue = VsLitPathBy(g, std::set<int>{set}, [&](int, int) { return false; });
        CHECK(noValue.data[1] == 0);   // a value that was never given does not light its wire
    }

    CHECK(sandbox.Verify());
    TEST_MAIN_RESULT();
}
