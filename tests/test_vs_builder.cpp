// OkayBuilder (docs/design/okaybuilder.md), Stage 0: the numbers every later count rests on. Nothing here generates anything yet.
//  - One case costs: build a graph's text with the editor's model, check it (ValidateGraphText), attach it to an object and run 60
//    frames headless (PlayTest), take the scene's fingerprint (DigestScene). The times are printed for the report; the bounds are loose.
//  - The same case run twice gives the same fingerprint and the same variables, so a difference between two runs is a real difference.
#include "test_framework.hpp"
#include "VisualScriptModel.hpp"
#include "okay/Components/VisualScriptComponent.hpp"
#include "okay/Testing/PlayTest.hpp"
#include "okay/Testing/Regression.hpp"
#include "okay/VisualScript/VsTypes.hpp"
#include <Okay.hpp>

#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

using namespace okay;
using namespace okay::editor::vsed;

namespace {
using Clock = std::chrono::steady_clock;
double Ms(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); }

// The size of graph a guided choice would make: per part, On Start sets a counter to 0; Every frame adds 1 to it and, once it
// is over 30, moves the object. Nine blocks, four flow wires and three value wires a part.
std::string BuildText(int parts) {
    VsEditGraph g;
    for (int i = 0; i < parts; ++i) {
        const float y = (float)i * 320.0f;
        const std::string var = "count_" + std::to_string(i);
        const int start = g.add("OnStart", 40, y), zero = g.add("SetVar", 280, y);
        g.find(zero)->arg = var; g.find(zero)->pinDefault[0] = "0";
        g.linkExec(start, 0, zero);
        const int tick = g.add("OnUpdate", 40, y + 120), add = g.add("AddVar", 280, y + 120), br = g.add("Branch", 520, y + 120);
        const int get = g.add("GetVar", 280, y + 220), k = g.add("Const", 280, y + 280), cmp = g.add("Compare", 400, y + 220);
        const int move = g.add("Translate", 760, y + 120);
        g.find(add)->arg = var; g.find(add)->pinDefault[0] = "1";
        g.find(get)->arg = var; g.find(k)->arg = "30"; g.find(cmp)->arg = ">";
        g.find(move)->pinDefault[0] = "0.01";
        g.linkExec(tick, 0, add); g.linkExec(add, 0, br); g.linkExec(br, 0, move);
        g.linkData(cmp, 0, get, 0); g.linkData(cmp, 1, k, 0); g.linkData(br, 0, cmp, 0);
    }
    return g.toText();
}

struct Times { double build = 0, check = 0, load = 0, run = 0, digest = 0; double Total() const { return build + check + load + run + digest; } };
struct Outcome { std::string hash, digestText, vars; float x = 0; int issues = 0; bool loaded = false; };

Outcome PlayCase(int parts, int frames, Times* times) {
    Outcome o;
    const auto t0 = Clock::now();
    const std::string text = BuildText(parts);
    const auto t1 = Clock::now();
    const std::vector<vs::VsIssue> issues = vs::ValidateGraphText(text);
    o.issues = (int)issues.size();
    const auto t2 = Clock::now();
    testing::PlayTest play;
    GameObject* go = play.scene().CreateGameObject("Thing");
    auto* comp = go->AddComponent<VisualScriptComponent>();
    std::string err;
    o.loaded = comp->LoadFromText(text, &err);
    if (!o.loaded) std::printf("  did not load: %s\n", err.c_str());
    const auto t3 = Clock::now();
    play.RunFrames(frames);
    const auto t4 = Clock::now();
    const testing::SceneDigest d = testing::DigestScene(play.scene());
    o.hash = d.HashHex(); o.digestText = d.ToText();
    const auto t5 = Clock::now();
    for (int i = 0; i < parts; ++i) o.vars += comp->GetVariable("count_" + std::to_string(i)).AsString() + ";";
    o.x = go->transform->Position().x;
    if (times) { times->build += Ms(t0, t1); times->check += Ms(t1, t2); times->load += Ms(t2, t3); times->run += Ms(t3, t4); times->digest += Ms(t4, t5); }
    return o;
}
} // namespace

int main() {
    RUN_SUITE("vs_builder");

    // ---- The case does what it says, and the checker has nothing to say about it ----
    {
        const Outcome o = PlayCase(1, 60, nullptr);
        CHECK(o.loaded);
        CHECK(o.issues == 0);
        CHECK(o.vars == "60;");     // 60 frames, 1 a frame
        CHECK(o.x > 0.0f);          // it moved once the counter passed 30
    }

    // ---- Same case twice: same fingerprint, same variables, same place ----
    for (int parts : {1, 8}) {
        const Outcome a = PlayCase(parts, 60, nullptr), b = PlayCase(parts, 60, nullptr);
        CHECK(a.hash == b.hash);
        CHECK(a.digestText == b.digestText);
        CHECK(a.vars == b.vars);
        CHECK(a.x == b.x);
        // The text is the same text too (the model writes nothing that depends on the run).
        CHECK(BuildText(parts) == BuildText(parts));
        // And the fingerprint can tell a different run apart: one frame more moves the object.
        const Outcome c = PlayCase(parts, 61, nullptr);
        CHECK(c.hash != a.hash);
        if (parts == 1) std::printf("  fingerprint of the 9-block case after 60 frames: %s (twice)\n", a.hash.c_str());
    }

    // ---- What one case costs ----
    for (int parts : {1, 8}) {
        const int rounds = 100;
        Times t;
        for (int i = 0; i < rounds; ++i) PlayCase(parts, 60, &t);
        const double per = t.Total() / rounds;
        std::printf("  one case, %d blocks, 60 frames: %.3f ms (build %.3f, check %.3f, attach %.3f, run %.3f, fingerprint %.3f); %d cases in %.0f ms\n",
                    parts * 9, per, t.build / rounds, t.check / rounds, t.load / rounds, t.run / rounds, t.digest / rounds, rounds, t.Total());
        CHECK(per < 250.0);   // loose: this is a measurement, the bound only catches a case that became a different order of size
    }

    TEST_MAIN_RESULT();
}
