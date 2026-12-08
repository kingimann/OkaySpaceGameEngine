// The editor's headless self-test (EditorSelfTest.hpp): `OkayEngine --selftest` checks the editor's model logic with
// no window (the CI job runs it). Moved out of main.cpp unchanged (docs/engine/modularization_plan.md Part B, move 12):
// only the includes and the linkage of RunSelfTest, which main.cpp calls, differ.
#include "EditorCommon.hpp"
#include "EditorSelfTest.hpp"
#include "MainShared.hpp"          // script lint, the script buffers, the Play pointer decisions (main.cpp)
#include "ScriptIde.hpp"
#include "ScriptText.hpp"          // scripttext
#include "VisualScriptModel.hpp"   // the visual script graph model
#include "VsCanvasTools.hpp"       // VsAlignNodes, VsCollectParameters
#include "okay/Input/PlatformKeys.hpp"      // AppendHeldMainKeys, KeyForLetter
#include "okay/Render/RendererFeatures.hpp" // RenderFeature, FeatureGapNote

// ----------------------------------------------------------------------------
// Headless self-test: verifies the editor's model logic with no GUI.
// ----------------------------------------------------------------------------
static void RunEditorPlayKeyTest(int& failures);
static void RunStaleGraphTest(int& failures);

int RunSelfTest() {
    using namespace okay;
    using namespace okay::editor;
    int failures = 0;
    auto check = [&](bool cond, const char* what) {
        if (!cond) { ++failures; std::cerr << "  FAIL: " << what << "\n"; }
    };

    EditorState ed;
    GameObject* sprite = ed.CreateSprite("Hero");
    check(sprite != nullptr, "create sprite");
    check(ed.selected() == sprite, "auto-select new object");
    sprite->transform->localPosition = {5, 6, 0};

    // Save / load round-trip.
    std::string path = "/tmp/okay_editor_selftest.okayscene";
    check(ed.Save(path), "save scene");

    EditorState ed2;
    std::string err;
    check(ed2.Load(path, &err), "load scene");
    GameObject* loaded = ed2.scene().Find("Hero");
    check(loaded != nullptr, "loaded object present");
    if (loaded) check(loaded->transform->localPosition == Vec3(5, 6, 0), "position preserved");

    // Play compiles the open script buffer, not the last time someone hit Run.
    {
        EditorState ped;
        GameObject* mover = ped.scene().CreateGameObject("Mover");
        auto* sc = mover->AddComponent<ScriptComponent>("okayscript");
        std::string serr;
        check(sc->LoadSource("function on_update(dt) { set_pos(1, 0); }\n", &serr), "old script loads");
        SetCodeBuffer(sc, "function on_update(dt) { set_pos(9, 0); }\n");
        CompileOpenScriptBuffers(ped.scene());
        ped.Play();
        ped.Tick(1.0f / 60.0f);
        GameObject* played = ped.scene().Find("Mover");
        check(played && std::fabs(played->transform->localPosition.x - 9.0f) < 0.01f,
              "play compiled the open script buffer");
        ped.Stop();
    }

    RunEditorPlayKeyTest(failures);
    RunStaleGraphTest(failures);

    // Play / stop restores edit state (move during play is reverted).
    ed.Play();
    check(ed.isPlaying(), "is playing");
    check(ed.selected() == nullptr, "play clears the edit selection");
    {
        bool released = false;
        check(!ReleasePlayCursor(true, false, false, released) && !released, "play keeps the cursor until Esc");
        check(ReleasePlayCursor(true, false, true, released) && released, "Esc releases the play cursor");
        check(ReleasePlayCursor(true, false, false, released) && released, "Esc release sticks");
        released = false;
        check(ReleasePlayCursor(true, true, false, released) && released, "a text field releases the play cursor");
        check(!ReleasePlayCursor(false, true, true, released) && !released, "leaving play clears the release");
        // A tap whose key-up is already in the same poll: keyboard state is up,
        // the edge is the only signal. The editor gets the mouse back and the
        // game does not also pause.
        PlayPointerFrame tap = DecidePlayPointer(true, false, true, false, false, true);
        check(tap.released && tap.editorSeesMouse && !tap.feedEscapeToGame,
              "an Esc tap releases the cursor without pausing");
        PlayPointerFrame held = DecidePlayPointer(true, false, false, false, false, true);
        check(!held.released && !held.editorSeesMouse && !held.feedEscapeToGame,
              "a grabbed cursor does not click editor widgets");
        PlayPointerFrame again = DecidePlayPointer(true, false, true, false, true, false);
        check(again.released && again.feedEscapeToGame && again.editorSeesMouse,
              "Esc after release can reach the game");
        PlayPointerFrame typed = DecidePlayPointer(true, true, false, false, false, false, false);
        check(typed.released, "a text field keeps the cursor released");
        PlayPointerFrame clicked = DecidePlayPointer(true, true, false, false, true, false, true);
        check(!clicked.released && clicked.editorSeesMouse && clicked.clearTextFocus && clicked.feedGame,
              "a click on the Game view locks the cursor even while a text field wanted input");
        PlayPointerFrame started = DecidePlayPointer(true, true, false, false, false, false, false, true);
        check(started.clearTextFocus && started.feedGame && !started.released,
              "Play clears a focused field and gives keys to the game");
        PlayPointerFrame typing = DecidePlayPointer(true, true, false, false, false, false, false, false);
        check(!typing.clearTextFocus && !typing.feedGame && typing.released,
              "a field clicked during Play still takes the keyboard");
        check(PlayStopShortcut(true, true), "Ctrl+P works while the script editor is focused");
        {
            EditorState spawn;
            spawn.NewScene3D();
            spawn.PushUndo();
            GameObject* p = Templates::AddThirdPersonPlayer(spawn.scene());
            spawn.SettleSpawn(p);
            const Vec3 at = p->transform->Position();
            check(at.x * at.x + at.z * at.z > 0.64f, "third person spawn is clear of the cube and sphere");
            check(spawn.Undo(), "placing the spawn is the same undo step as creating it");
            check(spawn.scene().Find("Player") == nullptr, "one undo removes the settled player");
        }
        check(!PlayStopShortcut(false, true), "P alone does not stop play");
    }
    ed.Tick(0.1f);
    ed.Stop();
    check(!ed.isPlaying(), "stopped");
    GameObject* afterStop = ed.scene().Find("Hero");
    check(afterStop != nullptr, "object restored after stop");

    // Delete.
    ed.Select(ed.scene().Find("Hero"));
    ed.DeleteSelected();
    check(ed.scene().Find("Hero") == nullptr, "delete selected");

    // Undo / redo around a creation.
    EditorState ue;
    std::size_t base = ue.scene().Objects().size();
    ue.CreateSprite("Temp");
    check(ue.scene().Objects().size() == base + 1, "created object");
    check(ue.CanUndo(), "can undo");
    ue.Undo();
    check(ue.scene().Objects().size() == base, "undo removes object");
    check(ue.CanRedo(), "can redo");
    ue.Redo();
    check(ue.scene().Objects().size() == base + 1, "redo restores object");

    // Script lint (the editor's semantic warnings) — pure text analysis.
    {
        std::unordered_set<std::string> known = {"spin", "jump", "move", "print"};
        std::unordered_map<std::string, int> maxA = {{"spin", 1}, {"move", 3}, {"jump", 1}};
        auto w1 = AnalyzeScriptWarnings("spinn(90)\n", known, maxA);
        check(w1.size() == 1 && w1[0].line == 1 &&
              w1[0].msg.find("spinn") != std::string::npos &&
              w1[0].msg.find("'spin'") != std::string::npos, "lint: unknown fn + suggestion");
        check(AnalyzeScriptWarnings("spin(90)\n", known, maxA).empty(), "lint: known call ok");
        auto w2 = AnalyzeScriptWarnings("move(1, 2, 3, 4)\n", known, maxA);
        check(w2.size() == 1 && w2[0].msg.find("argument") != std::string::npos, "lint: too many args");
        check(AnalyzeScriptWarnings("// spinn(90)\nx = \"spinn(1)\"\n", known, maxA).empty(),
              "lint: comments/strings skipped");
        check(AnalyzeScriptWarnings("greet(\"bob\")\nfunction greet(name) {\n    print(name)\n}\n", known, maxA).empty(),
              "lint: file-defined fn ok (use before def)");
        auto w3 = AnalyzeScriptWarnings("function greet(a) { }\ngreet(1, 2)\n", known, maxA);
        check(w3.size() == 1 && w3[0].line == 2, "lint: file fn arity");
        check(AnalyzeScriptWarnings("obj.foo(1)\n", known, maxA).empty(), "lint: member calls skipped");
        check(AnalyzeScriptWarnings("if (x) { spin(90) }\n", known, maxA).empty(), "lint: keywords skipped");
        check(AnalyzeScriptWarnings("function update(dt) {\n    move(1, 2)\n}\n", known, maxA).empty(),
              "lint: bare event definition ok");
        // '#' is a line comment too, and an apostrophe in a comment must not open a
        // phantom string that swallows the rest of the file.
        check(AnalyzeScriptWarnings("# spinn(90) old version\nspin(90)\n", known, maxA).empty(),
              "lint: # comments skipped");
        auto w4 = AnalyzeScriptWarnings("# don't move yet\nmove(1, 2, 3, 4)\n", known, maxA);
        check(w4.size() == 1 && w4[0].line == 2, "lint: apostrophe in comment doesn't hide code");
        // A trailing comment between ')' and '{' is still a definition.
        check(AnalyzeScriptWarnings("function respawn(x) // resets\n{\n    print(x)\n}\nrespawn(3)\n", known, maxA).empty(),
              "lint: def with trailing comment before brace");
        // Comments inside a call's argument list: commas/parens there don't count.
        check(AnalyzeScriptWarnings("move(1,   // dx, in units\n     2)\n", known, maxA).empty(),
              "lint: comment comma inside args not counted");
        auto w5 = AnalyzeScriptWarnings("move(1, // 2)\n     3, 4, 5, 6)\n", known, maxA);
        check(w5.size() == 1, "lint: comment paren doesn't truncate the call");
        // C#-style attributes are accepted-and-ignored by the VM, not calls.
        check(AnalyzeScriptWarnings("[Header(\"Stats\")]\npublic float speed = 5;\n", known, maxA).empty(),
              "lint: attributes skipped");
        // "Did you mean" warnings carry a machine-applicable quick-fix.
        auto w6 = AnalyzeScriptWarnings("spinn(90)\n", known, maxA);
        check(w6.size() == 1 && w6[0].bad == "spinn" && w6[0].fix == "spin",
              "lint: quick-fix payload");
    }
    // Script Editor outline: every declaration form the VM accepts, nothing else.
    {
        const char* src =
            "# don't touch\n"
            "var functionCount = 0\n"
            "update(dt) {\n"
            "  if (x) { foo() }\n"
            "  helper(1)\n"
            "}\n"
            "public class Gun : MonoBehaviour {\n"
            "  [Header(\"x\")] public int ammo = 3;\n"
            "  public void Fire() { var s = \"function bad() {\"; }\n"
            "  private IEnumerator Blink() { yield return null; }\n"
            "  List<int> Get() => list;\n"
            "  public Gun() { }\n"
            "}\n"
            "enum Mode { A, B }\n"
            "function legacy(a) {\n"
            "}\n"
            "/* void Nope() { } */\n"
            "static int F() { return 1 }\n"
            "classic = 1\n"
            "on_key_move(5)\n"
            "Dictionary<string, int> Map(int a, float b)\n{\n}\n";
        const std::vector<std::pair<int, std::string>> want = {
            {3, "f  update"}, {7, "C  Gun"}, {9, "f  Fire"}, {10, "f  Blink"}, {11, "f  Get"}, {12, "f  Gun"},
            {14, "E  Mode"}, {15, "f  legacy"}, {18, "f  F"}, {21, "f  Map"}};
        const auto got = scripttext::Outline(src);
        check(got == want, "outline: functions, methods and types, no calls / comments / strings");
        if (got != want) for (const auto& e : got) std::cerr << "    got " << e.first << " " << e.second << "\n";
    }
    // Script Editor: what is code. Rename / Find References / Format read this.
    {
        const std::string src =
            "# don't use hp here\n"            // 1: comment (apostrophe doesn't open a string)
            "var hp = 3 /* hp { */\n"          // 2: one use; the comment's hp and { aren't code
            "print($\"HP {hp} of {max(hp, 9)}\")\n"   // 3: two uses inside interpolation holes
            "say(\"hp\") // hp\n"              // 4: string and comment: no uses
            "hp2 = hp + 1\n";                  // 5: hp2 isn't hp; one use
        const auto hits = scripttext::FindIdent(src, "hp");
        std::vector<int> lines; for (const auto& h : hits) lines.push_back(h.second);
        check(lines == std::vector<int>({2, 3, 3, 5}), "code mask: uses of hp only in code and $\"{}\" holes");
        const std::vector<char> m = scripttext::CodeMask(src);
        const std::size_t brace = src.find("{ */");
        check(brace != std::string::npos && !m[brace], "code mask: '{' in a block comment isn't code");
        const std::size_t hole = src.find("{hp}");
        check(!m[hole] && m[hole + 1] && !m[hole + 3], "code mask: hole braces aren't code, its contents are");
        check(scripttext::CodeMask("x = '{'\n")[5] == 0, "code mask: char literal isn't code");
        check(scripttext::IsValidNewName("health2") && !scripttext::IsValidNewName("2hp") &&
              !scripttext::IsValidNewName("var") && !scripttext::IsValidNewName("a b"), "rename: new name validated");
    }
    // Visual Script layout helpers (the graph file format is unchanged).
    {
        using namespace okay::editor::vsed;
        check(VsSnap(21.0f, 20.0f) == 20.0f && VsSnap(31.0f, 20.0f) == 40.0f && VsSnap(10.0f, 0.0f) == 10.0f,
              "snap: nearest grid step, and a zero grid leaves the value");
        std::vector<float> xs{0, 10, 30}, ys{5, 40, 8}, w{10, 10, 10}, h{10, 10, 10};
        VsAlignNodes(xs, ys, w, h, VsAlign::Left);
        check(xs[0] == 0 && xs[1] == 0 && xs[2] == 0 && ys[1] == 40, "align left keeps y");
        xs = {0, 10, 30};
        VsAlignNodes(xs, ys, w, h, VsAlign::Right);
        check(xs[0] == 30 && xs[1] == 30 && xs[2] == 30, "align right uses node width");
        std::vector<VsVarNode> nodes = {
            {"SetVar", "hp", 1}, {"GetVar", "hp", 2}, {"Print", "", 3},
            {"GetSceneVar", "coins", 4}, {"FunctionStart", "Hurt(amount: Number)", 5},
        };
        const auto vars = VsCollectVariables(nodes);
        check(vars.size() == 2 && vars[0].name == "hp" && vars[0].scope == VsVarScope::Object && vars[0].nodeId == 1
              && vars[1].name == "coins" && vars[1].scope == VsVarScope::Scene, "variables: one row per name and scope");
        const auto params = VsCollectParameters(nodes);
        check(params.size() == 1 && params[0].function == "Hurt" && params[0].name == "amount" && params[0].type == "Number",
              "parameters: function signature");
        // The text the editor writes is what it reads back, including a comment box.
        VsEditGraph g;
        const int start = g.add("OnStart", 30, 40);
        const int print = g.add("Print", 200, 40);
        g.linkExec(start, 0, print);
        g.comments.push_back(VsComment{10, 10, 300, 160, "Intro", 1});
        const std::string snap = g.toText();
        g.add("OnUpdate", 30, 200);
        g.fromText(snap);
        check(g.nodes.size() == 2 && g.execLinks.size() == 1 && g.comments.size() == 1
              && g.comments[0].text == "Intro", "graph undo snapshot restores nodes, wires and the comment");
        const std::string path = "/tmp/okay_editor_graph_roundtrip.okayvs";
        check(g.save(path), "graph save writes a file");
        VsEditGraph loaded;
        check(loaded.load(path) && loaded.nodes.size() == 2 && loaded.find(start)
              && loaded.find(start)->type == "OnStart", "saved graph reopens with the same nodes");
        std::remove(path.c_str());
    }

    // Prefab mode: open a prefab on its own, edit, save, go back; the instance in the scene is rebuilt.
    {
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "okay_selftest_prefab_mode";
        std::error_code pec;
        fs::remove_all(dir, pec); fs::create_directories(dir, pec);
        const std::string pf = (dir / "box.okayprefab").string();
        {
            Scene tmp("t");
            GameObject* r = tmp.CreateGameObject("Box");
            r->AddComponent<SpriteRenderer>();
            PrefabTools::SavePrefab(*r, pf, nullptr);
        }
        EditorState pm;
        std::string perr;
        GameObject* inst = PrefabTools::Instantiate(pm.scene(), pf, {}, &perr);
        check(inst != nullptr, "prefab mode: instance placed");
        inst->name = "BoxA";
        const std::string guid = inst->Guid();
        check(pm.OpenPrefabOf(inst, &perr) && pm.InPrefabMode() && pm.PrefabDepth() == 1, "prefab mode: Open Prefab on an instance");
        pm.Play();
        check(!pm.isPlaying() && !pm.PlayBlockedReason().empty(), "prefab mode: Play is refused");
        pm.PushUndo("Add Lid");
        GameObject* lid = pm.scene().CreateGameObject("Lid");
        lid->transform->SetParent(pm.PrefabRootObject()->transform, false);
        pm.dirty = true;
        check(pm.SavePrefab(&perr) && !pm.HasUnsavedChanges(), "prefab mode: Save writes the file and clears the unsaved mark");
        check(pm.ClosePrefab(false, &perr) && !pm.InPrefabMode(), "prefab mode: Back returns to the scene");
        GameObject* back = pm.scene().Find("BoxA");
        check(back && back->Guid() == guid && back->transform->Children().size() == 1, "prefab mode: the instance was rebuilt with the new child");
        fs::remove_all(dir, pec);
    }

    // The Lighting footer names one shared gap. These six switches are that gap
    // (ignored on Direct3D 12 and the software renderer, drawn on the other two).
    {
        const RenderFeature group[] = {
            RenderFeature::FilmicLighting, RenderFeature::Exposure, RenderFeature::TonemapCurve,
            RenderFeature::SceneBloom, RenderFeature::ColourGrading, RenderFeature::SceneFxaa};
        for (RenderFeature f : group) {
            const char* note = FeatureGapNote(f);
            // The software renderer now reads the scene's exposure, curve, bloom, grading and FXAA;
            // only the linear-lighting roll-off is still ignored there. Direct3D 12 ignores them all.
            const char* shared = RendererSupports(f, RenderBackend::Software) == FeatureSupport::No
                                     ? "not drawn on Direct3D 12 or the software renderer."
                                     : "not drawn on Direct3D 12.";
            check(note && std::strstr(note, shared) != nullptr, "post switches share the Direct3D 12 / software gap");
            check(std::strstr(note, "Direct3D 11") == nullptr, "that shared gap does not include Direct3D 11");
        }
        check(std::strstr(FeatureGapNote(RenderFeature::SpotPointShadows),
                          "Spot and point light shadows are not drawn on Direct3D 12.") != nullptr,
              "spot and point shadow note");
        check(FeatureGapNote(RenderFeature::Fog)[0] == 0, "fog is drawn on every renderer");
        check(FeatureGapNote(RenderFeature::VignetteAmount)[0] == 0, "vignette amount is drawn on every renderer");
    }

    std::cout << (failures == 0 ? "editor selftest: OK\n" : "editor selftest: FAILED\n");
    return failures == 0 ? 0 : 1;
}


// Holding D in EditorState::Play, through AppendHeldMainKeys (the Play key mapping), walks a Move
// with WASD cube into a Door. E then changes the Press E colour.
static void RunStaleGraphTest(int& failures) {
    using namespace okay;
    using namespace okay::editor;
    auto check = [&](bool cond, const char* what) {
        if (!cond) { ++failures; std::cerr << "  FAIL: " << what << "\n"; }
    };
    namespace fs = std::filesystem;
    const fs::path root = "/tmp/okay_vs_stale";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "Assets", ec);
    const char* oldText =
        "node 1 OnStart\n"
        "node 2 SetPosition\n"
        "default 2 0 1\n"
        "exec 1 0 2\n"
        "entry OnStart 1\n";
    const fs::path graph = root / "Assets" / "move.okayvs";
    { std::ofstream(graph) << oldText; }

    EditorState ed;
    ed.setProjectDir(root.string());
    GameObject* a = ed.scene().CreateGameObject("A");
    GameObject* b = ed.scene().CreateGameObject("B");
    check(a->AddComponent<VisualScriptComponent>()->LoadFromFile(graph.string()), "A loaded the old graph");
    check(b->AddComponent<VisualScriptComponent>()->LoadFromFile(graph.string()), "B loaded the old graph");

    vsed::State() = vsed::VsEditState{};
    vsed::OpenFile(graph.string());
    bool found = false;
    for (auto& n : vsed::State().g.nodes)
        if (n.type == "SetPosition") { n.pinDefault[0] = "9"; found = true; }
    check(found, "the open graph has Set Position");
    vsed::State().g.dirty = true;
    check(vsed::PublishOpenGraph(ed, true), "saving the edit publishes it");
    ed.Play();
    ed.Tick(1.0f / 60.0f);
    GameObject* pa = ed.scene().Find("A");
    GameObject* pb = ed.scene().Find("B");
    check(pa && std::fabs(pa->transform->localPosition.x - 9.0f) < 0.05f,
          "edited graph runs on Play without detaching");
    check(pb && std::fabs(pb->transform->localPosition.x - 9.0f) < 0.05f,
          "a second object sharing the graph updates too");
    ed.Stop();

    vsed::State() = vsed::VsEditState{};
    vsed::State().g.fromText(oldText);
    vsed::State().g.path.clear();
    vsed::State().g.dirty = true;
    vsed::State().publishedText = vsed::State().g.toText();
    GameObject* c = ed.scene().CreateGameObject("C");
    auto* vc = c->AddComponent<VisualScriptComponent>();
    vc->LoadFromText(vsed::State().publishedText);
    vc->SetPath("");
    vsed::BindObject(c);
    for (auto& n : vsed::State().g.nodes)
        if (n.type == "SetPosition") n.pinDefault[0] = "6";
    vsed::State().g.dirty = true;
    check(vsed::PublishOpenGraph(ed, true), "an embedded edit publishes");
    ed.Play();
    ed.Tick(1.0f / 60.0f);
    GameObject* pc = ed.scene().Find("C");
    check(pc && std::fabs(pc->transform->localPosition.x - 6.0f) < 0.05f,
          "an embedded graph edit runs on Play without detaching");
    ed.Stop();

    GameObject* d = ed.scene().CreateGameObject("D");
    auto* vd = d->AddComponent<VisualScriptComponent>();
    vd->LoadFromText(oldText);
    vd->SetPath("Assets/move.okayvs");
    vsed::OpenFile(graph.string());
    for (auto& n : vsed::State().g.nodes)
        if (n.type == "SetPosition") n.pinDefault[0] = "4";
    vsed::State().g.dirty = true;
    check(vsed::PublishOpenGraph(ed, true), "a relative path still matches the file");
    ed.Play();
    ed.Tick(1.0f / 60.0f);
    GameObject* pd = ed.scene().Find("D");
    check(pd && std::fabs(pd->transform->localPosition.x - 4.0f) < 0.05f,
          "relative path picks up the save without reattach");
    ed.Stop();

    const fs::path prefab = root / "Assets" / "mover.okayprefab";
    {
        std::ofstream f(prefab);
        f << "okayscene 3\n"
          << "gameobject 0 \"Spawned\"\n"
          << "  active 1\n  parent -1\n"
          << "  transform 0 0 0 0 0 0 1 1 1 1\n"
          << "  visualscript \"old\"\n"
          << "  visualscriptpath \"" << graph.generic_string() << "\"\n"
          << "end\n";
    }
    std::string err;
    GameObject* spawned = SceneSerializer::InstantiateFromFile(ed.scene(), prefab.string(), &err);
    check(spawned != nullptr, "prefab that points at the graph instantiates");
    ed.Play();
    ed.Tick(1.0f / 60.0f);
    GameObject* ps = ed.scene().Find("Spawned");
    check(ps && std::fabs(ps->transform->localPosition.x - 4.0f) < 0.05f,
          "a prefab instance runs the saved graph");
    ed.Stop();
    vsed::State() = vsed::VsEditState{};
}

static void RunEditorPlayKeyTest(int& failures) {
    using namespace okay;
    using namespace okay::editor;
    auto check = [&](bool cond, const char* what) {
        if (!cond) { ++failures; std::cerr << "  FAIL: " << what << "\n"; }
    };
    EditorState ped;
    auto place = [&](const char* name, const char* which, Vec3 at) {
        GameObject* go = ped.scene().CreateGameObject(name);
        go->transform->localPosition = at;
        go->AddComponent<MeshRenderer>()->mesh = Mesh::Cube();
        const auto* t = vsed::VsTemplateNamed(which);
        check(t != nullptr, which);
        if (!t) return go;
        vsed::VsAddTemplateComponents(go, t->add);
        go->AddComponent<VisualScriptComponent>()->LoadFromText(t->graph);
        return go;
    };
    GameObject* player = place("Player", "Move with WASD", {-1.4f, 0, 0});
    GameObject* door = place("Door", "Door", {0.6f, 0, 0});
    GameObject* sw = place("Switch", "Press E", {4, 0, 2});
    if (auto* mesh = sw->GetComponent<MeshRenderer>()) mesh->color = {0.9f, 0.2f, 0.2f, 1};
    ped.Play();
    // Held keys are faked; letters at their US places, as the Play feed reads them with no layout loaded.
    using PKey = okay::platform::Key;
    bool ks[okay::platform::kKeyCount] = {};
    auto held = [&](PKey k) { return (int)k >= 0 && (int)k < okay::platform::kKeyCount && ks[(int)k]; };
    auto usPlace = [](char c) { return okay::KeyForLetter(PKey::Unknown, c); };
    ks[(int)PKey::D] = true;
    for (int i = 0; i < 70; ++i) {
        std::vector<char> down;
        AppendHeldMainKeys(held, usPlace, false, down);
        Input::FeedKeys(down);
        ped.Tick(1.0f / 60.0f);
    }
    check(player && player->transform->localPosition.x > -0.2f, "editor play: D moved the WASD cube");
    check(door && door->transform->localPosition.y > 1.2f, "editor play: walking into the door opened it");
    ks[(int)PKey::D] = false;
    Input::FeedKeys({});
    ped.Tick(1.0f / 60.0f);
    ks[(int)PKey::E] = true;
    {
        std::vector<char> down;
        AppendHeldMainKeys(held, usPlace, false, down);
        Input::FeedKeys(down);
        ped.Tick(1.0f / 60.0f);
    }
    auto* swMesh = sw ? sw->GetComponent<MeshRenderer>() : nullptr;
    check(swMesh && swMesh->color.g > 0.5f, "editor play: E changed the switch colour");
    ped.Stop();
    Input::FeedKeys({});
}
