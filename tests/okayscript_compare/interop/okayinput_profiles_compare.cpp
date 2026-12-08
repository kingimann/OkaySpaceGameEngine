// OkayInput's per-controller profiles (okayinput/src/PadProfiles.cpp, on GamepadInfo.cpp and ControllerMapping.cpp, with
// InputBinding's labels from InputActions.cpp) against the OkayScript port (okayscript/engine/okayinput/pad_profiles.okay
// through pad_profiles_c.okay, compiled with `okayscript build --emit obj` and linked here).
// Random sessions on both sides: controllers of every kind connecting and disconnecting on random slots (known and
// unknown ids and names, idle samples of every shape, the host's own layout or none, with and without the notice),
// frames of raw state and battery, the host's extras, Controller Setup run on a slot (begun, fed by those frames,
// skipped, stepped back, cancelled, saved for every slot with the same pad, cleared back to built-in or generic),
// mappings saved and loaded by device key and damaged saved text, and the requests (lightbar colours, trigger rumble
// with NaN, -0 and out-of-range numbers, slot swaps, mirrored triggers). After every call: each slot's state, mapping,
// generic guess and logical pad, every setup's state and prompt, the saved settings, the events and notices, and the
// texts (button names in every family, binding labels, Describe, RawText, the battery): the same values and text.
// The C++ statics are reset between sessions (PadProfiles::Reset, the settings deleted). Our own code.
#include "c_abi.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include "okay/Math/Vec2.hpp"
#include "okay/Math/Mathf.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Input/Haptics.hpp"
#include "okay/Input/InputHost.hpp"
#include "okay/Input/ActionSet.hpp"
#include "okay/Input/InputActions.hpp"
#include "okay/Input/InputRuntime.hpp"
#include "okay/Input/InputRecorder.hpp"
#include "okay/Input/InputDebug.hpp"
#include "okay/Input/InputAsset.hpp"
#include "okay/Input/GestureRecognizer.hpp"
#include "okay/Input/Gestures.hpp"
#include "okay/Input/PadProfiles.hpp"
#include "../../../okayinput/src/Input.cpp"
#include "../../../okayinput/src/ActionSet.cpp"
#include "okay/Input/TouchMath.hpp"
#include "../../../okayinput/src/GestureRecognizer.cpp"
#include "../../../okayinput/src/Gestures.cpp"
#include "../../../okayinput/src/InputActions.cpp"
#include "../../../okayinput/src/DeviceModel.cpp"
#include "../../../okayinput/src/InputHost.cpp"
#define Lower GamepadInfoLower   // GamepadInfo.cpp's own helper has InputActions.cpp's name
#include "../../../okayinput/src/GamepadInfo.cpp"
#undef Lower
#include "../../../okayinput/src/Haptics.cpp"
#include "../../../okayinput/src/ControllerMapping.cpp"
#define State PadProfilesState   // PadProfiles.cpp's own statics have the names InputHost.cpp's have
#define S PadProfilesS
#include "../../../okayinput/src/PadProfiles.cpp"
#undef State
#undef S

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <limits>
#include <set>
#include <string>
#include <vector>

// InputActions.cpp's and Gestures.cpp's links to the rest of OkayInput: never called by this test.
namespace okay {
static ActionSet g_unusedSet;
ActionSet& InputRuntime::Actions() { return g_unusedSet; }
ActionSet* InputRuntime::ActionsIfBuilt() { return nullptr; }
void InputRuntime::RebuildActions() {}
unsigned InputRuntime::ActionsSerial() { return 0; }
void InputRuntime::ForEachSet(void (*)(ActionSet&, const void*), const void*) {}
void InputRuntime::SyncPlayer0() {}
void InputRuntime::Update(float) {}
void InputRecorder::BeginFrame(float) {}
void InputRecorder::EndFrame(float) {}
void InputDebug::Record() {}
std::vector<std::string> BindingParts(const InputBinding&) { return {}; }
}  // namespace okay

using namespace okay;

extern "C" {
OKAY_C uint64_t okay_input_profiles_new();
OKAY_C void okay_input_profiles_free(uint64_t h);
OKAY_C void okay_input_profiles_reset(uint64_t h);
OKAY_C void okay_input_profiles_connect(uint64_t h, int32_t slot, int32_t instance, uint16_t v, uint16_t p, const uint8_t* name,
                                        uint64_t nn, int32_t sdl, const int16_t* a, uint64_t na, const uint8_t* b, uint64_t nb,
                                        const uint8_t* hs, uint64_t nh, bool builtin, bool notify);
OKAY_C void okay_input_profiles_disconnect(uint64_t h, int32_t slot, bool notify);
OKAY_C void okay_input_profiles_update(uint64_t h, int32_t slot, const int16_t* a, uint64_t na, const uint8_t* b, uint64_t nb,
                                       const uint8_t* hs, uint64_t nh, int32_t power);
OKAY_C void okay_input_profiles_extras(uint64_t h, int32_t slot, int32_t touchpads, bool gyro, bool accel, bool trig);
OKAY_C bool okay_input_profiles_mapping(uint64_t h, int32_t slot, ControllerMapping* out);
OKAY_C uint64_t okay_input_profiles_button_name(uint64_t h, int32_t slot, int32_t b, int32_t family, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_profiles_binding_label(uint64_t h, const InputBinding* b, int32_t lastPad, int32_t lastFamily,
                                                  uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_profiles_describe(uint64_t h, int32_t slot, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_profiles_raw_text(uint64_t h, int32_t slot, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_profiles_battery(uint64_t h, int32_t slot, uint8_t* out, uint64_t room);
OKAY_C bool okay_input_profiles_begin_setup(uint64_t h, int32_t slot);
OKAY_C void okay_input_profiles_cancel_setup(uint64_t h, int32_t slot);
OKAY_C void okay_input_profiles_setup_skip(uint64_t h, int32_t slot);
OKAY_C void okay_input_profiles_setup_back(uint64_t h, int32_t slot);
OKAY_C uint64_t okay_input_profiles_setup_state(uint64_t h, int32_t slot, uint8_t* out, uint64_t room);
OKAY_C bool okay_input_profiles_save_setup(uint64_t h, int32_t slot);
OKAY_C void okay_input_profiles_clear_saved(uint64_t h, int32_t slot);
OKAY_C bool okay_input_profiles_has_saved(uint64_t h, int32_t slot);
OKAY_C void okay_input_profiles_save_mapping(uint64_t h, const uint8_t* key, uint64_t nk, const ControllerMapping* m);
OKAY_C bool okay_input_profiles_load_mapping(uint64_t h, const uint8_t* key, uint64_t nk, ControllerMapping* out);
OKAY_C void okay_input_profiles_set_stored(uint64_t h, const uint8_t* key, uint64_t nk, const uint8_t* t, uint64_t nt);
OKAY_C int64_t okay_input_profiles_stored(uint64_t h, const uint8_t* key, uint64_t nk, uint8_t* out, uint64_t room);
OKAY_C bool okay_input_profiles_pop_event(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_profiles_toasts(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C void okay_input_profiles_request_lightbar(uint64_t h, int32_t slot, int32_t r, int32_t g, int32_t b);
OKAY_C bool okay_input_profiles_take_lightbar(uint64_t h, int32_t slot, int32_t* out, uint64_t n);
OKAY_C void okay_input_profiles_set_mirror(uint64_t h, bool on);
OKAY_C bool okay_input_profiles_mirror(uint64_t h);
OKAY_C void okay_input_profiles_request_trigger(uint64_t h, int32_t slot, float l, float r, float sec);
OKAY_C bool okay_input_profiles_take_trigger(uint64_t h, int32_t slot, float* out, uint64_t n);
OKAY_C void okay_input_profiles_request_swap(uint64_t h, int32_t a, int32_t b);
OKAY_C bool okay_input_profiles_take_swap(uint64_t h, int32_t* out, uint64_t n);
OKAY_C uint64_t okay_input_profiles_dump(uint64_t h, uint8_t* out, uint64_t room);
}

namespace {

const uint8_t* U(const std::string& s) { return reinterpret_cast<const uint8_t*>(s.data()); }
template <class F>
std::string Text(F f) {
    return BufferText([&](char* b, uint64_t n) { return f(reinterpret_cast<uint8_t*>(b), n); });
}
template <class T>
const T& Pick(InputRandom& r, const std::vector<T>& v) {
    return v[r.Below(uint32_t(v.size()))];
}

// The C++ profiles written the way pad_profiles_c.okay's Dump writes the port's.
std::string DumpC() {
    std::string s;
    for (int i = 0; i < Input::kMaxGamepads; ++i) {
        const PadProfile& p = PadProfiles::Get(i);
        s += std::to_string(i) + (p.present ? "1" : "0") + " " + std::to_string(p.instanceId) + " " +
             std::to_string((int)p.mapSource) + (p.useMapping ? "1" : "0") + (p.hostMapped ? "1" : "0") + " " +
             std::to_string(p.power) + " key=" + p.deviceKey;
        s += "\nmap " + p.mapping.Serialize() + " " + std::to_string((int)p.mapping.source);
        s += "\ngeneric " + p.generic.Serialize() + " " + std::to_string((int)p.generic.source);
        s += "\nlogical";
        for (int16_t a : p.logical.axis) s += " " + std::to_string(a);
        s += " ";
        for (bool b : p.logical.button) s += b ? "1" : "0";
        s += "\n";
    }
    return s;
}
std::string SetupStateC(int slot) {
    const ControllerSetup& c = *PadProfiles::Setup(slot);
    return std::string(c.Active() ? "1" : "0") + (c.Finished() ? "1" : "0") + " " + std::to_string(c.StepIndex()) + "|" +
           c.LastCapture() + "|" + c.Prompt();
}

struct Device {
    GamepadIdentity id;
    RawPadState idle;
};
const std::vector<std::string> kNames = {"Xbox Wireless Controller", "DualSense Wireless Controller", "Wireless Controller",
                                         "Pro Controller", "Joy-Con (L)", "Steam Deck", "Generic USB Joystick", "", "8BitDo SN30",
                                         "Logitech G29 Racing Wheel", "Arcade Fight Stick", "My Gamepad"};
RawPadState RandRaw(InputRandom& r, int na, int nb, int nh) {
    RawPadState s;
    for (int i = 0; i < na; ++i) {
        const uint32_t k = r.Below(5);
        s.axes.push_back(k == 0 ? (int16_t)-32768 : k == 1 ? (int16_t)32767 : (int16_t)((int)r.Below(2001) - 1000));
    }
    for (int i = 0; i < nb; ++i) s.buttons.push_back((uint8_t)(r.Below(10) == 0));
    for (int i = 0; i < nh; ++i) s.hats.push_back((uint8_t)(r.Below(6) == 0 ? r.Below(16) : 0));
    return s;
}
// A few devices per session, so pads of one model share a device key (and a saved setup).
Device RandDevice(InputRandom& r) {
    static const std::vector<std::pair<uint16_t, uint16_t>> kIds = {
        {0x045E, 0x0B12}, {0x054C, 0x0CE6}, {0x054C, 0x05C4}, {0x057E, 0x2009}, {0x28DE, 0x1205}, {0x046D, 0xC24F},
        {0x0000, 0x0000}, {0x2DC8, 0x6101}, {0x045E, 0x9999}, {0x1234, 0x5678}};
    Device d;
    const auto& ids = Pick(r, kIds);
    d.id.vendor = ids.first;
    d.id.product = ids.second;
    d.id.name = Pick(r, kNames);
    d.id.sdlType = (int)r.Below(14) - 1;
    const int na = (int)r.Below(9);
    const int nb = (int)r.Below(18);
    const int nh = (int)r.Below(3);
    d.idle = RandRaw(r, na, nb, nh);
    return d;
}
// A frame near a device's idle sample (the same shape, now and then another one).
RawPadState Near(InputRandom& r, const RawPadState& idle) {
    if (r.Below(40) == 0) {
        const int na = (int)r.Below(9);
        const int nb = (int)r.Below(18);
        const int nh = (int)r.Below(3);
        return RandRaw(r, na, nb, nh);
    }
    RawPadState s = idle;
    if (r.Below(3) == 0) return s;
    for (int16_t& a : s.axes) {
        if (r.Below(4)) continue;
        const uint32_t k = r.Below(4);
        a = k == 0 ? (int16_t)32767 : k == 1 ? (int16_t)-32768 : (int16_t)((int)r.Below(65536) - 32768);
    }
    for (uint8_t& b : s.buttons) if (r.Below(6) == 0) b = (uint8_t)!b;
    for (uint8_t& h : s.hats) if (r.Below(4) == 0) h = (uint8_t)r.Below(16);
    return s;
}
float Odd(InputRandom& r) {
    switch (r.Below(12)) {
    case 0: return std::numeric_limits<float>::quiet_NaN();
    case 1: return -0.0f;
    case 2: return -1.0f;
    case 3: return 2.5f;
    case 4: return std::numeric_limits<float>::infinity();
    default: return RandIn(r, 0.0f, 1.0f);
    }
}

std::string Floats(const float* f) {
    std::string s;
    for (int i = 0; i < 3; ++i) {
        char b[16];
        std::snprintf(b, sizeof b, " %08x", Bits(f[i]));
        s += b;
    }
    return s;
}

void Compare(int& compared, int& bad, int& connects, int& saves) {
    InputRandom r(0x9A0Fu);
    std::string toastsC;
    PadProfiles::SetToastHandler([&](const std::string& t) { toastsC += t + "\n"; });
    std::set<std::string> keys;
    for (int i = 0; i < 1500; ++i) {
        PadProfiles::Reset();
        PadProfiles::SetToastHandler([&](const std::string& t) { toastsC += t + "\n"; });
        for (const std::string& k : keys) okayinput::GetStorage().Delete("padmap." + k);
        keys.clear();
        toastsC.clear();
        const uint64_t h = okay_input_profiles_new();
        std::vector<Device> devices;
        for (int d = 0, n = 1 + (int)r.Below(3); d < n; ++d) devices.push_back(RandDevice(r));
        std::vector<int> deviceOf(8, 0);
        for (int step = 0, n = 30 + (int)r.Below(90); step < n; ++step) {
            const int slot = r.Below(12) == 0 ? (int)r.Below(12) - 2 : (int)r.Below(4);
            const bool ok = slot >= 0 && slot < 8;
            const uint32_t what = r.Below(40);
            std::string answer, answerO;
            if (what < 5) {
                const int di = (int)r.Below((uint32_t)devices.size());
                const Device& d = devices[(size_t)di];
                const bool builtin = r.Below(2) == 0;
                const bool notify = r.Below(5) != 0;
                const int instance = (int)r.Below(100);
                PadProfiles::Connect(slot, instance, d.id, d.idle, builtin, notify);
                okay_input_profiles_connect(h, slot, instance, d.id.vendor, d.id.product, U(d.id.name), d.id.name.size(), d.id.sdlType,
                                            d.idle.axes.data(), d.idle.axes.size(), d.idle.buttons.data(), d.idle.buttons.size(),
                                            d.idle.hats.data(), d.idle.hats.size(), builtin, notify);
                if (ok) { deviceOf[(size_t)slot] = di; keys.insert(PadProfiles::Get(slot).deviceKey); ++connects; }
            } else if (what == 5) {
                const bool notify = r.Below(4) != 0;
                PadProfiles::Disconnect(slot, notify);
                okay_input_profiles_disconnect(h, slot, notify);
            } else if (what < 18) {
                const RawPadState raw = Near(r, devices[(size_t)deviceOf[ok ? (size_t)slot : 0]].idle);
                const int power = (int)r.Below(7) - 1;
                PadProfiles::Update(slot, raw, power);
                okay_input_profiles_update(h, slot, raw.axes.data(), raw.axes.size(), raw.buttons.data(), raw.buttons.size(),
                                           raw.hats.data(), raw.hats.size(), power);
            } else if (what == 18 && ok) {
                PadProfile& p = PadProfiles::Edit(slot);
                p.touchpads = (int)r.Below(3);
                p.hostGyro = r.Below(2) == 0;
                p.hostAccel = r.Below(2) == 0;
                p.hostTriggerRumble = r.Below(2) == 0;
                okay_input_profiles_extras(h, slot, p.touchpads, p.hostGyro, p.hostAccel, p.hostTriggerRumble);
            } else if (what == 19) {
                answer = std::to_string(PadProfiles::BeginSetup(slot));
                answerO = std::to_string(okay_input_profiles_begin_setup(h, slot));
            } else if (what == 20 && ok) {
                PadProfiles::Setup(slot)->Skip();
                okay_input_profiles_setup_skip(h, slot);
            } else if (what == 21 && ok) {
                PadProfiles::Setup(slot)->Back();
                okay_input_profiles_setup_back(h, slot);
            } else if (what == 22 && r.Below(3) == 0) {
                PadProfiles::CancelSetup(slot);
                okay_input_profiles_cancel_setup(h, slot);
            } else if (what == 23) {
                const bool a = PadProfiles::SaveSetup(slot);
                saves += a;
                answer = std::to_string(a);
                answerO = std::to_string(okay_input_profiles_save_setup(h, slot));
            } else if (what == 24 && r.Below(2) == 0) {
                PadProfiles::ClearSaved(slot);
                okay_input_profiles_clear_saved(h, slot);
            } else if (what == 25) {
                answer = std::to_string(PadProfiles::HasSaved(slot));
                answerO = std::to_string(okay_input_profiles_has_saved(h, slot));
            } else if (what == 26 && !keys.empty()) {
                // A saved setting changed under the profiles: a mapping, or damaged text.
                std::vector<std::string> list(keys.begin(), keys.end());
                const std::string key = Pick(r, list);
                if (r.Below(2) == 0) {
                    const ControllerMapping m = BuildGenericMapping(RandRaw(r, 6, 15, 1));
                    PadProfiles::SaveMapping(key, m);
                    okay_input_profiles_save_mapping(h, U(key), key.size(), &m);
                } else {
                    std::string t = BuildGenericMapping(RandRaw(r, 4, 12, 0)).Serialize();
                    t = DamagedText(r, t, "ab0123456789=-. ", 16, true);
                    okayinput::GetStorage().SetString("padmap." + key, t);
                    const std::string full = "padmap." + key;
                    okay_input_profiles_set_stored(h, U(full), full.size(), U(t), t.size());
                }
                ControllerMapping a, b;
                const bool la = PadProfiles::LoadMapping(key, a);
                const bool lb = okay_input_profiles_load_mapping(h, U(key), key.size(), &b);
                answer = std::to_string(la) + (la ? " " + a.Serialize() : "");
                answerO = std::to_string(lb) + (lb ? " " + b.Serialize() : "");
            } else if (what == 27) {
                const int lr = (int)r.Below(300) - 20;
                const int lg = (int)r.Below(300) - 20;
                const int lb = (int)r.Below(300) - 20;
                PadProfiles::RequestLightbar(slot, lr, lg, lb);
                okay_input_profiles_request_lightbar(h, slot, lr, lg, lb);
            } else if (what == 28) {
                int c3[3] = {0, 0, 0}, o3[3] = {0, 0, 0};
                const bool a = PadProfiles::TakeLightbar(slot, c3[0], c3[1], c3[2]);
                const bool b = okay_input_profiles_take_lightbar(h, slot, o3, 3);
                answer = std::to_string(a) + " " + std::to_string(c3[0]) + " " + std::to_string(c3[1]) + " " + std::to_string(c3[2]);
                answerO = std::to_string(b) + " " + std::to_string(o3[0]) + " " + std::to_string(o3[1]) + " " + std::to_string(o3[2]);
            } else if (what == 29) {
                const float fl = Odd(r);
                const float fr = Odd(r);
                const float fs = Odd(r);
                PadProfiles::RequestTriggerRumble(slot, fl, fr, fs);
                okay_input_profiles_request_trigger(h, slot, fl, fr, fs);
            } else if (what == 30) {
                float c3[3] = {0, 0, 0}, o3[3] = {0, 0, 0};
                const bool a = PadProfiles::TakeTriggerRumble(slot, c3[0], c3[1], c3[2]);
                const bool b = okay_input_profiles_take_trigger(h, slot, o3, 3);
                answer = std::to_string(a) + Floats(c3);
                answerO = std::to_string(b) + Floats(o3);
            } else if (what == 31) {
                const int other = (int)r.Below(10) - 1;
                PadProfiles::RequestSwap(slot, other);
                okay_input_profiles_request_swap(h, slot, other);
            } else if (what == 32) {
                int c2[2] = {0, 0}, o2[2] = {0, 0};
                const bool a = PadProfiles::TakeSwap(c2[0], c2[1]);
                const bool b = okay_input_profiles_take_swap(h, o2, 2);
                answer = std::to_string(a) + " " + std::to_string(c2[0]) + " " + std::to_string(c2[1]);
                answerO = std::to_string(b) + " " + std::to_string(o2[0]) + " " + std::to_string(o2[1]);
            } else if (what == 33) {
                const bool on = r.Below(2) == 0;
                PadProfiles::SetMirrorTriggers(on);
                okay_input_profiles_set_mirror(h, on);
                answer = std::to_string(PadProfiles::MirrorTriggers());
                answerO = std::to_string(okay_input_profiles_mirror(h));
            } else if (what == 34) {
                PadEvent e;
                const bool a = PadProfiles::PopEvent(e);
                answer = std::to_string(a);
                if (a) answer += std::string(e.connected ? "1" : "0") + " " + std::to_string(e.slot) + "|" + e.name + "|" + e.familyName + "|" + e.text;
                std::string buf(512, '\0');
                const bool b = okay_input_profiles_pop_event(h, (uint8_t*)&buf[0], buf.size());
                answerO = std::to_string(b);
                if (b) answerO += buf.substr(0, buf.find('\0'));
            } else {
                // The texts: button names and binding labels with what Input says, Describe, RawText, the battery.
                const int family = (int)r.Below(4);
                Input::SetGamepadFamily(ok ? slot : 0, (Input::PadFamily)family);
                const int last = (int)r.Below(8);
                Input::FeedGamepadAt(last, Vec2{1.0f, 0.0f}, 0u);   // a stick pushed: Input notes that controller as the last one used
                const int lastFamily = (int)Input::GamepadFamily(Input::LastGamepad());
                const int b = (int)r.Below(20) - 1;
                answer = PadProfiles::ButtonName(slot, b);
                answerO = Text([&](uint8_t* o, uint64_t n) {
                    return okay_input_profiles_button_name(h, slot, b, (int)Input::GamepadFamily(ok ? slot : 0), o, n);
                });
                static const std::vector<std::string> kBind = {"pad:a", "pad:a@2", "pad:lt@4", "pad:guide", "pad:start@1",
                                                               "key:space", "stick:left@3", "mouse:right", "dpad", "pad:b@8"};
                const InputBinding bind = InputBinding::Parse(Pick(r, kBind));
                answer += "|" + PadProfiles::BindingLabel(bind);
                answerO += "|" + Text([&](uint8_t* o, uint64_t n) {
                    return okay_input_profiles_binding_label(h, &bind, Input::LastGamepad(), lastFamily, o, n);
                });
                answer += "|" + PadProfiles::Describe(slot) + "|" + PadProfiles::RawText(slot) + "|" + PadProfiles::BatteryText(slot);
                answerO += "|" + Text([&](uint8_t* o, uint64_t n) { return okay_input_profiles_describe(h, slot, o, n); });
                answerO += "|" + Text([&](uint8_t* o, uint64_t n) { return okay_input_profiles_raw_text(h, slot, o, n); });
                answerO += "|" + Text([&](uint8_t* o, uint64_t n) { return okay_input_profiles_battery(h, slot, o, n); });
            }
            compared += 4;
            const int at = i * 200 + step;
            if (!SameTextShown(answer, answerO, "answer", at)) ++bad;
            if (!SameTextShown(DumpC(), Text([&](uint8_t* o, uint64_t n) { return okay_input_profiles_dump(h, o, n); }), "profiles", at))
                ++bad;
            std::string setups, setupsO;
            for (int s = 0; s < 8; ++s) {
                setups += SetupStateC(s) + "\n";
                setupsO += Text([&](uint8_t* o, uint64_t n) { return okay_input_profiles_setup_state(h, s, o, n); }) + "\n";
            }
            if (!SameTextShown(setups, setupsO, "setups", at)) ++bad;
            std::string stored, storedO;
            for (const std::string& k : keys) {
                const std::string full = "padmap." + k;
                stored += okayinput::GetStorage().Has(full) ? okayinput::GetStorage().GetString(full) + "\n" : "-\n";
                std::string buf(1024, '\0');
                const int64_t n = okay_input_profiles_stored(h, U(full), full.size(), (uint8_t*)&buf[0], buf.size());
                storedO += n < 0 ? "-\n" : buf.substr(0, (size_t)n) + "\n";
            }
            stored += toastsC;
            toastsC.clear();
            storedO += Text([&](uint8_t* o, uint64_t n) { return okay_input_profiles_toasts(h, o, n); });
            if (!SameTextShown(stored, storedO, "saved and notices", at)) ++bad;
        }
        okay_input_profiles_free(h);
    }
}

void Timing() {
    if (!TimingWanted()) return;
    InputRandom r(0x31u);
    PadProfiles::Reset();
    PadProfiles::SetToastHandler([](const std::string&) {});
    const uint64_t h = okay_input_profiles_new();
    GamepadIdentity id;
    id.name = "Generic USB Joystick";
    const RawPadState idle = RandRaw(r, 6, 14, 1);
    PadProfiles::Connect(0, 1, id, idle, false, false);
    okay_input_profiles_connect(h, 0, 1, 0, 0, U(id.name), id.name.size(), -1, idle.axes.data(), idle.axes.size(), idle.buttons.data(),
                                idle.buttons.size(), idle.hats.data(), idle.hats.size(), false, false);
    std::vector<RawPadState> frames;
    for (int i = 0; i < 1000; ++i) frames.push_back(Near(r, idle));
    const double c = BestSeconds([&]() { for (const RawPadState& f : frames) PadProfiles::Update(0, f, 3); });
    const double o = BestSeconds([&]() {
        for (const RawPadState& f : frames)
            okay_input_profiles_update(h, 0, f.axes.data(), f.axes.size(), f.buttons.data(), f.buttons.size(), f.hats.data(), f.hats.size(), 3);
    });
    TimingLine("profile update", c, o, double(frames.size()), "frame");
    okay_input_profiles_free(h);
}

}  // namespace

int main() {
    int compared = 0, bad = 0, connects = 0, saves = 0;
    Compare(compared, bad, connects, saves);
    ReportCount("profiles", compared, bad);
    std::printf("connects: %d, setups saved: %d\n", connects, saves);
    Timing();
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return 0;
}
