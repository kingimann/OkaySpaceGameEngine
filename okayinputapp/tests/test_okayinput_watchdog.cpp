// OkayInput.exe's safety net (okayinputapp/Watchdog.hpp, stage 7): the held file's format and safe write, damaged files,
// the release list, the watchdog loop over a fake process (killed with keys held: every one released; a clean exit:
// nothing; it gave up waiting: nothing), its command line, and the sleep / lock / sign-out message classification.
// Our own test; the message values are Microsoft's documented ones (also checked against the SDK in AppHost.cpp).
#include "test_framework.hpp"
#include "Watchdog.hpp"
#include "okay/Input/Input.hpp"
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace okay;
using namespace okay::inputapp;
namespace fs = std::filesystem;

namespace {

std::string g_root;

void Format() {
    RUN_SUITE("the held file");
    HeldSnapshot s;
    CHECK(s.Empty());
    CHECK(EncodeHeld(s) == "okayinput-held 1\nkeys\nbuttons 0\n");
    s.keys = {' ', 'a', (char)Input::KeyLShift};
    s.buttons = 0x5;   // left and middle
    const std::string t = EncodeHeld(s);
    HeldSnapshot back;
    CHECK(DecodeHeld(t, back) && back == s);
    // Windows line ends, duplicates, bad codes and unknown lines.
    CHECK(DecodeHeld("okayinput-held 1\r\nkeys 20 20 zz 0 100 61\r\nwhat 1\r\nbuttons ff\r\n", back));
    CHECK(back.keys.size() == 2 && back.keys[0] == ' ' && back.keys[1] == 'a' && back.buttons == 0x1F);
    CHECK(!DecodeHeld("", back));
    CHECK(!DecodeHeld("okayinput-held 2\nkeys 20\n", back));   // a newer version: not read
    CHECK(!DecodeHeld("hello\n", back));
    // The releases: keys first, then buttons.
    const std::vector<vout::OutEvent> ev = ReleaseEvents(s);
    CHECK(ev.size() == 5);
    if (ev.size() == 5) {
        CHECK(ev[0] == vout::OutEvent::Key(' ', false) && ev[1] == vout::OutEvent::Key('a', false));
        CHECK(ev[3] == vout::OutEvent::Button(0, false) && ev[4] == vout::OutEvent::Button(2, false));
    }
    CHECK(ReleaseEvents(HeldSnapshot()).empty());
    // From a VirtualOutput holding keys and a button.
    vout::FakeSink sink;
    vout::VirtualOutput vo(&sink);
    CHECK(SnapshotOf(vo).Empty());
    vo.Enable("test");
    vo.ApplyPadFrame({'w', ' '}, 0x2u, Vec2{});
    HeldSnapshot now = SnapshotOf(vo);
    CHECK(now.keys.size() == 2 && now.buttons == 0x2u);
    vo.Disable("test");
    CHECK(SnapshotOf(vo).Empty());
    // Written safely and read back; the temporary file does not stay.
    const std::string p = g_root + "/held.txt";
    CHECK(WriteHeldFile(p, s));
    CHECK(ReadHeldFile(p, back) && back == s);
    CHECK(WriteHeldFile(p, HeldSnapshot()));   // replaces the old file
    CHECK(ReadHeldFile(p, back) && back.Empty());
    CHECK(!fs::exists(fs::u8path(p + ".tmp")));
    CHECK(!ReadHeldFile(g_root + "/missing.txt", back));
    CHECK(!WriteHeldFile(g_root + "/no/such/folder/held.txt", s));
}

class FakeEnv final : public WatchdogEnv {
public:
    int aliveFor = 3;          // how many waits the parent survives (-1: for ever)
    bool hasFile = true;
    std::string text;
    int waits = 0, removed = 0;
    vout::FakeSink sink;
    std::vector<std::string> log;
    bool WaitParentEnded(int) override {
        ++waits;
        if (aliveFor < 0) return false;
        return waits > aliveFor;
    }
    bool ReadHeld(std::string& t) override { if (!hasFile) return false; t = text; return true; }
    void RemoveHeld() override { ++removed; hasFile = false; }
    vout::OutputSink& Sink() override { return sink; }
    void Log(const std::string& l) override { log.push_back(l); }
};

void Loop() {
    RUN_SUITE("the watchdog loop");
    {   // Killed with Space, A and the left button held: all released once, the file removed.
        FakeEnv env;
        HeldSnapshot s; s.keys = {' ', 'a'}; s.buttons = 1;
        env.text = EncodeHeld(s);
        const WatchdogResult r = RunWatchdog(env, 10);
        CHECK(r.parentEnded && !r.cleanExit && r.released == 3);
        CHECK(env.waits == 4);
        CHECK(env.sink.events.size() == 3 && env.sink.events[2] == vout::OutEvent::Button(0, false));
        CHECK(env.removed == 1 && !env.log.empty());
        for (const vout::OutEvent& e : env.sink.events) CHECK(e.kind == vout::OutKind::KeyUp || e.kind == vout::OutKind::ButtonUp);
    }
    {   // A clean exit: the app deleted the file; nothing is sent.
        FakeEnv env;
        env.hasFile = false;
        const WatchdogResult r = RunWatchdog(env, 10);
        CHECK(r.parentEnded && r.cleanExit && r.released == 0 && env.sink.events.empty());
    }
    {   // Killed with nothing held (output was off): the file is empty, nothing is sent, the file is removed.
        FakeEnv env;
        env.text = EncodeHeld(HeldSnapshot());
        const WatchdogResult r = RunWatchdog(env, 10);
        CHECK(r.parentEnded && !r.cleanExit && r.released == 0 && env.sink.events.empty() && env.removed == 1);
    }
    {   // A file this version cannot read: nothing is sent (we never guess), the file is removed.
        FakeEnv env;
        env.text = "garbage";
        const WatchdogResult r = RunWatchdog(env, 10);
        CHECK(r.parentEnded && r.released == 0 && env.sink.events.empty() && env.removed == 1);
    }
    {   // Gave up waiting (a limit, for tests): nothing is sent.
        FakeEnv env;
        env.aliveFor = -1;
        env.text = EncodeHeld(HeldSnapshot{{' '}, 0});
        const WatchdogResult r = RunWatchdog(env, 10, 100);
        CHECK(!r.parentEnded && r.released == 0 && env.sink.events.empty() && env.removed == 0);
        CHECK(env.waits == 10);
    }
}

void Args() {
    RUN_SUITE("the watchdog's command line");
    const std::vector<std::string> a = WatchdogArgs(1234, "C:\\Users\\x y\\held-1234.txt");
    CHECK(a.size() == 3 && a[0] == "--watchdog" && a[1] == "1234");
    unsigned long pid = 0;
    std::string file;
    CHECK(ParseWatchdogArgs(a, pid, file) && pid == 1234 && file == "C:\\Users\\x y\\held-1234.txt");
    CHECK(!ParseWatchdogArgs({"--watchdog"}, pid, file));
    CHECK(!ParseWatchdogArgs({"--watchdog", "12"}, pid, file));
    CHECK(!ParseWatchdogArgs({"--watchdog", "x1", "f"}, pid, file));
    CHECK(!ParseWatchdogArgs({"--watchdog", "0", "f"}, pid, file));
    CHECK(!ParseWatchdogArgs({"--watchdog", "12", ""}, pid, file));
    CHECK(!ParseWatchdogArgs({"--tray"}, pid, file));
    CHECK(ParseWatchdogArgs({"--frames", "3", "--watchdog", "7", "f"}, pid, file) && pid == 7 && file == "f");
}

void SystemMessages() {
    RUN_SUITE("sleep, lock and sign-out messages");
    using namespace sysmsg;
    // The documented values.
    CHECK(WmPowerBroadcast == 0x218 && WmWtsSessionChange == 0x2B1 && WmEndSession == 0x16);
    CHECK(ClassifySystemMessage(WmPowerBroadcast, PbtApmSuspend) == SystemEvent::Sleep);
    CHECK(ClassifySystemMessage(WmPowerBroadcast, PbtApmResumeSuspend) == SystemEvent::Resume);
    CHECK(ClassifySystemMessage(WmPowerBroadcast, PbtApmResumeAutomatic) == SystemEvent::Resume);
    CHECK(ClassifySystemMessage(WmPowerBroadcast, 0x000A) == SystemEvent::None);   // PBT_APMPOWERSTATUSCHANGE
    CHECK(ClassifySystemMessage(WmWtsSessionChange, WtsSessionLock) == SystemEvent::Lock);
    CHECK(ClassifySystemMessage(WmWtsSessionChange, WtsSessionUnlock) == SystemEvent::Unlock);
    CHECK(ClassifySystemMessage(WmWtsSessionChange, WtsConsoleDisconnect) == SystemEvent::Disconnect);
    CHECK(ClassifySystemMessage(WmWtsSessionChange, WtsRemoteDisconnect) == SystemEvent::Disconnect);
    CHECK(ClassifySystemMessage(WmWtsSessionChange, WtsSessionLogoff) == SystemEvent::SignOut);
    CHECK(ClassifySystemMessage(WmWtsSessionChange, 0x1) == SystemEvent::None);    // WTS_CONSOLE_CONNECT
    CHECK(ClassifySystemMessage(WmEndSession, 1) == SystemEvent::SignOut);
    CHECK(ClassifySystemMessage(WmEndSession, 0) == SystemEvent::None);           // the end was cancelled
    CHECK(ClassifySystemMessage(0x0400, PbtApmSuspend) == SystemEvent::None);
    CHECK(ReleasesOn(SystemEvent::Sleep) && ReleasesOn(SystemEvent::Lock) && ReleasesOn(SystemEvent::Disconnect) &&
          ReleasesOn(SystemEvent::SignOut));
    CHECK(!ReleasesOn(SystemEvent::Resume) && !ReleasesOn(SystemEvent::Unlock) && !ReleasesOn(SystemEvent::None));
    CHECK(std::string(SystemEventText(SystemEvent::Lock)).find("locked") != std::string::npos);
    CHECK(std::string(SystemEventText(SystemEvent::None)).empty());
}

} // namespace

int main(int argc, char** argv) {
    g_root = argc > 1 ? argv[1] : (fs::temp_directory_path() / "okayinput_watchdog").u8string();
    std::error_code ec;
    fs::remove_all(fs::u8path(g_root), ec);
    fs::create_directories(fs::u8path(g_root), ec);
    Format();
    Loop();
    Args();
    SystemMessages();
    fs::remove_all(fs::u8path(g_root), ec);
    TEST_MAIN_RESULT();
}
