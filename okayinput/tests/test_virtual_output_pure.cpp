// OkayInput stage 6 (docs/engine/input_plan.md section 13.5): virtual output's pure logic, linked against okay_input alone.
//  1. the Windows key tables (scan code, extended flag, virtual-key code, both ways) and the INPUT fields SendInput gets;
//  2. off by default, and the only things that turn it on (the flag and the setting);
//  3. our tag and the loop guard: an event carrying it is never read back, never swallowed, never a panic;
//  4. held counts (two owners of one key), mouse buttons, sub-pixel movement, and release on stop, on a profile change, on
//     the panic hotkey, by the guard object and by the crash path;
//  5. the swallow decision: only keys the profile names, only while on, never Pause, a release only after its press;
//  6. the profile's keyboard-map / keyboard-block lines (read, write, errors).
// Expected values were worked out by hand from Microsoft's scan code and virtual-key tables and from the headers; our own test.
#include "test_framework.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Input/PadRemap.hpp"
#include "okay/Input/VirtualOutput.hpp"
#include <cstring>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace okay;
using namespace okay::vout;

namespace {

vout::HookKey Real(char key, bool up = false) {
    WinKey wk;
    WinKeyFor(key, wk);
    HookKey h;
    h.vkCode = wk.vk; h.scan = wk.scan; h.extended = wk.extended; h.up = up;
    return h;
}
HookKey Vk(std::uint16_t v, bool up = false) { HookKey h; h.vkCode = v; h.up = up; return h; }
HookKey Ours(char key, bool up = false) { HookKey h = Real(key, up); h.injected = true; h.extraInfo = kTag; return h; }

int CountKind(const FakeSink& s, OutKind k, char key) {
    int n = 0;
    for (const OutEvent& e : s.events) if (e.kind == k && e.key == key) ++n;
    return n;
}

void Tables() {
    RUN_SUITE("Windows key tables");
    WinKey wk;
    CHECK(WinKeyFor('a', wk) && wk.scan == 0x1E && !wk.extended && wk.vk == 0x41);
    CHECK(WinKeyFor('A', wk) && wk.scan == 0x1E);   // upper case is the same key
    CHECK(WinKeyFor('1', wk) && wk.scan == 0x02 && wk.vk == '1');
    CHECK(WinKeyFor('0', wk) && wk.scan == 0x0B);
    CHECK(WinKeyFor(' ', wk) && wk.scan == 0x39 && wk.vk == 0x20);
    CHECK(WinKeyFor('\r', wk) && wk.scan == 0x1C && !wk.extended && wk.vk == 0x0D);
    CHECK(WinKeyFor((char)27, wk) && wk.scan == 0x01 && wk.vk == 0x1B);
    CHECK(WinKeyFor(Input::KeyUp, wk) && wk.scan == 0x48 && wk.extended && wk.vk == 0x26);
    CHECK(WinKeyFor(Input::KeyRight, wk) && wk.scan == 0x4D && wk.extended && wk.vk == 0x27);
    CHECK(WinKeyFor(Input::KeyF(1), wk) && wk.scan == 0x3B && wk.vk == 0x70);
    CHECK(WinKeyFor(Input::KeyF(11), wk) && wk.scan == 0x57 && wk.vk == 0x7A);
    CHECK(WinKeyFor(Input::KeyF(12), wk) && wk.scan == 0x58 && wk.vk == 0x7B);
    CHECK(WinKeyFor(Input::KeyRCtrl, wk) && wk.scan == 0x1D && wk.extended && wk.vk == 0xA3);
    CHECK(WinKeyFor(Input::KeyLCtrl, wk) && wk.scan == 0x1D && !wk.extended && wk.vk == 0xA2);
    CHECK(WinKeyFor(Input::KeyRAlt, wk) && wk.scan == 0x38 && wk.extended && wk.vk == 0xA5);
    CHECK(WinKeyFor(Input::KeyKpEnter, wk) && wk.scan == 0x1C && wk.extended && wk.vk == 0x0D);
    CHECK(WinKeyFor(Input::KeyKp(7), wk) && wk.scan == 0x47 && !wk.extended && wk.vk == 0x67);
    CHECK(WinKeyFor(Input::KeyHome, wk) && wk.scan == 0x47 && wk.extended && wk.vk == 0x24);
    CHECK(WinKeyFor(Input::KeyKpDivide, wk) && wk.scan == 0x35 && wk.extended);
    CHECK(WinKeyFor('/', wk) && wk.scan == 0x35 && !wk.extended && wk.vk == 0xBF);
    CHECK(WinKeyFor(Input::KeyNumLock, wk) && wk.scan == 0x45 && wk.extended && wk.vk == 0x90);
    CHECK(WinKeyFor(Input::KeyPause, wk) && wk.scan == 0 && wk.vk == 0x13);
    CHECK(WinKeyFor(Input::KeyCmd, wk) && wk.scan == 0x5B && wk.extended && wk.vk == 0x5B);
    // the "either side" codes send the left key
    CHECK(WinKeyFor(Input::KeyShift, wk) && wk.scan == 0x2A && wk.vk == 0xA0);
    CHECK(WinKeyFor(Input::KeyCtrl, wk) && wk.vk == 0xA2);
    CHECK(WinKeyFor(Input::KeyAlt, wk) && wk.vk == 0xA4);
    CHECK(Canon(Input::KeyShift) == Input::KeyLShift && Canon('Q') == 'q' && Canon('\n') == '\r');
    CHECK(!WinKeyFor(0, wk));
    CHECK(!WinKeyFor((char)200, wk));

    // Every key name Input knows has a Windows key; every row reads back to itself; no two keys share a scan code.
    // Every key Input has a name for (KeyName / KeyToken reads back through KeyFromName to the same code).
    int missing = 0, named = 0;
    for (int c = 1; c < 256; ++c) {
        const char k = (char)c;
        const std::string t = KeyToken(k);
        if (t.empty() || (k >= 'A' && k <= 'Z') || !Input::IsKnownKeyName(t) || Input::KeyFromName(t) != k) continue;
        // One character: a key only when it is on a key without Shift ('!' is Shift+1, not a key of its own; such symbols
        // are not sent, see VirtualOutput.hpp). Any other code reads as itself and is not a key.
        if (t.size() == 1 && !std::strchr("abcdefghijklmnopqrstuvwxyz0123456789-=[]\\;',./`", t[0])) continue;
        ++named;
        if (!WinKeyFor(k, wk)) { ++missing; std::cout << "  no Windows key for " << t << "\n"; }
    }
    for (const char* n : {"shift", "ctrl", "alt", "cmd"}) if (!WinKeyFor(Input::KeyFromName(n), wk)) ++missing;
    CHECK(named == 106);   // the 103 table rows plus the either-side Shift, Ctrl and Alt
    CHECK(missing == 0);
    for (char c = 'a'; c <= 'z'; ++c) CHECK(WinKeyFor(c, wk));
    for (char c = '0'; c <= '9'; ++c) CHECK(WinKeyFor(c, wk));
    std::set<std::pair<int, bool>> scans;
    std::set<int> vks;
    int rows = 0, roundTrip = 0, dupScan = 0;
    for (int c = 1; c < 256; ++c) {
        const char k = (char)c;
        if (Canon(k) != k || !WinKeyFor(k, wk)) continue;
        ++rows;
        if (KeyFromWin(wk.vk, wk.scan, wk.extended) == k) ++roundTrip;
        else std::cout << "  key " << c << " reads back as " << (int)(unsigned char)KeyFromWin(wk.vk, wk.scan, wk.extended) << "\n";
        if (wk.scan && !scans.insert({wk.scan, wk.extended}).second) ++dupScan;
    }
    CHECK(rows == 103);
    CHECK(roundTrip == rows);
    CHECK(dupScan == 0);
    // what a hook reports
    CHECK(KeyFromWin(0x13, 0x45, false) == Input::KeyPause);
    CHECK(KeyFromWin(0x03, 0x46, true) == Input::KeyPause);    // Ctrl+Pause arrives as VK_CANCEL
    CHECK(KeyFromWin(0x10, 0, false) == Input::KeyLShift);     // an unsided VK_SHIFT from another program
    CHECK(KeyFromWin(0x41, 0, false) == 'a');                  // no scan code: by virtual key
    CHECK(KeyFromWin(0xA3, 0x1D, true) == Input::KeyRCtrl);
    CHECK(KeyFromWin(0x24, 0x47, true) == Input::KeyHome);
    CHECK(KeyFromWin(0x67, 0x47, false) == Input::KeyKp(7));
    CHECK(KeyFromWin(0xFF, 0x00, false) == 0);
}

void Inputs() {
    RUN_SUITE("events to SendInput's INPUT fields");
    WinInput w;
    CHECK(ToWinInput(OutEvent::Key('a', true), w) && w.type == 1 && w.wScan == 0x1E && w.wVk == 0 && w.flags == 0x0008);
    CHECK(ToWinInput(OutEvent::Key('a', false), w) && w.flags == (0x0008u | 0x0002u));
    CHECK(ToWinInput(OutEvent::Key(Input::KeyUp, true), w) && w.wScan == 0x48 && w.flags == (0x0008u | 0x0001u));
    CHECK(ToWinInput(OutEvent::Key(Input::KeyUp, false), w) && w.flags == (0x0008u | 0x0001u | 0x0002u));
    CHECK(ToWinInput(OutEvent::Key(Input::KeyPause, true), w) && w.wVk == 0x13 && w.wScan == 0 && w.flags == 0);
    CHECK(ToWinInput(OutEvent::Key(Input::KeyPause, false), w) && w.flags == 0x0002u);
    CHECK(!ToWinInput(OutEvent::Key(0, true), w));
    CHECK(ToWinInput(OutEvent::Button(0, true), w) && w.type == 0 && w.flags == 0x0002u && w.mouseData == 0);
    CHECK(ToWinInput(OutEvent::Button(0, false), w) && w.flags == 0x0004u);
    CHECK(ToWinInput(OutEvent::Button(1, true), w) && w.flags == 0x0008u);
    CHECK(ToWinInput(OutEvent::Button(1, false), w) && w.flags == 0x0010u);
    CHECK(ToWinInput(OutEvent::Button(2, true), w) && w.flags == 0x0020u);
    CHECK(ToWinInput(OutEvent::Button(2, false), w) && w.flags == 0x0040u);
    CHECK(ToWinInput(OutEvent::Button(3, true), w) && w.flags == 0x0080u && w.mouseData == 1);
    CHECK(ToWinInput(OutEvent::Button(4, false), w) && w.flags == 0x0100u && w.mouseData == 2);
    CHECK(!ToWinInput(OutEvent::Button(5, true), w));
    CHECK(ToWinInput(OutEvent::MoveBy(12, -3), w) && w.type == 0 && w.flags == 0x0001u && w.dx == 12 && w.dy == -3);
    CHECK(!ToWinInput(OutEvent::MoveBy(0, 0), w));
    CHECK(ToWinInput(OutEvent::WheelBy(-2), w) && w.flags == 0x0800u && w.mouseData == -240);
    CHECK(!ToWinInput(OutEvent::WheelBy(0), w));
    CHECK(Describe(OutEvent::Key(' ', true)) == "key down space (scan 0x39)");
    CHECK(Describe(OutEvent::Key(Input::KeyUp, false)) == "key up up (scan E0 0x48)");
    CHECK(Describe(OutEvent::Key(Input::KeyPause, true)) == "key down pause (vk 0x13)");
    CHECK(Describe(OutEvent::Key((char)27, true, true)) == "key repeat escape (scan 0x01)");
    CHECK(Describe(OutEvent::Button(1, false)) == "button up right");
    CHECK(Describe(OutEvent::MoveBy(10, 0)) == "move +10 +0");
    CHECK(Describe(OutEvent::WheelBy(-1)) == "wheel -1");
}

void Switch() {
    RUN_SUITE("off by default; only the flag or the setting turns it on");
    std::string why;
    CHECK(!OutputRequested({}, nullptr, &why));
    CHECK(!OutputRequested({"--map", "x.okayremap"}, nullptr));
    CHECK(OutputRequested({"--map", "x", "--virtual-output"}, nullptr, &why) && why.find("--virtual-output") != std::string::npos);
    CHECK(OutputRequested({}, "1", &why) && why.find("OKAY_INPUT_VIRTUAL_OUTPUT=1") != std::string::npos);
    CHECK(!OutputRequested({}, "0"));
    CHECK(!OutputRequested({}, "yes"));
    CHECK(!OutputRequested({}, ""));
    CHECK(!OutputRequested({"--virtual-outputs"}, nullptr));
    FakeSink s;
    std::vector<std::string> log;   // before the controller: its destructor still logs
    VirtualOutput vo(&s);
    CHECK(!vo.Enabled());
    vo.ApplyPadFrame({' ', 'w'}, 1u, Vec2{30.0f, 0.0f});
    vo.Wheel(1);
    vo.Pump();
    CHECK(s.events.empty());
    CHECK(vo.HeldCount(' ') == 0 && !vo.AnyHeld());
    vo.SetLog([&](const std::string& l) { log.push_back(l); });
    CHECK(vo.Enable("test"));
    CHECK(!vo.Enable("again"));
    CHECK(log.size() == 1 && log[0].find("virtual output ON (test)") != std::string::npos && log[0].find("Ctrl+Alt+Pause") != std::string::npos);
    CHECK(vo.Disable("done"));
    CHECK(!vo.Disable("again"));
    CHECK(log.size() == 2 && log[1].find("virtual output OFF (done)") != std::string::npos);
}

void HeldCounts() {
    RUN_SUITE("held counts, mouse buttons and movement");
    FakeSink s;
    VirtualOutput vo(&s);
    vo.Enable("test");
    vo.ApplyPadFrame({' ', ' '}, 0, Vec2{});   // two mappings press Space
    CHECK(s.events.size() == 1 && s.events[0] == OutEvent::Key(' ', true));
    CHECK(vo.HeldCount(' ') == 2 && vo.KeyDown(' '));
    vo.ApplyPadFrame({' '}, 0, Vec2{});        // one lets go: still held, nothing sent
    CHECK(s.events.size() == 1 && vo.HeldCount(' ') == 1 && vo.KeyDown(' '));
    vo.ApplyPadFrame({}, 0, Vec2{});           // both let go
    CHECK(s.events.size() == 2 && s.events[1] == OutEvent::Key(' ', false) && !vo.KeyDown(' '));
    s.events.clear();
    vo.ApplyPadFrame({'W', 'w'}, 0, Vec2{});   // upper and lower case are one key
    CHECK(s.events.size() == 1 && s.events[0] == OutEvent::Key('w', true) && vo.HeldCount('w') == 2);
    vo.ApplyPadFrame({Input::KeyShift, Input::KeyLShift}, 0, Vec2{});   // Shift and Left Shift are one Windows key
    CHECK(vo.HeldCount(Input::KeyLShift) == 2 && CountKind(s, OutKind::KeyDown, Input::KeyLShift) == 1);
    CHECK(CountKind(s, OutKind::KeyUp, 'w') == 1);
    vo.ApplyPadFrame({}, 0, Vec2{});
    s.events.clear();
    vo.ApplyPadFrame({(char)200}, 0, Vec2{});  // a code with no Windows key is not held
    CHECK(s.events.empty() && vo.HeldCount((char)200) == 0);
    // mouse buttons follow the bits
    vo.ApplyPadFrame({}, 0x1u | 0x8u, Vec2{});
    CHECK(s.events.size() == 2 && s.events[0] == OutEvent::Button(0, true) && s.events[1] == OutEvent::Button(3, true));
    CHECK(vo.MouseDown() == 0x9u);
    vo.ApplyPadFrame({}, 0x8u, Vec2{});
    CHECK(s.events.size() == 3 && s.events[2] == OutEvent::Button(0, false) && vo.MouseDown() == 0x8u);
    vo.ApplyPadFrame({}, 0x8u | 0x40u, Vec2{});   // bits past "forward" are ignored
    CHECK(s.events.size() == 3);
    vo.ApplyPadFrame({}, 0, Vec2{});
    s.events.clear();
    // movement: whole pixels go out, the rest is kept
    vo.ApplyPadFrame({}, 0, Vec2{0.4f, 0.0f});
    vo.ApplyPadFrame({}, 0, Vec2{0.4f, 0.0f});
    CHECK(s.events.empty());
    vo.ApplyPadFrame({}, 0, Vec2{0.4f, -1.5f});
    CHECK(s.events.size() == 1 && s.events[0] == OutEvent::MoveBy(1, -1));
    vo.ApplyPadFrame({}, 0, Vec2{0.0f, -0.6f});
    CHECK(s.events.size() == 2 && s.events[1] == OutEvent::MoveBy(0, -1));
    vo.ApplyPadFrame({}, 0, Vec2{1e30f, 0.0f});   // capped
    CHECK(s.events.size() == 3 && s.events[2].dx == 4096);
    vo.Wheel(2);
    CHECK(s.events.size() == 4 && s.events[3] == OutEvent::WheelBy(2));
    vo.Wheel(0);
    CHECK(s.events.size() == 4);
}

void Release() {
    RUN_SUITE("everything is released on stop, profile change, panic, the guard and a crash");
    FakeSink s;
    std::vector<std::string> log;
    {
        VirtualOutput vo(&s);
        vo.SetLog([&](const std::string& l) { log.push_back(l); });
        vo.Enable("test");
        vo.ApplyPadFrame({'a', Input::KeyUp}, 0x2u, Vec2{});
        CHECK(vo.AnyHeld() && s.events.size() == 3);
        // stop
        s.events.clear();
        vo.Disable("stop");
        CHECK(!vo.AnyHeld() && !vo.Enabled());
        CHECK(CountKind(s, OutKind::KeyUp, 'a') == 1 && CountKind(s, OutKind::KeyUp, Input::KeyUp) == 1);
        CHECK(s.events.size() == 3 && s.events.back() == OutEvent::Button(1, false));
        CHECK(vo.HeldCount('a') == 0);
        // a profile change
        vo.Enable("again");
        vo.ApplyPadFrame({'a'}, 0, Vec2{});
        s.events.clear();
        log.clear();
        vo.SetRules(KeyboardRules(), "second");
        CHECK(s.events.size() == 1 && s.events[0] == OutEvent::Key('a', false));
        CHECK(vo.Enabled());   // a profile change keeps the switch
        bool saidRelease = false, saidProfile = false;
        for (const std::string& l : log) {
            if (l.find("profile change") != std::string::npos) saidRelease = true;
            if (l.find("profile \"second\"") != std::string::npos) saidProfile = true;
        }
        CHECK(saidRelease && saidProfile);
        // the next frame presses again
        vo.ApplyPadFrame({'a'}, 0, Vec2{});
        CHECK(s.events.size() == 2 && s.events[1] == OutEvent::Key('a', true));
        // ReleaseAll keeps the switch on
        vo.ReleaseAll("test");
        CHECK(s.events.size() == 3 && s.events[2] == OutEvent::Key('a', false) && vo.Enabled());
        // the panic action called directly
        vo.ApplyPadFrame({'b'}, 0x1u, Vec2{});
        s.events.clear();
        vo.Panic();
        CHECK(!vo.Enabled() && !vo.AnyHeld());
        CHECK(s.events.size() == 2 && CountKind(s, OutKind::KeyUp, 'b') == 1);
        CHECK(vo.Counts().panics == 1);
        // the guard: leaving the scope releases what is still held
        vo.Enable("guard");
        vo.ApplyPadFrame({'c'}, 0, Vec2{});
        s.events.clear();
    }
    CHECK(s.events.size() == 1 && s.events[0] == OutEvent::Key('c', false));
    // the crash path: no lock, straight to the sink
    FakeSink s2;
    VirtualOutput vo2(&s2);
    vo2.Enable("crash");
    vo2.ApplyPadFrame({'x', 'y'}, 0x4u, Vec2{});
    s2.events.clear();
    vo2.EmergencyRelease();
    CHECK(!vo2.Enabled() && !vo2.AnyHeld());
    CHECK(s2.events.size() == 3 && CountKind(s2, OutKind::KeyUp, 'x') == 1 && CountKind(s2, OutKind::KeyUp, 'y') == 1);
    vo2.EmergencyRelease();   // twice is harmless
    CHECK(s2.events.size() == 3);
}

void PanicHotkey() {
    RUN_SUITE("the panic hotkey Ctrl+Alt+Pause");
    FakeSink s;
    std::vector<std::string> log;
    VirtualOutput vo(&s);
    vo.SetLog([&](const std::string& l) { log.push_back(l); });
    KeyboardRules r;
    r.block[(unsigned char)Input::KeyLCtrl] = true;   // even a profile that blocks Ctrl cannot stop the hotkey
    vo.SetRules(r, "p");
    vo.Enable("test");
    vo.ApplyPadFrame({' '}, 0x1u, Vec2{});
    s.events.clear();
    // Pause alone, and Ctrl+Pause, do nothing and pass
    CHECK(vo.OnHookKey(Vk(0x13)) == HookVerdict::Pass);
    CHECK(vo.OnHookKey(Vk(0x13, true)) == HookVerdict::Pass);
    CHECK(vo.OnHookKey(Real(Input::KeyLCtrl)) == HookVerdict::Swallow);   // blocked by the profile, still seen
    CHECK(vo.OnHookKey(Vk(0x03)) == HookVerdict::Pass);
    CHECK(vo.Enabled());
    // our own Alt (tagged) does not count
    CHECK(vo.OnHookKey(Ours(Input::KeyLAlt)) == HookVerdict::Pass);
    CHECK(vo.OnHookKey(Vk(0x03)) == HookVerdict::Pass);
    CHECK(vo.Enabled());
    // a real Alt: Ctrl+Alt+Pause (Windows reports Pause as VK_CANCEL while Ctrl is down)
    CHECK(vo.OnHookKey(Real(Input::KeyRAlt)) == HookVerdict::Pass);
    CHECK(vo.OnHookKey(Vk(0x03)) == HookVerdict::Pass);   // never swallowed
    CHECK(!vo.Enabled());   // off at once, in the hook
    CHECK(s.events.empty());   // the hook never sends
    vo.Pump();
    CHECK(s.events.size() == 2 && CountKind(s, OutKind::KeyUp, ' ') == 1 && s.events[1] == OutEvent::Button(0, false));
    CHECK(!vo.AnyHeld() && vo.Counts().panics == 1);
    bool said = false;
    for (const std::string& l : log) if (l.find("OFF (panic hotkey Ctrl+Alt+Pause)") != std::string::npos) said = true;
    CHECK(said);
    // after the panic nothing presses again, and nothing is swallowed (the profile's Ctrl key goes through)
    vo.ApplyPadFrame({' '}, 0x1u, Vec2{5.0f, 0.0f});
    vo.Pump();
    CHECK(s.events.size() == 2);
    CHECK(vo.OnHookKey(Real(Input::KeyLCtrl, true)) == HookVerdict::Pass);
    // again while off: says so
    vo.OnHookKey(Real(Input::KeyLCtrl));
    vo.OnHookKey(Vk(0x13));
    vo.Pump();
    CHECK(vo.Counts().panics == 2 && log.back().find("already off") != std::string::npos);
    // with VK_PAUSE (some keyboards) and the unsided VK_CONTROL / VK_MENU
    vo.OnHookKey(Real(Input::KeyLCtrl, true));
    vo.OnHookKey(Real(Input::KeyRAlt, true));
    vo.Enable("again");
    vo.OnHookKey(Vk(0x11));
    vo.OnHookKey(Vk(0x12));
    CHECK(vo.OnHookKey(Vk(0x13)) == HookVerdict::Pass);
    CHECK(!vo.Enabled());
    // a panic key release does nothing
    vo.Enable("again");
    vo.OnHookKey(Vk(0x13, true));
    CHECK(vo.Enabled());
    // the profile file cannot name Pause
    PadRemapProfile p;
    std::string err;
    CHECK(!ParsePadRemap("okayremap 1\nkeyboard-map pause a\n", p, &err) && err.find("panic hotkey") != std::string::npos);
    CHECK(!ParsePadRemap("okayremap 1\nkeyboard-block pause\n", p, &err));
    // and rules made by hand that name it are ignored
    p = PadRemapProfile();
    p.keyboard.push_back({Input::KeyPause, 'a'});
    const KeyboardRules hand = KeyboardRules::From(p);
    CHECK(!hand.Any() && !hand.Names(Input::KeyPause));
    CHECK(!vo.WouldSwallow(Input::KeyPause));
}

void Swallow() {
    RUN_SUITE("swallowing: only keys the profile names, only while on");
    PadRemapProfile p;
    std::string err;
    CHECK(ParsePadRemap("okayremap 1\nkeyboard-map capslock escape\nkeyboard-block q\nkeyboard-map shift f5\n", p, &err));
    const KeyboardRules rules = KeyboardRules::From(p);
    CHECK(rules.Names(Input::KeyCapsLock) && rules.mapTo[(unsigned char)Input::KeyCapsLock] == 27);
    CHECK(rules.Names('q') && rules.mapTo[(unsigned char)'q'] == 0);
    CHECK(rules.Names(Input::KeyLShift) && rules.Names(Input::KeyRShift));   // "shift" names both Shift keys
    CHECK(!rules.Names('w'));
    FakeSink s;
    VirtualOutput vo(&s);
    vo.SetRules(rules, "swallow");
    // off: everything passes
    CHECK(vo.OnHookKey(Real(Input::KeyCapsLock)) == HookVerdict::Pass);
    CHECK(vo.OnHookKey(Real(Input::KeyCapsLock, true)) == HookVerdict::Pass);
    CHECK(vo.OnHookKey(Real('q')) == HookVerdict::Pass);
    CHECK(vo.OnHookKey(Real('q', true)) == HookVerdict::Pass);
    CHECK(!vo.WouldSwallow('q'));
    vo.Pump();
    CHECK(s.events.empty());
    // a key held since before "on" is left alone, its repeats and its release too
    CHECK(vo.OnHookKey(Real('q')) == HookVerdict::Pass);
    vo.Enable("test");
    CHECK(vo.WouldSwallow('q') && !vo.WouldSwallow('w'));
    CHECK(vo.OnHookKey(Real('q')) == HookVerdict::Pass);         // auto-repeat
    CHECK(vo.OnHookKey(Real('q', true)) == HookVerdict::Pass);
    // on: a blocked key is swallowed (press and release), nothing is sent for it
    CHECK(vo.OnHookKey(Real('q')) == HookVerdict::Swallow);
    CHECK(vo.OnHookKey(Real('q')) == HookVerdict::Swallow);      // repeat
    CHECK(vo.OnHookKey(Real('q', true)) == HookVerdict::Swallow);
    vo.Pump();
    CHECK(s.events.empty());
    // a key the profile does not name passes
    CHECK(vo.OnHookKey(Real('w')) == HookVerdict::Pass);
    CHECK(vo.OnHookKey(Real('w', true)) == HookVerdict::Pass);
    // another program's injected key passes (only real keys are swallowed), and is counted apart
    HookKey other = Real('q');
    other.injected = true;
    other.extraInfo = 12345;
    CHECK(vo.OnHookKey(other) == HookVerdict::Pass);
    other.up = true;
    CHECK(vo.OnHookKey(other) == HookVerdict::Pass);
    CHECK(vo.Counts().otherInjectedKeys == 2);
    // a mapped key: swallowed, its target pressed, repeated and released with it
    CHECK(vo.OnHookKey(Real(Input::KeyCapsLock)) == HookVerdict::Swallow);
    CHECK(s.events.empty());   // queued for the sending thread
    vo.Pump();
    CHECK(s.events.size() == 1 && s.events[0] == OutEvent::Key((char)27, true));
    CHECK(vo.OnHookKey(Real(Input::KeyCapsLock)) == HookVerdict::Swallow);   // auto-repeat
    vo.Pump();
    CHECK(s.events.size() == 2 && s.events[1] == OutEvent::Key((char)27, true, true));
    CHECK(vo.HeldCount((char)27) == 1);
    // a pad mapping to Escape too: two owners, released when both let go
    vo.ApplyPadFrame({(char)27}, 0, Vec2{});
    CHECK(vo.HeldCount((char)27) == 2 && s.events.size() == 2);
    CHECK(vo.OnHookKey(Real(Input::KeyCapsLock, true)) == HookVerdict::Swallow);
    vo.Pump();
    CHECK(s.events.size() == 2 && vo.HeldCount((char)27) == 1 && vo.KeyDown((char)27));
    vo.ApplyPadFrame({}, 0, Vec2{});
    CHECK(s.events.size() == 3 && s.events[2] == OutEvent::Key((char)27, false));
    // right Shift is named through "shift"
    CHECK(vo.OnHookKey(Real(Input::KeyRShift)) == HookVerdict::Swallow);
    vo.Pump();
    CHECK(s.events.size() == 4 && s.events[3] == OutEvent::Key(Input::KeyF(5), true));
    // turned off while the mapped key is held: its target is released; the late release then passes
    vo.Disable("test");
    CHECK(s.events.size() == 5 && s.events[4] == OutEvent::Key(Input::KeyF(5), false));
    CHECK(vo.OnHookKey(Real(Input::KeyRShift, true)) == HookVerdict::Pass);
    // the profile changes while a mapped key is held: released, and its later release does not release again
    vo.Enable("test");
    CHECK(vo.OnHookKey(Real(Input::KeyCapsLock)) == HookVerdict::Swallow);
    vo.Pump();
    CHECK(vo.KeyDown((char)27));
    vo.SetRules(rules, "same again");
    CHECK(!vo.KeyDown((char)27));
    const std::size_t before = s.events.size();
    CHECK(vo.OnHookKey(Real(Input::KeyCapsLock, true)) == HookVerdict::Swallow);   // its press was swallowed
    vo.Pump();
    CHECK(s.events.size() == before);
    CHECK(vo.Counts().swallowed >= 8);
}

void LoopGuard() {
    RUN_SUITE("our tag and the loop guard");
    CHECK(kTag != 0 && kTag == 0x4F4B4936u);
    PadRemapProfile p;
    std::string err;
    CHECK(ParsePadRemap("okayremap 1\nkeyboard-map a b\nkeyboard-map b a\n", p, &err));
    FakeSink s;
    VirtualOutput vo(&s);
    vo.SetRules(KeyboardRules::From(p), "swap");
    vo.Enable("test");
    // the real A becomes B ...
    CHECK(vo.OnHookKey(Real('a')) == HookVerdict::Swallow);
    vo.Pump();
    CHECK(s.events.size() == 1 && s.events[0] == OutEvent::Key('b', true));
    // ... and our B, read back by the hook, is passed untouched: not swallowed, not turned into A
    CHECK(vo.OnHookKey(Ours('b')) == HookVerdict::Pass);
    CHECK(vo.OnHookKey(Ours('b', true)) == HookVerdict::Pass);
    vo.Pump();
    CHECK(s.events.size() == 1);
    CHECK(vo.Counts().ourKeys == 2 && vo.Counts().realKeys == 1);
    // the tag alone decides (an event that only says "injected" from someone else is not ours)
    HookKey notOurs = Real('b');
    notOurs.injected = true;
    CHECK(vo.OnHookKey(notOurs) == HookVerdict::Pass);
    CHECK(vo.Counts().ourKeys == 2 && vo.Counts().otherInjectedKeys == 1);
    // our own Ctrl+Alt+Pause is never a panic
    vo.OnHookKey(Ours(Input::KeyLCtrl));
    vo.OnHookKey(Ours(Input::KeyLAlt));
    HookKey pause = Vk(0x03);
    pause.injected = true;
    pause.extraInfo = kTag;
    CHECK(vo.OnHookKey(pause) == HookVerdict::Pass);
    CHECK(vo.Enabled() && vo.Counts().panics == 0);
    // the mouse hook only counts
    HookMouse m;
    CHECK(vo.OnHookMouse(m) == HookVerdict::Pass);
    m.injected = true; m.extraInfo = kTag;
    CHECK(vo.OnHookMouse(m) == HookVerdict::Pass);
    m.extraInfo = 7;
    CHECK(vo.OnHookMouse(m) == HookVerdict::Pass);
    const HookCounts c = vo.Counts();
    CHECK(c.realMouse == 1 && c.ourMouse == 1 && c.otherInjectedMouse == 1);
    CHECK(vo.OnHookKey(Real('a', true)) == HookVerdict::Swallow);
    vo.Pump();
    CHECK(s.events.size() == 2 && s.events[1] == OutEvent::Key('b', false));
}

void ProfileLines() {
    RUN_SUITE("keyboard-map and keyboard-block in .okayremap");
    PadRemapProfile p;
    std::string err;
    std::vector<std::string> warn;
    const std::string text = "okayremap 1\nname kb\nkeyboard-map capslock escape\ndevice any\nkey a space\nkeyboard-block f1\n";
    CHECK(ParsePadRemap(text, p, &err, &warn));
    CHECK(warn.empty());
    CHECK(p.keyboard.size() == 2 && p.entries.size() == 1);   // a keyboard line after a device line still belongs to the profile
    if (p.keyboard.size() == 2) {
        CHECK(p.keyboard[0].from == Input::KeyCapsLock && p.keyboard[0].to == 27);
        CHECK(p.keyboard[1].from == Input::KeyF(1) && p.keyboard[1].to == 0);
    }
    const std::string out = WritePadRemap(p);
    CHECK(out.find("keyboard-map capslock escape\nkeyboard-block f1\n") != std::string::npos);
    PadRemapProfile back;
    CHECK(ParsePadRemap(out, back, &err));
    CHECK(back.keyboard == p.keyboard && WritePadRemap(back) == out);
    CHECK(!ParsePadRemap("okayremap 1\nkeyboard-map capslock\n", p, &err) && err.find("line 2") != std::string::npos);
    CHECK(!ParsePadRemap("okayremap 1\nkeyboard-map nosuchkey a\n", p, &err) && err.find("unknown key") != std::string::npos);
    CHECK(!ParsePadRemap("okayremap 1\nkeyboard-map a a\n", p, &err));
    CHECK(!ParsePadRemap("okayremap 1\nkeyboard-map a b\nkeyboard-block a\n", p, &err) && err.find("already") != std::string::npos);
    CHECK(!ParsePadRemap("okayremap 1\nkeyboard-block\n", p, &err));
    std::string many = "okayremap 1\n";
    for (int i = 1; i <= 65; ++i) many += "keyboard-block " + KeyToken(i <= 26 ? (char)('a' + i - 1) : i <= 36 ? (char)('0' + i - 27) : Input::KeyF(((i - 37) % 12) + 1)) + "\n";
    CHECK(!ParsePadRemap(many, p, &err));   // either a repeat or past 64: refused, never unbounded
}

} // namespace

int main() {
    Tables();
    Inputs();
    Switch();
    HeldCounts();
    Release();
    PanicHotkey();
    Swallow();
    LoopGuard();
    ProfileLines();
    TEST_MAIN_RESULT();
}
