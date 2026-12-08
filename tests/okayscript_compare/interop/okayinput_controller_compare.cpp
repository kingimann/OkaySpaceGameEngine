// OkayInput's controller classifier and raw-controller mapping (okayinput/src/GamepadInfo.cpp and
// okayinput/src/ControllerMapping.cpp) against the OkayScript port (okayscript/engine/okayinput/gamepad_info.okay and
// controller_mapping.okay through controller_c.okay, compiled with `okayscript build --emit obj` and linked here).
//   - classify: random device identities (USB ids from the table, of a known maker and random; names built from the
//     words the classifier looks for, in any case, and damaged with any byte; every host controller type; raw counts):
//     the same family, style, name, "found by" and extras; every button, extra and family name of every family; USB ids;
//   - mappings: random mappings written to their line of text, read back, and the text damaged (any byte, spaces,
//     signs, zero bytes) and random token lines: accepted or refused alike, the same mapping; the mapped count;
//     random raw states through random mappings; the generic guess from random idle samples; device keys;
//   - Controller Setup: random sessions (an idle sample, then frames that push axes, buttons and hats from it, return
//     to rest or not, with Skip, Back and Cancel between them): after every call the same state, last capture, prompt
//     (in every family) and mapping so far.
// Our own code.
#include "c_abi.hpp"

#include "okay/Input/Input.hpp"
#include "okay/Input/GamepadInfo.hpp"
#include "okay/Input/ControllerMapping.hpp"
#include "../../../okayinput/src/GamepadInfo.cpp"
#include "../../../okayinput/src/ControllerMapping.cpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

using namespace okay;

struct LogicalC { int16_t axis[6]; bool button[15]; };
static_assert(sizeof(ControllerMapping) == 112 && sizeof(PadSource) == 5 && sizeof(LogicalPadState) == 28,
              "controller_mapping.okay's Mapping, Source and Logical have these layouts");

extern "C" {
OKAY_C uint64_t okay_input_pad_classify(uint16_t v, uint16_t p, const uint8_t* name, uint64_t nn, int32_t sdl, int32_t axes,
                                        int32_t buttons, int32_t hats, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_pad_family_name(int32_t f, uint8_t* out, uint64_t room);
OKAY_C int32_t okay_input_pad_coarse(int32_t f);
OKAY_C uint64_t okay_input_pad_usb_id(uint16_t v, uint16_t p, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_pad_button_name(int32_t b, int32_t f, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_pad_extra_name(int32_t e, int32_t f, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_pad_map_serialize(const ControllerMapping* m, uint8_t* out, uint64_t room);
OKAY_C bool okay_input_pad_map_parse(const uint8_t* t, uint64_t n, ControllerMapping* out);
OKAY_C int32_t okay_input_pad_map_count(const ControllerMapping* m);
OKAY_C bool okay_input_pad_map_same(const ControllerMapping* a, const ControllerMapping* b);
OKAY_C void okay_input_pad_map_apply(const ControllerMapping* m, const int16_t* a, uint64_t na, const uint8_t* b, uint64_t nb,
                                     const uint8_t* h, uint64_t nh, LogicalPadState* out);
OKAY_C void okay_input_pad_map_generic(const int16_t* a, uint64_t na, const uint8_t* b, uint64_t nb, const uint8_t* h,
                                       uint64_t nh, ControllerMapping* out);
OKAY_C uint64_t okay_input_pad_device_key(uint16_t v, uint16_t p, int32_t axes, int32_t buttons, int32_t hats, uint8_t* out,
                                          uint64_t room);
OKAY_C uint64_t okay_input_pad_setup_new();
OKAY_C void okay_input_pad_setup_free(uint64_t h);
OKAY_C void okay_input_pad_setup_begin(uint64_t h, const int16_t* a, uint64_t na, const uint8_t* b, uint64_t nb,
                                       const uint8_t* hs, uint64_t nh, int32_t family);
OKAY_C void okay_input_pad_setup_feed(uint64_t h, const int16_t* a, uint64_t na, const uint8_t* b, uint64_t nb,
                                      const uint8_t* hs, uint64_t nh);
OKAY_C void okay_input_pad_setup_skip(uint64_t h);
OKAY_C void okay_input_pad_setup_back(uint64_t h);
OKAY_C void okay_input_pad_setup_cancel(uint64_t h);
OKAY_C uint64_t okay_input_pad_setup_state(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C void okay_input_pad_setup_result(uint64_t h, ControllerMapping* out);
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
const char kOthers[] = "abcdefghijklmnopqrstuvwxyz0123456789 .:-=+()\t";

// ---- classify ----------------------------------------------------------------------------------------------------

std::string Info(const GamepadInfo& g) {
    std::string s = std::to_string((int)g.family) + " " + std::to_string((int)g.style) + " " + (g.recognised ? "1" : "0") + " ";
    for (bool b : {g.touchpad, g.gyro, g.lightbar, g.playerLeds, g.adaptiveTriggers, g.triggerRumble, g.hdHaptics,
                   g.shareButton, g.muteButton, g.paddles})
        s += b ? "1" : "0";
    return s + "|" + g.familyName + "|" + g.matchedBy;
}

const std::vector<std::string> kWords = {
    "DualSense", "edge", "PS5", "PlayStation 5", "DualShock 4", "dualshock4", "ps4", "playstation 4", "DualShock 3",
    "ps3", "PLAYSTATION(R)3", "playstation 3", "Wireless Controller", "Steam Deck", "Steam Controller", "Joy-Con",
    "joycon", "(L)", " left", "(R)", " right", "Pro Controller", "Switch Pro", "Stadia", "Luna", "Shield",
    "Xbox Series", "Series X", "series s", "Xbox One", "Xbox Elite", "Xbox Wireless", "Xbox Adaptive", "Xbox 360",
    "x360", "xbox360", "Xbox", "X-Box", "XInput", "Wheel", "racing", "Driving Force", "G29", "g920", "G923", "g27",
    "T300", "t150", "Pedals", "HOTAS", "flight", "Throttle", "x52", "X56", "Joystick", "Extreme 3D", "T.16000",
    "Arcade", "Fight Stick", "fightstick", "Gamepad", "controller", "Game Pad", "USB", "Generic", " ", "8BitDo", ""};

void CompareClassify(int& compared, int& bad) {
    InputRandom r(0xC1A55u);
    static const uint16_t kVendors[] = {0x045E, 0x054C, 0x057E, 0x28DE, 0x18D1, 0x1949, 0x0955, 0x046D, 0, 0x2DC8, 0x0F0D};
    static const uint16_t kProducts[] = {0x028E, 0x02D1, 0x0B12, 0x0268, 0x05C4, 0x0CE6, 0x0DF2, 0x2006, 0x2007, 0x2008,
                                         0x2009, 0x1102, 0x1205, 0x9400, 0x0419, 0x7210, 0xC24F, 0xC215, 0, 0x1234};
    for (int i = 0; i < 30000; ++i) {
        GamepadIdentity id;
        const uint32_t vk = r.Below(4);
        id.vendor = vk == 0 ? (uint16_t)r.Below(65536) : kVendors[r.Below(sizeof kVendors / sizeof kVendors[0])];
        const uint32_t pk = r.Below(4);
        id.product = pk == 0 ? (uint16_t)r.Below(65536) : kProducts[r.Below(sizeof kProducts / sizeof kProducts[0])];
        for (uint32_t w = 0, n = r.Below(4); w < n; ++w) {
            if (!id.name.empty()) id.name += r.Below(3) ? " " : "";
            id.name += Pick(r, kWords);
        }
        if (r.Below(6) == 0) for (char& c : id.name) if (r.Below(3) == 0) c = (char)std::toupper((unsigned char)c);
        if (r.Below(5) == 0) id.name = DamagedText(r, id.name, kOthers, sizeof kOthers - 1, true);
        id.sdlType = (int)r.Below(16) - 1;
        id.axes = (int)r.Below(12) - 1;
        id.buttons = (int)r.Below(20) - 1;
        id.hats = (int)r.Below(4) - 1;
        ++compared;
        const std::string c = Info(ClassifyGamepad(id));
        const std::string o = Text([&](uint8_t* b, uint64_t n) {
            return okay_input_pad_classify(id.vendor, id.product, U(id.name), id.name.size(), id.sdlType, id.axes,
                                           id.buttons, id.hats, b, n);
        });
        if (!SameTextShown(c, o, "classify", i)) ++bad;
    }
    // Every row of the USB id table, with and without a name.
    for (const IdRow& row : kIds) {
        for (int named = 0; named < 2; ++named) {
            GamepadIdentity id;
            id.vendor = row.vendor;
            id.product = row.product;
            if (named) id.name = Pick(r, kWords);
            ++compared;
            if (!SameTextShown(Info(ClassifyGamepad(id)), Text([&](uint8_t* b, uint64_t n) {
                                   return okay_input_pad_classify(id.vendor, id.product, U(id.name), id.name.size(), id.sdlType,
                                                                  id.axes, id.buttons, id.hats, b, n);
                               }), "classify table row", row.product))
                ++bad;
        }
    }
    for (int f = -1; f <= 23; ++f) {
        ++compared;
        if (!SameTextShown(FamilyName((ControllerFamily)f), Text([&](uint8_t* b, uint64_t n) { return okay_input_pad_family_name(f, b, n); }),
                           "family name", f)) ++bad;
        if (f < 0 || f > 21) continue;
        ++compared;
        if (!SameIntShown((int)CoarseFamily((ControllerFamily)f), okay_input_pad_coarse(f), "coarse family", f)) ++bad;
        for (int b = -2; b <= 18; ++b) {
            ++compared;
            if (!SameTextShown(PadButtonName(b, (ControllerFamily)f),
                               Text([&](uint8_t* o, uint64_t n) { return okay_input_pad_button_name(b, f, o, n); }), "button name", f * 100 + b))
                ++bad;
        }
        for (int e = 0; e < 4; ++e) {
            ++compared;
            if (!SameTextShown(PadExtraName((PadExtra)e, (ControllerFamily)f),
                               Text([&](uint8_t* o, uint64_t n) { return okay_input_pad_extra_name(e, f, o, n); }), "extra name", f * 10 + e))
                ++bad;
        }
    }
    for (int i = 0; i < 2000; ++i) {
        const uint16_t v = i % 7 == 0 ? 0 : (uint16_t)r.Below(65536);
        const uint16_t p = i % 5 == 0 ? 0 : (uint16_t)r.Below(65536);
        ++compared;
        if (!SameTextShown(FormatUsbId(v, p), Text([&](uint8_t* o, uint64_t n) { return okay_input_pad_usb_id(v, p, o, n); }), "usb id", i))
            ++bad;
    }
}

// ---- mappings ----------------------------------------------------------------------------------------------------

std::string Dump(const ControllerMapping& m) {
    std::string s = std::to_string((int)m.source);
    auto one = [&](const PadSource& p) {
        s += " " + std::to_string(p.kind) + "," + std::to_string(p.index) + "," + std::to_string(p.dir) + "," +
             (p.invert ? "1" : "0") + (p.restLow ? "1" : "0");
    };
    for (const PadSource& p : m.axis) one(p);
    for (const PadSource& p : m.button) one(p);
    return s;
}
std::string DumpLogical(const LogicalPadState& l) {
    std::string s;
    for (int16_t a : l.axis) s += std::to_string(a) + " ";
    for (bool b : l.button) s += b ? "1" : "0";
    return s;
}

PadSource RandSource(InputRandom& r, bool valid) {
    PadSource s;
    s.kind = (PadSource::Kind)r.Below(5);
    s.index = (uint8_t)(r.Below(3) == 0 ? r.Below(256) : r.Below(12));
    s.dir = (uint8_t)(valid ? r.Below(16) : r.Below(4) == 0 ? r.Below(256) : r.Below(16));
    // Only the fields Token writes for the kind stay set in a valid one (Parse gives the others their defaults).
    if (valid && s.kind != PadSource::Hat && s.kind != PadSource::AxisDir) s.dir = 0;
    if (!valid || s.kind == PadSource::Axis) {
        s.invert = r.Below(2) == 0;
        s.restLow = r.Below(2) == 0;
    }
    if (valid && s.kind == PadSource::None) s.index = 0;
    return s;
}
ControllerMapping RandMapping(InputRandom& r, bool valid) {
    ControllerMapping m;
    m.source = (MapSource)r.Below(4);
    for (PadSource& p : m.axis) p = r.Below(4) == 0 ? PadSource{} : RandSource(r, valid);
    for (PadSource& p : m.button) p = r.Below(4) == 0 ? PadSource{} : RandSource(r, valid);
    return m;
}
RawPadState RandRaw(InputRandom& r, int na, int nb, int nh) {
    RawPadState s;
    for (int i = 0; i < na; ++i) {
        const uint32_t k = r.Below(6);
        s.axes.push_back(k == 0 ? (int16_t)-32768 : k == 1 ? (int16_t)32767 : k == 2 ? (int16_t)0
                                                                          : (int16_t)((int)r.Below(65536) - 32768));
    }
    for (int i = 0; i < nb; ++i) s.buttons.push_back((uint8_t)(r.Below(3) == 0));
    for (int i = 0; i < nh; ++i) s.hats.push_back((uint8_t)(r.Below(3) == 0 ? r.Below(16) : 0));
    return s;
}

// A raw state of random size (below the three limits): each count drawn in its own statement.
RawPadState RandRawSized(InputRandom& r, uint32_t a, uint32_t b, uint32_t h) {
    const int na = (int)r.Below(a);
    const int nb = (int)r.Below(b);
    const int nh = (int)r.Below(h);
    return RandRaw(r, na, nb, nh);
}

// A random token line: pieces of right and wrong tokens, spaces, signs, white space and zero bytes.
std::string RandomLine(InputRandom& r) {
    static const std::vector<std::string> kTok = {"a", "b", "h", "d", "-", "=", "0", "1", "5", "14", "15", "16", "255",
                                                  "256", "i", "l", "il", ".", ".8", ".15", ".16", "+", "\t", "\n", " ",
                                                  "x", "99999999999999999999", std::string(1, '\0'), "-0"};
    std::string t = r.Below(5) == 0 ? "" : "okpad1";
    const uint32_t count = r.Below(4) == 0 ? r.Below(25) : 21;
    for (uint32_t k = 0; k < count; ++k) {
        t += " ";
        if (r.Below(3)) {   // a nearly right token
            const bool axis = r.Below(2) == 0;
            t += axis ? "a" : "b";
            t += std::to_string(r.Below(axis ? 7 : 16));
            t += "=";
            switch (r.Below(5)) {
            case 0: t += "-"; break;
            case 1:
                t += "a" + std::to_string(r.Below(9));
                if (r.Below(2)) t += "i";
                if (r.Below(2)) t += "l";
                break;
            case 2: t += "b" + std::to_string(r.Below(20)); break;
            default: {
                t += r.Below(2) ? "h" : "d";
                t += std::to_string(r.Below(3));
                t += ".";
                t += std::to_string(r.Below(17));
                break;
            }
            }
        } else {
            for (uint32_t p = 0, n = 1 + r.Below(5); p < n; ++p) t += Pick(r, kTok);
        }
    }
    return t;
}

void CompareMappings(int& compared, int& bad) {
    InputRandom r(0x3A9u);
    int accepted = 0;
    for (int i = 0; i < 40000; ++i) {
        const ControllerMapping m = RandMapping(r, i % 3 != 0);
        ++compared;
        const std::string ser = m.Serialize();
        if (!SameTextShown(ser, Text([&](uint8_t* b, uint64_t n) { return okay_input_pad_map_serialize(&m, b, n); }), "serialize", i))
            ++bad;
        ++compared;
        if (!SameIntShown(m.MappedCount(), okay_input_pad_map_count(&m), "mapped count", i)) ++bad;
        {
            const ControllerMapping m2 = RandMapping(r, true);
            const ControllerMapping m3 = r.Below(2) ? m : m2;
            ++compared;
            if (!SameIntShown(m == m3, okay_input_pad_map_same(&m, &m3), "mapping ==", i)) ++bad;
        }
        // Read back: the text as written, damaged, or a random token line.
        std::string t = ser;
        const uint32_t how = r.Below(4);
        if (how == 1) t = DamagedText(r, t, "abhd0123456789=-+.il \t", 22, true);
        if (how == 2) { t = DamagedText(r, t, kOthers, sizeof kOthers - 1, true); if (!t.empty() && r.Below(4) == 0) t[r.Below((uint32_t)t.size())] = '\0'; }
        if (how == 3) t = RandomLine(r);
        ControllerMapping a = RandMapping(r, true), b = a;
        const bool okC = ControllerMapping::Parse(t, a);
        const bool okO = okay_input_pad_map_parse(U(t), t.size(), &b);
        ++compared;
        accepted += okC;
        if (!SameIntShown(okC, okO, "parse accepted", i)) {
            ++bad;
            if (bad < 12) std::printf("    text [%s]\n", ShownBytes(t).c_str());
        } else if (!SameTextShown(Dump(a), Dump(b), "parsed mapping", i)) {
            ++bad;
        }
        // Apply on random raw states.
        for (int k = 0; k < 3; ++k) {
            const RawPadState raw = RandRawSized(r, 12, 18, 3);
            LogicalPadState o{};
            okay_input_pad_map_apply(&m, raw.axes.data(), raw.axes.size(), raw.buttons.data(), raw.buttons.size(),
                                     raw.hats.data(), raw.hats.size(), &o);
            ++compared;
            if (!SameTextShown(DumpLogical(ApplyMapping(m, raw)), DumpLogical(o), "apply", i * 3 + k)) ++bad;
        }
    }
    for (int i = 0; i < 20000; ++i) {
        RawPadState idle = RandRawSized(r, 10, 20, 3);
        if (r.Below(3) == 0) for (int16_t& a : idle.axes) a = r.Below(2) ? (int16_t)0 : (int16_t)(-30000 - (int)r.Below(2770));
        ControllerMapping o;
        okay_input_pad_map_generic(idle.axes.data(), idle.axes.size(), idle.buttons.data(), idle.buttons.size(), idle.hats.data(),
                                   idle.hats.size(), &o);
        ++compared;
        if (!SameTextShown(Dump(BuildGenericMapping(idle)), Dump(o), "generic", i)) ++bad;
        const uint16_t v = (uint16_t)r.Below(65536), p = (uint16_t)r.Below(65536);
        const int na = (int)r.Below(40) - 5, nb = (int)r.Below(40) - 5, nh = (int)r.Below(8) - 3;
        ++compared;
        if (!SameTextShown(DeviceKey(v, p, na, nb, nh),
                           Text([&](uint8_t* b, uint64_t n) { return okay_input_pad_device_key(v, p, na, nb, nh, b, n); }), "device key", i))
            ++bad;
    }
    std::printf("mapping texts read: %d of 40000\n", accepted);
}

// ---- Controller Setup --------------------------------------------------------------------------------------------

std::string SetupState(const ControllerSetup& s) {
    return std::string(s.Active() ? "1" : "0") + (s.Finished() ? "1" : "0") + " " + std::to_string(s.StepIndex()) + "|" +
           s.LastCapture() + "|" + s.Prompt();
}

// A frame near the idle sample: some controls pushed, pulled or pressed.
RawPadState Near(InputRandom& r, const RawPadState& idle) {
    RawPadState s = idle;
    if (r.Below(4) == 0) return s;   // back at rest
    for (int16_t& a : s.axes) {
        if (r.Below(5)) continue;
        const uint32_t k = r.Below(5);
        a = k == 0 ? (int16_t)32767 : k == 1 ? (int16_t)-32768 : k == 2 ? (int16_t)(a / 2) : (int16_t)((int)r.Below(65536) - 32768);
    }
    for (uint8_t& b : s.buttons) if (r.Below(8) == 0) b = (uint8_t)!b;
    for (uint8_t& h : s.hats) if (r.Below(4) == 0) h = (uint8_t)r.Below(16);
    return s;
}

void CompareSetup(int& compared, int& bad) {
    InputRandom r(0x5E7u);
    int finished = 0;
    for (int i = 0; i < 3000; ++i) {
        ControllerSetup c;
        const uint64_t h = okay_input_pad_setup_new();
        RawPadState idle = RandRawSized(r, 8, 18, 3);
        for (int16_t& a : idle.axes) if (r.Below(3)) a = r.Below(3) == 0 ? (int16_t)-32768 : (int16_t)((int)r.Below(2000) - 1000);
        for (uint8_t& b : idle.buttons) if (r.Below(6)) b = 0;
        for (uint8_t& hh : idle.hats) if (r.Below(3)) hh = 0;
        const int family = (int)r.Below(22);
        c.Begin(idle, (ControllerFamily)family);
        okay_input_pad_setup_begin(h, idle.axes.data(), idle.axes.size(), idle.buttons.data(), idle.buttons.size(),
                                   idle.hats.data(), idle.hats.size(), family);
        for (int step = 0, n = 40 + (int)r.Below(200); step < n; ++step) {
            const uint32_t what = r.Below(40);
            if (what == 0) { c.Skip(); okay_input_pad_setup_skip(h); }
            else if (what == 1) { c.Back(); okay_input_pad_setup_back(h); }
            else if (what == 2 && r.Below(4) == 0) { c.Cancel(); okay_input_pad_setup_cancel(h); }
            else if (what == 3 && r.Below(4) == 0) {
                idle = Near(r, idle);
                c.Begin(idle, (ControllerFamily)family);
                okay_input_pad_setup_begin(h, idle.axes.data(), idle.axes.size(), idle.buttons.data(), idle.buttons.size(),
                                           idle.hats.data(), idle.hats.size(), family);
            } else {
                // Sometimes a device with a different shape (more or fewer inputs than the idle sample).
                RawPadState now = r.Below(30) == 0 ? RandRawSized(r, 8, 18, 3) : Near(r, idle);
                c.Feed(now);
                okay_input_pad_setup_feed(h, now.axes.data(), now.axes.size(), now.buttons.data(), now.buttons.size(),
                                          now.hats.data(), now.hats.size());
            }
            ++compared;
            if (!SameTextShown(SetupState(c), Text([&](uint8_t* b, uint64_t n) { return okay_input_pad_setup_state(h, b, n); }),
                               "setup state", i * 100 + step))
                ++bad;
            ControllerMapping o;
            okay_input_pad_setup_result(h, &o);
            ++compared;
            if (!SameTextShown(Dump(c.Result()), Dump(o), "setup mapping", i * 100 + step)) ++bad;
        }
        finished += c.Finished();
        okay_input_pad_setup_free(h);
    }
    std::printf("setups finished: %d of 3000\n", finished);
}

void Timing() {
    if (!TimingWanted()) return;
    InputRandom r(0x77u);
    std::vector<ControllerMapping> maps;
    std::vector<RawPadState> raws;
    for (int i = 0; i < 1000; ++i) {
        maps.push_back(BuildGenericMapping(RandRaw(r, 6, 15, 1)));
        raws.push_back(RandRaw(r, 6, 15, 1));
    }
    volatile int sink = 0;
    const double c = BestSeconds([&]() {
        for (size_t i = 0; i < maps.size(); ++i) sink = sink + ApplyMapping(maps[i], raws[i]).axis[0];
    });
    const double o = BestSeconds([&]() {
        for (size_t i = 0; i < maps.size(); ++i) {
            LogicalPadState l;
            okay_input_pad_map_apply(&maps[i], raws[i].axes.data(), raws[i].axes.size(), raws[i].buttons.data(),
                                     raws[i].buttons.size(), raws[i].hats.data(), raws[i].hats.size(), &l);
            sink = sink + l.axis[0];
        }
    });
    TimingLine("apply mapping", c, o, double(maps.size()), "frame");
    std::vector<std::string> texts;
    for (const ControllerMapping& m : maps) texts.push_back(m.Serialize());
    const double c2 = BestSeconds([&]() { for (const std::string& t : texts) { ControllerMapping m; sink = sink + ControllerMapping::Parse(t, m); } });
    const double o2 = BestSeconds([&]() { for (const std::string& t : texts) { ControllerMapping m; sink = sink + okay_input_pad_map_parse(U(t), t.size(), &m); } });
    TimingLine("parse mapping", c2, o2, double(texts.size()), "text");
}

}  // namespace

int main() {
    int compared = 0, bad = 0;
    CompareClassify(compared, bad);
    ReportCount("classify", compared, bad);
    compared = bad = 0;
    CompareMappings(compared, bad);
    ReportCount("mappings", compared, bad);
    compared = bad = 0;
    CompareSetup(compared, bad);
    ReportCount("setup", compared, bad);
    Timing();
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return 0;
}
