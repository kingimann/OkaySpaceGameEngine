#include "okay_api_script_cases.hpp"   // the OkayEngine API cases shared with test_lua_script.cpp
#include "okay/JavaScript/JavaScriptVM.hpp"
#include "okay/Scripting/StarterScripts.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace okay;
using namespace okayapitest;

// JavaScript game scripts on our own engine (okay::js), on the OkayEngine script API (docs/scripting/okay_api.md):
// every area changes real engine state over real frames (okay_api_script_cases.hpp), messages, stores and calls cross
// to Lua and back, the other engine's names are refused with their line and column, plus what is JavaScript's own:
// class, object and global scripts, Inspector overrides, the budget, syntax errors, generators and async, the scene
// round trip, the editor's help, Format, the sandbox and garbage per frame. Mirrors lua_script.

namespace {
struct JsWorld : World {
    explicit JsWorld(const std::string& src) : World("javascript", src) {}
};
bool HasAll(const std::vector<std::string>& v, std::initializer_list<const char*> names) {
    for (const char* n : names)
        if (std::find(v.begin(), v.end(), n) == v.end()) {
            std::cerr << "  missing " << n << "\n";
            return false;
        }
    return true;
}
bool HasWord(const std::vector<std::string>& v, const char* x) { return std::find(v.begin(), v.end(), x) != v.end(); }
} // namespace

int main() {
    RUN_SUITE("js_script");
    RunAll("javascript", "lua");

    // The JavaScript library keeps its meaning next to the engine API.
    {
        JsWorld w("var ok = Math.floor(2.5) === 2 && JSON.stringify([1]) === '[1]' && typeof Object.keys === 'function' && [3, 1].sort().join() === '1,3';");
        CHECK(w.loaded);
        CHECK(w.Bool("ok"));
    }

    // Inspector overrides replace the script's defaults; an exported object works like a class.
    {
        Scene scene("S");
        GameObject* g = scene.CreateGameObject("Box");
        auto* sc = g->AddComponent<ScriptComponent>("javascript");
        sc->fields["speed"] = "10";
        CHECK(sc->LoadSource("export default { speed: 2, onUpdate(dt) { Okay.Transform.moveBy(new Vector3(this.speed * dt, 0, 0)); } };"));
        scene.Start();
        for (int i = 0; i < 30; ++i) scene.Update(kDt);
        CHECK_NEAR(g->transform->Position().x, 5.0f, 0.02f);
        CHECK(sc->VM()->GetGlobal("speed").AsFloat() == 10.0f);
    }

    // An endless loop in a hook stops (budget), and the next frame runs again; try/catch can not swallow the stop.
    {
        ClearLog();
        Scene scene("B");
        auto* sc = scene.CreateGameObject("P")->AddComponent<ScriptComponent>("javascript");
        CHECK(sc->LoadSource("export default class L {\n  frames = 0;\n  onUpdate(dt) {\n    this.frames++;\n"
                             "    if (this.frames === 1) { for (;;) { try { while (true) {} } catch (e) {} } }\n  }\n}\n"));
        static_cast<JavaScriptVM*>(sc->VM())->SetBudget(200000);
        scene.Start();
        for (int i = 0; i < 3; ++i) scene.Update(kDt);
        CHECK(Has(g_errs, "instruction budget"));
        CHECK(sc->VM()->GetGlobal("frames").AsFloat() == 3.0f);
    }

    // Scripts without an export: global functions are the hooks, top-level variables the settings.
    {
        JsWorld w("var count = 0;\nlet label = 'x';\nfunction onStart() { count = 100; }\nfunction onUpdate(dt) { count++; }\n");
        CHECK(w.loaded);
        w.Frames(5);
        CHECK(w.Num("count") == 105.0f);
        CHECK(w.sc->VM()->GlobalNames() == (std::vector<std::string>{"count", "label"}));
    }

    // Syntax errors: Load fails with the line; ValidateAll reports line and column, and the other engine's names.
    {
        JsWorld w("export default class M {\n  onUpdate(dt) {\n    x = = 1;\n  }\n}\n");
        CHECK(!w.loaded);
        CHECK(w.error.find("line 3") != std::string::npos);
        JavaScriptVM vm;
        std::vector<ScriptDiagnostic> d = vm.ValidateAll("let a = 1;\nlet b = = 2;\n");
        CHECK(d.size() == 1);
        if (!d.empty()) { CHECK(d[0].line == 2); CHECK(d[0].column == 9); CHECK(d[0].severity == 0); }
        CHECK(vm.ValidateAll("export default {};").empty());
        std::string e;
        CHECK(!vm.Validate("if (", &e));
        CHECK(e.rfind("line 1", 0) == 0);
        d = vm.ValidateAll("const t = Time.deltaTime;\n");
        CHECK(d.size() == 1 && d[0].severity == 0 && d[0].message.find("Okay.Time.delta") != std::string::npos);
    }

    // Generators and async functions inside a game script (a sequence over several frames).
    {
        JsWorld w(R"JS(
export default class C {
    stage = 0;
    done = false;
    onStart() {
        const self = this;
        this.co = (function* () { for (let i = 1; i <= 3; i++) { self.stage = i; yield; } })();
        (async () => { await null; this.done = true; })();
    }
    onUpdate(dt) { this.co.next(); }
}
)JS");
        CHECK(w.Bool("done"));   // the await finished in on_start's own job pass
        w.Frames(2);
        CHECK(w.Num("stage") == 2.0f);
        w.Frames(5);
        CHECK(w.Num("stage") == 3.0f);
    }

    // The scene round trip keeps the language and the script runs after loading.
    {
        std::string text;
        {
            Scene s("Save");
            GameObject* g = s.CreateGameObject("Spinner");
            g->AddComponent<ScriptComponent>("javascript")->LoadSource(
                "export default class R { onUpdate(dt) { Okay.Transform.turnBy(new Vector3(0, 90 * dt, 0)); } }");
            text = SceneSerializer::Serialize(s);
        }
        Scene loaded("L");
        std::string err;
        CHECK(SceneSerializer::Deserialize(loaded, text, &err));
        GameObject* g = loaded.Find("Spinner");
        CHECK(g != nullptr);
        if (g) {
            auto* sc = g->GetComponent<ScriptComponent>();
            CHECK(sc && sc->Language() == "javascript" && sc->VM() != nullptr);
            loaded.Start();
            for (int i = 0; i < 30; ++i) loaded.Update(kDt);
            CHECK(std::fabs(g->transform->Rotation().ToEuler().y) > 10.0f);
        }
    }

    // Editor support: the starter script, lint warnings, completion and hover, Inspector settings.
    {
        const std::string starter = StarterScriptSource("javascript");
        CHECK(starter.find("onUpdate(dt) {") != std::string::npos);
        JavaScriptVM vm;
        CHECK(vm.ValidateAll(starter).empty());
        std::vector<ScriptDiagnostic> lint = JavaScriptVM::Lint(
            "export default class M {\n  onUpdte(dt) {\n    Okay.Transform.moveBye(new Vector3(1, 0, 0));\n    const s = \"Okay.Nope\"; // Okay.Nope\n  }\n}\n");
        CHECK(lint.size() == 2);
        if (lint.size() == 2) {
            CHECK(lint[0].line == 2 && lint[0].severity == 1 && lint[0].message.find("Did you mean onUpdate?") != std::string::npos);
            CHECK(lint[1].line == 3 && lint[1].column == 20);
            CHECK(lint[1].message.find("did you mean 'Okay.Transform.moveBy'") != std::string::npos);
        }
        CHECK(JavaScriptVM::Lint("function onUpdate(dt) {}\nconst v = new Vector3(1, 2, 3);\nOkay.log(v);").empty());
        CHECK(HasAll(JavaScriptVM::CompletionMembers("Okay"), {"Transform", "log", "Physics"}));
        CHECK(HasAll(JavaScriptVM::CompletionMembers("Okay.Transform"), {"moveBy", "position"}));
        CHECK(HasAll(JavaScriptVM::CompletionMembers("Math"), {"floor", "PI"}));
        CHECK(JavaScriptVM::CompletionMembers("nothingKnown").empty());
        CHECK(JavaScriptVM::CompletionDoc("Okay.Transform.moveBy").rfind("Okay.Transform.moveBy(offset", 0) == 0);
        CHECK(JavaScriptVM::CompletionDoc("class").rfind("JavaScript keyword", 0) == 0);
        CHECK(JavaScriptVM::CompletionDoc("onUpdate").find("every frame") != std::string::npos);
        CHECK(JavaScriptVM::CompletionDoc("nothingHere").empty());
        for (const char* ext : {".js", "JS", ".mjs"}) CHECK(std::string(ScriptLanguageForExtension(ext)) == "javascript");
        const std::vector<std::string> words = JavaScriptVM::CompletionNames();
        CHECK(HasAll(words, {"function", "Okay.Input.keyHeld", "onUpdate", "Math.floor"}));
        CHECK(!HasWord(words, "Input.GetKey") && !HasWord(words, "Update") && !HasWord(words, "GetComponent"));
        const std::vector<JavaScriptVM::Setting> settings = JavaScriptVM::Settings(
            "export default class P {\n  speed = 5;\n  name = 'ship';\n  alive = true;\n  offset = new Vector3(1, 2.5, 0);\n"
            "  onHit = () => {};\n  onStart() { console.log('not shown'); }\n}\nconsole.log('not shown either');\n");
        const JavaScriptVM::Setting wantSettings[] = {
            {"speed", "number", "5"}, {"name", "string", "\"ship\""}, {"alive", "boolean", "true"}, {"offset", "Vector3", "Vector3(1, 2.5, 0)"}};
        CHECK(settings.size() == 4);
        for (std::size_t i = 0; i < settings.size() && i < 4; ++i)
            CHECK(settings[i].name == wantSettings[i].name && settings[i].type == wantSettings[i].type &&
                  settings[i].defaultText == wantSettings[i].defaultText);
        CHECK(!Has(g_logs, "not shown"));
        CHECK(JavaScriptVM::Settings("this is not javascript").empty());
        CHECK(HasAll(AvailableScriptLanguages(), {"javascript", "lua"}));
    }

    // 14. Format Document for JavaScript: re-indent by brackets; strings, comments and template text are not brackets.
    {
        const std::string messy =
            "export default class M {\n"
            "onUpdate(dt) {\n"
            "if (dt > 0) {\n"
            "console.log(\"} { (\"); // }\n"
            "} else {\n"
            "const t = `\n"
            "  keep {\n"
            "`;\n"
            "}\n"
            "foo(() => {\n"
            "x = [\n"
            "1,\n"
            "];\n"
            "});\n"
            "}\n"
            "}";
        const std::string want =
            "export default class M {\n"
            "    onUpdate(dt) {\n"
            "        if (dt > 0) {\n"
            "            console.log(\"} { (\"); // }\n"
            "        } else {\n"
            "            const t = `\n"
            "  keep {\n"
            "`;\n"
            "        }\n"
            "        foo(() => {\n"
            "            x = [\n"
            "                1,\n"
            "            ];\n"
            "        });\n"
            "    }\n"
            "}";
        const std::string got = JavaScriptVM::Format(messy);
        if (got != want) std::cerr << "--- formatted:\n" << got << "\n---\n";
        CHECK(got == want);
        CHECK(JavaScriptVM::Format(want) == want);
    }

    // The sandbox: no file, network, process or module access, no compiling code from strings.
    {
        JsWorld w("var open = ['require', 'process', 'fetch', 'XMLHttpRequest', 'WebSocket', 'importScripts', 'Deno', 'Bun', 'module', 'exports']\n"
                  "  .filter(n => typeof globalThis[n] !== 'undefined').length;\n"
                  "var noEval = false; try { eval('1'); } catch (e) { noEval = e instanceof EvalError; }\n"
                  "var noFn = false; try { Function('return 1'); } catch (e) { noFn = e instanceof EvalError; }\n"
                  "var noCtor = false; try { (() => {}).constructor('return 1'); } catch (e) { noCtor = e instanceof EvalError; }");
        CHECK(w.loaded);
        CHECK(w.Num("open") == 0.0f);
        CHECK(w.Bool("noEval") && w.Bool("noFn") && w.Bool("noCtor"));
    }

    // The Okay objects are read-only and report a misspelled name; objects are references with identity.
    {
        JsWorld w("var e1 = '', e2 = '', same = false, text = '';\nfunction onStart() {\n"
                  "  try { Okay.Transform.moveBy = null; } catch (e) { e1 = String(e); }\n"
                  "  try { Okay.Objects.self().name; } catch (e) { e2 = String(e); }\n"
                  "  same = Okay.Objects.self() === Okay.Objects.find('Player');\n"
                  "  text = String(Okay.Objects.self());\n}\n");
        CHECK(w.loaded);
        CHECK(w.Text("e1").find("can't be changed") != std::string::npos);
        CHECK(w.Text("e2").find("Okay.Objects.name(obj)") != std::string::npos);
        CHECK(w.Bool("same"));
        CHECK(w.Text("text") == "object 'Player'");
    }

    // A hit hook gets the other object; a class with inheritance works.
    {
        JsWorld w(R"JS(
class Base { describe(o) { return "base " + Okay.Objects.name(o); } }
export default class Kid extends Base {
    msg = "";
    onHitBegin(other) { this.msg = this.describe(other) + " " + Okay.Physics.contactPoint().x; }
}
)JS");
        CHECK(w.loaded);
        GameObject* wall = w.scene.CreateGameObject("Wall");
        okayapi::SetContact(Vec3{1, 0, 0}, Vec3{0, 1, 0}, 2.0f);   // what ScriptComponent::SetContact does before the hook
        w.sc->VM()->CallEventWith("on_collision_enter", vs::VsValue::Object(wall->InstanceId()));
        CHECK(w.Text("msg") == "base Wall 1");
    }

    // A script that keeps making garbage every frame stays within its memory (the collector runs).
    {
        JsWorld w("export default { onUpdate(dt) { let a = []; for (let i = 0; i < 2000; i++) a.push({i, s: 'x' + i}); this.n = a.length; } };");
        static_cast<JavaScriptVM*>(w.sc->VM())->SetMemoryLimit(16u << 20);
        CHECK(w.loaded);
        ClearLog();
        w.Frames(60);
        CHECK(!Has(g_errs, "memory"));
        CHECK(w.Num("n") == 2000.0f);
    }

    TEST_MAIN_RESULT();
}
