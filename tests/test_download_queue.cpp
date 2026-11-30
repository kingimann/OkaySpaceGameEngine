// The download queue the launcher and OkayConsole share (shared/DownloadQueue.hpp), with a fake fetch (no network): items wait
// in order and at most `maxActive` run, the progress and the speed, Pause / Resume / Cancel / Retry / Remove, a failure, the
// file renamed into place and its .okayasset note, the time left in words, and the file names made from URLs.
#include "test_framework.hpp"
#include "DownloadQueue.hpp"

#include <atomic>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <unistd.h>

namespace fs = std::filesystem;
namespace D = okaydl;

namespace {
// The fake server: each URL waits until it is released (or stopped), reporting `got` bytes of `total`.
struct Fake {
    std::map<std::string, int> release;   // url -> 0 wait, 1 finish, 2 fail (read under the queue's worker; ints set before the poll)
    std::atomic<int> started{0};
    okay::thr::Mutex* m = okay::thr::CreateMutex();
    int Get(const std::string& u) { okay::thr::LockMutex(m); const int v = release[u]; okay::thr::UnlockMutex(m); return v; }
    void Set(const std::string& u, int v) { okay::thr::LockMutex(m); release[u] = v; okay::thr::UnlockMutex(m); }
};
Fake* g_fake = nullptr;
int FakeFetch(const std::string& url, const fs::path& dest, const std::function<void(long long, long long)>& progress, const std::function<bool()>& stop) {
    ++g_fake->started;
    progress(0, 1000);
    for (int i = 0; i < 4000; ++i) {
        if (stop()) return 2;
        progress(250, 1000);
        const int r = g_fake->Get(url);
        if (r == 1) { std::ofstream(dest, std::ios::binary) << "data"; progress(1000, 1000); return 0; }
        if (r == 2) return 1;
        okay::thr::SleepMs(2);
    }
    return 1;
}
// Wait (up to 4 s) until `id` has `st`.
bool WaitFor(D::Queue& q, int id, D::Status st) {
    for (int i = 0; i < 2000; ++i) {
        q.Pump(i * 0.01);
        D::View v;
        if (q.Find(id, v) && v.status == st) return true;
        okay::thr::SleepMs(2);
    }
    return false;
}
D::Status StatusOf(D::Queue& q, int id) { D::View v; q.Find(id, v); return v.status; }
}  // namespace

int main() {
    RUN_SUITE("words and names");
    CHECK(D::FileNameFromUrl("https://x.y/files/My%20Game.zip?token=1#a", "f") == "My_20Game.zip");
    CHECK(D::FileNameFromUrl("https://x.y/", "fallback") == "x.y" || D::FileNameFromUrl("https://x.y/", "fallback") == "fallback");
    CHECK(D::FileNameFromUrl("", "") == "download");
    CHECK(D::SecondsLeft(250, 1000, 75.0) == 10.0 && D::SecondsLeft(0, 0, 10.0) < 0 && D::SecondsLeft(0, 100, 0.0) < 0);
    CHECK(D::TimeLeftText(-1).empty() && D::TimeLeftText(30) == "Less than a minute left");
    CHECK(D::TimeLeftText(150) == "About 3 min left" && D::TimeLeftText(3600 + 600) == "About 1 h 10 min left" && D::TimeLeftText(7200) == "About 2 h left");
    CHECK(D::HumanBytes(0) == "--" && D::HumanBytes(1536) == "1.5 KB" && D::HumanBytes(3 * 1024 * 1024) == "3.0 MB");
    CHECK(std::string(D::StatusText(D::Status::Paused)) == "Paused" && D::Finished(D::Status::Cancelled) && !D::Finished(D::Status::Paused));
    { D::View v; v.dest = "a/b.ZIP"; v.total = 200; v.received = 50; CHECK(v.IsZip() && v.Fraction() == 0.25f); v.status = D::Status::Done; CHECK(v.Fraction() == 1.0f); }

    RUN_SUITE("the queue");
    Fake fake; g_fake = &fake;
    const fs::path dir = fs::temp_directory_path() / ("okay_dlq_" + std::to_string(::getpid()));
    std::error_code ec; fs::remove_all(dir, ec);
    {
        D::Queue q(dir, FakeFetch, 2);
        CHECK(q.Add("", "nothing") == 0);
        const int a = q.Add("https://h/a.zip", "Game A", "game", "maya", "11");
        const int b = q.Add("https://h/b.zip", "Game B");
        const int c = q.Add("https://h/c.zip", "Game C");
        CHECK(a && b && c && q.Active() == 3);
        {   // the note beside the file
            std::ifstream f(dir / "a.zip.okayasset"); std::string all((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            CHECK(all.find("title=Game A") != std::string::npos && all.find("id=11") != std::string::npos && all.find("author=maya") != std::string::npos);
        }
        CHECK(WaitFor(q, a, D::Status::Downloading) && WaitFor(q, b, D::Status::Downloading));
        q.Pump(100.0);
        CHECK(StatusOf(q, c) == D::Status::Queued);   // only two at once; C waits its turn
        {   // another waits behind C, then goes first in line
            const int w = q.Add("https://h/w.zip", "Game W");
            CHECK(q.PlaceInLine(c) == 1 && q.PlaceInLine(w) == 2 && q.PlaceInLine(a) == 0);
            CHECK(q.MoveToFront(w) && q.PlaceInLine(w) == 1 && q.PlaceInLine(c) == 2 && !q.MoveToFront(a));
            CHECK(q.MoveToFront(c) && q.Cancel(w) && StatusOf(q, w) == D::Status::Cancelled);
        }
        // A finishes: the file is in place, C starts.
        fake.Set("https://h/a.zip", 1);
        CHECK(WaitFor(q, a, D::Status::Done));
        CHECK(fs::exists(dir / "a.zip") && !fs::exists(dir / "a.zip.part"));
        CHECK(WaitFor(q, c, D::Status::Downloading));
        { D::View v; q.Find(a, v); CHECK(v.received == 1000 && v.total == 1000 && v.Fraction() == 1.0f); }
        // Pause B: it stops and C keeps going; a queued one could start in its place.
        CHECK(q.Pause(b) && WaitFor(q, b, D::Status::Paused));
        { D::View v; q.Find(b, v); CHECK(v.received == 0); }
        CHECK(!q.Pause(a));   // a finished one cannot be paused
        // Resume B: it waits again, then runs.
        CHECK(q.Resume(b) && WaitFor(q, b, D::Status::Downloading));
        // C fails, then is tried again.
        fake.Set("https://h/c.zip", 2);
        CHECK(WaitFor(q, c, D::Status::Failed));
        fake.Set("https://h/c.zip", 0);
        CHECK(q.Resume(c) && WaitFor(q, c, D::Status::Downloading));
        // Cancel C while it runs; cancel a queued one at once.
        CHECK(q.Cancel(c) && WaitFor(q, c, D::Status::Cancelled));
        const int d = q.Add("https://h/d.zip", "Game D");
        CHECK(q.Pause(d) && StatusOf(q, d) == D::Status::Paused && q.Cancel(d) && StatusOf(q, d) == D::Status::Cancelled);
        // Remove: not while it runs; a finished one goes.
        CHECK(!q.Remove(b));
        { D::View gone; CHECK(q.Remove(a) && !q.Find(a, gone)); }
        q.ClearFinished();
        CHECK(q.Items().size() == 1 && q.Items()[0].id == b && q.Active() == 1);
        // A demo row has no worker.
        D::View demo; demo.title = "Demo"; demo.status = D::Status::Downloading; demo.received = 10; demo.total = 100;
        q.AddForDemo(demo);
        q.Pump(200.0);
        CHECK(q.Items().size() == 2 && q.Items()[1].title == "Demo");
        // A second file of the same name does not overwrite the first.
        const int e = q.Add("https://h/a.zip", "Game A again");
        D::View ev; q.Find(e, ev);
        CHECK(fs::path(ev.dest).filename() == "1_a.zip");
        q.Shutdown();   // stops B and the rest, waits for the workers
        CHECK(q.Items().empty());
    }
    CHECK(fake.started >= 5);
    fs::remove_all(dir, ec);
    TEST_MAIN_RESULT();
}
