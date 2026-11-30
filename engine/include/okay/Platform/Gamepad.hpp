#pragma once
// okay::platform::Gamepad - one game controller as a platform backend (or a test, or a replay) presents it.
//
// Split out of okay/Platform/Platform.hpp unchanged for the OkayInput core library (okayinput/, OkayInput stage 4,
// docs/engine/input_plan.md section 7): the core reads controllers through this interface and through its own
// okayinput::DeviceBackend, so it needs this header and nothing else from the platform layer. Platform.hpp includes it,
// so every program that used these names through Platform.hpp still sees them.
//
// Header rules: standard headers only, no other engine include (the input core's include rule checks it), no <mutex>.
#include <cstdint>

namespace okay::platform {

// ---- Game controllers ----------------------------------------------------------
// Numbered like SDL's SDL_GameControllerAxis / Button.
enum class GamepadAxis { LeftX = 0, LeftY, RightX, RightY, TriggerLeft, TriggerRight };
enum class GamepadButton {
    A = 0, B, X, Y, Back, Guide, Start, LeftStick, RightStick, LeftShoulder, RightShoulder,
    DpadUp, DpadDown, DpadLeft, DpadRight
};

class Gamepad {
public:
    virtual ~Gamepad() = default;
    virtual int InstanceId() const = 0;
    virtual const char* Name() const = 0;
    /// -32768..32767; sticks are +y down like SDL, triggers 0..32767.
    virtual int16_t Axis(GamepadAxis a) const = 0;
    virtual bool Button(GamepadButton b) const = 0;
    /// lo / hi motor strength 0..65535 for `ms`; false when the pad can't rumble.
    virtual bool Rumble(uint16_t lo, uint16_t hi, uint32_t ms) = 0;

    // ---- Optional: who it is, its raw inputs and its extras. Every one has a default
    // (unknown / none), so a backend only overrides what its host can really tell.
    /// USB vendor / product id, 0 when the host does not say.
    virtual uint16_t VendorId() const { return 0; }
    virtual uint16_t ProductId() const { return 0; }
    /// The host's own controller type (SDL_GameControllerType numbers), -1 when it has none.
    virtual int ControllerType() const { return -1; }
    /// False for a device the host has no layout for (opened as a plain joystick): Axis() and
    /// Button() read 0 and the raw readers below are what to use.
    virtual bool HasBuiltinMapping() const { return true; }
    virtual int RawAxisCount() const { return 0; }
    virtual int RawButtonCount() const { return 0; }
    virtual int RawHatCount() const { return 0; }
    virtual int16_t RawAxis(int) const { return 0; }
    virtual bool RawButton(int) const { return false; }
    virtual uint8_t RawHat(int) const { return 0; }      ///< bits 1 up, 2 right, 4 down, 8 left
    /// -1 unknown, 0 empty, 1 low, 2 medium, 3 full, 4 wired (no battery).
    virtual int PowerLevel() const { return -1; }
    /// How it is connected (OkayInput stage 2): 0 unknown, 1 USB, 2 Bluetooth, 3 the maker's own wireless receiver
    /// (the Xbox wireless adapter), 4 virtual (a test or replay device).
    virtual int Bus() const { return 0; }
    /// The device's serial number when the host can read one, else "". Used for a stable id across replugs.
    virtual const char* Serial() const { return ""; }
    /// Lightbar colour (DualShock 4 / DualSense); false when the pad has none or the host cannot set it.
    virtual bool SetLightbar(uint8_t, uint8_t, uint8_t) { return false; }
    /// Player number shown on the pad (its LEDs), 0-based; -1 clears it.
    virtual void SetPlayerIndex(int) {}
    /// Separate trigger motors (Xbox One / Series); false when the pad has none.
    virtual bool RumbleTriggers(uint16_t, uint16_t, uint32_t) { return false; }
    virtual bool HasTriggerRumble() const { return false; }
    /// Touchpads (PlayStation, Steam): how many, and one finger's state (x, y 0..1).
    virtual int TouchpadCount() const { return 0; }
    virtual bool TouchpadFinger(int /*pad*/, int /*finger*/, bool& down, float& x, float& y, float& pressure) const { down = false; x = y = pressure = 0; return false; }
    /// Motion sensors: kind 0 = gyroscope (radians per second), 1 = accelerometer (m/s^2).
    virtual bool HasSensor(int /*kind*/) const { return false; }
    virtual bool SensorData(int /*kind*/, float out[3]) { out[0] = out[1] = out[2] = 0; return false; }
};

} // namespace okay::platform
