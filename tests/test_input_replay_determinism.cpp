// OkayInput stage 3: a replayed capture gives the game exactly the input the live run gave it, frame for frame
// (docs/engine/input_plan.md section 13.2). A scripted session with two fake pads (sticks sweeping, buttons, triggers, an
// unplug and a replug, a remapping profile active) is fed live through PadSet while PadStreamSession captures it. The
// capture goes through its text form, then is replayed twice into fresh PadSets. Every frame, every value Input holds for
// every player (sticks, triggers, each button with its down and up edges, connected) and the WASD / Space stand-in keys
// must be bit-for-bit the same as live, both times.
#include "test_framework.hpp"
#include "IdentityFakePad.hpp"
#include "okay/Input/DeviceModel.hpp"
#include "okay/Input/PadCapture.hpp"
#include "okay/Input/PadRemap.hpp"
#include "okay/Input/PlatformGamepad.hpp"
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace okay;
namespace pf = okay::platform;

namespace {

constexpr int kFrames = 240;
constexpr int kPlayers = 3;

struct FrameState {
    float v[kPlayers][6] = {};
    unsigned held[kPlayers] = {}, down[kPlayers] = {}, up[kPlayers] = {};
    bool connected[kPlayers] = {};
    std::string keys;
    bool operator==(const FrameState& o) const {
        if (keys != o.keys) return false;
        for (int p = 0; p < kPlayers; ++p) {
            if (std::memcmp(v[p], o.v[p], sizeof v[p]) != 0) return false;
            if (held[p] != o.held[p] || down[p] != o.down[p] || up[p] != o.up[p] || connected[p] != o.connected[p]) return false;
        }
        return true;
    }
};

FrameState Snapshot(const std::vector<char>& keys) {
    FrameState s;
    for (int p = 0; p < kPlayers; ++p) {
        const Vec2 l = Input::GamepadAxis(p), r = Input::GamepadRightAxis(p);
        s.v[p][0] = l.x; s.v[p][1] = l.y; s.v[p][2] = r.x; s.v[p][3] = r.y;
        s.v[p][4] = Input::GamepadTrigger(0, p); s.v[p][5] = Input::GamepadTrigger(1, p);
        for (int b = 0; b < Input::PadButtonCount; ++b) {
            if (Input::GetGamepadButton(b, p)) s.held[p] |= 1u << b;
            if (Input::GetGamepadButtonDown(b, p)) s.down[p] |= 1u << b;
            if (Input::GetGamepadButtonUp(b, p)) s.up[p] |= 1u << b;
        }
        s.connected[p] = Input::GamepadConnected(p);
    }
    s.keys.assign(keys.begin(), keys.end());
    return s;
}

void ResetAll() {
    DeviceRegistry::Reset();
    PadProfiles::Reset();
    PadSet empty;
    std::vector<char> keys;
    empty.Feed(keys);
    empty.Feed(keys);   // twice: no edge left over from the last run
}

/// The scripted live session. Returns the capture text and fills `live` with what Input saw each frame.
std::string LiveRun(std::vector<FrameState>& live) {
    ResetAll();
    PadSet set;
    PadStreamSession cap;
    cap.BeginCapture("", "scene=determinism", 777);
    okaytest::IdentityPad* ds = nullptr;
    okaytest::IdentityPad* xb = nullptr;
    std::vector<char> keys;
    for (int f = 0; f < kFrames; ++f) {
        if (f == 3) { auto p = okaytest::MakeIdentityPad(1, 0x054C, 0x0CE6, "DualSense Wireless Controller", 2); ds = p.get(); set.Attach(std::move(p)); }
        if (f == 10) { auto p = okaytest::MakeIdentityPad(2, 0x045E, 0x0B12, "Xbox Wireless Controller", 3); xb = p.get(); set.Attach(std::move(p)); }
        if (f == 150) { set.Remove(1); ds = nullptr; }   // unplugged
        if (f == 170) { auto p = okaytest::MakeIdentityPad(3, 0x054C, 0x0CE6, "DualSense Wireless Controller", 1); ds = p.get(); set.Attach(std::move(p)); }
        const float t = f * 0.05f;
        if (ds) {
            ds->Stick(pf::GamepadAxis::LeftX) = (std::int16_t)(std::sin(t) * 32000.0f);
            ds->Stick(pf::GamepadAxis::LeftY) = (std::int16_t)(std::cos(t * 1.3f) * 30000.0f);
            ds->Stick(pf::GamepadAxis::TriggerLeft) = (std::int16_t)((f % 40) * 800);
            ds->Held(pf::GamepadButton::A) = (f / 7) % 3 == 0;
            ds->Held(pf::GamepadButton::DpadLeft) = (f / 11) % 4 == 1;
            ds->Held(pf::GamepadButton::Guide) = f == 60;
        }
        if (xb) {
            xb->Stick(pf::GamepadAxis::RightX) = (std::int16_t)(std::sin(t * 2.0f) * 25000.0f);
            xb->Stick(pf::GamepadAxis::RightY) = (std::int16_t)(-std::fabs(std::cos(t)) * 32767.0f);
            xb->Stick(pf::GamepadAxis::TriggerRight) = (std::int16_t)(f % 2 ? 32767 : 0);
            xb->Held(pf::GamepadButton::X) = (f / 5) % 2 == 1;
            xb->Held(pf::GamepadButton::Start) = f >= 100 && f < 103;
        }
        cap.Frame(set, 1.0f / 60.0f);
        keys.clear();
        set.Feed(keys);
        live.push_back(Snapshot(keys));
    }
    set.CloseAll();
    PadRecorder rec = cap.Recorder();
    rec.End(kFrames, 4000);
    return rec.Capture().Write();
}

std::vector<FrameState> ReplayRun(const std::string& text, bool& ok) {
    ResetAll();
    std::vector<FrameState> out;
    PadSet set;
    PadStreamSession rp;
    std::string err;
    ok = rp.BeginReplayText(text, &err);
    if (!ok) { std::cerr << "  " << err << "\n"; return out; }
    std::vector<char> keys;
    for (int f = 0; f < kFrames; ++f) {
        rp.Frame(set, 1.0f / 60.0f);
        keys.clear();
        set.Feed(keys);
        out.push_back(Snapshot(keys));
    }
    rp.Stop(set);
    return out;
}

void Determinism() {
    PadRemapProfile prof;
    CHECK(ParsePadRemap("okayremap 1\n"
                        "device type playstation\nswap a b\ndeadzone left 0.05\ncurve left 1.7\nmap guide start\n"
                        "device usb 045e:0b12\ninvert ry\nsensitivity right 1.3\nmap rt lb\n", prof, nullptr));
    PadRemaps::Set(PadRemaps::Game, prof);

    std::vector<FrameState> live;
    const std::string text = LiveRun(live);
    CHECK((int)live.size() == kFrames);
    PadCapture cap;
    CHECK(PadCapture::Parse(text, cap, nullptr));
    CHECK(cap.ConnectCount() == 3 && cap.seed == 777 && cap.note == "scene=determinism");
    // the session did things: pads connected, buttons pressed, remapped values reached Input
    int connectedFrames = 0, bPresses = 0, lbFrames = 0;
    for (const FrameState& s : live) {
        if (s.connected[0]) ++connectedFrames;
        if (s.down[0] & (1u << Input::PadB)) ++bPresses;
        if (s.held[1] & (1u << Input::PadLB)) ++lbFrames;
    }
    CHECK(connectedFrames > 100 && bPresses > 5 && lbFrames > 50);

    for (int run = 0; run < 2; ++run) {
        bool ok = false;
        const std::vector<FrameState> rep = ReplayRun(text, ok);
        CHECK(ok && rep.size() == live.size());
        int firstDiff = -1;
        for (std::size_t i = 0; i < rep.size() && i < live.size(); ++i)
            if (!(rep[i] == live[i])) { firstDiff = (int)i; break; }
        CHECK(firstDiff == -1);
        if (firstDiff >= 0) std::cerr << "  run " << run << ": first different frame " << firstDiff << "\n";
    }
    PadRemaps::Reset();
}

} // namespace

int main() {
    RUN_SUITE("input_replay_determinism");
    Determinism();
    TEST_MAIN_RESULT();
}
