#pragma once
// Shared helpers for the Visual Script test programs (OkayBuilder Stage 2: they were copied into test_vs_runtime, test_vs_templates
// and test_vs_recipes). Engine only: an object with a visual script, held keys, a few scene updates. For the state a run leaves
// behind, see okay::testing::ResetProcessState (okay/Testing/PlayTest.hpp). Written for this project.
#include "test_framework.hpp"
#include "okay/Components/VisualScriptComponent.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Scene/Scene.hpp"
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <string>
#include <vector>

namespace okaytest {

/// A new object `name` in `s` running the visual script `text`. `prepare` adds parts first (a mesh, colliders). With `mustLoad`
/// the test fails when the graph does not load. A load problem is printed with `label` (else the object's name).
inline okay::VisualScriptComponent* AttachVs(okay::Scene& s, const char* name, const std::string& text,
                                             const std::function<void(okay::GameObject*)>& prepare = {}, bool mustLoad = false,
                                             const char* label = nullptr) {
    okay::GameObject* go = s.CreateGameObject(name);
    if (prepare) prepare(go);
    auto* vc = go->AddComponent<okay::VisualScriptComponent>();
    std::string err;
    const bool ok = vc->LoadFromText(text, &err);
    if (mustLoad) CHECK(ok);
    if (!ok || !err.empty()) std::printf("  %s: load: %s\n", label ? label : name, err.c_str());
    return vc;
}
/// The same, with the graph read from a file.
inline okay::VisualScriptComponent* AttachVsFile(okay::Scene& s, const char* name, const std::string& path) {
    okay::GameObject* go = s.CreateGameObject(name);
    auto* vc = go->AddComponent<okay::VisualScriptComponent>();
    std::string err;
    if (!vc->LoadFromFile(path, &err)) std::printf("  load file %s: %s\n", path.c_str(), err.c_str());
    return vc;
}
/// Hold exactly these keys for the next frame.
inline void Keys(std::initializer_list<char> down) { okay::Input::FeedKeys(std::vector<char>(down)); }
/// `n` scene updates of `dt` seconds.
inline void Updates(okay::Scene& s, int n, float dt) { for (int i = 0; i < n; ++i) s.Update(dt); }

} // namespace okaytest
