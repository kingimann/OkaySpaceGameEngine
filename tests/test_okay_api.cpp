// The OkayEngine script API (docs/scripting/okay_api.md, scripts/okay_api.json): one scene where an OkayScript
// script and a visual script call every area, and each call is checked against real engine state (the object moved,
// the body has the velocity, the hit hook ran, the sound plays, the animation parameter is set, the text changed,
// the camera's field of view changed, the timer ran, messages crossed from OkayScript to Lua, JavaScript, the typed
// language and a visual script and back). Then: the description is fully bound (every entry in OkayScript, in the
// typed language and as a visual-script node), the removed names give errors with line and column, and saved graphs
// with old node tokens still load.
#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Components/AnimStateMachine.hpp"
#include "okay/Components/AudioSource.hpp"
#include "okay/Components/Camera.hpp"
#include "okay/Components/Inventory.hpp"
#include "okay/Components/ScriptComponent.hpp"
#include "okay/Components/SplineMesh.hpp"
#include "okay/Components/TextRenderer.hpp"
#include "okay/Components/VisualScriptComponent.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okay/Physics/Rigidbody3D.hpp"
#include "okay/Scripting/NextScriptVM.hpp"
#include "okay/Scripting/OkayApi.hpp"
#include "okay/Scripting/OkayScriptVM.hpp"
#include "okay/Scene/WorldBuild.hpp"
#include "okay/VisualScript/NodeAliases.hpp"
#include "okay/VisualScript/VsApi.hpp"
#include "../engine/src/Script/ScriptInternal.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>

using namespace okay;

static const float kDt = 1.0f / 60.0f;

static bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

/// Report a script's load error, start the scene and run one frame.
static void StartScene(Scene& s, const std::string& loadError) {
    if (!loadError.empty()) std::printf("  okayscript: %s\n", loadError.c_str());
    s.Start();
    s.Update(kDt);
}

// ---- One scene, every area ----
static void SceneEveryArea() {
    okayapi::ResetServices();
    Scene s("OkayApi");

    GameObject* floor = s.CreateGameObject("Floor");
    floor->transform->SetPosition({0, 0, 0});
    floor->AddComponent<BoxCollider3D>()->size = {40, 1, 40};

    GameObject* cam = s.CreateGameObject("Cam");
    cam->transform->SetPosition({0, 3, -10});
    auto* camera = cam->AddComponent<Camera>();

    GameObject* label = s.CreateGameObject("Label");
    auto* text = label->AddComponent<TextRenderer>();

    GameObject* door = s.CreateGameObject("Door");   // Lua
    door->AddComponent<ScriptComponent>("lua")->LoadSource(
        "local Door = { heard = \"\" }\n"
        "function Door:double_it(x) return x * 2 end\n"
        "function Door:on_ping(p) self.heard = p end\n"
        "return Door\n");

    GameObject* panel = s.CreateGameObject("Panel");   // JavaScript
    panel->AddComponent<ScriptComponent>("javascript")->LoadSource(
        "export default class Panel {\n"
        "    triple(x) { return x * 3; }\n"
        "}\n");

    GameObject* typed = s.CreateGameObject("Typed");   // the typed language (okayscript-next) on the same entries
    auto* typedSc = typed->AddComponent<ScriptComponent>("okayscript-next");
    std::string typedErr;
    CHECK(typedSc->LoadSource(
        "class Mover : Behaviour {\n"
        "    void Start() { Okay.Transform.MoveBy(new Vector3(0, 0, 2)); Okay.Store.Set(\"typed\", \"yes\"); }\n"
        "}\n", &typedErr));
    if (!typedErr.empty()) std::printf("  typed: %s\n", typedErr.c_str());

    GameObject* graph = s.CreateGameObject("Graph");   // a visual script: hears "hello", announces "ping" with it
    auto* vsc = graph->AddComponent<VisualScriptComponent>();
    std::string vsErr;
    CHECK(vsc->LoadFromText(
        "node 1 OnEvent hello\n"
        "entry OnEvent:hello 1\n"
        "node 2 EventValue\n"
        "node 3 SetVar got\n"
        "exec 1 0 3\n"
        "data 3 0 2 0\n"
        "node 4 Const \"ping\"\n"
        "node 5 Okay.Events.Announce/2\n"
        "exec 3 0 5\n"
        "data 5 0 4 0\n"
        "data 5 1 2 0\n", &vsErr));
    if (!vsErr.empty()) std::printf("  graph: %s\n", vsErr.c_str());

    GameObject* player = s.CreateGameObject("Player");
    player->transform->SetPosition({0, 4, 0});
    auto* body = player->AddComponent<Rigidbody3D>();
    player->AddComponent<BoxCollider3D>();
    auto* src = player->AddComponent<AudioSource>();
    src->clip.samples.assign(44100, 0.1f);   // one second of quiet tone, so there is something to play
    auto* machine = player->AddComponent<AnimStateMachine>();
    auto* inv = player->AddComponent<Inventory>();
    inv->capacity = 4;
    auto* sc = player->AddComponent<ScriptComponent>("okayscript");
    std::string err;
    CHECK(sc->LoadSource(
        "var timer_fired = 0; var every_count = 0; var hit = 0; var heard = \"\"; var lua_answer = 0; var js_answer = 0;\n"
        "var sent = 0; var found = \"\"; var playing = false; var coins = 0; var label_text = \"\"; var stored = 0;\n"
        "var start_x = 0; var key = false;\n"
        "function on_start() {\n"
        "    Okay.log(\"OkayApi test starting\");\n"
        "    Okay.Transform.set_position(vec3(1, 4, 0));\n"
        "    Okay.Transform.move_by(vec3(1, 0, 0));\n"
        "    start_x = Okay.Transform.position().x;\n"
        "    Okay.Objects.set_tag(\"Hero\");\n"
        "    found = Okay.Objects.name(Okay.Objects.find_tagged(\"Hero\"));\n"
        "    Okay.Physics.set_velocity(vec3(0, -6, 0));\n"
        "    Okay.Audio.play();\n"
        "    playing = Okay.Audio.is_playing();\n"
        "    Okay.Animation.set_number(\"speed\", 3.5);\n"
        "    Okay.Animation.set_flag(\"grounded\", true);\n"
        "    Okay.UI.set_text(\"Score 5\", \"Label\");\n"
        "    label_text = Okay.UI.text(\"Label\");\n"
        "    Okay.Camera.set_main(\"Cam\");\n"
        "    Okay.Camera.set_fov(48);\n"
        "    Okay.Timer.after(0.05, \"tick\");\n"
        "    Okay.Timer.every(0.02, \"count\");\n"
        "    Okay.Events.listen(\"ping\", \"on_ping\");\n"
        "    Okay.Events.listen(\"ping\", \"on_ping\", \"Door\");\n"
        "    Okay.Store.set(\"coins\", 7);\n"
        "    Okay.Store.set_global(\"best\", 99);\n"
        "    stored = Okay.Store.get(\"coins\", 0);\n"
        "    lua_answer = Okay.Scripts.call(\"double_it\", 21, \"Door\");\n"
        "    js_answer = Okay.Scripts.call(\"triple\", 5, \"Panel\");\n"
        "    sent = Okay.Events.send(\"hello\", \"from okayscript\", \"Graph\");\n"
        "    Okay.Inventory.add(\"apple\", 3);\n"
        "    Okay.Inventory.take(\"apple\", 1);\n"
        "    coins = Okay.Inventory.count(\"apple\");\n"
        "    key = Okay.Input.key_held(\"space\");\n"
        "}\n"
        "function tick() { timer_fired = timer_fired + 1; }\n"
        "function count() { every_count = every_count + 1; }\n"
        "function on_ping(p) { heard = p; }\n"
        "function on_hit_begin(other) { if (Okay.Objects.name(other) == \"Floor\") hit = 1; }\n", &err));
    StartScene(s, err);

    auto G = [&](const char* n) { return sc->VM()->GetGlobal(n); };
    // Objects and Transform
    CHECK(Near(G("start_x").AsFloat(), 2.0f));
    CHECK(player->tag == "Hero");
    CHECK(G("found").AsString() == "Player");
    // Physics: the body got the velocity (it is falling at least that fast after a step)
    CHECK(body->velocity.y <= -6.0f + 1e-3f);
    // Audio
    CHECK(G("playing").AsBool());
    CHECK(src->IsPlaying());
    // Animation
    CHECK(Near(machine->GetFloat("speed"), 3.5f));
    CHECK(machine->GetBool("grounded"));
    // UI
    CHECK(text->text == "Score 5");
    CHECK(G("label_text").AsString() == "Score 5");
    // Camera
    CHECK(s.mainCamera == camera);
    CHECK(Near(camera->fieldOfView, 48.0f));
    // Store
    CHECK(Near(G("stored").AsFloat(), 7.0f));
    CHECK(Near(okayapi::StoreGet(&s, "coins", vs::VsValue(0.0f)).AsFloat(), 7.0f));
    CHECK(Near(okayapi::StoreGet(nullptr, "best", vs::VsValue(0.0f)).AsFloat(), 99.0f));
    // Inventory
    CHECK(inv->Count("apple") == 2);
    CHECK(Near(G("coins").AsFloat(), 2.0f));
    // Input: nothing is held
    CHECK(!G("key").AsBool());
    // Cross-language calls through the engine: OkayScript -> Lua and JavaScript, with the answers back
    CHECK(Near(G("lua_answer").AsFloat(), 42.0f));
    CHECK(Near(G("js_answer").AsFloat(), 15.0f));
    // OkayScript -> visual script (custom event "hello") -> announce "ping" -> OkayScript and Lua listeners
    CHECK(Near(G("sent").AsFloat(), 1.0f));
    CHECK(vsc->GetVariable("got").AsString() == "from okayscript");
    CHECK(G("heard").AsString() == "from okayscript");
    CHECK(door->GetComponent<ScriptComponent>()->VM()->GetGlobal("heard").AsString() == "from okayscript");
    // The typed language ran the same entries
    CHECK(Near(typed->transform->Position().z, 2.0f));
    CHECK(okayapi::StoreGet(&s, "typed", vs::VsValue("")).AsString() == "yes");

    // Timers and the hit hook need time to pass
    for (int i = 0; i < 90; ++i) s.Update(kDt);
    CHECK(Near(G("timer_fired").AsFloat(), 1.0f));       // once
    CHECK(G("every_count").AsFloat() >= 40.0f);           // 1.5 s at 0.02 s
    CHECK(Near(G("hit").AsFloat(), 1.0f));               // fell onto the floor: on_hit_begin(other = Floor)
    std::printf("  scene: every area changed real engine state\n");
}

// ---- The World area: building a level from a script, on the same engine functions as the world.* commands ----
static void WorldArea() {
    RUN_SUITE("World area: ground height and slope, sizes and gaps, placing, a road, a building and the placement check from a script");
    okayapi::ResetServices();
    Scene s("World");
    GameObject* floor = s.CreateGameObject("Floor");
    floor->AddComponent<BoxCollider3D>()->size = {80, 1, 80};   // its top is at y = 0.5
    GameObject* builder = s.CreateGameObject("Builder");
    auto* sc = builder->AddComponent<ScriptComponent>("okayscript");
    std::string err;
    CHECK(sc->LoadSource(
        "var h = 0; var slope = -1; var edge = true; var tall = 0; var gap = -1; var on = false; var problems = -1; var lines = 0; var houseName = \"\";\n"
        "function on_start() {\n"
        "    h = Okay.World.ground_height(3, 4);\n"
        "    slope = Okay.World.ground_slope(3, 4);\n"
        "    edge = Okay.World.has_ground(500, 0);\n"
        "    var tree = Okay.World.place(\"mesh:Tree\", vec3(10, 0, 10), true);\n"
        "    tall = Okay.World.size_of(tree).y;\n"
        "    var rock = Okay.World.place(\"mesh:Rock\", vec3(14, 0, 10), true);\n"
        "    gap = Okay.World.gap_between(rock, tree);\n"
        "    Okay.World.make_road([vec3(-30, 0, -5), vec3(30, 0, -5)], 5);\n"
        "    on = Okay.World.on_road(0, -5);\n"
        "    var house = Okay.World.make_building(vec3(0, 0, 14), 8, 6, 1, \"south\");\n"
        "    houseName = Okay.Objects.name(house);\n"
        "    problems = Okay.World.problem_count();\n"
        "    Okay.World.place(\"mesh:Pine\", vec3(5, 0, -5), true);\n"
        "    foreach (var p in Okay.World.problems(5)) { lines = lines + 1; }\n"
        "}\n", &err));
    StartScene(s, err);
    auto G = [&](const char* n) { return sc->VM()->GetGlobal(n); };
    CHECK(Near(G("h").AsFloat(), 0.5f, 0.01f) && Near(G("slope").AsFloat(), 0.0f, 0.5f) && !G("edge").AsBool());
    GameObject* tree = s.Find("Tree");
    CHECK(tree && Near(world::ObjectBounds(*tree).Min().y, 0.5f, 0.02f));             // rests on the floor's top
    CHECK(tree && Near(G("tall").AsFloat(), world::ObjectBounds(*tree).Size().y, 0.01f));
    CHECK(G("gap").AsFloat() > 0.5f && G("gap").AsFloat() < 4.0f);
    CHECK(G("on").AsBool() && s.Find("Road") && s.Find("Road")->GetComponent<SplineMesh>());
    GameObject* house = s.Find("Building");
    CHECK(house && G("houseName").AsString() == "Building" && house->transform->Children().size() > 8);
    CHECK(Near(G("problems").AsFloat(), 0.0f));                                         // a clean level
    CHECK(Near(G("lines").AsFloat(), 1.0f));                                            // the pine on the road
    std::printf("  World area: a road, a building and a tree placed by a script; the check found the pine on the road\n");
}

// ---- Every entry of the description is bound in OkayScript, the typed language and as a visual-script node ----
static void EveryEntryBound() {
    const auto entries = OkayApiEntries();
    CHECK(entries.size() >= 200);
    OkayScriptVM okay;
    const std::vector<std::string> names = okay.BuiltinNames();
    const std::set<std::string> have(names.begin(), names.end());
    int missing = 0;
    for (const ScriptApiEntry* e : entries) {
        CHECK(e->fn != nullptr);
        CHECK(!e->doc.empty() && !e->engineCall.empty());
        if (!have.count(OkayApiName(*e, ApiCase::Snake))) { std::printf("  not in OkayScript: %s\n", e->name.c_str()); ++missing; }
        const int ti = script::EngineApi::Get().Find(e->typedType);
        bool typedOk = ti >= 0;
        if (typedOk) {
            typedOk = false;
            for (const auto& m : script::EngineApi::Get().types[(std::size_t)ti].staticMethods)
                if (m.name == e->typedName) typedOk = true;
        }
        if (!typedOk) { std::printf("  not in the typed language: %s.%s\n", e->typedType.c_str(), e->typedName.c_str()); ++missing; }
        const std::string node = e->typedType + "." + e->typedName + "/" + std::to_string(e->params.size());
        if (!vs::VsApiFind(node)) { std::printf("  no visual-script node %s\n", node.c_str()); ++missing; }
    }
    CHECK(missing == 0);
    std::printf("  %zu entries bound in OkayScript, the typed language and visual scripts\n", entries.size());
}

// ---- Letter case, hooks and setting lines ----
static void NamesAndHooks() {
    CHECK(OkayApiCased("move_by", ApiCase::Pascal) == "MoveBy");
    CHECK(OkayApiCased("move_by", ApiCase::Camel) == "moveBy");
    CHECK(OkayApiCased("set_3d", ApiCase::Pascal) == "Set3d");
    const ScriptApiEntry* e = FindScriptApi("Okay.Transform.move_by");
    CHECK(e && OkayApiName(*e, ApiCase::Camel) == "Okay.Transform.moveBy");
    const ScriptApiEntry* log = FindScriptApi("Okay.log");
    CHECK(log && OkayApiName(*log, ApiCase::Pascal) == "Okay.Log");
    CHECK(ApiCaseFor("javascript") == ApiCase::Camel && ApiCaseFor("csharp") == ApiCase::Pascal && ApiCaseFor("lua") == ApiCase::Snake);
    CHECK(OkayApiHookFor("on_fixed_update", ApiCase::Snake) == "on_step");
    CHECK(OkayApiHookFor("on_collision_enter", ApiCase::Pascal) == "OnHitBegin");
    CHECK(OkayApiHookFor("on_trigger_exit", ApiCase::Camel) == "onOverlapEnd");
    CHECK(OkayApiHookFor("on_item_added", ApiCase::Snake) == "on_item_added");
    CHECK(IsOkayApiHook("on_update", ApiCase::Snake) && !IsOkayApiHook("Update", ApiCase::Pascal));

    const ScriptSettingInfo st = ParseSettingLine("  // setting group=\"Movement\" range=0..20 unit=\"m/s\" tip=\"How fast\"");
    CHECK(st.ok && st.group == "Movement" && st.hasRange && Near(st.low, 0) && Near(st.high, 20) && st.unit == "m/s" && st.tip == "How fast");
    CHECK(ParseSettingLine("-- setting label=\"Jump height\"").label == "Jump height");
    CHECK(!ParseSettingLine("// settings are fun").ok);
    CHECK(!ParseSettingLine("speed = 5").ok);
}

// ---- Script settings: which variables Object Settings shows (roadmap SP-61/62), one reader for every caller ----
static void ScriptSettings() {
    RUN_SUITE("Script settings: every top-level variable unless private/static/const/internal, with its setting line");
    const std::string src =
        "// setting group=\"Movement\" range=0..20 unit=\"m/s\" tip=\"How fast\"\n"
        "var speed = 5\n"
        "\n"
        "// setting group=\"Movement\" label=\"Jump height\"\n"
        "float jump = 2.5   // metres\n"
        "GameObject target\n"
        "var greeting = \"hi; // not a comment\"\n"
        "private var secret = 1\n"
        "static int shared = 3\n"
        "const MAX = 9\n"
        "internal var hidden = 0\n"
        "/* var commented = 1 */\n"
        "function on_update(dt) {\n"
        "    var local = 1\n"
        "    speed = speed + 1\n"
        "}\n"
        "class Enemy {\n"
        "    public var health = 10\n"
        "    var notShown = 1\n"
        "}\n"
        "print(\"x = 1\")\n";
    const std::vector<ScriptSettingDecl> d = OkayScriptSettings(src);
    std::vector<std::string> names;
    for (const auto& x : d) names.push_back(x.name);
    CHECK((names == std::vector<std::string>{"speed", "jump", "target", "greeting", "health"}));
    if (d.size() == 5) {
        CHECK(d[0].defaultText == "5" && d[0].type.empty() && d[0].line == 2);
        CHECK(d[0].info.ok && d[0].info.group == "Movement" && d[0].info.hasRange && Near(d[0].info.high, 20) && d[0].info.unit == "m/s");
        CHECK(d[1].type == "float" && d[1].defaultText == "2.5" && d[1].info.label == "Jump height");   // the blank line is skipped, the comment cut
        CHECK(d[2].type == "GameObject" && d[2].defaultText.empty() && !d[2].info.ok);
        CHECK(d[3].defaultText == "\"hi; // not a comment\"");   // quoted text kept whole
        CHECK(d[4].defaultText == "10");
    }
    // The same setting line for Lua and JavaScript, found above the variable's declaration
    const std::string lua = "-- setting range=1..3 unit=\"%\"\nlocal power = 2\nreturn { power = power }\n";
    const ScriptSettingInfo li = SettingLineFor(lua, "power");
    CHECK(li.ok && li.hasRange && Near(li.low, 1) && Near(li.high, 3) && li.unit == "%");
    CHECK(!SettingLineFor(lua, "missing").ok);
    CHECK(OkayScriptSettings("").empty());
}

// ---- The other engine's names: an error with line and column, one table for every language ----
static void RemovedNames() {
    auto first = [](const std::string& src, const char* lang) {
        const auto d = FindRemovedApiUses(src, lang);
        return d.empty() ? std::string() : std::to_string(d[0].line) + ":" + std::to_string(d[0].column) + " " + d[0].message;
    };
    CHECK(first("var x = 1;\n    Debug.Log(x);\n", "okayscript") ==
          "2:5 'Debug.Log' is not part of the OkayEngine API; use 'Okay.log'");
    CHECK(first("function Update() { }\n", "okayscript") == "1:10 'Update' is not part of the OkayEngine API; use 'on_update'");
    CHECK(first("function update(dt) {\n}\n", "okayscript") == "1:10 'update' is not part of the OkayEngine API; use 'on_update'");
    CHECK(first("function update(dt) {\n}\n", "okayscript") == "1:10 'update' is not part of the OkayEngine API; use 'on_update'");
    CHECK(first("[Header(\"Speed\")]\nspeed = 2\n", "okayscript").rfind("1:2 'Header'", 0) == 0);
    CHECK(first("x = Mathf.Sin(1)\n", "okayscript").find("'Mathf'") != std::string::npos);
    CHECK(first("if (Input.GetKey(\"a\")) {}\n", "okayscript").find("use 'Okay.Input.key_held'") != std::string::npos);
    CHECK(first("void OnTriggerEnter(Collider other) {}\n", "csharp").find("use 'OnOverlapBegin'") != std::string::npos);
    CHECK(first("onUpdate(dt) { Okay.Transform.moveBy(v); }\nfoo() { Debug.Log(1); }\n", "javascript").find("use 'Okay.log'") != std::string::npos);
    CHECK(first("function Script:Update(dt) end\n", "lua").find("use 'on_update'") != std::string::npos);
    // Not wrong: comments, strings, someone else's member, our own names, a call that is not a definition
    CHECK(first("// Debug.Log in a comment\nx = \"Debug.Log\"\nobj.Destroy()\nOkay.log(1)\n", "okayscript").empty());
    CHECK(first("-- Debug.Log\nlocal s = 'Update'\n", "lua").empty());
    CHECK(first("function on_update(dt) { update_score(); }\n", "okayscript").empty());

    // OkayScript refuses to load it, with the position, and ValidateAll lists every one
    OkayScriptVM vm;
    std::string err;
    CHECK(!vm.Load("var n = 0;\nfunction on_start() {\n  Debug.Log(\"x\");\n}\n", &err));
    CHECK(err == "line 3, column 3: 'Debug.Log' is not part of the OkayEngine API; use 'Okay.log'");
    const auto all = vm.ValidateAll("function Start() {\n  Destroy(gameObject);\n}\n");
    CHECK(all.size() == 2);
    if (all.size() == 2) CHECK(all[0].line == 1 && all[1].line == 2 && all[1].column == 3);
    // and none of them is a builtin any more
    const auto names = vm.BuiltinNames();
    for (const char* gone : {"Debug.Log", "Instantiate", "Destroy", "StartCoroutine", "WaitForSeconds", "Mathf.Sin", "GetComponent",
                             "Input.GetKey", "Invoke", "GameObject.Find"})
        CHECK(std::find(names.begin(), names.end(), gone) == names.end());
    // the hooks run under their own names
    Scene s("Hooks");
    GameObject* go = s.CreateGameObject("H");
    auto* sc = go->AddComponent<ScriptComponent>("okayscript");
    CHECK(sc->LoadSource("var order = \"\";\nfunction on_create() { order = order + \"c\"; }\nfunction on_switch_on() { order = order + \"o\"; }\n"
                         "function on_start() { order = order + \"s\"; }\nfunction on_update(dt) { order = order + \"u\"; }\n"
                         "function on_after_update(dt) { order = order + \"a\"; }\nfunction on_step(dt) { order = order + \"p\"; }\n"));
    s.Start();
    s.Update(0.05f);   // more than one physics step
    const std::string order = sc->VM()->GetGlobal("order").AsString();
    CHECK(order.rfind("cos", 0) == 0 && order.find('u') != std::string::npos && order.find('a') > order.find('u') && order.find('p') != std::string::npos);
    if (order.rfind("cos", 0) != 0) std::printf("  hook order: %s\n", order.c_str());
}

// ---- Saved graphs with the old node tokens still load ----
static void OldGraphNodes() {
    CHECK(vs::CanonicalNodeType("Fn.Debug.Log") == "Fn.Okay.log");
    CHECK(vs::CanonicalNodeType("Fn.Input.GetKeyDown") == "Fn.Okay.Input.key_pressed");
    CHECK(vs::CanonicalNodeType("Fn.Mathf.Sin") == "Fn.sin");
    CHECK(vs::CanonicalNodeType("Fn.StartCoroutine") == "Fn.start_routine");
    CHECK(vs::CanonicalNodeType("OnStart") == "OnStart");
    Scene s("Graphs");
    GameObject* go = s.CreateGameObject("G");
    auto* vsc = go->AddComponent<VisualScriptComponent>();
    std::string err;
    CHECK(vsc->LoadFromText("node 1 OnStart\nentry OnStart 1\nnode 2 Fn.Debug.Log\nexec 1 0 2\nnode 3 Fn.Mathf.Abs\n", &err));
    if (!err.empty()) std::printf("  old graph: %s\n", err.c_str());
}

int main() {
    RUN_SUITE("okay_api");
    NamesAndHooks();
    RemovedNames();
    ScriptSettings();
    EveryEntryBound();
    SceneEveryArea();
    WorldArea();
    OldGraphNodes();
    TEST_MAIN_RESULT();
}
