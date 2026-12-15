// Automation (okay/Automation/*.hpp, editor/AutomationEditor.hpp): the command table, its checks and structured errors,
// the MCP server (JSON-RPC 2.0) in process, the editor link (127.0.0.1, token), and for every command group a check that
// it reaches the real engine or editor system (the scene text, the editor's undo history, the property table, the
// script bindings, physics, animation, the software renderer, modeling, UI layout, visual script files, the log).
// The end-to-end run through a real `okay mcp` process is tests/scripts/test_automation_mcp.py.
#include "test_framework.hpp"

#include "AutomationEditor.hpp"
#include "AutomationOps.hpp"
#include "ClaudeConnect.hpp"
#include "HierarchyContextModel.hpp"
#include "MenuBarModel.hpp"
#include "UIMenuModel.hpp"
#include "MenuActions.hpp"
#include "ToolbarModel.hpp"
#include "okay/Automation/Agent.hpp"
#include "okay/Automation/Automation.hpp"
#include "okay/Automation/Link.hpp"
#include "okay/Automation/Mcp.hpp"
#include "okay/Components/Light.hpp"
#include "okay/Components/AnimStateMachine.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/ScriptComponent.hpp"
#include "okay/Components/NavMeshSurface.hpp"
#include "okay/Components/Terrain.hpp"
#include "okay/Components/Water.hpp"
#include "okay/Scene/PrefabTools.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Core/Json.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Core/Time.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okay/Physics/Rigidbody3D.hpp"
#include "okay/Modeling/Guided.hpp"
#include "okay/Platform/Account/AccountDetail.hpp"   // NapMs
#include "okay/Scene/PropertyRegistry.hpp"
#include "okay/Render/OkayRenderer/OkayRenderer.hpp"   // the capture hook in the test, on OkayRenderer's software backend
#include "okay/Testing/Regression.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "okay/Scene/WorldBuild.hpp"
#include "okay/Automation/EngineRegistry.hpp"
#include "okay/VisualScript/Builder/OkayBuilder.hpp"   // PartsOn: the parts OkayBuilder adds
#include "okay/VisualScript/VsEditGraph.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okayscript/Runtime.hpp"   // okayscript::StepBudget

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <deque>
#include <fstream>
#include <sstream>
#if !defined(_WIN32)
#include <sys/stat.h>
#endif

namespace fs = std::filesystem;
using namespace okay;
using automation::Result;
using json::Value;

namespace {

/// A scratch folder for the files the commands write; main() removes it.
struct TempDir {
    std::string root;
    std::string Sub(const std::string& name) const { return root + "/" + name; }
};
TempDir MakeScratch() {
    std::error_code ec;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    // Forward slashes, so a path can go into a JSON string as it is on Windows too.
    TempDir t{(fs::temp_directory_path(ec) / ("okay_automation_" + std::to_string((long long)stamp))).generic_string()};
    fs::create_directories(t.root, ec);
    return t;
}

Value J(const std::string& text) {
    Value v;
    std::string why;
    if (!json::Parse(text, v, &why)) { std::cout << "  bad JSON in the test: " << why << "\n"; }
    return v;
}

/// A host with a bare scene, for the table's own checks.
struct TestHost : automation::Host {
    Scene scene_{"Test"};
    bool playing = false, editor = false;
    int begins = 0, ends = 0;
    bool lastOk = false;
    Scene* scene() override { return &scene_; }
    bool isPlaying() const override { return playing; }
    bool hasEditor() const override { return editor; }
    void BeginEdit(const std::string&) override { ++begins; }
    void EndEdit(bool ok) override { ++ends; lastOk = ok; }
};

automation::Command Simple(const char* name, unsigned flags, automation::Handler h) {
    automation::Command c;
    c.name = name;
    c.summary = "A test command.";
    c.flags = flags;
    c.handler = std::move(h);
    return c;
}

void TestJsonWriter() {
    RUN_SUITE("JSON writer: Write reads back with Parse, numbers and escapes as RFC 8259 writes them");
    Value v = Value::Obj();
    v.Set("a", Value::Num(3)).Set("b", Value::Num(-0.5)).Set("c", Value::Str("line\n\"q\"\\ \x01")).Set("d", Value::Boolean(true));
    v.Set("e", Value::Arr().Push(Value::Num(1e21)).Push(Value()).Push(Value::Num(NAN)));
    const std::string text = json::Write(v);
    CHECK(text.find("\"a\":3,") != std::string::npos);
    CHECK(text.find("\\n\\\"q\\\"\\\\ \\u0001") != std::string::npos);
    CHECK(text.find("null,null") != std::string::npos);   // the NaN has no JSON form
    Value back;
    CHECK(json::Parse(text, back));
    CHECK(back.Get("b") && back.Get("b")->number == -0.5);
    CHECK(back.Get("c") && back.Get("c")->string == "line\n\"q\"\\ \x01");
    CHECK(back.Get("e") && back.Get("e")->array.size() == 3 && back.Get("e")->array[0].number == 1e21);
    v.Set("a", Value::Num(4));   // Set replaces
    CHECK(v.object.size() == 5 && v.Get("a")->number == 4);
    double third = 1.0 / 3.0;
    Value t;
    CHECK(json::Parse(json::Write(Value::Num(third)), t) && t.number == third);   // the shortest text that reads back the same
}

void TestRegistry() {
    RUN_SUITE("Registry: names, schemas, parameter checks, structured errors, one edit bracket per undoable command");
    automation::Registry r;
    int ran = 0;
    automation::Command c = Simple("test.echo", 0, [&ran](automation::Call& call) {
        ++ran;
        float v[3];
        call.Vec("where", v, 9, 9, 9);
        return Result::Ok(Value::Obj().Set("text", Value::Str(call.Str("text", "none"))).Set("x", Value::Num(v[0])));
    });
    automation::Param p;
    p.name = "text"; p.type = automation::ParamType::String; p.required = true; p.options = {"a", "b"};
    c.params.push_back(p);
    p = automation::Param(); p.name = "where"; p.type = automation::ParamType::Vec3;
    c.params.push_back(p);
    CHECK(r.Add(c));
    CHECK(!r.Add(c));                                                        // the name is taken
    CHECK(r.Add(Simple("test.echo2", 0, c.handler)));
    CHECK(!r.Add(Simple("Test.Bad", 0, c.handler)));                         // upper case
    CHECK(!r.Add(Simple("nodot", 0, c.handler)));                            // no namespace
    CHECK(!r.Add(Simple("a..b", 0, c.handler)));
    CHECK(!r.Add(Simple("test.nohandler", 0, nullptr)));
    automation::Command clash = Simple("test.echo2", 0, c.handler);
    clash.name = "test_echo2.z";
    CHECK(r.Add(clash));   // test_echo2_z differs from test_echo2
    automation::Command same = Simple("test_echo.z", 0, c.handler);
    automation::Command same2 = Simple("test.echo_z", 0, c.handler);
    CHECK(r.Add(same));
    CHECK(!r.Add(same2));  // both would be the MCP tool test_echo_z
    automation::Command dupParam = Simple("test.dup", 0, c.handler);
    dupParam.params = {p, p};
    CHECK(!r.Add(dupParam));

    const Value schema = automation::Registry::InputSchema(*r.Find("test.echo"));
    CHECK(schema.Get("type")->string == "object");
    CHECK(schema.Get("required")->array.size() == 1 && schema.Get("required")->array[0].string == "text");
    CHECK(schema.Get("properties")->Get("text")->Get("enum")->array.size() == 2);
    CHECK(schema.Get("properties")->Get("where")->Get("required")->array.size() == 3);
    CHECK(schema.Get("additionalProperties") && !schema.Get("additionalProperties")->boolean);
    const Value d = automation::Registry::Describe(*r.Find("test.echo"));
    CHECK(d.Get("params")->array.size() == 2 && d.Get("errors")->array.size() >= 2);

    TestHost h;
    Result res = r.Run(h, "test.echo", J(R"({"text":"a","where":[1,2,3]})"));
    CHECK(res.ok && res.data.Get("text")->string == "a" && res.data.Get("x")->number == 1);
    res = r.Run(h, "test.echo", J(R"({"text":"b","where":{"x":4,"y":5,"z":6}})"));
    CHECK(res.ok && res.data.Get("x")->number == 4);
    const int before = ran;
    res = r.Run(h, "test.nothing", Value());
    CHECK(!res.ok && res.error.code == automation::code::UnknownCommand);
    CHECK(res.error.details.Get("similar") && res.error.details.Get("similar")->array.size() >= 2);
    res = r.Run(h, "test.echo", Value());
    CHECK(!res.ok && res.error.code == automation::code::InvalidParams && res.error.message.find("'text'") != std::string::npos);
    res = r.Run(h, "test.echo", J(R"({"text":"c"})"));
    CHECK(!res.ok && res.error.code == automation::code::InvalidParams && res.error.message.find("one of") != std::string::npos);
    res = r.Run(h, "test.echo", J(R"({"text":"a","where":[1,2]})"));
    CHECK(!res.ok && res.error.code == automation::code::InvalidParams);
    res = r.Run(h, "test.echo", J(R"({"text":"a","colour":1})"));
    CHECK(!res.ok && res.error.message.find("'colour' is not a parameter") != std::string::npos);
    res = r.Run(h, "test.echo", J(R"([1])"));
    CHECK(!res.ok && res.error.code == automation::code::InvalidParams);
    CHECK(ran == before);   // none of the refused calls reached the handler

    CHECK(r.Add(Simple("test.edit", automation::flag::Undoable, [](automation::Call&) { return Result::Ok(); })));
    CHECK(r.Add(Simple("test.throws", automation::flag::Undoable, [](automation::Call&) -> Result { throw std::runtime_error("boom"); })));
    CHECK(r.Add(Simple("test.needs_editor", automation::flag::NeedsEditor, [](automation::Call&) { return Result::Ok(); })));
    CHECK(r.Find("test.edit")->flags & automation::flag::Mutates);   // Undoable implies Mutates
    res = r.Run(h, "test.edit", Value());
    CHECK(res.ok && h.begins == 1 && h.ends == 1 && h.lastOk);
    res = r.Run(h, "test.throws", Value());
    CHECK(!res.ok && res.error.code == automation::code::Internal && res.error.message.find("boom") != std::string::npos);
    CHECK(h.begins == 2 && h.ends == 2 && !h.lastOk);   // the edit bracket closes even when the handler throws
    res = r.Run(h, "test.needs_editor", Value());
    CHECK(!res.ok && res.error.code == automation::code::Unavailable);
    h.playing = true;
    res = r.Run(h, "test.edit", Value());
    CHECK(!res.ok && res.error.code == automation::code::Refused && h.begins == 2);
    h.playing = false;
    const Value out = res.ToJson();
    CHECK(out.Get("ok") && !out.Get("ok")->boolean && out.Get("error")->Get("code")->string == "refused");

    // The process table: every command is well formed and describable, with a plain summary.
    oked::automation::RegisterEditorCommands();
    automation::Registry& all = automation::Commands();
    CHECK(all.Size() >= 60);
    for (const automation::Command* k : all.List()) {
        if (k->summary.size() < 10 || k->result.empty()) { std::cout << "  thin command: " << k->name << "\n"; CHECK(false); }
        const Value desc = automation::Registry::Describe(*k);
        CHECK(desc.Get("inputSchema") && desc.Get("inputSchema")->Get("properties"));
    }
    for (const char* need : {"scene.hierarchy", "object.create", "component.set", "component.call", "script.call", "undo.undo",
                             "play.step", "viewport.screenshot", "model.apply", "vs.connect", "ui.create", "physics.raycast",
                             "anim.sample", "log.read", "prefab.instantiate", "api.functions"})
        if (!all.Find(need)) { std::cout << "  missing: " << need << "\n"; CHECK(false); }
    // The modeling commands (editor/AutomationModeling.cpp): every name is in the table, and the table refused none
    // (a taken or malformed name would otherwise simply not exist).
    CHECK(oked::automation::ModelingCommandsRefused() == 0);
    for (const char* need : {"model.guide", "model.ops", "model.apply", "model.info", "model.faces", "model.pick", "model.check", "model.shape",
                             "model.template.list", "model.template.make", "model.template.set", "model.template.randomise",
                             "model.template.check", "model.save", "model.parts", "model.repair", "model.views", "model.compare",
                             "model.bake", "model.lod", "model.collision", "model.separate", "model.rig", "model.material", "model.build", "model.measure", "model.sculpt", "model.detail_image", "model.to_game_ready",
                             "model.recipe.make", "model.recipe.run", "model.recipe.edit", "model.recipe.list", "model.recipe.save", "model.recipe.describe",
                             "model.part.list", "model.part.name", "model.part.select", "model.part.edit", "model.feature.list", "model.feature.set", "model.feature.remove",
                             "model.modifier.list", "model.modifier.add", "model.modifier.set", "model.modifier.move", "model.modifier.remove", "model.modifier.apply",
                             "model.rig.test", "model.character.make", "model.character.dress", "model.target.make", "model.target.mix",
                             "model.cut", "model.join", "model.blob", "model.curve.make", "model.curve.edit", "model.curve.list", "model.constrain", "model.uv.seams", "model.inspect", "model.fix"})
        if (!all.Find(need)) { std::cout << "  missing: " << need << "\n"; CHECK(false); }
    CHECK(all.List("model.").size() == 63);   // 29, 1 for picture-wrap cuts (lane E), 19 for recipes, parts, features and the modifier stack (modeling lane B), 3 for exact cuts, joins and blobs (lane A), 4 for curves and constraints (lane C), 5 for rig tests, characters, targets and clothing (lane D), 2 for inspect and fix (lane F)
}

/// Run a command on the editor host, report a failure in the test output.
struct Driver {
    okay::editor::EditorState ed;
    oked::automation::EditorHost host{ed, "headless"};
    Result Run(const std::string& name, const std::string& params = "{}") {
        Result r = automation::Commands().Run(host, name, J(params));
        if (!r.ok) std::cout << "  (" << name << ": " << r.error.code << " " << r.error.message << ")\n";
        return r;
    }
    const Value* D(const Result& r, const char* k) { return r.data.Get(k); }
};

void TestSceneRoundTrip(Driver& d, const TempDir& tmp) {
    RUN_SUITE("Scene round trip through the editor's state: create, add, set, inspect, undo, redo, save, reload");
    CHECK(d.Run("scene.new", R"({"template":"empty","discard":true})").ok);
    Result r = d.Run("object.create", R"({"kind":"cube","name":"Box","position":{"x":1,"y":2,"z":3}})");
    CHECK(r.ok);
    const std::string id = r.ok ? r.data.Get("id")->string : std::string();
    GameObject* box = d.ed.scene().FindByGuid(id);
    CHECK(box && box->GetComponent<MeshRenderer>() && box->transform->localPosition.y == 2.0f);
    CHECK(d.ed.selected() == box);
    CHECK(d.ed.UndoDepth() == 1);   // one command, one step
    CHECK(d.Run("component.add", R"({"object":"Box","type":"Light"})").ok);
    CHECK(d.ed.scene().FindByGuid(id)->GetComponent<Light>() != nullptr);
    r = d.Run("component.set", R"({"object":"Box","path":"Light.intensity","value":3.5})");
    CHECK(r.ok && r.data.Get("value")->number == 3.5);
    CHECK(PropertyRegistry::GetProperty(*d.ed.scene().FindByGuid(id), "Light.intensity").AsFloat() == 3.5f);
    r = d.Run("component.set", R"({"object":"Box","path":"Light.color","value":{"r":1,"g":0,"b":0,"a":1}})");
    CHECK(r.ok);
    r = d.Run("component.get", R"({"object":"Box","path":"Light.intensity"})");
    CHECK(r.ok && r.data.Get("value")->number == 3.5);
    r = d.Run("object.inspect", "{\"object\":\"" + id + "\"}");
    CHECK(r.ok && r.data.Get("components")->array.size() >= 3);
    bool sawLight = false;
    if (r.ok) for (const Value& c : r.data.Get("components")->array)
        if (c.Get("type")->string == "Light") sawLight = c.Get("properties") && c.Get("properties")->Get("intensity") && c.Get("properties")->Get("intensity")->number == 3.5;
    CHECK(sawLight);
    CHECK(d.ed.UndoDepth() == 4);
    const std::string afterEdits = SceneSerializer::Serialize(d.ed.scene());

    r = d.Run("undo.undo", R"({"steps":2})");   // the colour and the intensity
    CHECK(r.ok && r.data.Get("undone")->number == 2);
    GameObject* again = d.ed.scene().FindByGuid(id);   // undo rebuilt the scene: same GUID, new object
    CHECK(again && again->GetComponent<Light>() && std::fabs(PropertyRegistry::GetProperty(*again, "Light.intensity").AsFloat() - 3.5f) > 0.01f);
    r = d.Run("undo.history");
    CHECK(r.ok && r.data.Get("redo")->array.size() == 2);
    CHECK(d.Run("undo.redo", R"({"steps":2})").ok);
    CHECK(SceneSerializer::Serialize(d.ed.scene()) == afterEdits);

    r = d.Run("transform.set", R"({"object":"Box","position":{"x":0,"y":5,"z":0},"rotation":[0,90,0]})");
    CHECK(r.ok && std::fabs(r.data.Get("rotation")->Get("y")->number - 90) < 0.01);
    r = d.Run("component.call", R"({"object":"Box","component":"Transform","method":"Translate","args":[{"x":1,"y":0,"z":0}]})");
    CHECK(r.ok);
    r = d.Run("transform.get", R"({"object":"Box"})");
    CHECK(r.ok && std::fabs(r.data.Get("worldPosition")->Get("x")->number - 1.0) < 1e-4);
    r = d.Run("component.call", R"({"object":"Box","component":"Transform","method":"NoSuchMethod"})");
    CHECK(!r.ok && r.error.code == automation::code::NotFound);

    // Hierarchy: a child, reparent, duplicate, rename, delete.
    r = d.Run("object.create", R"({"kind":"empty","name":"Holder"})");
    CHECK(r.ok);
    CHECK(d.Run("object.reparent", R"({"object":"Box","parent":"Holder"})").ok);
    CHECK(d.ed.scene().FindByPath("Holder/Box") != nullptr);
    r = d.Run("object.reparent", R"({"object":"Holder","parent":"Holder/Box"})");
    CHECK(!r.ok && r.error.code == automation::code::Refused);
    r = d.Run("object.duplicate", R"({"object":"Holder/Box"})");
    CHECK(r.ok && r.data.Get("name")->string != "Box");
    const std::string copy = r.ok ? r.data.Get("id")->string : std::string();
    CHECK(d.Run("object.rename", "{\"object\":\"" + copy + "\",\"name\":\"Box2\"}").ok);
    r = d.Run("scene.hierarchy", R"({"deep":true})");
    int holderKids = -1, roots = 0;
    if (r.ok) for (const Value& o : r.data.Get("objects")->array) {
        ++roots;
        if (o.Get("name")->string == "Holder") holderKids = (int)o.Get("children")->array.size();
    }
    CHECK(roots == 2 && holderKids == 2);   // the new scene's Main Camera and Holder; Box and its copy under Holder
    r = d.Run("scene.find", R"({"component":"MeshRenderer"})");
    CHECK(r.ok && r.data.Get("count")->number == 2);
    CHECK(d.Run("object.delete", R"({"objects":["Box2"]})").ok);
    CHECK(d.ed.scene().Find("Box2") == nullptr);
    r = d.Run("object.inspect", R"({"object":"Nobody"})");
    CHECK(!r.ok && r.error.code == automation::code::NotFound);
    d.Run("object.create", R"({"kind":"empty","name":"Twin"})");
    d.Run("object.create", R"({"kind":"empty","name":"Twin"})");
    r = d.Run("object.inspect", R"({"object":"Twin"})");
    CHECK(!r.ok && r.error.code == automation::code::Ambiguous && r.error.details.Get("ids")->array.size() == 2);

    // Save, open something else, open it again: the same scene.
    const std::string path = tmp.Sub("round.okayscene");
    CHECK(d.Run("scene.save", "{\"path\":\"" + path + "\"}").ok && fs::exists(path));
    const std::string saved = SceneSerializer::Serialize(d.ed.scene());
    r = d.Run("scene.new", R"({"template":"empty"})");
    CHECK(r.ok);   // just saved: nothing to lose
    CHECK(d.ed.scene().Find("Holder") == nullptr);
    CHECK(d.Run("object.create", R"({"kind":"empty"})").ok);
    r = d.Run("scene.open", "{\"path\":\"" + path + "\"}");
    CHECK(!r.ok && r.error.code == automation::code::Refused);   // unsaved changes protected
    CHECK(d.Run("scene.open", "{\"path\":\"" + path + "\",\"discard\":true}").ok);
    CHECK(SceneSerializer::Serialize(d.ed.scene()) == saved);
    CHECK(d.ed.scene().FindByGuid(id) != nullptr);   // the GUIDs survive the file
    r = d.Run("scene.open", "{\"path\":\"" + tmp.Sub("missing.okayscene") + "\",\"discard\":true}");
    CHECK(!r.ok && r.error.code == automation::code::Failed && d.ed.scene().FindByGuid(id) != nullptr);
}

void TestScriptsAndReflection(Driver& d) {
    RUN_SUITE("Reflection: the shared script table and the generated bindings are reachable");
    Result r = d.Run("api.functions", R"({"filter":"volume"})");
    CHECK(r.ok && r.data.Get("count")->number >= 2);
    r = d.Run("api.classes");
    CHECK(r.ok && r.data.Get("count")->number >= 200);
    r = d.Run("component.describe", R"({"type":"Light"})");
    CHECK(r.ok && r.data.Get("properties")->array.size() >= 3 && r.data.Get("methods")->array.size() >= 1);
    r = d.Run("component.types", R"({"filter":"Rigidbody"})");
    CHECK(r.ok && r.data.Get("count")->number >= 2);
    CHECK(d.Run("script.call", R"({"function":"set_group_volume","args":["Music",0.25]})").ok);
    r = d.Run("script.call", R"({"function":"group_volume","args":["Music"]})");
    CHECK(r.ok && std::fabs(r.data.Get("value")->number - 0.25) < 1e-6);
    d.Run("script.call", R"({"function":"set_group_volume","args":["Music",1]})");
    d.Run("object.create", R"({"kind":"empty","name":"NoBody"})");
    r = d.Run("script.call", R"({"function":"add_force","object":"NoBody","args":[0,5,0]})");
    CHECK(!r.ok && r.error.code == automation::code::Failed && r.error.message.find("Rigidbody") != std::string::npos);
    r = d.Run("script.call", R"({"function":"no_such_function"})");
    CHECK(!r.ok && r.error.code == automation::code::NotFound);
}

void TestPhysicsAndPlay(Driver& d) {
    RUN_SUITE("Physics and Play: raycast, gravity as an undo step, a body falls while play.step runs, Stop restores it");
    CHECK(d.Run("scene.new", R"({"template":"empty","discard":true})").ok);
    CHECK(d.Run("object.create", R"({"kind":"cube","name":"Crate","position":{"x":0,"y":10,"z":0}})").ok);
    Result r = d.Run("physics.raycast", R"({"origin":{"x":0,"y":30,"z":0},"direction":{"x":0,"y":-1,"z":0}})");
    CHECK(r.ok && r.data.Get("hit")->boolean && r.data.Get("name")->string == "Crate");
    CHECK(r.ok && std::fabs(r.data.Get("point")->Get("y")->number - 10.5) < 0.05);
    r = d.Run("physics.raycast", R"({"origin":{"x":50,"y":30,"z":0},"direction":{"x":0,"y":-1,"z":0}})");
    CHECK(r.ok && !r.data.Get("hit")->boolean);
    r = d.Run("physics.overlap", R"({"center":{"x":0,"y":10,"z":0},"radius":1})");
    CHECK(r.ok && r.data.Get("count")->number == 1);
    const int depth = d.ed.UndoDepth();
    r = d.Run("physics.settings", R"({"gravity":{"x":0,"y":-20,"z":0}})");
    CHECK(r.ok && d.ed.scene().physics3D().gravity.y == -20.0f && d.ed.UndoDepth() == depth + 1);
    CHECK(d.Run("undo.undo").ok && std::fabs(d.ed.scene().physics3D().gravity.y + 9.81f) < 1e-4f);
    CHECK(d.Run("component.add", R"({"object":"Crate","type":"Rigidbody3D"})").ok);

    r = d.Run("play.step");
    CHECK(!r.ok && r.error.code == automation::code::Refused);   // not playing
    CHECK(d.Run("play.start").ok && d.ed.isPlaying());
    r = d.Run("component.set", R"({"object":"Crate","path":"Light.intensity","value":1})");
    CHECK(!r.ok && r.error.code == automation::code::Refused);   // edits refused while playing
    r = d.Run("play.step", R"({"frames":30,"keys":["w"],"tap":["space"]})");
    CHECK(r.ok && r.data.Get("frames")->number == 30);
    r = d.Run("physics.bodies");
    double y = 99;
    if (r.ok) for (const Value& b : r.data.Get("bodies")->array) if (b.Get("name")->string == "Crate") y = b.Get("position")->Get("y")->number;
    CHECK(y < 9.5);   // half a second of gravity
    r = d.Run("play.step", R"({"keys":["not a key"]})");
    CHECK(!r.ok && r.error.code == automation::code::InvalidParams);
    CHECK(d.Run("play.stop").ok && !d.ed.isPlaying());
    r = d.Run("transform.get", R"({"object":"Crate"})");
    CHECK(r.ok && std::fabs(r.data.Get("position")->Get("y")->number - 10.0) < 1e-4);   // Stop put the edit scene back
}

void TestAnimationModelUi(Driver& d) {
    RUN_SUITE("Animation, modeling and UI: keys and samples, a mesh tool as one undo step, a widget laid out on screen");
    CHECK(d.Run("scene.new", R"({"template":"empty","discard":true})").ok);
    CHECK(d.Run("object.create", R"({"kind":"cube","name":"Mover"})").ok);
    CHECK(d.Run("anim.set_key", R"({"object":"Mover","track":"position.x","time":0,"value":0})").ok);
    CHECK(d.Run("anim.set_key", R"({"object":"Mover","track":"position.x","time":2,"value":10})").ok);
    Result r = d.Run("anim.sample", R"({"object":"Mover","time":1})");
    CHECK(r.ok && std::fabs(r.data.Get("position")->Get("x")->number - 5.0) < 1.0);
    r = d.Run("anim.list");
    CHECK(r.ok && r.data.Get("clips")->array.size() == 1 && r.data.Get("clips")->array[0].Get("length")->number == 2);

    GameObject* mover = d.ed.scene().Find("Mover");
    const int tris = mover->GetComponent<MeshRenderer>()->mesh.TriangleCount();
    r = d.Run("model.ops");
    CHECK(r.ok && r.data.Get("ops")->array.size() >= 10);
    const std::string plain = SceneSerializer::Serialize(d.ed.scene());
    r = d.Run("model.apply", R"({"object":"Mover","op":"shape.subdivide"})");
    CHECK(r.ok && r.data.Get("changed")->boolean && r.data.Get("mesh")->Get("triangles")->number == tris * 4);
    CHECK(SceneSerializer::Serialize(d.ed.scene()) != plain);   // the edited mesh is part of the scene (saved, and undone with it)
    CHECK(d.Run("undo.undo").ok);
    CHECK(d.ed.scene().Find("Mover")->GetComponent<MeshRenderer>()->mesh.TriangleCount() == tris);   // the mesh is in the scene text
    r = d.Run("model.apply", R"({"object":"Mover","op":"push.out"})");
    CHECK(!r.ok && r.error.code == automation::code::Failed);   // needs faces
    CHECK(d.Run("model.apply", R"({"object":"Mover","op":"push.out","faces":[0]})").ok);
    r = d.Run("model.info", R"({"object":"Mover"})");
    CHECK(r.ok && r.data.Get("triangles")->number > tris);

    r = d.Run("ui.create", R"({"type":"UIButton","name":"Play","text":"Play","position":{"x":40,"y":60,"z":0},"size":{"x":200,"y":50,"z":0}})");
    CHECK(r.ok && r.data.Get("set")->array.size() >= 1);
    r = d.Run("ui.tree", R"({"width":1280,"height":720})");
    bool found = false;
    if (r.ok) for (const Value& w : r.data.Get("widgets")->array)
        if (w.Get("name")->string == "Play") found = w.Get("w")->number > 1 && w.Get("type")->string == "UIButton";
    CHECK(found);
    r = d.Run("ui.create", R"({"type":"Light"})");
    CHECK(!r.ok);
}

/// The modeling commands through the table on the editor's state: what the mesh-only halves (tests/test_model_commands.cpp)
/// cannot show: the object, one undo step for a whole list, the collider refit, Shape editing, files in a project.
void TestModeling(Driver& d, const TempDir& tmp) {
    RUN_SUITE("Modeling commands: real sizes, read-back, steps as one undo step, collider refit, templates, Model Files");
    CHECK(d.Run("scene.new", R"({"template":"empty","discard":true})").ok);
    auto meshOf = [&](const char* name) -> Mesh* {
        GameObject* g = d.ed.scene().Find(name);
        auto* mr = g ? g->GetComponent<MeshRenderer>() : nullptr;
        return mr ? &mr->mesh : nullptr;
    };
    auto topOf = [&](const char* name) { Vec3 lo{0, 0, 0}, hi{0, 0, 0}; if (Mesh* m = meshOf(name)) m->Bounds(lo, hi); return hi.y; };
    auto collider = [&](const char* name) { GameObject* g = d.ed.scene().Find(name); return g ? g->GetComponent<BoxCollider3D>() : nullptr; };

    Result r = d.Run("model.shape", R"({"kind":"box","width":2,"height":3,"depth":4,"name":"House","position":{"x":0,"y":1.5,"z":0}})");
    CHECK(r.ok && meshOf("House") && meshOf("House")->TriangleCount() == 12 && d.ed.selected() == d.ed.scene().Find("House"));
    CHECK(d.ed.scene().Find("House") && d.ed.scene().Find("House")->transform->localPosition.y == 1.5f);
    CHECK(collider("House") && std::fabs(collider("House")->size.x - 2.0f) < 1e-4f && std::fabs(collider("House")->size.y - 3.0f) < 1e-4f && std::fabs(collider("House")->size.z - 4.0f) < 1e-4f);
    int depth = d.ed.UndoDepth();

    r = d.Run("model.faces", R"({"object":"House"})");
    CHECK(r.ok && r.data.Get("totalFaces")->number == 6 && r.data.Get("faces")->array.size() == 6);
    r = d.Run("model.pick", R"({"object":"House","rule":{"side":"+y"}})");
    CHECK(r.ok && r.data.Get("triangles")->array.size() == 2);
    CHECK(d.ed.UndoDepth() == depth);   // reading changes nothing

    r = d.Run("model.apply", R"({"object":"House","op":"push_out","pick":{"side":"+y"},"args":{"distance":1.5}})");
    CHECK(r.ok && r.data.Get("changed")->boolean && r.data.Get("colliderRefitted")->boolean && r.data.Get("problems")->array.empty());
    CHECK(std::fabs(topOf("House") - 3.0f) < 1e-4f && d.ed.UndoDepth() == depth + 1);
    CHECK(collider("House") && std::fabs(collider("House")->size.y - 4.5f) < 1e-4f);   // the collider follows the new bounds
    CHECK(d.Run("undo.undo").ok);
    CHECK(std::fabs(topOf("House") - 1.5f) < 1e-4f && meshOf("House") && meshOf("House")->TriangleCount() == 12);

    // Four steps are ONE undo step; one Undo takes all four back.
    depth = d.ed.UndoDepth();
    r = d.Run("model.apply", R"({"object":"House","steps":[
        {"op":"push_out","pick":{"side":"+y"},"args":{"distance":1}},
        {"op":"inset","pick":{"side":"+z"},"args":{"width":0.4}},
        {"op":"stretch","args":{"axis":"x","factor":2}},
        {"op":"ground"}]})");
    CHECK(r.ok && r.data.Get("steps")->array.size() == 4 && d.ed.UndoDepth() == depth + 1);
    CHECK(meshOf("House") && meshOf("House")->TriangleCount() > 12);
    CHECK(d.Run("undo.undo").ok);
    CHECK(meshOf("House") && meshOf("House")->TriangleCount() == 12 && std::fabs(topOf("House") - 1.5f) < 1e-4f);

    // A refused step keeps none of the steps; hostile input fails with a reason and changes nothing.
    const std::string before = SceneSerializer::Serialize(d.ed.scene());
    r = d.Run("model.apply", R"({"object":"House","steps":[{"op":"push_out","pick":{"side":"+y"}},{"op":"grid_array","args":{"count_x":100,"count_y":100,"count_z":100}}]})");
    CHECK(!r.ok && r.error.code == automation::code::Failed);
    r = d.Run("model.apply", R"({"object":"House","op":"push_out","faces":[1e300]})");
    CHECK(!r.ok && r.error.code == automation::code::Failed);
    r = d.Run("model.apply", R"({"object":"House","op":"no_such_thing"})");
    CHECK(!r.ok && r.error.code == automation::code::InvalidParams);
    r = d.Run("model.apply", R"({"object":"Nobody","op":"ground"})");
    CHECK(!r.ok && r.error.code == automation::code::NotFound);
    CHECK(SceneSerializer::Serialize(d.ed.scene()) == before);

    // An object in Shape editing is left alone (the editor program says which one that is).
    static GameObject* s_editing = nullptr;
    s_editing = d.ed.scene().Find("House");
    oked::automation::ShapeEditedObject() = []() -> GameObject* { return s_editing; };
    r = d.Run("model.apply", R"({"object":"House","op":"ground"})");
    CHECK(!r.ok && r.error.code == automation::code::Refused && r.error.message.find("Shape editing") != std::string::npos);
    oked::automation::ShapeEditedObject() = nullptr;
    s_editing = nullptr;

    // The older ids, the report and the guide.
    CHECK(d.Run("model.apply", R"({"object":"House","op":"push.out","faces":[0]})").ok);
    CHECK(d.Run("model.apply", R"({"object":"House","op":"shape.subdiv_+_smooth"})").ok);
    r = d.Run("model.check", R"({"object":"House"})");
    CHECK(r.ok && r.data.Get("checks")->array.size() == 12);
    r = d.Run("model.info", R"({"object":"House"})");
    CHECK(r.ok && r.data.Get("faces")->number > 6 && r.data.Get("text")->string.size() > 5);
    r = d.Run("model.guide");
    CHECK(r.ok && r.data.Get("text")->string.find("+y is up") != std::string::npos);
    r = d.Run("model.ops", R"({"op":"push_out"})");
    CHECK(r.ok && r.data.Get("op")->Get("settings")->array.size() == 3);

    // Guided templates. With no project the model is made but its design is not kept with it.
    r = d.Run("model.template.list");
    CHECK(r.ok && r.data.Get("templates")->array.size() >= 3);
    r = d.Run("model.template.make", R"({"template":"fence","seed":7,"name":"FenceA"})");
    CHECK(r.ok && !r.data.Get("followsTemplate")->boolean);
    Result again = d.Run("model.template.make", R"({"template":"fence","seed":7,"name":"FenceB"})");
    CHECK(r.ok && again.ok && r.data.Get("vertices")->number == again.data.Get("vertices")->number && r.data.Get("vertices")->number > 8);
    r = d.Run("model.template.check", R"({"template":"fence","seed":7})");
    CHECK(r.ok && r.data.Get("ok")->boolean);
    r = d.Run("model.template.set", R"({"object":"FenceA","setting":"detail","value":0})");
    CHECK(!r.ok && r.error.code == automation::code::Refused);   // it follows no template

    // In a project the Model File and the design are saved, and the design can be changed and varied afterwards.
    const std::string project = tmp.Sub("model_project");
    fs::create_directories(project + "/Assets");
    d.ed.setProjectDir(project);
    r = d.Run("model.template.make", R"({"template":"fence","name":"FenceC","values":{"detail":1}})");
    CHECK(r.ok && r.data.Get("followsTemplate")->boolean);
    const std::string file = r.ok && r.data.Get("file") ? r.data.Get("file")->string : std::string();
    CHECK(!file.empty() && fs::exists(file) && fs::exists(modeling::guided::SidecarPath(file)));
    r = d.Run("model.template.check", R"({"object":"FenceC"})");
    CHECK(r.ok && r.data.Get("ok")->boolean);
    const std::size_t fenceVerts = meshOf("FenceC") ? meshOf("FenceC")->vertices.size() : 0;
    depth = d.ed.UndoDepth();
    r = d.Run("model.template.set", R"({"object":"FenceC","setting":"length","value":12})");
    CHECK(r.ok && d.ed.UndoDepth() == depth + 1 && meshOf("FenceC") && meshOf("FenceC")->vertices.size() > fenceVerts);   // a longer fence has more posts
    r = d.Run("model.template.set", R"({"object":"FenceC","setting":"no_such_setting","value":1})");
    CHECK(!r.ok && r.error.code == automation::code::InvalidParams);
    CHECK(d.Run("model.template.randomise", R"({"object":"FenceC","seed":3})").ok);
    r = d.Run("model.save", R"({"object":"House","name":"house part"})");
    CHECK(r.ok && fs::exists(r.data.Get("file")->string));
    r = d.Run("model.parts");
    CHECK(r.ok && r.data.Get("total")->number >= 2);
    r = d.Run("model.parts", R"({"filter":"house"})");
    CHECK(r.ok && r.data.Get("parts")->array.size() == 1);
    d.ed.setProjectDir("");
}

void TestScreenshotLogValidate(Driver& d, const TempDir& tmp) {
    RUN_SUITE("Screenshot from the software renderer, the log ring, the Problems checks");
    CHECK(d.Run("scene.new", R"({"template":"3d","discard":true})").ok);
    const std::string png = tmp.Sub("shot.png");
    Result r = d.Run("viewport.screenshot", "{\"width\":160,\"height\":90,\"path\":\"" + png + "\",\"inline\":true}");
    CHECK(r.ok && r.data.Get("width")->number == 160 && r.data.Get("height")->number == 90);
    CHECK(r.ok && r.data.Get("drawnPixels")->number > 100);   // the ground and the cube are there
    CHECK(r.attachments.size() == 1 && r.attachments[0].mimeType == "image/png" && r.attachments[0].base64.size() > 100);
    std::ifstream f(png, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    CHECK(bytes.size() > 33 && bytes.compare(1, 3, "PNG") == 0);
    if (bytes.size() > 24) {   // IHDR width and height, big-endian
        auto be = [&](std::size_t at) { return ((unsigned char)bytes[at] << 24) | ((unsigned char)bytes[at + 1] << 16) | ((unsigned char)bytes[at + 2] << 8) | (unsigned char)bytes[at + 3]; };
        CHECK(be(16) == 160 && be(20) == 90);
    }
    d.ed.view3D = true;
    r = d.Run("viewport.screenshot", "{\"view\":\"editor\",\"width\":64,\"height\":64,\"path\":\"" + tmp.Sub("editor.png") + "\"}");
    CHECK(r.ok && r.data.Get("drawnPixels")->number > 0);
    r = d.Run("viewport.screenshot", "{\"view\":\"custom\",\"eye\":{\"x\":0,\"y\":500,\"z\":0.01},\"target\":{\"x\":0,\"y\":0,\"z\":0},"
                                     "\"width\":32,\"height\":32,\"path\":\"" + tmp.Sub("top.png") + "\"}");
    CHECK(r.ok);
    r = d.Run("viewport.screenshot", R"({"camera":"Nobody"})");
    CHECK(!r.ok && r.error.code == automation::code::NotFound);

    Log::Warning("automation test marker 4711");
    r = d.Run("log.read", R"({"level":"warning"})");
    bool seen = false;
    std::uint64_t last = 0;
    if (r.ok) { for (const Value& l : r.data.Get("lines")->array) if (l.Get("text")->string.find("marker 4711") != std::string::npos) seen = true; last = (std::uint64_t)r.data.Get("last")->number; }
    CHECK(seen && last > 0);
    r = d.Run("log.read", "{\"after\":" + std::to_string(last) + "}");
    CHECK(r.ok && r.data.Get("lines")->array.empty());
    r = d.Run("scene.validate");
    CHECK(r.ok && r.data.Get("ok"));
    r = d.Run("automation.host");
    CHECK(r.ok && r.data.Get("kind")->string == "headless" && r.data.Get("editor")->boolean);
}

void TestVisualScripts(Driver& d, const TempDir& tmp) {
    RUN_SUITE("Visual scripts: a graph made, wired and checked through the editor's model; Undo puts the file back");
    const std::string g = tmp.Sub("Mover.okayvs");
    Result r = d.Run("vs.create", "{\"graph\":\"" + g + "\"}");
    CHECK(r.ok && fs::exists(g));
    r = d.Run("vs.add_node", "{\"graph\":\"" + g + "\",\"type\":\"OnStart\"}");
    CHECK(r.ok);
    const int start = r.ok ? (int)r.data.Get("node")->number : -1;
    r = d.Run("vs.add_node", "{\"graph\":\"" + g + "\",\"type\":\"Print\"}");
    const int print = r.ok ? (int)r.data.Get("node")->number : -1;
    r = d.Run("vs.add_node", "{\"graph\":\"" + g + "\",\"type\":\"Const\",\"arg\":\"5\"}");
    const int num = r.ok ? (int)r.data.Get("node")->number : -1;
    r = d.Run("vs.connect", "{\"graph\":\"" + g + "\",\"kind\":\"exec\",\"from\":" + std::to_string(start) + ",\"pin\":0,\"to\":" + std::to_string(print) + "}");
    CHECK(r.ok && r.data.Get("errors")->number == 0);
    r = d.Run("vs.connect", "{\"graph\":\"" + g + "\",\"kind\":\"data\",\"from\":" + std::to_string(num) + ",\"pin\":0,\"to\":" + std::to_string(print) + ",\"toPin\":1}");
    CHECK(r.ok);
    r = d.Run("vs.connect", "{\"graph\":\"" + g + "\",\"kind\":\"exec\",\"from\":" + std::to_string(print) + ",\"pin\":7,\"to\":" + std::to_string(start) + "}");
    CHECK(!r.ok && r.error.code == automation::code::Refused);
    r = d.Run("vs.inspect", "{\"graph\":\"" + g + "\"}");
    CHECK(r.ok && r.data.Get("nodes")->array.size() == 3 && r.data.Get("exec")->array.size() == 1 && r.data.Get("data")->array.size() == 1);
    const std::string wired = [&] { std::ifstream f(g); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); }();
    CHECK(d.Run("vs.remove_node", "{\"graph\":\"" + g + "\",\"node\":" + std::to_string(num) + "}").ok);
    CHECK(d.Run("undo.undo").ok);   // the file edit was an editor undo step
    const std::string back = [&] { std::ifstream f(g); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); }();
    CHECK(back == wired);
    r = d.Run("vs.node_types", R"({"filter":"Translate"})");
    CHECK(r.ok && r.data.Get("count")->number >= 1);
    r = d.Run("vs.add_node", "{\"graph\":\"" + g + "\",\"type\":\"NoSuchNode\"}");
    CHECK(!r.ok && r.error.code == automation::code::NotFound);

    // vs.build (OkayBuilder, docs/design/okaybuilder.md): a setup becomes framed parts below the graph's blocks, one undo step; a
    // setup with a problem changes nothing.
    const std::string before = [&] { std::ifstream f(g); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); }();
    r = d.Run("vs.build", "{\"graph\":\"" + g + "\",\"setup\":\"okaybuilder 1 setup\\nuse coin okay.core/pickup.score\\nset coin points 4\\n\"}");
    CHECK(r.ok && r.data.Get("sections") && r.data.Get("sections")->array.size() == 2 && r.data.Get("errors")->number == 0);
    CHECK(r.ok && r.data.Get("parts")->array.size() == 2 && r.data.Get("needs")->array.size() == 2);   // Audio and Trigger
    const std::string built = [&] { std::ifstream f(g); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); }();
    CHECK(built.find("#ob section s2 okay.core/pickup.score 1") != std::string::npos && built.find("AddSceneVar score") != std::string::npos);
    r = d.Run("vs.build", "{\"graph\":\"" + g + "\",\"setup\":\"okaybuilder 1 setup\\nuse a okay.core/move.keys\\nuse b okay.core/move.keys\\n\"}");
    CHECK(!r.ok && r.error.code == automation::code::Refused && r.error.message.find("already used by") != std::string::npos);
    const std::string still = [&] { std::ifstream f(g); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); }();
    CHECK(still == built);
    CHECK(d.Run("undo.undo").ok);
    const std::string undone = [&] { std::ifstream f(g); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); }();
    CHECK(undone == before);

    // OkayBuilder Stage 4 (design note 7.4, 11.5): with an object, the parts a setup needs go on it in the same undo step as the
    // graph (Undo takes both back: the object is as it was); vs.build_section changes one part and keeps a hand edit, its preview
    // changes nothing, and the change is one undo step.
    auto readAll = [](const std::string& p) { std::ifstream f(p, std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); };
    r = d.Run("object.create", R"({"kind":"empty","name":"Coin"})");
    CHECK(r.ok);
    const std::string coinId = r.ok ? r.data.Get("id")->string : std::string();
    const std::string g2 = tmp.Sub("Coin.okayvs");
    CHECK(d.Run("vs.create", "{\"graph\":\"" + g2 + "\"}").ok);
    const std::string blank = readAll(g2);
    const std::string coinBefore = d.ed.scene().FindByGuid(coinId) ? SceneSerializer::SerializeObject(*d.ed.scene().FindByGuid(coinId)) : std::string();
    const std::string coinSetup = "{\"graph\":\"" + g2 + "\",\"object\":\"Coin\",\"setup\":\"okaybuilder 1 setup\\nuse coin okay.core/pickup.score\\n\"}";
    r = d.Run("vs.build", coinSetup);
    CHECK(r.ok && r.data.Get("added") && r.data.Get("added")->array.size() == 2);
    GameObject* coinGo = d.ed.scene().FindByGuid(coinId);
    CHECK(coinGo && okay::vs::builder::PartsOn(*coinGo) == (std::set<std::string>{"Audio", "Trigger"}));
    CHECK(d.Run("undo.undo").ok);
    coinGo = d.ed.scene().FindByGuid(coinId);
    CHECK(coinGo && SceneSerializer::SerializeObject(*coinGo) == coinBefore && readAll(g2) == blank);
    CHECK(d.Run("undo.redo").ok);
    coinGo = d.ed.scene().FindByGuid(coinId);
    CHECK(coinGo && okay::vs::builder::PartsOn(*coinGo).size() == 2 && readAll(g2) != blank);
    {   // a hand edit: the points block gives 7
        vs::VsEditGraph hg;
        CHECK(hg.load(g2));
        for (auto& n : hg.nodes) if (n.type == "AddSceneVar") n.pinDefault[0] = "7";
        CHECK(hg.save(g2));
    }
    const std::string handEdited = readAll(g2);
    r = d.Run("vs.build_section", "{\"graph\":\"" + g2 + "\",\"action\":\"list\"}");
    CHECK(r.ok && r.data.Get("sections") && r.data.Get("sections")->array.size() == 2);
    bool sawEdit = false;
    if (r.ok) for (const Value& s : r.data.Get("sections")->array) for (const Value& e : s.Get("edits")->array) if (e.Get("key")->string == "add.pin.Amount") sawEdit = true;
    CHECK(sawEdit);
    const std::string change = "{\"graph\":\"" + g2 + "\",\"section\":\"s2\",\"answers\":{\"points\":3,\"sound\":\"no\"},\"action\":";
    r = d.Run("vs.build_section", change + "\"preview\"}");
    bool asked = false;
    if (r.ok) for (const Value& row : r.data.Get("rows")->array) if (row.Get("kind")->string == "ask" && row.Get("key")->string == "add.pin.Amount") asked = true;
    CHECK(r.ok && asked && readAll(g2) == handEdited);
    r = d.Run("vs.build_section", change + "\"change\"}");
    const std::string changed = readAll(g2);
    CHECK(r.ok && changed.find("PlaySound") == std::string::npos && changed.find("set coin") == std::string::npos);
    CHECK(changed.find("\"points=3;sound=no;who=anything\"") != std::string::npos && changed.find("default ") != std::string::npos);
    {
        vs::VsEditGraph cg; cg.fromText(changed);
        int amount7 = 0;
        for (const auto& n : cg.nodes) if (n.type == "AddSceneVar" && n.pinDefault.count(0) && n.pinDefault.at(0) == "7") ++amount7;
        CHECK(amount7 == 1);
    }
    CHECK(d.Run("undo.undo").ok && readAll(g2) == handEdited);
    r = d.Run("vs.build_section", "{\"graph\":\"" + g2 + "\",\"section\":\"s9\",\"action\":\"rebuild\"}");
    CHECK(!r.ok && r.error.code == automation::code::Refused && readAll(g2) == handEdited);
}

void TestMcp(Driver& d, const TempDir& tmp) {
    RUN_SUITE("MCP over JSON-RPC 2.0: initialize, tools/list, tools/call, notifications, errors, batches");
    automation::McpServer s(automation::Commands(), d.host);
    std::string a = s.Handle(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"test","version":"1"}}})");
    Value v = J(a);
    CHECK(v.Get("id") && v.Get("id")->number == 1 && v.Get("result"));
    CHECK(v.Get("result") && v.Get("result")->Get("protocolVersion")->string == "2025-06-18");
    CHECK(v.Get("result") && v.Get("result")->Get("capabilities")->Get("tools"));
    CHECK(s.Handle(R"({"jsonrpc":"2.0","method":"notifications/initialized"})").empty());
    v = J(s.Handle(R"({"jsonrpc":"2.0","id":"x","method":"initialize","params":{"protocolVersion":"1999-01-01"}})"));
    CHECK(v.Get("result") && v.Get("result")->Get("protocolVersion")->string == "2025-06-18");   // ours, for a version we do not know
    v = J(s.Handle(R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})"));
    const Value* tools = v.Get("result") ? v.Get("result")->Get("tools") : nullptr;
    CHECK(tools && tools->array.size() == automation::Commands().Size());
    bool named = false;
    if (tools) for (const Value& t : tools->array) {
        const std::string& n = t.Get("name")->string;
        for (char c : n) if (!(std::isalnum((unsigned char)c) || c == '_' || c == '-')) { CHECK(false); break; }
        if (n == "scene_hierarchy") named = t.Get("inputSchema") && t.Get("annotations")->Get("readOnlyHint")->boolean;
    }
    CHECK(named);
    v = J(s.Handle(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"scene_info","arguments":{}}})"));
    const Value* res = v.Get("result");
    CHECK(res && !res->Get("isError")->boolean && res->Get("structuredContent")->Get("ok")->boolean);
    CHECK(res && res->Get("content")->array[0].Get("type")->string == "text");
    v = J(s.Handle(R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"object_inspect","arguments":{"object":"Nobody"}}})"));
    res = v.Get("result");
    CHECK(res && res->Get("isError")->boolean && res->Get("structuredContent")->Get("error")->Get("code")->string == "not_found");
    v = J(s.Handle(R"({"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"no_such_tool"}})"));
    CHECK(v.Get("error") && v.Get("error")->Get("code")->number == -32602);
    v = J(s.Handle(R"({"jsonrpc":"2.0","id":6,"method":"resources/subscribe"})"));
    CHECK(v.Get("error") && v.Get("error")->Get("code")->number == -32601);
    v = J(s.Handle("{not json"));
    CHECK(v.Get("error") && v.Get("error")->Get("code")->number == -32700 && v.Get("id")->IsNull());
    v = J(s.Handle(R"({"id":7,"method":"ping"})"));
    CHECK(v.Get("error") && v.Get("error")->Get("code")->number == -32600);
    v = J(s.Handle(R"([{"jsonrpc":"2.0","id":8,"method":"ping"},{"jsonrpc":"2.0","method":"notifications/x"},{"jsonrpc":"2.0","id":9,"method":"ping"}])"));
    CHECK(v.IsArray() && v.array.size() == 2);
    v = J(s.Handle("{\"jsonrpc\":\"2.0\",\"id\":10,\"method\":\"tools/call\",\"params\":{\"name\":\"viewport_screenshot\",\"arguments\":"
                   "{\"width\":32,\"height\":32,\"inline\":true,\"path\":\"" + tmp.Sub("mcp.png") + "\"}}}"));
    res = v.Get("result");
    CHECK(res && res->Get("content")->array.size() == 2 && res->Get("content")->array[1].Get("type")->string == "image");
}

void TestLink(Driver& d, const TempDir& tmp) {
    RUN_SUITE("The editor link: 127.0.0.1, a token file only this user reads, wrong tokens closed, MCP through it");
    const std::string info = tmp.Sub("link/editor_link.json");
    automation::LinkServer server;
    std::string err;
    CHECK(server.Start(info, "project-x", &err));
    if (!server.Running()) { std::cout << "  link did not start: " << err << "\n"; return; }
    automation::LinkInfo li;
    CHECK(automation::ReadLinkInfo(info, li, &err) && li.port == server.Port() && li.token == server.Token() && li.token.size() == 64 && li.project == "project-x");
#if !defined(_WIN32)
    struct stat st{};
    CHECK(::stat(info.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600);
#endif
    automation::McpServer mcp(automation::Commands(), d.host);
    auto pump = [&] { server.Poll([&](int, const std::string& line) { return mcp.Handle(line); }); };

    automation::LinkClient bad;
    CHECK(!bad.Connect(li.port, std::string(64, '0'), &err, 2000, pump));   // a wrong token is turned away
    automation::LinkClient good;
    CHECK(good.Connect(li.port, li.token, &err, 2000, pump));
    CHECK(server.Clients() == 1);
    CHECK(good.Send(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"automation_host"}})"));
    std::string line;
    CHECK(good.Receive(line, 3000, pump));
    Value v = J(line);
    CHECK(v.Get("result") && v.Get("result")->Get("structuredContent")->Get("data")->Get("kind")->string == "headless");
    CHECK(good.Send(R"({"jsonrpc":"2.0","method":"notifications/initialized"})"));   // no answer comes for it
    CHECK(good.Send(R"({"jsonrpc":"2.0","id":2,"method":"ping"})"));
    CHECK(good.Receive(line, 3000, pump) && J(line).Get("id")->number == 2);
    good.Close();
    for (int i = 0; i < 20 && server.Clients() > 0; ++i) pump();
    CHECK(server.Clients() == 0);
    server.Stop();
    CHECK(!fs::exists(info));   // the token file goes with the link
    CHECK(!automation::ReadLinkInfo(info, li, &err));

    // The editor's own frame hook: off by default, on by the flag, and it answers between frames.
#if defined(_WIN32)
    _putenv_s("OKAY_AUTOMATION_LINK_FILE", info.c_str());
#else
    setenv("OKAY_AUTOMATION_LINK_FILE", info.c_str(), 1);
#endif
    CHECK(!oked::automation::LinkFlag());
    oked::automation::LinkFrame(d.ed);
    CHECK(!fs::exists(info));
    oked::automation::LinkFlag() = true;
    oked::automation::LinkFrame(d.ed);
    CHECK(fs::exists(info) && oked::automation::LinkStatus().find("on (port") != std::string::npos);
    CHECK(automation::ReadLinkInfo(info, li, &err));
    automation::LinkClient c;
    CHECK(c.Connect(li.port, li.token, &err, 2000, [&] { oked::automation::LinkFrame(d.ed); }));
    CHECK(c.Send(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"editor_selection"}})"));
    CHECK(c.Receive(line, 3000, [&] { oked::automation::LinkFrame(d.ed); }) && J(line).Get("result"));
    oked::automation::LinkFlag() = false;
    oked::automation::LinkFrame(d.ed);
    CHECK(!fs::exists(info));
}

// ---- Ops: every menu item a command -------------------------------------------------------------------------------

/// Every Item and Toggle of `es` (the ops list them; notes and per-project prefab entries are not ops).
void ItemIds(const std::vector<oked::menubar::Entry>& es, std::vector<std::string>& out) {
    oked::menubar::Walk(es, [&](const oked::menubar::Entry& e, int) {
        if ((e.kind != oked::menubar::Kind::Item && e.kind != oked::menubar::Kind::Toggle) || e.id.empty()) return;
        if (e.id.find(':') != std::string::npos) return;
        auto ends = [&](const std::string& t) { return e.id.size() > t.size() && e.id.compare(e.id.size() - t.size(), t.size(), t) == 0; };
        if (ends(".none") || ends(".more")) return;
        out.push_back(e.id);
    });
}

void TestOps(Driver& d) {
    RUN_SUITE("Ops: every menu item is a command (op.<id>), runs the click's code, refuses greyed-out items, needs_ui for dialogs");
    automation::Registry& all = automation::Commands();
    // 1. Every item of every menu model is an op: the menu bar, the Hierarchy's three menus, GameObject > UI, the Scene view's.
    std::vector<std::string> ids;
    oked::menubar::State ms; ms.selectedCount = 1; ms.objectCount = 1; ms.canUndo = ms.canRedo = true; ms.clipboardHasObject = true; ms.recentCount = 1; ms.scenePath = "a";
    for (const oked::menubar::Top& t : oked::menubar::TopMenus()) ItemIds(oked::menubar::BuildMenu(t.id, ms), ids);
    oked::hiermenu::RowState rs; rs.childCount = 1; rs.hasParent = true; rs.inPrefab = true; rs.modelTools = true; rs.clipboardHasObject = true;
    ItemIds(oked::hiermenu::RowMenu(rs), ids);
    oked::hiermenu::EmptyState es; es.objectCount = 1; es.selectedCount = 1; es.clipboardHasObject = true;
    ItemIds(oked::hiermenu::EmptyMenu(es), ids);
    ItemIds(oked::hiermenu::CreatePopup(es), ids);
    ItemIds(oked::uimenu::UIMenuFull(oked::menuactions::UIScreenGroups()), ids);
    int missing = 0;
    for (const std::string& id : ids)
        if (!all.Find(oked::automation::OpCommandName(id))) { std::cout << "  no op for menu item " << id << "\n"; ++missing; }
    CHECK(missing == 0);
    CHECK(ids.size() > 250);
    CHECK(oked::automation::OpCount() > 250);
    int registered = 0;
    for (const automation::Command* k : all.List("op.")) if (k->name != "op.list" && k->name != "op.run") ++registered;
    std::cout << "  ops: " << oked::automation::OpCount() << " menu items, " << registered << " op commands, " << all.Size() << " commands in all\n";
    CHECK(registered == oked::automation::OpCount());
    // A plain copy of a richer command is an alias of it (rule 19c), not a second handler.
    CHECK(all.Find("op.edit.undo") && all.Find("op.edit.undo")->aliasOf == "undo.undo");
    CHECK(all.Find("op.go.empty") && all.Find("op.go.empty")->aliasOf == "object.create");
    CHECK(all.Find("op.scene.duplicate") && all.Find("op.scene.duplicate")->aliasOf == "op.h.duplicate");

    // 2. A new entry in a menu model is an op with no other code: it shows in MCP's tools/list and runs.
    int pinged = 0;
    oked::automation::AddOpMenu({"test.menu", "a test menu", false, [](okay::editor::EditorState&, GameObject*, bool) {
        std::vector<oked::menubar::Entry> m;
        m.push_back(oked::menubar::Sub("test", "Test", {oked::menubar::Item("test.ping", "Ping", "", "A test entry added to a model.")}));
        return m;
    }});
    CHECK(oked::automation::RefreshOps(all) == 1);
    {
        automation::McpServer s(all, d.host);
        const Value v = J(s.Handle(R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})"));
        bool listed = false;
        if (const Value* t = v.Get("result") ? v.Get("result")->Get("tools") : nullptr)
            for (const Value& tool : t->array) if (tool.Get("name")->string == "op_test_ping") listed = tool.Get("description")->string.find("Test > Ping") != std::string::npos;
        CHECK(listed);
    }
    oked::automation::Hooks().run = [&pinged](okay::editor::EditorState&, const std::string& menu, const std::string& id, GameObject*) {
        if (menu != "test.menu") return false;
        pinged += id == "test.ping";
        return true;
    };
    CHECK(d.Run("op.test.ping").ok && pinged == 1);
    oked::automation::Hooks().run = nullptr;
    CHECK(d.Run("op.run", R"({"id":"test.ping"})").error.code == "unavailable");   // no host runs it now: said plainly

    // 3. Ops run the menus' own code, one undo step each, and undo.
    Result r = d.Run("scene.new", R"({"template":"empty","discard":true})");
    CHECK(r.ok && d.Run("object.create", R"({"name":"Box","kind":"cube","position":[0,2,0]})").ok);
    const int depth0 = d.ed.UndoDepth();
    r = d.Run("op.go.emptychild");   // GameObject > Create Empty Child, on the selected Box
    CHECK(r.ok);
    GameObject* box = d.ed.scene().Find("Box");
    CHECK(box && box->transform->ChildCount() == 1 && d.ed.UndoDepth() == depth0 + 1);
    CHECK(d.Run("undo.undo").ok);
    box = d.ed.scene().Find("Box");
    CHECK(box && box->transform->ChildCount() == 0);
    r = d.Run("op.h.tf.resetpos", R"({"object":"Box"})");   // the Hierarchy row's Transform > Reset Position
    box = d.ed.scene().Find("Box");
    CHECK(r.ok && box && box->transform->localPosition.y == 0.0f && d.ed.UndoDepth() == depth0 + 1);
    CHECK(d.Run("undo.undo").ok);
    box = d.ed.scene().Find("Box");
    CHECK(box && box->transform->localPosition.y == 2.0f);
    // Greyed out: refused with the menu's own reason.
    r = d.Run("op.edit.paste");
    CHECK(!r.ok && r.error.code == "refused" && r.error.message == oked::menubar::kNothingCopied);
    CHECK(d.Run("op.edit.copy").ok);
    const std::size_t objs = d.ed.scene().Objects().size();
    r = d.Run("op.edit.paste");
    CHECK(r.ok && d.ed.scene().Objects().size() > objs);
    const std::string pasted = r.ok && !r.data.Get("selection")->array.empty() ? r.data.Get("selection")->array[0].string : std::string();
    CHECK(d.Run("op.h.delete", "{\"object\":\"" + pasted + "\"}").ok);   // the row's Delete: done at once (no rows are being drawn)
    CHECK(d.ed.scene().FindGameObjectsWithName("Box").size() == 1);
    // op.list: the live state, as the menu would show it.
    r = d.Run("op.list", R"({"prefix":"edit."})");
    bool redoOff = false;
    if (r.ok) for (const Value& o : r.data.Get("ops")->array)
        if (o.Get("id")->string == "edit.selectall") redoOff = o.Get("enabled") && o.Get("enabled")->boolean;
    CHECK(r.ok && r.data.Get("count")->number >= 10 && redoOff);

    // 4. Dialogs never wait: needs_ui, or the parameter that does it without the dialog.
    r = d.Run("op.file.open");
    CHECK(!r.ok && r.error.code == "needs_ui" && r.error.details.Get("param") && r.error.details.Get("param")->string == "path");
    r = d.Run("op.go.arraydup");
    CHECK(!r.ok && r.error.code == "needs_ui");
    CHECK(all.Find("op.go.arraydup")->summary.find("needs a person") != std::string::npos);
    CHECK(d.Run("op.h.rename", R"({"object":"Box","name":"Crate"})").ok && d.ed.scene().Find("Crate"));
    CHECK(d.Run("op.file.exit").error.code == "refused");
    // A window toggle needs the editor's window: the headless host says so.
    CHECK(d.Run("op.panel.console").error.code == "unavailable");
    r = d.Run("op.file.new3d");   // unsaved changes: the save prompt would need a person
    CHECK(!r.ok && r.error.code == "needs_ui");
    CHECK(d.Run("op.file.new3d", R"({"discard":true})").ok && d.ed.scene().Objects().size() >= 2);
}

// ---- script.run -------------------------------------------------------------------------------------------------

void TestScriptRun(Driver& d) {
    RUN_SUITE("script.run: OkayScript, Lua and JavaScript in the host: output, value, errors with lines, a budget, one undo step, automation_call");
    CHECK(d.Run("scene.new", R"({"template":"empty","discard":true})").ok);
    auto run = [&](const std::string& lang, const std::string& src, const std::string& extra = "") {
        Value p = Value::Obj().Set("language", Value::Str(lang)).Set("source", Value::Str(src));
        if (!extra.empty()) for (auto& kv : J(extra).object) p.Set(kv.first, kv.second);
        return automation::Commands().Run(d.host, "script.run", p);
    };
    auto printed = [](const Result& r, const std::string& what) {
        const Value* o = r.ok ? r.data.Get("output") : r.error.details.Get("output");
        if (o) for (const Value& l : o->array) if (l.string.find(what) != std::string::npos) return true;
        return false;
    };
    Result r = run("okayscript", "print(\"hello okay\")\nresult = 1 + 2");
    CHECK(r.ok && printed(r, "hello okay") && r.data.Get("value")->number == 3);
    if (!r.ok) std::cout << "  " << r.error.message << "\n";
    r = run("lua", "print('hello lua')\nreturn 40 + 2");
    CHECK(r.ok && printed(r, "hello lua") && r.data.Get("value")->number == 42);
    if (!r.ok) std::cout << "  " << r.error.message << "\n";
    r = run("javascript", "console.log('hello js');\nreturn 6 * 7;");
    CHECK(r.ok && printed(r, "hello js") && r.data.Get("value")->number == 42);
    if (!r.ok) std::cout << "  " << r.error.message << "\n";
    // Errors with the script's own line.
    r = run("lua", "local x = 1\nerror('boom')");
    CHECK(!r.ok && r.error.code == "failed" && r.error.details.Get("line")->number == 2);
    std::cout << "  lua error: " << r.error.message << "\n";
    r = run("javascript", "let a = 1;\nlet b = null;\nb.x = 2;");
    CHECK(!r.ok && r.error.details.Get("line")->number == 3);
    std::cout << "  js error: " << r.error.message << "\n";
    r = run("okayscript", "x = 1\ny = (2 +\n");
    CHECK(!r.ok && r.error.details.Get("line")->number >= 2);
    std::cout << "  okayscript error: " << r.error.message << "\n";
    // A runaway script stops at its budget.
    r = run("lua", "while true do end", R"({"budget":100000})");
    CHECK(!r.ok && r.error.details.Get("stopped")->boolean);
    r = run("javascript", "while (true) {}", R"({"budget":100000})");
    CHECK(!r.ok && r.error.details.Get("stopped")->boolean);
    r = run("okayscript", "while (true) { for (i = 0; i < 10; i = i + 1) { } }", R"({"budget":100000})");   // nested: the per-loop cap alone would not stop it soon
    CHECK(!r.ok && r.error.details.Get("stopped")->boolean);
    std::cout << "  okayscript budget: " << r.error.message << "\n";
    CHECK(okayscript::StepBudget() == -1);   // game scripts never get a budget from it
    // automation_call in each language; a script's changes are one undo step.
    const int depth0 = d.ed.UndoDepth();
    r = run("lua", "local a = automation_call('object.create', {kind = 'cube', name = 'LuaBox'})\n"
                   "local b = automation_call('object.create', {kind = 'sphere', name = 'LuaBall'})\n"
                   "return a.ok and b.ok and a.data.name");
    CHECK(r.ok && r.data.Get("value")->string == "LuaBox");
    if (!r.ok) std::cout << "  " << r.error.message << "\n";
    CHECK(d.ed.scene().Find("LuaBox") && d.ed.scene().Find("LuaBall") && d.ed.UndoDepth() == depth0 + 1);
    CHECK(d.Run("undo.undo").ok && !d.ed.scene().Find("LuaBox") && !d.ed.scene().Find("LuaBall"));
    r = run("javascript", "const r = automation_call('object.create', {kind: 'cube', name: 'JsBox'});\nreturn r.data.name;");
    CHECK(r.ok && r.data.Get("value")->string == "JsBox" && d.ed.scene().Find("JsBox"));
    if (!r.ok) std::cout << "  " << r.error.message << "\n";
    r = run("okayscript", "r = automation_call(\"object.create\", {\"kind\": \"cube\", \"name\": \"OkBox\"})\nresult = r.data.name");
    CHECK(r.ok && d.ed.scene().Find("OkBox"));
    if (!r.ok) std::cout << "  " << r.error.message << "\n";
    // The notice the editor shows in its Console.
    bool notice = false;
    for (const automation::LogLine& l : automation::LogSince(0, 0, 0)) if (l.text.find("Automation ran a script") != std::string::npos) notice = true;
    CHECK(notice);
    // Outside script.run, automation_call is refused; a script cannot start another script.
    r = d.Run("script.call", R"({"function":"automation_call_json","args":["scene.info","{}"]})");
    CHECK(!r.ok && r.error.message.find("only in a script run by") != std::string::npos);
    r = run("lua", "return automation_call('script.run', {source = '1'}).ok");
    CHECK(!r.ok || (r.data.Get("value") && !r.data.Get("value")->boolean));
    // "Allow scripts from Automation" off: the running editor refuses.
    {
        oked::automation::EditorHost editorHost(d.ed, "editor");
        oked::automation::ScriptsFlag() = false;
        r = automation::Commands().Run(editorHost, "script.run", J(R"({"source":"result = 1"})"));
        CHECK(!r.ok && r.error.code == "refused");
        oked::automation::ScriptsFlag() = true;
        CHECK(automation::Commands().Run(editorHost, "script.run", J(R"({"source":"result = 1"})")).ok);
    }
}

// ---- Connect to Claude (shared/ClaudeConnect.hpp) ------------------------------------------------------------------


// ---- Round 3: jobs, MCP progress / cancel / resources / prompts, the new commands, the AI agent -------------------------

/// A job that does one unit of work per Step (each about `msPerStep` long) until `units` are done.
struct CountJob : automation::Job {
    int units, done = 0;
    double msPerStep;
    int* steps;
    CountJob(int u, double ms, int* counter) : units(u), msPerStep(ms), steps(counter) {}
    bool Step(automation::Host&, automation::JobInfo& info) override {
        const auto t0 = std::chrono::steady_clock::now();
        while (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() < msPerStep) {}
        ++done;
        if (steps) ++*steps;
        info.Report(done, units, "unit " + std::to_string(done));
        if (info.cancelRequested) { info.result = Result::Fail(automation::code::Cancelled, "stopped"); return true; }
        if (done < units) return false;
        info.result = Result::Ok(Value::Obj().Set("units", Value::Num(done)));
        return true;
    }
};

/// The steps every CountJob has done (a static: the registry below outlives each test's locals).
int g_jobSteps = 0;

automation::Registry& JobRegistry() {
    int* steps = &g_jobSteps;
    static automation::Registry r;
    static bool made = false;
    if (!made) {
        made = true;
        automation::Command c = Simple("test.slow", automation::flag::Slow, [steps](automation::Call& call) {
            return call.StartJob(std::make_unique<CountJob>((int)call.Int("units", 5), call.Num("ms", 0.0), steps));
        });
        automation::Param p;
        p.name = "units"; p.type = automation::ParamType::Integer;
        c.params.push_back(p);
        p.name = "ms"; p.type = automation::ParamType::Number;
        c.params.push_back(p);
        r.Add(c);
        r.Add(*automation::Commands().Find("job.status"));
        r.Add(*automation::Commands().Find("job.cancel"));
        r.Add(*automation::Commands().Find("job.list"));
    }
    return r;
}

void TestJobs() {
    RUN_SUITE("Jobs: a long command runs in slices, reports progress, can be cancelled, and never holds a frame");
    int& steps = g_jobSteps;
    automation::Registry& r = JobRegistry();
    TestHost h;
    // Not in the background: the job runs to its end inside Run (okay automation call, scripts).
    Result res = r.Run(h, "test.slow", J(R"({"units":4})"));
    CHECK(res.ok && res.job.empty() && res.data.Get("units") && res.data.Get("units")->number == 4);
    // In the background: an id at once, nothing done yet.
    automation::RunOptions bg;
    bg.background = true;
    steps = 0;
    res = r.Run(h, "test.slow", J(R"({"units":400,"ms":1})"), bg);
    CHECK(res.ok && !res.job.empty() && res.data.Get("state")->string == "running" && steps == 0);
    const std::string id = res.job;
    // A frame's budget: Pump returns after about 5 ms although the job needs 400 ms.
    const auto t0 = std::chrono::steady_clock::now();
    h.jobs().Pump(h, 5.0);
    const double took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(took < 30.0);
    CHECK(steps >= 1 && steps < 400);
    const automation::JobInfo* j = h.jobs().Find(id);
    CHECK(j && j->state == automation::JobInfo::State::Running && j->total == 400 && j->progress == steps);
    res = r.Run(h, "job.status", Value::Obj().Set("job", Value::Str(id)));
    CHECK(res.ok && res.data.Get("state")->string == "running" && res.data.Get("progress")->number > 0 && !res.data.Get("result"));
    res = r.Run(h, "job.cancel", Value::Obj().Set("job", Value::Str(id)));
    CHECK(res.ok);
    h.jobs().Pump(h, 5.0);
    j = h.jobs().Find(id);
    CHECK(j && j->state == automation::JobInfo::State::Cancelled && j->result.error.code == "cancelled");
    res = r.Run(h, "job.cancel", Value::Obj().Set("job", Value::Str(id)));
    CHECK(!res.ok && res.error.code == "refused");   // already finished
    res = r.Run(h, "job.status", Value::Obj().Set("job", Value::Str("job-999")));
    CHECK(!res.ok && res.error.code == "not_found");
    res = r.Run(h, "job.list", Value());
    CHECK(res.ok && res.data.Get("jobs")->array.size() >= 2 && res.data.Get("running")->number == 0);
    // A job that throws finishes as failed (internal), not with the exception escaping.
    struct Thrower : automation::Job { bool Step(automation::Host&, automation::JobInfo&) override { throw std::runtime_error("boom"); } };
    const std::string tid = h.jobs().Start("test.throw", std::make_unique<Thrower>());
    h.jobs().Pump(h, 1.0);
    CHECK(h.jobs().Find(tid)->state == automation::JobInfo::State::Failed && h.jobs().Find(tid)->result.error.code == "internal");
}

void TestMcpJobs() {
    RUN_SUITE("MCP progress and cancellation: a long tools/call is answered later, with notifications/progress; a cancelled one never");
    automation::Registry& r = JobRegistry();
    TestHost h;
    automation::McpServer s(r, h);
    s.Handle(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18"}})");
    CHECK(s.Handle(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"test_slow","arguments":{"units":5},"_meta":{"progressToken":"tok"}}})").empty());
    CHECK(s.Busy());
    std::vector<Value> got;
    for (int i = 0; i < 100 && s.Busy(); ++i) for (const std::string& line : s.Pump(0.0)) got.push_back(J(line));
    int progress = 0;
    double last = -1;
    bool monotonic = true, answered = false;
    for (const Value& m : got) {
        const Value* meth = m.Get("method");
        if (meth && meth->string == "notifications/progress") {
            ++progress;
            const Value* p = m.Get("params");
            if (p->Get("progressToken")->string != "tok") monotonic = false;
            if (p->Get("progress")->number <= last) monotonic = false;
            last = p->Get("progress")->number;
            if (!p->Get("total") || p->Get("total")->number != 5) monotonic = false;
        } else if (m.Get("id") && m.Get("id")->number == 2) {
            answered = m.Get("result") && !m.Get("result")->Get("isError")->boolean &&
                       m.Get("result")->Get("structuredContent")->Get("data")->Get("units")->number == 5;
            CHECK(progress >= 1);   // the progress came before the answer
        }
    }
    CHECK(progress >= 2 && monotonic && answered);
    // No progressToken: no notifications, only the answer.
    s.Handle(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"test_slow","arguments":{"units":3}}})");
    got.clear();
    while (s.Busy()) for (const std::string& line : s.Pump(0.0)) got.push_back(J(line));
    CHECK(got.size() == 1 && got[0].Get("id")->number == 3);
    // Cancelled: the job stops and the request is never answered (MCP's cancellation rule).
    s.Handle(R"({"jsonrpc":"2.0","id":"c1","method":"tools/call","params":{"name":"test_slow","arguments":{"units":1000}}})");
    for (const std::string& line : s.Pump(0.0)) (void)line;
    CHECK(s.Handle(R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":"c1","reason":"user"}})").empty());
    CHECK(!s.Busy());
    std::size_t after = 0;
    for (int i = 0; i < 5; ++i) after += s.Pump(0.0).size();
    CHECK(after == 0);
    bool cancelled = false;
    for (const automation::JobInfo* k : h.jobs().List()) if (k->state == automation::JobInfo::State::Cancelled) cancelled = true;
    CHECK(cancelled);
    // A batch waits for its job (its one reply holds every answer).
    Value b = J(s.Handle(R"([{"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"test_slow","arguments":{"units":2}}}])"));
    CHECK(b.IsArray() && b.array.size() == 1 && b.array[0].Get("result"));
    // Over stdio: the progress and the late answer are written before the next request's answer.
    std::istringstream in(R"({"jsonrpc":"2.0","id":10,"method":"tools/call","params":{"name":"test_slow","arguments":{"units":3},"_meta":{"progressToken":5}}})" "\n"
                          R"({"jsonrpc":"2.0","id":11,"method":"ping"})" "\n");
    std::ostringstream out;
    automation::ServeStdio(s, in, out);
    const std::string text = out.str();
    const std::size_t prog = text.find("notifications/progress"), ans = text.find("\"id\":10"), ping = text.find("\"id\":11");
    CHECK(prog != std::string::npos && ans != std::string::npos && ping != std::string::npos && prog < ans && ans < ping);
}

void TestMcpResourcesPrompts(Driver& d) {
    RUN_SUITE("MCP resources and prompts: the open scene, its problems, the log and the command reference; prompts with arguments");
    CHECK(d.Run("scene.new", R"({"template":"3d","discard":true})").ok);
    automation::McpServer s(automation::Commands(), d.host);
    Value v = J(s.Handle(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25"}})"));
    const Value* caps = v.Get("result") ? v.Get("result")->Get("capabilities") : nullptr;
    CHECK(caps && caps->Get("resources") && caps->Get("prompts") && caps->Get("tools"));
    v = J(s.Handle(R"({"jsonrpc":"2.0","id":2,"method":"resources/list"})"));
    const Value* list = v.Get("result") ? v.Get("result")->Get("resources") : nullptr;
    bool scene = false, log = false, ref = false;
    if (list) for (const Value& r : list->array) {
        const std::string& u = r.Get("uri")->string;
        CHECK(r.Get("name") && r.Get("mimeType") && r.Get("description"));
        scene |= u == "okay://scene/hierarchy";
        log |= u == "okay://console/log";
        ref |= u == "okay://commands";
    }
    CHECK(scene && log && ref);
    v = J(s.Handle(R"({"jsonrpc":"2.0","id":3,"method":"resources/read","params":{"uri":"okay://scene/hierarchy"}})"));
    const Value* contents = v.Get("result") ? v.Get("result")->Get("contents") : nullptr;
    CHECK(contents && contents->array.size() == 1 && contents->array[0].Get("uri")->string == "okay://scene/hierarchy");
    if (contents && !contents->array.empty()) {
        const Value tree = J(contents->array[0].Get("text")->string);
        CHECK(tree.Get("ok") && tree.Get("ok")->boolean && json::Write(tree).find("Main Camera") != std::string::npos);
    }
    v = J(s.Handle(R"({"jsonrpc":"2.0","id":4,"method":"resources/read","params":{"uri":"okay://commands"}})"));
    contents = v.Get("result") ? v.Get("result")->Get("contents") : nullptr;
    CHECK(contents && contents->array[0].Get("mimeType")->string == "text/markdown" &&
          contents->array[0].Get("text")->string.find("## object.create") != std::string::npos);
    v = J(s.Handle(R"({"jsonrpc":"2.0","id":5,"method":"resources/read","params":{"uri":"okay://nothing"}})"));
    CHECK(v.Get("error") && v.Get("error")->Get("code")->number == -32002);
    v = J(s.Handle(R"({"jsonrpc":"2.0","id":6,"method":"resources/templates/list"})"));
    CHECK(v.Get("result") && v.Get("result")->Get("resourceTemplates")->IsArray());
    v = J(s.Handle(R"({"jsonrpc":"2.0","id":7,"method":"prompts/list"})"));
    const Value* prompts = v.Get("result") ? v.Get("result")->Get("prompts") : nullptr;
    bool build = false;
    if (prompts) for (const Value& p : prompts->array) if (p.Get("name")->string == "build_level") build = p.Get("arguments")->array.size() == 2;
    CHECK(build);
    v = J(s.Handle(R"({"jsonrpc":"2.0","id":8,"method":"prompts/get","params":{"name":"build_level","arguments":{"description":"a castle on a hill"}}})"));
    const Value* msgs = v.Get("result") ? v.Get("result")->Get("messages") : nullptr;
    CHECK(msgs && msgs->array.size() == 1 && msgs->array[0].Get("role")->string == "user" &&
          msgs->array[0].Get("content")->Get("text")->string.find("a castle on a hill") != std::string::npos);
    v = J(s.Handle(R"({"jsonrpc":"2.0","id":9,"method":"prompts/get","params":{"name":"build_level"}})"));
    CHECK(v.Get("error") && v.Get("error")->Get("code")->number == -32602);   // the required argument is missing
    v = J(s.Handle(R"({"jsonrpc":"2.0","id":10,"method":"prompts/get","params":{"name":"nope"}})"));
    CHECK(v.Get("error") && v.Get("error")->Get("code")->number == -32602);
}

void TestSystemCommands(Driver& d, const TempDir& tmp) {
    RUN_SUITE("Round 3 commands reach their systems: light bake, nav bake, materials, terrain, animation graph, timeline, prefab mode, toolbar");
    CHECK(d.Run("scene.new", R"({"template":"empty","discard":true})").ok);
    CHECK(d.Run("object.create", R"({"kind":"plane","name":"Ground"})").ok);
    CHECK(d.Run("object.create", R"({"kind":"cube","name":"Box","position":{"x":0,"y":0.5,"z":0}})").ok);
    CHECK(d.Run("object.create", R"({"kind":"empty","name":"Sun"})").ok);
    CHECK(d.Run("component.add", R"({"object":"Sun","type":"Light"})").ok);

    // light.bake: face colours from the real bake; one undo step; undo takes it back.
    int depth = d.ed.UndoDepth();
    Result r = d.Run("light.bake");
    GameObject* box = d.ed.scene().Find("Box");
    auto* mr = box ? box->GetComponent<MeshRenderer>() : nullptr;
    CHECK(r.ok && r.data.Get("baked")->number >= 2 && mr && mr->mesh.HasFaceColors() && mr->unlit);
    CHECK(d.ed.UndoDepth() == depth + 1);
    CHECK(d.Run("undo.undo").ok);
    box = d.ed.scene().Find("Box");
    mr = box ? box->GetComponent<MeshRenderer>() : nullptr;
    CHECK(mr && !mr->mesh.HasFaceColors() && !mr->unlit);
    // As a job: answered with an id, finished by pumping.
    automation::RunOptions bg;
    bg.background = true;
    r = automation::Commands().Run(d.host, "light.bake", Value::Obj(), bg);
    CHECK(r.ok && !r.job.empty());
    for (int i = 0; i < 1000 && d.host.jobs().Running() > 0; ++i) d.host.jobs().Pump(d.host, 4.0);
    CHECK(d.host.jobs().Find(r.job) && d.host.jobs().Find(r.job)->state == automation::JobInfo::State::Done);
    r = d.Run("light.clear_bake");
    CHECK(r.ok && r.data.Get("cleared")->number >= 2);

    // nav.bake: a Nav Mesh Surface on the ground bakes polygons on EngineJobs.
    CHECK(d.Run("component.add", R"({"object":"Ground","type":"NavMeshSurface"})").ok);
    r = d.Run("nav.bake", R"({"save":false})");
    CHECK(r.ok && r.data.Get("baked")->number == 1 && r.data.Get("surfaces")->array[0].Get("polygons")->number > 0);
    GameObject* ground = d.ed.scene().Find("Ground");
    CHECK(ground && ground->GetComponent<NavMeshSurface>() && ground->GetComponent<NavMeshSurface>()->HasMesh());
    r = d.Run("nav.bake", R"({"object":"Box"})");
    CHECK(!r.ok && r.error.code == "not_found");

    // material.*: the .okaymat file (Material::ToText) and the renderer (ApplyTo); the file edit rides on the undo step.
    const std::string mat = tmp.Sub("Red.okaymat");
    r = d.Run("material.create", "{\"path\":\"" + mat + "\",\"props\":{\"color\":{\"r\":1,\"g\":0,\"b\":0,\"a\":1},\"shininess\":40}}");
    CHECK(r.ok && fs::exists(mat));
    r = d.Run("material.create", "{\"path\":\"" + mat + "\"}");
    CHECK(!r.ok && r.error.code == "refused");
    r = d.Run("material.assign", "{\"path\":\"" + mat + "\",\"objects\":[\"Box\"]}");
    box = d.ed.scene().Find("Box");
    CHECK(r.ok && box && box->GetComponent<MeshRenderer>()->color.r == 1.0f && box->GetComponent<MeshRenderer>()->color.g == 0.0f);
    r = d.Run("material.set", "{\"path\":\"" + mat + "\",\"props\":{\"tiling\":{\"x\":3,\"y\":2},\"shader\":\"toon\"},\"objects\":[\"Box\"]}");
    CHECK(r.ok && r.data.Get("material")->Get("shader")->string == "toon");
    r = d.Run("material.get", "{\"path\":\"" + mat + "\"}");
    CHECK(r.ok && r.data.Get("material")->Get("tiling")->Get("x")->number == 3 && r.data.Get("material")->Get("shininess")->number == 40);
    r = d.Run("material.set", "{\"path\":\"" + mat + "\",\"props\":{\"glow\":1}}");
    CHECK(!r.ok && r.error.code == "invalid_params");
    CHECK(d.Run("undo.undo").ok);   // material.set: the file goes back to shininess 40, tiling 1
    r = d.Run("material.get", "{\"path\":\"" + mat + "\"}");
    CHECK(r.ok && r.data.Get("material")->Get("tiling")->Get("x")->number == 1);

    // terrain.stroke: the Terrain's own brushes, one undo step.
    CHECK(d.Run("object.create", R"({"kind":"empty","name":"Land"})").ok);
    CHECK(d.Run("component.add", R"({"object":"Land","type":"Terrain"})").ok);
    r = d.Run("terrain.info", R"({"object":"Land"})");
    CHECK(r.ok && r.data.Get("highest")->number == 0);
    depth = d.ed.UndoDepth();
    r = d.Run("terrain.stroke", R"({"object":"Land","tool":"raise","points":[{"x":0,"z":0},{"x":2,"z":0}],"radius":6,"amount":3})");
    CHECK(r.ok && r.data.Get("highest")->number > 1.0 && d.ed.UndoDepth() == depth + 1);
    r = d.Run("terrain.stroke", R"({"object":"Land","tool":"paint","points":[{"x":0,"z":0}]})");
    CHECK(!r.ok && r.error.code == "invalid_params");   // no paint layers yet
    CHECK(d.Run("undo.undo").ok);
    r = d.Run("terrain.info", R"({"object":"Land"})");
    CHECK(r.ok && r.data.Get("highest")->number == 0);

    // animgraph.*: the AnimStateMachine's states, transitions and parameters (what the Animator graph window edits).
    CHECK(d.Run("animgraph.add_state", R"({"object":"Box","name":"Idle","clip":"idle","entry":true})").ok);
    CHECK(d.Run("animgraph.add_state", R"({"object":"Box","name":"Run","clip":"run"})").ok);
    CHECK(d.Run("animgraph.add_param", R"({"object":"Box","name":"speed","type":"float"})").ok);
    r = d.Run("animgraph.add_transition", R"({"object":"Box","from":"Idle","to":"Run","cond":"float_greater","param":"speed","value":0.1})");
    CHECK(r.ok);
    r = d.Run("animgraph.add_transition", R"({"object":"Box","from":"Idle","to":"Nowhere","cond":"always"})");
    CHECK(!r.ok && r.error.code == "not_found");
    r = d.Run("animgraph.add_transition", R"({"object":"Box","from":"Run","to":"Idle","cond":"bool_true"})");
    CHECK(!r.ok && r.error.code == "invalid_params");   // the condition needs a parameter
    box = d.ed.scene().Find("Box");
    AnimStateMachine* sm = box ? box->GetComponent<AnimStateMachine>() : nullptr;
    CHECK(sm && sm->states.size() == 2 && sm->entry == "Idle" && sm->states[0].transitions.size() == 1 &&
          sm->states[0].transitions[0].cond == AnimStateMachine::Cond::FloatGreater && sm->params.size() == 1);
    r = d.Run("animgraph.remove_state", R"({"object":"Box","name":"Run"})");
    CHECK(r.ok && r.data.Get("states")->array.size() == 1 && r.data.Get("states")->array[0].Get("transitions")->array.empty());
    r = d.Run("animgraph.info", R"({"object":"Box"})");
    CHECK(r.ok && r.data.Get("entry")->string == "Idle");

    // timeline.*: the .okayseq file (Sequence::Parse / Write); create is undone by removing the file.
    const std::string seq = tmp.Sub("Intro.okayseq");
    CHECK(d.Run("timeline.create", "{\"path\":\"" + seq + "\",\"length\":4}").ok && fs::exists(seq));
    CHECK(d.Run("timeline.add_key", "{\"path\":\"" + seq + "\",\"track\":\"transform\",\"object\":\"Box\",\"time\":1,\"value\":{\"x\":0,\"y\":2,\"z\":0}}").ok);
    CHECK(d.Run("timeline.add_key", "{\"path\":\"" + seq + "\",\"track\":\"events\",\"time\":2,\"name\":\"door_open\"}").ok);
    r = d.Run("timeline.add_key", "{\"path\":\"" + seq + "\",\"track\":\"animation\",\"object\":\"Box\",\"time\":0.5,\"cue\":\"play\",\"name\":\"wave\"}");
    CHECK(r.ok && r.data.Get("timeline")->Get("tracks")->array.size() == 3);
    Sequence loaded;
    CHECK(Sequence::LoadFromFile(seq, loaded) && loaded.transforms.size() == 1 && loaded.transforms[0].position.size() == 1 &&
          loaded.transforms[0].position[0].value.y == 2.0f && loaded.events.size() == 1 && loaded.length == 4.0f);
    for (int i = 0; i < 4; ++i) d.Run("undo.undo");
    CHECK(!fs::exists(seq));

    // prefab mode: open, edit, save, close; the instance outside follows.
    CHECK(d.Run("object.create", R"({"kind":"cube","name":"Crate"})").ok);
    const std::string pf = tmp.Sub("Crate.okayprefab");
    CHECK(PrefabTools::SavePrefab(*d.ed.scene().Find("Crate"), pf));
    CHECK(d.Run("prefab.instantiate", "{\"path\":\"" + pf + "\",\"position\":{\"x\":5,\"y\":0,\"z\":0}}").ok);
    r = d.Run("prefab.open", "{\"path\":\"" + pf + "\"}");
    CHECK(r.ok && r.data.Get("prefabMode")->boolean && d.ed.InPrefabMode());
    CHECK(d.Run("object.create", R"({"kind":"sphere","name":"Lid"})").ok);
    CHECK(d.Run("object.reparent", R"({"object":"Lid","parent":"Crate"})").ok);
    r = d.Run("prefab.save");
    CHECK(r.ok && r.data.Get("saved")->boolean);
    r = d.Run("prefab.close", R"({"save":true})");
    CHECK(r.ok && !d.ed.InPrefabMode());
    r = d.Run("scene.find", R"({"name":"Lid"})");
    CHECK(r.ok && json::Write(r.data).find("Lid") != std::string::npos);   // the instance got the new child
    r = d.Run("prefab.save");
    CHECK(!r.ok && r.error.code == "refused");

    // The toolbar and Scene view tools: one state for the drawing and the ops (ToolbarModel.hpp).
    r = d.Run("op.tools.rotate");
    CHECK(r.ok && oked::toolbar::Current().tool == oked::toolbar::Tool::Rotate);
    r = d.Run("op.tools.snap", R"({"on":true})");
    CHECK(r.ok && oked::toolbar::Current().snap && r.data.Get("checked")->boolean);
    r = d.Run("editor.tools", R"({"tool":"scale","snapSize":0.5,"space":"local"})");
    CHECK(r.ok && oked::toolbar::Current().tool == oked::toolbar::Tool::Scale && oked::toolbar::Current().snapSize == 0.5f &&
          oked::toolbar::Current().gizmoLocal && r.data.Get("space")->string == "local");
    r = d.Run("op.toolbar.pause");
    CHECK(!r.ok && r.error.code == "refused");   // greyed out outside Play, with the toolbar's reason
    const automation::Command* playAlias = automation::Commands().Find("op.toolbar.play");
    CHECK(playAlias && playAlias->aliasOf == "play.start");
    CHECK(d.Run("op.toolbar.play").ok && d.ed.isPlaying());
    r = d.Run("op.toolbar.pause", R"({"on":true})");
    CHECK(r.ok && d.ed.paused() && r.data.Get("checked")->boolean);
    CHECK(d.Run("op.toolbar.step").ok);
    r = d.Run("op.list", R"({"prefix":"toolbar."})");
    CHECK(r.ok && r.data.Get("count")->number >= 5);
    // A long play.step as a job: the frames run in slices, the result is the same.
    r = automation::Commands().Run(d.host, "play.step", J(R"({"frames":240})"), bg);
    CHECK(r.ok && !r.job.empty());
    int pumps = 0;
    for (; pumps < 10000 && d.host.jobs().Running() > 0; ++pumps) d.host.jobs().Pump(d.host, 2.0);
    const automation::JobInfo* pj = d.host.jobs().Find(r.job);
    CHECK(pj && pj->state == automation::JobInfo::State::Done && pj->result.data.Get("frames")->number == 240 && pj->total == 240);
    r = d.Run("play.step", R"({"frames":10})");   // short: answered at once
    CHECK(r.ok && r.job.empty() && r.data.Get("frames")->number == 10);
    CHECK(d.Run("op.toolbar.stop").ok && !d.ed.isPlaying());
    oked::toolbar::Current() = oked::toolbar::State();
}

// ---- The AI agent against a fake Messages API ----------------------------------------------------------------------

/// Answers each request with the next scripted body (status 200 unless given); records what was sent.
struct FakeApi : automation::AgentTransport {
    struct Reply { long status; std::string body; };
    std::deque<Reply> replies;
    std::vector<automation::AgentHttpRequest> sent;
    bool hold = false;     // do not answer yet
    bool aborted = false;
    bool pending = false;
    void Start(const automation::AgentHttpRequest& r) override { sent.push_back(r); pending = true; }
    bool Poll(automation::AgentHttpResponse& out) override {
        if (!pending || hold || replies.empty()) return false;
        pending = false;
        out.reached = true;
        out.status = replies.front().status;
        out.body = replies.front().body;
        replies.pop_front();
        return true;
    }
    void Abort() override { aborted = true; pending = false; }
};

std::string ToolUse(const std::string& id, const std::string& name, const std::string& input) {
    return "{\"type\":\"tool_use\",\"id\":\"" + id + "\",\"name\":\"" + name + "\",\"input\":" + input + "}";
}
std::string Answer(const std::string& blocks, const char* stop, int in = 100, int out = 50) {
    return "{\"id\":\"msg\",\"type\":\"message\",\"role\":\"assistant\",\"content\":[" + blocks + "],\"stop_reason\":\"" + stop +
           "\",\"usage\":{\"input_tokens\":" + std::to_string(in) + ",\"output_tokens\":" + std::to_string(out) + "}}";
}

void RunAgent(automation::Agent& a, int maxTicks = 2000) {
    for (int i = 0; i < maxTicks && a.Running() && a.state() != automation::Agent::State::WaitingApproval; ++i) a.Tick();
}

void TestAgent(Driver& d) {
    RUN_SUITE("AI agent: tool_use -> tool_result -> final answer, approval, limits, Stop, jobs, undo of the whole run (fake API)");
    using automation::Agent;
    CHECK(d.Run("scene.new", R"({"template":"empty","discard":true})").ok);
    const std::string key = "sk-test-SECRET-123";

    // Auto mode: plan, two edits, a summary.
    {
        auto api = std::make_unique<FakeApi>();
        FakeApi* f = api.get();
        f->replies.push_back({200, Answer("{\"type\":\"text\",\"text\":\"1. Make a box\\n2. Lift it\"}," +
                                          ToolUse("t1", "object_create", R"({"kind":"cube","name":"AgentBox"})"), "tool_use")});
        f->replies.push_back({200, Answer(ToolUse("t2", "transform_set", R"({"object":"AgentBox","position":{"x":0,"y":3,"z":0}})") + "," +
                                          ToolUse("t3", "scene_hierarchy", "{}"), "tool_use")});
        f->replies.push_back({200, Answer("{\"type\":\"text\",\"text\":\"Made AgentBox and lifted it.\"}", "end_turn")});
        automation::AgentSettings st;
        st.askFirst = false;
        const int undoBefore = d.ed.UndoDepth();
        Agent a(automation::Commands(), d.host, st, std::move(api), key);
        CHECK(a.Start("make a box and lift it"));
        RunAgent(a);
        CHECK(a.state() == Agent::State::Done);
        CHECK(a.plan().find("1. Make a box") == 0 && a.finalText() == "Made AgentBox and lifted it.");
        CHECK(a.steps().size() == 3 && a.requests() == 3 && a.tokensUsed() == 450);
        GameObject* b = d.ed.scene().Find("AgentBox");
        CHECK(b && std::fabs(b->transform->localPosition.y - 3.0f) < 1e-4f);
        CHECK(a.undoSteps() == 2 && d.ed.UndoDepth() == undoBefore + 2);   // one undo step per edit; the look-around made none
        // What was sent: the model, the tools, the task; then the tool results, both in one user message.
        CHECK(f->sent.size() == 3);
        const Value first = J(f->sent[0].body);
        CHECK(first.Get("model")->string == automation::kDefaultAgentModel && first.Get("max_tokens")->number == st.maxOutputTokens);
        bool hasTool = false, hasOp = false;
        for (const Value& t : first.Get("tools")->array) {
            hasTool |= t.Get("name")->string == "object_create" && t.Get("input_schema")->Get("properties");
            hasOp |= t.Get("name")->string.rfind("op_edit", 0) == 0;
        }
        CHECK(hasTool && !hasOp);   // op.list / op.run reach the menu items; each item is not a tool of its own
        CHECK(first.Get("messages")->array.size() == 1 && first.Get("messages")->array[0].Get("content")->string == "make a box and lift it");
        bool header = false;
        for (const std::string& h : f->sent[0].headers) header |= h == "anthropic-version: 2023-06-01";
        CHECK(header);
        const Value second = J(f->sent[2].body);
        const Value& msgs = *second.Get("messages");
        CHECK(msgs.array.size() == 5);   // task, assistant, results, assistant, results
        const Value& results = *msgs.array[4].Get("content");
        CHECK(msgs.array[4].Get("role")->string == "user" && results.array.size() == 2 &&
              results.array[0].Get("type")->string == "tool_result" && results.array[0].Get("tool_use_id")->string == "t2" &&
              results.array[1].Get("tool_use_id")->string == "t3" && !results.array[0].Get("is_error"));
        CHECK(msgs.array[3].Get("role")->string == "assistant" && msgs.array[3].Get("content")->array.size() == 2);   // sent back unchanged
        // The key is in the request header only: never in the log or a body.
        bool leaked = false;
        for (const std::string& l : a.log()) leaked |= l.find(key) != std::string::npos;
        for (const auto& req : f->sent) leaked |= req.body.find(key) != std::string::npos;
        CHECK(!leaked);
        // Undo the whole run.
        CHECK(a.UndoRun());
        CHECK(!d.ed.scene().Find("AgentBox") && d.ed.UndoDepth() == undoBefore);
        CHECK(!a.UndoRun());
    }
    // Ask first: an edit waits; Skip tells the model no; a read-only command never waits; Allow runs it.
    {
        auto api = std::make_unique<FakeApi>();
        FakeApi* f = api.get();
        f->replies.push_back({200, Answer(ToolUse("a1", "scene_info", "{}") + "," + ToolUse("a2", "object_create", R"({"kind":"cube","name":"Nope"})"), "tool_use")});
        f->replies.push_back({200, Answer(ToolUse("a3", "object_create", R"({"kind":"sphere","name":"Yes"})"), "tool_use")});
        f->replies.push_back({200, Answer("{\"type\":\"text\",\"text\":\"ok\"}", "end_turn")});
        automation::AgentSettings st;
        st.askFirst = true;
        Agent a(automation::Commands(), d.host, st, std::move(api), key);
        CHECK(a.Start("try"));
        RunAgent(a);
        CHECK(a.state() == Agent::State::WaitingApproval && a.WaitingStep() && a.WaitingStep()->command == "object.create");
        CHECK(a.steps()[0].state == automation::AgentStep::State::Done);   // scene.info ran without asking
        a.Approve(false);
        RunAgent(a);
        CHECK(!d.ed.scene().Find("Nope") && a.steps()[1].state == automation::AgentStep::State::Skipped);
        const Value sent = J(f->sent[1].body);
        const Value& last = sent.Get("messages")->array.back();
        CHECK(last.Get("content")->array.size() == 2 && last.Get("content")->array[1].Get("is_error") &&
              last.Get("content")->array[1].Get("content")->array[0].Get("text")->string.find("did not allow") != std::string::npos);
        CHECK(a.state() == Agent::State::WaitingApproval);
        a.Approve(true);
        RunAgent(a);
        CHECK(a.state() == Agent::State::Done && d.ed.scene().Find("Yes"));
    }
    // script.run asks even in Auto, unless scripts are allowed.
    {
        auto api = std::make_unique<FakeApi>();
        api->replies.push_back({200, Answer(ToolUse("s1", "script_run", R"({"language":"lua","code":"return 1"})"), "tool_use")});
        automation::AgentSettings st;
        st.askFirst = false;
        Agent a(automation::Commands(), d.host, st, std::move(api), key);
        CHECK(a.Start("run a script"));
        RunAgent(a);
        CHECK(a.state() == Agent::State::WaitingApproval && a.WaitingStep()->command == "script.run");
        a.Stop();
        CHECK(a.state() == Agent::State::Stopped);
    }
    // The step limit: two edits asked for, one allowed.
    {
        auto api = std::make_unique<FakeApi>();
        api->replies.push_back({200, Answer(ToolUse("l1", "object_create", R"({"name":"L1"})") + "," + ToolUse("l2", "object_create", R"({"name":"L2"})"), "tool_use")});
        automation::AgentSettings st;
        st.askFirst = false;
        st.maxSteps = 1;
        Agent a(automation::Commands(), d.host, st, std::move(api), key);
        CHECK(a.Start("two"));
        RunAgent(a);
        CHECK(a.state() == Agent::State::Stopped && a.error().find("step limit") != std::string::npos);
        CHECK(d.ed.scene().Find("L1") && !d.ed.scene().Find("L2"));
    }
    // The token limit: the first answer uses more than allowed; nothing runs.
    {
        auto api = std::make_unique<FakeApi>();
        api->replies.push_back({200, Answer(ToolUse("k1", "object_create", R"({"name":"K1"})"), "tool_use", 5000, 100)});
        automation::AgentSettings st;
        st.askFirst = false;
        st.maxTokens = 1000;
        Agent a(automation::Commands(), d.host, st, std::move(api), key);
        CHECK(a.Start("big"));
        RunAgent(a);
        CHECK(a.state() == Agent::State::Stopped && a.error().find("token limit") != std::string::npos && !d.ed.scene().Find("K1"));
    }
    // The cost limit, from the model's list price.
    {
        auto api = std::make_unique<FakeApi>();
        api->replies.push_back({200, Answer(ToolUse("c1", "object_create", R"({"name":"C1"})"), "tool_use", 1000000, 0)});
        automation::AgentSettings st;
        st.askFirst = false;
        st.maxCostUsd = 1.0;   // a million input tokens of claude-opus-5-5 is $4
        st.maxTokens = 0;      // (no token limit, so the cost limit is what stops it)
        Agent a(automation::Commands(), d.host, st, std::move(api), key);
        CHECK(a.Start("pricey"));
        RunAgent(a);
        CHECK(a.state() == Agent::State::Stopped && a.error().find("cost limit") != std::string::npos && std::fabs(a.costUsd() - 4.0) < 1e-6);
    }
    // Stop while the request is out: dropped at once.
    {
        auto api = std::make_unique<FakeApi>();
        FakeApi* f = api.get();
        f->hold = true;
        Agent a(automation::Commands(), d.host, automation::AgentSettings(), std::move(api), key);
        CHECK(a.Start("wait"));
        for (int i = 0; i < 10; ++i) a.Tick();
        CHECK(a.state() == Agent::State::Thinking);
        a.Stop();
        CHECK(a.state() == Agent::State::Stopped && f->aborted);
    }
    // An API error is reported plainly; no key or no task does not start.
    {
        auto api = std::make_unique<FakeApi>();
        api->replies.push_back({401, R"({"type":"error","error":{"type":"authentication_error","message":"invalid x-api-key"}})"});
        Agent a(automation::Commands(), d.host, automation::AgentSettings(), std::move(api), key);
        CHECK(a.Start("x"));
        RunAgent(a);
        CHECK(a.state() == Agent::State::Failed && a.error().find("401") != std::string::npos && a.error().find("refused") != std::string::npos);
        Agent nokey(automation::Commands(), d.host, automation::AgentSettings(), std::make_unique<FakeApi>(), "");
        CHECK(!nokey.Start("x") && nokey.error().find("ANTHROPIC_API_KEY") != std::string::npos);
        CHECK(!a.Start("   "));
    }
    // A long command goes on as a job between ticks (play.step of many frames).
    {
        CHECK(d.Run("play.start").ok);
        auto api = std::make_unique<FakeApi>();
        api->replies.push_back({200, Answer(ToolUse("p1", "play_step", R"({"frames":120})"), "tool_use")});
        api->replies.push_back({200, Answer("{\"type\":\"text\",\"text\":\"played\"}", "end_turn")});
        automation::AgentSettings st;
        st.askFirst = false;
        Agent a(automation::Commands(), d.host, st, std::move(api), key);
        CHECK(a.Start("play a bit"));
        a.Tick();   // the answer arrives; play.step starts as a job
        CHECK(a.state() == Agent::State::Running && !a.steps().empty() && !a.steps()[0].job.empty());
        RunAgent(a, 100000);
        CHECK(a.state() == Agent::State::Done && a.steps()[0].result.data.Get("frames")->number == 120);
        CHECK(d.Run("play.stop").ok);
    }
    // The editor's agent (the AI Agent panel's state) starts on the editor's own host, and explains a missing key.
    {
        oked::automation::EditorAgent& ea = oked::automation::TheEditorAgent();
        ea.findKey = [](std::string* s) { if (s) s->clear(); return std::string(); };
        std::string err;
        CHECK(!ea.Start(d.ed, "anything", err) && err.find("ANTHROPIC_API_KEY") != std::string::npos);
        ea.findKey = [](std::string* s) { if (s) *s = "test"; return std::string("k"); };
        ea.makeTransport = [] {
            auto f = std::make_unique<FakeApi>();
            f->replies.push_back({200, Answer("{\"type\":\"text\",\"text\":\"nothing to do\"}", "end_turn")});
            return std::unique_ptr<automation::AgentTransport>(std::move(f));
        };
        CHECK(ea.Start(d.ed, "say hi", err));
        for (int i = 0; i < 10 && ea.Running(); ++i) oked::automation::AgentFrame(d.ed);
        CHECK(ea.agent && ea.agent->state() == Agent::State::Done && ea.agent->finalText() == "nothing to do");
        ea.agent.reset();
        ea.host.reset();
        ea.ed = nullptr;
    }
}


// ---- The chat (Connect to Claude > AI Agent): follow-ups, streaming, tool filtering, request size, the editor's chats -

/// One SSE event as the Messages API streams it.
std::string Sse(const char* name, const std::string& data) { return std::string("event: ") + name + "\ndata: " + data + "\n\n"; }

void TestChatAgent(Driver& d) {
    RUN_SUITE("AI chat: follow-up keeps the history, a streamed answer, chat only / look only tool lists, request sizes, the editor's chats (fake API)");
    using automation::Agent;
    namespace ch = automation::chat;
    const std::string key = "sk-test-SECRET-456";
    CHECK(d.Run("scene.new", R"({"template":"empty","discard":true})").ok);

    // The request size: every tool (the old way, every request), fewer groups, look only, chat only, and tool search
    // (the default: every allowed tool goes deferred). Printed for the report. "Loaded" is what the model reads up
    // front: the request without the deferred tools' definitions (those are sent but load only when searched for).
    {
        automation::AgentSettings st;
        std::size_t sizes[5] = {0, 0, 0, 0, 0};
        std::size_t loaded[5] = {0, 0, 0, 0, 0};
        std::size_t tools[5] = {0, 0, 0, 0, 0};
        const char* names[5] = {"all tools", "scene group only", "look only", "chat only", "tool search (default)"};
        for (int k = 0; k < 5; ++k) {
            st.chat = ch::ChatSettings();
            if (k < 4) st.chat.toolSearch = false;
            if (k == 1) st.chat.toolGroups = ch::kGroupScene;
            if (k == 2) st.chat.toolMode = ch::ToolMode::LookOnly;
            if (k == 3) st.chat.toolMode = ch::ToolMode::ChatOnly;
            Agent a(automation::Commands(), d.host, st, std::make_unique<FakeApi>(), key);
            CHECK(a.Start("hello"));
            Value body = a.RequestBody();
            sizes[k] = okay::json::Write(body).size();
            tools[k] = body.Get("tools") ? body.Get("tools")->array.size() : 0;
            if (Value* tl = const_cast<Value*>(body.Get("tools"))) {
                std::vector<Value> up;
                for (Value& t : tl->array) if (!(t.Get("defer_loading") && t.Get("defer_loading")->boolean)) up.push_back(t);
                tl->array = std::move(up);
            }
            loaded[k] = okay::json::Write(body).size();
            a.Stop();
            std::cout << "  request size, " << names[k] << ": " << sizes[k] << " bytes (about " << sizes[k] / 4 << " tokens), " << tools[k]
                      << " tools; loaded up front " << loaded[k] << " bytes (about " << loaded[k] / 4 << " tokens)\n";
        }
        CHECK(tools[0] > 50 && tools[1] < tools[0] && tools[2] < tools[0] && tools[3] == 0);
        CHECK(sizes[3] * 20 < sizes[0]);   // chat only is a small fraction of the full tool list
        CHECK(tools[4] == tools[0] + 1 && loaded[4] * 10 < sizes[0]);   // every tool deferred, plus the search tool
        // Tool search: the search tool first and not deferred; every other tool deferred, sorted by name.
        {
            st.chat = ch::ChatSettings();
            Agent a(automation::Commands(), d.host, st, std::make_unique<FakeApi>(), key);
            CHECK(a.Start("hello"));
            const Value body = a.RequestBody();
            const Value* tl = body.Get("tools");
            CHECK(tl && tl->array.size() > 2);
            if (tl && tl->array.size() > 2) {
                CHECK(tl->array[0].Get("type") && tl->array[0].Get("type")->string == Agent::kToolSearchType &&
                      tl->array[0].Get("name")->string == Agent::kToolSearchName && !tl->array[0].Get("defer_loading"));
                bool allDeferred = true, sorted = true;
                for (std::size_t i = 1; i < tl->array.size(); ++i) {
                    allDeferred &= tl->array[i].Get("defer_loading") && tl->array[i].Get("defer_loading")->boolean;
                    if (i > 1) sorted &= tl->array[i - 1].Get("name")->string < tl->array[i].Get("name")->string;
                }
                CHECK(allDeferred && sorted);
            }
            // The new defaults: effort low, smaller limits and answers.
            CHECK(body.Get("output_config") && body.Get("output_config")->Get("effort")->string == "low");
            CHECK(st.maxTokens == 200000 && st.maxCostUsd == 1.0 && st.resultChars == 8000);
            a.Stop();
        }
        // Look only: nothing that changes the scene is offered.
        st.chat = ch::ChatSettings();
        st.chat.toolMode = ch::ToolMode::LookOnly;
        Agent look(automation::Commands(), d.host, st, std::make_unique<FakeApi>(), key);
        CHECK(look.Start("hello"));
        bool mutating = false, create = false;
        const Value lookBody = look.RequestBody();   // kept: a loop over a temporary's member would read freed memory
        CHECK(lookBody.Get("tools") != nullptr);
        for (const Value& t : lookBody.Get("tools")->array) {
            create |= t.Get("name")->string == "object_create";
            for (const automation::Command* c : automation::Commands().List())
                if (automation::McpServer::ToolName(c->name) == t.Get("name")->string && (c->flags & automation::flag::Mutates) && c->name.rfind("automation.", 0) != 0) mutating = true;
        }
        CHECK(!create && !mutating);
        look.Stop();
    }
    // A follow-up in the same chat sends the history; the answer streams in as server-sent events.
    {
        auto api = std::make_unique<FakeApi>();
        FakeApi* f = api.get();
        f->replies.push_back({200, Answer("{\"type\":\"text\",\"text\":\"Hi! What shall we build?\"}", "end_turn", 300, 20)});
        const std::string stream =
            Sse("message_start", R"({"type":"message_start","message":{"id":"m2","type":"message","role":"assistant","content":[],"usage":{"input_tokens":400,"output_tokens":1,"cache_read_input_tokens":1000}}})") +
            Sse("ping", R"({"type":"ping"})") +
            Sse("content_block_start", R"({"type":"content_block_start","index":0,"content_block":{"type":"text","text":""}})") +
            Sse("content_block_delta", R"({"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":"A **tower**"}})") +
            Sse("content_block_delta", R"({"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":" of cubes."}})") +
            Sse("content_block_stop", R"({"type":"content_block_stop","index":0})") +
            Sse("message_delta", R"({"type":"message_delta","delta":{"stop_reason":"end_turn"},"usage":{"output_tokens":9}})") +
            Sse("message_stop", R"({"type":"message_stop"})");
        f->replies.push_back({200, stream});
        automation::AgentSettings st;
        st.chat.toolMode = ch::ToolMode::ChatOnly;
        Agent a(automation::Commands(), d.host, st, std::move(api), key);
        CHECK(a.Start("hello"));
        RunAgent(a);
        CHECK(a.state() == Agent::State::Done && a.replyText() == "Hi! What shall we build?");
        CHECK(a.Continue("make something tall"));
        RunAgent(a);
        CHECK(a.state() == Agent::State::Done && a.replyText() == "A **tower** of cubes.");
        CHECK(f->sent.size() == 2 && f->sent[1].stream);
        const Value second = J(f->sent[1].body);
        const Value& msgs = *second.Get("messages");
        CHECK(msgs.array.size() == 3 && msgs.array[0].Get("role")->string == "user" && msgs.array[1].Get("role")->string == "assistant" &&
              msgs.array[2].Get("role")->string == "user");
        CHECK(!second.Get("tools") && second.Get("stream") && second.Get("stream")->boolean);
        const ch::Usage u = a.usage();
        CHECK(u.input == 400 && u.cacheRead == 1000 && u.output == 9);
        CHECK(a.history().array.size() == 4);   // the answer is kept for the next follow-up
    }
    // Caching works only if each request starts with the same bytes as the one before: the tools, the system prompt
    // and the earlier messages. Three requests (a tool call, its answer, a follow-up) are checked byte for byte.
    {
        auto api = std::make_unique<FakeApi>();
        FakeApi* f = api.get();
        f->replies.push_back({200, Answer(ToolUse("toolu_p1", "scene_info", "{}"), "tool_use", 1200, 30)});
        f->replies.push_back({200, Answer("{\"type\":\"text\",\"text\":\"The scene is empty.\"}", "end_turn", 300, 10)});
        f->replies.push_back({200, Answer("{\"type\":\"text\",\"text\":\"Still empty.\"}", "end_turn", 300, 10)});
        automation::AgentSettings st;
        st.askFirst = false;
        st.chat.stream = false;
        Agent a(automation::Commands(), d.host, st, std::move(api), key);
        CHECK(a.Start("what is in the scene?"));
        RunAgent(a);
        CHECK(a.state() == Agent::State::Done);
        CHECK(a.Continue("and now?"));
        RunAgent(a);
        CHECK(a.state() == Agent::State::Done && f->sent.size() == 3);
        bool samePrefix = f->sent.size() == 3;
        for (std::size_t r = 1; r < f->sent.size(); ++r) {
            const Value p = J(f->sent[r - 1].body), q = J(f->sent[r].body);
            samePrefix &= okay::json::Write(*p.Get("tools")) == okay::json::Write(*q.Get("tools"));
            samePrefix &= okay::json::Write(*p.Get("system")) == okay::json::Write(*q.Get("system"));
            const auto& pm = p.Get("messages")->array;
            const auto& qm = q.Get("messages")->array;
            samePrefix &= pm.size() < qm.size();
            for (std::size_t i = 0; i < pm.size() && i < qm.size(); ++i) samePrefix &= okay::json::Write(pm[i]) == okay::json::Write(qm[i]);
            samePrefix &= q.Get("cache_control") && q.Get("cache_control")->Get("type")->string == "ephemeral";
        }
        CHECK(samePrefix);
        // The token line shows the cached part apart.
        ch::Message m;
        m.usage.input = 300;
        m.usage.cacheRead = 12000;
        m.usage.output = 40;
        CHECK(ch::UsageLine(m).find("cached 12,000") != std::string::npos);
    }
    // A long chat: once over the limit, answers older than the last 3 tool calls become a note; thinking goes; a second
    // trim changes nothing (so the cached prefix is rewritten once, not on every turn).
    {
        Value msgs = Value::Arr();
        const std::string big(4000, 'x');
        msgs.Push(Value::Obj().Set("role", Value::Str("user")).Set("content", Value::Str("build a town")));
        for (int i = 0; i < 6; ++i) {
            const std::string id = "toolu_t" + std::to_string(i);
            Value as = Value::Arr();
            as.Push(Value::Obj().Set("type", Value::Str("thinking")).Set("thinking", Value::Str("hmm")).Set("signature", Value::Str("sig")));
            as.Push(Value::Obj().Set("type", Value::Str("tool_use")).Set("id", Value::Str(id)).Set("name", Value::Str("scene_info")).Set("input", Value::Obj()));
            msgs.Push(Value::Obj().Set("role", Value::Str("assistant")).Set("content", std::move(as)));
            Value us = Value::Arr();
            us.Push(Value::Obj().Set("type", Value::Str("tool_result")).Set("tool_use_id", Value::Str(id)).Set("content", Value::Str(big)));
            msgs.Push(Value::Obj().Set("role", Value::Str("user")).Set("content", std::move(us)));
        }
        Value small = msgs;
        CHECK(!Agent::TrimOldResults(small, 1000000, 3));   // under the limit: untouched
        CHECK(Agent::TrimOldResults(msgs, 2000, 3));
        int removed = 0, kept = 0, thinking = 0;
        for (const Value& m : msgs.array)
            for (const Value& b : m.Get("content")->IsArray() ? m.Get("content")->array : std::vector<Value>()) {
                if (b.Get("type")->string == "thinking") ++thinking;
                if (b.Get("type")->string != "tool_result") continue;
                if (b.Get("content")->string == Agent::kRemovedResult) ++removed; else if (b.Get("content")->string == big) ++kept;
            }
        CHECK(removed == 3 && kept == 3 && thinking == 0);
        CHECK(Agent::EstimateTokens(msgs) < 4000);
        CHECK(!Agent::TrimOldResults(msgs, 2000, 3));   // nothing left to change
        // A long answer is cut, with a note; never inside a UTF-8 character.
        const std::string cut = Agent::CutResult(std::string(10, 'a') + "\xC3\xA9" + std::string(100, 'b'), 11);
        CHECK(cut.rfind("aaaaaaaaaa\n(cut: ", 0) == 0 && cut.find("ask for a narrower query") != std::string::npos);
    }
    // Review fixes (token round). An answer that was only thinking keeps a note, never empty content (the API refuses it).
    {
        Value msgs = Value::Arr();
        msgs.Push(Value::Obj().Set("role", Value::Str("user")).Set("content", Value::Str(std::string(20000, 'q'))));
        Value as = Value::Arr();
        as.Push(Value::Obj().Set("type", Value::Str("thinking")).Set("thinking", Value::Str("hmm")).Set("signature", Value::Str("sig")));
        msgs.Push(Value::Obj().Set("role", Value::Str("assistant")).Set("content", std::move(as)));
        CHECK(Agent::TrimOldResults(msgs, 1000, 3));
        const Value* c = msgs.array[1].Get("content");
        CHECK(c && c->IsArray() && c->array.size() == 1 && c->array[0].Get("type")->string == "text");
    }
    // Effort and tool search only where the model has them (the API refuses effort on Haiku 4.5 / Sonnet 4.5 and older,
    // xhigh on the 4.6 models; tool search on Opus 4.1 and older).
    {
        CHECK(Agent::EffortForModel("claude-opus-5-5", "low") == "low");
        CHECK(Agent::EffortForModel("claude-haiku-5-5", "xhigh") == "xhigh");
        CHECK(Agent::EffortForModel("claude-haiku-4-5", "low").empty());
        CHECK(Agent::EffortForModel("claude-haiku-4-5-20251001", "low").empty());
        CHECK(Agent::EffortForModel("claude-sonnet-4-6", "xhigh") == "high");
        CHECK(Agent::EffortForModel("claude-opus-4-5-20251101", "max") == "high");
        CHECK(Agent::EffortForModel("claude-opus-5-5", "").empty());
        CHECK(Agent::ToolSearchForModel("claude-opus-5-5") && Agent::ToolSearchForModel("claude-haiku-4-5") && !Agent::ToolSearchForModel("claude-opus-4-1"));
        automation::AgentSettings st;
        st.model = "claude-haiku-4-5";
        Agent a(automation::Commands(), d.host, st, std::make_unique<FakeApi>(), key);
        CHECK(a.Start("hello"));
        const Value body = a.RequestBody();
        CHECK(!body.Get("output_config"));
        a.Stop();
        st.model = "claude-opus-4-1";
        Agent b(automation::Commands(), d.host, st, std::make_unique<FakeApi>(), key);
        CHECK(b.Start("hello"));
        const Value bb = b.RequestBody();
        bool anyDeferred = false, searchTool = false;
        if (const Value* tl = bb.Get("tools")) for (const Value& t : tl->array) {
            anyDeferred |= t.Get("defer_loading") != nullptr;
            searchTool |= t.Get("type") != nullptr;
        }
        CHECK(bb.Get("tools") && !anyDeferred && !searchTool);
        b.Stop();
    }
    // The cost estimate prices cached input apart: a cache read is a tenth of the input price, a cache write 1.25 times.
    // (A million cached tokens read on claude-opus-5-5 is $0.40, not $4.)
    {
        auto api = std::make_unique<FakeApi>();
        api->replies.push_back({200, R"({"id":"m","type":"message","role":"assistant","content":[{"type":"text","text":"ok"}],"stop_reason":"end_turn",)"
                                     R"("usage":{"input_tokens":0,"cache_read_input_tokens":1000000,"cache_creation_input_tokens":100000,"output_tokens":0}})"});
        automation::AgentSettings st;
        st.chat.toolMode = ch::ToolMode::ChatOnly;
        st.chat.stream = false;
        Agent a(automation::Commands(), d.host, st, std::move(api), key);
        CHECK(a.Start("hi"));
        RunAgent(a);
        CHECK(a.state() == Agent::State::Done && std::fabs(a.costUsd() - (0.4 + 0.5)) < 1e-6);
    }
    // A streamed answer cut off by the network (no message_stop): its half-received tool call is never run.
    {
        auto api = std::make_unique<FakeApi>();
        FakeApi* f = api.get();
        f->replies.push_back({200,
            Sse("message_start", R"({"type":"message_start","message":{"id":"mc","type":"message","role":"assistant","content":[],"usage":{"input_tokens":10,"output_tokens":1}}})") +
            Sse("content_block_start", R"({"type":"content_block_start","index":0,"content_block":{"type":"tool_use","id":"toolu_cut","name":"object_create","input":{}}})") +
            Sse("content_block_delta", R"({"type":"content_block_delta","index":0,"delta":{"type":"input_json_delta","partial_json":"{\"name\":\"Cut"}})")});
        automation::AgentSettings st;
        st.askFirst = false;
        Agent a(automation::Commands(), d.host, st, std::move(api), key);
        const std::size_t before = d.ed.scene().Objects().size();
        CHECK(a.Start("make a box"));
        RunAgent(a);
        CHECK(a.state() == Agent::State::Failed && a.error().find("cut off") != std::string::npos);
        CHECK(f->sent.size() == 1 && d.ed.scene().Objects().size() == before);
    }
    // A server error says it is on the service's side.
    {
        auto api = std::make_unique<FakeApi>();
        api->replies.push_back({503, R"({"type":"error","error":{"type":"api_error","message":"down"}})"});
        automation::AgentSettings st;
        st.chat.stream = false;
        Agent a(automation::Commands(), d.host, st, std::move(api), key);
        CHECK(a.Start("hi"));
        RunAgent(a);
        CHECK(a.state() == Agent::State::Failed && a.error().find("503") != std::string::npos && a.error().find("service's side") != std::string::npos);
    }
    // The lag fix: looking for Claude Code (a program start, slow) runs on a worker; the frame that asks never waits.
    {
        oked::automation::EditorAgent& ea = oked::automation::TheEditorAgent();
        const auto oldCheck = ea.checkClaudeCode;
        ea.checkClaudeCode = [] { okay::account::detail::NapMs(400); oked::automation::ClaudeCodeStatus s; s.message = "slow check"; return s; };
        ea.claudeChecked = false;
        const auto t0 = std::chrono::steady_clock::now();
        ea.CheckBackendsAsync();
        ea.PollBackends();
        const double askMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        CHECK(askMs < 100.0 && ea.checkingBackends() && !ea.claudeChecked);
        for (int i = 0; i < 2000 && ea.checkingBackends(); ++i) { ea.PollBackends(); okay::account::detail::NapMs(2); }
        CHECK(ea.claudeChecked && ea.claude.message == "slow check");
        std::cout << "  Claude Code check: the frame waited " << askMs << " ms (the check itself took 400 ms on a worker)\n";
        ea.checkClaudeCode = oldCheck;
        ea.claudeChecked = false;
    }
    // The editor's chats: Send, a follow-up, Retry, Edit; the chat holds the bubbles and the usage.
    {
        oked::automation::EditorAgent& ea = oked::automation::TheEditorAgent();
        ea.settings = automation::AgentSettings();
        ea.settings.backend = automation::AgentBackend::Api;
        ea.settings.chat.toolMode = ch::ToolMode::ChatOnly;
        ea.findKey = [](std::string* s) { if (s) *s = "test"; return std::string("k"); };
        std::vector<FakeApi*> made;
        int n = 0;
        ea.makeTransport = [&made, &n] {
            auto f = std::make_unique<FakeApi>();
            for (int i = 0; i < 4; ++i) f->replies.push_back({200, Answer("{\"type\":\"text\",\"text\":\"answer " + std::to_string(++n) + "\"}", "end_turn", 100, 10)});
            made.push_back(f.get());
            return std::unique_ptr<automation::AgentTransport>(std::move(f));
        };
        ea.chats = ch::ChatStore();
        ea.agentChat.clear();
        ea.NewChat();
        std::string err;
        auto settle = [&] { for (int i = 0; i < 50 && ea.Running(); ++i) oked::automation::AgentFrame(d.ed); oked::automation::AgentFrame(d.ed); };
        CHECK(ea.Send(d.ed, "first question", err));
        settle();
        CHECK(ea.Send(d.ed, "second question", err));
        settle();
        ch::Conversation* c = ea.chats.Current();
        CHECK(c && c->messages.size() == 4 && c->messages[1].text == "answer 1" && c->messages[3].text == "answer 2");
        CHECK(c && c->title == "first question" && !c->messages[3].streaming && c->messages[3].usage.Total() == 110);
        CHECK(made.size() == 1);   // the same agent went on: one conversation, the history sent again
        CHECK(!made.empty() && J(made[0]->sent.back().body).Get("messages")->array.size() == 3);
        // Retry: the last answer is dropped and asked for again from the history before it (a new agent, so a new fake
        // transport: its first scripted answer is number 5).
        CHECK(ea.Retry(d.ed, err));
        settle();
        CHECK(c->messages.size() == 4 && c->messages[3].text == "answer 5" && made.size() == 2);
        CHECK(J(made[1]->sent.back().body).Get("messages")->array.size() == 3);   // first question, answer 1, second question
        // Edit the first question: it and everything after it go; its text comes back for the input box.
        std::string text;
        CHECK(ea.EditMessage(0, text) && text == "first question" && c->messages.empty());
        CHECK(ea.Send(d.ed, "first question, again", err));
        settle();
        CHECK(c->messages.size() == 2 && c->messages[1].text == "answer 9" && made.size() == 3);
        CHECK(J(made.back()->sent.back().body).Get("messages")->array.size() == 1);   // nothing of the old chat went with it
        ea.agent.reset();
        ea.host.reset();
        ea.ed = nullptr;
        ea.chats = ch::ChatStore();
        ea.agentChat.clear();
        ea.settings = automation::AgentSettings();
    }
}


// ---- The AI agent on Claude Code (the person's Claude plan), against a fake claude program --------------------------

#if !defined(_WIN32) && defined(OKAY_TEST_PYTHON)
void SetEnv(const char* k, const std::string& v) { if (v.empty()) unsetenv(k); else setenv(k, v.c_str(), 1); }

/// Run the editor's frames (the link and the agent) until `done` or 30 seconds.
template <class F> bool Frames(Driver& d, F done) {
    for (int i = 0; i < 15000; ++i) {
        if (done()) return true;
        oked::automation::LinkPoll(d.ed, true);
        oked::automation::AgentFrame(d.ed);
        okay::account::detail::NapMs(2);
    }
    return done();
}

void TestClaudeCodeBackend(Driver& d, const TempDir& tmp) {
    RUN_SUITE("AI agent on Claude Code (your Claude plan): detection, the command line, a run through the link, approval, Stop, undo, sign-in errors (fake claude)");
    using automation::Agent;
    namespace oa = oked::automation;
    const std::vector<std::string> fake = {OKAY_TEST_PYTHON, "-I", OKAY_TEST_FAKE_CLAUDE};
    // Detection: OKAY_CLAUDE_CODE names the program; `auth status` says signed in or not.
    SetEnv("OKAY_CLAUDE_CODE", std::string(OKAY_TEST_PYTHON) + "|-I|" + OKAY_TEST_FAKE_CLAUDE);
    SetEnv("FAKE_CLAUDE_MODE", "");
    oa::ClaudeCodeStatus st = oa::CheckClaudeCode();
    CHECK(st.found && st.signedIn && st.method == "claude.ai" && st.program == fake);
    SetEnv("FAKE_CLAUDE_MODE", "signed_out");
    st = oa::CheckClaudeCode();
    CHECK(st.found && !st.signedIn && st.message.find("run `claude` once") != std::string::npos);
    // Not installed: nothing named, nothing on PATH, nothing in the install folders.
    const std::string path = std::getenv("PATH") ? std::getenv("PATH") : "", home = std::getenv("HOME") ? std::getenv("HOME") : "";
    SetEnv("OKAY_CLAUDE_CODE", "");
    SetEnv("PATH", tmp.Sub("nothing-here"));
    SetEnv("HOME", tmp.root);
    st = oa::CheckClaudeCode();
    CHECK(!st.found && st.message.find("not installed") != std::string::npos);
    SetEnv("PATH", path);
    SetEnv("HOME", home);
    SetEnv("OKAY_CLAUDE_CODE", std::string(OKAY_TEST_PYTHON) + "|-I|" + OKAY_TEST_FAKE_CLAUDE);
    SetEnv("FAKE_CLAUDE_MODE", "");

    // The command line: our MCP server only, no built-in tools, only our tools, the session tag, the step limit.
    automation::AgentSettings cs;
    cs.claudeProgram = {"claude"};
    cs.okayProgram = {"/x/okay"};
    cs.maxSteps = 7;
    const std::vector<std::string> args = Agent::ClaudeCodeArgs(cs, "do it", "TAG1");
    auto after = [&](const char* k) { for (std::size_t i = 0; i + 1 < args.size(); ++i) if (args[i] == k) return args[i + 1]; return std::string("?"); };
    CHECK(after("-p") == "do it" && after("--output-format") == "stream-json" && after("--tools") == "" && after("--max-turns") == "7");
    CHECK(after("--allowedTools") == "mcp__okayspace" && after("--permission-mode") == "dontAsk");
    CHECK(std::find(args.begin(), args.end(), "--strict-mcp-config") != args.end());
    CHECK(after("--mcp-config").find("\"--session-tag\",\"TAG1\"") != std::string::npos && after("--mcp-config").find("/x/okay") != std::string::npos);

    // The editor's agent: the signed-in Claude Code becomes the default backend.
    oa::EditorAgent& ea = oa::TheEditorAgent();
    ea.claudeChecked = false;
    ea.settings = automation::AgentSettings();
    ea.CheckBackends();
    CHECK(ea.settings.backend == automation::AgentBackend::ClaudeCode);
    ea.okayProgram = {"/unused/okay"};   // the fake reaches the link itself
    SetEnv("ANTHROPIC_API_KEY", "dummy-value-that-must-not-reach-claude-code");   // the fake refuses to run when it sees one

    // 1. A full run in Auto: two commands through the link, each an undo step; Undo this run takes both back.
    CHECK(d.Run("scene.new", R"({"template":"empty","discard":true})").ok);
    ea.settings.askFirst = false;
    std::string err;
    CHECK(ea.Start(d.ed, "make a box and lift it", err));
    CHECK(Frames(d, [&] { return !ea.Running(); }));
    CHECK(ea.agent && ea.agent->state() == Agent::State::Done);
    if (ea.agent && ea.agent->state() != Agent::State::Done) std::cout << "  (claude code run: " << ea.agent->error() << ")\n";
    GameObject* box = d.ed.scene().Find("PlanBox");
    CHECK(box && std::fabs(box->transform->localPosition.y - 2.0f) < 1e-4f);
    CHECK(ea.agent && ea.agent->steps().size() == 2 && ea.agent->steps()[0].state == automation::AgentStep::State::Done &&
          ea.agent->steps()[0].command == "object.create" && ea.agent->plan().find("1. Make a box") == 0 &&
          ea.agent->finalText() == "Made PlanBox and lifted it." && ea.agent->costUsd() == 0.0 && ea.agent->undoSteps() == 2);
    // Claude Code repeats a message's usage on each of its blocks; counted once per message (and the result's total wins),
    // the run is 750 in + 90 out. (Adding every event, as before, made it 1,070 plus the result.)
    CHECK(ea.agent && ea.agent->tokensUsed() == 840);
    if (ea.agent && ea.agent->tokensUsed() != 840) std::cout << "  (tokens counted: " << ea.agent->tokensUsed() << ")\n";
    // The chat got the reply: the plan and the summary as one bubble, the two steps under it.
    if (const automation::chat::Conversation* cc = ea.chats.Current()) {
        CHECK(cc->messages.size() == 2 && cc->messages[1].steps.size() == 2 && cc->messages[1].text.find("Made PlanBox") != std::string::npos &&
              cc->messages[1].onPlan && !cc->claudeSession.empty());
    } else CHECK(false);
    CHECK(ea.agent && ea.agent->UndoRun() && !d.ed.scene().Find("PlanBox"));

    // 1b. Only chat: no MCP server is given (no tool list), the text streams; a follow-up resumes the same session and a
    // Retry forks it from the point before the last question.
    {
        const std::string logFile = tmp.Sub("fake_claude_args.txt");
        SetEnv("FAKE_CLAUDE_LOG", logFile);
        ea.settings.chat.toolMode = automation::chat::ToolMode::ChatOnly;
        ea.NewChat();
        CHECK(ea.Send(d.ed, "hello there", err));
        CHECK(Frames(d, [&] { return !ea.Running(); }));
        automation::chat::Conversation* cc = ea.chats.Current();
        CHECK(cc && cc->messages.size() == 2 && cc->messages[1].text == "You asked: hello there");
        const std::string session = cc ? cc->claudeSession : std::string();
        CHECK(!session.empty());
        CHECK(ea.Send(d.ed, "and again", err));
        CHECK(Frames(d, [&] { return !ea.Running(); }));
        CHECK(cc && cc->messages.size() == 4 && cc->messages[3].text == "You asked: and again (resumed " + session + ")");
        CHECK(ea.Retry(d.ed, err));
        CHECK(Frames(d, [&] { return !ea.Running(); }));
        CHECK(cc && cc->messages.size() == 4 && cc->messages[3].text.find("You asked: and again (resumed ") == 0);
        std::ifstream lf(logFile);
        std::vector<Value> lines;
        for (std::string line; std::getline(lf, line);) if (!line.empty()) lines.push_back(J(line));
        auto has = [](const Value& v, const std::string& w) { for (const Value& x : v.array) if (x.string == w) return true; return false; };
        auto after = [](const Value& v, const std::string& k) { for (std::size_t i = 0; i + 1 < v.array.size(); ++i) if (v.array[i].string == k) return v.array[i + 1].string; return std::string(); };
        CHECK(lines.size() == 3);
        if (lines.size() == 3) {
            CHECK(!has(lines[0], "--resume") && after(lines[0], "--mcp-config").find("okayspace") == std::string::npos);
            CHECK(after(lines[1], "--resume") == session && !has(lines[1], "--fork-session"));
            CHECK(after(lines[2], "--resume") == session && has(lines[2], "--fork-session"));
        }
        SetEnv("FAKE_CLAUDE_LOG", "");
        ea.settings.chat.toolMode = automation::chat::ToolMode::LookAndChange;
    }

    // 2. Ask first: the link holds the call; the panel's Skip answers "not allowed" and nothing is made.
    SetEnv("FAKE_CLAUDE_MODE", "one");
    ea.settings.askFirst = true;
    CHECK(ea.Start(d.ed, "make a box", err));
    CHECK(Frames(d, [&] { return ea.agent->state() == Agent::State::WaitingApproval || !ea.Running(); }));
    const automation::AgentStep* w = ea.agent->WaitingStep();
    CHECK(w && w->command == "object.create" && w->plain.find("Create a cube called \"PlanBox\"") == 0);
    CHECK(!d.ed.scene().Find("PlanBox"));   // held, not run
    ea.agent->Approve(false);
    CHECK(Frames(d, [&] { return !ea.Running(); }));
    CHECK(ea.agent->state() == Agent::State::Done && !d.ed.scene().Find("PlanBox") &&
          !ea.agent->steps().empty() && ea.agent->steps()[0].state == automation::AgentStep::State::Skipped);
    // ... and Allow runs it.
    CHECK(ea.Start(d.ed, "make a box", err));
    CHECK(Frames(d, [&] { return ea.agent->state() == Agent::State::WaitingApproval || !ea.Running(); }));
    ea.agent->Approve(true);
    CHECK(Frames(d, [&] { return !ea.Running(); }));
    CHECK(ea.agent->state() == Agent::State::Done && d.ed.scene().Find("PlanBox") && ea.agent->undoSteps() == 1);
    CHECK(ea.agent->UndoRun());

    // 3. Stop ends the program mid-run; what it made stays undoable.
    SetEnv("FAKE_CLAUDE_MODE", "slow");
    ea.settings.askFirst = false;
    CHECK(ea.Start(d.ed, "make a box slowly", err));
    CHECK(Frames(d, [&] { return !ea.agent->steps().empty() && ea.agent->steps()[0].state == automation::AgentStep::State::Done; }));
    const auto t0 = std::chrono::steady_clock::now();
    ea.agent->Stop();
    CHECK(ea.agent->state() == Agent::State::Stopped && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5));
    CHECK(ea.agent->undoSteps() == 1 && ea.agent->UndoRun() && !d.ed.scene().Find("PlanBox"));

    // 4. Claude Code not signed in during a run: said plainly.
    SetEnv("FAKE_CLAUDE_MODE", "fail_login");
    CHECK(ea.Start(d.ed, "anything", err));
    CHECK(Frames(d, [&] { return !ea.Running(); }));
    CHECK(ea.agent->state() == Agent::State::Failed && ea.agent->error().find("not signed in") != std::string::npos);
    // ... and before a run: Start refuses with the reason.
    // (The sign-in is checked when the window opens, not on every message, so the test asks for a fresh check here.)
    SetEnv("FAKE_CLAUDE_MODE", "signed_out");
    ea.claudeChecked = false;
    CHECK(!ea.Start(d.ed, "anything", err) && err.find("not signed in") != std::string::npos);

    SetEnv("FAKE_CLAUDE_MODE", "");
    SetEnv("ANTHROPIC_API_KEY", "");
    SetEnv("OKAY_CLAUDE_CODE", "");
    ea.agent.reset();
    ea.host.reset();
    ea.ed = nullptr;
    oa::LinkFlag() = false;
    oa::LinkPoll(d.ed, false);
}
#endif

void TestClaudeConnect(const TempDir& tmp) {
    RUN_SUITE("Connect to Claude: the Claude Desktop config merge, its backup, broken JSON refused, the Claude Code line");
    namespace cc = okay::claudeconnect;
    std::string out, err;
    // Other servers and settings stay; only okayspace is added.
    const std::string before = R"({"globalShortcut":"Ctrl+Space","mcpServers":{"files":{"command":"npx","args":["-y","fs"]}},"theme":"dark"})";
    CHECK(cc::MergeDesktopConfig(before, "C:/Program Files/OkaySpace/Tools/okay.exe", out, err));
    Value v = J(out);
    CHECK(v.Get("globalShortcut") && v.Get("globalShortcut")->string == "Ctrl+Space" && v.Get("theme")->string == "dark");
    CHECK(v.Get("mcpServers")->Get("files") && v.Get("mcpServers")->Get("files")->Get("command")->string == "npx");
    const Value* ours = v.Get("mcpServers")->Get("okayspace");
    CHECK(ours && ours->Get("command")->string == "C:/Program Files/OkaySpace/Tools/okay.exe" && ours->Get("args")->array[0].string == "mcp");
    CHECK(v.object.front().first == "globalShortcut");   // the order of keys is kept
    // Run again with another path: updated, not doubled.
    CHECK(cc::MergeDesktopConfig(out, "D:/Okay/okay.exe", out, err));
    v = J(out);
    CHECK(v.Get("mcpServers")->object.size() == 2 && v.Get("mcpServers")->Get("okayspace")->Get("command")->string == "D:/Okay/okay.exe");
    // Broken JSON is refused with the reason; a config that is not an object too.
    CHECK(!cc::MergeDesktopConfig("{\"mcpServers\": {", "okay", out, err) && err.find("not valid JSON") != std::string::npos);
    CHECK(!cc::MergeDesktopConfig("[1,2]", "okay", out, err));
    CHECK(!cc::MergeDesktopConfig(R"({"mcpServers":[]})", "okay", out, err));
    // On disk: a missing file (and folder) is made; an existing one is backed up first; a broken one is left alone.
    const std::string path = tmp.Sub("Claude/claude_desktop_config.json");
    cc::SetupResult res = cc::AddToDesktopConfig(path, "/opt/okay space/okay");
    CHECK(res.ok && res.created && fs::exists(path) && res.backup.empty() && res.message.find(cc::kAfterSetup) != std::string::npos);
    { std::ofstream f(path, std::ios::trunc); f << before; }
    res = cc::AddToDesktopConfig(path, "/opt/okay space/okay");
    CHECK(res.ok && !res.created && fs::exists(path + ".bak"));
    { std::ifstream b(path + ".bak"); std::string t((std::istreambuf_iterator<char>(b)), {}); CHECK(t == before); }
    { std::ifstream f(path); std::string t((std::istreambuf_iterator<char>(f)), {}); Value w = J(t); CHECK(w.Get("mcpServers")->Get("files") && w.Get("mcpServers")->Get("okayspace")); }
    { std::ofstream f(path, std::ios::trunc); f << "{ broken"; }
    res = cc::AddToDesktopConfig(path, "/opt/okay space/okay");
    { std::ifstream f(path); std::string t((std::istreambuf_iterator<char>(f)), {}); CHECK(!res.ok && t == "{ broken"); }
    CHECK(!cc::AddToDesktopConfig(path, "").ok);
    // The Claude Code line: a path with spaces in quotes.
    CHECK(cc::ClaudeCodeCommand("C:\\Program Files\\OkaySpace\\Tools\\okay.exe") == "claude mcp add okayspace -- \"C:\\Program Files\\OkaySpace\\Tools\\okay.exe\" mcp");
    CHECK(cc::ClaudeCodeCommand("/usr/local/bin/okay") == "claude mcp add okayspace -- /usr/local/bin/okay mcp");
    // okay.exe is found beside the program or in its Tools folder.
    fs::create_directories(tmp.Sub("install/Tools"));
#if defined(_WIN32)
    const char* exe = "okay.exe";
#else
    const char* exe = "okay";
#endif
    { std::ofstream f(tmp.Sub(std::string("install/Tools/") + exe)); f << "x"; }
    CHECK(!cc::FindOkayProgram(tmp.Sub("install")).empty() && !cc::FindOkayProgram(tmp.Sub("install/Tools")).empty());
    CHECK(cc::FindOkayProgram(tmp.Sub("nowhere")).empty());
    // The launcher's layouts (owner, v2.904.0.588: "okay program: (not found)"): the updater puts okay.exe in Tools/ beside the editor, both
    // for the launcher's own install and for a version on the Versions page (Versions/<v>/Tools); the editor runs from that Tools folder.
    fs::create_directories(tmp.Sub("launcher/Versions/2.910.0/Tools"));
    { std::ofstream f(tmp.Sub(std::string("launcher/Versions/2.910.0/Tools/") + exe)); f << "x"; }
    const std::string inVersion = cc::FindOkayProgram(tmp.Sub("launcher/Versions/2.910.0/Tools"));
    CHECK(!inVersion.empty() && fs::path(inVersion).parent_path().filename() == "Tools" &&
          fs::path(inVersion).parent_path().parent_path().filename() == "2.910.0");
    CHECK(cc::FindOkayProgram(tmp.Sub("launcher/Versions/2.910.0")) == inVersion);
    // One spelling for one file, however the folder was written (on Windows the two calls above differed only in '/'
    // against '\'; a "." in the folder shows the same thing here).
    CHECK(cc::FindOkayProgram(tmp.Sub("launcher/Versions/2.910.0/Tools/.")) == inVersion);
    CHECK(cc::FindOkayProgram(tmp.Sub("launcher/Versions/2.910.0/./")) == inVersion);
}

} // namespace

// ---- World Building through the commands, the registry, and the agent's stability ------------------------------------

/// world.check finds nothing; what it found is printed when it does.
bool CheckIsClean(Driver& d, const char* params = "{}") {
    const Result r = d.Run("world.check", params);
    if (r.ok && !d.D(r, "ok")->boolean) std::cout << "  left: " << json::Write(*d.D(r, "issues")).substr(0, 900) << "\n";
    return r.ok && d.D(r, "ok")->boolean;
}

void TestWorld(Driver& d, const TempDir& tmp) {
    RUN_SUITE("World Building commands: place a level in one undo step, read it back, the ground, the check and its fix, sky and fog, the Scene view camera");
    CHECK(d.Run("scene.new", R"({"template":"empty","discard":true})").ok);
    const int undo0 = d.ed.UndoDepth();
    // A floor and a small town: 43 objects, ONE undo step (one at a time this was 43 steps and 43 scene comparisons).
    std::string items = R"({"kind":"cube","name":"Floor","position":[0,-0.5,0],"scale":[60,1,60],"color":"#4c8a3f"})";
    for (int i = 0; i < 40; ++i)
        items += ",{\"kind\":\"mesh:" + std::string(i % 2 ? "Tree" : "Pine") + "\",\"name\":\"Tree " + std::to_string(i) + "\",\"position\":[" + std::to_string(-24 + i % 20 * 2.5) +
                 ",0," + std::to_string(12 + i / 20 * 5) + "],\"rotation\":[0," + std::to_string(i * 20) + ",0],\"scale\":1.2,\"color\":[0.2,0.5,0.2],\"onGround\":true}";
    items += R"(,{"kind":"mesh:House","name":"House 1","position":[0,0,-8],"onGround":true,"color":"#b5651d"})";
    items += R"(,{"kind":"mesh:Nope","name":"Bad"})";
    Result r = d.Run("world.place", "{\"items\":[" + items + "],\"parent\":\"Town\"}");
    CHECK(r.ok && d.D(r, "placed")->number == 42 && d.D(r, "failed")->number == 1 && d.D(r, "parent")->string == "Town");
    CHECK(r.ok && d.D(r, "errors")->array.size() == 1 && d.D(r, "errors")->array[0].string.find("item 42") == 0 && d.D(r, "objects")->array.size() == 43);
    CHECK(d.ed.UndoDepth() == undo0 + 1);
    GameObject* house = d.ed.scene().Find("House 1");
    CHECK(house && house->transform->Parent() && house->transform->Parent()->gameObject->name == "Town");
    CHECK(house && std::fabs(house->GetComponent<MeshRenderer>()->color.r - 0xb5 / 255.0f) < 1e-3f);
    // Bad input is refused whole, with words the caller can act on, and changes nothing.
    r = automation::Commands().Run(d.host, "world.place", J(R"({"items":[{"kind":"cube","position":[0,1e39,0]}]})"));
    CHECK(!r.ok && r.error.code == std::string(automation::code::InvalidParams) && r.error.message.find("Item 0") == 0);
    r = automation::Commands().Run(d.host, "world.place", J(R"({"items":[{"kind":"cube","colour":"red"}]})"));
    CHECK(!r.ok && r.error.message.find("#rrggbb") != std::string::npos);
    r = automation::Commands().Run(d.host, "world.place", J(R"({"items":[{"kind":"cube","size":2}]})"));
    CHECK(!r.ok && r.error.message.find("'size' is not a field") != std::string::npos);
    r = automation::Commands().Run(d.host, "world.place", J(R"({"items":[{"kind":"mesh:Nope"}]})"));
    CHECK(!r.ok && r.error.code == std::string(automation::code::Failed));
    CHECK(d.ed.UndoDepth() == undo0 + 1);

    // Read back: rows, not one object per field. 44 objects fit in under 5,000 characters (scene.hierarchy: several times that).
    r = d.Run("world.objects", R"({"under":"Town","limit":20})");
    CHECK(r.ok && d.D(r, "total")->number == 42 && d.D(r, "count")->number == 20 && d.D(r, "more")->boolean && d.D(r, "columns")->array.size() == 6);
    if (r.ok) {
        const Value& row = d.D(r, "rows")->array[1];
        CHECK(row.array[0].string == "Town/Tree 0" && row.array[1].string == "Pine" && row.array[2].array[0].number == -24 && row.array[4].array[1].number > 1.0);
    }
    const std::size_t compact = json::Write(d.Run("world.objects", R"({"limit":500})").data).size();
    const std::size_t tree = json::Write(d.Run("scene.hierarchy", R"({"deep":true})").data).size();
    std::printf("  44 objects: world.objects %zu characters, scene.hierarchy deep %zu\n", compact, tree);
    CHECK(compact < 5000 && tree > compact * 4);
    r = d.Run("world.objects", R"({"kind":"House","boxMin":[-5,-1,-12],"boxMax":[5,10,-4],"ids":true})");
    CHECK(r.ok && d.D(r, "total")->number == 1 && d.D(r, "rows")->array[0].array[6].string == house->Guid());
    CHECK(!automation::Commands().Run(d.host, "world.objects", J(R"({"under":"Nowhere"})")).ok);

    // The ground and one object's box.
    r = d.Run("world.ground", R"({"points":[[0,0],{"x":5,"z":5},[900,0]]})");
    CHECK(r.ok && d.D(r, "hits")->number == 2 && d.D(r, "points")->array[0].array[2].number == 0 && d.D(r, "points")->array[2].array[2].IsNull());
    r = d.Run("world.bounds", R"({"object":"House 1"})");
    CHECK(r.ok && std::fabs(d.D(r, "ground")->Get("gap")->number) < 0.02 && d.D(r, "size")->array[1].number > 1.5);
    // Two more things placed badly, found by the check, settled by the fix as one undo step.
    CHECK(d.Run("world.place", R"({"items":[{"kind":"mesh:Crate","name":"Sky Crate","position":[8,6,0]},{"kind":"mesh:Barrel","name":"B1","position":[12,0,0],"onGround":true},{"kind":"mesh:Barrel","name":"B2","position":[12.1,0,0]}]})").ok);   // B2 stands inside B1 (with onGround it would be set on top of it)
    r = d.Run("world.check");
    CHECK(r.ok && !d.D(r, "ok")->boolean && d.D(r, "counts")->Get("floating")->number == 1 && d.D(r, "counts")->Get("overlap")->number == 1 && d.D(r, "checked")->number == 44);
    r = d.Run("world.distance", R"({"a":"B1","b":"B2"})");
    CHECK(r.ok && d.D(r, "distance")->number == 0 && d.D(r, "overlap")->number > 0.2);
    const int undo1 = d.ed.UndoDepth();
    r = d.Run("world.fix");
    CHECK(r.ok && d.D(r, "fixed")->number == 1 && d.D(r, "left")->Get("problems")->number == 1 && d.ed.UndoDepth() == undo1 + 1);
    CHECK(d.Run("transform.set", R"({"object":"B2","position":{"x":14,"y":0,"z":0},"space":"world"})").ok);
    CHECK(d.Run("world.snap_to_ground", R"({"objects":["B2"]})").ok);
    r = d.Run("world.check");
    if (r.ok && !d.D(r, "ok")->boolean) std::cout << "  left: " << json::Write(*d.D(r, "issues")).substr(0, 900) << "\n";
    CHECK(r.ok && d.D(r, "ok")->boolean && d.D(r, "problems")->number == 0);

    // A forest over a terrain: the engine's scatter (the Terrain inspector's button calls the same function).
    {
        GameObject* land = d.ed.scene().CreateGameObject("Land");
        land->transform->SetPosition(Vec3{200, 0, 200});
        land->AddComponent<MeshRenderer>();
        auto* t = land->AddComponent<Terrain>();
        t->size = 80.0f;
        t->Flatten(2.0f);
        t->Apply();
        d.ed.CaptureUnannouncedEdits();
        const int before = d.ed.UndoDepth();
        r = d.Run("world.scatter", R"({"terrain":"Land","kind":"Pine","count":300,"seed":7})");
        CHECK(r.ok && d.D(r, "planted")->number > 200 && d.D(r, "total")->number == d.D(r, "planted")->number && d.D(r, "layer")->string == "Land/Scatter Pine");
        CHECK(d.ed.UndoDepth() == before + 1);
        const double first = r.ok ? d.D(r, "planted")->number : 0;
        r = d.Run("world.scatter", R"({"terrain":"Land","kind":"Pine","count":100,"seed":8})");   // more into the same layer
        CHECK(r.ok && d.D(r, "total")->number == first + d.D(r, "planted")->number);
        r = d.Run("world.scatter", R"({"terrain":"Land","kind":"Pine","count":50,"minHeight":50})");   // nothing is that high
        CHECK(r.ok && d.D(r, "planted")->number == 0);
        CHECK(!automation::Commands().Run(d.host, "world.scatter", J(R"({"terrain":"House 1"})")).ok);              // not a terrain
        CHECK(!automation::Commands().Run(d.host, "world.scatter", J(R"({"terrain":"Land","count":0})")).ok);
        CHECK(!automation::Commands().Run(d.host, "world.scatter", J(R"({"terrain":"Land","minScale":2,"maxScale":1})")).ok);
        r = d.Run("world.objects", R"({"kind":"Foliage"})");
        CHECK(r.ok && d.D(r, "total")->number == 1);
        CHECK(CheckIsClean(d));   // the plants and the far terrain raise no false alarm
    }

    // Stage 2: land, water, roads, buildings and streets as commands, each one undo step; a whole plan in one world.build.
    {
        r = d.Run("object.create", R"({"kind":"terrain","name":"Menu Land"})");
        CHECK(r.ok && d.ed.scene().Find("Menu Land") && d.ed.scene().Find("Menu Land")->GetComponent<Terrain>());
        r = d.Run("object.create", R"({"kind":"water"})");
        CHECK(r.ok && d.ed.scene().Find("Calm Lake") && d.ed.scene().Find("Calm Lake")->GetComponent<Water>());
        CHECK(d.Run("object.delete", R"({"objects":["Menu Land","Calm Lake"]})").ok);
        int before = d.ed.UndoDepth();
        r = d.Run("world.terrain", R"({"name":"Valley","center":[-400,0,0],"size":160,"resolution":96,"shape":"hills","height":14,"seed":2,"low":0,"high":12})");
        CHECK(r.ok && d.D(r, "path")->string == "Valley" && std::fabs(d.D(r, "low")->number) < 0.01 && std::fabs(d.D(r, "high")->number - 12) < 0.01);
        CHECK(d.ed.UndoDepth() == before + 1);
        r = d.Run("world.terrain", R"({"object":"Valley","smooth":2,"low":0,"high":10})");   // reshape: keeps the shape, new range
        CHECK(r.ok && std::fabs(d.D(r, "high")->number - 10) < 0.01);
        CHECK(!automation::Commands().Run(d.host, "world.terrain", J(R"({"shape":"lumpy"})")).ok);
        r = automation::Commands().Run(d.host, "world.terrain", J(R"({"size":1e39})"));
        CHECK(!r.ok && r.error.code == std::string(automation::code::InvalidParams));
        CHECK(!automation::Commands().Run(d.host, "world.terrain", J(R"({"object":"House 1","smooth":1})")).ok);   // not a terrain
        r = d.Run("world.road", R"({"name":"Main Street","points":[[-470,-10],[-400,0],[-330,10]],"width":6})");
        CHECK(r.ok && d.D(r, "worstGap")->number < 0.15 && d.D(r, "length")->number > 130);
        CHECK(!automation::Commands().Run(d.host, "world.road", J(R"({"points":[[0,0]]})")).ok);
        CHECK(!automation::Commands().Run(d.host, "world.road", J(R"({"points":[[0,0],["a",1]]})")).ok);
        before = d.ed.UndoDepth();
        r = d.Run("world.street", R"({"road":"Main Street","name":"Shop","width":8,"depth":6,"max":12,"seed":3})");
        CHECK(r.ok && d.D(r, "built")->number >= 8 && d.ed.UndoDepth() == before + 1);
        CHECK(CheckIsClean(d, R"({"max":5})"));
        r = d.Run("world.building", R"({"name":"Hall","position":[-22,0,-22],"width":10,"depth":8,"floors":2,"door":"east","roof":"hip","wallColor":"#d8c8a8"})");
        if (r.ok) std::cout << "  world.building: " << json::Write(r.data).substr(0, 400) << "\n";
        CHECK(r.ok && d.D(r, "doorFacing")->array[0].number == 1 && d.D(r, "parts")->number > 10 && std::fabs(d.D(r, "box")->Get("min")->array[1].number) < 0.02);
        CHECK(!automation::Commands().Run(d.host, "world.building", J(R"({"position":[0,0,0],"floors":99})")).ok);
        r = d.Run("world.water", R"({"center":[-400,1,60],"size":40,"preset":"pond"})");
        CHECK(r.ok && d.D(r, "path")->string == "Pond");
        r = d.Run("world.scatter", R"({"terrain":"Valley","kind":"Tree","count":800,"seed":5,"keepOut":[{"min":[-420,-5,-40],"max":[-380,30,-20]}]})");
        CHECK(r.ok && d.D(r, "keptOut")->number > 0 && d.D(r, "planted")->number > 50);
        CHECK(!automation::Commands().Run(d.host, "world.scatter", J(R"({"terrain":"Valley","keepOut":[{"min":[0,0,0]}]})")).ok);
        // A tree placed on the road is found.
        CHECK(d.Run("world.place", R"({"items":[{"kind":"mesh:Tree","name":"Road Oak","position":[-400,0,0],"onGround":true}]})").ok);
        r = d.Run("world.check");
        CHECK(r.ok && d.D(r, "counts")->Get("on_road") && d.D(r, "counts")->Get("on_road")->number == 1);
        CHECK(d.Run("object.delete", R"({"objects":["Road Oak"]})").ok);
        r = d.Run("world.lighting");
        CHECK(r.ok && d.D(r, "advice") && d.D(r, "picture") && d.D(r, "picture")->Get("mean")->number > 0.0);

        // A whole plan in ONE call and ONE undo step; a bad step anywhere is refused before anything runs.
        before = d.ed.UndoDepth();
        const std::size_t objects = d.ed.scene().Objects().size();
        r = automation::Commands().Run(d.host, "world.build", J(R"({"steps":[{"command":"world.water","params":{"center":[0,0,300]}},{"command":"world.nope"}]})"));
        CHECK(!r.ok && r.error.message.find("Step 1") == 0 && d.ed.scene().Objects().size() == objects && d.ed.UndoDepth() == before);
        CHECK(!automation::Commands().Run(d.host, "world.build", J(R"({"steps":[{"command":"scene.new","params":{}}]})")).ok);   // not a building command
        CHECK(!automation::Commands().Run(d.host, "world.build", J(R"({"steps":[{"command":"world.road","params":{"width":3}}]})")).ok);   // points missing
        const std::string liveBefore = SceneSerializer::Serialize(d.ed.scene());
        r = d.Run("world.build", R"({"steps":[
            {"command":"world.terrain","params":{"name":"Isle","center":[0,0,400],"size":120,"resolution":64,"shape":"islands","height":10,"seed":4}},
            {"command":"world_water","params":{"center":[0,1.5,400],"size":160,"preset":"ocean"}},
            {"command":"world.building","params":{"name":"Hut","position":[0,0,400],"width":5,"depth":4}},
            {"command":"scene.environment","params":{"skySun":true}}]})");
        CHECK(r.ok && d.D(r, "ran")->number == 4 && d.D(r, "failed")->number == 0 && d.ed.UndoDepth() == before + 1);
        CHECK(d.ed.scene().Find("Isle") && d.ed.scene().Find("Ocean") && d.ed.scene().Find("Hut"));
        CHECK(d.Run("undo.undo").ok && !d.ed.scene().Find("Isle") && !d.ed.scene().Find("Hut"));   // the whole plan goes in one Undo
        {
            // The scene before the plan reads back as the same text (the plant layers' chunks once shifted the numbers,
            // and Redo was refused).
            Scene back("Back");
            CHECK(SceneSerializer::Deserialize(back, liveBefore) && SceneSerializer::Serialize(back) == liveBefore);
        }
        CHECK(d.Run("undo.redo").ok && d.ed.scene().Find("Hut"));
        house = d.ed.scene().Find("House 1");   // undo and redo read the scene back: every object is a new one
    }

    // Sky, fog and base light: read, change as one undo step, refuse a bad value whole.
    r = d.Run("scene.environment");
    CHECK(r.ok && d.D(r, "fog")->boolean == false && d.D(r, "skyTop")->string.size() == 7);
    const int undo2 = d.ed.UndoDepth();
    r = d.Run("scene.environment", R"({"fog":true,"fogColor":"#aabbcc","fogStart":30,"fogEnd":120,"ambient":0.3})");
    CHECK(r.ok && d.ed.scene().renderSettings.fog && std::fabs(d.ed.scene().renderSettings.fogEnd - 120.0f) < 1e-3f && d.D(r, "fogColor")->string == "#aabbcc");
    CHECK(d.ed.UndoDepth() == undo2 + 1);
    r = automation::Commands().Run(d.host, "scene.environment", J(R"({"ambient":0.5,"fogStart":-4})"));
    CHECK(!r.ok && std::fabs(d.ed.scene().renderSettings.ambient - 0.3f) < 1e-3f);   // all or nothing

    // The Scene view's camera: frame an object from the top, read it back, look from an eye.
    r = d.Run("view.set", R"({"object":"House 1","side":"top"})");
    CHECK(r.ok && d.D(r, "pitch")->number > 85 && d.D(r, "framed")->string == "Town/House 1");
    const Bounds hb = world::ObjectBounds(*house);
    CHECK(d.ed.view3D && std::fabs(d.ed.camTarget.x - hb.center.x) < 0.01f && std::fabs(d.ed.camTarget.z - hb.center.z) < 0.01f && d.ed.camPitch > 85.0f);
    r = d.Run("view.get");
    CHECK(r.ok && std::fabs(d.D(r, "target")->array[1].number - hb.center.y) < 0.02 && d.D(r, "eye")->array[1].number > hb.Max().y);
    r = d.Run("view.set", R"({"eye":[0,10,20],"target":[0,0,0]})");
    CHECK(r.ok && std::fabs(d.ed.camDist - std::sqrt(500.0f)) < 0.01f && std::fabs(d.ed.camYaw) < 0.01f);
    CHECK(d.Run("view.set", R"({"side":"corner","distance":50})").ok && std::fabs(d.ed.camDist - 50.0f) < 0.01f);
    CHECK(!automation::Commands().Run(d.host, "view.set", J(R"({"eye":[1,1,1],"target":[1,1,1]})")).ok);
    CHECK(!automation::Commands().Run(d.host, "view.set", J(R"({"pitch":120})")).ok);

    // A picture of the whole scene from above, returned as an image without being asked for.
    r = d.Run("viewport.screenshot", "{\"frame\":\"scene\",\"side\":\"top\",\"width\":160,\"height\":90,\"path\":\"" + tmp.Sub("top.png") + "\"}");
    CHECK(r.ok && r.attachments.size() == 1 && r.attachments[0].mimeType == "image/png" && d.D(r, "drawnPixels")->number > 160 * 90 / 50);   // the far terrain of the scatter check makes the town small
    r = d.Run("viewport.screenshot", "{\"frame\":\"House 1\",\"width\":96,\"height\":96,\"inline\":false,\"path\":\"" + tmp.Sub("house.png") + "\"}");
    CHECK(r.ok && r.attachments.empty() && d.D(r, "drawnPixels")->number > 96 * 96 / 10);
    // As a job (the editor, MCP, the agent): the PNG is made on a worker; the answer is the same.
    automation::RunOptions bg;
    bg.background = true;
    r = automation::Commands().Run(d.host, "viewport.screenshot", J("{\"frame\":\"scene\",\"width\":400,\"height\":300,\"path\":\"" + tmp.Sub("job.png") + "\"}"), bg);
    CHECK(r.ok && !r.job.empty());
    if (!r.job.empty()) {
        const Result done = d.host.jobs().RunToEnd(d.host, r.job);
        CHECK(done.ok && done.attachments.size() == 1 && fs::file_size(tmp.Sub("job.png")) == (std::uintmax_t)done.data.Get("bytes")->number);
    }

    {
        // What one command costs in a big scene: every undoable command closes an undo step, and the editor finds what
        // changed by writing the whole scene out and comparing. 1,500 objects one at a time is 1,500 of those; in one
        // world.place it is one. The numbers are printed for the audit note (docs/design/claude_integration_audit.md).
        std::string many;
        for (int i = 0; i < 1500; ++i) many += std::string(i ? "," : "") + "{\"kind\":\"mesh:Rock\",\"position\":[" + std::to_string(i % 50 * 3 - 75) + ",0," + std::to_string(i / 50 * 3 + 40) + "]}";
        const auto t0 = std::chrono::steady_clock::now();
        r = d.Run("world.place", "{\"items\":[" + many + "],\"parent\":\"Rocks\"}");
        const double batchMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        CHECK(r.ok && d.D(r, "placed")->number == 1500 && !d.D(r, "objects"));   // a big batch answers with a count and a box, not 1,500 paths
        const auto t1 = std::chrono::steady_clock::now();
        for (int i = 0; i < 5; ++i) CHECK(d.Run("object.create", R"({"kind":"cube","name":"One More"})").ok);
        const double oneMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count() / 5.0;
        std::printf("  1,500 rocks in one world.place: %.0f ms (one undo step). One object.create in that scene: %.1f ms each, so 1,500 of them: about %.0f s\n",
                    batchMs, oneMs, oneMs * 1500.0 / 1000.0);
        CHECK(batchMs < oneMs * 1500.0);
    }

    RUN_SUITE("Regressions: sizes and numbers a command must refuse instead of freezing or breaking the scene");
    // 4096 x 4096 at supersample 4 was a gigabyte of pixels drawn on the editor's thread.
    r = automation::Commands().Run(d.host, "viewport.screenshot", J(R"({"width":4096,"height":4096,"supersample":4})"));
    CHECK(!r.ok && r.error.code == std::string(automation::code::InvalidParams) && r.error.message.find("too large") != std::string::npos);
    // 1e39 is a fine double and an infinite float: an object at infinity.
    r = automation::Commands().Run(d.host, "transform.set", J(R"({"object":"House 1","position":{"x":1e39,"y":0,"z":0}})"));
    CHECK(!r.ok && r.error.code == std::string(automation::code::InvalidParams));
    CHECK(std::isfinite(house->transform->Position().x));
    r = automation::Commands().Run(d.host, "physics.overlap", J(R"({"center":[0,0,0],"radius":1e39})"));
    CHECK(!r.ok && r.error.code == std::string(automation::code::InvalidParams) && r.error.message.find("finite") != std::string::npos);
    r = automation::Commands().Run(d.host, "world.ground", J(R"({"points":[[1e39,0]]})"));
    CHECK(!r.ok);

    RUN_SUITE("registry.get: the engine registry looked up a section and an entry at a time; object.kinds gives sizes");
    r = d.Run("registry.get");
    CHECK(r.ok && d.D(r, "sections")->array.size() == automation::EngineRegistrySections().size());
    r = d.Run("registry.get", R"({"section":"kinds","name":"mesh:tree"})");
    CHECK(r.ok && d.D(r, "entry")->Get("size")->array.size() == 3 && d.D(r, "entry")->Get("group")->string == "Nature");
    r = d.Run("registry.get", R"({"section":"commands","name":"world_place"})");   // a tool name finds its command
    CHECK(r.ok && d.D(r, "entry")->Get("name")->string == "world.place" && d.D(r, "entry")->Get("inputSchema"));
    r = d.Run("registry.get", R"({"section":"commands"})");
    CHECK(r.ok && d.D(r, "names") && d.D(r, "names")->array.size() == (std::size_t)d.D(r, "count")->number && json::Write(r.data).size() < 6000);
    r = d.Run("registry.get", R"({"section":"commands","filter":"world."})");
    CHECK(r.ok && d.D(r, "entries") && d.D(r, "count")->number == 16 && d.D(r, "entries")->array[0].Get("about"));
    r = d.Run("registry.get", R"({"section":"components","name":"Light"})");
    bool range = false;
    if (r.ok) for (const Value& p : d.D(r, "entry")->Get("properties")->array) range |= p.Get("min") != nullptr && p.Get("max") != nullptr;
    CHECK(r.ok && range);
    r = d.Run("registry.get", R"({"section":"environment"})");
    CHECK(r.ok && d.D(r, "count")->number >= 15);
    r = d.Run("registry.get", R"({"section":"about"})");
    CHECK(r.ok && d.D(r, "entry")->Get("units")->string == "1 unit = 1 metre");
    CHECK(!automation::Commands().Run(d.host, "registry.get", J(R"({"section":"kinds","name":"mesh:Nope"})")).ok);
    r = d.Run("object.kinds");
    bool sized = false;
    if (r.ok) for (const Value& k : d.D(r, "kinds")->array) if (k.Get("id")->string == "mesh:House") sized = k.Get("size") && k.Get("size")->array[1].number > 1.5 && k.Get("bottom");
    CHECK(sized);
    // The editor's own create menu path makes the same shape the batch does (one maker).
    GameObject* viaMenu = d.ed.CreateMesh("Tree");
    GameObject* viaBatch = d.ed.scene().Find("Tree 1");
    CHECK(viaMenu && viaBatch && viaMenu->GetComponent<MeshRenderer>()->mesh.name == "Tree" && viaMenu->GetComponent<BoxCollider3D>() && viaBatch->GetComponent<BoxCollider3D>());
}

/// The system prompt of a request body: one text block with its cache breakpoint (a plain string before).
std::string SystemText(const Value& body) {
    std::string out;
    if (const Value* sys = body.Get("system")) {
        if (sys->IsString()) return sys->string;
        for (const Value& b : sys->array) if (const Value* t = b.Get("text")) out += t->string;
    }
    return out;
}

void TestAgentStability(Driver& d) {
    RUN_SUITE("AI agent stability: a big turn is spread over ticks, old pictures leave the conversation, the prompt tells the world's facts (fake API)");
    using automation::Agent;
    CHECK(d.Run("scene.new", R"({"template":"3d","discard":true})").ok);
    {
        // 60 tool calls in one turn. They used to run inside the one Tick that took the answer (each calling the next):
        // the editor's frame waited for all of them. Now a tick runs what fits its budget and the rest wait.
        auto api = std::make_unique<FakeApi>();
        FakeApi* f = api.get();
        std::string calls;
        for (int i = 0; i < 60; ++i) calls += (i ? "," : "") + ToolUse("c" + std::to_string(i), "world_objects", R"({"limit":5})");
        f->replies.push_back({200, Answer(calls, "tool_use")});
        f->replies.push_back({200, Answer("{\"type\":\"text\",\"text\":\"Looked 60 times.\"}", "end_turn")});
        automation::AgentSettings st;
        st.askFirst = false;
        st.maxSteps = 100;
        st.tickBudgetMs = 0.0;   // one command per tick: the smallest slice
        Agent a(automation::Commands(), d.host, st, std::move(api), "k");
        CHECK(a.Start("look around a lot"));
        a.Tick();   // the answer arrives: 60 steps queued, the first one run
        int done = 0;
        for (const automation::AgentStep& s : a.steps()) done += s.state == automation::AgentStep::State::Done;
        CHECK(a.steps().size() == 60 && done == 1 && a.state() == Agent::State::Running);
        int ticks = 0;
        while (a.Running() && ticks < 500) { a.Tick(); ++ticks; }
        CHECK(a.state() == Agent::State::Done && ticks >= 59 && a.finalText() == "Looked 60 times.");
        CHECK(f->sent.size() == 2 && J(f->sent[1].body).Get("messages")->array[2].Get("content")->array.size() == 60);   // all 60 results in one message
        // The world's facts are in the system prompt, built from the registry.
        const std::string system = SystemText(J(f->sent[0].body));
        CHECK(system.find("1 unit = 1 metre") != std::string::npos && system.find("mesh:House") != std::string::npos && system.find("world_place") != std::string::npos);
        CHECK(system.find("world_check") != std::string::npos && system.find("registry_get") != std::string::npos && system.size() < 9500);   // about 2,500 tokens: the world facts plus the script and model commands
        if (system.size() >= 9500) std::cout << "  system prompt is " << system.size() << " characters\n";
    }
    {
        // A chat with no tools keeps the short prompt.
        automation::AgentSettings st;
        st.chat.toolMode = automation::chat::ToolMode::ChatOnly;
        st.worldNotes = "WORLD NOTES";
        CHECK(Agent::SystemPrompt(st).find("WORLD NOTES") == std::string::npos);
        st.chat.toolMode = automation::chat::ToolMode::LookAndChange;
        CHECK(Agent::SystemPrompt(st).find("WORLD NOTES") != std::string::npos);
    }
    {
        // A build that looks at its work: every screenshot's picture goes to the model as an image block. During the reply
        // the history only grows (Claude's thinking is tied to it; an edit would make it invalid): old answers and pictures
        // are cleared on the API's side (context editing). When the next message starts, the old pictures leave here,
        // with every thinking block.
        auto api = std::make_unique<FakeApi>();
        FakeApi* f = api.get();
        for (int i = 0; i < 7; ++i)
            f->replies.push_back({200, Answer(std::string(i == 0 ? "{\"type\":\"thinking\",\"thinking\":\"\",\"signature\":\"sig\"}," : "") +
                                              ToolUse("s" + std::to_string(i), "viewport_screenshot", R"({"frame":"scene","width":32,"height":32})"), "tool_use")});
        f->replies.push_back({200, Answer("{\"type\":\"text\",\"text\":\"Looked.\"}", "end_turn")});
        f->replies.push_back({200, Answer("{\"type\":\"text\",\"text\":\"Yes.\"}", "end_turn")});
        automation::AgentSettings st;
        st.askFirst = false;
        st.keepImages = 2;
        Agent a(automation::Commands(), d.host, st, std::move(api), "k");
        CHECK(a.Start("look seven times"));
        RunAgent(a, 200000);
        CHECK(a.state() == Agent::State::Done && a.steps().size() == 7);
        auto images = [](const std::string& body) { int n = 0; for (std::size_t at = 0; (at = body.find("\"type\":\"image\"", at)) != std::string::npos; ++at) ++n; return n; };
        CHECK(f->sent.size() == 8 && images(f->sent[1].body) == 1 && images(f->sent[4].body) == 4 && images(f->sent[7].body) == 7);   // never edited during the reply
        for (std::size_t i = 1; i < f->sent.size(); ++i) {
            const Value prev = J(f->sent[i - 1].body), cur = J(f->sent[i].body);
            const auto& p = prev.Get("messages")->array;
            const auto& c = cur.Get("messages")->array;
            bool prefix = c.size() > p.size();
            for (std::size_t k = 0; prefix && k < p.size(); ++k) prefix = okay::json::Write(p[k]) == okay::json::Write(c[k]);
            CHECK(prefix);   // the earlier conversation is a prefix of the next one, byte for byte
        }
        const Value seventh = J(f->sent[7].body);
        const Value* cm = seventh.Get("context_management");
        CHECK(cm && cm->Get("edits")->array[0].Get("type")->string == "clear_tool_uses_20250919" &&
              cm->Get("edits")->array[0].Get("keep")->Get("value")->number >= 1 && cm->Get("edits")->array[0].Get("clear_at_least"));
        bool beta = false;
        for (const std::string& h : f->sent[7].headers) beta |= h.find("anthropic-beta:") == 0 && h.find(Agent::kContextEditingBeta) != std::string::npos;
        CHECK(beta);
        const Value last = seventh;
        const Value& block = last.Get("messages")->array.back().Get("content")->array[0];
        CHECK(block.Get("type")->string == "tool_result" && block.Get("content")->array.size() == 2 && block.Get("content")->array[1].Get("source")->Get("media_type")->string == "image/png");
        CHECK(f->sent[7].body.find("\"signature\":\"sig\"") != std::string::npos);   // the thinking goes back unchanged during the reply
        // The next message: the old pictures leave (the newest 2 stay), and so does every thinking block.
        CHECK(a.Continue("did it look right?"));
        RunAgent(a, 200000);
        CHECK(a.state() == Agent::State::Done && f->sent.size() == 9);
        CHECK(images(f->sent[8].body) == 2 && f->sent[8].body.find(Agent::kRemovedImage) != std::string::npos && f->sent[8].body.find("\"signature\"") == std::string::npos);
        for (const automation::AgentStep& s : a.steps()) CHECK(s.result.attachments.empty());   // no second copy of each picture per step
    }
    {
        Value none = J(R"([{"role":"user","content":"hi"},{"role":"user","content":[{"type":"tool_result","tool_use_id":"a","content":[{"type":"text","text":"x"},{"type":"image","source":{}}]}]}])");
        CHECK(Agent::DropOldImages(none, 4) == 0 && Agent::DropOldImages(none, 0) == 0);
        Value text = J(R"("not an array")");
        CHECK(Agent::DropOldImages(text, 1) == 0);
    }
}

// ---- Token use: one scripted build, measured ----------------------------------------------------------------------------

/// A representative build as a model sends it: look, look up the shapes, place a group, check, look at a picture, change
/// things one at a time, check and look again, a summary; then a follow-up. 22 requests, 22 commands, 5 pictures.
void ScriptBuild(FakeApi& f) {
    auto add = [&](const std::string& blocks, const char* stop = "tool_use") { f.replies.push_back({200, Answer(blocks, stop)}); };
    const std::string shot = R"({"frame":"scene","width":256,"height":256})";
    add("{\"type\":\"text\",\"text\":\"1. Look at the scene\\n2. Build the arena\\n3. Check and look\"}," + ToolUse("b1", "scene_hierarchy", "{}"));
    add(ToolUse("b2", "world_objects", "{}") + "," + ToolUse("b3", "registry_get", R"({"section":"kinds"})"));
    std::string items;
    for (int i = 0; i < 12; ++i)
        items += std::string(i ? "," : "") + "{\"kind\":\"cylinder\",\"name\":\"Pillar " + std::to_string(i) + "\",\"position\":[" + std::to_string(i * 2) + ",1,4],\"color\":\"#c0b090\"}";
    add("{\"type\":\"text\",\"text\":\"Step 2: building.\"}," + ToolUse("b4", "world_place", "{\"items\":[" + items + "],\"parent\":\"Arena\"}"));
    add(ToolUse("b5", "world_check", "{}"));
    add(ToolUse("b6", "viewport_screenshot", shot));
    add(ToolUse("b7", "object_inspect", R"({"object":"Cube"})"));
    add(ToolUse("b8", "transform_set", R"({"object":"Cube","position":{"x":0,"y":2,"z":0}})"));
    add(ToolUse("b9", "viewport_screenshot", shot));
    add(ToolUse("b10", "world_objects", "{}"));
    for (int i = 0; i < 7; ++i)
        add(ToolUse("p" + std::to_string(i), "object_create", "{\"kind\":\"cube\",\"name\":\"Wall " + std::to_string(i) + "\",\"position\":{\"x\":" + std::to_string(i) + ",\"y\":0.5,\"z\":-6}}"));
    add("{\"type\":\"text\",\"text\":\"Step 3: checking.\"}," + ToolUse("b17", "world_check", "{}"));
    add(ToolUse("b18", "viewport_screenshot", shot));
    add(ToolUse("b19", "scene_hierarchy", "{}"));
    add("{\"type\":\"text\",\"text\":\"Built an arena of 12 pillars and 7 walls.\"}", "end_turn");
    add(ToolUse("f1", "viewport_screenshot", shot) + "," + ToolUse("f2", "world_objects", "{}"));
    add("{\"type\":\"text\",\"text\":\"It looks right.\"}", "end_turn");
}

struct BuildTokens { long long total = 0, perTurn = 0, maxTurn = 0, results = 0; int requests = 0, steps = 0; double ms = 0; };

BuildTokens MeasureBuild(Driver& d, automation::AgentSettings st, std::vector<std::string>* bodies = nullptr, automation::Agent** keep = nullptr) {
    using automation::Agent;
    CHECK(d.Run("scene.new", R"({"template":"3d","discard":true})").ok);
    auto api = std::make_unique<FakeApi>();
    FakeApi* f = api.get();
    ScriptBuild(*f);
    st.askFirst = false;
    st.maxSteps = 100;
    st.maxTokens = 0;
    st.maxCostUsd = 0;
    auto* a = new Agent(automation::Commands(), d.host, st, std::move(api), "k");
    BuildTokens out;
    const auto t0 = std::chrono::steady_clock::now();
    CHECK(a->Start("build a small arena and check it"));
    RunAgent(*a, 200000);
    CHECK(a->state() == Agent::State::Done);
    std::vector<automation::AgentRequestStats> all = a->requestStats();
    for (const automation::AgentStep& s : a->steps()) out.results += s.sentChars / 4;
    out.steps = (int)a->steps().size();
    CHECK(a->Continue("does it look right?"));
    RunAgent(*a, 200000);
    CHECK(a->state() == Agent::State::Done);
    out.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    for (const automation::AgentRequestStats& r : a->requestStats()) all.push_back(r);
    for (const automation::AgentStep& s : a->steps()) out.results += s.sentChars / 4;
    out.steps += (int)a->steps().size();
    for (const automation::AgentRequestStats& r : all) { out.total += r.EstimatedInput(); out.maxTurn = std::max(out.maxTurn, r.EstimatedInput()); }
    out.requests = (int)all.size();
    out.perTurn = out.requests ? out.total / out.requests : 0;
    if (bodies) for (const automation::AgentHttpRequest& r : f->sent) bodies->push_back(r.body);
    if (keep) *keep = a; else delete a;
    return out;
}

/// A long build: `n` requests, each looking at the whole scene (world_objects) and placing one more group, so the
/// history grows by a big answer per request.
BuildTokens MeasureLongBuild(Driver& d, automation::AgentSettings st, int n) {
    using automation::Agent;
    CHECK(d.Run("scene.new", R"({"template":"3d","discard":true})").ok);
    auto api = std::make_unique<FakeApi>();
    FakeApi* f = api.get();
    for (int i = 0; i < n; ++i) {
        std::string items;
        for (int k = 0; k < 6; ++k)
            items += std::string(k ? "," : "") + "{\"kind\":\"cube\",\"name\":\"Block " + std::to_string(i) + "-" + std::to_string(k) + "\",\"position\":[" +
                     std::to_string(k * 2) + ",0.5," + std::to_string(i * 2) + "]}";
        f->replies.push_back({200, Answer(ToolUse("o" + std::to_string(i), "world_objects", "{}") + "," +
                                          ToolUse("w" + std::to_string(i), "world_place", "{\"items\":[" + items + "]}"), "tool_use")});
    }
    f->replies.push_back({200, Answer("{\"type\":\"text\",\"text\":\"Built.\"}", "end_turn")});
    st.askFirst = false;
    st.maxSteps = 1000;
    st.maxTokens = 0;
    st.maxCostUsd = 0;
    Agent a(automation::Commands(), d.host, st, std::move(api), "k");
    CHECK(a.Start("build rows of blocks"));
    RunAgent(a, 2000000);
    CHECK(a.state() == Agent::State::Done);
    BuildTokens out;
    for (const automation::AgentRequestStats& r : a.requestStats()) { out.total += r.EstimatedInput(); out.maxTurn = std::max(out.maxTurn, r.EstimatedInput()); }
    out.requests = (int)a.requestStats().size();
    out.perTurn = out.requests ? out.total / out.requests : 0;
    return out;
}

void TestAgentTokens(Driver& d) {
    RUN_SUITE("AI agent token use: a scripted 22-request build measured per request; fewer tokens, cache markers, old answers and pictures leave, progress (fake API)");
    using automation::Agent;
    automation::Agent* a = nullptr;
    std::vector<std::string> bodies;
    const BuildTokens now = MeasureBuild(d, automation::AgentSettings(), &bodies, &a);
    std::cout << "  scripted build: " << now.requests << " requests, " << now.steps << " commands, " << now.total << " tokens read in all (about " << now.perTurn
              << " per request, the biggest " << now.maxTurn << "), command answers " << now.results << " tokens, " << (int)now.ms << " ms\n";
    CHECK(now.requests == 22 && now.steps == 22);
    // The same build with the answers sent as they are and nothing cleared (how it was before): the measured saving.
    automation::AgentSettings old;
    old.compactResults = false;
    old.clearOverTokens = 0;
    const BuildTokens before = MeasureBuild(d, old);
    std::cout << "  the same build, answers not compacted: " << before.total << " tokens (" << before.perTurn << " per request), command answers " << before.results << " tokens\n";
    CHECK(now.total < before.total && now.results * 10 < before.results * 9);   // the answers are at least 10% smaller
    // The breakdown the chat shows.
    const std::string report = a->TokenReport();
    std::cout << "  " << report << "\n";
    CHECK(report.find("requests") != std::string::npos && report.find("tool list") != std::string::npos && report.find("Biggest answers") != std::string::npos);
    const automation::AgentRequestStats first = Agent::EstimateRequest(J(bodies[0]));
    std::cout << "  first request: system " << first.systemTokens << ", tools " << first.toolsTokens << " (" << first.toolsSent - first.toolsDeferred << " of " << first.toolsSent
              << " loaded), messages " << first.messagesTokens << "\n";
    CHECK(first.toolsSent > 100 && first.toolsDeferred == first.toolsSent - 1);
    // Cache markers: the system prompt is one block with its own breakpoint, and the request caches the conversation too;
    // the tools and the system prompt are the same bytes on every request of the chat.
    for (const std::string& b : bodies) {
        const Value v = J(b);
        const Value* sys = v.Get("system");
        CHECK(sys && sys->IsArray() && sys->array.size() == 1 && sys->array[0].Get("cache_control") && sys->array[0].Get("cache_control")->Get("type")->string == "ephemeral");
        CHECK(v.Get("cache_control") && v.Get("cache_control")->Get("type")->string == "ephemeral");
        CHECK(okay::json::Write(*v.Get("tools")) == okay::json::Write(*J(bodies[0]).Get("tools")) && okay::json::Write(*sys) == okay::json::Write(*J(bodies[0]).Get("system")));
    }
    // Compact answers: data only, rounded numbers, no empty child lists, a repeated long text sent once.
    {
        const Value v = J(bodies[19]);
        std::string results;
        for (const Value& m : v.Get("messages")->array) if (const Value* c = m.Get("content")) if (c->IsArray())
            for (const Value& b : c->array) if (b.Get("type")->string == "tool_result") for (const Value& x : b.Get("content")->array)
                if (x.Get("type")->string == "text") results += x.Get("text")->string + "\n";
        CHECK(results.find("{\"ok\":true") == std::string::npos && results.find("\"children\":[]") == std::string::npos);
        bool longFraction = false;   // no 1.100000023841858: at most 4 digits after a decimal point
        for (std::size_t i = 1; i + 5 < results.size(); ++i)
            if (results[i] == '.' && std::isdigit((unsigned char)results[i - 1]) && std::isdigit((unsigned char)results[i + 1]) && std::isdigit((unsigned char)results[i + 2]) &&
                std::isdigit((unsigned char)results[i + 3]) && std::isdigit((unsigned char)results[i + 4]) && std::isdigit((unsigned char)results[i + 5]))
                longFraction = true;
        CHECK(!longFraction);
        CHECK(results.find("(the same text as in an earlier answer)") != std::string::npos);
    }
    {
        // An answer with a long list: cut, with how many more there are. A failure keeps its error.
        automation::Result r = automation::Result::Ok(J(R"({"rows":[1,2,3,4,5,6,7,8,9,10],"x":0.1234567,"children":[]})"));
        const std::string t = Agent::ResultText(r, true, 8000, 4, nullptr);
        CHECK(t.find("[1,2,3,4,\"... 6 more not shown (10 in all)") != std::string::npos && t.find("\"x\":0.1235") != std::string::npos && t.find("children") == std::string::npos);
        const std::string e = Agent::ResultText(automation::Result::Fail("not_found", "No object called X."), true, 8000, 50, nullptr);
        CHECK(e == "{\"error\":{\"code\":\"not_found\",\"message\":\"No object called X.\"}}");
        CHECK(Agent::ResultText(r, false, 8000, 4, nullptr).find("{\"ok\":true,\"data\":") == 0);   // compactResults off: as before
        automation::Result rows = automation::Result::Ok(J(R"({"objects":[{"name":"A","n":1},{"name":"B","n":2},{"name":"C","n":3}],"mixed":[{"a":1},{"b":2},{"a":3}]})"));
        CHECK(Agent::ResultText(rows, true, 8000, 50, nullptr) ==
              R"({"objects":{"columns":["name","n"],"rows":[["A",1],["B",2],["C",3]]},"mixed":[{"a":1},{"b":2},{"a":3}]})");
    }
    // Progress: the events of the build, in order; the plan's checklist from "Step N:".
    {
        const std::vector<automation::AgentEvent>& ev = a->events();
        CHECK(!ev.empty() && ev.front().kind == automation::AgentEvent::Kind::Started && ev.back().kind == automation::AgentEvent::Kind::Finished);
        // Every step: started then done, between its request's answer and the next request.
        bool ordered = true;
        int lastStarted = 0;
        double t = 0.0;
        for (const automation::AgentEvent& e : ev) {
            ordered &= e.seconds >= t;
            t = e.seconds;
            if (e.kind == automation::AgentEvent::Kind::StepStarted) { ordered &= e.step == lastStarted + 1; lastStarted = e.step; }
            if (e.kind == automation::AgentEvent::Kind::StepDone) ordered &= e.step == lastStarted;
        }
        CHECK(ordered && lastStarted == 2);   // the follow-up's two steps (events start again with each message)
        CHECK(Agent::PlanItems("Plan:\n1. Look at the scene\n2) **Build** the arena\n3. Check") == std::vector<std::string>({"Look at the scene", "Build** the arena", "Check"}));
        CHECK(Agent::PlanItems("1. only one").empty() && Agent::StepMarker("Step 2: building.\nStep 3: checking") == 3 && Agent::StepMarker("no steps") == 0);
        delete a;
        a = nullptr;
        // A run stopped in the middle: the plan, the current step, then Stop: the waiting steps are skipped and the run ends.
        CHECK(d.Run("scene.new", R"({"template":"3d","discard":true})").ok);
        auto api = std::make_unique<FakeApi>();
        FakeApi* f = api.get();
        f->replies.push_back({200, Answer("{\"type\":\"text\",\"text\":\"1. Look\\n2. Build\\n3. Check\"}," + ToolUse("q1", "world_objects", "{}"), "tool_use")});
        f->replies.push_back({200, Answer("{\"type\":\"text\",\"text\":\"Step 2: building.\"}," + ToolUse("q2", "object_create", R"({"kind":"cube","name":"P1"})") + "," +
                                          ToolUse("q3", "object_create", R"({"kind":"cube","name":"P2"})"), "tool_use")});
        automation::AgentSettings st;   // asks before each change
        Agent g(automation::Commands(), d.host, st, std::move(api), "k");
        CHECK(g.Start("build"));
        RunAgent(g);
        CHECK(g.state() == Agent::State::WaitingApproval);
        automation::AgentProgress p = g.progress();
        CHECK(p.plan.size() == 3 && p.planCurrent == 2 && p.planDone == 1 && p.stepsTotal == 3 && p.stepsDone == 1 && p.requests == 2);
        CHECK(p.current.find("Waiting for your approval: Create a cube called \"P1\"") == 0 && p.tokens == 300 && p.costUsd > 0.0 && p.seconds >= 0.0);
        const int undo = d.ed.UndoDepth();
        g.Stop();
        CHECK(g.state() == Agent::State::Stopped && d.ed.UndoDepth() == undo && d.ed.scene().Find("P1") == nullptr);
        const std::vector<automation::AgentEvent>& e2 = g.events();
        std::vector<std::string> kinds;
        for (const automation::AgentEvent& e : e2) kinds.push_back(automation::AgentEventName(e.kind));
        const std::vector<std::string> want = {"started", "request", "answer", "step started", "step done", "request", "answer", "step waiting",
                                               "step skipped", "step skipped", "finished"};
        CHECK(kinds == want);
        if (kinds != want) { for (const std::string& k : kinds) std::cout << "  event: " << k << "\n"; }
        CHECK(g.progress().current == "Stopped" && f->sent.size() == 2);
    }
    // A long build (30 requests, a whole-scene look and a group per request): the answers sent the old way and nothing
    // cleared, against today's (compacted, and cleared on the API's side once a request is over 30,000 tokens).
    {
        automation::AgentSettings oldLong;
        oldLong.compactResults = false;
        oldLong.clearOverTokens = 0;
        const BuildTokens b0 = MeasureLongBuild(d, oldLong, 30);
        const BuildTokens b1 = MeasureLongBuild(d, automation::AgentSettings(), 30);
        std::cout << "  long build (30 requests): before " << b0.total << " tokens (biggest request " << b0.maxTurn << "), now " << b1.total << " (biggest " << b1.maxTurn << ")\n";
        CHECK(b1.total < b0.total && b1.maxTurn < b0.maxTurn);
    }
    delete a;
}

// ---- Coding: script files, the check, attach, play.test, and the agent's write - check - play - fix loop ----------------

const char* kSpinBroken =
    "// Spin, and turn red when clicked\n"
    "var speed = 90\n"
    "var clicks = 0\n"
    "\n"
    "function on_update(dt) {\n"
    "    Okay.Transform.spin(vec3(0, speed * dt, 0))\n"
    "}\n"
    "\n"
    "function on_click() {\n"
    "    clicks = clicks + 1\n"
    "    Okay.UI.set_color(vec3(1, 0, 0))\n"
    "    Okay.log(\"clicked \" + clicks)\n"
    "}\n";


void TestScriptCoding(Driver& d, const TempDir& tmp) {
    RUN_SUITE("Coding: script.write / edit / read / check / attach / detach, one undo step each, play.test with clicks and watched objects");
    CHECK(d.Run("scene.new", R"({"template":"3d","discard":true})").ok);
    CHECK(d.ed.scene().Find("Cube") != nullptr);
    const std::string file = tmp.Sub("Spin.okay");
    // A new file from the starter script, then the whole text replaced: the answer is a diff and the check.
    Result r = automation::Commands().Run(d.host, "script.write", Value::Obj().Set("file", Value::Str(tmp.Sub("Starter"))));
    CHECK(r.ok && r.data.Get("created")->boolean && r.data.Get("compiles")->boolean && r.data.Get("path")->string.size() > 5 &&
          r.data.Get("path")->string.find("Starter.okay") != std::string::npos);
    const int undo0 = d.ed.UndoDepth();
    r = automation::Commands().Run(d.host, "script.write", Value::Obj().Set("file", Value::Str(file)).Set("source", Value::Str(kSpinBroken)));
    CHECK(r.ok && r.data.Get("created")->boolean && !r.data.Get("compiles")->boolean && r.data.Get("errors")->number >= 1);
    const Value* p = nullptr;
    for (const Value& q : r.data.Get("problems")->array) if (!p && q.Get("line")->number == 6) p = &q;
    CHECK(p && p->Get("line")->number == 6 && p->Get("column")->number > 10 && p->Get("message")->string.find("turn_by") != std::string::npos &&
          p->Get("code")->string.find("spin") != std::string::npos);
    if (p) std::cout << "  check: line " << p->Get("line")->number << ", column " << p->Get("column")->number << ": " << p->Get("message")->string << "\n";
    CHECK(r.data.Get("diff")->string.find("+ function on_click() {") != std::string::npos);
    CHECK(d.ed.UndoDepth() == undo0 + 1);   // the new file is one undo step
    // script.read numbers the lines; script.edit by exact text, all or nothing.
    r = automation::Commands().Run(d.host, "script.read", Value::Obj().Set("file", Value::Str(file)).Set("first", Value::Num(6)).Set("count", Value::Num(1)));
    CHECK(r.ok && r.data.Get("text")->string == "   6|     Okay.Transform.spin(vec3(0, speed * dt, 0))\n" && r.data.Get("lines")->number == 13);
    r = automation::Commands().Run(d.host, "script.edit", Value::Obj().Set("file", Value::Str(file))
                                         .Set("edits", Value::Arr().Push(Value::Obj().Set("find", Value::Str("Okay.Transform.spin(")).Set("replace", Value::Str("Okay.Transform.turn_by(")))
                                                                   .Push(Value::Obj().Set("find", Value::Str("not in the file")).Set("replace", Value::Str("x")))));
    CHECK(!r.ok && r.error.code == "invalid_params" && r.error.message.find("Edit 2") == 0);
    std::string text;
    automation::ReadAssetText(file, text);
    CHECK(text == kSpinBroken);   // nothing changed
    r = automation::Commands().Run(d.host, "script.edit", Value::Obj().Set("file", Value::Str(file))
                                         .Set("edits", Value::Arr().Push(Value::Obj().Set("find", Value::Str("Okay.Transform.spin(")).Set("replace", Value::Str("Okay.Transform.turn_by(")))));
    CHECK(r.ok && r.data.Get("compiles")->boolean && r.data.Get("errors")->number == 0 && r.data.Get("added")->number == 1 && r.data.Get("removed")->number == 1);
    CHECK(r.data.Get("diff")->string.find("-     Okay.Transform.spin(") != std::string::npos && r.data.Get("diff")->string.find("+     Okay.Transform.turn_by(") != std::string::npos);
    std::cout << "  diff:\n" << r.data.Get("diff")->string;
    CHECK(d.ed.UndoDepth() == undo0 + 2);
    // One Undo puts the old text back; Redo the new one.
    CHECK(d.Run("undo.undo").ok);
    automation::ReadAssetText(file, text);
    CHECK(text == kSpinBroken);
    CHECK(d.Run("undo.redo").ok);
    automation::ReadAssetText(file, text);
    CHECK(text.find("turn_by") != std::string::npos);
    // Line edits: insert a line before line 2, then take it out again.
    r = automation::Commands().Run(d.host, "script.edit", J(R"({"file":")" + file + R"(","edits":[{"line":2,"endLine":1,"text":"// a note"}]})"));
    automation::ReadAssetText(file, text);
    CHECK(r.ok && text.find("// Spin, and turn red when clicked\n// a note\nvar speed") == 0);
    r = automation::Commands().Run(d.host, "script.edit", J(R"({"file":")" + file + R"(","edits":[{"line":2,"text":""}]})"));
    automation::ReadAssetText(file, text);
    CHECK(r.ok && text.find("turn_by") != std::string::npos && text.find("// a note") == std::string::npos);
    // script.check: text in each language, with line and column; another engine's name; a hook spelled wrong.
    r = d.Run("script.check", R"({"source":"local x = 1\nlocal y = (2 +\n","language":"lua"})");
    CHECK(r.ok && !r.data.Get("ok")->boolean && r.data.Get("files")->array[0].Get("problems")->array[0].Get("line")->number >= 2);
    r = d.Run("script.check", R"({"source":"let a = 1;\nlet b = ;\n","language":"javascript"})");
    CHECK(r.ok && r.data.Get("errors")->number >= 1);
    r = d.Run("script.check", R"({"source":"function on_clik() {\n    Okay.log(\"hi\")\n}\n"})");
    bool hook = false;
    if (r.ok) for (const Value& q : r.data.Get("files")->array[0].Get("problems")->array) hook |= q.Get("severity")->string == "warning" && q.Get("message")->string.find("'on_click'") != std::string::npos;
    CHECK(r.ok && r.data.Get("ok")->boolean && hook);
    r = d.Run("script.check", R"({"source":"function on_update(dt) {\n    Okay.Physics.add_forse(vec3(0, 1, 0))\n    Okay.Bogus.x()\n}\n"})");
    CHECK(r.ok && r.data.Get("errors")->number >= 2 && r.data.Get("text")->string.find("'Okay.Physics.add_forse' is not part") != std::string::npos && r.data.Get("text")->string.find("push") != std::string::npos);
    std::cout << "  " << r.data.Get("text")->string;
    r = automation::Commands().Run(d.host, "script.check", Value::Obj().Set("files", Value::Arr().Push(Value::Str(file))));
    CHECK(r.ok && r.data.Get("ok")->boolean && r.data.Get("errors")->number == 0);
    // Attach: a Script component that runs the file; its source is the file's.
    const int undo1 = d.ed.UndoDepth();
    r = automation::Commands().Run(d.host, "script.attach", Value::Obj().Set("object", Value::Str("Cube")).Set("file", Value::Str(file)).Set("settings", J(R"({"speed": 180})")));
    CHECK(r.ok && r.data.Get("attached")->boolean && r.data.Get("compiles")->boolean && d.ed.UndoDepth() == undo1 + 1);
    GameObject* cube = d.ed.scene().Find("Cube");
    ScriptComponent* sc = cube ? cube->GetComponent<ScriptComponent>() : nullptr;
    CHECK(sc && fs::u8path(sc->Path()).lexically_normal() == fs::u8path(file).lexically_normal() && sc->Source().find("turn_by") != std::string::npos && sc->fields["speed"] == "180");
    r = automation::Commands().Run(d.host, "script.attach", Value::Obj().Set("object", Value::Str("Cube")).Set("file", Value::Str(file)));
    CHECK(r.ok && !r.data.Get("attached")->boolean && cube->GetComponents<ScriptComponent>().size() == 1);
    // play.test: Play, two seconds, a click on the cube, the cube read back, Stop.
    const Vec3 colorBefore = cube->GetComponent<MeshRenderer>() ? Vec3{cube->GetComponent<MeshRenderer>()->color.r, cube->GetComponent<MeshRenderer>()->color.g, cube->GetComponent<MeshRenderer>()->color.b} : Vec3{};
    r = d.Run("play.test", R"({"seconds":0.5,"clicks":[{"object":"Cube","frame":20}],"watch":["Cube"]})");
    if (!r.job.empty()) r = d.host.jobs().RunToEnd(d.host, r.job);
    CHECK(r.ok && r.data.Get("ok")->boolean && r.data.Get("frames")->number == 30 && !r.data.Get("playing")->boolean && !d.ed.isPlaying());
    if (r.ok) {
        std::cout << "  play.test: " << json::Write(r.data) << "\n";
        const Value& w = r.data.Get("watch")->array[0];
        CHECK(std::fabs(w.Get("rotation")->Get("y")->number) > 60.0);                    // it turned (180 degrees a second for half a second)
        CHECK(w.Get("color")->array[0].number > 0.99 && w.Get("color")->array[1].number < 0.01);   // red after the click
        CHECK(r.data.Get("clicks")->array[0].Get("onScreen")->boolean);
        bool said = false;
        for (const Value& l : r.data.Get("output")->array) said |= l.string.find("clicked 1") != std::string::npos;
        CHECK(said);
    }
    cube = d.ed.scene().Find("Cube");   // Stop put the scene back: the colour is the old one
    CHECK(cube && cube->GetComponent<MeshRenderer>() && std::fabs(cube->GetComponent<MeshRenderer>()->color.r - colorBefore.x) < 1e-4f);
    // A script that fails while it runs: play.test reports it.
    const std::string bad = tmp.Sub("Broken.okay");
    r = automation::Commands().Run(d.host, "script.write", Value::Obj().Set("file", Value::Str(bad))
                                         .Set("source", Value::Str("function on_update(dt) {\n    Okay.UI.set_color(vec3(1, 0, 0), \"NoSuchThing\")\n}\n")));
    CHECK(r.ok && r.data.Get("compiles")->boolean);
    CHECK(automation::Commands().Run(d.host, "script.attach", Value::Obj().Set("object", Value::Str("Cube")).Set("file", Value::Str(bad))).ok);
    r = d.Run("play.test", R"({"frames":10})");
    CHECK(r.ok && r.data.Get("errors")->number + r.data.Get("warnings")->number >= 1);
    if (r.ok) std::cout << "  a failing script: " << json::Write(*r.data.Get("warningLines")) << json::Write(*r.data.Get("errorLines")) << "\n";
    CHECK(automation::Commands().Run(d.host, "script.detach", Value::Obj().Set("object", Value::Str("Cube")).Set("file", Value::Str(bad))).ok);
    CHECK(d.ed.scene().Find("Cube")->GetComponents<ScriptComponent>().size() == 1);
    // A file that does not compile is saved, but the object keeps its working text.
    r = automation::Commands().Run(d.host, "script.write", Value::Obj().Set("file", Value::Str(file)).Set("source", Value::Str("function on_update(dt) {\n")));
    CHECK(r.ok && !r.data.Get("compiles")->boolean && d.ed.scene().Find("Cube")->GetComponent<ScriptComponent>()->Source().find("turn_by") != std::string::npos);
    CHECK(d.Run("undo.undo").ok);
    // Bad input.
    CHECK(automation::Commands().Run(d.host, "script.read", Value::Obj().Set("file", Value::Str(tmp.Sub("no/such/dir/x.okay")))).error.code == "not_found");   // a full path on every system (on Windows "/no/.." has no drive)
    CHECK(automation::Commands().Run(d.host, "script.write", J(R"({"file":"Relative.okay","source":"x"})")).error.code == "invalid_params");   // no project: a full path only
    CHECK(d.Run("play.test", R"({"frames":5,"clicks":[{"object":"Cube","frame":9}]})").error.code == "invalid_params");
}

/// The agent with a fake Messages API on "make the cube spin and turn red when clicked": the replies are what a model
/// would send (a first version with a wrong name, the fix, attach, a test run, the answer); the loop must reach a script
/// that compiles and runs with no errors within a bounded number of requests, and the prompt must teach the loop.
void TestAgentCodingLoop(Driver& d, const TempDir& tmp) {
    RUN_SUITE("AI agent writes a game script: write -> check -> fix -> attach -> play.test -> answer, bounded (fake API)");
    using automation::Agent;
    CHECK(d.Run("scene.new", R"({"template":"3d","discard":true})").ok);
    const std::string file = tmp.Sub("AgentSpin.okay");
    auto str = [](const std::string& s) { return json::Write(Value::Str(s)); };
    auto api = std::make_unique<FakeApi>();
    FakeApi* f = api.get();
    f->replies.push_back({200, Answer("{\"type\":\"text\",\"text\":\"1. Write the script\\n2. Check and fix it\\n3. Put it on the cube\\n4. Test it\"}," +
                                      ToolUse("c1", "script_write", "{\"file\":" + str(file) + ",\"source\":" + str(kSpinBroken) + "}"), "tool_use")});
    f->replies.push_back({200, Answer(ToolUse("c2", "script_edit", "{\"file\":" + str(file) + ",\"edits\":[{\"find\":\"Okay.Transform.spin(\",\"replace\":\"Okay.Transform.turn_by(\"}]}"), "tool_use")});
    f->replies.push_back({200, Answer(ToolUse("c3", "script_attach", "{\"object\":\"Cube\",\"file\":" + str(file) + "}"), "tool_use")});
    f->replies.push_back({200, Answer(ToolUse("c4", "play_test", R"({"seconds":1,"clicks":[{"object":"Cube","frame":20}],"watch":["Cube"]})"), "tool_use")});
    f->replies.push_back({200, Answer("{\"type\":\"text\",\"text\":\"The cube spins and turns red when clicked.\"}", "end_turn")});
    automation::AgentSettings st;
    st.askFirst = false;
    const int undoBefore = d.ed.UndoDepth();
    Agent a(automation::Commands(), d.host, st, std::move(api), "sk-test-key");
    CHECK(a.Start("make the cube spin and change colour when clicked"));
    RunAgent(a, 20000);
    CHECK(a.state() == Agent::State::Done && a.requests() == 5 && a.requests() <= 8);
    // The prompt teaches the loop and the API.
    const Value first = J(f->sent[0].body);
    std::string system;
    if (const Value* sys = first.Get("system")) {
        if (sys->IsString()) system = sys->string;
        else for (const Value& b : sys->array) if (const Value* t = b.Get("text")) system += t->string;
    }
    CHECK(system.find("script_write") != std::string::npos && system.find("play_test") != std::string::npos &&
          system.find("on_click") != std::string::npos && system.find("Transform") != std::string::npos);
    // What each step answered, as the model saw it.
    auto resultOf = [&](std::size_t request) {
        const Value sent = J(f->sent[request].body);
        const Value& last = sent.Get("messages")->array.back();
        std::string t;
        for (const Value& b : last.Get("content")->array)
            if (const Value* c = b.Get("content")) for (const Value& part : c->array) if (const Value* x = part.Get("text")) t += x->string;
        return t;
    };
    CHECK(resultOf(1).find("\"compiles\":false") != std::string::npos && resultOf(1).find("turn_by") != std::string::npos);
    CHECK(resultOf(2).find("\"compiles\":true") != std::string::npos);
    const std::string played = resultOf(4);
    CHECK(played.find("\"ok\":true") != std::string::npos && played.find("\"errors\":0") != std::string::npos && played.find("clicked 1") != std::string::npos);
    std::cout << "  play_test as the model saw it: " << played.substr(0, 400) << "\n";
    GameObject* cube = d.ed.scene().Find("Cube");
    CHECK(cube && cube->GetComponent<ScriptComponent>() && cube->GetComponent<ScriptComponent>()->Source().find("turn_by") != std::string::npos);
    // The whole run undoes together: the script comes off the cube and the new file goes away.
    CHECK(a.UndoRun());
    CHECK(d.ed.UndoDepth() == undoBefore && !d.ed.scene().Find("Cube")->GetComponent<ScriptComponent>());
    std::error_code ec;
    CHECK(!fs::exists(file, ec));
}

// ---- Modeling things people recognise: recipes, model.build, model.measure, pictures from named sides ------------------

void TestModelingProps(Driver& d, const TempDir& tmp) {
    RUN_SUITE("Modeling props: common words make templates or parts, model.measure against real sizes, model.check, pictures from four sides");
    CHECK(d.Run("scene.new", R"({"template":"empty","discard":true})").ok);
    const char* env = std::getenv("OKAY_SHOT_DIR");
    const std::string shots = env && *env ? std::string(env) : tmp.Sub("shots");
    std::error_code ec;
    fs::create_directories(shots, ec);
    struct Prop { const char* word; float x; };
    const Prop props[] = {{"chair", 0}, {"table", 3}, {"lamp", 6}, {"car", 12}, {"tree", 24}, {"house", 44}, {"bench", -4}, {"mug", -7}};
    for (const Prop& pr : props) {
        Result r = automation::Commands().Run(d.host, "model.template.make", Value::Obj().Set("template", Value::Str(pr.word))
                                                    .Set("position", Value::Arr().Push(Value::Num(pr.x)).Push(Value::Num(0)).Push(Value::Num(0))));
        CHECK(r.ok);
        if (!r.ok) { std::cout << "  " << pr.word << ": " << r.error.message << "\n"; continue; }
        const std::string id = r.data.Get("id")->string;
        Result m = automation::Commands().Run(d.host, "model.measure", Value::Obj().Set("object", Value::Str(id)).Set("as", Value::Str(pr.word)));
        CHECK(m.ok && m.data.Get("real") && m.data.Get("real")->IsObject());
        if (!m.ok) continue;
        const bool plausible = m.data.Get("real")->Get("plausible")->boolean;
        CHECK(plausible && m.data.Get("ok")->boolean);
        std::cout << "  " << pr.word << ": " << m.data.Get("text")->string << (plausible ? "; plausible" : "; NOT plausible") << "\n";
        if (!plausible || !m.data.Get("ok")->boolean) std::cout << "    " << json::Write(*m.data.Get("real")) << json::Write(*m.data.Get("problems")) << "\n";
        // model.check passes on every mesh of it.
        for (const Value& part : m.data.Get("parts")->array) CHECK(part.Get("meshOk")->boolean);
        GameObject* g = d.ed.scene().FindByGuid(id);
        if (g && g->GetComponent<MeshRenderer>()) {
            Result ch = automation::Commands().Run(d.host, "model.check", Value::Obj().Set("object", Value::Str(id)));
            CHECK(ch.ok && ch.data.Get("ok")->boolean);
        } else if (g && g->transform && g->transform->ChildCount() > 0) {
            Result ch = automation::Commands().Run(d.host, "model.check", Value::Obj().Set("object", Value::Str(g->transform->GetChild(0)->gameObject->Guid())));
            CHECK(ch.ok && ch.data.Get("ok")->boolean);
        }
        // A picture of it from four sides, for the owner to look at.
        Result shot = automation::Commands().Run(d.host, "viewport.screenshot", Value::Obj().Set("frame", Value::Str(id))
                                                      .Set("sides", Value::Arr().Push(Value::Str("front")).Push(Value::Str("right")).Push(Value::Str("top")).Push(Value::Str("corner")))
                                                      .Set("width", Value::Num(640)).Set("height", Value::Num(480)).Set("supersample", Value::Num(2))
                                                      .Set("inline", Value::Boolean(false)).Set("path", Value::Str(shots + "/prop_" + std::string(pr.word) + ".png")));
        CHECK(shot.ok && shot.data.Get("sides")->array.size() == 4 && shot.data.Get("drawnPixels")->number > 640 * 480 * 0.05);
        if (shot.ok) std::cout << "    picture: " << shot.data.Get("path")->string << " (" << shot.data.Get("drawnPixels")->number << " pixels drawn)\n";
    }
    // model.build from parts: a snowman, one undo step; a part that floats is reported; a bad part changes nothing.
    const int undo0 = d.ed.UndoDepth();
    Result r = d.Run("model.build", R"({"name":"Snowman","position":[-12,0,0],"parts":[
        {"name":"Bottom","shape":"sphere","radius":0.5,"rings":12,"sides":16,"at":[0,0.5,0],"color":"#ffffff"},
        {"name":"Middle","shape":"sphere","radius":0.35,"rings":12,"sides":16,"at":[0,1.25,0],"color":"#ffffff"},
        {"name":"Head","shape":"sphere","radius":0.25,"rings":12,"sides":16,"at":[0,1.8,0],"color":"#ffffff"},
        {"name":"Nose","shape":"cone","radius":0.05,"height":0.25,"at":[0,1.8,0.33],"rotation":[90,0,0],"color":"#ff8a00"},
        {"name":"Hat","shape":"cylinder","radius":0.2,"height":0.3,"at":[0,2.3,0],"color":"#202020","ops":[{"op":"taper","args":{"axis":"y","end_scale":0.8}}]}]})");
    CHECK(r.ok && d.ed.UndoDepth() == undo0 + 1);
    if (r.ok) {
        std::cout << "  snowman: " << r.data.Get("text")->string << " " << json::Write(*r.data.Get("problems")) << "\n";
        CHECK(std::fabs(r.data.Get("height")->number - 2.45) < 0.06 && r.data.Get("parts")->array.size() == 5);
        bool hatFloats = false;
        for (const Value& p : r.data.Get("problems")->array) hatFloats |= p.string.find("Hat floats") == 0;
        CHECK(hatFloats);   // the head's top is 2.05, the hat's bottom 2.15
        GameObject* sm = d.ed.scene().Find("Snowman");
        CHECK(sm && sm->transform->ChildCount() == 5 && sm->transform->GetChild(0)->gameObject->GetComponent<MeshRenderer>()->color.g > 0.99f);
        automation::Commands().Run(d.host, "viewport.screenshot", Value::Obj().Set("frame", Value::Str("Snowman")).Set("sides", Value::Arr().Push(Value::Str("front")).Push(Value::Str("corner")))
                                       .Set("width", Value::Num(640)).Set("height", Value::Num(320)).Set("inline", Value::Boolean(false)).Set("path", Value::Str(shots + "/prop_snowman.png")));
    }
    CHECK(d.Run("undo.undo").ok && !d.ed.scene().Find("Snowman") && d.ed.UndoDepth() == undo0);
    const std::size_t objects = d.ed.scene().Objects().size();
    r = d.Run("model.build", R"({"parts":[{"shape":"box","width":1},{"shape":"sphere","radius":-1}]})");
    CHECK(!r.ok && r.error.code == "invalid_params" && r.error.message.find("Part 2") == 0 && d.ed.scene().Objects().size() == objects);
    r = d.Run("model.build", R"({"recipe":"spaceship"})");
    CHECK(!r.ok && r.error.message.find("table_lamp") != std::string::npos);
    // The words are listed; a word that a template makes says how; measure knows sizes too small for the real thing.
    r = d.Run("model.template.list");
    CHECK(r.ok && r.data.Get("words") && r.data.Get("words")->array.size() > 40);
    r = d.Run("model.build", R"({"name":"TinyChair","position":[30,0,30],"as":"chair","parts":[{"shape":"box","width":0.1,"height":0.1,"depth":0.1,"at":[0,0.05,0]}]})");
    CHECK(r.ok && !r.data.Get("ok")->boolean && r.data.Get("real")->Get("checks")->array[0].Get("text")->string.find("too small") != std::string::npos);
}

// ---- Stage 3: viewport.screenshot through the host's own renderer (the editor's OkayRenderer), software as the fallback --

bool OkrCapture(Scene& scene, const testing::SceneRenderOptions& o, Image& out, std::string& renderer, std::string& why) {
    // What editor/main.cpp's hook does, with OkayRenderer's own software backend (no graphics card here).
    static std::unique_ptr<okr::OkayRenderer> r = [] {
        okr::Config cfg;
        cfg.backend = okr::Backend::Software;
        cfg.readEnvironment = false;
        return okr::OkayRenderer::Create(cfg);
    }();
    Mat4 vp;
    Vec3 eye;
    const GameObject* ignore = nullptr;
    if (!testing::SceneViewFor(scene, o, o.width, o.height, vp, eye, ignore, &why)) return false;
    const float clear[4] = {o.background.r, o.background.g, o.background.b, 1.0f};
    const std::uint32_t* px = r->RenderScene(scene, vp, eye, o.width, o.height, clear, ignore, 1);
    if (!px) { why = "nothing drawn"; return false; }
    out = Image(o.width, o.height);
    for (int i = 0; i < o.width * o.height; ++i) {
        out.Data()[i * 4] = (std::uint8_t)(px[i] & 255u);
        out.Data()[i * 4 + 1] = (std::uint8_t)((px[i] >> 8) & 255u);
        out.Data()[i * 4 + 2] = (std::uint8_t)((px[i] >> 16) & 255u);
        out.Data()[i * 4 + 3] = 255;
    }
    renderer = r->FrameLabel();
    return true;
}
bool FailingCapture(Scene&, const testing::SceneRenderOptions&, Image&, std::string&, std::string& why) { why = "the test said no"; return false; }

void TestHostCapture(Driver& d, const TempDir& tmp) {
    RUN_SUITE("viewport.screenshot through the host's renderer (OkayRenderer's hook, as the editor sets it), the software renderer as the fallback");
    CHECK(d.Run("scene.new", R"({"template":"3d","discard":true})").ok);
    auto shot = [&](const std::string& extra) {
        Value p = J(R"({"frame":"Cube","side":"corner","width":320,"height":180,"inline":false})");
        for (auto& kv : J(extra).object) p.Set(kv.first, kv.second);
        p.Set("path", Value::Str(tmp.Sub("capture.png")));
        return automation::Commands().Run(d.host, "viewport.screenshot", p);
    };
    // Headless with no hook: software; asking for the editor's renderer is refused.
    oked::automation::ViewCaptureHook() = nullptr;
    Result soft = shot("{}");
    CHECK(soft.ok && soft.data.Get("renderer")->string.rfind("software", 0) == 0);
    CHECK(shot(R"({"renderer":"editor"})").error.code == "unavailable");
    // The hook: OkayRenderer draws it.
    oked::automation::ViewCaptureHook() = &OkrCapture;
    Result okr = shot("{}");
    CHECK(okr.ok && okr.data.Get("renderer")->string.find("OkayRenderer") != std::string::npos && !okr.data.Get("note"));
    if (okr.ok && soft.ok) {
        std::cout << "  OkayRenderer: " << okr.data.Get("renderer")->string << ", " << okr.data.Get("drawnPixels")->number << " pixels drawn; software "
                  << soft.data.Get("drawnPixels")->number << "\n";
        const double a = okr.data.Get("drawnPixels")->number, b = soft.data.Get("drawnPixels")->number;
        CHECK(a > 500 && b > 500);   // both see the scene (the ground and the cube fill the framed view)
    }
    // Several sides go through it too; a picture too big for it is drawn in software; software can be asked for.
    Result four = shot(R"({"sides":["front","top","right","corner"]})");
    CHECK(four.ok && four.data.Get("renderer")->string.find("OkayRenderer") != std::string::npos);
    Result big = automation::Commands().Run(d.host, "viewport.screenshot", J(R"({"frame":"Cube","width":1600,"height":900,"inline":false})"));
    CHECK(big.ok && big.data.Get("renderer")->string.rfind("software", 0) == 0);
    CHECK(shot(R"({"renderer":"software"})").data.Get("renderer")->string.rfind("software", 0) == 0);
    // A hook that fails: auto falls back with a note; editor-only is refused.
    oked::automation::ViewCaptureHook() = &FailingCapture;
    Result fb = shot("{}");
    CHECK(fb.ok && fb.data.Get("renderer")->string.rfind("software", 0) == 0 && fb.data.Get("note")->string.find("the test said no") != std::string::npos);
    CHECK(shot(R"({"renderer":"editor"})").error.code == "unavailable");
    oked::automation::ViewCaptureHook() = nullptr;
    // isolate: the cube alone on grey (the ground is left out, then switched back on).
    Result whole = shot(R"({"renderer":"software","side":"front"})");
    Result alone = shot(R"({"renderer":"software","side":"front","isolate":true})");
    CHECK(whole.ok && alone.ok && alone.data.Get("drawnPixels")->number > 100 && alone.data.Get("drawnPixels")->number < whole.data.Get("drawnPixels")->number);
    bool allOn = true;
    for (const auto& up : d.ed.scene().Objects()) if (auto* mr = up->GetComponent<MeshRenderer>()) allOn &= mr->enabled;
    CHECK(allOn);
    CHECK(shot(R"({"isolate":true,"frame":"scene"})").error.code == "invalid_params");
    // Before and after: the cube moves; the second picture says what changed and where.
    const std::string before = tmp.Sub("before.png"), after = tmp.Sub("after.png");
    auto pic = [&](const std::string& path, const std::string& compareTo) {
        Value p = J(R"({"view":"custom","eye":[6,4,6],"target":[0,0,0],"width":320,"height":180,"inline":false,"renderer":"software"})");
        p.Set("path", Value::Str(path));
        if (!compareTo.empty()) p.Set("compareTo", Value::Str(compareTo));
        return automation::Commands().Run(d.host, "viewport.screenshot", p);
    };
    CHECK(pic(before, "").ok);
    CHECK(d.Run("transform.set", R"({"object":"Cube","position":[1.5,0.5,0]})").ok);
    Result ba = pic(after, before);
    CHECK(ba.ok && ba.data.Get("comparison") && !ba.data.Get("comparison")->Get("same")->boolean &&
          ba.data.Get("comparison")->Get("changedPixels")->number > 50 && ba.data.Get("comparison")->Get("changedBox"));
    if (ba.ok) std::cout << "  before / after: " << json::Write(*ba.data.Get("comparison")) << "\n";
    Result same = pic(tmp.Sub("again.png"), after);
    CHECK(same.ok && same.data.Get("comparison")->Get("same")->boolean);
    CHECK(pic(tmp.Sub("x.png"), tmp.Sub("missing.png")).error.code == "not_found");
}

// ---- Transactions: automation.batch (all or nothing, one undo step) and undo.checkpoint / undo.rollback -----------------

void TestTransactions(Driver& d) {
    RUN_SUITE("Transactions: automation.batch all or nothing in one undo step, checked first; checkpoints and rollback across commands");
    CHECK(d.Run("scene.new", R"({"template":"empty","discard":true})").ok);
    const int d0 = d.ed.UndoDepth();
    Result r = d.Run("automation.batch", R"({"steps":[
        {"command":"object.create","params":{"kind":"cube","name":"TxA"}},
        {"command":"transform.set","params":{"object":"TxA","position":[0,2,0]}},
        {"command":"scene.info"},
        {"command":"object.create","params":{"kind":"sphere","name":"TxB"}}]})");
    CHECK(r.ok && r.data.Get("undoSteps")->number == 1 && r.data.Get("results")->array.size() == 4 && d.ed.UndoDepth() == d0 + 1);
    CHECK(d.ed.scene().Find("TxA") && d.ed.scene().Find("TxB") && std::fabs(d.ed.scene().Find("TxA")->transform->localPosition.y - 2.0f) < 1e-4f);
    CHECK(d.Run("undo.undo").ok && !d.ed.scene().Find("TxA") && !d.ed.scene().Find("TxB"));
    CHECK(d.Run("undo.redo").ok && d.ed.scene().Find("TxA") && d.ed.scene().Find("TxB"));
    // A step that fails: the ones before it are taken back.
    const int d1 = d.ed.UndoDepth();
    const std::size_t n1 = d.ed.scene().Objects().size();
    r = d.Run("automation.batch", R"({"steps":[
        {"command":"object.create","params":{"kind":"cube","name":"TxC"}},
        {"command":"object.rename","params":{"object":"TxA","name":"Renamed"}},
        {"command":"object.rename","params":{"object":"NoSuchThing","name":"X"}}]})");
    CHECK(!r.ok && r.error.code == "not_found" && r.error.details.Get("failedStep")->number == 3 && r.error.details.Get("rolledBack")->boolean);
    CHECK(!d.ed.scene().Find("TxC") && d.ed.scene().Find("TxA") && !d.ed.scene().Find("Renamed") && d.ed.UndoDepth() == d1 && d.ed.scene().Objects().size() == n1);
    // Checked before anything runs: an unknown command, bad parameters, something that cannot be undone.
    r = d.Run("automation.batch", R"({"steps":[{"command":"object.create","params":{"kind":"cube","name":"TxD"}},{"command":"object.create","params":{"kind":"cube","bogus":1}}]})");
    CHECK(!r.ok && r.error.code == "invalid_params" && r.error.message.find("Step 2") == 0 && !d.ed.scene().Find("TxD"));
    r = d.Run("automation.batch", R"({"steps":[{"command":"object.create","params":{"kind":"cube","name":"TxD"}},{"command":"scene.save","params":{"path":"/tmp/x.okayscene"}}]})");
    CHECK(!r.ok && r.error.message.find("cannot be undone") != std::string::npos && !d.ed.scene().Find("TxD"));
    CHECK(d.Run("automation.batch", R"({"steps":[{"command":"no.such"}]})").error.code == "invalid_params");
    // Not atomic: runs on, reports each.
    r = d.Run("automation.batch", R"({"atomic":false,"steps":[
        {"command":"object.create","params":{"kind":"cube","name":"TxE"}},
        {"command":"object.rename","params":{"object":"NoSuchThing","name":"X"}},
        {"command":"object.create","params":{"kind":"cube","name":"TxF"}}]})");
    CHECK(r.ok && !r.data.Get("ok")->boolean && !r.data.Get("results")->array[1].Get("ok")->boolean && d.ed.scene().Find("TxE") && d.ed.scene().Find("TxF"));
    // Checkpoints: three separate commands, then one rollback takes them all back.
    CHECK(d.Run("undo.checkpoint", R"({"name":"try"})").ok);
    const int d2 = d.ed.UndoDepth();
    CHECK(d.Run("object.create", R"({"kind":"cube","name":"Cp1"})").ok && d.Run("object.create", R"({"kind":"cube","name":"Cp2"})").ok &&
          d.Run("transform.set", R"({"object":"Cp1","position":[5,0,0]})").ok);
    r = d.Run("undo.rollback", R"({"name":"try"})");
    CHECK(r.ok && r.data.Get("undone")->number == 3 && d.ed.UndoDepth() == d2 && !d.ed.scene().Find("Cp1") && !d.ed.scene().Find("Cp2") && d.ed.scene().Find("TxE"));
    CHECK(d.Run("undo.rollback", R"({"name":"try"})").ok);   // nothing since: nothing undone
    CHECK(d.Run("undo.rollback", R"({"name":"never"})").error.code == "not_found");
    CHECK(d.Run("scene.new", R"({"template":"empty","discard":true})").ok);
    CHECK(d.Run("object.create", R"({"kind":"cube","name":"Other"})").ok);
    CHECK(d.Run("undo.rollback", R"({"name":"try"})").error.code == "refused");   // a new scene: the history no longer reaches it
}

// ---- Safety: who asked (history, the project's log file) and the emergency stop ----------------------------------------

void TestHistoryAndStop(Driver& d, const TempDir& tmp) {
    RUN_SUITE("Safety: every run in the history with its caller, changes in the project's log, an emergency stop only a person lifts");
    auto& reg = automation::Commands();
    auto as = [&](const char* caller, automation::Host& h, const std::string& name, const std::string& params = "{}") {
        automation::RunOptions ro;
        ro.caller = caller;
        return reg.Run(h, name, J(params), ro);
    };
    // A host with a project folder, so changes are written to <project>/.okaylogs/automation.jsonl
    struct ProjectHost : TestHost {
        std::string dir;
        std::string projectDir() const override { return dir; }
    } ph;
    ph.dir = tmp.Sub("audit_project");
    fs::create_directories(ph.dir);
    ph.scene_.CreateGameObject("Crate");
    CHECK(as("mcp", ph, "transform.set", R"({"object":"Crate","position":[1,2,3]})").ok);
    CHECK(as("chat", ph, "scene.info").ok);
    CHECK(!as("mcp", ph, "transform.set", R"({"object":"Nobody","position":[0,0,0]})").ok);
    Result h = as("", ph, "automation.history", R"({"limit":3})");
    CHECK(h.ok && h.data.Get("runs")->array.size() == 3);
    if (h.ok && h.data.Get("runs")->array.size() == 3) {
        const Value& runs = *h.data.Get("runs");
        CHECK(runs.array[0].Get("caller")->string == "mcp" && runs.array[0].Get("command")->string == "transform.set" && runs.array[0].Get("ok")->boolean);
        CHECK(runs.array[0].Get("params")->string.find("Crate") != std::string::npos);
        CHECK(runs.array[1].Get("caller")->string == "chat" && runs.array[1].Get("command")->string == "scene.info");
        CHECK(!runs.array[2].Get("ok")->boolean && runs.array[2].Get("error")->Get("code")->string == "not_found");
    }
    h = as("", ph, "automation.history", R"({"caller":"chat","limit":1000})");
    CHECK(h.ok && h.data.Get("count")->number >= 1);
    if (h.ok) for (const Value& e : h.data.Get("runs")->array) CHECK(e.Get("caller")->string == "chat");
    h = as("", ph, "automation.history", R"({"failed_only":true,"limit":1})");
    CHECK(h.ok && h.data.Get("runs")->array.size() == 1 && !h.data.Get("runs")->array[0].Get("ok")->boolean);
    // The log file: the two changing runs (one worked, one failed), not the look
    {
        std::ifstream in(fs::path(ph.dir) / ".okaylogs" / "automation.jsonl");
        std::string line;
        std::vector<Value> lines;
        while (std::getline(in, line)) lines.push_back(J(line));
        CHECK(lines.size() == 2);
        if (lines.size() == 2) {
            CHECK(lines[0].Get("command")->string == "transform.set" && lines[0].Get("caller")->string == "mcp" && lines[0].Get("ok")->boolean);
            CHECK(!lines[1].Get("ok")->boolean && lines[1].Get("error")->Get("code")->string == "not_found");
        }
    }
    // A command a command runs is not recorded twice (automation.batch runs its steps through the table)
    const std::size_t before = reg.History(1000).size();
    CHECK(as("mcp", d.host, "automation.batch", R"({"atomic":false,"steps":[{"command":"scene.info"},{"command":"scene.info"}]})").ok);
    CHECK(reg.History(1000).size() == before + 1 || reg.History(1000).size() == 1000);

    // The emergency stop: changes refused from every caller, looking still works, undo still works, a running job cancelled
    CHECK(d.Run("scene.new", R"({"template":"empty","discard":true})").ok);
    CHECK(d.Run("object.create", R"({"kind":"cube","name":"BeforeStop"})").ok);
    Result st = as("chat", ph, "automation.stop", R"({"reason":"it is breaking the level"})");
    CHECK(st.ok && reg.Stopped());
    Result refused = as("mcp", ph, "transform.set", R"({"object":"Crate","position":[9,9,9]})");
    CHECK(!refused.ok && refused.error.code == "refused" && refused.error.message.find("stopped by chat") != std::string::npos &&
          refused.error.message.find("it is breaking the level") != std::string::npos);
    CHECK(std::fabs(ph.scene_.Find("Crate")->transform->localPosition.x - 1.0f) < 1e-5f);   // not moved
    CHECK(!d.Run("object.create", R"({"kind":"cube","name":"WhileStopped"})").ok && !d.ed.scene().Find("WhileStopped"));   // every caller, the engine's own too
    CHECK(as("mcp", ph, "scene.info").ok);                       // looking still works
    CHECK(d.Run("undo.undo").ok && !d.ed.scene().Find("BeforeStop"));   // taking back what was done still works
    // An AI may not lift it; a person (cli, editor) may
    Result aiResume = as("mcp", ph, "automation.resume");
    CHECK(!aiResume.ok && aiResume.error.code == "refused" && reg.Stopped());
    CHECK(!as("chat", ph, "automation.resume").ok && reg.Stopped());
    CHECK(as("cli", ph, "automation.resume").ok && !reg.Stopped());
    CHECK(as("mcp", ph, "transform.set", R"({"object":"Crate","position":[4,0,0]})").ok);
    CHECK(std::fabs(ph.scene_.Find("Crate")->transform->localPosition.x - 4.0f) < 1e-5f);
    // Stop cancels a running job
    struct Endless : automation::Job { bool Step(automation::Host&, automation::JobInfo& i) override { if (i.cancelRequested) { i.result = Result::Fail("cancelled", "stopped"); return true; } return false; } };
    const std::string id = ph.jobs().Start("test.endless", std::make_unique<Endless>());
    st = as("editor", ph, "automation.stop");
    CHECK(st.ok && st.data.Get("cancelled_jobs")->array.size() == 1 && st.data.Get("cancelled_jobs")->array[0].string == id);
    ph.jobs().Pump(ph, 5.0);
    CHECK(ph.jobs().Find(id) && ph.jobs().Find(id)->state != automation::JobInfo::State::Running);
    CHECK(as("editor", ph, "automation.resume").ok && !reg.Stopped());
}

int main() {
    RUN_SUITE("automation");
    Log::console = false;
    Game::Reset();
    Time::ResetForTesting();
    automation::InstallLogRing();
    const TempDir tmp = MakeScratch();
    TestJsonWriter();
    TestRegistry();
    {
        Driver d;
        TestSceneRoundTrip(d, tmp);
        TestScriptsAndReflection(d);
        TestPhysicsAndPlay(d);
        TestAnimationModelUi(d);
        TestModeling(d, tmp);
        TestScreenshotLogValidate(d, tmp);
        TestVisualScripts(d, tmp);
        TestMcp(d, tmp);
        TestLink(d, tmp);
        TestOps(d);
        TestScriptRun(d);
        TestMcpResourcesPrompts(d);
        TestSystemCommands(d, tmp);
        TestAgent(d);
        TestChatAgent(d);
        TestWorld(d, tmp);
        TestAgentStability(d);
        TestAgentTokens(d);
        TestScriptCoding(d, tmp);
        TestAgentCodingLoop(d, tmp);
        TestModelingProps(d, tmp);
        TestHostCapture(d, tmp);
        TestTransactions(d);
        TestHistoryAndStop(d, tmp);
#if !defined(_WIN32) && defined(OKAY_TEST_PYTHON)
        TestClaudeCodeBackend(d, tmp);
#endif
    }
    TestJobs();
    TestMcpJobs();
    TestClaudeConnect(tmp);
    std::error_code ec;
    fs::remove_all(tmp.root, ec);
    TEST_MAIN_RESULT();
}
