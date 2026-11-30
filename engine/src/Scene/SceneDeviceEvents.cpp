// The device's events to a scene's scripts (okay/Scene/SceneDeviceEvents.hpp). Written for this engine, in the way
// SceneLocalization.cpp tells scripts about a language change.
#include "okay/Scene/SceneDeviceEvents.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Components/ScriptComponent.hpp"
#include "okay/Components/VisualScriptComponent.hpp"

#include <cctype>

namespace okay {

std::string DeviceEventPascalName(const std::string& name) {
    std::string out;
    bool up = true;
    for (char c : name) {
        if (c == '_') { up = true; continue; }
        out += up ? (char)std::toupper((unsigned char)c) : c;
        up = false;
    }
    return out;
}

int DispatchDeviceEvents(Scene& scene, const std::vector<device::Event>& events) {
    int calls = 0;
    for (const device::Event& e : events) {
        vs::VsValue arg = e.arg == "true" ? vs::VsValue(true) : e.arg == "false" ? vs::VsValue(false) : vs::VsValue(e.arg);
        std::vector<vs::VsValue> args;
        if (!e.arg.empty()) args.push_back(arg);
        const std::string pascal = DeviceEventPascalName(e.name);
        const auto& objs = scene.Objects();
        for (std::size_t i = 0; i < objs.size(); ++i) {   // by index: a handler may create objects
            GameObject* go = objs[i].get();
            if (!go || go->IsDestroyed() || !ScriptsRun(go)) continue;
            for (auto* sc : go->GetComponents<ScriptComponent>())
                if (sc->VM()) { sc->VM()->CallEventArgs(e.name, args); ++calls; }
            for (auto* vc : go->GetComponents<VisualScriptComponent>()) { vc->RaiseEvent(pascal.c_str(), nullptr, e.arg, arg); ++calls; }
        }
    }
    return calls;
}

} // namespace okay
