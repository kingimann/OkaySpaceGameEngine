// Script live sync (shared/ScriptLiveSync.hpp, shared/ScriptLiveApply.hpp): the editor notices a script or graph saved by the Script
// Editor or Visual Script program, loads it again, keeps the last working version when the new one fails, asks before it replaces
// unsaved work, waits for the end of Play where a restart would be needed, and tells the programs when it moves or deletes a file.
#include "test_framework.hpp"
#include "ScriptLiveApply.hpp"
#include <Okay.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>

namespace fs = std::filesystem;
using namespace okay;
using namespace okay::livesync;

namespace {
void Write(const fs::path& p, const std::string& text) { std::ofstream(p, std::ios::binary | std::ios::trunc) << text; }
const char* kGoodLua = "function start() end\nfunction update(dt) end\n";
const char* kGoodLua2 = "function start() x = 2 end\nfunction update(dt) end\n";
const char* kBadLua = "function start( end end ((\n";
}

int main() {
    // A fake disk: stamps the test moves by hand.
    std::map<std::string, Stamp> disk;
    auto fake = [&](const std::string& p) { auto it = disk.find(p); return it == disk.end() ? Stamp() : it->second; };
    auto save = [&](const std::string& p, std::uintmax_t size, std::int64_t t) { Stamp s; s.exists = true; s.size = size; s.time = t; disk[p] = s; };

    RUN_SUITE("a save by another program is noticed once, after it settles");
    {
        save("A/Player.lua", 10, 100);
        save("A/Door.okayvs", 20, 100);
        Watcher w(fake);
        w.SetFiles({"A/Player.lua", "A/Door.okayvs"});
        CHECK(w.Tick(0.0).empty());
        CHECK(w.Tick(5.0).empty());                     // nothing changed
        save("A/Player.lua", 12, 105);                  // the other program saves
        CHECK(w.Tick(6.0).empty());                     // seen, but not settled yet (debounce)
        CHECK(w.Pending());
        std::vector<Change> c = w.Tick(6.5);            // the stamp stayed: reported
        CHECK(c.size() == 1);
        if (c.size() == 1) { CHECK(c[0].path == "A/Player.lua"); CHECK(c[0].kind == ChangeKind::Changed); }
        CHECK(w.Tick(7.0).empty());                     // once
        CHECK(w.Tick(20.0).empty());
        CHECK(!w.Pending());
    }
    RUN_SUITE("a save that writes in two steps is one change");
    {
        save("A/Player.lua", 10, 100);
        Watcher w(fake);
        w.SetFiles({"A/Player.lua"});
        save("A/Player.lua", 3, 101);  w.Tick(1.0);     // half written
        save("A/Player.lua", 11, 102); w.Tick(1.2);     // the rest
        CHECK(w.Tick(1.4).empty());                     // still inside the moment after the last change
        const std::vector<Change> c = w.Tick(1.8);
        CHECK(c.size() == 1);
        CHECK(w.Tick(5.0).empty());
    }
    RUN_SUITE("polling is low-rate: between polls nothing is read");
    {
        int reads = 0;
        Watcher w([&](const std::string&) { ++reads; return Stamp(); });
        w.SetFiles({"A/a.lua", "A/b.lua"});
        const int base = reads;
        for (int i = 0; i < 100; ++i) w.Tick(10.0 + i * 0.001);   // 100 frames within 0.1 s
        CHECK(reads - base <= 2);                                  // one poll at most (two files)
    }
    RUN_SUITE("own saves and kept versions are not changes; a deleted file is reported; a new file too");
    {
        save("A/Player.lua", 10, 100);
        Watcher w(fake);
        w.SetFiles({"A/Player.lua"});
        save("A/Player.lua", 14, 200);
        w.Acknowledge("A/Player.lua");                  // the editor wrote it
        CHECK(w.Tick(1.0).empty());
        CHECK(w.Tick(3.0).empty());
        disk.erase("A/Player.lua");
        w.Tick(4.0);
        const std::vector<Change> c = w.Tick(4.6);
        CHECK(c.size() == 1);
        if (c.size() == 1) CHECK(c[0].kind == ChangeKind::Removed);
        save("A/Player.lua", 10, 300);
        w.Tick(6.0);
        const std::vector<Change> d = w.Tick(6.6);
        CHECK(d.size() == 1);
        if (d.size() == 1) CHECK(d[0].kind == ChangeKind::Appeared);
        w.ForgetUnder("A");                             // the editor moved the folder: no "removed" for what it moved
        disk.erase("A/Player.lua");
        w.Tick(9.0); CHECK(w.Tick(10.0).empty());
        CHECK(w.Count() == 0);
    }
    RUN_SUITE("what to do with a change");
    {
        Situation s;
        s.kind = FileKind::Script;
        CHECK(Decide(s) == Action::ApplyNow);
        s.playing = true;
        CHECK(Decide(s) == Action::ApplyAfterPlay);     // a script's VM would start over
        s.kind = FileKind::Graph;
        CHECK(Decide(s) == Action::ApplyNow);           // a graph is swapped in while it runs
        s.unsavedInEditor = true;                       // the same graph has unsaved changes in the editor
        CHECK(Decide(s) == Action::Ask);
        CHECK(Resolve(Resolution::KeepMine, s) == Action::Notify);
        CHECK(Resolve(Resolution::UseTheirs, s) == Action::ApplyNow);
        s.kind = FileKind::Script; s.tabAsksItself = true;   // the Script Editor tab shows its own "changed on disk" bar
        CHECK(Decide(s) == Action::ApplyAfterPlay);
        s.change = ChangeKind::Removed;
        CHECK(Decide(s) == Action::Notify);
        CHECK(KindOf("x/Player.LUA") == FileKind::Script);
        CHECK(KindOf("x/g.okayvs") == FileKind::Graph);
        CHECK(KindOf("x/a.png") == FileKind::Other);
        CHECK(KindOf("x.dir/readme") == FileKind::Other);
        Waiting q;
        q.Add({"A/p.lua", ChangeKind::Changed});
        q.Add({"A/P.lua", ChangeKind::Changed});
        q.Add({"A/q.lua", ChangeKind::Changed});
#ifndef _WIN32
        CHECK(q.Size() == 3);
#endif
        CHECK(!q.Take().empty());
        CHECK(q.Empty());
    }
    RUN_SUITE("the sentences name the file and say what happens");
    {
        CHECK(AppliedMessage("A/b/Player.lua", 2, "").find("Player.lua") != std::string::npos);
        CHECK(AppliedMessage("A/b/Player.lua", 2, "").find("2 objects") != std::string::npos);
        CHECK(AppliedMessage("A/b/Player.lua", 1, "line 3: oops").find("last working version keeps running") != std::string::npos);
        CHECK(AfterPlayMessage("A/Player.lua").find("next Play") != std::string::npos);
    }

    const fs::path root = fs::temp_directory_path() / ("okay_livesync_" + std::to_string((long long)std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root / "Assets");
    const std::string lua = (root / "Assets" / "Player.lua").generic_string();
    const std::string graph = (root / "Assets" / "Door.okayvs").generic_string();

    RUN_SUITE("a failing script keeps the last good one; a fixed one replaces it; the inspector values stay");
    {
        Write(lua, kGoodLua);
        Scene scene;
        GameObject* a = scene.CreateGameObject("A");
        GameObject* b = scene.CreateGameObject("B");
        auto* sa = a->AddComponent<ScriptComponent>();
        auto* sb = b->AddComponent<ScriptComponent>();
        sa->SetLanguage("lua"); sb->SetLanguage("lua");
        CHECK(sa->LoadFile(lua)); CHECK(sb->LoadFile(lua));
        sa->fields["speed"] = "7";
        const std::string good = sa->Source();
        Write(lua, kBadLua);                              // the Script Editor program saved a script with an error
        ApplyResult r = ReloadScriptFile(scene, lua);
        CHECK(!r.ok);
        CHECK(!r.error.empty());
        CHECK(sa->Source() == good);                      // the last good text is still what is loaded
        CHECK(sb->Source() == good);
        CHECK(sa->VM() != nullptr);
        Write(lua, kGoodLua2);                            // fixed
        r = ReloadScriptFile(scene, lua);
        CHECK(r.ok);
        CHECK(r.objects == 2);
        CHECK(sa->Source() == kGoodLua2);
        CHECK(sb->Source() == kGoodLua2);
        CHECK(sa->fields["speed"] == "7");                // the value set in the Inspector is kept
        r = ReloadScriptFile(scene, lua);                 // nothing new: nothing loaded again
        CHECK(r.ok && r.unchanged == 2);
    }
    RUN_SUITE("a graph saved by the Visual Script program reaches every object that runs it; a broken one is refused");
    {
        Scene scene;
        GameObject* a = scene.CreateGameObject("A");
        auto* vc = a->AddComponent<VisualScriptComponent>();
        Write(graph, "# OkayVS\n");
        std::string err;
        const bool first = vc->LoadFromFile(graph, &err);
        CHECK(first);
        const std::string before = vc->Source();
        Write(graph, before + "# a comment added by the program\n");
        ApplyResult r = ReloadGraphFile(scene, graph);
        CHECK(r.ok);
        CHECK(r.objects == 1);
        CHECK(vc->Source() != before);
        const std::string now = vc->Source();
        Write(graph, "node 1 ??? { broken\n");
        r = ReloadGraphFile(scene, graph);
        if (!r.ok) CHECK(vc->Source() == now);            // refused: the last good graph stays
        std::vector<std::string> used;
        CollectUsedFiles(scene, used);
        CHECK(used.size() == 1);
    }
    RUN_SUITE("a change that is the editor's own save is not loaded again");
    {
        Write(lua, kGoodLua);
        Scene scene;
        auto* sa = scene.CreateGameObject("A")->AddComponent<ScriptComponent>();
        sa->SetLanguage("lua");
        CHECK(sa->LoadFile(lua));
        Write(lua, std::string(kGoodLua) + "");           // same text again, as an editor save writes it
        const ApplyResult r = ReloadScriptFile(scene, lua);
        CHECK(r.ok && r.objects == 1 && r.unchanged == 1);
    }

    RUN_SUITE("the editor tells the programs: moved and deleted files; a program that was already open ignores old news");
    {
        std::string text;
        text = AppendNotice(text, false, "P/Assets/Player.lua", "P/Assets/Hero.lua");
        text = AppendNotice(text, true, "P/Assets/Old.okayvs", "");
        const std::vector<Notice> v = ParseNotices(text);
        CHECK(v.size() == 2);
        if (v.size() == 2) {
            CHECK(v[0].seq == 1 && !v[0].removed && v[0].to == "P/Assets/Hero.lua");
            CHECK(v[1].seq == 2 && v[1].removed && v[1].from == "P/Assets/Old.okayvs");
            CHECK(Follow(v[0], "P/Assets/Player.lua") == "P/Assets/Hero.lua");
            CHECK(Follow(v[0], "P/Assets/Other.lua") == "P/Assets/Other.lua");
            CHECK(Follow(v[1], "P/Assets/Old.okayvs").empty());
            Notice folder; folder.from = "P/Assets/Scripts"; folder.to = "P/Assets/Code";
            CHECK(Follow(folder, "P/Assets/Scripts/ai/Chase.lua") == "P/Assets/Code/ai/Chase.lua");
            CHECK(Follow(folder, "P/Assets/ScriptsOld/x.lua") == "P/Assets/ScriptsOld/x.lua");   // a name that only starts the same
        }
        std::string big;
        for (int i = 0; i < 100; ++i) big = AppendNotice(big, true, "x" + std::to_string(i), "");
        CHECK(ParseNotices(big).size() == 64);
        CHECK(LastSeq(ParseNotices(big)) == 100);

        // through a real file and a program polling it
        const std::string proj = (root / "Proj").generic_string();
        fs::create_directories(root / "Proj" / ".okay");
        NoticePoller prog;
        CHECK(prog.Tick(0.0, proj).empty());                                  // no file yet
        Write(fs::path(NoticeFile(proj)), AppendNotice("", false, proj + "/Assets/a.lua", proj + "/Assets/b.lua"));
        std::vector<Notice> got = prog.Tick(5.0, proj);
        CHECK(got.size() == 1);
        CHECK(prog.Tick(6.0, proj).empty());                                  // not twice
        NoticePoller late;                                                    // a program started later: the old line is old news
        CHECK(late.Tick(0.0, proj).empty());
        CHECK(late.Tick(5.0, proj).empty());
        Write(fs::path(NoticeFile(proj)), AppendNotice([&] { std::string t; ReadAll(NoticeFile(proj), t); return t; }(), true, proj + "/Assets/b.lua", ""));
        got = late.Tick(10.0, proj);
        CHECK(got.size() == 1);
        if (got.size() == 1) CHECK(got[0].removed);
    }

    std::error_code ec;
    fs::remove_all(root, ec);
    TEST_MAIN_RESULT();
}
