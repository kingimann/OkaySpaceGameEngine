#pragma once
// Deliver the device's events (okay/Core/DeviceStatus.hpp) to a scene's running scripts. Written for this engine.
#include "okay/Core/DeviceStatus.hpp"
#include <vector>

namespace okay {

class Scene;

/// Call each event's handler on every running script of `scene`: OkayScript and the typed languages get
/// on_application_pause(paused: bool), on_low_memory(), on_device_button(name: string); visual scripts get the
/// PascalCase event (OnApplicationPause, OnLowMemory, OnDeviceButton) with the argument as Event Value. Returns how many
/// handlers were called.
int DispatchDeviceEvents(Scene& scene, const std::vector<device::Event>& events);

/// "on_application_pause" -> "OnApplicationPause".
std::string DeviceEventPascalName(const std::string& name);

} // namespace okay
