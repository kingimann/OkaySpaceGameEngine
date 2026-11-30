#pragma once
// What the phone or tablet the game runs on reports besides its screen and input: battery, the network connection, the
// location, the system language, the volume, the gyroscope, whether the app is paused (sent to the background, the screen
// locked, a call), and the system's events for the game (pause / resume, low memory, hardware buttons).
//
// Fed by the host: the editor's device simulator (editor/DeviceEmulator.cpp) today; a mobile runtime later. On a desktop
// nothing feeds it and every value says "unknown" (battery -1, connection "unknown", no location). Scripts read it through
// the shared script table (Scripting/ScriptApiCore.cpp: Device.*, Location.*, Input.gyroRate) and get the events as
// on_application_pause(paused), on_low_memory(), on_device_button(name) (okay/Scene/SceneDeviceEvents.hpp delivers them).
// Written for this engine; no outside code.
#include <string>
#include <vector>

namespace okay::device {

struct Status {
    bool fed = false;                   ///< a host (the simulator) fills these values
    float batteryLevel = -1.0f;         ///< 0..1; -1 = unknown (a desktop)
    bool charging = false;
    std::string connection = "unknown"; ///< "none", "cellular", "wifi" or "unknown"
    bool locationOn = false;            ///< the location service is on and has a fix
    double latitude = 0.0, longitude = 0.0;   ///< degrees (WGS 84)
    float locationAccuracyM = 0.0f;     ///< metres
    std::string systemLanguage;         ///< "en", "fr", "pt-BR"... ("" = unknown)
    float volume = -1.0f;               ///< 0..1; -1 = unknown
    float gyro[3] = {0.0f, 0.0f, 0.0f}; ///< turning rate, radians a second about the device's x, y, z axes
    bool appPaused = false;             ///< the app is in the background, the screen is locked or a call is on
};

/// The values now (the host writes them; scripts read them).
Status& Current();
/// Back to "unknown" (the simulator turned off); pending events are dropped.
void Reset();

/// An event for the game's scripts: `name` is the script handler ("on_application_pause"), `arg` its argument as text
/// ("true" / "false" for a pause, the button for on_device_button, "" for none).
struct Event { std::string name, arg; };
void Post(const std::string& name, const std::string& arg = std::string());
/// The events posted since the last call, oldest first.
std::vector<Event> TakeEvents();

} // namespace okay::device
