#pragma once
// GameController framework pads as platform::Gamepad. Pure C++ (no Apple headers), compiled and tested on Linux.
//
// app/IosGamepads.mm reads a GCController's extendedGamepad profile each frame into a PadSnapshot (floats and bools, the
// values the framework gives: thumbsticks xAxis / yAxis -1..1 with +y UP, triggers 0..1, buttons pressed) and keeps the
// pad's identity (vendorName, productCategory, battery). IosGamepad turns that into the engine's pad contract
// (Platform.hpp: axes -32768..32767 with +y DOWN, triggers 0..32767, the GamepadButton numbering), which the engine's pad
// set and device model read (Input/PlatformGamepad.hpp, okay/Input/DeviceModel on PR #1462: it takes the identity from
// Name(), VendorId(), ProductId(), PowerLevel() and, once that PR is merged, Bus() and Serial()).
//
// The GameController framework does not give USB vendor / product ids; productCategory ("DualSense", "Xbox One",
// "Switch Pro Controller", "MFi") is mapped to the ids of those models so the device model shows the right maker, name and
// button prompts. Rumble: GCController.haptics (iOS 14) through Core Haptics; the host does it, Rumble() only records the
// request for it.
//
// Written from Apple's GameController documentation (GCController, GCExtendedGamepad, GCControllerAxisInput,
// GCControllerButtonInput, GCDeviceBattery, GCController.productCategory) and USB vendor / product ids as public facts.
#include "okay/Platform/Platform.hpp"

#include <cmath>
#include <cstdint>
#include <string>

namespace okay::ios {

struct PadSnapshot {
    float lx = 0, ly = 0, rx = 0, ry = 0;   // -1..1, +y up (GameController)
    float lt = 0, rt = 0;                   // 0..1
    bool a = false, b = false, x = false, y = false;
    bool menu = false, options = false, home = false;   // buttonMenu (Start), buttonOptions (Back / Share), buttonHome
    bool l1 = false, r1 = false, l3 = false, r3 = false;
    bool up = false, down = false, left = false, right = false;
};

/// GCDeviceBattery: level 0..1 and state (unknown, discharging, charging, full).
enum class PadBatteryState : std::uint8_t { Unknown, Discharging, Charging, Full };

struct PadInfo {
    std::string vendorName;         // GCController.vendorName ("DualSense Wireless Controller", "Xbox Wireless Controller")
    std::string productCategory;    // GCController.productCategory
    bool hasBattery = false; float batteryLevel = 0.0f; PadBatteryState batteryState = PadBatteryState::Unknown;
    bool hasHaptics = false;        // GCController.haptics != nil
    bool hasMotion = false;         // GCController.motion != nil
    bool attachedToDevice = false;  // GCController.attachedToDevice (a phone clamp controller: wired)
};

/// -1..1 (+up) -> -32768..32767 (+down). NaN and out-of-range values are clamped.
inline std::int16_t StickToAxis(float v, bool flip) {
    if (!(v == v)) v = 0.0f;
    if (flip) v = -v;
    if (v >= 1.0f) return 32767;
    if (v <= -1.0f) return -32768;
    return (std::int16_t)std::lrintf(v < 0 ? v * 32768.0f : v * 32767.0f);
}
inline std::int16_t TriggerToAxis(float v) {
    if (!(v > 0.0f)) return 0;
    if (v >= 1.0f) return 32767;
    return (std::int16_t)std::lrintf(v * 32767.0f);
}

/// USB ids for the categories GameController names (public USB ids of those controllers). 0/0 when not known.
inline void IdsForCategory(const std::string& cat, std::uint16_t& vendor, std::uint16_t& product) {
    vendor = product = 0;
    if (cat == "DualSense") { vendor = 0x054C; product = 0x0CE6; }
    else if (cat == "DualSense Edge") { vendor = 0x054C; product = 0x0DF2; }
    else if (cat == "DualShock 4") { vendor = 0x054C; product = 0x09CC; }
    else if (cat == "Xbox One") { vendor = 0x045E; product = 0x0B13; }   // Xbox Wireless Controller (Bluetooth, Series)
    else if (cat == "Switch Pro Controller") { vendor = 0x057E; product = 0x2009; }
    else if (cat == "Nintendo Switch Joy-Con (L/R)") { vendor = 0x057E; product = 0x200E; }
}
/// platform::Gamepad::PowerLevel: -1 unknown, 0 empty, 1 low, 2 medium, 3 full, 4 wired.
inline int PowerFromBattery(const PadInfo& i) {
    if (i.attachedToDevice) return 4;
    if (!i.hasBattery || i.batteryState == PadBatteryState::Unknown) return -1;
    if (i.batteryState == PadBatteryState::Full) return 3;
    const float l = i.batteryLevel;
    if (l <= 0.05f) return 0;
    if (l <= 0.25f) return 1;
    if (l <= 0.70f) return 2;
    return 3;
}

class IosGamepad : public platform::Gamepad {
public:
    IosGamepad(int instanceId, const PadInfo& info) : id_(instanceId) { SetInfo(info); }
    void SetInfo(const PadInfo& info) {
        info_ = info;
        name_ = info.vendorName.empty() ? std::string("Game controller") : info.vendorName;
        IdsForCategory(info.productCategory, vendor_, product_);
    }
    void SetState(const PadSnapshot& s) { s_ = s; }
    const PadSnapshot& State() const { return s_; }

    int InstanceId() const override { return id_; }
    const char* Name() const override { return name_.c_str(); }
    std::int16_t Axis(platform::GamepadAxis a) const override {
        switch (a) {
            case platform::GamepadAxis::LeftX: return StickToAxis(s_.lx, false);
            case platform::GamepadAxis::LeftY: return StickToAxis(s_.ly, true);
            case platform::GamepadAxis::RightX: return StickToAxis(s_.rx, false);
            case platform::GamepadAxis::RightY: return StickToAxis(s_.ry, true);
            case platform::GamepadAxis::TriggerLeft: return TriggerToAxis(s_.lt);
            case platform::GamepadAxis::TriggerRight: return TriggerToAxis(s_.rt);
        }
        return 0;
    }
    bool Button(platform::GamepadButton b) const override {
        switch (b) {
            case platform::GamepadButton::A: return s_.a;
            case platform::GamepadButton::B: return s_.b;
            case platform::GamepadButton::X: return s_.x;
            case platform::GamepadButton::Y: return s_.y;
            case platform::GamepadButton::Back: return s_.options;
            case platform::GamepadButton::Guide: return s_.home;
            case platform::GamepadButton::Start: return s_.menu;
            case platform::GamepadButton::LeftStick: return s_.l3;
            case platform::GamepadButton::RightStick: return s_.r3;
            case platform::GamepadButton::LeftShoulder: return s_.l1;
            case platform::GamepadButton::RightShoulder: return s_.r1;
            case platform::GamepadButton::DpadUp: return s_.up;
            case platform::GamepadButton::DpadDown: return s_.down;
            case platform::GamepadButton::DpadLeft: return s_.left;
            case platform::GamepadButton::DpadRight: return s_.right;
        }
        return false;
    }
    /// Records the request; the host plays it on GCController.haptics (Core Haptics) when the pad has them.
    bool Rumble(std::uint16_t lo, std::uint16_t hi, std::uint32_t ms) override {
        if (!info_.hasHaptics) return false;
        rumbleLo_ = lo; rumbleHi_ = hi; rumbleMs_ = ms; rumbleSerial_++;
        return true;
    }
    std::uint16_t VendorId() const override { return vendor_; }
    std::uint16_t ProductId() const override { return product_; }
    int PowerLevel() const override { return PowerFromBattery(info_); }
    bool HasSensor(int kind) const override { return info_.hasMotion && (kind == 0 || kind == 1); }
    // Connection for the device model (Platform.hpp gains Bus() / Serial() in PR #1462; these then override them):
    // 2 = Bluetooth (every GameController pad but a clamp-on one), 1 = wired (attached to the phone).
    virtual int Bus() const { return info_.attachedToDevice ? 1 : 2; }
    virtual const char* Serial() const { return ""; }   // GameController gives no serial number

    // The last rumble request, for the host.
    std::uint16_t RumbleLo() const { return rumbleLo_; }
    std::uint16_t RumbleHi() const { return rumbleHi_; }
    std::uint32_t RumbleMs() const { return rumbleMs_; }
    std::uint32_t RumbleSerial() const { return rumbleSerial_; }

private:
    int id_;
    PadInfo info_;
    std::string name_;
    std::uint16_t vendor_ = 0, product_ = 0;
    PadSnapshot s_;
    std::uint16_t rumbleLo_ = 0, rumbleHi_ = 0; std::uint32_t rumbleMs_ = 0, rumbleSerial_ = 0;
};

} // namespace okay::ios
