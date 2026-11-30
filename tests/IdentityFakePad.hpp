#pragma once
// A fake controller that reports the OkayInput stage 2 identity calls (ids, name, Bus, Serial, PowerLevel), shared by
// tests/test_device_model.cpp and tests/test_controllers_page_ui.cpp. Its controls are plain arrays the test sets.
#include "okay/Platform/Platform.hpp"
#include <memory>
#include <string>

namespace okaytest {

class IdentityPad final : public okay::platform::Gamepad {
public:
    struct Who { int instance = 1; std::uint16_t vendor = 0, product = 0; int bus = 1, power = -1; std::string label = "fake", serial; };
    Who who;
    std::int16_t sticks[6] = {};
    bool held[15] = {};

    std::int16_t& Stick(okay::platform::GamepadAxis a) { return sticks[(int)a]; }
    bool& Held(okay::platform::GamepadButton b) { return held[(int)b]; }

    int InstanceId() const override { return who.instance; }
    const char* Name() const override { return who.label.c_str(); }
    std::int16_t Axis(okay::platform::GamepadAxis a) const override { return sticks[(int)a]; }
    bool Button(okay::platform::GamepadButton b) const override { return held[(int)b]; }
    bool Rumble(std::uint16_t, std::uint16_t, std::uint32_t) override { return true; }
    std::uint16_t VendorId() const override { return who.vendor; }
    std::uint16_t ProductId() const override { return who.product; }
    int PowerLevel() const override { return who.power; }
    int Bus() const override { return who.bus; }
    const char* Serial() const override { return who.serial.c_str(); }
};

inline std::unique_ptr<IdentityPad> MakeIdentityPad(int instance, std::uint16_t vendor, std::uint16_t product, const char* label, int bus = 1) {
    auto p = std::make_unique<IdentityPad>();
    p->who.instance = instance; p->who.vendor = vendor; p->who.product = product; p->who.label = label; p->who.bus = bus;
    return p;
}

} // namespace okaytest
