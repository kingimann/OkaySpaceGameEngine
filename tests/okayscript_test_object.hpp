#pragma once
// One object with an OkayScript script in its own scene, for tests that run a few lines of script: the scene is
// started when the script has loaded, and a parse error is printed.
#include <Okay.hpp>
#include <cstdio>
#include <string>

struct OkayScriptTestObject {
    okay::Scene scene{"S"};
    okay::ScriptComponent* sc = nullptr;
    bool ok = false;
    explicit OkayScriptTestObject(const std::string& body) {
        sc = scene.CreateGameObject("Hero")->AddComponent<okay::ScriptComponent>();
        std::string e;
        ok = sc->LoadSource(body, &e);
        if (!ok) std::printf("  parse error: %s\n", e.c_str());
        scene.Start();
    }
    float F(const char* n) { return sc->VM()->GetGlobal(n).AsFloat(); }
    bool B(const char* n) { return sc->VM()->GetGlobal(n).AsBool(); }
};
