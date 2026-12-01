#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Testing/SceneValidator.hpp"
#include <algorithm>
#include <string>
#include <vector>

using namespace okay;
using namespace okay::testing;

// The optional third-party Lua and Mono C# backends were removed. Both languages run again on
// our own interpreters: Lua on okay::lua, C# ("csharp", and "cs" from old scenes) on the typed
// pipeline reading C# (CSharpScriptVM). An old scene naming either loads; a C# script our
// interpreter can run runs, and one it can't says why with a line number (not silently).
int main() {
    RUN_SUITE("script_removed_langs");

    const std::vector<std::string> langs = AvailableScriptLanguages();
    auto has = [&](const char* l) { return std::find(langs.begin(), langs.end(), l) != langs.end(); };
    CHECK(has("okayscript"));
    CHECK(has("lua"));
    CHECK(has("csharp") && !has("cs"));   // "cs" is an alias that old scenes use, not a separate language
    CHECK(CreateScriptVM("lua") != nullptr);
    CHECK(RemovedScriptLanguageMessage("lua").empty());
    for (const char* lang : {"csharp", "cs"}) {
        auto vm = CreateScriptVM(lang);
        CHECK(vm != nullptr && std::string(vm->Language()) == "csharp");
        CHECK(RemovedScriptLanguageMessage(lang).empty());
    }
    CHECK(RemovedScriptLanguageMessage("okayscript").empty());
    CHECK(RemovedScriptLanguageMessage("nonsense").empty());

    std::vector<std::string> logged;
    Log::sink = [&](Log::Level l, const std::string& m) { if (l >= Log::Level::Error) logged.push_back(m); };

    // Build a scene as an old version would have saved it: a Lua script, a C# script written for the old
    // backend (no Script base: ours can't run it) and a C# script (OkayEngine API) under the old "cs" name.
    std::string text;
    const std::string goodCs = "using Okay;\npublic class Counter : Script {\n    public int ticks;\n    void OnUpdate(float dt) { ticks++; }\n}\n";
    {
        Scene scene("Old");
        GameObject* a = scene.CreateGameObject("LuaThing");
        a->AddComponent<ScriptComponent>("lua")->LoadSource("ticks = 0\nfunction on_update(dt) ticks = ticks + 1 end");
        GameObject* b = scene.CreateGameObject("CsThing");
        b->AddComponent<ScriptComponent>("csharp")->LoadSource("class Script { void Update(float dt) {} }");
        GameObject* c = scene.CreateGameObject("CsGood");
        c->AddComponent<ScriptComponent>("cs")->LoadSource(goodCs);
        text = SceneSerializer::Serialize(scene);
    }
    CHECK(text.find("\"lua\"") != std::string::npos);
    logged.clear();

    // Load it back: no crash, the scripts stay on their objects with their text.
    Scene loaded("Loaded");
    std::string err;
    CHECK(SceneSerializer::Deserialize(loaded, text, &err));
    auto* la = loaded.Find("LuaThing") ? loaded.Find("LuaThing")->GetComponent<ScriptComponent>() : nullptr;
    auto* lb = loaded.Find("CsThing") ? loaded.Find("CsThing")->GetComponent<ScriptComponent>() : nullptr;
    CHECK(la != nullptr);
    CHECK(lb != nullptr);
    if (la) {   // Lua runs again: the old script loads without an error
        CHECK(la->Language() == "lua");
        CHECK(la->Source() == "ticks = 0\nfunction on_update(dt) ticks = ticks + 1 end");
        std::string e;
        CHECK(la->LoadSource(la->Source(), &e));
        CHECK(e.empty());
        CHECK(la->VM() != nullptr);
    }
    if (lb) {   // the old-backend script: kept, and the reason it can't run, with its line
        CHECK(lb->Language() == "csharp");
        CHECK(lb->Source() == "class Script { void Update(float dt) {} }");
        std::string e;
        CHECK(!lb->LoadSource(lb->Source(), &e));
        // the other engine's hook name is what is wrong on that line (OkayEngine API: OnUpdate)
        CHECK(e.find("line 1") != std::string::npos && e.find("'Update' is not part of the OkayEngine API") != std::string::npos);
    }
    auto* lc = loaded.Find("CsGood") ? loaded.Find("CsGood")->GetComponent<ScriptComponent>() : nullptr;
    CHECK(lc != nullptr && lc->Language() == "cs" && lc->VM() != nullptr);

    // Running the scene runs the Lua script and the C# script; the old-backend one does nothing and does not crash.
    loaded.Start();
    for (int i = 0; i < 5; ++i) loaded.Update(1.0f / 60.0f);
    if (la && la->VM()) CHECK(la->VM()->GetGlobal("ticks").AsFloat() == 5.0f);
    if (lc && lc->VM()) CHECK(lc->VM()->GetGlobal("ticks").AsFloat() == 5.0f);

    // The scene validator names the problem clearly: the old-backend script does not compile, and says why.
    ValidationReport rep = SceneValidator::Validate(loaded);
    CHECK(rep.CountCode("script.backend") == 0);
    CHECK(rep.CountCode("script.compile") == 1);
    bool clear = false;
    for (const auto& i : rep.issues)
        if (i.code == "script.compile" && i.message.find("is not part of the OkayEngine API") != std::string::npos) clear = true;
    CHECK(clear);

    TEST_MAIN_RESULT();
}
