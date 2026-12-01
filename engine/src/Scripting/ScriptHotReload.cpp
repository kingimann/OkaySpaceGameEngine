// Script hot reload (okay/Scripting/ScriptHotReload.hpp). Written for this project.
#include "okay/Scripting/ScriptHotReload.hpp"
#include "okay/Components/ScriptComponent.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scripting/ScriptDebug.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>

namespace okay {
namespace hotreload {

namespace {
struct State {
    bool watching = false;
    bool envChecked = false;
    float interval = 0.5f;
    std::map<std::string, StateCarrier> carriers;
    std::vector<ReloadEvent> history;
};
State& S() {
    static State s;
    return s;
}
} // namespace

std::function<void(const ReloadEvent&)> onReload;

const char* ValueKind(const vs::VsValue& v) {
    if (v.IsNumber()) return "number";
    if (v.IsString()) return "text";
    if (v.IsBool()) return "bool";
    if (v.IsVec3()) return "vector";
    if (v.IsColor()) return "color";
    if (v.IsArray()) return "list";
    if (v.IsMap()) return "map";
    if (v.IsObject()) return "object";
    return "null";
}

void CarryGlobals(IScriptVM& from, IScriptVM& to, HotReloadResult& r) {
    std::vector<std::string> oldNames = from.GlobalNames(), newNames = to.GlobalNames();
    std::sort(oldNames.begin(), oldNames.end());
    std::sort(newNames.begin(), newNames.end());
    for (const std::string& n : oldNames) {
        if (!std::binary_search(newNames.begin(), newNames.end(), n)) { r.dropped.push_back(n); continue; }
        const vs::VsValue was = from.GetGlobal(n), now = to.GetGlobal(n);
        const char* a = ValueKind(was);
        const char* b = ValueKind(now);
        const bool callable = was.IsMap() && was.AsMap() && (was.AsMap()->count("__lambda") || was.AsMap()->count("__fn"));
        if (callable) continue;   // a function value belongs to the old program: the new one's stays
        if (std::strcmp(a, b) != 0 && std::strcmp(a, "null") != 0 && std::strcmp(b, "null") != 0) { r.dropped.push_back(n); continue; }
        to.SetGlobal(n, was);
        r.kept.push_back(n);
    }
    for (const std::string& n : newNames)
        if (!std::binary_search(oldNames.begin(), oldNames.end(), n)) r.added.push_back(n);
}

void RegisterStateCarrier(const std::string& language, StateCarrier carrier) { S().carriers[language] = std::move(carrier); }

const StateCarrier& CarrierFor(const std::string& language) {
    static const StateCarrier kDefault = CarryGlobals;
    const auto& c = S().carriers;
    auto it = c.find(language);
    if (it == c.end() && language == "cs") it = c.find("csharp");
    return it != c.end() && it->second ? it->second : kDefault;
}

void SetWatching(bool on) { S().watching = on; S().envChecked = true; }
bool Watching() {
    State& s = S();
    if (!s.envChecked) {   // an exported game can opt in for a modding or live-tuning session
        s.envChecked = true;
        if (const char* e = std::getenv("OKAY_SCRIPT_HOT_RELOAD")) s.watching = e[0] == '1';
    }
    return s.watching;
}
void SetInterval(float seconds) { S().interval = seconds > 0.01f ? seconds : 0.01f; }
float Interval() { return S().interval; }

bool FileChanged(const std::string& path, float dt, float& timer, long long& stamp) {
    if (path.empty() || !Watching()) return false;
    timer += dt > 0.0f ? dt : 0.0f;
    if (timer < Interval()) return false;
    timer = 0.0f;
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(std::filesystem::u8path(path), ec);
    if (ec) return false;
    const long long now = (long long)t.time_since_epoch().count();
    if (stamp == kNoFileTime) { stamp = now; return false; }
    if (now == stamp) return false;
    stamp = now;   // a broken save is tried once, not every half second
    return true;
}

std::vector<HotReloadResult> ReloadFile(Scene& scene, const std::string& path, const std::string& text) {
    std::vector<HotReloadResult> out;
    for (const auto& up : scene.Objects()) {
        if (!up) continue;
        for (ScriptComponent* sc : up->GetComponents<ScriptComponent>()) {
            if (!sc || !sc->VM() || !scriptdbg::SameScriptFile(sc->DebugFile(), path)) continue;
            HotReloadResult r;
            sc->HotSwap(text, &r);
            out.push_back(std::move(r));
        }
    }
    return out;
}

const std::vector<ReloadEvent>& History() { return S().history; }
void ClearHistory() { S().history.clear(); }

void Note(const ReloadEvent& ev) {
    auto& h = S().history;
    h.push_back(ev);
    if (h.size() > 64) h.erase(h.begin());
    if (onReload) onReload(ev);
}

} // namespace hotreload
} // namespace okay
