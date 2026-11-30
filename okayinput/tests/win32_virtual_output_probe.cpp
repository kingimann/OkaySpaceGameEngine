// OkayInput stage 6: a probe of the REAL Windows path of virtual output (SendInput, WH_KEYBOARD_LL / WH_MOUSE_LL hooks),
// built with MinGW (okayinput/tests/run_win32_probe.sh) and run under Wine here, or on a Windows PC by hand. Not a ctest:
// it sends real input to the desktop it runs on (only F-keys no program here reacts to, and a 1-pixel mouse move).
//  1. the hooks start on their own thread;
//  2. a key and a mouse move we send carry our tag and come back to our hook counted as OURS (the loop guard);
//  3. input injected without our tag (as another program would) is counted apart and not swallowed;
//  4. Ctrl+Alt+Pause (sent here without our tag, as another program or the keyboard would) turns virtual output off from
//     inside the hook, and the next Pump releases the key we held;
//  5. the hooks stop.
// Prints one PASS / FAIL line per check and exits 0 only when all pass. Our own probe, written from Microsoft's documentation.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "../os/win32/Win32VirtualOutput.hpp"
#include "okay/Input/Input.hpp"
#include <cstdio>
#include <functional>
#include <string>

using namespace okay;
using namespace okay::vout;

namespace {

int g_fail = 0, g_pass = 0;
void Check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    std::fflush(stdout);
    (ok ? g_pass : g_fail)++;
}

/// Wait up to `ms` for `cond`, pumping our controller (as the CLI's loop does).
bool WaitFor(VirtualOutput& vo, const std::function<bool()>& cond, int ms = 2000) {
    for (int t = 0; t < ms; t += 10) {
        vo.Pump();
        if (cond()) return true;
        Sleep(10);
    }
    vo.Pump();
    return cond();
}

/// A key sent the way another program would: injected, but not with our tag.
void SendForeignVk(WORD vkCode, bool up) {
    INPUT in;
    ZeroMemory(&in, sizeof in);
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = vkCode;
    in.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
    in.ki.dwExtraInfo = 0x1234;
    SendInput(1, &in, sizeof(INPUT));
}

} // namespace

int main() {
    win32::SendInputSink sink;
    VirtualOutput vo(&sink);
    vo.SetLog([](const std::string& s) { std::printf("  log: %s\n", s.c_str()); std::fflush(stdout); });
    KeyboardRules rules;
    rules.block[(unsigned char)Input::KeyF(7)] = true;   // a named key (only reals are swallowed)
    vo.SetRules(rules, "probe");
    Check(!vo.Enabled(), "off by default");
    vo.Enable("probe");
    win32::Hooks hooks;
    std::string err;
    const bool started = hooks.Start(vo, &err);
    Check(started, ("hooks start" + (err.empty() ? std::string() : " (" + err + ")")).c_str());
    if (!started) { std::printf("%d passed, %d failed\n", g_pass, g_fail + 1); return 1; }
    Sleep(100);

    // 2. our own key and move come back tagged
    vo.ApplyPadFrame({Input::KeyF(9)}, 0, Vec2{1.0f, 0.0f});
    Check(vo.KeyDown(Input::KeyF(9)), "F9 sent down through SendInput");
    Check(WaitFor(vo, [&] { return vo.Counts().ourKeys >= 1; }), "our F9 press reached our hook and was recognised as ours (tag)");
    Check(WaitFor(vo, [&] { return vo.Counts().ourMouse >= 1; }), "our mouse move reached our mouse hook as ours");
    Check(vo.Counts().realKeys == 0 && vo.Counts().otherInjectedKeys == 0, "our own events were not counted as real or foreign");

    // 3. a foreign injected key (named by the profile) is counted apart and passes
    SendForeignVk(VK_F7, false);
    SendForeignVk(VK_F7, true);
    Check(WaitFor(vo, [&] { return vo.Counts().otherInjectedKeys >= 2; }), "a foreign injected F7 was seen as injected by another program");
    Check(vo.Counts().swallowed == 0, "a foreign injected key is never swallowed");

    // 4. the panic hotkey, pressed while F9 is held
    Check(vo.HeldCount(Input::KeyF(9)) == 1, "F9 still held before the panic hotkey");
    SendForeignVk(VK_LCONTROL, false);
    SendForeignVk(VK_LMENU, false);
    SendForeignVk(VK_PAUSE, false);
    Check(WaitFor(vo, [&] { return !vo.Enabled(); }), "Ctrl+Alt+Pause turned virtual output off from the hook");
    Check(WaitFor(vo, [&] { return !vo.KeyDown(Input::KeyF(9)) && !vo.AnyHeld(); }), "everything was released after the panic hotkey");
    SendForeignVk(VK_PAUSE, true);
    SendForeignVk(VK_LMENU, true);
    SendForeignVk(VK_LCONTROL, true);
    WaitFor(vo, [&] { return false; }, 100);
    Check(vo.Counts().panics == 1, "exactly one panic");
    vo.ApplyPadFrame({Input::KeyF(9)}, 0, Vec2{});
    Check(!vo.KeyDown(Input::KeyF(9)), "nothing is pressed again after the panic hotkey");

    // 5. stop
    hooks.Stop();
    Check(!hooks.Running(), "hooks stopped");
    Check(sink.Refused() == 0, "SendInput took every event");
    const HookCounts c = vo.Counts();
    std::printf("hook counts: real %llu, ours %llu, foreign %llu, swallowed %llu, mouse ours %llu, panics %llu\n",
                (unsigned long long)c.realKeys, (unsigned long long)c.ourKeys, (unsigned long long)c.otherInjectedKeys,
                (unsigned long long)c.swallowed, (unsigned long long)c.ourMouse, (unsigned long long)c.panics);
    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
