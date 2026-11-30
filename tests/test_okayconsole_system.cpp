// OkayConsole system services (console/system, docs/platform/okayconsole.md "System services"): the power actions and
// their confirmation step, battery state from GetSystemPowerStatus's fields, the idle timer and keep-awake, start at
// sign-in through a fake registry (other programs' Run values kept), the boot-loop guard (counting, pausing, reset), the
// escape holds with fake time and fake pads, and the notifications queue (file, read state, toasts). Headless; no Win32.
#include "test_framework.hpp"
#include "okay/Input/Input.hpp"
#include "okayconsole/system/Escape.hpp"
#include "okayconsole/system/Notifications.hpp"
#include "okayconsole/system/Power.hpp"
#include "okayconsole/system/Startup.hpp"
#include "okayconsole/system/SystemHost.hpp"
#include "okayinstall/win/CommandLine.hpp"
#include "okayinstall/win/Registry.hpp"
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace okay::console::sys;
namespace fs = std::filesystem;
using okayinstall::win::FakeRegistry;
using okayinstall::win::Hive;
using okayinstall::win::KeySnapshot;

// The escape header's pad bits must stay okay::Input::PadButton's.
static_assert(kPadBackBit == okay::Input::PadBack && kPadStartBit == okay::Input::PadStart && kPadGuideBit == okay::Input::PadGuide,
              "Escape.hpp's pad bits drifted from okay::Input::PadButton");

struct RecordingHost final : SystemHost {
    std::vector<std::string> calls;
    bool fail = false, canSleep = true;
    PowerStatus power;
    bool Perform(PowerAction a, std::string& err) override {
        calls.push_back(PowerActionName(a));
        if (fail) { err = "refused"; return false; }
        return true;
    }
    bool CanSleep() override { return canSleep; }
    bool ReadPower(PowerStatus& out) override { out = power; return true; }
    bool SetKeepAwake(bool on) override { calls.push_back(on ? "awake-on" : "awake-off"); return !fail; }
    bool ShowDesktop(std::string&) override { calls.push_back("desktop"); return true; }
};

static void TestPowerActions() {
    RUN_SUITE("power actions and confirmation");
    PowerAction a;
    CHECK(ParsePowerAction("shutdown", a) && a == PowerAction::ShutDown);
    CHECK(!ParsePowerAction("hibernate", a));
    CHECK(std::string(PowerActionLabel(PowerAction::SignOut)) == "Sign out");

    PowerMenu m;
    Situation s;
    // Lock goes at once; Sleep goes at once with nothing downloading.
    CHECK(m.Request(PowerAction::Lock, s, 0.0) == PowerMenu::Step::Go && !m.Pending());
    CHECK(m.Request(PowerAction::Sleep, s, 0.0) == PowerMenu::Step::Go);
    // Shut down asks, and says what closes.
    s.gameRunning = true; s.gameName = "Rocket Race"; s.downloadsActive = 2;
    CHECK(m.Request(PowerAction::ShutDown, s, 10.0) == PowerMenu::Step::Ask && m.Pending());
    CHECK(m.Current().title == "Shut down?");
    CHECK(m.Current().confirmLabel == "Shut down");
    CHECK(m.Current().body.find("Rocket Race will close") != std::string::npos);
    CHECK(m.Current().body.find("2 downloads will stop") != std::string::npos);
    CHECK(m.Confirm(12.0, a) && a == PowerAction::ShutDown && !m.Pending());
    CHECK(!m.Confirm(12.5, a));   // answered once only
    // Sleep with downloads asks; the game does not close on sleep.
    CHECK(m.Request(PowerAction::Sleep, s, 0.0) == PowerMenu::Step::Ask);
    CHECK(m.Current().body.find("will close") == std::string::npos);
    CHECK(m.Current().body.find("2 downloads will pause") != std::string::npos);
    // Cancel, and a question nobody answered closes by itself.
    m.Cancel(); CHECK(!m.Pending());
    CHECK(m.Request(PowerAction::Restart, s, 100.0) == PowerMenu::Step::Ask);
    CHECK(!m.Tick(120.0) && m.Pending());
    CHECK(m.Tick(131.0) && !m.Pending());
    CHECK(m.Request(PowerAction::SignOut, s, 200.0) == PowerMenu::Step::Ask);
    CHECK(!m.Confirm(260.0, a));   // too late: a stray press later never signs out
    // A PC that cannot sleep is refused with a reason.
    s.canSleep = false;
    std::string why;
    CHECK(m.Request(PowerAction::Sleep, s, 0.0, &why) == PowerMenu::Step::Refused && !why.empty());

    RecordingHost h;
    std::string err;
    CHECK(Perform(&h, PowerAction::Restart, err) && h.calls.back() == "restart");
    h.fail = true;
    CHECK(!Perform(&h, PowerAction::Lock, err) && err == "refused");
    CHECK(!Perform(nullptr, PowerAction::Lock, err) && !err.empty());
}

static void TestBattery() {
    RUN_SUITE("battery and mains");
    // Desktop PC: mains, no battery (BatteryFlag 128).
    PowerStatus d = FromWin32Fields(1, 128, 255, 0xFFFFFFFFu);
    CHECK(d.known && d.onMains && !d.hasBattery && d.percent == -1);
    CHECK(BatteryIconFor(d) == BatteryIcon::None && BatteryText(d).empty());
    // Laptop charging at 78%.
    PowerStatus c = FromWin32Fields(1, 8, 78, 0xFFFFFFFFu);
    CHECK(c.hasBattery && c.charging && c.percent == 78);
    CHECK(BatteryIconFor(c) == BatteryIcon::Charging && BatteryText(c) == "78%, charging");
    // On battery, 12%, 25 minutes left (1500 s).
    PowerStatus b = FromWin32Fields(0, 2, 12, 1500);
    CHECK(!b.onMains && b.secondsLeft == 1500 && BatteryIconFor(b) == BatteryIcon::Low);
    CHECK(BatteryText(b) == "12% - about 25 min left");
    CHECK(BatteryText(FromWin32Fields(0, 1, 80, 7500)) == "80% - about 2 h 5 min left");
    CHECK(BatteryIconFor(FromWin32Fields(0, 4, 5, 0xFFFFFFFFu)) == BatteryIcon::Critical);
    CHECK(BatteryText(FromWin32Fields(1, 1, 100, 0xFFFFFFFFu)) == "100%, plugged in");
    // Everything unknown.
    PowerStatus u = FromWin32Fields(255, 255, 255, 0xFFFFFFFFu);
    CHECK(!u.known && u.onMains && BatteryIconFor(u) == BatteryIcon::Unknown);

    BatteryWarnings w;
    CHECK(w.Update(FromWin32Fields(0, 1, 50, 0)) == BatteryWarnings::Alert::None);
    CHECK(w.Update(FromWin32Fields(0, 2, 20, 0)) == BatteryWarnings::Alert::Low);
    CHECK(w.Update(FromWin32Fields(0, 2, 19, 0)) == BatteryWarnings::Alert::None);   // once
    CHECK(w.Update(FromWin32Fields(0, 4, 10, 0)) == BatteryWarnings::Alert::Critical);
    CHECK(w.Update(FromWin32Fields(0, 4, 9, 0)) == BatteryWarnings::Alert::None);
    CHECK(w.Update(FromWin32Fields(1, 8, 9, 0)) == BatteryWarnings::Alert::None);    // plugged in: re-armed
    CHECK(w.Update(FromWin32Fields(0, 4, 8, 0)) == BatteryWarnings::Alert::Critical);
}

static void TestIdle() {
    RUN_SUITE("idle timer and keep awake");
    IdleTimer t;
    t.settings.dimAfter = 10; t.settings.controllersOffAfter = 20; t.settings.displayOffAfter = 30;
    IdleTimer::Events e = t.Update(1.0f, true, false);
    CHECK(t.State() == IdleState::Active && t.KeepDisplayOn() && !e.dimmed);
    int dims = 0, pads = 0, released = 0;
    for (int i = 0; i < 40; ++i) { e = t.Update(1.0f, true, false); dims += e.dimmed; pads += e.controllersOff; released += e.displayReleased; }
    CHECK(dims == 1 && pads == 1 && released == 1);
    CHECK(t.State() == IdleState::DisplayReleased && !t.KeepDisplayOn());
    t.Activity();
    e = t.Update(0.016f, true, false);
    CHECK(e.woke && t.State() == IdleState::Active && t.KeepDisplayOn() && t.IdleSeconds() == 0.0f);
    // A video playing, or a game in front, never dims.
    for (int i = 0; i < 40; ++i) e = t.Update(1.0f, true, true);
    CHECK(t.State() == IdleState::Active);
    for (int i = 0; i < 40; ++i) e = t.Update(1.0f, false, false);
    CHECK(t.State() == IdleState::Active && !t.KeepDisplayOn());   // not in front: the game holds the display itself
    // The controllers are asked once per idle stretch, again after input.
    pads = 0;
    for (int i = 0; i < 25; ++i) pads += t.Update(1.0f, true, false).controllersOff;
    t.Activity(); t.Update(0.0f, true, false);
    for (int i = 0; i < 25; ++i) pads += t.Update(1.0f, true, false).controllersOff;
    CHECK(pads == 2);

    RecordingHost h;
    KeepAwake k;
    CHECK(k.Apply(true, &h) && k.On());
    CHECK(!k.Apply(true, &h));   // no change, no call
    CHECK(k.Apply(false, &h) && !k.On());
    CHECK(h.calls.size() == 2 && h.calls[0] == "awake-on" && h.calls[1] == "awake-off");
    h.fail = true;
    CHECK(!k.Apply(true, &h) && !k.On());   // refused: tried again next time
    h.fail = false;
    CHECK(k.Apply(true, &h) && k.On());
}

static void TestStartup() {
    RUN_SUITE("start at sign-in");
    const std::string exe = "C:\\Users\\Sam Lee\\AppData\\Local\\OkaySpace\\OkayConsole.exe";
    const std::string cmd = StartupCommand(exe);
    CHECK(cmd == "\"" + exe + "\" --fullscreen --at-sign-in");
    const auto parsed = okayinstall::win::ParseCommandLine(cmd);
    CHECK(parsed.size() == 3 && parsed[0] == exe && parsed[2] == kAtSignInArg);
    CHECK(LaunchedAtSignIn({parsed.begin() + 1, parsed.end()}));
    CHECK(!LaunchedAtSignIn({"--fullscreen"}));
    CHECK(StartupCommand("").empty() && StartupCommand("C:\\a\"b.exe").empty());

    FakeRegistry reg;
    std::string err, cur;
    CHECK(QueryStartup(reg, exe, &cur, err) == StartupState::Off);   // off by default
    // Another program's Run value is there before us and must survive both on and off.
    CHECK(reg.Write(Hive::CurrentUser, kRunKey, {okayinstall::win::Sz("OneDrive", "\"C:\\OneDrive.exe\" /background")}, err));
    CHECK(SetStartup(reg, true, exe, err));
    CHECK(QueryStartup(reg, exe, &cur, err) == StartupState::On && cur == cmd);
    KeySnapshot k;
    CHECK(reg.Read(Hive::CurrentUser, kRunKey, k, err) && k.values.size() == 2);
    CHECK(okayinstall::win::FindValue(k.values, "OneDrive") != nullptr);
    CHECK(SetStartup(reg, true, exe, err));   // again: nothing changes
    CHECK(reg.Read(Hive::CurrentUser, kRunKey, k, err) && k.values.size() == 2);
    // Another copy of OkayConsole: reported, and "on" points it at this one.
    CHECK(QueryStartup(reg, "D:\\Games\\OkayConsole.exe", &cur, err) == StartupState::OtherCommand);
    CHECK(SetStartup(reg, true, "D:\\Games\\OkayConsole.exe", err));
    CHECK(QueryStartup(reg, "d:\\games\\okayconsole.exe", &cur, err) == StartupState::On);   // paths compare without case
    // Off removes only our value.
    CHECK(SetStartup(reg, false, exe, err));
    CHECK(QueryStartup(reg, exe, &cur, err) == StartupState::Off);
    CHECK(reg.Read(Hive::CurrentUser, kRunKey, k, err) && k.values.size() == 1 && k.values[0].name == "OneDrive");
    CHECK(SetStartup(reg, false, exe, err));   // already off
    // A Run key we cannot keep exactly is left alone.
    reg.MarkInexact(Hive::CurrentUser, kRunKey);
    err.clear();
    CHECK(!SetStartup(reg, true, exe, err) && !err.empty());
    CHECK(reg.Read(Hive::CurrentUser, kRunKey, k, err) && okayinstall::win::FindValue(k.values, kRunValue) == nullptr);
    // A registry that fails is reported, not hidden.
    FakeRegistry bad;
    bad.failWrites = true;
    err.clear();
    CHECK(!SetStartup(bad, true, exe, err) && !err.empty());
}

static void TestBootGuard() {
    RUN_SUITE("boot-loop guard");
    GuardState g;
    CHECK(GuardText(g) == "failed 0\npaused 0\n");
    GuardState r;
    CHECK(ParseGuard("failed 2\npaused 1\n", r) && r.failedStarts == 2 && r.paused);
    CHECK(!ParseGuard("failed x\n", r) && r == GuardState{});            // damaged: a clean state
    CHECK(!ParseGuard("failed 1\npaused 0\nmore", r));
    CHECK(!ParseGuard("", r));

    // Pure: three failed sign-in starts, the fourth is refused and stays refused.
    GuardState s;
    for (int i = 0; i < 3; ++i) { SignInDecision d = DecideAtSignIn(s); CHECK(d.start); s = d.next; }
    CHECK(s.failedStarts == 3 && !s.paused);
    SignInDecision d = DecideAtSignIn(s);
    CHECK(!d.start && d.next.paused && !d.message.empty());
    CHECK(!DecideAtSignIn(d.next).start);

    // On disk.
    const fs::path dir = fs::temp_directory_path() / "okayconsole_system_test_guard";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    BootGuard bg(dir.u8string());
    CHECK(bg.Read() == GuardState{});
    CHECK(bg.BeginSignInStart().start);
    CHECK(bg.Read().failedStarts == 1);
    CHECK(bg.MarkGood() && bg.Read() == GuardState{});               // it came up: the count is cleared
    for (int i = 0; i < 3; ++i) CHECK(bg.BeginSignInStart().start);   // three crashes before MarkGood
    CHECK(!bg.BeginSignInStart().start && bg.Read().paused);          // the desktop stays
    CHECK(!bg.BeginSignInStart().start);                              // and at every later sign-in
    CHECK(bg.MarkGood() && bg.Read() == GuardState{});                // a start by hand that works clears the pause
    CHECK(bg.BeginSignInStart().start);
    // A damaged file never blocks a start.
    { std::ofstream(fs::path(bg.File()), std::ios::trunc) << "garbage"; }
    CHECK(bg.BeginSignInStart().start && bg.Read().failedStarts == 1);
    fs::remove_all(dir, ec);
    // No folder: in memory, starts always.
    BootGuard none("");
    CHECK(none.BeginSignInStart().start);
}

static std::uint32_t Pad(std::initializer_list<int> bits) {
    std::uint32_t m = 0;
    for (int b : bits) m |= 1u << b;
    return m;
}

static void TestEscape() {
    RUN_SUITE("escape holds");
    const float dt = 1.0f / 60.0f;
    EscapeDetector e;
    EscapeInput guide; guide.padButtons = Pad({okay::Input::PadGuide});
    EscapeInput none;
    // A short Guide press opens the guide (on release), never the desktop.
    CHECK(e.Update(guide, dt) == EscapeEvent::None);
    CHECK(e.Update(guide, dt) == EscapeEvent::None);
    CHECK(e.Update(none, dt) == EscapeEvent::GuideTap);
    CHECK(e.Update(none, dt) == EscapeEvent::None);
    // Holding Guide for 3 s returns to the desktop exactly once; letting go after is not a tap.
    int desk = 0, taps = 0;
    for (int i = 0; i < 60 * 5; ++i) { EscapeEvent r = e.Update(guide, dt); desk += r == EscapeEvent::ReturnToDesktop; }
    CHECK(desk == 1);
    CHECK(e.Update(none, dt) == EscapeEvent::None);
    // 2.9 s is not enough; the ring shows progress.
    for (int i = 0; i < 174; ++i) { EscapeEvent r = e.Update(guide, dt); desk += r == EscapeEvent::ReturnToDesktop; }
    CHECK(desk == 1);
    CHECK(e.Progress() > 0.9f && e.Progress() < 1.0f);
    e.Update(none, dt);
    CHECK(e.Progress() == 0.0f);
    // Back + Start together (a pad whose Guide the system keeps) does the same; Back alone does nothing.
    EscapeInput combo; combo.padButtons = Pad({okay::Input::PadBack, okay::Input::PadStart, okay::Input::PadA});
    EscapeInput back; back.padButtons = Pad({okay::Input::PadBack});
    desk = 0;
    for (int i = 0; i < 60 * 4; ++i) desk += e.Update(back, dt) == EscapeEvent::ReturnToDesktop;
    CHECK(desk == 0);
    e.Update(none, dt);
    for (int i = 0; i < 60 * 4; ++i) desk += e.Update(combo, dt) == EscapeEvent::ReturnToDesktop;
    CHECK(desk == 1);
    e.Update(none, dt);
    // The keyboard: hold Esc; a short Esc is the UI's back, not an event here.
    EscapeInput esc; esc.keyEscape = true;
    CHECK(e.Update(esc, dt) == EscapeEvent::None && e.Update(none, dt) == EscapeEvent::None);
    desk = 0;
    for (int i = 0; i < 60 * 4; ++i) desk += e.Update(esc, dt) == EscapeEvent::ReturnToDesktop;
    CHECK(desk == 1);
    e.Update(none, dt);
    // Guide and Esc held together: one escape, not two.
    EscapeInput both = guide; both.keyEscape = true;
    desk = 0; taps = 0;
    for (int i = 0; i < 60 * 4; ++i) { EscapeEvent r = e.Update(both, dt); desk += r == EscapeEvent::ReturnToDesktop; }
    taps += e.Update(none, dt) == EscapeEvent::GuideTap;
    CHECK(desk == 1 && taps == 0);
    // Turned off: the combo and the keyboard do nothing; a shorter hold time is honoured.
    e.settings.backStartCombo = false; e.settings.keyboard = false; e.settings.holdSeconds = 1.0f;
    desk = 0;
    for (int i = 0; i < 60 * 4; ++i) desk += e.Update(combo, dt) == EscapeEvent::ReturnToDesktop;
    e.Update(none, dt);
    for (int i = 0; i < 60 * 4; ++i) desk += e.Update(esc, dt) == EscapeEvent::ReturnToDesktop;
    CHECK(desk == 0);
    e.Update(none, dt);
    for (int i = 0; i < 61; ++i) desk += e.Update(guide, dt) == EscapeEvent::ReturnToDesktop;
    CHECK(desk == 1);
    // The desktop itself goes through the host.
    RecordingHost h;
    std::string err;
    CHECK(h.ShowDesktop(err) && h.calls.back() == "desktop");
}

static void TestNotifications() {
    RUN_SUITE("notifications");
    CHECK(NotificationKey(okay::feed::Download, "42") == "download:42");
    CHECK(NotificationKey(okay::feed::Achievement, "rocket:first-lap") == "achievement:rocket:first-lap");

    const fs::path dir = fs::temp_directory_path() / "okayconsole_system_test_notify";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    {
        Notifications n(dir.u8string());
        CHECK(!n.Load(1000, 1700000000));   // no file yet
        CHECK(n.Post(okay::feed::Download, "42", "Download finished", "Rocket Race is ready to play", 3, 1000, 1700000000));
        CHECK(n.Post(okay::feed::Update, "2.1", "Update ready", "OkaySpace 2.1", -1, 2000, 1700000010));
        CHECK(n.Post(okay::feed::FriendOnline, "u-sam", "Sam is online", "", -1, 3000, 1700000020));
        CHECK(!n.Post(okay::feed::Download, "42", "Download finished", "Rocket Race is ready to play", 3, 4000, 1700000030));   // same: no second toast
        CHECK(n.Unread() == 3 && n.ToastsWaiting() == 3);
        okay::feed::Item t;
        CHECK(n.NextToast(t) && t.key == "download:42");
        CHECK(n.MarkRead("update:2.1"));
        CHECK(n.NextToast(t) && t.key == "friend-online:u-sam");   // the read one is skipped
        CHECK(!n.NextToast(t));
        CHECK(n.Unread() == 2);
        n.Clear("friend-online:u-sam");
        CHECK(n.Unread() == 1 && n.Feed().items.size() == 2);
        CHECK(fs::exists(fs::u8path(n.File())));
    }
    {
        // A restart: the list, read marks and cleared ones come back from the file.
        Notifications n(dir.u8string());
        CHECK(n.Load(500000, 1700000100));
        CHECK(n.Feed().items.size() == 2 && n.Unread() == 1);
        CHECK(n.Feed().items[0].key == "update:2.1" && n.Feed().items[0].read);
        CHECK(n.Feed().items[1].key == "download:42" && n.Feed().items[1].gotoTab == 3);
        CHECK(n.Feed().items[1].time == 500000u - 100u * 1000u);   // the age survives: 100 s ago
        // A cleared one with the same text never comes back.
        CHECK(!n.Post(okay::feed::FriendOnline, "u-sam", "Sam is online", "", -1, 1, 1700000200));
        CHECK(n.ToastsWaiting() == 0);
        n.MarkAllRead();
        CHECK(n.Unread() == 0);
        n.ClearAll();
        CHECK(n.Feed().items.empty());
    }
    fs::remove_all(dir, ec);
}

// One notifications.cfg for the launcher and OkayConsole (docs/platform/okayconsole.md "One experience"): what one program reads
// or clears shows in the other at its next look (Refresh), and neither write loses the other's; OkayConsole's own file from
// before is folded in once.
static void TestSharedNotifications() {
    RUN_SUITE("notifications: one file for the launcher and OkayConsole");
    const fs::path dir = fs::temp_directory_path() / "okayconsole_system_test_shared_notify";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    {   // OkayConsole's old file, from before the two shared one
        okay::feed::Feed old;
        old.Upsert("download:1", "Installed", "Old game", okay::feed::Download, -1, 1, 1699990000);
        std::ofstream(dir / kOldNotificationsFile) << old.ToText();
    }
    Notifications launcher(dir.u8string()), console(dir.u8string());   // (the launcher's own code merges the same way: SaveNotifs)
    CHECK(std::string(kNotificationsFile) == "notifications.cfg");
    CHECK(launcher.Load(1000, 1700000000));                                   // the first to start folds the old file in, once
    CHECK(!fs::exists(dir / kOldNotificationsFile));
    CHECK(launcher.Post(okay::feed::Update, "2.1", "Update ready", "OkaySpace 2.1", -1, 1000, 1700000000));
    CHECK(console.Load(1000, 1700000001));
    CHECK(console.Feed().items.size() == 2 && console.Unread() == 2);         // the launcher's, and the old one
    CHECK(console.Post(okay::feed::FriendOnline, "u-sam", "Sam is online", "", -1, 2000, 1700000010));
    CHECK(console.MarkRead("update:2.1"));
    CHECK(launcher.Refresh(3000, 1700000020));                                // the launcher looks again
    CHECK(launcher.Feed().items.size() == 3 && launcher.Unread() == 2);       // Sam's is there, the update is read
    launcher.Clear("friend-online:u-sam");
    CHECK(console.Refresh(4000, 1700000030) && console.Feed().items.size() == 2);   // cleared in both
    CHECK(!console.Refresh(4000, 1700000030));                                 // nothing new: nothing changes
    // The launcher posts between OkayConsole's read and write: the write keeps it.
    CHECK(launcher.Post(okay::feed::Friend, "kai", "Kai wants to be your friend", "", -1, 5000, 1700000040));
    console.MarkAllRead();   // (Kai's is not on OkayConsole's screen yet: it stays unread, and it stays)
    CHECK(launcher.Refresh(6000, 1700000050) && launcher.Unread() == 1 && launcher.Feed().items.size() == 3);
    CHECK(launcher.Feed().items[0].key == "friend:kai" && !launcher.Feed().items[0].read);
    okay::feed::Feed disk;
    CHECK(disk.Load((dir / kNotificationsFile).u8string(), 6000, 1700000050) && disk.items.size() == 3);
    fs::remove_all(dir, ec);
}

// The feed moved out of launcher/main.cpp: a notifications.cfg the launcher wrote keeps reading the same.
static void TestFeedFileFormat() {
    RUN_SUITE("notification feed file (the launcher's format)");
    okay::feed::Feed f;
    // One notification, a read mark and a cleared mark, written on Windows in text mode (CRLF), with escapes.
    const std::string text =
        "n\tupdate:2.0\t3\t5\t0\t1700000000\tWhat's new\tline one\\nline two\r\n"
        "n\tfriend:x\t1\t-1\t1\t1700000000\tFriend\tgone text\r\n"
        "r\tupdate:2.0\\nline one\\nline two\r\n"
        "x\tfriend:x\\ngone text\r\n";
    f.FromText(text, 10000, 1700000005);
    CHECK(f.items.size() == 1);                                   // the cleared one is dropped
    CHECK(f.items[0].body == "line one\nline two" && f.items[0].kind == okay::feed::Update && f.items[0].gotoTab == 5);
    CHECK(f.readSigs.count("update:2.0\nline one\nline two") == 1);
    CHECK(f.Unread() == 1);                                       // the item's own read flag is 0
    // Unsaved keys ("dyn:" counts) are not written; the rest round-trips.
    f.unsavedPrefixes = {"dyn:"};
    CHECK(f.Upsert("dyn:requests", "2 friend requests", "", okay::feed::Friend, -1, 1, 1));
    const std::string out = f.ToText();
    CHECK(out.find("dyn:") == std::string::npos);
    okay::feed::Feed g;
    g.FromText(out, 10000, 1700000005);
    CHECK(g.items.size() == 1 && g.items[0].title == "What's new" && g.goneSigs.count("friend:x\ngone text") == 1);
    // Text that changes counts as new; the same text keeps its read mark.
    CHECK(g.MarkRead("update:2.0") && g.Unread() == 0);
    CHECK(!g.Upsert("update:2.0", "What's new", "line three", okay::feed::Update, 5, 1, 1) && g.Unread() == 1);
    // At most kMaxItems.
    for (int i = 0; i < 60; ++i) g.Upsert("k" + std::to_string(i), "t", "b", 0, -1, 1, 1);
    CHECK(g.items.size() == okay::feed::Feed::kMaxItems && g.items[0].key == "k59");
}

int main() {
    TestFeedFileFormat();
    TestPowerActions();
    TestBattery();
    TestIdle();
    TestStartup();
    TestBootGuard();
    TestEscape();
    TestNotifications();
    TestSharedNotifications();
    TEST_MAIN_RESULT();
}
