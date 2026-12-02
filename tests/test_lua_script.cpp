#include "okay_api_script_cases.hpp"   // the OkayEngine API cases shared with test_js_script.cpp
#include "okay/Lua/LuaScriptVM.hpp"
#include "okay/Scripting/StarterScripts.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace okay;
using namespace okayapitest;

// Lua game scripts on our own interpreter, on the OkayEngine script API (docs/scripting/okay_api.md): every area changes
// real engine state over real frames (okay_api_script_cases.hpp), messages, stores and calls cross to JavaScript and
// back, the other engine's names are refused with their line and column, plus what is Lua's own: table and global
// scripts, Inspector overrides, the budget, syntax errors, coroutines, the scene round trip, the editor's help, Format
// and the sandbox.

namespace {
struct LuaWorld : World {
    explicit LuaWorld(const std::string& src) : World("lua", src) {}
};
bool HasWord(const std::vector<std::string>& v, const char* x) { return std::find(v.begin(), v.end(), x) != v.end(); }
} // namespace

int main() {
    RUN_SUITE("lua_script");
    RunAll("lua", "javascript");

    // Lua's own library tables keep their Lua meaning next to the engine API.
    {
        LuaWorld w("ok = string.format('%d-%s', 7, string.upper('x')) == '7-X' and math.floor(2.5) == 2 and type(table.concat) == 'function'");
        CHECK(w.loaded);
        CHECK(w.Bool("ok"));
        CHECK(LuaScriptVM::CompletionDoc("string.Format").empty());
    }

    // Inspector overrides (component fields) replace the script's defaults.
    {
        Scene scene("S");
        GameObject* g = scene.CreateGameObject("Box");
        auto* sc = g->AddComponent<ScriptComponent>("lua");
        sc->fields["speed"] = "10";
        CHECK(sc->LoadSource("local M = { speed = 2 } function M:on_update(dt) Okay.Transform.move_by(Vector3(self.speed * dt, 0, 0)) end return M"));
        scene.Start();
        for (int i = 0; i < 30; ++i) scene.Update(kDt);
        CHECK_NEAR(g->transform->Position().x, 5.0f, 0.02f);
        CHECK(sc->VM()->GetGlobal("speed").AsFloat() == 10.0f);
    }

    // An endless loop in a hook stops (budget), and the next frame runs again.
    {
        ClearLog();
        Scene scene("B");
        auto* sc = scene.CreateGameObject("P")->AddComponent<ScriptComponent>("lua");
        CHECK(sc->LoadSource("local L = { frames = 0 }\nfunction L:on_update(dt)\n    self.frames = self.frames + 1\n"
                             "    if self.frames == 1 then while true do end end\nend\nreturn L\n"));
        static_cast<LuaScriptVM*>(sc->VM())->SetBudget(200000);
        scene.Start();
        for (int i = 0; i < 3; ++i) scene.Update(kDt);
        CHECK(Has(g_errs, "instruction budget"));
        CHECK(sc->VM()->GetGlobal("frames").AsFloat() == 3.0f);
    }

    // A script that returns nothing: its global functions are the hooks, its globals the settings.
    {
        LuaWorld w("count = 0\nfunction on_start() count = 100 end\nfunction on_update(dt) count = count + 1 end\n");
        CHECK(w.loaded);
        w.Frames(5);
        CHECK(w.Num("count") == 105.0f);
        CHECK(w.sc->VM()->GlobalNames() == (std::vector<std::string>{"count"}));
    }

    // Syntax errors: Load fails with the line; ValidateAll reports line and column, and the other engine's names.
    {
        LuaWorld w("local M = {}\nfunction M:on_update(dt)\n  x = = 1\nend\nreturn M\n");
        CHECK(!w.loaded);
        CHECK(w.error.find("line 3") != std::string::npos);
        LuaScriptVM vm;
        std::vector<ScriptDiagnostic> d = vm.ValidateAll("local a = 1\nlocal b = = 2\n");
        CHECK(d.size() == 1);
        if (!d.empty()) { CHECK(d[0].line == 2); CHECK(d[0].column == 11); CHECK(d[0].severity == 0); }
        CHECK(vm.ValidateAll("return {}").empty());
        std::string e;
        CHECK(!vm.Validate("if then", &e));
        CHECK(e.rfind("line 1", 0) == 0);
        d = vm.ValidateAll("local t = Time.deltaTime\n");
        CHECK(d.size() == 1 && d[0].severity == 0 && d[0].message.find("Okay.Time.delta") != std::string::npos);
        CHECK(!vm.Validate("local t = Time.deltaTime\n", &e) && e.find("Okay.Time.delta") != std::string::npos);
    }

    // Coroutines inside a game script (a sequence over several frames).
    {
        LuaWorld w(R"LUA(
local C = { stage = 0 }
function C:on_start()
    self.co = coroutine.create(function()
        for i = 1, 3 do self.stage = i coroutine.yield() end
    end)
end
function C:on_update(dt) if coroutine.status(self.co) ~= "dead" then coroutine.resume(self.co) end end
return C
)LUA");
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
            g->AddComponent<ScriptComponent>("lua")->LoadSource(
                "local R = {} function R:on_update(dt) Okay.Transform.turn_by(Vector3(0, 90 * dt, 0)) end return R");
            text = SceneSerializer::Serialize(s);
        }
        Scene loaded("L");
        std::string err;
        CHECK(SceneSerializer::Deserialize(loaded, text, &err));
        GameObject* g = loaded.Find("Spinner");
        CHECK(g != nullptr);
        if (g) {
            auto* sc = g->GetComponent<ScriptComponent>();
            CHECK(sc && sc->Language() == "lua" && sc->VM() != nullptr);
            loaded.Start();
            for (int i = 0; i < 30; ++i) loaded.Update(kDt);
            CHECK(std::fabs(g->transform->Rotation().ToEuler().y) > 10.0f);
        }
    }

    // Editor support: the starter script, lint warnings, completion and hover, Inspector settings.
    {
        const std::string starter = StarterScriptSource("lua");
        CHECK(starter.find("function Script:on_update(dt)") != std::string::npos);
        LuaScriptVM vm;
        CHECK(vm.ValidateAll(starter).empty());
        std::vector<ScriptDiagnostic> w = LuaScriptVM::Lint(
            "local M = {}\nfunction M:on_updte(dt)\n  Okay.Transform.move_bye(Vector3(1, 0, 0))\n  local s = \"Okay.Nope\" -- Okay.Nope\nend\nreturn M\n");
        CHECK(w.size() == 2);
        if (w.size() == 2) {
            CHECK(w[0].line == 2 && w[0].severity == 1 && w[0].message.find("Did you mean on_update?") != std::string::npos);
            CHECK(w[1].line == 3 && w[1].message.find("did you mean 'Okay.Transform.move_by'") != std::string::npos);
            CHECK(w[1].column == 18);
        }
        CHECK(LuaScriptVM::Lint("function on_update(dt) end\nlocal v = Vector3.new(1, 2, 3)\nOkay.log(v)").empty());
        std::vector<std::string> m = LuaScriptVM::CompletionMembers("Okay");
        CHECK(HasWord(m, "Transform") && HasWord(m, "log") && HasWord(m, "Physics"));
        m = LuaScriptVM::CompletionMembers("Okay.Transform");
        CHECK(HasWord(m, "move_by") && HasWord(m, "position"));
        m = LuaScriptVM::CompletionMembers("string");
        CHECK(HasWord(m, "format") && HasWord(m, "gsub"));
        CHECK(LuaScriptVM::CompletionMembers("nothingKnown").empty());
        CHECK(LuaScriptVM::CompletionDoc("Okay.Transform.move_by").find("Okay.Transform.move_by(offset: Vector3") == 0);
        CHECK(LuaScriptVM::CompletionDoc("move_by").find("Okay.Transform.move_by(") == 0);
        CHECK(LuaScriptVM::CompletionDoc("on_update").find("every frame") != std::string::npos);
        CHECK(LuaScriptVM::CompletionDoc("nothingHere").empty());
        std::vector<std::string> words = LuaScriptVM::CompletionNames();
        CHECK(HasWord(words, "function") && HasWord(words, "Okay.Input.key_held") && HasWord(words, "on_update"));
        CHECK(!HasWord(words, "Input.GetKey") && !HasWord(words, "Update") && !HasWord(words, "GetComponent"));
        std::vector<LuaScriptVM::Setting> st = LuaScriptVM::Settings(
            "local P = { speed = 5, name = 'ship', alive = true, offset = Vector3.new(1, 2.5, 0), on_hit = function() end }\n"
            "print('not shown')\nreturn P\n");
        CHECK(st.size() == 4);
        if (st.size() == 4) {
            CHECK(st[0].name == "speed" && st[0].type == "number" && st[0].defaultText == "5");
            CHECK(st[1].name == "name" && st[1].defaultText == "\"ship\"");
            CHECK(st[2].name == "alive" && st[2].defaultText == "true");
            CHECK(st[3].name == "offset" && st[3].defaultText == "Vector3(1, 2.5, 0)");
        }
        CHECK(!Has(g_logs, "not shown"));
        CHECK(LuaScriptVM::Settings("this is not lua").empty());
    }

    // 14. Format Document for Lua: re-indent by blocks; strings, comments and long strings are not blocks.
    {
        const std::string messy =
            "local M = {\n"
            "speed = 1,\n"
            "}\n"
            "function M:on_update(dt)\n"
            "if dt > 0 then\n"
            "print(\"end then do\") -- end\n"
            "elseif dt < 0 then\n"
            "x = 1\n"
            "else\n"
            "for i = 1, 3 do y = i end\n"
            "end\n"
            "foo(function()\n"
            "z = [[\n"
            "  keep\n"
            "]]\n"
            "end)\n"
            "end\n"
            "return M";
        const std::string want =
            "local M = {\n"
            "    speed = 1,\n"
            "}\n"
            "function M:on_update(dt)\n"
            "    if dt > 0 then\n"
            "        print(\"end then do\") -- end\n"
            "    elseif dt < 0 then\n"
            "        x = 1\n"
            "    else\n"
            "        for i = 1, 3 do y = i end\n"
            "    end\n"
            "    foo(function()\n"
            "        z = [[\n"
            "  keep\n"
            "]]\n"
            "    end)\n"
            "end\n"
            "return M";
        const std::string got = LuaScriptVM::Format(messy);
        if (got != want) std::cerr << "--- formatted:\n" << got << "\n---\n";
        CHECK(got == want);
        CHECK(LuaScriptVM::Format(want) == want);   // formatting twice changes nothing
        LuaScriptVM vm;
        CHECK(vm.ValidateAll(got).empty());
    }

    // The sandbox: game scripts have no file, process or module access; the debug library is traceback only.
    {
        LuaWorld w("names = {'io', 'require', 'dofile', 'loadfile', 'package'}\n"
                   "open = 0 for _, n in ipairs(names) do if _G[n] ~= nil then open = open + 1 end end\n"
                   "for k in pairs(debug) do if k ~= 'traceback' then open = open + 1 end end\n"
                   "for _, n in ipairs({'execute', 'exit', 'getenv', 'remove', 'rename', 'tmpname'}) do if os[n] ~= nil then open = open + 1 end end\n"
                   "safe = type(os.time()) == 'number' and type(os.clock()) == 'number'\n"
                   "bin = load('\\27Lua') == nil");
        CHECK(w.loaded);
        CHECK(w.Num("open") == 0.0f);
        CHECK(w.Bool("safe"));
        CHECK(w.Bool("bin"));
    }

    // The Okay tables are read-only; objects are references, not tables of fields.
    {
        ClearLog();
        LuaWorld w("local S = {}\nfunction S:on_start()\n"
                   "  ok1, e1 = pcall(function() Okay.Transform.move_by = nil end)\n"
                   "  ok2, e2 = pcall(function() return Okay.Objects.self().name end)\n"
                   "  same = Okay.Objects.self() == Okay.Objects.find('Player')\n"
                   "  text = tostring(Okay.Objects.self())\nend\nreturn S\n");
        CHECK(w.loaded);
        CHECK(!w.Bool("ok1") && w.Text("e1").find("can't be changed") != std::string::npos);
        CHECK(!w.Bool("ok2") && w.Text("e2").find("Okay.Objects.name(obj)") != std::string::npos);
        CHECK(w.Bool("same"));
        CHECK(w.Text("text") == "object 'Player'");
    }

    // The language comes from the file extension: .lua is Lua, the rest stays as before.
    CHECK(std::string(ScriptLanguageForExtension(".lua")) == "lua");
    CHECK(std::string(ScriptLanguageForExtension("LUA")) == "lua");
    CHECK(std::string(ScriptLanguageForExtension(".okay")) == "okayscript");
    CHECK(std::string(ScriptLanguageForExtension(".cs")) == "csharp");   // our own C# interpreter

    TEST_MAIN_RESULT();
}
