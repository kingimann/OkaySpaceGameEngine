// Shared by the typed-script tests (okayscript_next_csharp, csharp_script): diagnostics helpers and a one-object
// scene that runs a script. Header-only, test code.
#pragma once
#include <Okay.hpp>
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace typedtest {

inline bool Has(const std::vector<okay::ScriptDiagnostic>& d, int sev, const std::string& text, int line = -1, int col = -1) {
    return std::any_of(d.begin(), d.end(), [&](const okay::ScriptDiagnostic& x) {
        return x.severity == sev && x.message.find(text) != std::string::npos && (line < 0 || x.line == line) &&
               (col < 0 || x.column == col);
    });
}
inline int Count(const std::vector<okay::ScriptDiagnostic>& d, int sev) {
    return (int)std::count_if(d.begin(), d.end(), [&](const okay::ScriptDiagnostic& x) { return x.severity == sev; });
}
inline void Dump(const std::vector<okay::ScriptDiagnostic>& d) {
    for (auto& x : d) std::printf("    %s %d:%d: %s\n", x.severity ? "warning" : "error", x.line, x.column, x.message.c_str());
}
inline bool AnyHas(const std::vector<std::string>& lines, const std::string& s) {
    return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return l.find(s) != std::string::npos; });
}

// A scene with one object, "Player", running `src` in `language`; Frames(n) plays n frames of `dt`.
struct World {
    okay::Scene scene{"W"};
    okay::GameObject* player = nullptr;
    okay::ScriptComponent* sc = nullptr;
    bool loaded = false;
    std::string error;
    float dt = 1.0f / 60.0f;
    World(const std::string& src, const char* language) {
        player = scene.CreateGameObject("Player");
        sc = player->AddComponent<okay::ScriptComponent>(language);
        loaded = sc->LoadSource(src, &error);
        if (!loaded) std::printf("    load failed: %s\n", error.c_str());
        scene.Start();
    }
    void Frames(int n) { for (int i = 0; i < n; ++i) scene.Update(dt); }
    float F(const char* n) { return sc->VM()->GetGlobal(n).AsFloat(); }
    std::string S(const char* n) { return sc->VM()->GetGlobal(n).AsString(); }
    bool B(const char* n) { return sc->VM()->GetGlobal(n).AsBool(); }
};

} // namespace typedtest
