// The download queue (DownloadQueue.hpp): moved out of launcher/main.cpp's download manager (DlItem, DlWorker, StartDownload,
// ActiveDownloads, FileNameFromUrl, HeadSize, ExtractZip) and given a queue order, Pause / Resume and the time left. Our own code.
#include "DownloadQueue.hpp"
#include "../launcher/NetGuard.hpp"          // launcher/: ShellSafeUrl, ParseLastContentLength
#include "Process.hpp"                       // tools/okay-cli: okay's one place that starts a program (no shell)
#include "okay/Platform/NativeFetch.hpp"     // the HTTP seam: FetchToFile, HeadDump

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>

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

Queue::Queue(fs::path downloadsDir, Fetch fetch, int maxActive)
    : dir_(std::move(downloadsDir)), fetch_(std::move(fetch)), maxActive_(std::max(1, maxActive)), mutex_(okay::thr::CreateMutex()) {}

Queue::~Queue() {
    Shutdown();
    if (mutex_) { okay::thr::DestroyMutex(mutex_); mutex_ = nullptr; }
}

int Queue::Add(const std::string& url, const std::string& title, const std::string& kind, const std::string& author,
               const std::string& itemId) {
    if (url.empty()) return 0;
    std::error_code ec;
    fs::create_directories(dir_, ec);
    const std::string base = FileNameFromUrl(url, title.empty() ? "download" : title);
    fs::path dest = dir_ / base;
    for (int n = 1; fs::exists(dest, ec); ++n) dest = dir_ / (std::to_string(n) + "_" + base);   // never over an existing file
    auto d = std::make_shared<Item>();
    d->owner = this;
    d->v.url = url; d->v.title = title.empty() ? base : title; d->v.kind = kind; d->v.author = author; d->v.itemId = itemId;
    d->v.dest = dest.string(); d->part = dest.string() + ".part";
    {   // The note the editor's Asset Manager reads (title / author / kind / item id).
        std::ofstream meta(dest.string() + ".okayasset");
        auto clean = [](std::string v) { for (char& c : v) if (c == '\n' || c == '\r') c = ' '; return v; };
        meta << "title=" << clean(d->v.title) << "\n" << "author=" << clean(author) << "\n"
             << "kind=" << clean(kind) << "\n" << "id=" << clean(itemId) << "\n"
             << "url=" << clean(url) << "\n" << "time=" << (long long)std::time(nullptr) << "\n";
    }
    Lock l(mutex_);
    d->v.id = nextId_++;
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
    Lock l(q->mutex_);
    if (r == 0 && !d->stopReq) {
        fs::remove(dest, ec);
        fs::rename(part, dest, ec);
        if (d->v.total <= 0) d->v.total = d->v.received;
        d->v.status = ec ? Status::Failed : Status::Done;
    } else {
        fs::remove(part, ec);
        d->v.status = d->stopReq ? d->stopAs : Status::Failed;
        if (d->v.status != Status::Failed) d->v.received = 0;
    }
    d->v.bytesPerSec = 0.0;
    return 0;
}

void Queue::Pump(double nowSec) {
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
    Lock l(mutex_);
    int n = 0;
    for (const auto& d : items_) {
        if (d->v.status != Status::Queued) continue;
        ++n;
        if (d->v.id == id) return n;
    }
    return 0;
}
void Queue::ClearFinished() {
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
    std::vector<View> out;
    out.reserve(items_.size());
    for (const auto& d : items_) out.push_back(d->v);
    return out;
}
bool Queue::Find(int id, View& out) const {
    Lock l(mutex_);
    for (const auto& d : items_) if (d->v.id == id) { out = d->v; return true; }
    return false;
}
int Queue::Active() const {
    Lock l(mutex_);
    int n = 0;
    for (const auto& d : items_) if (InFlight(d->v.status)) ++n;
    return n;
}
void Queue::Shutdown() {
    std::vector<okay::thr::Thread*> wait;
    {
        Lock l(mutex_);
        for (auto& d : items_) { d->stopReq = true; d->stopAs = Status::Cancelled; if (d->th) { wait.push_back(d->th); d->th = nullptr; } }
    }
    for (okay::thr::Thread* t : wait) okay::thr::WaitThread(t, nullptr);
    Lock l(mutex_);
    items_.clear();
}
void Queue::AddForDemo(const View& v) {
    auto d = std::make_shared<Item>();
    d->owner = this; d->v = v; d->demo = true;
    Lock l(mutex_);
    d->v.id = nextId_++;
    items_.push_back(d);
}

}  // namespace okaydl
