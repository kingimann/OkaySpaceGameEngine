// OkayInput stage 3: controller capture and replay (okay/Input/PadCapture.hpp, docs/engine/input_plan.md section 13.2).
//  1. the .okaypadcap text: write, read back, the exact lines, and every refusal (bad header, newer version, unknown
//     record, time going backwards, out-of-range numbers, raw lists that do not match the counts);
//  2. the recorder: connect, unchanged frames write nothing, changes, a different pad in the same slot, unplug, no serial;
//  3. replay through PadSet: the replayed pad reaches Input and the device model as a live one does, its raw controls,
//     unplug, Stop, the millisecond clock, rumble requests;
//  4. PadStreamSession: capture to a file and replay the file.
// Expected values are worked out by hand from the file description in PadCapture.hpp; no device is needed.
#include "test_framework.hpp"
#include "IdentityFakePad.hpp"
#include "okay/Input/DeviceModel.hpp"
#include "okay/Input/PadCapture.hpp"
#include "okay/Input/PadRemap.hpp"
#include "okay/Input/PlatformGamepad.hpp"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

using namespace okay;
namespace pf = okay::platform;
using okaytest::IdentityPad;

namespace {

/// A plain joystick with raw controls only (no host layout), for the raw part of the format.
class RawPad final : public pf::Gamepad {
public:
    int instance = 50;
    std::int16_t axes[3] = {};
    bool buttons[10] = {};
    std::uint8_t hat = 0;
    int InstanceId() const override { return instance; }
    const char* Name() const override { return "USB Joystick"; }
    std::int16_t Axis(pf::GamepadAxis) const override { return 0; }
    bool Button(pf::GamepadButton) const override { return false; }
    bool Rumble(std::uint16_t, std::uint16_t, std::uint32_t) override { return false; }
    std::uint16_t VendorId() const override { return 0x1234; }
    std::uint16_t ProductId() const override { return 0xABCD; }
    bool HasBuiltinMapping() const override { return false; }
    int RawAxisCount() const override { return 3; }
    int RawButtonCount() const override { return 10; }
    int RawHatCount() const override { return 1; }
    std::int16_t RawAxis(int i) const override { return i >= 0 && i < 3 ? axes[i] : 0; }
    bool RawButton(int i) const override { return i >= 0 && i < 10 && buttons[i]; }
    std::uint8_t RawHat(int) const override { return hat; }
};

void ResetAll() {
    DeviceRegistry::Reset();
    PadProfiles::Reset();
    PadRemaps::Reset();
    PadSet empty;   // a frame with nothing connected: Input forgets the last test's pads
    std::vector<char> keys;
    empty.Feed(keys);
    empty.Feed(keys);
}

bool ParseFails(const std::string& text, const std::string& expectInError) {
    PadCapture c;
    std::string err;
    const bool ok = PadCapture::Parse(text, c, &err);
    if (ok) { std::cerr << "  parsed but should not: " << text << "\n"; return false; }
    if (err.find(expectInError) == std::string::npos) { std::cerr << "  error was: " << err << "\n"; return false; }
    return c.events.empty();
}

void Format() {
    PadCapture cap;
    cap.note = "scene=Scenes/Main.okayscene";
    cap.seed = 1234567890123ull; cap.hasSeed = true;
    PadCaptureEvent c; c.type = PadCaptureEventType::Connect; c.frame = 0; c.ms = 0; c.slot = 0;
    c.device.name = "DualSense Wireless Controller"; c.device.vendor = 0x054C; c.device.product = 0x0CE6; c.device.bus = 2;
    c.device.controllerType = 7; c.sample.power = 3;
    PadCaptureEvent s; s.type = PadCaptureEventType::State; s.frame = 0; s.ms = 0; s.slot = 0;
    s.sample.axis[0] = 32767; s.sample.axis[1] = -32768; s.sample.axis[4] = 100; s.sample.buttons = 0x0001 | 0x4000; s.sample.power = 3;
    PadCaptureEvent d; d.type = PadCaptureEventType::Disconnect; d.frame = 90; d.ms = 1500; d.slot = 0;
    cap.events = {c, s, d};
    cap.endFrame = 120; cap.endMs = 2000;
    const std::string text = cap.Write();
    const std::string want =
        "okaypadcap 1\n"
        "note scene=Scenes/Main.okayscene\n"
        "seed 1234567890123\n"
        "c 0 0 0 v=054c p=0ce6 bus=2 type=7 map=1 na=0 nb=0 nh=0 pw=3 name=DualSense Wireless Controller\n"
        "s 0 0 0 32767 -32768 0 0 100 0 4001 pw=3\n"
        "d 90 1500 0\n"
        "e 120 2000\n";
    CHECK(text == want);
    if (text != want) std::cerr << text;
    PadCapture back;
    std::string err;
    CHECK(PadCapture::Parse(text, back, &err));
    CHECK(err.empty());
    CHECK(back.note == cap.note && back.hasSeed && back.seed == cap.seed && back.endFrame == 120 && back.endMs == 2000);
    CHECK(back.events.size() == 3);
    if (back.events.size() == 3) {
        CHECK(back.events[0].type == PadCaptureEventType::Connect && back.events[0].device == c.device && back.events[0].sample.power == 3);
        CHECK(back.events[1].type == PadCaptureEventType::State && back.events[1].sample == s.sample);
        CHECK(back.events[2].type == PadCaptureEventType::Disconnect && back.events[2].frame == 90 && back.events[2].ms == 1500);
    }
    CHECK(back.Write() == text);
    CHECK(back.ConnectCount() == 1);

    // raw controls: ra / rb / rh match the counts in the connect record
    const std::string raw =
        "okaypadcap 1\r\n"
        "# a comment, and Windows line ends\r\n"
        "c 3 50 1 v=1234 p=abcd bus=1 type=-1 map=0 na=3 nb=4 nh=1 pw=-1 name=USB  Joystick \r\n"
        "s 3 50 1 0 0 0 0 0 0 0000 pw=-1 ra=-5,0,32767 rb=1001 rh=4\r\n";
    PadCapture r;
    CHECK(PadCapture::Parse(raw, r, &err));
    CHECK(r.events.size() == 2 && r.endFrame == 3 && r.endMs == 50);   // no end record: ends at the last one (a crash)
    if (r.events.size() == 2) {
        CHECK(r.events[0].device.name == "USB  Joystick" && !r.events[0].device.builtinMapping && r.events[0].device.rawButtons == 4);
        const PadSample& rs = r.events[1].sample;
        CHECK(rs.rawAxes.size() == 3 && rs.rawAxes[0] == -5 && rs.rawAxes[2] == 32767);
        CHECK(rs.rawButtons.size() == 4 && rs.rawButtons[0] == 1 && rs.rawButtons[1] == 0 && rs.rawButtons[3] == 1);
        CHECK(rs.rawHats.size() == 1 && rs.rawHats[0] == 4);
    }

    // refusals
    const std::string head = "okaypadcap 1\n";
    const std::string conn = "c 0 0 0 v=054c p=0ce6 bus=1 type=-1 map=1 na=2 nb=2 nh=0 pw=4 name=Pad\n";
    CHECK(ParseFails("", "empty"));
    CHECK(ParseFails("okayinputrec 1\n", "not a controller capture"));
    CHECK(ParseFails("okaypadcap 2\n", "newer version"));
    CHECK(ParseFails(head + "x 0 0 0\n", "unknown record"));
    CHECK(ParseFails(head + conn + "s 0 0 9 0 0 0 0 0 0 0000 pw=4\n", "bad slot"));
    CHECK(ParseFails(head + "s 0 0 0 0 0 0 0 0 0 0000 pw=4\n", "empty slot"));
    CHECK(ParseFails(head + conn + "s 5 10 0 0 0 0 0 0 0 0000 pw=4\ns 4 20 0 0 0 0 0 0 0 0000 pw=4\n", "backwards"));
    CHECK(ParseFails(head + conn + "s 0 0 0 40000 0 0 0 0 0 0000 pw=4\n", "axis"));
    CHECK(ParseFails(head + conn + "s 0 0 0 0 0 0 0 0 0 8000 pw=4\n", "button bits"));
    CHECK(ParseFails(head + conn + "s 0 0 0 0 0 0 0 0 0 0000 pw=4 ra=1,2,3\n", "ra="));
    CHECK(ParseFails(head + conn + "s 0 0 0 0 0 0 0 0 0 0000 pw=4 rb=1\n", "rb="));
    CHECK(ParseFails(head + conn + "s 0 0 0 0 0 0 0 0 0 0000\n", "pw="));
    CHECK(ParseFails(head + conn + conn, "connected twice"));
    CHECK(ParseFails(head + "d 0 0 0\n", "disconnected while empty"));
    CHECK(ParseFails(head + "c 0 0 0 v=054c p=0ce6 bus=1 name=Pad\n", "missing a field"));
    CHECK(ParseFails(head + "c 0 0 0 v=054c p=0ce6 bus=1 type=-1 map=1 na=99 nb=2 nh=0 pw=4 name=Pad\n", "na="));
    CHECK(ParseFails(head + "c 0 0 0 v=054c p=0ce6 bus=1 type=-1 map=1 na=0 nb=2 nh=0 pw=4\n", "name="));
    CHECK(ParseFails(head + "c 0 0 0 v=054c p=0ce6 bus=1 type=-1 map=1 na=0 nb=2 nh=0 pw=4 name=" + std::string(200, 'x') + "\n", "name too long"));
    CHECK(ParseFails(head + "seed -1\n", "seed"));
    CHECK(ParseFails(head + "e 5 5\ns 6 6 0\n", "after the end"));
}

void Recorder() {
    IdentityPad a; a.who.instance = 7; a.who.vendor = 0x045E; a.who.product = 0x0B12; a.who.label = "Xbox Wireless Controller";
    a.who.bus = 3; a.who.power = 2; a.who.serial = "SECRET-SERIAL";
    const pf::Gamepad* slots[padcap::kSlots] = {};
    PadRecorder rec;
    rec.Begin("scene=test", 42, true);
    rec.Frame(0, 0, slots);                     // nothing connected: nothing written
    CHECK(rec.Capture().events.empty());
    slots[0] = &a;
    rec.Frame(1, 16, slots);                    // connect: c and s
    CHECK(rec.Capture().events.size() == 2);
    rec.Frame(2, 33, slots);                    // unchanged: nothing
    CHECK(rec.Capture().events.size() == 2);
    a.Held(pf::GamepadButton::A) = true; a.Stick(pf::GamepadAxis::LeftX) = 20000;
    rec.Frame(3, 50, slots);
    CHECK(rec.Capture().events.size() == 3);
    CHECK(rec.Capture().events.back().sample.buttons == 1 && rec.Capture().events.back().sample.axis[0] == 20000);
    a.Held(pf::GamepadButton::B) = true;
    rec.Frame(2, 40, slots);                    // a frame and time going backwards are raised, so the file stays readable
    CHECK(rec.Capture().events.size() == 4 && rec.Capture().events.back().frame == 3 && rec.Capture().events.back().ms == 50);
    IdentityPad b; b.who.instance = 8; b.who.label = "Other pad";
    slots[0] = &b;                              // a different pad in the same slot: d, then c and s
    rec.Frame(4, 66, slots);
    CHECK(rec.Capture().events.size() == 7);
    slots[0] = nullptr;
    rec.Frame(5, 83, slots);                    // unplugged
    CHECK(rec.Capture().events.size() == 8 && rec.Capture().events.back().type == PadCaptureEventType::Disconnect);
    rec.End(6, 100);
    const std::string text = rec.Capture().Write();
    CHECK(text.find("SECRET") == std::string::npos);   // never the serial
    CHECK(text.find("name=Xbox Wireless Controller") != std::string::npos && text.find("bus=3") != std::string::npos);
    PadCapture back;
    std::string err;
    CHECK(PadCapture::Parse(text, back, &err));
    CHECK(back.events.size() == 8 && back.endFrame == 6 && back.seed == 42);
    if (back.events.size() == 8) CHECK(back.events[3].frame == 3 && back.events[3].sample.buttons == 3);   // the backwards frame was written as frame 3
}

void Replay() {
    ResetAll();
    // capture: a DualSense in slot 0 pushes the left stick and presses Cross, a raw joystick joins, then the DualSense leaves
    IdentityPad ds; ds.who.instance = 1; ds.who.vendor = 0x054C; ds.who.product = 0x0CE6; ds.who.label = "DualSense Wireless Controller"; ds.who.power = 3;
    RawPad joy;
    const pf::Gamepad* slots[padcap::kSlots] = {};
    PadRecorder rec;
    rec.Begin();
    slots[0] = &ds;
    rec.Frame(0, 0, slots);
    ds.Stick(pf::GamepadAxis::LeftX) = 32767; ds.Held(pf::GamepadButton::A) = true;
    rec.Frame(2, 33, slots);
    slots[1] = &joy; joy.axes[0] = -32768; joy.buttons[3] = true; joy.hat = 2;
    rec.Frame(3, 50, slots);
    slots[0] = nullptr;
    rec.Frame(5, 83, slots);
    rec.End(8, 133);

    PadSet set;
    PadReplay rp;
    rp.Load(rec.Capture());
    std::vector<char> keys;
    rp.Advance(0, set); keys.clear(); set.Feed(keys);
    CHECK(set.Pad(0) != nullptr && DeviceRegistry::Gamepad(0) != nullptr);
    if (const DeviceIdentity* d = DeviceRegistry::Gamepad(0)) {
        CHECK(d->name == "DualSense Wireless Controller" && d->connection == Connection::Virtual && d->vendor == 0x054C);
        CHECK(d->battery == 3);
    }
    CHECK(Input::GamepadConnected(0) && Input::GamepadAxis(0).x == 0.0f && !Input::GetGamepadButton(Input::PadA, 0));
    rp.Advance(1, set); keys.clear(); set.Feed(keys);
    CHECK(!Input::GetGamepadButton(Input::PadA, 0));   // frame 2's change is not there yet
    rp.Advance(2, set); keys.clear(); set.Feed(keys);
    CHECK(Input::GetGamepadButtonDown(Input::PadA, 0) && Input::GamepadAxis(0).x > 0.99f);
    CHECK(!keys.empty());   // player 0 types WASD / Space from the pad, as live
    rp.Advance(3, set); keys.clear(); set.Feed(keys);
    CHECK(set.Pad(1) != nullptr);
    if (pf::Gamepad* g = set.Pad(1)) {
        CHECK(!g->HasBuiltinMapping() && g->RawAxisCount() == 3 && g->RawAxis(0) == -32768 && g->RawButton(3) && !g->RawButton(2) && g->RawHat(0) == 2);
        CHECK(g->Bus() == 4 && std::string(g->Name()) == "USB Joystick");
    }
    CHECK(rp.State(1) != nullptr && rp.State(1)->now.rawHats.size() == 1);
    rp.Advance(5, set); keys.clear(); set.Feed(keys);
    CHECK(set.Pad(0) == nullptr && !Input::GamepadConnected(0) && DeviceRegistry::Gamepad(0) == nullptr);
    CHECK(!rp.Finished());
    rp.Advance(8, set);
    CHECK(rp.Finished());
    CHECK(set.Pad(1) != nullptr);              // still connected at the end, as in the capture
    rp.Stop(set);
    CHECK(set.Pad(1) == nullptr && DeviceRegistry::Count() == 0);

    // the millisecond clock: the same events by time, whatever the frame numbers
    ResetAll();
    PadSet set2;
    PadReplay byTime;
    byTime.Load(rec.Capture(), PadReplay::Clock::Milliseconds);
    byTime.Advance(32, set2);
    CHECK(set2.Pad(0) != nullptr && byTime.EventsApplied() == 2);
    byTime.Advance(33, set2);
    CHECK(byTime.EventsApplied() == 3);
    byTime.Advance(1000, set2);
    CHECK(byTime.Finished() && set2.Pad(0) == nullptr);

    // a rumble request from the game reaches the replayed pad (nothing shakes; it is counted)
    ResetAll();
    PadSet set3;
    PadReplay rr;
    rr.Load(rec.Capture());
    rr.Advance(0, set3);
    Input::Rumble(0.5f, 0.5f, 0.2f, 0);
    keys.clear(); set3.Feed(keys);
    CHECK(rr.State(0) && rr.State(0)->rumbles == 1);
    rr.Stop(set3);
}

void Session() {
    ResetAll();
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("okay_padcap_test_" + std::to_string((unsigned long long)std::hash<std::string>{}(__FILE__)));
    fs::create_directories(dir);
    const std::string path = (dir / "run.okaypadcap").string();

    auto pad = okaytest::MakeIdentityPad(30, 0x057E, 0x2009, "Pro Controller", 1);
    IdentityPad* live = pad.get();
    PadSet set;
    set.Attach(std::move(pad));
    PadStreamSession cap;
    cap.BeginCapture(path, "scene=a.okayscene", 99);
    std::vector<char> keys;
    for (int f = 0; f < 10; ++f) {
        live->Stick(pf::GamepadAxis::RightY) = (std::int16_t)(f * 3000);
        live->Held(pf::GamepadButton::B) = f >= 4 && f < 7;
        cap.Frame(set, 1.0f / 60.0f);
        keys.clear(); set.Feed(keys);
    }
    std::string err;
    CHECK(cap.Flush(&err));
    CHECK(err.empty());
    CHECK(fs::exists(path) && !fs::exists(path + ".part"));
    CHECK(cap.Recorder().Capture().endFrame == 10 && cap.Recorder().Capture().endMs == 167);
    set.CloseAll();

    ResetAll();
    PadSet set2;
    PadStreamSession rp;
    CHECK(rp.BeginReplay(path, &err));
    CHECK(rp.Replaying() && rp.Replay().Capture().seed == 99 && rp.Replay().Capture().note == "scene=a.okayscene");
    int bFrames = 0;
    float lastRy = 1.0f;
    for (int f = 0; f < 11; ++f) {
        rp.Frame(set2, 1.0f / 60.0f);
        keys.clear(); set2.Feed(keys);
        if (Input::GetGamepadButton(Input::PadB, 0)) ++bFrames;
        lastRy = Input::GamepadRightAxis(0).y;
    }
    CHECK(bFrames == 3);
    CHECK(lastRy < -0.7f);   // 27000 down on the raw axis reads as down (y up) past the dead zone
    CHECK(rp.ReplayFinished());
    rp.Stop(set2);
    CHECK(set2.Pad(0) == nullptr);
    CHECK(!rp.BeginReplay((dir / "missing.okaypadcap").string(), &err) && err.find("cannot open") != std::string::npos);
    { std::ofstream(dir / "bad.okaypadcap") << "hello\n"; }
    CHECK(!rp.BeginReplay((dir / "bad.okaypadcap").string(), &err) && err.find("line 1") != std::string::npos);
    fs::remove_all(dir);
}

} // namespace

int main() {
    RUN_SUITE("pad_capture");
    Format();
    Recorder();
    Replay();
    Session();
    TEST_MAIN_RESULT();
}
