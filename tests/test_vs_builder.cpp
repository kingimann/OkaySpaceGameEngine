// OkayBuilder (docs/design/okaybuilder.md), Stages 0 and 1: the numbers every later count rests on, and the file safety and names
// the first rules need. Nothing here generates anything yet.
//  - One case costs: build a graph's text with the editor's model, check it (ValidateGraphText), attach it to an object and run 60
//    frames headless (PlayTest), take the scene's fingerprint (DigestScene). The times are printed for the report; the bounds are loose.
//  - The same case run twice gives the same fingerprint and the same variables, so a difference between two runs is a real difference.
//  - The score a visual script keeps and the score the ready-made parts and the HUD use: one score or two (Stage 0, 11.2).
//  - Six blocks renamed to our own words (owner decision 2): an old file still loads, runs and checks; the editor saves the new name.
//  - A shipped graph has no `#ob` editor records (export), and the records never make a graph fail the content check.
// Stage 3 (TestStage3): the built-in rules load; the one body language (IF, FN, REPEAT, labels); what the loader refuses; the
// Quick blocks the rules cover expand as before; setups; the resolver's problems in plain sentences; the generated graphs equal
// their goldens (tests/golden/okaybuilder/, OKAY_UPDATE_GOLDENS=1 rewrites them), pass the gate and really do their job in a scene.
#include "test_framework.hpp"
#include "VisualScriptModel.hpp"
#include "okay/Components/VisualScriptComponent.hpp"
#include "okay/Testing/PlayTest.hpp"
#include "okay/Testing/Regression.hpp"
#include "okay/VisualScript/VsTypes.hpp"
#include "okay/VisualScript/VsVariables.hpp"
#include "okay/VisualScript/NodeAliases.hpp"
#include "okay/VisualScript/Nodes.hpp"
#include "okay/VisualScript/QuickBlocks.hpp"
#include "okay/Components/ActionList.hpp"
#include "okay/Components/NoCode.hpp"
#include "okay/Components/UITextBind.hpp"
#include "okay/Core/BuildPipeline.hpp"
#include "okay/VisualScript/Builder/OkayBuilder.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okay/Input/Input.hpp"
#include "GameContentValidators.hpp"
#include "vs_test_helpers.hpp"
#include "VisualScriptGuide.hpp"   // kVsIntents: a rule's topic is one of the headings
#include <Okay.hpp>

#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <set>
#include <sstream>
#include <filesystem>
#include <fstream>
#include <iterator>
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
        const int move = g.add("MoveByXYZ", 760, y + 120);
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

// ---- Stage 3
namespace ob = okay::vs::builder;
const std::string kSrc = OKAY_SOURCE_DIR;
std::string ReadFile(const std::string& p) { std::ifstream i(p, std::ios::binary); return std::string((std::istreambuf_iterator<char>(i)), std::istreambuf_iterator<char>()); }
bool HasProblem(const std::vector<ob::Problem>& ps, const std::string& code, const std::string& words = "") {
    for (const ob::Problem& p : ps) if (p.code == code && (words.empty() || p.message.find(words) != std::string::npos)) return true;
    return false;
}
void Print(const std::vector<ob::Problem>& ps) { for (const ob::Problem& p : ps) std::printf("    [%s] %s (%s %s)\n", p.code.c_str(), p.message.c_str(), p.section.c_str(), p.where.c_str()); }
/// A rule's text with the usual header lines and `rest`.
std::string RuleText(const std::string& id, const std::string& rest) {
    return "okaybuilder 1 rule\nid " + id + "\nversion 1\ntitle \"T\"\nsays \"S.\"\ntopic \"Do maths\"\n" + rest;
}
bool Loads(const std::string& text, std::vector<ob::Problem>* out = nullptr) {
    ob::Rule r; std::vector<ob::Problem> ps;
    const bool ok = ob::LoadRule(text, "test", "t.okayrule", r, ps);
    if (out) *out = ps;
    return ok;
}
/// Build a setup into a fresh graph; the text, or "" with the problems printed.
std::string BuildFresh(const std::string& setup, ob::BuildResult* out = nullptr) {
    VsEditGraph g;
    ob::BuildResult r = ob::BuildSetup(g, setup);
    if (!r.ok) Print(r.problems);
    if (out) *out = r;
    return r.ok ? g.toText() : std::string();
}
/// The text equals tests/golden/okaybuilder/<name>.okayvs (OKAY_UPDATE_GOLDENS=1 writes it instead).
bool Golden(const std::string& name, const std::string& text) {
    const std::string path = kSrc + "/tests/golden/okaybuilder/" + name + ".okayvs";
    if (std::getenv("OKAY_UPDATE_GOLDENS")) { std::ofstream o(path, std::ios::binary); o << text; std::printf("  golden written: %s\n", path.c_str()); return true; }
    const std::string want = ReadFile(path);
    if (want != text) std::printf("  golden %s differs:\n--- want\n%s--- got\n%s", name.c_str(), want.c_str(), text.c_str());
    return want == text;
}
/// An object running a graph's text, in a scene with physics off (touches are delivered by hand, as the Quick block test does).
struct Stage {
    Scene scene{"OB"};
    GameObject* go = nullptr;
    VisualScriptComponent* vc = nullptr;
    explicit Stage(const std::string& text) {
        scene.physicsEnabled = false;
        go = scene.CreateGameObject("Thing");
        vc = go->AddComponent<VisualScriptComponent>();
        std::string err;
        CHECK(vc->LoadFromText(text, &err));
        if (!err.empty()) std::printf("  load: %s\n", err.c_str());
        scene.Start();
    }
    void Tick(int n) { for (int i = 0; i < n; ++i) scene.Update(0.05f); }
    float Var(const char* name) { return vs::SceneVariables(&scene)[name].AsFloat(); }
    /// An object with this tag and a box touches the graph's object.
    void TouchBy(const std::string& tag) {
        GameObject* t = scene.CreateGameObject("Toucher_" + tag);
        t->tag = tag;
        auto* box = t->AddComponent<BoxCollider3D>();
        vc->OnTriggerEnter3D(box);
    }
};

void TestStage3() {
    // ---- The built-in rules and names load, with no problem.
    for (const ob::Problem& p : ob::BuiltInProblems()) std::printf("  built-in rule problem: %s %s\n", p.where.c_str(), p.message.c_str());
    CHECK(ob::BuiltInProblems().empty());
    CHECK(ob::Rules().size() == 3);
    for (const char* id : {"okay.core/score.keep", "okay.core/move.keys", "okay.core/pickup.score"}) CHECK(ob::FindRule(id) != nullptr);
    CHECK(ob::CapabilityNames().count("score.total") == 1);
    for (const auto& kv : ob::Rules()) {
        bool topic = false;
        for (int i = 0; i < okay::editor::vsed::kVsIntentCount; ++i) if (kv.second.topic == okay::editor::vsed::kVsIntents[i]) topic = true;
        CHECK(topic);
        CHECK(!kv.second.scenarios.empty());   // every rule carries a scenario (run by the harness, Stage 5)
    }
    // Labels became numbers once, at load: "D add Amount {v:points}" is "D add 0 {v:points}".
    CHECK(ob::FindRule("okay.core/pickup.score")->body.find("D add 0 {v:points}") != std::string::npos);
    CHECK(ob::FindRule("okay.core/move.keys")->body.find("W t 0 f 0") != std::string::npos);
    CHECK(ob::FindRule("okay.core/pickup.score")->footprintSlots.count("score.total") == 1);
    CHECK(ob::FindRule("okay.core/move.keys")->movesObject);

    // ---- The one body language.
    {
        ob::BodyValues v;
        v.answers = {{"who", "tag"}, {"tag", "Hero Two"}, {"n", "3"}, {"pts", "-2"}};
        std::vector<ob::BodyOp> ops;
        std::string err;
        CHECK(ob::ExpandBody("IF who==tag\nN a OnTagEnter {tag}\nELSE\nN a OnOverlapBegin\nEND\nN b AddSceneVar s\nD b 0 {v:pts}\nX a 0 b\n", v, ops, &err));
        CHECK(ops.size() == 4 && ops[0].b == "OnTagEnter" && ops[0].rest == "\"Hero Two\"" && ops[2].rest == "-2");
        v.answers["who"] = "anything"; ops.clear();
        CHECK(ob::ExpandBody("IF who==tag\nN a OnTagEnter {tag}\nELSE\nN a OnOverlapBegin\nEND\n", v, ops, &err) && ops.size() == 1 && ops[0].b == "OnOverlapBegin");
        // Conditions: numbers, and / or, has, object has.
        v.has = {"score.total"}; v.objectParts = {"Trigger"};
        CHECK(ob::EvalCondition("n > 2 and n <= 3", v) && !ob::EvalCondition("n > 3", v) && ob::EvalCondition("n > 3 or who==anything", v));
        CHECK(ob::EvalCondition("has score.total", v) && !ob::EvalCondition("has tag.player", v) && ob::EvalCondition("object has Trigger", v));
        err.clear(); CHECK(!ob::EvalCondition("nope==1", v, &err) && err.find("nope") != std::string::npos);
        // Not well formed: each says its line.
        struct Bad { const char* body; const char* words; };
        for (const Bad& b : {Bad{"IF n>1\nIF n>2\nEND\nEND\n", "line 2: IF inside IF"}, Bad{"IF n>1\nN a OnStart\n", "line 1: IF with no END"},
                             Bad{"ELSE\n", "line 1: ELSE with no IF"}, Bad{"ENDFN\n", "ENDFN with no FN"}, Bad{"FN F()\n", "FN with no ENDFN"},
                             Bad{"N a\n", "line 1: N needs"}, Bad{"Q a b\n", "is not a body line"}, Bad{"REPEAT n AS x\nN a OnStart\n", "REPEAT with no ENDREPEAT"},
                             Bad{"REPEAT n AS x\nREPEAT n AS y\nENDREPEAT\nENDREPEAT\n", "REPEAT inside REPEAT"}, Bad{"REPEAT gone AS x\nENDREPEAT\n", "not a question"}}) {
            ops.clear(); err.clear();
            const bool ok = ob::ExpandBody(b.body, v, ops, &err);
            CHECK(!ok && err.find(b.words) != std::string::npos);
            if (ok || err.find(b.words) == std::string::npos) std::printf("  body '%s' gave '%s'\n", b.body, err.c_str());
        }
        // REPEAT: numbered locals, @prev left out in the first pass, @first / @last after; an empty list makes nothing.
        v.answers["pts"] = "4; 5 ;6";
        ops.clear(); err.clear();
        CHECK(ob::ExpandBody("N s OnStart\nREPEAT pts AS p\nN c Print {q:p}\nD c 1 {p.n}\nX c@prev 0 c\nENDREPEAT\nX s 0 c@first\nX c@last 0 s\n", v, ops, &err));
        std::string flat;
        for (const ob::BodyOp& o : ops) flat += std::string(1, o.kind) + " " + o.a + " " + o.b + " " + o.c + " " + o.rest + "\n";
        CHECK(flat == "N s OnStart  \nN c_1 Print  \"4\"\nD c_1 1  1\nN c_2 Print  \"5\"\nD c_2 1  2\nX c_1 0 c_2 \nN c_3 Print  \"6\"\nD c_3 1  3\nX c_2 0 c_3 \nX s 0 c_1 \nX c_3 0 s \n");
        if (flat.find("c_3") == std::string::npos) std::printf("%s", flat.c_str());
        v.answers["pts"] = ""; ops.clear();
        CHECK(ob::ExpandBody("N s OnStart\nREPEAT pts AS p\nN c Print\nENDREPEAT\nX s 0 c@first\n", v, ops, &err) && ops.size() == 1);
        v.answers["pts"] = std::string(65 * 2, ';').replace(0, 1, "x"); ops.clear();
        std::string many; for (int i = 0; i < 65; ++i) many += "1;";
        v.answers["pts"] = many; err.clear();
        CHECK(!ob::ExpandBody("REPEAT pts AS p\nN c Print\nENDREPEAT\n", v, ops, &err) && err.find("more than 64") != std::string::npos);
        // FN: the function's lines are marked with it.
        ops.clear(); err.clear();
        CHECK(ob::ExpandBody("FN Hit(amount: Number)\nN d Print\nX Hit 0 d\nENDFN\nN s OnStart\n", v, ops, &err));
        CHECK(ops.size() == 5 && ops[0].kind == 'F' && ops[0].a == "Hit" && ops[1].fn == "Hit" && ops[3].kind == 'f' && ops[4].fn.empty());
        // The old numbered placeholders still work, and named ones read answers.
        ob::BodyValues q; q.fields = {"wasd", "7", "#ff0000", "1, 2,3"}; q.answers = {{"keys", "both"}};
        const std::string filled = ob::FillPlaceholders("{kr1:0} {kr2:keys} {v1} {q1} {r2} {vp3.1} {p3.2} {v:keys}", q);
        CHECK(filled == "d d 7 \"7\" 1.000 2 3 \"both\"");   // both: the second key of a direction is the W A S D one
        if (filled != "d d 7 \"7\" 1.000 2 3 \"both\"") std::printf("  filled: %s\n", filled.c_str());
    }

    // ---- What the loader refuses (each with the file and line).
    {
        std::vector<ob::Problem> ps;
        CHECK(Loads(RuleText("test/fine", "ask n Number 1 \"How many?\" min 0 max 9\ngraph\nN s OnStart\nN p Print\nD p Text {q:n}\nX s 0 p\nend\n"), &ps));
        Print(ps);
        struct Bad { std::string text; const char* words; };
        const std::vector<Bad> bad = {
            {"okaybuilder 1 setup\n", "first line"},
            {RuleText("other/x", ""), "must have an id starting 'test/'"},
            {RuleText("test/x", "graph\nN s OnStart\nN r RunSnippet\nend\n"), "cannot be used in a rule"},
            {RuleText("test/x", "graph\nN s OnStart\nN q QbAddToScore\nend\n"), "cannot be used in a rule"},
            {RuleText("test/x", "graph\nN s Nope\nend\n"), "no block called 'Nope'"},
            {RuleText("test/x", "graph\nN s OnStart\nN v SetSceneVar score\nX s 0 v\nend\n"), "must name a variable the rule declares"},
            {RuleText("test/x", "graph\nN s OnStart\nN e SendEvent Boom\nend\n"), "must name an event"},
            {RuleText("test/x", "graph\nN s OnStart\nN m MoveByXYZ\nX s 0 m\nend\n"), "claims moves:position"},
            {RuleText("test/x", "requires no.such\n"), "not in the capability names"},
            {RuleText("test/x", "graph\nN s OnStart\nN p Print\nD p Nope 1\nend\n"), "'Nope' is not a input of Print"},
            {RuleText("test/x", "graph\nN s OnStart\nN p Print\nX s Later p\nend\n"), "is not a flow exit of OnStart"},
            {RuleText("test/x", "ask n Number 1 \"?\"\ngraph\nN p Print {0}\nend\n"), "{0} is not an answer of this rule"},
            {RuleText("test/x", "graph\nN p Print {gone}\nend\n"), "{gone} is not an answer"},
            {RuleText("test/x", "ask n Number 1 \"?\"\ngraph\nIF m==1\nN p Print\nEND\nend\n"), "reads 'm'"},
            {RuleText("test/x", "ask n Number 50 \"?\" max 9\n"), "the default does not fit"},
            {RuleText("test/x", "ask v1 Number 1 \"?\"\n"), "is not a question name"},
            {RuleText("test/x", "ask n Shape 1 \"?\"\n"), "not a question kind"},
            {RuleText("test/x", "part Wings\n"), "not a part"},
            {RuleText("test/x", "graph\n!Value N p Print\nend\n"), "cannot start with !"},
            {RuleText("test/x", "ask c Choice a \"?\" choices \"A~a|B~b\"\ngraph\nIF c==b\nN p Print\nEND\nIF c==b\nIF c==a\nEND\nend\n"), "IF inside IF"},
            {RuleText("test/x", "graph\nN s OnStart\n"), "graph with no end"},
            {RuleText("test/x", "frobnicate\n"), "not a rule line"},
            {RuleText("test/x", std::string(70 * 1024, '#')), "larger than 64 KB"},
            {RuleText("test/x", std::string(2100, '\n')), "more than 2000 lines"},
        };
        for (const Bad& b : bad) {
            ps.clear();
            const bool ok = Loads(b.text, &ps);
            const bool said = HasProblem(ps, "rule.load", b.words);
            CHECK(!ok && said);
            if (ok || !said) { std::printf("  expected '%s':\n", b.words); Print(ps); }
        }
        // An error inside an IF branch the defaults do not take is still found: every choice is tried at load.
        ps.clear();
        CHECK(!Loads(RuleText("test/x", "ask c Choice a \"?\" choices \"A~a|B~b\"\ngraph\nN s OnStart\nIF c==b\nREPEAT c AS q\nEND\nend\n"), &ps));
        // Registering: a second rule with the same id is refused.
        std::vector<ob::Problem> rp;
        CHECK(!ob::RegisterRuleText(ReadFile(kSrc + "/engine/src/VisualScript/Builder/rules/okay.core/score.keep.okayrule"), "okay.core", "again", &rp));
        CHECK(HasProblem(rp, "rule.load", "already a rule"));
        CHECK(ob::RegisterRuleText(ReadFile(kSrc + "/tests/builder/count.points.okayrule"), "test", "count.points.okayrule", &rp));
        Print(rp);
    }

    // ---- Quick blocks the rules cover: one body per behaviour. Move With Keys expands to exactly the text its own body gave.
    {
        const std::string oldMove =
            "N u OnUpdate\nE OnUpdate u\n"
            "N ra Key {kr1:0} exact\nN rb Key {kr2:0} exact\nN ro Or\nW ro 0 ra 0\nW ro 1 rb 0\n"
            "N la Key {kl1:0} exact\nN lb Key {kl2:0} exact\nN lo Or\nW lo 0 la 0\nW lo 1 lb 0\n"
            "N c Sub\nW c 0 ro 0\nW c 1 lo 0\nN d Mul\nD d 1 {v1}\nW d 0 c 0\nN e FrameTime\nN f Mul\nW f 0 d 0\nW f 1 e 0\n"
            "N ua Key {ku1:0} exact\nN ub Key {ku2:0} exact\nN uo Or\nW uo 0 ua 0\nW uo 1 ub 0\n"
            "N da Key {kd1:0} exact\nN db Key {kd2:0} exact\nN do Or\nW do 0 da 0\nW do 1 db 0\n"
            "N i Sub\nW i 0 uo 0\nW i 1 do 0\nN j Mul\nD j 1 {v1}\nW j 0 i 0\nN k Mul\nW k 0 j 0\nW k 1 e 0\n"
            "N t MoveByXYZ\nW t 0 f 0\nW t 1 k 0\nD t 2 0\nX u 0 t\nIN u\n";
        const vs::QuickBlock* mk = vs::FindQuickBlock("QbMoveWithKeys");
        CHECK(mk && mk->rule && std::string(mk->rule) == "okay.core/move.keys" && std::string(mk->body).empty());
        for (const char* keys : {"arrows", "wasd", "both"}) {
            std::unordered_map<std::string, int> names;
            std::string want;
            vs::qb_detail::Emit(oldMove, std::vector<std::string>{keys, "6"}, "", 1000000, names, want);
            const std::string got = vs::ExpandQuickBlocks(std::string("node 1 QbMoveWithKeys\ndefault 1 0 ") + keys + "\ndefault 1 1 6\n");
            CHECK(got == want);
            if (got != want) std::printf("--- want\n%s--- got\n%s", want.c_str(), got.c_str());
        }
        const vs::QuickBlock* co = vs::FindQuickBlock("QbCollectOnTouch");
        CHECK(co && co->rule && std::string(co->rule) == "okay.core/pickup.score");
        const std::string coin = vs::ExpandQuickBlocks("node 1 QbCollectOnTouch\ndefault 1 0 3\n");
        CHECK(coin.find("AddSceneVar score") != std::string::npos && coin.find("default 1000002 0 3") != std::string::npos);
        CHECK(coin.find("PlaySound") != std::string::npos && coin.find("SetOn self") != std::string::npos && coin.find("entry OnOverlapBegin") != std::string::npos);
        // And it still does its job: 3 points, hidden.
        Stage st("node 1 QbCollectOnTouch\ndefault 1 0 3\n");
        st.vc->OnTriggerEnter3D(nullptr);
        CHECK(st.Var("score") == 3.0f && !st.go->active);
    }

    // ---- Setups.
    {
        ob::Setup s; std::vector<ob::Problem> ps;
        CHECK(ob::ParseSetup("okaybuilder 1 setup\nuse coin okay.core/pickup.score 1\nset coin points 5\nset coin who \"tag\"\n# a note\nuse go okay.core/move.keys\n", s, ps));
        CHECK(s.uses.size() == 2 && s.uses[0].answers["points"] == "5" && s.uses[0].version == 1 && s.uses[1].version == 0);
        const std::string text = ob::SetupText(s);
        CHECK(text == "okaybuilder 1 setup\nuse coin okay.core/pickup.score 1\nset coin points 5\nset coin who tag\nuse go okay.core/move.keys\n");
        ob::Setup again; CHECK(ob::ParseSetup(text, again, ps) && ob::SetupText(again) == text);
        for (const char* bad : {"okaybuilder 1 rule\n", "okaybuilder 1 setup\nset x a 1\n", "okaybuilder 1 setup\nuse a okay.core/x\nuse a okay.core/y\n",
                                "okaybuilder 1 setup\nuse 1a okay.core/x\n", "okaybuilder 1 setup\nfly away\n"}) {
            ps.clear(); CHECK(!ob::ParseSetup(bad, s, ps) && HasProblem(ps, "setup.read"));
        }
        std::string big = "okaybuilder 1 setup\n";
        for (int i = 0; i < 70; ++i) big += "use u" + std::to_string(i) + " okay.core/move.keys\n";
        ps.clear(); CHECK(!ob::ParseSetup(big, s, ps) && HasProblem(ps, "setup.read", "more than 64"));
    }

    // ---- The resolver: auto-added providers, answers, hidden questions, parts, and problems in plain sentences.
    {
        auto plan = [](const std::string& text, const std::set<std::string>& parts = {}) {
            ob::Setup s; std::vector<ob::Problem> ps;
            ob::ParseSetup(text, s, ps);
            return ob::Resolve(s, parts);
        };
        const ob::Plan p = plan("okaybuilder 1 setup\nuse coin okay.core/pickup.score\nset coin points 2\n");
        CHECK(p.ok() && p.sections.size() == 2);
        CHECK(p.sections[0].rule->id == "okay.core/score.keep" && p.sections[0].label == "auto:okay.core/score.keep" && p.sections[0].addedFor == "coin");
        CHECK(p.sections[1].answers.count("tag") == 0 && p.sections[1].answers.at("points") == "2" && p.sections[1].answers.at("sound") == "yes");
        CHECK((p.parts == std::vector<std::string>{"Audio", "Trigger"}));
        CHECK(p.slotProvider.at("score.total") == "auto:okay.core/score.keep");
        // A tag question shows only for "only things with a tag", and a quiet coin needs no Audio.
        const ob::Plan t = plan("okaybuilder 1 setup\nuse coin okay.core/pickup.score\nset coin who tag\nset coin sound no\n");
        CHECK(t.ok() && t.sections[1].answers.at("tag") == "Player" && (t.parts == std::vector<std::string>{"Trigger"}));
        // The same setup in another order gives the same plan order (never click order).
        const ob::Plan a = plan("okaybuilder 1 setup\nuse m okay.core/move.keys\nuse k okay.core/score.keep\n");
        const ob::Plan b = plan("okaybuilder 1 setup\nuse k okay.core/score.keep\nuse m okay.core/move.keys\n");
        CHECK(a.ok() && b.ok() && a.sections.size() == 2 && a.sections[0].rule->id == b.sections[0].rule->id && a.sections[1].rule->id == b.sections[1].rule->id);
        // Problems.
        struct Case { std::string setup; const char* code; const char* words; };
        const std::vector<Case> cases = {
            {"use a okay.core/move.keys\nuse b okay.core/move.keys\n", "claims.clash", "Moving this object is already used by 'Move with keys'"},
            {"use a okay.core/move.keys\nuse b okay.core/move.keys\nset b keys wasd\n", "claims.clash", "Moving this object"},
            {"use a okay.core/score.keep\nuse b okay.core/score.keep\n", "slot.twice", "both give Score"},
            {"use a okay.core/nope\n", "rule.unknown", "no rule 'okay.core/nope'"},
            {"use a okay.core/pickup.score\nset a points 5000\n", "answer.kind", "between 0 and 1000"},
            {"use a okay.core/pickup.score\nset a points lots\n", "answer.kind", "needs a number"},
            {"use a okay.core/pickup.score\nset a who everyone\n", "answer.kind", "not one of the choices"},
            {"use a okay.core/pickup.score\nset a colour red\n", "answer.unknown", "no question 'colour'"},
            {"use a okay.core/move.keys\nset a keys own\nset a right space\nset a left space\n", "", ""},
            {"use a okay.core/pickup.score 9\n", "rule.version", "version 9"},
        };
        for (const Case& c : cases) {
            const ob::Plan q = plan("okaybuilder 1 setup\n" + c.setup);
            const bool hit = c.code[0] ? HasProblem(q.problems, c.code, c.words) : q.ok();
            CHECK(hit);
            if (!hit) { std::printf("  setup:\n%s  expected [%s] %s, got:\n", c.setup.c_str(), c.code, c.words); Print(q.problems); }
        }
        // Two different keys of one's own for left and right, and "W A S D" with arrows claimed elsewhere: no clash in keys alone.
        const ob::Plan own = plan("okaybuilder 1 setup\nuse a okay.core/move.keys\nset a keys own\nset a right l\nset a left j\nset a axes lr\n");
        CHECK(own.ok() && (own.sections[0].claims == std::vector<std::string>{"moves:position", "key:l", "key:j"}));
    }

    // ---- Building: goldens, the gate, records, and the person's own blocks left alone.
    const char* kScore = "okaybuilder 1 setup\nuse score okay.core/score.keep\nset score start 5\n";
    const char* kMove = "okaybuilder 1 setup\nuse walk okay.core/move.keys\n";
    const char* kMoveLr = "okaybuilder 1 setup\nuse walk okay.core/move.keys\nset walk keys wasd\nset walk axes lr\nset walk speed 3\n";
    const char* kMoveOwn = "okaybuilder 1 setup\nuse walk okay.core/move.keys\nset walk keys own\nset walk right l\nset walk left j\nset walk up i\nset walk down k\n";
    const char* kCoin = "okaybuilder 1 setup\nuse coin okay.core/pickup.score\nset coin points 2\n";
    const char* kTwo = "okaybuilder 1 setup\nuse a okay.core/pickup.score\nset a who tag\nset a tag A\nset a points 1\nset a sound no\n"
                       "use b okay.core/pickup.score\nset b who tag\nset b tag B\nset b points 10\nset b sound no\n";
    const char* kAll = "okaybuilder 1 setup\nuse coin okay.core/pickup.score\nset coin points 3\nuse walk okay.core/move.keys\nuse score okay.core/score.keep\nset score start 1\n";
    {
        struct G { const char* name; const char* setup; };
        const auto t0 = Clock::now();
        int built = 0;
        for (const G& g : {G{"score_keep", kScore}, G{"move_keys", kMove}, G{"move_keys_wasd_lr", kMoveLr}, G{"move_keys_own", kMoveOwn},
                           G{"pickup_score", kCoin}, G{"two_pickups", kTwo}, G{"all_three", kAll}}) {
            ob::BuildResult r;
            const std::string text = BuildFresh(g.setup, &r);
            CHECK(r.ok && !text.empty());
            CHECK(Golden(g.name, text));
            ++built;
            // What the gate demands of a fresh build: the game reads it, no problem at all, and it survives save / load / save.
            std::string err;
            CHECK(vs::NodeGraph::Parse(text, &err) != nullptr);
            const auto issues = vs::ValidateGraphText(text);
            CHECK(issues.empty());
            for (const auto& i : issues) std::printf("  %s: #%d %s %s\n", g.name, i.node, i.code.c_str(), i.message.c_str());
            VsEditGraph h; h.fromText(text); CHECK(h.toText() == text);
            // Records: the first line, one section line per section, and export strips them.
            CHECK(text.find("#ob 1 ids ") != std::string::npos);
            CHECK(vs::StripEditorRecords(text).find("#ob") == std::string::npos);
            okaycontent::Entry en; en.path = std::string(g.name) + ".okayvs";
            const std::string tmp = (std::filesystem::temp_directory_path() / (std::string("okb_") + g.name + ".okayvs")).string();
            { std::ofstream o(tmp, std::ios::binary); o << text; }
            // (A graph with no block at all, as Keep a score alone makes, is refused by the content check: "the graph has no nodes".)
            const auto said = okaycontent::ValidateContentFile(en, tmp);
            CHECK(said.empty() || (std::string(g.name) == "score_keep" && said == "the graph has no nodes"));
            if (!said.empty()) std::printf("  content check on %s: %s\n", g.name, said.c_str());
            std::filesystem::remove(tmp);
        }
        std::printf("  OkayBuilder: %d setups resolved, built, gated and compared in %.1f ms\n", built, Ms(t0, Clock::now()));
        // Sections are numbered from the graph's record and never given twice; two builds into one graph stack in lanes.
        VsEditGraph g;
        CHECK(ob::BuildSetup(g, kScore).ok);
        const ob::BuildResult second = ob::BuildSetup(g, kMove);
        CHECK(second.ok && second.sections.size() == 1 && second.sections[0].id == "s2");
        VsEditGraph re; re.fromText(g.toText());
        CHECK(re.nextSection == 3);
        CHECK(g.comments.size() == 1 && second.sections[0].blocks.size() == 21);
        float firstBottom = -1e9f;
        for (const auto& n : g.nodes) firstBottom = std::max(firstBottom, n.y);
        CHECK(g.comments[0].y >= 40.0f);
        // The person's own blocks: kept, not moved; an unfinished one of theirs does not stop a build.
        VsEditGraph mine;
        const int start = mine.add("OnStart", 100, 100), loose = mine.add("Branch", 400, 100);
        mine.linkExec(start, 0, loose);
        mine.add("Print", 700, 300);
        const std::string mineBefore = mine.toText();
        CHECK(!vs::ValidateGraphText(mineBefore).empty());   // the Branch has no condition, the Print is never reached
        const ob::BuildResult onMine = ob::BuildSetup(mine, kCoin);
        CHECK(onMine.ok);
        Print(onMine.problems);
        CHECK(mine.find(start) && mine.find(start)->x == 100 && mine.find(loose) && mine.find(loose)->type == "Branch");
        for (const ob::BuiltSection& s : onMine.sections) for (int id : s.blocks) CHECK(mine.find(id)->y > 300.0f);   // below the person's blocks
        CHECK(mine.nodes[0].id == start && mine.nodes[1].id == loose);   // their blocks keep their place
        // A setup with a problem changes nothing.
        VsEditGraph same; same.fromText(mineBefore);
        const ob::BuildResult refused = ob::BuildSetup(same, "okaybuilder 1 setup\nuse a okay.core/move.keys\nuse b okay.core/move.keys\n");
        CHECK(!refused.ok && HasProblem(refused.problems, "claims.clash") && same.toText() == mineBefore);
        // The person's own variable called score: the same type and scope is adopted (its start value kept), another type is refused.
        VsEditGraph hand; hand.declare("score", "Number", "scene"); hand.setVarDefault(0, "42");
        const ob::BuildResult adopt = ob::BuildSetup(hand, kCoin);
        CHECK(adopt.ok && hand.vars.size() == 1 && hand.vars[0].value == "42" && hand.toText().find(" adopted") != std::string::npos);
        VsEditGraph clash; clash.declare("score", "Text", "scene");
        const std::string clashBefore = clash.toText();
        const ob::BuildResult refusedVar = ob::BuildSetup(clash, kCoin);
        CHECK(!refusedVar.ok && HasProblem(refusedVar.problems, "write.var.clash") && clash.toText() == clashBefore);
    }

    // ---- The editor's load-time upgrade (an old Show / Hide node becomes the Quick block) leaves a block OkayBuilder made alone:
    // the gate's save / load / save found it turning the coin's Switch On Or Off into a Quick block.
    {
        VsEditGraph g;
        CHECK(ob::BuildSetup(g, kCoin).ok);
        const int hand = g.add("SetOn", 0, 900); g.find(hand)->arg = "self"; g.find(hand)->pinDefault[0] = "0";
        VsEditGraph re; re.fromText(g.toText());
        int ownSetOn = 0;
        for (const auto& n : re.nodes) if (n.type == "SetOn") ++ownSetOn;
        CHECK(ownSetOn == 1 && re.find(hand) && re.find(hand)->type == "QbShowHide");
    }

    // ---- The gate refuses a build whose own blocks have a problem: REPEAT over an empty list leaves On Start with nothing to do.
    {
        VsEditGraph g;
        const ob::BuildResult r = ob::BuildSetup(g, "okaybuilder 1 setup\nuse c test/count.points\nset c amounts \"\"\n");
        CHECK(!r.ok && HasProblem(r.problems, "gate.problem", "event.empty") && g.nodes.empty());
        if (r.ok || !HasProblem(r.problems, "gate.problem")) Print(r.problems);
    }

    // ---- FN and REPEAT: a graph function with a unique name, called once per item; built twice into one graph.
    {
        VsEditGraph g;
        CHECK(ob::BuildSetup(g, "okaybuilder 1 setup\nuse c test/count.points\n").ok);
        const ob::BuildResult two = ob::BuildSetup(g, "okaybuilder 1 setup\nuse c test/count.points\nset c amounts \"10;20\"\n");
        CHECK(two.ok);
        Print(two.problems);
        int starts = 0, calls = 0, calls2 = 0;
        for (const auto& n : g.nodes) {
            if (n.type == "FunctionStart") ++starts;
            if (n.type == "CallFunction" && n.arg == "AddUp") ++calls;
            if (n.type == "CallFunction" && n.arg == "AddUp2") ++calls2;
        }
        CHECK(starts == 2 && calls == 3 && calls2 == 2);
        bool sig2 = false;
        for (const auto& n : g.nodes) if (n.type == "FunctionStart" && n.arg == "AddUp2(amount: Number)") sig2 = true;
        CHECK(sig2);
        CHECK(g.vars.size() == 2 && g.vars[0].name == "counted_total" && g.vars[1].name == "counted_total_2");
        const std::string text = g.toText();
        CHECK(Golden("count_points_twice", text));
        CHECK(vs::ValidateGraphText(text).empty());
        Stage st(text);
        st.Tick(2);
        CHECK(st.Var("counted_total") == 6.0f && st.Var("counted_total_2") == 30.0f);
    }

    // ---- The generated graphs do their job in a scene.
    {
        Stage st(BuildFresh(kScore));
        st.Tick(2);
        CHECK(st.Var("score") == 5.0f);
    }
    for (const char* setup : {kMove, kMoveOwn}) {   // hold right: moves right only; nothing held: stays
        Stage st(BuildFresh(setup));
        const bool own = setup == kMoveOwn;
        okaytest::Keys({});
        st.Tick(2);
        CHECK(st.go->transform->localPosition.x == 0.0f);
        okaytest::Keys({own ? 'l' : okay::Input::KeyFromName("right")});
        st.Tick(5);
        CHECK(st.go->transform->localPosition.x > 1.0f && std::fabs(st.go->transform->localPosition.y) < 1e-4f);
        okaytest::Keys({own ? 'i' : okay::Input::KeyFromName("up")});
        st.Tick(5);
        CHECK(st.go->transform->localPosition.y > 1.0f);
        okaytest::Keys({});
    }
    {   // left and right only: up does nothing; W A S D: d moves right
        Stage st(BuildFresh(kMoveLr));
        okaytest::Keys({'w'}); st.Tick(5);
        CHECK(st.go->transform->localPosition.y == 0.0f && st.go->transform->localPosition.x == 0.0f);
        okaytest::Keys({'d'}); st.Tick(5);
        CHECK(st.go->transform->localPosition.x > 0.5f);
        okaytest::Keys({});
    }
    {   // the coin: 2 points, hidden; the score kept by the auto-added rule
        Stage st(BuildFresh(kCoin));
        st.vc->OnTriggerEnter3D(nullptr);
        CHECK(st.Var("score") == 2.0f && !st.go->active);
    }
    {   // two pickups with different tags on one object: each adds to the one score
        Stage st(BuildFresh(kTwo));
        st.TouchBy("B");
        CHECK(st.Var("score") == 10.0f && !st.go->active);
        st.go->active = true;
        st.TouchBy("A");
        CHECK(st.Var("score") == 11.0f);
        st.TouchBy("C");
        CHECK(st.Var("score") == 11.0f);
    }
    {   // all three together: start at 1, the coin adds 3, the arrows move
        Stage st(BuildFresh(kAll));
        st.Tick(1);
        CHECK(st.Var("score") == 1.0f);
        okaytest::Keys({okay::Input::KeyFromName("right")}); st.Tick(3); okaytest::Keys({});
        CHECK(st.go->transform->localPosition.x > 0.5f);
        st.vc->OnTriggerEnter3D(nullptr);
        CHECK(st.Var("score") == 4.0f);
    }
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

    // ---- Stage 0: is the score a visual script keeps the score the ready-made parts and the HUD use? ----
    // A visual script's score blocks (Add To Score, Get Score) keep the scene variable "score". The ready-made Collectible
    // (NoCode.hpp) and the HUD text `Score: {score}` (UITextBind) use the Action List variable "score". Written first expecting one
    // shared score; it failed (both directions), so the answer is "two scores" and it is recorded here as a known gap that this
    // check keeps true until someone joins them (design note 11.2). OkayBuilder's own rules keep their score in a scene variable.
    {
        constexpr bool kOneScore = false;   // known gap, docs/design/okaybuilder.md 11.2: flip it in the change that joins them
        ActionList::ResetVars();
        testing::PlayTest play;
        GameObject* keeper = play.scene().CreateGameObject("Keeper");
        auto* vsc = keeper->AddComponent<VisualScriptComponent>();
        std::string err;
        CHECK(vsc->LoadFromText("node 1 OnStart\nentry OnStart 1\nnode 2 ScoreAdd\ndefault 2 0 3\nexec 1 0 2\n", &err));
        play.RunFrames(2);
        const float sceneScore = vs::SceneVariables(&play.scene())["score"].AsFloat();
        CHECK(sceneScore == 3.0f);                                           // the script's score moved
        const bool hudSeesScript = UITextBind::Resolve("{score|0}") == "3";  // what `Score: {score}` would show
        GameObject* coin = play.scene().CreateGameObject("Coin");
        GameObject* player = play.scene().CreateGameObject("Player");
        auto* pick = coin->AddComponent<Collectible>();
        pick->points = 5.0f;
        pick->Collect(player);
        const bool scriptSeesPickup = vs::SceneVariables(&play.scene())["score"].AsFloat() == 8.0f;
        CHECK(ActionList::Vars()["score"] == 5.0f);                          // the pickup's score moved
        CHECK(hudSeesScript == kOneScore);
        CHECK(scriptSeesPickup == kOneScore);
        std::printf("  one score for scripts, pickups and the HUD: %s (HUD shows the script's score: %s; script sees the pickup's: %s)\n",
                    kOneScore ? "yes" : "no, known gap", hudSeesScript ? "yes" : "no", scriptSeesPickup ? "yes" : "no");
        ActionList::ResetVars();
    }

    // ---- Stage 1: six blocks renamed to our own words (rule 19g, owner decision 2) ----
    {
        const std::pair<const char*, const char*> kRenamed[] = {
            {"OnTrigger", "OnOverlapBegin"}, {"OnTriggerStay", "OnOverlapContinue"}, {"OnTriggerExit", "OnOverlapEnd"},
            {"SetActive", "SetOn"}, {"Translate", "MoveByXYZ"}, {"DeltaTime", "FrameTime"}};
        for (const auto& r : kRenamed) {
            CHECK(vs::CanonicalNodeType(r.first) == r.second);
            CHECK(vs::CanonicalNodeType(r.second) == r.second);
            CHECK(FindDef(r.second) != nullptr);                  // the editor knows the new name
            CHECK(FindDef(r.first) == nullptr);                   // and has no second entry under the old one
            CHECK(vs::SignatureFor(r.second) != nullptr);         // the pin table knows the new name
            CHECK(vs::SignatureFor(r.first) == vs::SignatureFor(r.second));   // the old name reads the same pins
            std::string e;
            CHECK(vs::MakeNode(r.first, {}, &e) != nullptr);      // the game still builds the old name
            CHECK(vs::MakeNode(r.second, {}, &e) != nullptr);
            // The editor: adding or loading the old name gives the new one, and saving writes only the new one.
            VsEditGraph g;
            const int id = g.add(r.first, 0, 0);
            CHECK(g.find(id) && g.find(id)->type == r.second);
            VsEditGraph h;
            h.fromText(std::string("node 1 ") + r.first + "\npos 1 0 0\n");
            CHECK(!h.nodes.empty() && h.nodes[0].type == r.second);
            const std::string saved = h.toText();
            CHECK(saved.find(std::string(" ") + r.second) != std::string::npos);
            CHECK(saved.find(std::string(" ") + r.first + "\n") == std::string::npos);
        }
        // An old file: an object with a trigger area that hides itself and moves when something enters, and counts frames by
        // the frame time. It loads, runs under the new event name, and the checker says nothing new about the old names.
        const std::string oldText =
            "node 1 OnTrigger\nentry OnTrigger 1\nnode 2 Translate\ndefault 2 0 2\nnode 3 SetActive self\ndefault 3 0 false\n"
            "exec 1 0 2\nexec 2 0 3\nnode 4 OnUpdate\nentry OnUpdate 4\nnode 5 AddVar t\nnode 6 DeltaTime\nexec 4 0 5\ndata 5 0 6 0\n";
        const std::string newText = vs::StripEditorRecords(oldText);   // unchanged: no records in it
        CHECK(newText == oldText);
        int oldIssues = 0, newIssues = 0;
        for (const auto& is : vs::ValidateGraphText(oldText)) { ++oldIssues; std::printf("  old-name graph: %s\n", is.message.c_str()); }
        std::string renamed = oldText;
        for (const auto& r : kRenamed) {
            for (std::size_t at = 0; (at = renamed.find(std::string(" ") + r.first, at)) != std::string::npos; at += 1) {
                const std::size_t end = at + 1 + std::string(r.first).size();
                if (end < renamed.size() && (renamed[end] == ' ' || renamed[end] == '\n')) renamed.replace(at + 1, end - at - 1, r.second);
            }
        }
        CHECK(renamed.find("OnTrigger") == std::string::npos && renamed.find("MoveByXYZ") != std::string::npos);
        for (const auto& is : vs::ValidateGraphText(renamed)) { (void)is; ++newIssues; }
        CHECK(oldIssues == newIssues);
        testing::PlayTest play;
        GameObject* door = play.scene().CreateGameObject("Door");
        auto* vsc = door->AddComponent<VisualScriptComponent>();
        std::string err;
        CHECK(vsc->LoadFromText(oldText, &err));
        play.RunFrames(3);
        CHECK(vsc->GetVariable("t").AsFloat() > 0.0f);   // Delta Time, now Frame Time, still gives the frame's seconds
        vsc->Send("OnOverlapBegin");                     // the old `entry OnTrigger` runs under the new event name
        CHECK(door->transform->Position().x == 2.0f);    // Translate, now Move By X Y Z
        CHECK(!door->active);                            // Set Active, now Switch On Or Off
        // A saved Move Turn Or Resize block that chose "Translate" shows the current choice.
        std::map<int, std::string> fields = {{0, "Translate"}, {1, "0,1,0"}};
        CHECK(vs::QbUpgradeFields("QbMoveTurnResize", fields) && fields[0] == "MoveByXYZ");
    }

    // ---- Stage 1: a shipped graph has no editor records, and the records never fail the content check ----
    {
        VsEditGraph g;
        const int a = g.add("OnStart", 0, 0), b = g.add("Print", 200, 0), c = g.add("Print", 400, 0);
        g.find(b)->arg = "hello";
        g.linkExec(a, 0, b);
        g.removeNode(c);                       // the highest id is gone, so the editor writes its `#ob ids` record
        g.keptLines.push_back("#ob section s1 okay.core/score.keep 1 \"start=0\"");   // a record a later stage writes
        g.keptLines.push_back("# a person's note");
        const std::string marked = g.toText();
        CHECK(marked.find("#ob ids ") != std::string::npos);
        CHECK(marked.find("#ob section") != std::string::npos);
        const std::string shipped = vs::StripEditorRecords(marked);
        CHECK(shipped.find("#ob") == std::string::npos);
        CHECK(shipped.find("# a person's note") != std::string::npos);   // other comments stay
        CHECK(shipped.size() < marked.size());
        CHECK(vs::StripEditorRecords(shipped) == shipped);
        // Every other line is kept byte for byte, in order.
        std::string expect;
        for (std::size_t at = 0; at < marked.size();) {
            std::size_t e = marked.find('\n', at); e = e == std::string::npos ? marked.size() : e + 1;
            const std::string line = marked.substr(at, e - at);
            if (line.rfind("#ob ", 0) != 0) expect += line;
            at = e;
        }
        CHECK(shipped == expect);
        CHECK(vs::IsEditorRecordLine("#ob ids 7") && vs::IsEditorRecordLine("  #ob") && vs::IsEditorRecordLine("#ob\r"));
        CHECK(!vs::IsEditorRecordLine("#obvious") && !vs::IsEditorRecordLine("# ob") && !vs::IsEditorRecordLine("node 1 OnStart"));
        CHECK(vs::StripEditorRecords("node 1 OnStart\r\n#ob ids 3\r\nentry OnStart 1") == "node 1 OnStart\r\nentry OnStart 1");
        // Export: ShipFile writes the graph without records and copies anything else byte for byte, over an existing file too.
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "okay_vs_builder_ship";
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir / "out", ec);
        auto write = [](const fs::path& p, const std::string& t) { std::ofstream o(p, std::ios::binary); o << t; };
        auto read = [](const fs::path& p) { std::ifstream i(p, std::ios::binary); return std::string((std::istreambuf_iterator<char>(i)), std::istreambuf_iterator<char>()); };
        write(dir / "door.okayvs", marked);
        write(dir / "notes.txt", marked);
        write(dir / "out" / "door.okayvs", "old build");
        CHECK(buildpipe::ShipFile(dir / "door.okayvs", dir / "out" / "door.okayvs", ec) && !ec);
        CHECK(read(dir / "out" / "door.okayvs") == shipped);
        CHECK(buildpipe::ShipFile(dir / "notes.txt", dir / "out" / "notes.txt", ec) && !ec);
        CHECK(read(dir / "out" / "notes.txt") == marked);
        CHECK(!buildpipe::ShipFile(dir / "missing.okayvs", dir / "out" / "missing.okayvs", ec) && ec);
        // The content check that players and Live Updates use passes the marked graph and the shipped one alike.
        okaycontent::Entry en; en.path = "door.okayvs";
        CHECK(okaycontent::ValidateContentFile(en, (dir / "door.okayvs").string()).empty());
        CHECK(okaycontent::ValidateContentFile(en, (dir / "out" / "door.okayvs").string()).empty());
        fs::remove_all(dir, ec);
    }

    TestStage3();

    TEST_MAIN_RESULT();
}
