// The download queue (DownloadQueue.hpp): moved out of launcher/main.cpp's download manager (DlItem, DlWorker, StartDownload,
// ActiveDownloads, FileNameFromUrl, HeadSize, ExtractZip) and given a queue order, Pause / Resume and the time left. Our own code.
#include "DownloadQueue.hpp"
#include "../launcher/NetGuard.hpp"          // launcher/: ShellSafeUrl, ParseLastContentLength
#include "Process.hpp"                       // tools/okay-cli: okay's one place that starts a program (no shell)
#include "okay/Platform/NativeFetch.hpp"     // the HTTP seam: FetchToFile, HeadDump
#include "FileLock.hpp"                      // shared/: the lock the two programs' queue files are written under
#include "NotificationFeed.hpp"              // shared/: okay::feed::Feed::Esc / Unesc (the tab-split line escapes)
#include "okay/Core/StringUtil.hpp"          // okay::str::SplitExact

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>

namespace okaydl {

const char* StatusText(Status s) {
    switch (s) {
        case Status::Queued: return "Queued";
        case Status::Downloading: return "Downloading";
        case Status::Done: return "Completed";
        case Status::Failed: return "Failed";
        case Status::Cancelled: return "Canceled";
        case Status::Paused: return "Paused";
    }
    return "";
}

float View::Fraction() const {
    if (status == Status::Done) return 1.0f;
    if (total <= 0) return 0.0f;
    return std::clamp((float)((double)received / (double)total), 0.0f, 1.0f);
}
bool View::IsZip() const {
    if (dest.size() < 4) return false;
    std::string ext = dest.substr(dest.size() - 4);
    for (char& c : ext) c = (char)std::tolower((unsigned char)c);
    return ext == ".zip";
}

double SecondsLeft(long long received, long long total, double bytesPerSec) {
    if (total <= 0 || bytesPerSec <= 1.0 || received < 0) return -1.0;
    return (double)std::max(0ll, total - received) / bytesPerSec;
}
std::string TimeLeftText(double seconds) {
    if (seconds < 0.0) return {};
    if (seconds < 60.0) return "Less than a minute left";
    const long mins = (long)std::ceil(seconds / 60.0);
    if (mins < 60) return "About " + std::to_string(mins) + " min left";
    const long h = mins / 60, m = mins % 60;
    return "About " + std::to_string(h) + " h " + (m ? std::to_string(m) + " min " : std::string()) + "left";
}
std::string HumanBytes(long long b) {
    char out[32];
    if (b <= 0) std::snprintf(out, sizeof(out), "--");
    else if (b < 1024) std::snprintf(out, sizeof(out), "%lld B", b);
    else if (b < 1024 * 1024) std::snprintf(out, sizeof(out), "%.1f KB", b / 1024.0);
    else if (b < 1024LL * 1024 * 1024) std::snprintf(out, sizeof(out), "%.1f MB", b / (1024.0 * 1024));
    else std::snprintf(out, sizeof(out), "%.2f GB", b / (1024.0 * 1024 * 1024));
    return out;
}

std::string FileNameFromUrl(const std::string& url, const std::string& fallback) {
    std::string u = url;
    auto q = u.find('?'); if (q != std::string::npos) u = u.substr(0, q);
    auto h = u.find('#'); if (h != std::string::npos) u = u.substr(0, h);
    while (!u.empty() && u.back() == '/') u.pop_back();
    auto s = u.find_last_of('/');
    std::string name = (s == std::string::npos) ? u : u.substr(s + 1);
    if (name.empty()) name = fallback;
    std::string out;   // safe for the file system
    for (char c : name) out += (std::isalnum((unsigned char)c) || c == '.' || c == '-' || c == '_') ? c : '_';
    if (out.empty()) out = "download";
    return out;
}

long long HeadSize(const std::string& url) {
    if (!okay::netguard::ShellSafeUrl(url)) return 0;
    std::string dump;   // the HTTP seam: WinHTTP / our own client
    if (!okay::http::HeadDump(url, "OkaySpace-Launcher", dump)) return 0;
    return okay::netguard::ParseLastContentLength(dump);
}

bool ExtractZip(const std::string& zip, const std::string& destDir) {
    std::error_code ec;
    fs::create_directories(fs::u8path(destDir), ec);
    if (okaycli::Run({"tar", "-xf", zip, "-C", destDir}, "", true).exitCode == 0) return true;   // Windows 10+ ships bsdtar
#if defined(_WIN32)
    auto quoted = [](const std::string& s) {   // a PowerShell single-quoted string: ' doubled
        std::string q = "'";
        for (char c : s) { q += c; if (c == '\'') q += '\''; }
        return q + "'";
    };
    return okaycli::Run({"powershell", "-NoProfile", "-NonInteractive", "-Command",
                         "Expand-Archive -Force -LiteralPath " + quoted(zip) + " -DestinationPath " + quoted(destDir)}, "", true).exitCode == 0;
#else
    return okaycli::Run({"unzip", "-o", zip, "-d", destDir}, "", true).exitCode == 0;
#endif
}

Fetch DefaultFetch() {
    return [](const std::string& url, const fs::path& dest, const std::function<void(long long, long long)>& progress,
              const std::function<bool()>& stop) -> int {
        const long long total = HeadSize(url);
        progress(0, total);
        // The announced size is a hard limit, not just a progress hint.
        if (total > kMaxDownloadBytes || !okay::netguard::ShellSafeUrl(url)) return 1;
        okay::http::OwnDownloadSpec sp;
        sp.userAgent = "OkaySpace-Launcher"; sp.maxBytes = (uint64_t)kMaxDownloadBytes; sp.retries = 2;
        sp.onBytes = [&](uint64_t n) { progress((long long)n, total); };
        sp.cancelled = stop;
        const okay::http::OwnDownloadResult r = okay::http::FetchToFile(url, dest, sp);
        if (r.outcome == okay::http::OwnOutcome::Cancelled) return 2;
        if (r.outcome == okay::http::OwnOutcome::Ok && r.bytes > 0) { progress((long long)r.bytes, total > 0 ? total : (long long)r.bytes); return 0; }
        return 1;
    };
}

// ---- The queue ----------------------------------------------------------------------------------------------------------

struct Queue::Item {
    View v;
    std::string part;
    bool stopReq = false;      // the worker should stop (cancel or pause)
    Status stopAs = Status::Cancelled;
    okay::thr::Thread* th = nullptr;
    bool demo = false;
    // The speed: bytes at the last sample and when.
    long long sampleBytes = 0; double sampleAt = -1.0;
    Queue* owner = nullptr;
};

namespace {
struct Lock {
    explicit Lock(okay::thr::Mutex* m) : m_(m) { if (m_) okay::thr::LockMutex(m_); }
    ~Lock() { if (m_) okay::thr::UnlockMutex(m_); }
    okay::thr::Mutex* m_;
};
}  // namespace

// ---- Linking the two programs' queues (DownloadQueue.hpp, "One queue for both programs") ------------------------------

struct Queue::Link {
    okayfile::FileLock owner;     // held while this program runs the downloads
    bool isOwner = false;
    std::vector<View> snapshot;   // a follower's copy of the owner's list (plus what it asked since)
    std::vector<View> pending;    // a follower's Gets the owner's list does not show yet (kept in its copy until it does)
    std::string lastRead;         // the list's text as last read (a follower) or written (the owner)
    double nextLook = -1.0;       // when to look again (a follower: the list, and the lock every second)
    double nextLock = -1.0;
    double nextWrite = -1.0;
};

namespace {
// The fields are escaped as the notification feed's file is (\\ \t \n): one way to write a tab-split line.
std::string Esc(const std::string& v) { return okay::feed::Feed::Esc(v); }
std::string Unesc(const std::string& v) { return okay::feed::Feed::Unesc(v); }
std::vector<std::string> Fields(const std::string& line) { return okay::str::SplitExact(line, '\t'); }
std::string StateLine(const View& v, bool handOver) {
    Status st = v.status;
    long long got = v.received;
    if (handOver && st == Status::Downloading) { st = Status::Queued; got = 0; }   // the next owner starts it again
    std::ostringstream o;
    o << "i\t" << v.id << '\t' << (int)st << '\t' << got << '\t' << v.total << '\t' << (long long)v.bytesPerSec << '\t' << v.install
      << '\t' << Esc(v.url) << '\t' << Esc(v.title) << '\t' << Esc(v.dest) << '\t' << Esc(v.kind) << '\t' << Esc(v.author) << '\t'
      << Esc(v.itemId) << '\t' << Esc(v.installTo) << '\n';
    return o.str();
}
bool ParseState(const std::string& text, std::vector<View>& out) {
    out.clear();
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        const std::vector<std::string> c = Fields(line);
        if (c.size() != 14 || c[0] != "i") continue;
        View v;
        v.id = std::atoi(c[1].c_str());
        const int st = std::atoi(c[2].c_str());
        if (v.id <= 0 || st < 0 || st > 5) continue;
        v.status = (Status)st;
        v.received = std::atoll(c[3].c_str()); v.total = std::atoll(c[4].c_str()); v.bytesPerSec = (double)std::atoll(c[5].c_str());
        v.install = std::atoi(c[6].c_str());
        v.url = Unesc(c[7]); v.title = Unesc(c[8]); v.dest = Unesc(c[9]); v.kind = Unesc(c[10]); v.author = Unesc(c[11]);
        v.itemId = Unesc(c[12]); v.installTo = Unesc(c[13]);
        out.push_back(v);
    }
    return true;
}
}  // namespace

Queue::Queue(fs::path downloadsDir, Fetch fetch, int maxActive)
    : dir_(std::move(downloadsDir)), fetch_(std::move(fetch)), maxActive_(std::max(1, maxActive)), mutex_(okay::thr::CreateMutex()) {
    extract_ = ExtractZip;
}

void Queue::SetExtract(Extract e) { Lock l(mutex_); extract_ = e ? std::move(e) : Extract(ExtractZip); }
bool Queue::Shared() const { return link_ != nullptr; }
bool Queue::Owner() const { return !link_ || link_->isOwner; }
bool Queue::Following() const { return link_ && !link_->isOwner; }

int Queue::NewId() {
    if (!link_) { Lock l(mutex_); return nextId_++; }
    int id = 0;
    okayfile::RewriteLocked(dir_ / "queue_ids.txt", [&](std::string& text) {
        id = std::max(1, std::atoi(text.c_str()));
        text = std::to_string(id + 1) + "\n";
        return true;
    });
    return id;
}

void Queue::Ask(const std::string& line) {
    okayfile::RewriteLocked(dir_ / "queue_requests.txt", [&](std::string& text) {
        if (!text.empty() && text.back() != '\n') text += '\n';
        text += line + "\n";
        return true;
    });
}

bool Queue::Share() {
    if (link_) return link_->isOwner;
    std::error_code ec;
    fs::create_directories(dir_, ec);
    link_.reset(new Link());
    std::string err; bool busy = false;
    if (link_->owner.TryAcquire(dir_ / "queue_owner.lock", err, &busy) || !busy) BecomeOwner();   // (a lock that cannot be made: run them here)
    else ReadPublished();
    return link_->isOwner;
}

void Queue::BecomeOwner() {
    std::string text;
    okayfile::RewriteLocked(dir_ / "queue.txt", [&](std::string& t) { text = t; return false; });
    std::vector<View> views;
    ParseState(text, views);
    int maxId = 0;
    {
        Lock l(mutex_);
        link_->isOwner = true;
        link_->snapshot.clear();
        link_->pending.clear();   // (its Gets are in the requests file: taken below)
        for (View v : views) {
            bool known = false;
            for (const auto& d : items_) if (d->v.id == v.id) known = true;
            if (known) continue;
            if (v.status == Status::Downloading) { v.status = Status::Queued; v.received = 0; }   // the last owner was running it
            if (v.install == 1) v.install = 0;                                                    // ...or installing it: again
            v.bytesPerSec = 0.0;
            auto d = std::make_shared<Item>();
            d->owner = this; d->v = v; d->part = v.dest + ".part";
            items_.push_back(d);
            maxId = std::max(maxId, v.id);
        }
        for (const auto& d : items_) maxId = std::max(maxId, d->v.id);
    }
    okayfile::RewriteLocked(dir_ / "queue_ids.txt", [&](std::string& t) {   // ids go on after every id in the list
        if (std::atoi(t.c_str()) > maxId) return false;
        t = std::to_string(maxId + 1) + "\n";
        return true;
    });
    TakeRequests();
}

void Queue::TakeRequests() {
    std::string text;
    okayfile::RewriteLocked(dir_ / "queue_requests.txt", [&](std::string& t) {
        if (t.empty()) return false;
        text.swap(t);
        return true;   // (written back empty)
    });
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        const std::vector<std::string> c = Fields(line);
        if (c.empty()) continue;
        const int id = c.size() > 1 ? std::atoi(c[1].c_str()) : 0;
        if (c[0] == "add" && c.size() == 8 && id > 0) AddWithId(id, Unesc(c[2]), Unesc(c[3]), Unesc(c[4]), Unesc(c[5]), Unesc(c[6]), Unesc(c[7]));
        else if (c[0] == "pause") Pause(id);
        else if (c[0] == "resume") Resume(id);
        else if (c[0] == "cancel") Cancel(id);
        else if (c[0] == "remove") Remove(id);
        else if (c[0] == "front") MoveToFront(id);
        else if (c[0] == "clear") ClearFinished();
    }
}

void Queue::Publish(double nowSec, bool force, bool handOver) {
    if (!link_ || !link_->isOwner) return;
    if (!force && nowSec < link_->nextWrite) return;
    link_->nextWrite = nowSec + 0.25;
    std::string text = "okaydl 1\n";
    for (const View& v : Items()) text += StateLine(v, handOver);
    if (!force && text == link_->lastRead) return;
    link_->lastRead = text;
    okayfile::RewriteLocked(dir_ / "queue.txt", [&](std::string& t) { t = text; return true; });
}

void Queue::ReadPublished() {
    std::string text;
    okayfile::RewriteLocked(dir_ / "queue.txt", [&](std::string& t) { text = t; return false; });
    if (text == link_->lastRead) return;
    link_->lastRead = text;
    std::vector<View> views;
    ParseState(text, views);
    Lock l(mutex_);
    auto& pend = link_->pending;
    pend.erase(std::remove_if(pend.begin(), pend.end(), [&](const View& p) {
        for (const View& v : views) if (v.id == p.id) return true;   // the owner has it now
        return false;
    }), pend.end());
    for (const View& p : pend) views.push_back(p);   // not taken yet: still shown in line
    link_->snapshot = views;
}

bool Queue::StepLocal(int id, int what) {
    Lock l(mutex_);
    auto& snap = link_->snapshot;
    for (auto it = snap.begin(); it != snap.end(); ++it) {
        if (it->id != id) continue;
        View& v = *it;
        switch (what) {
            case 0: if (!InFlight(v.status)) return false; v.status = Status::Paused; return true;
            case 1: if (v.status != Status::Paused && v.status != Status::Failed && v.status != Status::Cancelled) return false;
                    v.status = Status::Queued; v.received = 0; return true;
            case 2: if (Finished(v.status)) return false; v.status = Status::Cancelled; v.received = 0; return true;
            case 3: {
                if (v.status == Status::Downloading) return false;
                auto& pend = link_->pending;
                pend.erase(std::remove_if(pend.begin(), pend.end(), [&](const View& p) { return p.id == id; }), pend.end());
                snap.erase(it);
                return true;
            }
            case 4: { if (v.status != Status::Queued) return false; View keep = v; snap.erase(it); snap.insert(snap.begin(), keep); return true; }
            default: return false;
        }
    }
    return false;
}

Queue::~Queue() {
    Shutdown();
    if (mutex_) { okay::thr::DestroyMutex(mutex_); mutex_ = nullptr; }
}

int Queue::Add(const std::string& url, const std::string& title, const std::string& kind, const std::string& author,
               const std::string& itemId, const std::string& installTo) {
    if (url.empty()) return 0;
    const int id = NewId();
    if (Following()) {   // the owner downloads it: ask, and show it in line at once
        Ask("add\t" + std::to_string(id) + "\t" + Esc(url) + "\t" + Esc(title) + "\t" + Esc(kind) + "\t" + Esc(author) + "\t" + Esc(itemId) + "\t" + Esc(installTo));
        View v; v.id = id; v.url = url; v.title = title.empty() ? FileNameFromUrl(url, "download") : title; v.kind = kind; v.author = author;
        v.itemId = itemId; v.installTo = installTo;
        Lock l(mutex_);
        link_->snapshot.push_back(v);
        link_->pending.push_back(v);
        return id;
    }
    return AddWithId(id, url, title, kind, author, itemId, installTo);
}

int Queue::AddWithId(int id, const std::string& url, const std::string& title, const std::string& kind, const std::string& author,
                     const std::string& itemId, const std::string& installTo) {
    if (url.empty() || id <= 0) return 0;
    std::error_code ec;
    fs::create_directories(dir_, ec);
    const std::string base = FileNameFromUrl(url, title.empty() ? "download" : title);
    fs::path dest = dir_ / base;
    auto taken = [&](const fs::path& p) {   // never over an existing file, nor one an item in line will write
        if (fs::exists(p, ec)) return true;
        Lock l(mutex_);
        for (const auto& it : items_) if (fs::path(it->v.dest) == p) return true;
        return false;
    };
    for (int n = 1; taken(dest); ++n) dest = dir_ / (std::to_string(n) + "_" + base);
    auto d = std::make_shared<Item>();
    d->owner = this;
    d->v.url = url; d->v.title = title.empty() ? base : title; d->v.kind = kind; d->v.author = author; d->v.itemId = itemId;
    d->v.installTo = installTo;
    d->v.dest = dest.string(); d->part = dest.string() + ".part";
    {   // The note the editor's Asset Manager reads (title / author / kind / item id).
        std::ofstream meta(dest.string() + ".okayasset", std::ios::binary);   // binary: "\n" lines on every OS, not "\r\n" on Windows
        auto clean = [](std::string v) { for (char& c : v) if (c == '\n' || c == '\r') c = ' '; return v; };
        meta << "title=" << clean(d->v.title) << "\n" << "author=" << clean(author) << "\n"
             << "kind=" << clean(kind) << "\n" << "id=" << clean(itemId) << "\n"
             << "url=" << clean(url) << "\n" << "time=" << (long long)std::time(nullptr) << "\n";
    }
    Lock l(mutex_);
    for (const auto& it : items_) if (it->v.id == id) return id;   // (a request seen twice)
    d->v.id = id;
    nextId_ = std::max(nextId_, id + 1);
    items_.push_back(d);
    return d->v.id;
}

int Queue::Worker(void* data) {
    Item* d = static_cast<Item*>(data);
    Queue* q = d->owner;
    std::string url; fs::path part, dest;
    {
        Lock l(q->mutex_);
        url = d->v.url; part = fs::path(d->part); dest = fs::path(d->v.dest);
    }
    std::error_code ec;
    fs::remove(part, ec);
    const int r = q->fetch_(url, part,
        [&](long long got, long long total) {
            Lock l(q->mutex_);
            d->v.received = got;
            if (total > 0) d->v.total = total;
        },
        [&] { Lock l(q->mutex_); return d->stopReq; });
    bool installIt = false, done = false;
    std::string installTo;
    Extract extract;
    {
        Lock l(q->mutex_);
        done = r == 0 && !d->stopReq;
        if (done) {
            fs::remove(dest, ec);
            fs::rename(part, dest, ec);
            if (d->v.total <= 0) d->v.total = d->v.received;
            installIt = !ec && !d->v.installTo.empty();
            if (installIt) { d->v.install = 1; installTo = d->v.installTo; extract = q->extract_; }   // still "Downloading" while it unpacks
            else d->v.status = ec ? Status::Failed : Status::Done;
        }
    }
    if (installIt) {   // asked to be installed: unpacked here, by the program that runs the downloads
        const bool ok = extract && extract(dest.string(), installTo);
        Lock l(q->mutex_);
        d->v.install = ok ? 2 : 3;
        d->v.status = Status::Done;
        d->v.bytesPerSec = 0.0;
        return 0;
    }
    Lock l(q->mutex_);
    if (!done) {
        fs::remove(part, ec);
        d->v.status = d->stopReq ? d->stopAs : Status::Failed;
        if (d->v.status != Status::Failed) d->v.received = 0;
    }
    d->v.bytesPerSec = 0.0;
    return 0;
}

void Queue::Pump(double nowSec) {
    if (link_ && !link_->isOwner) {   // a follower: the owner's list; the downloads when the owner has gone
        if (nowSec < link_->nextLook) return;
        link_->nextLook = nowSec + 0.25;
        if (nowSec >= link_->nextLock) {
            link_->nextLock = nowSec + 1.0;
            std::string err;
            if (link_->owner.TryAcquire(dir_ / "queue_owner.lock", err)) BecomeOwner();
        }
        if (!link_->isOwner) { ReadPublished(); return; }
    }
    if (link_) {
        if (nowSec >= link_->nextLook) { link_->nextLook = nowSec + 0.25; TakeRequests(); }
    }
    PumpOwn(nowSec);
    Publish(nowSec, false, false);
}

void Queue::PumpOwn(double nowSec) {
    std::vector<std::shared_ptr<Item>> start;
    {
        Lock l(mutex_);
        int running = 0;
        for (auto& d : items_) {
            if (d->v.status == Status::Downloading) {
                ++running;
                if (d->sampleAt < 0.0) { d->sampleAt = nowSec; d->sampleBytes = d->v.received; }
                else if (nowSec - d->sampleAt >= 0.5) {   // a smoothed speed from half-second samples
                    const double rate = (double)(d->v.received - d->sampleBytes) / (nowSec - d->sampleAt);
                    d->v.bytesPerSec = d->v.bytesPerSec <= 0.0 ? rate : d->v.bytesPerSec * 0.7 + rate * 0.3;
                    d->sampleAt = nowSec; d->sampleBytes = d->v.received;
                }
            }
        }
        for (auto& d : items_) {
            if (running >= maxActive_) break;
            if (d->v.status != Status::Queued || d->demo) continue;
            if (d->th) { okay::thr::WaitThread(d->th, nullptr); d->th = nullptr; }   // a resumed one: the old worker has ended
            d->v.status = Status::Downloading; d->stopReq = false; d->v.received = 0; d->v.bytesPerSec = 0.0; d->sampleAt = -1.0;
            ++running;
            start.push_back(d);
        }
    }
    for (auto& d : start) {
        okay::thr::Thread* t = okay::thr::CreateThread(Worker, "okay-dl", d.get());
        Lock l(mutex_);
        if (t) d->th = t; else d->v.status = Status::Failed;
    }
}

bool Queue::Cancel(int id) {
    if (Following()) { Ask("cancel\t" + std::to_string(id)); return StepLocal(id, 2); }
    Lock l(mutex_);
    for (auto& d : items_) {
        if (d->v.id != id) continue;
        if (d->v.status == Status::Downloading) { d->stopReq = true; d->stopAs = Status::Cancelled; return true; }
        if (d->v.status == Status::Queued || d->v.status == Status::Paused) { d->v.status = Status::Cancelled; d->v.received = 0; return true; }
        return false;
    }
    return false;
}
bool Queue::Pause(int id) {
    if (Following()) { Ask("pause\t" + std::to_string(id)); return StepLocal(id, 0); }
    Lock l(mutex_);
    for (auto& d : items_) {
        if (d->v.id != id) continue;
        if (d->v.status == Status::Downloading) { d->stopReq = true; d->stopAs = Status::Paused; return true; }
        if (d->v.status == Status::Queued) { d->v.status = Status::Paused; return true; }
        return false;
    }
    return false;
}
bool Queue::Resume(int id) {
    if (Following()) { Ask("resume\t" + std::to_string(id)); return StepLocal(id, 1); }
    Lock l(mutex_);
    for (auto& d : items_) {
        if (d->v.id != id) continue;
        // A worker still stopping keeps it until it has ended (its status is still Downloading).
        if (d->v.status == Status::Paused || d->v.status == Status::Failed || d->v.status == Status::Cancelled) {
            d->v.status = Status::Queued; d->v.received = 0; return true;
        }
        return false;
    }
    return false;
}
bool Queue::Remove(int id) {
    if (Following()) { Ask("remove\t" + std::to_string(id)); return StepLocal(id, 3); }
    okay::thr::Thread* th = nullptr;
    {
        Lock l(mutex_);
        for (auto it = items_.begin(); it != items_.end(); ++it) {
            if ((*it)->v.id != id) continue;
            if ((*it)->v.status == Status::Downloading) return false;
            th = (*it)->th;
            items_.erase(it);
            break;
        }
    }
    if (th) okay::thr::WaitThread(th, nullptr);
    return true;
}
bool Queue::MoveToFront(int id) {
    if (Following()) { Ask("front\t" + std::to_string(id)); return StepLocal(id, 4); }
    Lock l(mutex_);
    for (auto it = items_.begin(); it != items_.end(); ++it) {
        if ((*it)->v.id != id) continue;
        if ((*it)->v.status != Status::Queued) return false;
        auto d = *it;
        items_.erase(it);
        items_.insert(items_.begin(), d);   // Pump starts waiting items in list order
        return true;
    }
    return false;
}
int Queue::PlaceInLine(int id) const {
    int n = 0;
    for (const View& v : Items()) {
        if (v.status != Status::Queued) continue;
        ++n;
        if (v.id == id) return n;
    }
    return 0;
}
void Queue::ClearFinished() {
    if (Following()) {
        Ask("clear");
        Lock l(mutex_);
        auto& snap = link_->snapshot;
        snap.erase(std::remove_if(snap.begin(), snap.end(), [](const View& v) { return Finished(v.status); }), snap.end());
        return;
    }
    std::vector<okay::thr::Thread*> wait;
    {
        Lock l(mutex_);
        for (auto it = items_.begin(); it != items_.end();) {
            if (Finished((*it)->v.status)) { if ((*it)->th) wait.push_back((*it)->th); it = items_.erase(it); }
            else ++it;
        }
    }
    for (okay::thr::Thread* t : wait) okay::thr::WaitThread(t, nullptr);
}
std::vector<View> Queue::Items() const {
    Lock l(mutex_);
    if (link_ && !link_->isOwner) return link_->snapshot;
    std::vector<View> out;
    out.reserve(items_.size());
    for (const auto& d : items_) out.push_back(d->v);
    return out;
}
bool Queue::Find(int id, View& out) const {
    for (const View& v : Items()) if (v.id == id) { out = v; return true; }
    return false;
}
int Queue::Active() const {
    int n = 0;
    for (const View& v : Items()) if (InFlight(v.status)) ++n;
    return n;
}
void Queue::Shutdown() {
    // Linked: leave the list for the other program, the running downloads put back in line, then let go of the downloads.
    if (link_ && link_->isOwner) Publish(0.0, true, true);
    std::vector<okay::thr::Thread*> wait;
    {
        Lock l(mutex_);
        for (auto& d : items_) { d->stopReq = true; d->stopAs = Status::Cancelled; if (d->th) { wait.push_back(d->th); d->th = nullptr; } }
    }
    for (okay::thr::Thread* t : wait) okay::thr::WaitThread(t, nullptr);
    {
        Lock l(mutex_);
        items_.clear();
        if (link_) { link_->isOwner = false; link_->snapshot.clear(); }
    }
    if (link_) link_->owner.Release();   // only now: the other program may take over
}
void Queue::AddForDemo(const View& v) {
    auto d = std::make_shared<Item>();
    d->owner = this; d->v = v; d->demo = true;
    Lock l(mutex_);
    if (link_ && !link_->isOwner) { View dv = v; dv.id = nextId_++; link_->snapshot.push_back(dv); return; }
    d->v.id = nextId_++;
    items_.push_back(d);
}

}  // namespace okaydl
