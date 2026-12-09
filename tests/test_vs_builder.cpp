// OkayBuilder (docs/design/okaybuilder.md), Stages 0 and 1: the numbers every later count rests on, and the file safety and names
// the first rules need. Nothing here generates anything yet.
//  - One case costs: build a graph's text with the editor's model, check it (ValidateGraphText), attach it to an object and run 60
//    frames headless (PlayTest), take the scene's fingerprint (DigestScene). The times are printed for the report; the bounds are loose.
//  - The same case run twice gives the same fingerprint and the same variables, so a difference between two runs is a real difference.
//  - The score a visual script keeps and the score the ready-made parts and the HUD use: one score or two (Stage 0, 11.2).
//  - Six blocks renamed to our own words (owner decision 2): an old file still loads, runs and checks; the editor saves the new name.
//  - A shipped graph has no `#ob` editor records (export), and the records never make a graph fail the content check.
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
#include "GameContentValidators.hpp"
#include <Okay.hpp>

#include <chrono>
#include <cstdio>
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

    TEST_MAIN_RESULT();
}
