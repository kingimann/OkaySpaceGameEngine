// OkayInput's keyboard and mouse virtual output, its portable part (okayinput/src/VirtualOutput.cpp: the Windows key
// tables, Describe, ToWinInput, OutputRequested, KeyboardRules::From and the VirtualOutput controller with a FakeSink)
// against the OkayScript port (okayscript/engine/okayinput/virtual_output.okay through virtual_output_c.okay, compiled with
// `okayscript build --emit obj` and linked here).
//   - tables: every key code both ways (Canon, WinKeyFor), KeyFromWin for every virtual-key code with scan codes from the
//     table and random ones, extended or not; every kind of event described and turned into INPUT fields;
//   - the switch: random command lines and settings; keyboard rules from random profile lines (any byte, Pause, the
//     "either side" keys);
//   - the controller: random sessions on both sides (with and without a sink and a log): turning on and off, profiles,
//     pad frames with random held keys (twice, unknown, any byte), mouse buttons and movement (fractions, NaN,
//     infinities, huge), the wheel, pumping, releasing, the panic call, and low-level hook events (real, injected, ours
//     by the tag, every modifier, Ctrl+Alt+Pause, repeats, keys the profile names), the crash-handler release and the
//     close (the C++ destructor): after every call the same events reached the sink, the same log lines, the same hook
//     verdicts, held counts, keys and buttons down and counters.
// Our own code.
#include "c_abi.hpp"

#include <cmath>
#include "okay/Math/Vec2.hpp"
#include "okay/Math/Mathf.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Input/Haptics.hpp"
#include "okay/Input/InputHost.hpp"
#include "okay/Input/PadRemap.hpp"
#include "okay/Input/VirtualOutput.hpp"
#include "../../../okayinput/src/Input.cpp"
#include "../../../okayinput/src/PadRemap.cpp"
#include "../../../okayinput/src/VirtualOutput.cpp"
#include "../../../okayinput/src/DeviceModel.cpp"
#include "../../../okayinput/src/InputHost.cpp"
#include "../../../okayinput/src/GamepadInfo.cpp"
#include "../../../okayinput/src/Haptics.cpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <string>
#include <vector>

using namespace okay;
using namespace okay::vout;

static_assert(sizeof(WinKey) == 6 && sizeof(OutEvent) == 24 && sizeof(WinInput) == 24 && sizeof(HookKey) == 16 &&
              sizeof(HookCounts) == 64, "virtual_output.okay's structs have these layouts");

extern "C" {
OKAY_C uint8_t okay_input_vout_canon(uint8_t k);
OKAY_C bool okay_input_vout_win_key(uint8_t k, WinKey* out);
OKAY_C uint8_t okay_input_vout_key_from_win(uint16_t vk, uint16_t scan, bool ext);
OKAY_C uint64_t okay_input_vout_describe(const OutEvent* e, uint8_t* out, uint64_t room);
OKAY_C bool okay_input_vout_to_win(const OutEvent* e, WinInput* out);
OKAY_C bool okay_input_vout_requested(const uint8_t* a, uint64_t na, bool hasEnv, const uint8_t* env, uint64_t ne, uint8_t* out,
                                      uint64_t room);
OKAY_C uint64_t okay_input_vout_rules(const uint8_t* pairs, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_vout_new(bool hasSink, const uint8_t* name, uint64_t nn, bool hasLog);
OKAY_C void okay_input_vout_free(uint64_t h);
OKAY_C bool okay_input_vout_enable(uint64_t h, const uint8_t* why, uint64_t n);
OKAY_C bool okay_input_vout_disable(uint64_t h, const uint8_t* why, uint64_t n);
OKAY_C void okay_input_vout_set_rules(uint64_t h, const uint8_t* pairs, uint64_t np, const uint8_t* name, uint64_t nn);
OKAY_C void okay_input_vout_apply(uint64_t h, const uint8_t* keys, uint64_t nk, uint32_t mouse, float mx, float my);
OKAY_C void okay_input_vout_wheel(uint64_t h, int32_t n);
OKAY_C void okay_input_vout_pump(uint64_t h);
OKAY_C void okay_input_vout_release_all(uint64_t h, const uint8_t* why, uint64_t n);
OKAY_C void okay_input_vout_panic(uint64_t h);
OKAY_C int32_t okay_input_vout_hook_key(uint64_t h, const HookKey* k);
OKAY_C int32_t okay_input_vout_hook_mouse(uint64_t h, bool injected, uint64_t extra);
OKAY_C int32_t okay_input_vout_held(uint64_t h, uint8_t key);
OKAY_C uint32_t okay_input_vout_mouse_down(uint64_t h);
OKAY_C bool okay_input_vout_key_down(uint64_t h, uint8_t key);
OKAY_C bool okay_input_vout_any_held(uint64_t h);
OKAY_C bool okay_input_vout_would_swallow(uint64_t h, uint8_t key);
OKAY_C bool okay_input_vout_enabled(uint64_t h);
OKAY_C void okay_input_vout_counts(uint64_t h, HookCounts* out);
OKAY_C void okay_input_vout_emergency(uint64_t h);
OKAY_C void okay_input_vout_close(uint64_t h);
OKAY_C uint64_t okay_input_vout_take(uint64_t h, uint8_t* out, uint64_t room);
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

std::string WinKeyText(bool ok, const WinKey& k) {
    return ok ? std::to_string(k.scan) + " " + std::to_string(k.extended) + " " + std::to_string(k.vk) : "none";
}
std::string WinInputText(bool ok, const WinInput& w) {
    if (!ok) return "none";
    return std::to_string(w.type) + " " + std::to_string(w.wVk) + " " + std::to_string(w.wScan) + " " + std::to_string(w.flags) +
           " " + std::to_string(w.dx) + " " + std::to_string(w.dy) + " " + std::to_string(w.mouseData);
}
std::string RulesText(const KeyboardRules& r) {
    std::string s;
    for (int k = 0; k < 256; ++k) {
        if (!r.block[k] && !r.mapTo[k]) continue;
        s += std::to_string(k) + (r.block[k] ? "1" : "0") + " " + std::to_string((int)(uint8_t)r.mapTo[k]) + "\n";
    }
    return s + (r.Any() ? "any" : "none");
}
OutEvent RandEvent(InputRandom& r) {
    OutEvent e;
    e.kind = (OutKind)r.Below(6);
    e.key = (char)(uint8_t)r.Below(256);
    e.button = (int)r.Below(8) - 1;
    e.dx = r.Below(4) == 0 ? 0 : (int)r.Below(4001) - 2000;
    e.dy = r.Below(4) == 0 ? 0 : (int)r.Below(4001) - 2000;
    e.wheel = r.Below(4) == 0 ? 0 : (int)r.Below(201) - 100;
    e.repeat = r.Below(3) == 0;
    return e;
}
uint16_t RandVk(InputRandom& r) {
    static const std::vector<uint16_t> kVk = {0x03, 0x10, 0x11, 0x12, 0x13, 0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0x41, 0x5A,
                                              0x30, 0x20, 0x0D, 0x26, 0x70, 0x7B, 0x2D, 0x60, 0x6F, 0x90, 0x91, 0x5B, 0x5D, 0xBA};
    return r.Below(3) ? Pick(r, kVk) : (uint16_t)r.Below(256);
}
uint16_t RandScan(InputRandom& r) {
    static const std::vector<uint16_t> kScan = {0, 0x1E, 0x39, 0x1C, 0x1D, 0x38, 0x2A, 0x36, 0x45, 0x48, 0x4B, 0x52, 0x53,
                                                0x35, 0x37, 0x46, 0x5B, 0x5D, 0x01, 0x3B};
    return r.Below(4) ? Pick(r, kScan) : (uint16_t)r.Below(512);
}

void ComparePure(int& compared, int& bad) {
    InputRandom r(0x7AB1Eu);
    for (int k = 0; k < 256; ++k) {
        WinKey a, b;
        const bool okA = WinKeyFor((char)k, a);
        const bool okB = okay_input_vout_win_key((uint8_t)k, &b);
        compared += 2;
        if (!SameTextShown(WinKeyText(okA, a), WinKeyText(okB, b), "win key", k)) ++bad;
        if (!SameIntShown((uint8_t)Canon((char)k), okay_input_vout_canon((uint8_t)k), "canon", k)) ++bad;
    }
    for (int i = 0; i < 20000; ++i) {
        const uint16_t vk = RandVk(r);
        const uint16_t scan = RandScan(r);
        const bool ext = r.Below(2) == 0;
        ++compared;
        if (!SameIntShown((uint8_t)KeyFromWin(vk, scan, ext), okay_input_vout_key_from_win(vk, scan, ext), "key from win", i)) ++bad;
    }
    for (int i = 0; i < 20000; ++i) {
        const OutEvent e = RandEvent(r);
        compared += 2;
        if (!SameTextShown(Describe(e), Text([&](uint8_t* b, uint64_t n) { return okay_input_vout_describe(&e, b, n); }), "describe", i))
            ++bad;
        WinInput a, b;
        const bool okA = ToWinInput(e, a);
        const bool okB = okay_input_vout_to_win(&e, &b);
        if (!SameTextShown(WinInputText(okA, a), WinInputText(okB, b), "to win", i)) ++bad;
    }
    static const std::vector<std::string> kArgs = {"--virtual-output", "--virtual-output=1", "-v", "game.okscene", "--VIRTUAL-OUTPUT",
                                                   "--virtual-outpu", "x", "--virtual-output "};
    static const std::vector<std::string> kEnv = {"1", "0", "", "11", "1 ", " 1", "yes", std::string("1\0x", 3)};
    for (int i = 0; i < 4000; ++i) {
        std::vector<std::string> args;
        std::string joined;
        for (uint32_t k = 0, n = r.Below(4); k < n; ++k) {
            args.push_back(Pick(r, kArgs));
            if (k) joined += "\n";
            joined += args.back();
        }
        const bool hasEnv = r.Below(2) == 0;
        const std::string env = Pick(r, kEnv);
        std::string whyA;
        const bool a = OutputRequested(args, hasEnv ? env.c_str() : nullptr, &whyA);
        std::string why(96, '\0');
        const bool b = okay_input_vout_requested(U(joined), joined.size(), hasEnv, U(env), env.size(), (uint8_t*)&why[0], why.size());
        why = b ? why.substr(0, why.find('\0')) : "";
        compared += 2;
        if (!SameIntShown(a, b, "requested", i)) ++bad;
        if (!SameTextShown(a ? whyA : "", why, "requested why", i)) ++bad;
    }
    for (int i = 0; i < 6000; ++i) {
        PadRemapProfile p;
        std::string pairs;
        static const std::vector<uint8_t> kKeys = {0, 16, 17, 150, 146, 147, 148, 149, 151, 152, 173, 'a', 'A', 'z', '\n', '\r',
                                                   ' ', 1, 2, 3, 4, 128, 153, 175, 176, 255, '!', '~', '-'};
        for (uint32_t k = 0, n = r.Below(6); k < n; ++k) {
            KeyboardRule rule;
            rule.from = (char)(r.Below(3) ? Pick(r, kKeys) : (uint8_t)r.Below(256));
            rule.to = (char)(r.Below(3) == 0 ? 0 : r.Below(3) ? Pick(r, kKeys) : (uint8_t)r.Below(256));
            p.keyboard.push_back(rule);
            pairs += rule.from;
            pairs += rule.to;
        }
        ++compared;
        if (!SameTextShown(RulesText(KeyboardRules::From(p)),
                           Text([&](uint8_t* b, uint64_t n) { return okay_input_vout_rules(U(pairs), pairs.size(), b, n); }), "rules", i))
            ++bad;
    }
}

// ---- the controller ----------------------------------------------------------------------------------------------

std::string EventLine(const OutEvent& e) { return "e " + Describe(e) + "\n"; }

std::string State(VirtualOutput& v) {
    std::string s = std::string(v.Enabled() ? "on" : "off") + " mouse " + std::to_string(v.MouseDown()) + (v.AnyHeld() ? " held" : "");
    for (int k = 0; k < 256; ++k) {
        const int n = v.HeldCount((char)k);
        const bool d = v.KeyDown((char)k);
        const bool w = v.WouldSwallow((char)k);
        if (n || d || w) s += " " + std::to_string(k) + ":" + std::to_string(n) + (d ? "d" : "") + (w ? "w" : "");
    }
    const HookCounts c = v.Counts();
    for (uint64_t x : {c.realKeys, c.ourKeys, c.otherInjectedKeys, c.swallowed, c.panics, c.realMouse, c.ourMouse, c.otherInjectedMouse})
        s += " " + std::to_string(x);
    return s;
}
std::string StateO(uint64_t h) {
    std::string s = std::string(okay_input_vout_enabled(h) ? "on" : "off") + " mouse " + std::to_string(okay_input_vout_mouse_down(h)) +
                    (okay_input_vout_any_held(h) ? " held" : "");
    for (int k = 0; k < 256; ++k) {
        const int n = okay_input_vout_held(h, (uint8_t)k);
        const bool d = okay_input_vout_key_down(h, (uint8_t)k);
        const bool w = okay_input_vout_would_swallow(h, (uint8_t)k);
        if (n || d || w) s += " " + std::to_string(k) + ":" + std::to_string(n) + (d ? "d" : "") + (w ? "w" : "");
    }
    HookCounts c{};
    okay_input_vout_counts(h, &c);
    for (uint64_t x : {c.realKeys, c.ourKeys, c.otherInjectedKeys, c.swallowed, c.panics, c.realMouse, c.ourMouse, c.otherInjectedMouse})
        s += " " + std::to_string(x);
    return s;
}

float Move(InputRandom& r) {
    switch (r.Below(20)) {
    case 0: return std::numeric_limits<float>::quiet_NaN();
    case 1: return std::numeric_limits<float>::infinity();
    case 2: return -1e30f;
    case 3: return 5000.0f;
    case 4: return 0.0f;
    default: return RandIn(r, -6.0f, 6.0f);
    }
}
// The hook event of a key a session cares about.
HookKey RandHook(InputRandom& r) {
    static const std::vector<std::pair<uint16_t, uint16_t>> kKeys = {
        {0x41, 0x1E}, {0x57, 0x11}, {0x20, 0x39}, {0x0D, 0x1C}, {0xA0, 0x2A}, {0xA1, 0x36}, {0xA2, 0x1D}, {0xA3, 0x1D},
        {0xA4, 0x38}, {0xA5, 0x38}, {0x10, 0}, {0x11, 0}, {0x12, 0}, {0x13, 0}, {0x03, 0x46}, {0x26, 0x48}, {0x70, 0x3B},
        {0x5B, 0x5B}, {0xE8, 0}, {0x31, 0x02}};
    HookKey k;
    const auto& p = Pick(r, kKeys);
    k.vkCode = p.first;
    k.scan = p.second;
    k.extended = (p.first == 0xA3 || p.first == 0xA5 || p.first == 0x26 || p.first == 0x5B) ? r.Below(8) != 0 : r.Below(8) == 0;
    k.up = r.Below(2) == 0;
    k.injected = r.Below(8) == 0;
    k.extraInfo = r.Below(8) == 0 ? kTag : r.Below(8) == 0 ? (uintptr_t)r.Below(1000) : 0;
    return k;
}

void CompareController(int& compared, int& bad) {
    InputRandom r(0x0CC0u);
    static const std::vector<uint8_t> kHeld = {'a', 'A', 'w', 's', 'd', ' ', '\r', '\n', 16, 17, 150, 146, 147, 148, 1, 2, 3, 4,
                                               128, 173, 175, 176, 0, '!', 255, '1'};
    int events = 0;
    for (int i = 0; i < 1500; ++i) {
        const bool hasSink = r.Below(6) != 0;
        const bool hasLog = r.Below(4) != 0;
        FakeSink sink;
        std::string traceC;
        sink.onEvent = [&](const OutEvent& e) { traceC += EventLine(e); ++events; };
        auto v = std::make_unique<VirtualOutput>(hasSink ? &sink : nullptr);
        if (hasLog) v->SetLog([&](const std::string& s) { traceC += "l " + s + "\n"; });
        const std::string sinkName = sink.Name();
        const uint64_t h = okay_input_vout_new(hasSink, U(sinkName), sinkName.size(), hasLog);
        for (int step = 0, n = 10 + (int)r.Below(60); step < n; ++step) {
            const uint32_t what = r.Below(30);
            std::string answer, answerO;
            if (what == 0) {
                const std::string why = r.Below(2) ? "the --virtual-output flag" : "";
                answer = std::to_string(v->Enable(why));
                answerO = std::to_string(okay_input_vout_enable(h, U(why), why.size()));
            } else if (what == 1 && r.Below(3) == 0) {
                const std::string why = "test";
                answer = std::to_string(v->Disable(why));
                answerO = std::to_string(okay_input_vout_disable(h, U(why), why.size()));
            } else if (what == 2 && r.Below(2) == 0) {
                PadRemapProfile p;
                std::string pairs;
                for (uint32_t k = 0, m = r.Below(5); k < m; ++k) {
                    KeyboardRule rule;
                    rule.from = (char)Pick(r, kHeld);
                    rule.to = (char)(r.Below(3) == 0 ? 0 : Pick(r, kHeld));
                    p.keyboard.push_back(rule);
                    pairs += rule.from;
                    pairs += rule.to;
                }
                const std::string name = r.Below(2) ? "Desktop" : "";
                v->SetRules(KeyboardRules::From(p), name);
                okay_input_vout_set_rules(h, U(pairs), pairs.size(), U(name), name.size());
            } else if (what < 14) {
                std::vector<char> keys;
                std::string bytes;
                for (uint32_t k = 0, m = r.Below(5); k < m; ++k) {
                    keys.push_back((char)Pick(r, kHeld));
                    bytes += keys.back();
                }
                const uint32_t mouse = r.Below(3) ? r.Below(8) : (uint32_t)r.Next();
                const float mx = Move(r);
                const float my = Move(r);
                v->ApplyPadFrame(keys, mouse, Vec2{mx, my});
                okay_input_vout_apply(h, U(bytes), bytes.size(), mouse, mx, my);
            } else if (what == 14) {
                const int notches = (int)r.Below(7) - 3;
                v->Wheel(notches);
                okay_input_vout_wheel(h, notches);
            } else if (what == 15) {
                v->Pump();
                okay_input_vout_pump(h);
            } else if (what == 16) {
                const std::string why = r.Below(2) ? "focus lost" : "";
                v->ReleaseAll(why);
                okay_input_vout_release_all(h, U(why), why.size());
            } else if (what == 17 && r.Below(3) == 0) {
                v->Panic();
                okay_input_vout_panic(h);
            } else if (what == 18) {
                v->EmergencyRelease();
                okay_input_vout_emergency(h);
            } else if (what == 19) {
                const bool injected = r.Below(3) == 0;
                const uintptr_t extra = r.Below(4) == 0 ? kTag : 0;
                answer = std::to_string((int)v->OnHookMouse(HookMouse{injected, extra}));
                answerO = std::to_string(okay_input_vout_hook_mouse(h, injected, extra));
            } else {
                const HookKey k = RandHook(r);
                answer = std::to_string((int)v->OnHookKey(k));
                answerO = std::to_string(okay_input_vout_hook_key(h, &k));
            }
            compared += 3;
            if (!SameTextShown(answer, answerO, "answer", i * 100 + step)) ++bad;
            if (!SameTextShown(State(*v), StateO(h), "state", i * 100 + step)) ++bad;
            if (!SameTextShown(traceC, Text([&](uint8_t* b, uint64_t n) { return okay_input_vout_take(h, b, n); }), "sent and logged", i * 100 + step))
                ++bad;
            traceC.clear();
        }
        // The end: the destructor's release (the port's close).
        v.reset();
        okay_input_vout_close(h);
        ++compared;
        if (!SameTextShown(traceC, Text([&](uint8_t* b, uint64_t n) { return okay_input_vout_take(h, b, n); }), "closing", i)) ++bad;
        okay_input_vout_free(h);
    }
    std::printf("events sent: %d\n", events);
}

void Timing() {
    if (!TimingWanted()) return;
    InputRandom r(0x99u);
    FakeSink sink;
    VirtualOutput v(&sink);
    v.Enable("timing");
    const uint64_t h = okay_input_vout_new(true, U(std::string("fake")), 4, false);
    okay_input_vout_enable(h, U(std::string("t")), 1);
    std::vector<std::vector<char>> frames;
    for (int i = 0; i < 1000; ++i) {
        std::vector<char> k;
        for (uint32_t j = 0, n = r.Below(4); j < n; ++j) k.push_back("wasd "[r.Below(5)]);
        frames.push_back(k);
    }
    const double c = BestSeconds([&]() { for (const auto& f : frames) v.ApplyPadFrame(f, 1, Vec2{0.5f, -0.25f}); sink.events.clear(); });
    const double o = BestSeconds([&]() {
        for (const auto& f : frames) okay_input_vout_apply(h, (const uint8_t*)f.data(), f.size(), 1, 0.5f, -0.25f);
        Text([&](uint8_t* b, uint64_t n) { return okay_input_vout_take(h, b, n); });
    });
    TimingLine("pad frame", c, o, double(frames.size()), "frame");
    okay_input_vout_free(h);
}

}  // namespace

int main() {
    int compared = 0, bad = 0;
    ComparePure(compared, bad);
    ReportCount("tables, events, rules", compared, bad);
    compared = bad = 0;
    CompareController(compared, bad);
    ReportCount("controller", compared, bad);
    Timing();
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return 0;
}
