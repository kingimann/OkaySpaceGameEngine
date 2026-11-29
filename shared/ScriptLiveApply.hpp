#pragma once
// Script live sync, the part that touches the scene: a script or graph file was saved by another program, so every object that
// runs it loads it again (shared/ScriptLiveSync.hpp decides when). The new text is checked first; when it does not compile or
// parse, nothing is replaced, so the last working version keeps running. Written for this project (our own code).
#include "ScriptLiveSync.hpp"
#include "okay/Components/ScriptComponent.hpp"
#include "okay/Components/VisualScriptComponent.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scripting/ScriptVM.hpp"
#include "okay/VisualScript/NodeGraph.hpp"

#include <algorithm>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace okay::livesync {

struct ApplyResult {
    int objects = 0;          ///< components that now run the new text (or already did)
    int unchanged = 0;        ///< of those, ones that already had exactly this text (an own save): nothing was loaded again
    bool ok = true;
    std::string error;        ///< the first line the check complained about ("" when ok)
};

inline bool ReadAll(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::stringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}
inline std::string WithoutCr(std::string s) { s.erase(std::remove(s.begin(), s.end(), '\r'), s.end()); return s; }

/// Every file a Script or Visual Script component of the scene uses, for the watch list.
inline void CollectUsedFiles(const Scene& scene, std::vector<std::string>& out) {
    for (const auto& up : scene.Objects()) {
        if (!up) continue;
        for (auto* sc : up->GetComponents<ScriptComponent>()) if (!sc->Path().empty()) out.push_back(sc->Path());
        for (auto* vc : up->GetComponents<VisualScriptComponent>()) if (!vc->Path().empty()) out.push_back(vc->Path());
    }
}

/// Load a script file again in every Script component that uses it. It is checked first with the language's own loader.
inline ApplyResult ReloadScriptFile(Scene& scene, const std::string& path) {
    ApplyResult r;
    std::string text;
    if (!ReadAll(path, text)) { r.ok = false; r.error = "the file could not be read"; return r; }
    std::vector<ScriptComponent*> users;
    for (const auto& up : scene.Objects()) {
        if (!up) continue;
        for (auto* sc : up->GetComponents<ScriptComponent>()) if (SamePath(sc->Path(), path)) users.push_back(sc);
    }
    std::vector<std::string> checked;   // languages already checked
    for (ScriptComponent* sc : users) {
        if (WithoutCr(sc->Source()) == WithoutCr(text)) continue;
        if (std::find(checked.begin(), checked.end(), sc->Language()) != checked.end()) continue;
        checked.push_back(sc->Language());
        std::unique_ptr<IScriptVM> probe = CreateScriptVM(sc->Language());
        std::string err;
        if (!probe) { r.ok = false; r.error = "its language is not available in this build"; return r; }
        if (!probe->Load(text, &err)) { r.ok = false; r.error = err.empty() ? std::string("it does not compile") : err; return r; }
    }
    for (ScriptComponent* sc : users) {
        ++r.objects;
        if (WithoutCr(sc->Source()) == WithoutCr(text)) { ++r.unchanged; continue; }
        std::string err;
        if (!sc->LoadFile(sc->Path(), &err)) { r.ok = false; if (r.error.empty()) r.error = err; }   // (checked above: not expected)
    }
    return r;
}

/// The same for a graph file and every Visual Script component that runs it (also while playing: the graph is swapped in once
/// its running flow has finished, and its variables and timers stay).
inline ApplyResult ReloadGraphFile(Scene& scene, const std::string& path) {
    ApplyResult r;
    std::string text;
    if (!ReadAll(path, text)) { r.ok = false; r.error = "the file could not be read"; return r; }
    std::string err;
    if (!vs::NodeGraph::Parse(text, &err, path)) { r.ok = false; r.error = err.empty() ? std::string("it does not parse") : err; return r; }
    for (const auto& up : scene.Objects()) {
        if (!up) continue;
        for (auto* vc : up->GetComponents<VisualScriptComponent>()) {
            if (!SamePath(vc->Path(), path)) continue;
            ++r.objects;
            if (WithoutCr(vc->Source()) == WithoutCr(text)) { ++r.unchanged; continue; }
            std::string e;
            if (!vc->LoadFromText(text, &e)) { r.ok = false; if (r.error.empty()) r.error = e; }
        }
    }
    return r;
}

} // namespace okay::livesync
