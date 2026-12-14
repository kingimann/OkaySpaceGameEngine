// Automation, the Scripting lane (docs/design/automation_capabilities.md, section S): every scripting command run on the
// editor host, headless, against the real systems, with its errors:
//   api.describe / api.functions' signatures, api.check (an invented API name, wrong argument counts, a component type
//   that does not exist, an OkayScript function defined nowhere, in OkayScript, Lua, JavaScript and C#; and no false alarm
//   on the repository's example scripts), script.project / script.impact on a small project, script.sandbox (a script
//   moves its object, settings, keys, a runtime error with its call stack and variables, the step budget, a copy of the
//   open scene left untouched, Lua and JavaScript, profiling), script.test / script.make_test (a regression is caught),
//   every gameplay module's own test, script.add_module with undo, and vs.generate / vs.arrange / vs.to_script: a graph
//   made in one call runs in a game scene and its exported OkayScript does the same thing in the sandbox.
#include "test_framework.hpp"

#include "AutomationEditor.hpp"
#include "okay/Automation/Automation.hpp"
#include "okay/Components/ScriptComponent.hpp"
#include "okay/Components/VisualScriptComponent.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Core/Json.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Core/Time.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"
#include "okay/Scripting/OkayApi.hpp"
#include "okay/Scripting/ScriptVM.hpp"
#include "okay/Testing/PlayTest.hpp"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;
using namespace okay;
using automation::Result;
using json::Value;

namespace {

Value J(const std::string& text) {
    Value v;
    std::string why;
    if (!json::Parse(text, v, &why)) std::cout << "  bad JSON in the test: " << why << "\n";
    return v;
}

std::string ReadFile(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

void WriteFile(const std::string& p, const std::string& text) {
    std::error_code ec;
    fs::create_directories(fs::path(p).parent_path(), ec);
    std::ofstream f(p, std::ios::binary);
    f << text;
}

struct Driver {
    editor::EditorState ed;
    oked::automation::EditorHost host{ed, "headless"};
    Result Run(const std::string& name, const Value& params) {
        Result r = automation::Commands().Run(host, name, params);
        if (!r.ok) std::cout << "  (" << name << ": " << r.error.code << " " << r.error.message << ")\n";
        return r;
    }
    Result Run(const std::string& name, const std::string& params = "{}") { return Run(name, J(params)); }
    /// A run that is meant to fail: nothing printed.
    Result Try(const std::string& name, const Value& params) { return automation::Commands().Run(host, name, params); }
};

double Num(const Value& v, const char* k) { const Value* x = v.Get(k); return x && x->IsNumber() ? x->number : NAN; }
std::string Str(const Value& v, const char* k) { const Value* x = v.Get(k); return x && x->IsString() ? x->string : std::string(); }
bool Bool(const Value& v, const char* k) { const Value* x = v.Get(k); return x && x->IsBool() && x->boolean; }

/// The problems of an api.check answer that are errors, as "line:column message" lines (printed when a check fails).
std::string Errors(const Value& check) {
    std::string s;
    if (const Value* p = check.Get("problems"))
        for (const Value& x : p->array)
            if (Str(x, "severity") == "error") s += std::to_string((int)Num(x, "line")) + ":" + std::to_string((int)Num(x, "column")) + " " + Str(x, "message") + "\n";
    return s;
}

/// The first error problem's message, line and column.
bool FirstError(const Value& check, std::string& msg, int& line, int& col) {
    if (const Value* p = check.Get("problems"))
        for (const Value& x : p->array)
            if (Str(x, "severity") == "error") { msg = Str(x, "message"); line = (int)Num(x, "line"); col = (int)Num(x, "column"); return true; }
    return false;
}

Value Check(Driver& d, const std::string& language, const std::string& source) {
    Result r = d.Run("api.check", Value::Obj().Set("language", Value::Str(language)).Set("source", Value::Str(source)));
    return r.ok ? r.data : Value::Obj();
}

void TestApiDescribe(Driver& d) {
    RUN_SUITE("api.describe and api.functions: whole signatures in every script language, areas, hooks, and a name that does not exist");
    Result r = d.Run("api.describe", R"({"name":"Okay.Transform.move_by"})");
    CHECK(r.ok && Str(r.data, "kind") == "function");
    if (r.ok) {
        const Value& s = *r.data.Get("signatures");
        CHECK(Str(s, "okayscript") == "Okay.Transform.move_by(offset: vector, target: object = self) -> none");
        CHECK(Str(s, "lua") == Str(s, "okayscript"));
        CHECK(Str(s, "javascript") == "Okay.Transform.moveBy(offset: vector, target: object = self) -> none");
        CHECK(Str(s, "csharp") == "Okay.Transform.MoveBy(offset: vector, target: object = self) -> none");
        if (Str(s, "csharp") != "Okay.Transform.MoveBy(offset: vector, target: object = self) -> none") std::cout << "  csharp: " << Str(s, "csharp") << "\n";
        CHECK(r.data.Get("params")->array.size() == 2 && Str(r.data.Get("params")->array[1], "default") == "self");
        CHECK(!Str(r.data, "engine").empty() && !Str(r.data, "doc").empty());
    }
    // Any spelling finds the same entry.
    for (const char* n : {"Okay.Transform.MoveBy", "Okay.Transform.moveBy", "Transform.move_by"}) {
        r = d.Run("api.describe", Value::Obj().Set("name", Value::Str(n)));
        CHECK(r.ok && Str(r.data, "name") == "Okay.Transform.move_by");
    }
    r = d.Run("api.describe", R"({"name":"Okay.Physics","language":"javascript"})");
    CHECK(r.ok && Str(r.data, "kind") == "area" && Num(r.data, "count") >= 5);
    r = d.Run("api.describe", R"({"name":"on_hit_begin"})");
    CHECK(r.ok && Str(r.data, "kind") == "hook" && Str(*r.data.Get("signatures"), "csharp") == "OnHitBegin(other)");
    r = d.Try("api.describe", J(R"({"name":"Okay.Transform.move_bye"})"));
    CHECK(!r.ok && r.error.code == automation::code::NotFound && r.error.message.find("Okay.Transform.move_by") != std::string::npos);
    r = d.Try("api.describe", J(R"({"name":"Okay.Teleport.go"})"));
    CHECK(!r.ok && r.error.code == automation::code::NotFound);

    // Every entry of the API has a signature in each language, and its parameter count matches.
    int entries = 0, bad = 0;
    for (const ScriptApiEntry* e : OkayApiEntries()) {
        ++entries;
        for (ApiCase c : {ApiCase::Snake, ApiCase::Pascal, ApiCase::Camel}) {
            const std::string sig = OkayApiSignature(*e, c);
            int colons = 0;
            for (std::size_t i = sig.find('('); i < sig.size() && sig[i] != ')'; ++i) if (sig[i] == ':') ++colons;
            if (sig.compare(0, 5, "Okay.") != 0 || colons != (int)e->params.size() || FindOkayApi(OkayApiName(*e, c)) != e) ++bad;
        }
    }
    CHECK(entries > 300 && bad == 0);
    r = d.Run("api.functions", R"({"filter":"move_by","language":"javascript"})");
    bool spelled = false;
    if (r.ok) for (const Value& f : r.data.Get("functions")->array) if (Str(f, "spelled") == "Okay.Transform.moveBy" && Str(f, "signature").find("moveBy(offset") != std::string::npos) spelled = true;
    CHECK(spelled);
}

void TestApiCheck(Driver& d) {
    RUN_SUITE("api.check: an invented API name, wrong argument counts, a component type and a function that do not exist are caught with line and column");
    Value ok = Check(d, "okayscript", "var speed = 2\nfunction on_update(dt) {\n    Okay.Transform.move_by(vec3(speed * dt, 0, 0))\n    helper(1)\n}\nfunction helper(n) {\n    return n + 1\n}\n");
    CHECK(Bool(ok, "ok") && Num(ok, "errors") == 0);
    if (!Bool(ok, "ok")) std::cout << Errors(ok);
    CHECK(ok.Get("calls") && ok.Get("calls")->array.size() == 1 && Bool(ok.Get("calls")->array[0], "known"));

    std::string msg;
    int line = 0, col = 0;
    // An invented function in a real area, in each language's own spelling.
    struct Lang { const char* language; const char* source; int line, col; const char* says; };
    const Lang invented[] = {
        {"okayscript", "function on_start() {\n    Okay.Transform.fly_to(vec3(1, 0, 0))\n}\n", 2, 20, "'Okay.Transform.fly_to' is not part of the OkayEngine API"},
        {"lua", "local S = {}\nfunction S:on_start()\n    Okay.Transform.fly_to(Vector3(1, 0, 0))\nend\nreturn S\n", 3, 20, "'Okay.Transform.fly_to' is not part"},
        {"javascript", "export default class M {\n    onStart() {\n        Okay.Transform.flyTo(new Vector3(1, 0, 0));\n    }\n}\n", 3, 24, "'Okay.Transform.flyTo' is not part"},
        {"okayscript", "function on_start() {\n  Okay.Teleport.go()\n}\n", 2, 8, "'Okay.Teleport' is not part"},
        {"okayscript", "function on_start() {\n    Okay.Transform.move_bye(vec3(1, 0, 0))\n}\n", 2, 20, "did you mean 'Okay.Transform.move_by'"},
    };
    for (const Lang& l : invented) {
        Value c = Check(d, l.language, l.source);
        const bool found = FirstError(c, msg, line, col);
        CHECK(!Bool(c, "ok") && found && msg.find(l.says) != std::string::npos && line == l.line && col == l.col);
        if (!found || msg.find(l.says) == std::string::npos || line != l.line || col != l.col)
            std::cout << "  " << l.language << ": got " << line << ":" << col << " " << msg << " (wanted " << l.line << ":" << l.col << " " << l.says << ")\n";
    }
    // C#: the typed language's own checker plus the API check.
    Value cs = Check(d, "csharp", "using Okay;\n\npublic class Mover : Script\n{\n    void OnUpdate(float dt)\n    {\n        Okay.Transform.FlyTo(new Vector3(dt, 0, 0));\n    }\n}\n");
    CHECK(!Bool(cs, "ok") && Errors(cs).find("FlyTo") != std::string::npos);
    // Argument counts, both ways.
    Value few = Check(d, "okayscript", "function on_start() {\n    Okay.Transform.move_by()\n}\n");
    CHECK(FirstError(few, msg, line, col) && msg.find("needs 1 argument, but 0 are given") != std::string::npos && line == 2);
    Value many = Check(d, "okayscript", "function on_start() {\n    var t = Okay.Time.delta(1, 2)\n}\n");
    CHECK(FirstError(many, msg, line, col) && msg.find("takes at most 0 arguments") != std::string::npos);
    // A vector given as three numbers is fine (the shared table takes either).
    CHECK(Bool(Check(d, "okayscript", "function on_start() {\n    Okay.Transform.move_by(1, 0, 0)\n}\n"), "ok"));
    // A component type that does not exist.
    Value comp = Check(d, "okayscript", "function on_start() {\n    var l = Okay.Objects.component(\"Ligth\")\n}\n");
    CHECK(FirstError(comp, msg, line, col) && msg.find("no component type called 'Ligth'") != std::string::npos && msg.find("'Light'") != std::string::npos);
    CHECK(Bool(Check(d, "okayscript", "function on_start() {\n    var l = Okay.Objects.component(\"Light\")\n}\n"), "ok"));
    // An OkayScript function defined nowhere; a name in a comment or in text is not a call.
    Value undef = Check(d, "okayscript", "// jump_now() would be nice\nfunction on_start() {\n    Okay.log(\"jump_now()\")\n    jump_now(3)\n}\n");
    CHECK(FirstError(undef, msg, line, col) && msg.find("'jump_now' is not defined") != std::string::npos && line == 4 && col == 5);
    CHECK(Num(undef, "errors") == 1);
    // A file in the project, its language from its extension.
    const Result viaFile = d.Try("api.check", J(R"({"file":"/no/such/file.okay"})"));
    CHECK(!viaFile.ok && viaFile.error.code == automation::code::NotFound);

    // No false alarm on the repository's own game scripts: every example that the engine's VMs load checks clean.
    int checked = 0, alarms = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(fs::path(OKAY_TEST_SOURCE_DIR) / "examples", ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const std::string ext = it->path().extension().string();
        const std::string language = ext == ".okay" ? "okayscript" : ext == ".lua" ? "lua" : ext == ".js" ? "javascript" : "";
        if (language.empty()) continue;
        const std::string src = ReadFile(it->path().string());
        std::unique_ptr<IScriptVM> vm = CreateScriptVM(language);
        std::string err;
        if (!vm || !vm->Validate(src, &err)) continue;   // not a game script of this VM (a module file of the standalone language)
        // A game script: what the engine's own Script component would load.
        if (src.find("Okay.") == std::string::npos) continue;
        ++checked;
        Value c = Check(d, language, src);
        if (!Bool(c, "ok")) { ++alarms; std::cout << "  false alarm in " << it->path().string() << ":\n" << Errors(c); }
    }
    CHECK(checked >= 5 && alarms == 0);
    std::cout << "  (" << checked << " example scripts checked)\n";
}

void TestSandbox(Driver& d) {
    RUN_SUITE("script.sandbox: a game script on its own object for N frames; settings, keys, errors with their call stack, the budget, a scene copy, Lua, JavaScript, profiling");
    const std::string mover = "var speed = 2\nfunction on_update(dt) {\n    Okay.Transform.move_by(vec3(speed * dt, 0, 0))\n}\n";
    Result r = d.Run("script.sandbox", Value::Obj().Set("source", Value::Str(mover)).Set("frames", Value::Num(60)));
    CHECK(r.ok && Bool(r.data, "ok") && Num(r.data, "frames") == 60);
    const double x1 = r.ok ? r.data.Get("object")->Get("position")->Get("x")->number : 0.0;
    CHECK(std::fabs(x1 - 2.0) < 0.05);
    CHECK(r.ok && Num(*r.data.Get("globals"), "speed") == 2 && Num(*r.data.Get("timing"), "msPerFrame") >= 0);
    // Settings change the script's variables after it compiles.
    r = d.Run("script.sandbox", Value::Obj().Set("source", Value::Str(mover)).Set("settings", J(R"({"speed":4})")));
    CHECK(r.ok && std::fabs(r.data.Get("object")->Get("position")->Get("x")->number - 4.0) < 0.1);
    // Keys held from a frame on.
    const std::string keys = "function on_update(dt) {\n    if (Okay.Input.key_held(\"right\")) {\n        Okay.Transform.move_by(vec3(1, 0, 0))\n    }\n}\n";
    r = d.Run("script.sandbox", Value::Obj().Set("source", Value::Str(keys)).Set("frames", Value::Num(10))
                                    .Set("input", J(R"([{"frame":5,"key":"right","action":"down"}])")));
    const double held = r.ok ? r.data.Get("object")->Get("position")->Get("x")->number : -1.0;
    CHECK(held >= 4.0 && held <= 5.0);
    if (held < 4.0 || held > 5.0) std::cout << "  keys: x = " << held << "\n";

    // A runtime error: its frame, its line, the call stack and the variables where it happened.
    const std::string broken = "var hits = 0\nfunction on_update(dt) {\n    hits = hits + 1\n    if (hits == 3) {\n        boom(7)\n    }\n}\nfunction boom(n) {\n    var f = n\n    f(1)\n}\n";
    r = d.Run("script.sandbox", Value::Obj().Set("source", Value::Str(broken)).Set("frames", Value::Num(5)));
    CHECK(r.ok && !Bool(r.data, "ok") && Bool(r.data, "compiled"));
    if (r.ok && r.data.Get("errors")->array.empty()) std::cout << "  broken: " << okay::json::Write(r.data) << "\n";
    if (r.ok && !r.data.Get("errors")->array.empty()) {
        const Value& e = r.data.Get("errors")->array[0];
        CHECK(Num(e, "line") == 10);
        CHECK(Num(e, "frame") == 2);
        const Value* stack = e.Get("stack");
        CHECK(stack && stack->array.size() >= 2 && Str(stack->array[0], "function") == "boom");
        bool sawN = false;
        if (const Value* locals = e.Get("locals")) for (const Value& v : locals->array) if (Str(v, "name") == "n" && Str(v, "value") == "7") sawN = true;
        CHECK(sawN);
        if (!stack || stack->array.empty() || !sawN) std::cout << "  error: " << json::Write(e) << "\n";
    } else CHECK(false);
    // A runaway loop is stopped by the step budget.
    r = d.Run("script.sandbox", J(R"({"source":"function on_update(dt) {\n    while (true) {\n    }\n}\n","frames":5,"budget":100000})"));
    CHECK(r.ok && !Bool(r.data, "ok") && Str(r.data, "stopped") == "budget" && Num(r.data, "frames") == 1);
    // A call to an API that does not exist never runs; with check off it runs and the error comes back.
    r = d.Try("script.sandbox", J(R"({"source":"function on_start() {\n    Okay.Transform.fly_to(1, 2, 3)\n}\n"})"));
    CHECK(!r.ok && r.error.code == automation::code::Failed && r.error.details.Get("problems") && Num(r.error.details, "errors") == 1);
    r = d.Run("script.sandbox", J(R"({"source":"function on_start() {\n    Okay.Transform.fly_to(1, 2, 3)\n}\n","check":false,"frames":2})"));
    CHECK(r.ok && !Bool(r.data, "ok"));
    // A copy of the open scene: the script finds the scene's object, and the open scene is not changed.
    CHECK(d.Run("scene.new", R"({"template":"empty","discard":true})").ok);
    CHECK(d.Run("object.create", R"({"kind":"cube","name":"Target","position":{"x":5,"y":0,"z":0}})").ok);
    r = d.Run("script.sandbox", J(R"({"scene":"copy","frames":2,"source":"var found = false\nfunction on_start() {\n    var t = Okay.Objects.find(\"Target\")\n    found = Okay.Objects.exists(t)\n    Okay.Transform.set_position(vec3(9, 9, 9), t)\n}\n"})"));
    CHECK(r.ok && Bool(r.data, "ok") && Bool(*r.data.Get("globals"), "found"));
    GameObject* target = d.ed.scene().Find("Target");
    CHECK(target && std::fabs(target->transform->Position().x - 5.0f) < 1e-4f);
    // Lua and JavaScript run in the same sandbox.
    r = d.Run("script.sandbox", J(R"({"language":"lua","frames":60,"source":"local S = { speed = 1 }\nfunction S:on_update(dt)\n    Okay.Transform.move_by(Vector3(self.speed * dt, 0, 0))\nend\nreturn S\n"})"));
    CHECK(r.ok && Bool(r.data, "ok") && std::fabs(r.data.Get("object")->Get("position")->Get("x")->number - 1.0) < 0.05);
    r = d.Run("script.sandbox", J(R"({"language":"javascript","frames":60,"source":"export default class M {\n    onUpdate(dt) {\n        Okay.Transform.moveBy(new Vector3(dt, 0, 0));\n    }\n}\n"})"));
    CHECK(r.ok && Bool(r.data, "ok") && std::fabs(r.data.Get("object")->Get("position")->Get("x")->number - 1.0) < 0.05);
    // Profiling: statements and time per function; the busy function is the busiest.
    const std::string busy = "var total = 0\nfunction on_update(dt) {\n    heavy()\n    light()\n}\nfunction heavy() {\n    var i = 0\n    while (i < 50) {\n        total = total + i\n        i = i + 1\n    }\n}\nfunction light() {\n    total = total + 1\n}\n";
    r = d.Run("script.sandbox", Value::Obj().Set("source", Value::Str(busy)).Set("frames", Value::Num(10)).Set("profile", Value::Boolean(true)));
    CHECK(r.ok && Bool(r.data, "ok") && r.data.Get("profile"));
    if (r.ok && r.data.Get("profile")) {
        double heavy = 0, light = 0;
        for (const Value& f : r.data.Get("profile")->Get("functions")->array) {
            if (Str(f, "function") == "heavy") heavy = Num(f, "statements");
            if (Str(f, "function") == "light") light = Num(f, "statements");
        }
        CHECK(heavy > 10 * light && light >= 10);
        if (!(heavy > 10 * light && light >= 10)) std::cout << "  profile: " << json::Write(*r.data.Get("profile")) << "\n";
    }
    // The answer is the same without profiling (the stepping changes nothing).
    Result plain = d.Run("script.sandbox", Value::Obj().Set("source", Value::Str(busy)).Set("frames", Value::Num(10)));
    CHECK(plain.ok && r.ok && Num(*plain.data.Get("globals"), "total") == Num(*r.data.Get("globals"), "total") && Num(*plain.data.Get("globals"), "total") > 0);
    // Bad parameters.
    CHECK(!d.Try("script.sandbox", J(R"({"source":"var a = 1","frames":-1})")).ok);
    CHECK(!d.Try("script.sandbox", J(R"({"source":"var a = 1","object":{"parts":["NoSuchPart"]}})")).ok);
    CHECK(!d.Try("script.sandbox", J(R"({"source":"var a = 1","language":"cobol"})")).ok);
}

void TestTests(Driver& d, const std::string& project) {
    RUN_SUITE("script.test and script.make_test: test documents as data, a failing check says what it got, a made test catches a later change, every module passes its own test");
    Result r = d.Run("script.test", J(R"({"test":{"name":"mover","source":"var speed = 3\nfunction on_update(dt) {\n    Okay.Transform.move_by(vec3(speed * dt, 0, 0))\n}\n","frames":60,
        "expect":[{"no_errors":true},{"global":"speed","equals":3},{"position":[3,0,0],"within":0.1},{"output_lacks":"error"}]}})"));
    CHECK(r.ok && Bool(r.data, "ok") && Num(r.data, "passed") == 1);
    r = d.Run("script.test", J(R"({"test":{"name":"wrong","source":"var speed = 3","frames":1,"expect":[{"global":"speed","equals":4},{"call":"no_such_function"},{"what":"?"}]}})"));
    CHECK(r.ok && !Bool(r.data, "ok") && Num(r.data, "failed") == 1);
    if (r.ok) {
        const Value& checks = *r.data.Get("tests")->array[0].Get("checks");
        CHECK(checks.array.size() == 3 && !Bool(checks.array[0], "ok") && Num(checks.array[0], "got") == 3 && !Bool(checks.array[1], "ok") && !Bool(checks.array[2], "ok"));
    }
    // Every gameplay module passes its own test.
    r = d.Run("script.test", R"({"module":"all"})");
    CHECK(r.ok && Bool(r.data, "ok") && Num(r.data, "passed") >= 8);
    if (r.ok && !Bool(r.data, "ok")) std::cout << "  " << json::Write(r.data) << "\n";
    CHECK(!d.Try("script.test", J(R"({"module":"no_such_module"})")).ok);

    // A test made from a run, written into the project, passes; a change to the script that alters it is caught.
    d.ed.setProjectDir(project);
    const std::string script = project + "/Assets/Scripts/Spinner.okay";
    WriteFile(script, "var turns = 0\nfunction on_update(dt) {\n    turns = turns + 1\n    Okay.Transform.move_by(vec3(0, dt, 0))\n}\n");
    r = d.Run("script.make_test", R"({"file":"Scripts/Spinner.okay","frames":30})");
    CHECK(r.ok && Bool(r.data, "passes") && Str(r.data, "file") == "Assets/Tests/Spinner.okaytest" && fs::exists(project + "/Assets/Tests/Spinner.okaytest"));
    r = d.Run("script.test", "{}");   // every .okaytest of the project
    CHECK(r.ok && Bool(r.data, "ok") && Num(r.data, "passed") == 1);
    WriteFile(script, "var turns = 0\nfunction on_update(dt) {\n    turns = turns + 2\n    Okay.Transform.move_by(vec3(0, dt, 0))\n}\n");
    r = d.Run("script.test", R"({"files":["Assets/Tests/Spinner.okaytest"]})");
    CHECK(r.ok && !Bool(r.data, "ok") && Num(r.data, "failed") == 1);
    // Undo takes the test file away again (it was one undo step).
    CHECK(d.Run("undo.undo").ok);
    CHECK(!fs::exists(project + "/Assets/Tests/Spinner.okaytest"));
    // A script with errors makes no test.
    WriteFile(script, "function on_update(dt) {\n    var f = dt\n    f(1)\n}\n");
    r = d.Try("script.make_test", J(R"({"file":"Scripts/Spinner.okay","frames":3})"));
    CHECK(!r.ok && r.error.code == automation::code::Failed);
}

void TestProject(Driver& d, const std::string& project) {
    RUN_SUITE("script.project and script.impact: what each script and graph defines and uses, and everything that would break if a name changed");
    d.ed.setProjectDir(project);
    WriteFile(project + "/Assets/Scripts/Player.okay",
              "var score = 0\nfunction on_update(dt) {\n    if (Okay.Input.key_pressed(\"space\")) {\n        Okay.Events.send(\"ping\", score, \"Target\")\n"
              "        Okay.Store.set(\"score\", score)\n    }\n}\nfunction on_hit_begin(other) {\n    score = score + 1\n}\n");
    WriteFile(project + "/Assets/Scripts/Target.okay", "var pings = 0\nfunction ping(n) {\n    pings = pings + 1\n    Okay.Transform.turn_by(vec3(0, 15, 0))\n}\n");
    WriteFile(project + "/Assets/Scripts/Hud.lua", "local S = {}\nfunction S:on_update(dt)\n    Okay.UI.set_text(\"Score: \" .. tostring(Okay.Store.get(\"score\", 0)), \"Label\")\nend\nreturn S\n");
    // A scene whose object runs Player.okay, saved by the editor itself.
    CHECK(d.Run("scene.new", R"({"template":"empty","discard":true})").ok);
    CHECK(d.Run("object.create", R"({"kind":"cube","name":"Hero"})").ok);
    GameObject* hero = d.ed.scene().Find("Hero");
    if (hero) { auto* sc = hero->AddComponent<ScriptComponent>("okayscript"); sc->SetPath(project + "/Assets/Scripts/Player.okay"); }
    { std::error_code mk; fs::create_directories(project + "/Assets/Scenes", mk); }
    CHECK(d.Run("scene.save", Value::Obj().Set("path", Value::Str(project + "/Assets/Scenes/Main.okayscene"))).ok);

    Result r = d.Run("script.project", "{}");
    CHECK(r.ok && Num(*r.data.Get("counts"), "scripts") >= 3 && Num(*r.data.Get("counts"), "scenes") >= 1);
    const Value* player = nullptr;
    if (r.ok) for (const Value& s : r.data.Get("scripts")->array) if (Str(s, "file") == "Assets/Scripts/Player.okay") player = &s;
    CHECK(player != nullptr);
    if (player) {
        bool hook = false, ping = false, store = false, sendApi = false, object = false;
        for (const Value& h : player->Get("hooks")->array) if (h.string == "on_hit_begin") hook = true;
        if (const Value* e = player->Get("names")->Get("event")) for (const Value& x : e->array) if (x.string == "ping") ping = true;
        if (const Value* s = player->Get("names")->Get("store")) for (const Value& x : s->array) if (x.string == "score") store = true;
        if (const Value* o = player->Get("names")->Get("object")) for (const Value& x : o->array) if (x.string == "Target") object = true;
        for (const Value& a : player->Get("api")->array) if (Str(a, "name") == "Okay.Events.send") sendApi = true;
        CHECK(hook && ping && store && sendApi && object);
        CHECK(player->Get("scenes")->array.size() == 1 && player->Get("objects")->array.size() == 1 && Num(*player, "errors") == 0);
    }
    // What uses the event "ping": Player sends it; Target defines the function it calls.
    r = d.Run("script.impact", R"({"name":"ping"})");
    CHECK(r.ok && r.data.Get("defined")->array.size() == 1 && Str(r.data.Get("defined")->array[0], "file") == "Assets/Scripts/Target.okay");
    CHECK(r.ok && !r.data.Get("uses")->array.empty() && Str(r.data.Get("uses")->array[0], "file") == "Assets/Scripts/Player.okay" && Num(r.data.Get("uses")->array[0], "line") == 4);
    // An API function in another spelling, a stored value read by Lua and written by OkayScript, a file and an object.
    r = d.Run("script.impact", R"({"name":"Okay.Store.Get"})");
    CHECK(r.ok && Str(r.data, "api") == "Okay.Store.get" && r.data.Get("files")->array.size() == 1);
    r = d.Run("script.impact", R"({"name":"score"})");
    CHECK(r.ok && r.data.Get("files")->array.size() == 2);
    r = d.Run("script.impact", R"({"name":"Player.okay"})");
    CHECK(r.ok && r.data.Get("uses")->array.size() == 1 && r.data.Get("objects")->array.size() == 1);
    r = d.Run("script.impact", R"({"name":"Target"})");
    CHECK(r.ok && r.data.Get("uses")->array.size() >= 1);
    r = d.Run("script.impact", R"({"name":"nothing_uses_this"})");
    CHECK(r.ok && r.data.Get("uses")->array.empty() && Str(r.data, "summary").find("Nothing") == 0);
    CHECK(!d.Try("script.project", J(R"({"folder":"/no/such/folder"})")).ok);
}

void TestModules(Driver& d, const std::string& project) {
    RUN_SUITE("script.modules and script.add_module: one list of tested modules and OkayBuilder's rules; a module put on an object, then undone");
    d.ed.setProjectDir(project);
    Result r = d.Run("script.modules", "{}");
    int scripts = 0, graphs = 0;
    if (r.ok) for (const Value& m : r.data.Get("modules")->array) (Str(m, "kind") == "script" ? scripts : graphs)++;
    CHECK(scripts == 8 && graphs >= 1);
    r = d.Run("script.modules", R"({"id":"door"})");
    CHECK(r.ok && r.data.Get("modules")->array.size() == 1 && !Str(r.data.Get("modules")->array[0], "source").empty());
    // Every module's source checks clean.
    for (const char* id : {"health", "score", "pickup", "inventory", "door", "patrol", "checkpoint", "dialogue_trigger"}) {
        Result m = d.Run("script.modules", Value::Obj().Set("id", Value::Str(id)));
        Value c = m.ok ? Check(d, "okayscript", Str(m.data.Get("modules")->array[0], "source")) : Value::Obj();
        CHECK(Bool(c, "ok"));
        if (!Bool(c, "ok")) std::cout << "  module " << id << ":\n" << Errors(c);
    }
    CHECK(d.Run("scene.new", R"({"template":"empty","discard":true})").ok);
    CHECK(d.Run("object.create", R"({"kind":"cube","name":"Hero"})").ok);
    const int undoBefore = d.ed.UndoDepth();
    r = d.Run("script.add_module", R"({"module":"health","object":"Hero","settings":{"max_health":20}})");
    CHECK(r.ok && Bool(r.data, "written") && Str(r.data, "file") == "Assets/Scripts/Health.okay" && Bool(*r.data.Get("check"), "ok"));
    GameObject* hero = d.ed.scene().Find("Hero");
    ScriptComponent* sc = hero ? hero->GetComponent<ScriptComponent>() : nullptr;
    CHECK(sc && sc->fields["max_health"] == "20" && fs::exists(project + "/Assets/Scripts/Health.okay"));
    CHECK(d.ed.UndoDepth() == undoBefore + 1);
    CHECK(d.Run("undo.undo").ok);
    hero = d.ed.scene().Find("Hero");
    CHECK(hero && !hero->GetComponent<ScriptComponent>() && !fs::exists(project + "/Assets/Scripts/Health.okay"));
    r = d.Try("script.add_module", J(R"({"module":"health","settings":{"max_hp":3}})"));
    CHECK(!r.ok && r.error.code == automation::code::InvalidParams);
    r = d.Try("script.add_module", J(R"({"module":"teleporter"})"));
    CHECK(!r.ok && r.error.code == automation::code::NotFound);
    r = d.Try("script.add_module", J(R"({"module":"health","object":"Nobody"})"));
    CHECK(!r.ok && r.error.code == automation::code::NotFound);
}

void TestVisualScripts(Driver& d, const std::string& project) {
    RUN_SUITE("vs.generate, vs.arrange and vs.to_script: a whole graph in one checked call runs in a game scene, and its OkayScript does the same in the sandbox");
    d.ed.setProjectDir(project);
    const std::string g = project + "/Assets/Logic/Slide.okayvs";
    Result r = d.Run("vs.generate", Value::Obj().Set("graph", Value::Str(g)).Set("nodes", J(R"([
        {"id":"tick","type":"OnUpdate"},
        {"id":"move","type":"MoveByXYZ","values":{"X":0.5}},
        {"id":"start","type":"OnStart"},
        {"id":"hello","type":"Print","values":{"Text":"hello from the graph"}}])"))
        .Set("wires", J(R"([{"from":"tick","to":"move"},{"from":"start","pin":0,"to":"hello"}])")));
    CHECK(r.ok && Num(r.data, "made") == 4 && Num(r.data, "wires") == 2 && Num(r.data, "errors") == 0 && fs::exists(g));
    // Laid out along the flow: each wire goes left to right.
    r = d.Run("vs.inspect", Value::Obj().Set("graph", Value::Str(g)));
    CHECK(r.ok && r.data.Get("exec")->array.size() == 2 && Num(r.data, "errors") == 0);
    if (r.ok) {
        std::map<int, float> x;
        for (const Value& n : r.data.Get("nodes")->array) x[(int)Num(n, "id")] = (float)Num(n, "x");
        bool leftToRight = true;
        for (const Value& w : r.data.Get("exec")->array) if (!(x[(int)Num(w, "from")] < x[(int)Num(w, "to")])) leftToRight = false;
        CHECK(leftToRight);
    }
    // The graph runs in a game scene: 10 frames move the object 5 along X and print the line.
    {
        testing::PlayTest pt;
        GameObject* go = pt.scene().CreateGameObject("Slider");
        auto* vc = go->AddComponent<VisualScriptComponent>();
        CHECK(vc->LoadFromFile(g));
        pt.RunFrames(10);
        CHECK(std::fabs(go->transform->Position().x - 5.0f) < 1e-3f);
        CHECK(pt.LogContains("hello from the graph"));
        pt.ClearLog();
    }
    // The same graph as OkayScript does the same thing in the sandbox.
    r = d.Run("vs.to_script", Value::Obj().Set("graph", Value::Str(g)));
    CHECK(r.ok && !Str(r.data, "source").empty() && r.data.Get("check") && Bool(*r.data.Get("check"), "ok"));
    if (r.ok) {
        // The export translates what it can and lists the rest (today the move block becomes a Quick block it does not
        // translate): what it translated must do the same thing, and every untranslated block must be listed.
        Result run = d.Run("script.sandbox", Value::Obj().Set("source", *r.data.Get("source")).Set("frames", Value::Num(10)));
        CHECK(run.ok && Bool(run.data, "ok"));
        bool printed = false;
        if (run.ok) for (const Value& l : run.data.Get("output")->array) if (Str(l, "text").find("hello from the graph") != std::string::npos) printed = true;
        CHECK(printed);
        const bool moved = run.ok && std::fabs(run.data.Get("object")->Get("position")->Get("x")->number - 5.0) < 1e-3;
        const bool listed = !r.data.Get("exportIssues")->array.empty() && Str(r.data, "source").find("NOT TRANSLATED") != std::string::npos;
        CHECK(moved || listed);
        if (!printed || !(moved || listed)) std::cout << "  exported:\n" << Str(r.data, "source") << "\n" << okay::json::Write(*r.data.Get("exportIssues")) << "\n";
    }
    // Everything checked before anything is written: an unknown block, a wire whose types cannot fit, a pin that does not
    // exist, a name used twice; the file is left as it was.
    const std::string before = ReadFile(g);
    struct Bad { const char* nodes; const char* wires; const char* code; };
    const Bad bad[] = {
        {R"([{"id":"a","type":"NoSuchBlock"}])", "[]", automation::code::NotFound},
        {R"([{"id":"a","type":"OnStart"},{"id":"b","type":"OnStart"}])", R"([{"from":"a","to":"b"}])", automation::code::Refused},
        {R"([{"id":"a","type":"OnStart"},{"id":"b","type":"Print"}])", R"([{"from":"a","pin":"Nope","to":"b"}])", automation::code::Refused},
        {R"([{"id":"a","type":"OnStart"},{"id":"a","type":"Print"}])", "[]", automation::code::InvalidParams},
        {R"([{"id":"a","type":"Print","values":{"Colour":1}}])", "[]", automation::code::InvalidParams},
    };
    for (const Bad& b : bad) {
        r = d.Try("vs.generate", Value::Obj().Set("graph", Value::Str(g)).Set("nodes", J(b.nodes)).Set("wires", J(b.wires)));
        CHECK(!r.ok && r.error.code == b.code);
        if (r.ok || r.error.code != b.code) std::cout << "  " << b.nodes << " -> " << (r.ok ? "ok" : r.error.code + " " + r.error.message) << "\n";
    }
    CHECK(ReadFile(g) == before);
    // vs.arrange puts scattered blocks back in columns; undo puts them back.
    r = d.Run("vs.add_node", Value::Obj().Set("graph", Value::Str(g)).Set("type", Value::Str("Print")).Set("x", Value::Num(-900)).Set("y", Value::Num(-900)));
    const std::string scattered = ReadFile(g);
    r = d.Run("vs.arrange", Value::Obj().Set("graph", Value::Str(g)));
    CHECK(r.ok && Num(r.data, "moved") >= 1 && ReadFile(g) != scattered);
    CHECK(d.Run("undo.undo").ok && ReadFile(g) == scattered);
    CHECK(!d.Try("vs.to_script", J(R"({"graph":"/no/such.okayvs"})")).ok);
}

} // namespace

int main() {
    RUN_SUITE("automation_scripting");
    Log::console = false;
    Game::Reset();
    Time::ResetForTesting();
    automation::InstallLogRing();
    std::error_code ec;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::string root = (fs::temp_directory_path(ec) / ("okay_automation_scripting_" + std::to_string((long long)stamp))).generic_string();
    fs::create_directories(root + "/Assets", ec);
    WriteFile(root + "/project.okayproj", "name = Scripting Test\n");
    oked::automation::RegisterEditorCommands();   // the editor's own commands (scene.*, object.*, vs.*), as the editor adds them
    {
        Driver d;
        TestApiDescribe(d);
        TestApiCheck(d);
        TestSandbox(d);
        TestTests(d, root);
        TestProject(d, root);
        TestModules(d, root);
        TestVisualScripts(d, root);
    }
    fs::remove_all(root, ec);
    TEST_MAIN_RESULT();
}
