#pragma once
// Deliver the device's events (okay/Core/DeviceStatus.hpp) to a scene's running scripts. Written for this engine.
#include "okay/Core/DeviceStatus.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/GameObject.hpp"
#include <cstddef>
#include <vector>

namespace okay {

/// Call `fn(GameObject*)` for every live object of `scene` whose scripts run (ScriptsRun), by index, so a handler may
/// create objects while it runs. The scene-wide event fan-out shared by the device events and SequencePlayer's cues.
template <class Fn>
void ForEachScriptedObject(Scene& scene, Fn&& fn) {
    const auto& objs = scene.Objects();
    for (std::size_t i = 0; i < objs.size(); ++i) {
        GameObject* go = objs[i].get();
        if (!go || go->IsDestroyed() || !ScriptsRun(go)) continue;
        fn(go);
    }
}

/// Call each event's handler on every running script of `scene`: OkayScript and the typed languages get
/// on_application_pause(paused: bool), on_low_memory(), on_device_button(name: string); visual scripts get the
/// PascalCase event (OnApplicationPause, OnLowMemory, OnDeviceButton) with the argument as Event Value. Returns how many
/// handlers were called.
int DispatchDeviceEvents(Scene& scene, const std::vector<device::Event>& events);

/// "on_application_pause" -> "OnApplicationPause".
std::string DeviceEventPascalName(const std::string& name);

} // namespace okay
