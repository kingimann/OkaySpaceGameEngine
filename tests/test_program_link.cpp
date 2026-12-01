// The launcher and OkayConsole as one experience (docs/platform/okayconsole.md "One experience"), headless on Linux, with two
// in-process "programs" on one temporary folder:
//  - the program link (shared/ProgramLink.hpp): one copy of each program, a second start hands over, the notes, and the
//    decisions for Console mode, Return to desktop, Exit and closing the window;
//  - the file lock (shared/FileLock.hpp): interleaved read-modify-writes lose nothing (launcher.cfg, playtime.txt);
//  - one download queue for both programs (shared/DownloadQueue.hpp Share): a Get in one shows in the other, nothing is
//    downloaded twice, the follower steers the owner, and the downloads carry on when the owner closes;
//  - a game started detached keeps running when the program that started it ends (okaycli::Child::StartDetached);
//  - a sign-out in the launcher is seen by the other program (session.txt, AccountService::SyncSessionFromDisk);
//  - the notifications both programs keep in one file (okay::feed::Feed::MergeFrom) and the news feed (shared/NewsFeed.hpp).
// Uses <thread> for the interleaved writers (a test only, not built for Windows: rule 21a).
#include "test_framework.hpp"
#include "ProgramLink.hpp"
#include "FileLock.hpp"
#include "DownloadQueue.hpp"
#include "GameLibrary.hpp"
#include "NewsFeed.hpp"
#include "NotificationFeed.hpp"
#include "Process.hpp"
#include "okay/Platform/Account/AccountService.hpp"

#include <atomic>
#include <fstream>
#include <map>
#include <string>
#include <set>
#include <thread>
#include <unistd.h>

namespace fs = std::filesystem;
namespace K = okaylink;

namespace {
fs::path Fresh(const std::string& name) {
    const fs::path d = fs::temp_directory_path() / ("okay_program_link_" + name + "_" + std::to_string((long)::getpid()));
    std::error_code ec;
    fs::remove_all(d, ec);
    fs::create_directories(d, ec);
    return d;
}

void TestSingleInstanceAndNotes() {
    RUN_SUITE("one copy of each program; a second start hands over");
    const fs::path dir = Fresh("link");
    K::SetFolderForTests(dir);
    {
        K::Instance first, second;
        CHECK(!K::IsRunning(K::Program::Console));
        CHECK(first.Hold(K::Program::Console) && first.Held());
        CHECK(K::IsRunning(K::Program::Console));
        CHECK(!second.Hold(K::Program::Console));                                    // the second start sees the first...
        CHECK(K::DecideStart(true) == K::StartStep::HandOverAndQuit && K::DecideStart(false) == K::StartStep::Run);
        CHECK(K::Ask(K::Program::Console, "show", "", 1000));                       // ...asks it to come forward and ends
        const std::vector<K::Note> got = K::TakeNotes(K::NoteFile(K::Program::Console), 1001);
        CHECK(got.size() == 1 && got[0].kind == "show" && got[0].arg.empty() && got[0].when == 1000);
        CHECK(K::TakeNotes(K::NoteFile(K::Program::Console), 1001).empty());        // taken once
        CHECK(!K::IsRunning(K::Program::Launcher));                                  // the other program is apart
        K::Instance launcher;
        CHECK(launcher.Hold(K::Program::Launcher) && K::IsRunning(K::Program::Launcher));
        first.Release();
        CHECK(!K::IsRunning(K::Program::Console) && second.Hold(K::Program::Console));   // a new start after the first ended runs
    }
    CHECK(!K::IsRunning(K::Program::Console) && !K::IsRunning(K::Program::Launcher));   // let go when they end

    RUN_SUITE("notes: several in a row, the launcher's old --versions line, stale ones dropped");
    const fs::path f = K::NoteFile(K::Program::Launcher);
    CHECK(f.filename() == "okayspace_launcher_open.txt");
    K::Note v; v.kind = "versions"; v.arg = "2.900.1"; v.when = 5000; v.extra = "verify";
    CHECK(K::AppendNote(f, v));
    CHECK(K::Ask(K::Program::Launcher, "console", "", 5001));
    K::Note old; old.kind = "show"; old.when = 4000;   // a crash left it
    CHECK(K::AppendNote(f, old));
    { std::ofstream(f, std::ios::app) << "versions - 5002\n"; }   // as an older launcher wrote it
    const std::vector<K::Note> notes = K::TakeNotes(f, 5010);
    CHECK(notes.size() == 3);
    if (notes.size() == 3) {
        CHECK(notes[0].kind == "versions" && notes[0].arg == "2.900.1" && notes[0].extra == "verify");
        CHECK(notes[1].kind == "console");
        CHECK(notes[2].kind == "versions" && notes[2].arg.empty() && notes[2].extra.empty());
    }
    CHECK(!fs::exists(f));
    K::SetFolderForTests({});
    std::error_code ec;
    fs::remove_all(dir, ec);
}

void TestDecisions() {
    RUN_SUITE("Console mode, Return to desktop, Exit, closing the window");
    using K::ConsoleOpen;
    CHECK(K::DecideConsoleOpen(true, true) == ConsoleOpen::BringForward);   // never a second OkayConsole
    CHECK(K::DecideConsoleOpen(true, false) == ConsoleOpen::BringForward);
    CHECK(K::DecideConsoleOpen(false, true) == ConsoleOpen::Start);
    CHECK(K::DecideConsoleOpen(false, false) == ConsoleOpen::Install);
    // Return to desktop: OkayConsole stays (minimised) and the launcher comes forward, started when it was not running.
    K::LeaveStep s = K::DecideLeave(K::Leave::ReturnToDesktop, true, true);
    CHECK(s.minimiseConsole && !s.quitConsole && s.showLauncher && !s.startLauncher && !s.showDesktop);
    s = K::DecideLeave(K::Leave::ReturnToDesktop, false, true);
    CHECK(s.minimiseConsole && s.startLauncher && !s.showLauncher);
    s = K::DecideLeave(K::Leave::ReturnToDesktop, false, false);
    CHECK(s.minimiseConsole && s.showDesktop && !s.startLauncher);
    // Exit and closing the window: OkayConsole ends and the launcher comes back.
    for (K::Leave how : {K::Leave::Exit, K::Leave::WindowClosed}) {
        s = K::DecideLeave(how, true, true);
        CHECK(s.quitConsole && !s.minimiseConsole && s.showLauncher && !s.startLauncher);
        s = K::DecideLeave(how, false, true);
        CHECK(s.quitConsole && s.startLauncher);
        s = K::DecideLeave(how, false, false);
        CHECK(s.quitConsole && !s.startLauncher && !s.showDesktop);
    }
    s = K::DecideLeave(K::Leave::PowerAction, true, true);   // the PC sleeps or shuts down: nothing is started
    CHECK(!s.quitConsole && !s.showLauncher && !s.startLauncher && !s.minimiseConsole);

    RUN_SUITE("the shared data folder: the launcher's, also from its Tools/ folder");
    const fs::path dir = Fresh("folder");
    std::error_code ec;
    fs::create_directories(dir / "Tools", ec);
    { std::ofstream(dir / "OkaySpace.exe") << "x"; }
    CHECK(K::SharedDataFolder(dir / "Tools") == dir);   // the release layout: OkayConsole.exe in Tools/
    CHECK(K::SharedDataFolder(dir) == dir);             // a development build: both in bin/
    CHECK(K::LauncherProgram(dir) == dir / "OkaySpace.exe" && K::LauncherProgram(dir / "Tools").empty());
    fs::remove_all(dir, ec);
}

void TestLockedWrites() {
    RUN_SUITE("the file lock: interleaved read-modify-writes lose nothing");
    const fs::path dir = Fresh("lock");
    {
        okayfile::FileLock a, b;
        std::string err;
        CHECK(a.TryAcquire(dir / "x.lock", err));
        bool busy = false;
        CHECK(!b.TryAcquire(dir / "x.lock", err, &busy) && busy);
        CHECK(!b.Acquire(dir / "x.lock", 30, err));   // waits, then gives up
        a.Release();
        CHECK(b.Acquire(dir / "x.lock", 30, err));
    }
    // Two writers, each reading a number, waiting, then writing it plus one: under RewriteLocked none is lost.
    const fs::path counter = dir / "counter.txt";
    auto bump = [&](int times) {
        for (int i = 0; i < times; ++i)
            okayfile::RewriteLocked(counter, [](std::string& t) {
                const int n = std::atoi(t.c_str());
                okay::thr::SleepMs(1);   // the other writer would slip in here without the lock
                t = std::to_string(n + 1);
                return true;
            });
    };
    {
        std::thread t1(bump, 40), t2(bump, 40);
        t1.join(); t2.join();
    }
    CHECK(okayfile::ReadAll(counter) == "80");
    // launcher.cfg: OkayConsole records plays (RecordPlayInFile) while the launcher rewrites its settings (SavePrefs's way: under
    // the same lock, its own lines plus the history folded in). Every play and every settings write is kept.
    const fs::path cfg = dir / "launcher.cfg";
    { std::ofstream(cfg) << "theme=1\n"; }
    std::atomic<int> prefsWrites{0};
    std::thread console([&] { for (int i = 0; i < 30; ++i) CHECK(okaygames::RecordPlayInFile(cfg, "/games/rocket/main.okayscene", 1000 + i)); });
    std::thread launcher([&] {
        okaygames::History mine;
        for (int i = 0; i < 30; ++i)
            okayfile::RewriteLocked(cfg, [&](std::string& text) {
                okaygames::MergeHistory(mine, okaygames::HistoryFromText(text));
                okay::thr::SleepMs(1);
                std::string out = "theme=1\nprefs_saved=" + std::to_string(++prefsWrites) + "\n";
                for (const std::string& p : mine.recent) out += "recent=" + p + "\n";
                for (const auto& kv : mine.stats) out += "stat=" + std::to_string(kv.second.count) + "|" + std::to_string(kv.second.last) + "|" + kv.first + "\n";
                text = out;
                return true;
            });
    });
    console.join(); launcher.join();
    const okaygames::History h = okaygames::ReadHistory(cfg);
    auto st = h.stats.find("/games/rocket/main.okayscene");
    CHECK(st != h.stats.end() && st->second.count == 30);    // no play lost
    CHECK(okayfile::ReadAll(cfg).find("prefs_saved=30\n") != std::string::npos);   // no settings write lost
    // playtime.txt: both programs credit the same game a minute at a time.
    const fs::path pt = dir / "playtime.txt";
    auto credit = [&] { for (int i = 0; i < 25; ++i) okaygames::CreditPlaytime(pt, "game:Rocket", "Rocket", 60, 2000 + i); };
    { std::thread a(credit), b(credit); a.join(); b.join(); }
    const auto secs = okaygames::ReadPlaytimeSeconds(pt);
    CHECK(secs.count("game:Rocket") && secs.at("game:Rocket") == 50 * 60);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// ---- One download queue for both programs ----
struct FakeNet {
    std::atomic<int> fetches{0};
    std::atomic<int> hold{1};   // 1: downloads wait (until 0 or stopped)
    std::atomic<int> extracts{0};
};
FakeNet* g_net = nullptr;
int FakeFetch(const std::string&, const fs::path& dest, const std::function<void(long long, long long)>& progress, const std::function<bool()>& stop) {
    ++g_net->fetches;
    progress(0, 100);
    for (int i = 0; i < 5000; ++i) {
        if (stop()) return 2;
        if (g_net->hold == 0) { std::ofstream(dest, std::ios::binary) << "zipdata"; progress(100, 100); return 0; }
        progress(40, 100);
        okay::thr::SleepMs(1);
    }
    return 1;
}
void PumpBoth(okaydl::Queue& a, okaydl::Queue* b, double& t, int rounds = 1) {
    for (int i = 0; i < rounds; ++i) {
        t += 0.3;
        a.Pump(t);
        if (b) b->Pump(t);
        okay::thr::SleepMs(3);
    }
}
bool Has(const okaydl::Queue& q, int id, okaydl::Status st) {
    okaydl::View v;
    return q.Find(id, v) && v.status == st;
}

void TestSharedQueue() {
    RUN_SUITE("one download queue for both programs");
    FakeNet net;
    g_net = &net;
    const fs::path dir = Fresh("queue") / "downloads";
    double t = 0.0;
    auto launcher = std::make_unique<okaydl::Queue>(dir, FakeFetch, 2);
    okaydl::Queue console(dir, FakeFetch, 2);
    auto extract = [](const std::string& zip, const std::string& folder) {
        ++g_net->extracts;
        std::error_code ec;
        fs::create_directories(folder, ec);
        return fs::exists(zip, ec);
    };
    launcher->SetExtract(extract);
    console.SetExtract(extract);
    CHECK(launcher->Share() && launcher->Owner());     // the launcher ran first: it runs the downloads
    CHECK(!console.Share() && !console.Owner());       // OkayConsole follows its list
    // A Get in OkayConsole: in line at once there, in the launcher's list after its next look, downloaded once.
    const int a = console.Add("https://example.com/rocket.zip", "Rocket", "game", "maya", "7", (dir.parent_path() / "community" / "rocket").string());
    CHECK(a > 0 && console.Items().size() == 1 && Has(console, a, okaydl::Status::Queued));
    PumpBoth(*launcher, &console, t, 4);
    CHECK(Has(*launcher, a, okaydl::Status::Downloading) && Has(console, a, okaydl::Status::Downloading));
    // A Get in the launcher shows in OkayConsole; the ids never clash.
    const int b = launcher->Add("https://example.com/notes.txt", "Notes");
    CHECK(b > 0 && b != a);
    PumpBoth(*launcher, &console, t, 3);
    CHECK(console.Items().size() == 2 && console.Active() == 2 && launcher->Active() == 2);
    // OkayConsole pauses the launcher's download: the owner does it.
    CHECK(console.Pause(b) && Has(console, b, okaydl::Status::Paused));
    for (int i = 0; i < 60 && !Has(*launcher, b, okaydl::Status::Paused); ++i) PumpBoth(*launcher, &console, t);
    CHECK(Has(*launcher, b, okaydl::Status::Paused));
    CHECK(net.fetches == 2);   // nothing downloaded twice
    // The launcher closes while Rocket downloads: OkayConsole takes over within a second and carries on (from the beginning).
    launcher->Shutdown();
    launcher.reset();
    for (int i = 0; i < 20 && !console.Owner(); ++i) PumpBoth(console, nullptr, t);
    CHECK(console.Owner());
    CHECK(Has(console, b, okaydl::Status::Paused));   // the paused one stays paused
    for (int i = 0; i < 40 && !Has(console, a, okaydl::Status::Downloading); ++i) PumpBoth(console, nullptr, t);
    CHECK(Has(console, a, okaydl::Status::Downloading) && net.fetches == 3);
    // A launcher started again follows OkayConsole's list.
    okaydl::Queue launcher2(dir, FakeFetch, 2);
    launcher2.SetExtract(extract);
    CHECK(!launcher2.Share());
    PumpBoth(console, &launcher2, t, 3);
    CHECK(launcher2.Items().size() == 2);
    // It finishes and is installed once, by the program that runs the downloads.
    net.hold = 0;
    for (int i = 0; i < 100 && !Has(launcher2, a, okaydl::Status::Done); ++i) PumpBoth(console, &launcher2, t);
    okaydl::View done;
    CHECK(launcher2.Find(a, done) && done.status == okaydl::Status::Done && done.install == 2);
    CHECK(net.extracts == 1 && net.fetches == 3);
    CHECK(fs::exists(dir.parent_path() / "community" / "rocket"));
    // Clear finished from the follower; Resume from the follower restarts the paused one in the owner.
    launcher2.ClearFinished();
    CHECK(launcher2.Resume(b));
    for (int i = 0; i < 100 && !Has(console, b, okaydl::Status::Done); ++i) PumpBoth(console, &launcher2, t);
    CHECK(Has(console, b, okaydl::Status::Done));
    for (int i = 0; i < 5; ++i) PumpBoth(console, &launcher2, t);
    CHECK(console.Items().size() == 1 && launcher2.Items().size() == 1);   // Rocket was cleared in both
    console.Shutdown();
    launcher2.Shutdown();
    g_net = nullptr;
    std::error_code ec;
    fs::remove_all(dir.parent_path(), ec);
}

void TestDetachedGame() {
    RUN_SUITE("a game OkayConsole started keeps running when OkayConsole closes");
    const fs::path dir = Fresh("game");
    const fs::path mark = dir / "still_running.txt", killed = dir / "killed.txt";
    {
        okaycli::Child game;
        std::string err;
        CHECK(game.StartDetached({"/bin/sh", "-c", "sleep 0.4; echo yes > '" + mark.string() + "'"}, dir.string(), err));
        std::string o, e;
        CHECK(game.Poll(o, e));   // watched while it runs (the playtime)
    }   // OkayConsole ends here
    {
        okaycli::Child attached;   // the old way: the program is stopped with it
        std::string err;
        CHECK(attached.Start({"/bin/sh", "-c", "sleep 0.4; echo yes > '" + killed.string() + "'"}, dir.string(), err));
    }
    for (int i = 0; i < 200 && !fs::exists(mark); ++i) okay::thr::SleepMs(10);
    CHECK(fs::exists(mark));
    CHECK(!fs::exists(killed));
    {   // Poll says when it ended.
        okaycli::Child quick;
        std::string err, o, e;
        CHECK(quick.StartDetached({"/bin/sh", "-c", "exit 0"}, "", err));
        bool ended = false;
        for (int i = 0; i < 200 && !ended; ++i) { ended = !quick.Poll(o, e); okay::thr::SleepMs(5); }
        CHECK(ended);
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
}

void TestSignOutSeen() {
    RUN_SUITE("a sign-out in the launcher is seen by OkayConsole");
    const fs::path dir = Fresh("session");
    { std::ofstream(dir / "session.txt") << "maya\ntoken-1\nrefresh-1\n"; }   // the launcher signed in (an older plain file reads too)
    okay::account::AccountService console(dir, "", "");
    CHECK(console.IsLoggedIn() && console.CurrentSession().username == "maya");
    long long stamp = console.SessionFileStamp();
    std::error_code ec;
    fs::remove(dir / "session.txt", ec);   // the launcher signed out: the file goes
    const long long now = console.SessionFileStamp();
    CHECK(now != stamp);                    // OkayConsole's watch sees the change...
    CHECK(console.SyncSessionFromDisk() && !console.IsLoggedIn());   // ...and signs out too
    stamp = now;
    { std::ofstream(dir / "session.txt") << "leo\ntoken-2\n"; }      // signed in again, as someone else
    CHECK(console.SessionFileStamp() != stamp && console.SyncSessionFromDisk() && console.CurrentSession().username == "leo");
    fs::remove_all(dir, ec);
}

void TestNotificationsAndNews() {
    RUN_SUITE("one notifications file: marks and items from the other program");
    okay::feed::Feed launcher, console;
    std::set<std::string> lKnown, cKnown;
    launcher.Upsert("update:2.1", "Update ready", "OkaySpace 2.1", okay::feed::Update, 3, 1000, 1700000000);
    console.Upsert("download:5", "Installed", "Rocket is ready to play", okay::feed::Download, -1, 1000, 1700000010);
    // OkayConsole reads the launcher's file: the launcher's notification shows there.
    okay::feed::Feed disk; disk.FromText(launcher.ToText(), 1000, 1700000020);
    console.AddKeysTo(cKnown);
    CHECK(console.MergeFrom(disk, cKnown) && console.items.size() == 2 && console.items[0].key == "download:5");
    // It is read in OkayConsole: the launcher sees it read; it is cleared in the launcher: gone in OkayConsole.
    CHECK(console.MarkRead("update:2.1"));
    disk = okay::feed::Feed(); disk.FromText(console.ToText(), 1000, 1700000030);
    launcher.AddKeysTo(lKnown);
    CHECK(launcher.MergeFrom(disk, lKnown) && launcher.Unread() == 1 && launcher.items.size() == 2);
    launcher.Clear("download:5");
    disk = okay::feed::Feed(); disk.FromText(launcher.ToText(), 1000, 1700000040);
    CHECK(console.MergeFrom(disk, cKnown) && console.items.size() == 1 && console.Unread() == 0);
    // A notification OkayConsole dropped on purpose (Remove, not a clear) does not come back from the file.
    launcher.Upsert("friend:k", "Kai wants to be your friend", "", okay::feed::Friend, -1, 1, 1700000050);
    disk = okay::feed::Feed(); disk.FromText(launcher.ToText(), 1000, 1700000060);
    CHECK(console.MergeFrom(disk, cKnown) && console.items.size() == 2);
    console.AddKeysTo(cKnown);
    console.Remove("friend:k");
    CHECK(!console.MergeFrom(disk, cKnown) && console.items.size() == 1);

    RUN_SUITE("news: the launcher's news.cfg as OkayConsole's cards");
    const std::string text = "v\tv2.910.0\nl\t- Console mode and the launcher share downloads\nl\t* One sign-in\r\nv\t2.909.0\nl\tFaster start\njunk\n";
    const std::vector<okaynews::Release> h = okaynews::ParseHistory(text);
    CHECK(h.size() == 2 && h[0].ver == "v2.910.0" && h[0].lines.size() == 2 && h[1].lines.size() == 1);
    CHECK(okaynews::ParseHistory(okaynews::HistoryText(h)).size() == 2);
    const std::vector<okaynews::Card> cards = okaynews::Cards(h, 3);
    CHECK(cards.size() == 3);
    if (cards.size() == 3) {
        CHECK(cards[0].title == "Console mode and the launcher share downloads" && cards[0].line == "What's new in v2.910.0");
        CHECK(cards[1].title == "One sign-in");
        CHECK(cards[2].title == "Faster start" && cards[2].line == "What's new in v2.909.0");
        CHECK(cards[0].key != cards[1].key);
    }
    CHECK(okaynews::Cards(h, 1).size() == 1 && okaynews::Cards({}, 3).empty());
}
}  // namespace

int main() {
    TestSingleInstanceAndNotes();
    TestDecisions();
    TestLockedWrites();
    TestSharedQueue();
    TestDetachedGame();
    TestSignOutSeen();
    TestNotificationsAndNews();
    TEST_MAIN_RESULT();
}
