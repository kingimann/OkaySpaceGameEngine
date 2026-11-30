#pragma once
// The input core's seams (OkayInput stage 4, docs/engine/input_plan.md section 7).
//
// The input core (okayinput/, the okay_input library) has no link to the engine. The few things it used to take from the
// engine directly are now small interfaces that the program using the core fills in:
//
//   Storage        the small saved settings (key bindings, the rumble strength, controller setups) and the per-user
//                  folder where the player's remapping profile lives. The engine passes its Prefs and Paths; a program
//                  without the engine (the OkayInput app, a test) passes its own, or keeps the built-in one, which keeps
//                  everything in memory and knows no per-user folder.
//   Accessibility  whether a "hold to ..." action toggles instead (the accessibility setting). Default: never.
//   DeviceBackend  where controllers come from: how many there are, open one, and the clock. The engine forwards to
//                  okay::platform::Default() and platform::TicksMs(); a test or the app plugs in its own (fake pads go
//                  in the same way as real ones). Default: none (PadSet opens nothing; pads can still be Attach()ed).
//   Toast          the short notice shown when a controller connects or disconnects and no handler was set with
//                  PadProfiles::SetToastHandler. The engine shows it with the script UI's toast. Default: none.
//
// Every Set* takes a pointer the caller keeps alive (nullptr goes back to the default). The engine installs its adapters
// before main() (engine/src/Input/EngineInputHost.cpp), so engine programs behave exactly as before the split.
// Written from our own engine code (the calls it replaces); no other project's code.
#include "okay/Platform/Gamepad.hpp"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace okay::okayinput {

/// The small key / value settings the input core saves, and the per-user folder.
class Storage {
public:
    virtual ~Storage() = default;
    virtual bool Has(const std::string& key) = 0;
    virtual std::string GetString(const std::string& key) = 0;
    virtual void SetString(const std::string& key, const std::string& value) = 0;
    virtual float GetFloat(const std::string& key) = 0;
    virtual void SetFloat(const std::string& key, float value) = 0;
    virtual bool GetBool(const std::string& key) = 0;
    virtual void SetBool(const std::string& key, bool value) = 0;
    virtual void Delete(const std::string& key) = 0;
    /// `name` inside the per-user OkaySpace folder (next to appearance.json), or "" when there is none.
    virtual std::string UserConfigFile(const std::string& name) = 0;
    /// Make the folder (and its parents) when missing. False when it could not be made.
    virtual bool EnsureDir(const std::string& dir) = 0;
};

/// The accessibility settings the input core reads.
class Accessibility {
public:
    virtual ~Accessibility() = default;
    /// True when any "hold" action toggles (the cheap check before ToggleFor).
    virtual bool AnyToggle() = 0;
    /// True when the action named `action` toggles instead of being held.
    virtual bool ToggleFor(const std::string& action) = 0;
};

/// Where controllers come from.
class DeviceBackend {
public:
    virtual ~DeviceBackend() = default;
    /// Device indices 0..n-1, as the platform numbers them.
    virtual int GamepadDeviceCount() = 0;
    virtual bool IsGamepad(int deviceIndex) = 0;
    /// Null when the device cannot be opened.
    virtual std::unique_ptr<platform::Gamepad> OpenGamepad(int deviceIndex) = 0;
    /// Milliseconds from an arbitrary start, only ever compared with each other.
    virtual std::uint64_t TicksMs() = 0;
};

void SetStorage(Storage* storage);
/// The storage in use (the in-memory one when none was set). Never null.
Storage& GetStorage();

void SetAccessibility(Accessibility* access);
/// The accessibility settings in use (one with nothing toggled when none was set). Never null.
Accessibility& GetAccessibility();

void SetDeviceBackend(DeviceBackend* backend);
/// The controller source in use, or null when none was set.
DeviceBackend* GetDeviceBackend();
/// The backend's clock, or a steady clock of our own when there is no backend.
std::uint64_t TicksMs();

/// The connect / disconnect notice for when PadProfiles has no toast handler of its own (empty: none).
void SetHostToast(std::function<void(const std::string& text)> toast);
/// Shows `text` through the host's toast; false when there is none.
bool HostToast(const std::string& text);

} // namespace okay::okayinput
