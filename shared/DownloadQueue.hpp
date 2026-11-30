#pragma once
// The download queue: what the launcher's Marketplace "Get" and Downloads page use, and OkayConsole's Store and its install
// queue. Moved out of launcher/main.cpp (2026-11-30) so both programs run the same code; no second downloader. Each item
// downloads to <program>/downloads/ through the HTTP seam (okay/Platform/NativeFetch.hpp: WinHTTP on Windows, our own client
// elsewhere) on a worker thread of its own (shared/OkayThreads.hpp: no std::thread, CLAUDE.md rule 21a), with a
// "<file>.okayasset" note beside it (title, author, kind, item id) that the editor's Asset Manager reads. New with the move:
// at most `maxActive` run at once and the rest wait in order, Pause / Resume (a paused download starts again from the
// beginning when resumed; the HTTP seam keeps no partial file between runs), the speed and the time left, and "install":
// a finished .zip unpacked into the community folder (ExtractZip). Tests: tests/test_download_queue.cpp (a fake fetch, no
// network).
#include "OkayThreads.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace okaydl {
namespace fs = std::filesystem;

/// An item's state. The numbers are the launcher's old ones (0..4) plus Paused.
enum class Status : int { Queued = 0, Downloading = 1, Done = 2, Failed = 3, Cancelled = 4, Paused = 5 };
inline bool Finished(Status s) { return s == Status::Done || s == Status::Failed || s == Status::Cancelled; }
inline bool InFlight(Status s) { return s == Status::Queued || s == Status::Downloading; }
const char* StatusText(Status s);   ///< "Queued", "Downloading", "Completed", "Failed", "Canceled", "Paused"

/// Hard cap for one download (2 GiB): a wrong URL must not fill the disk. Enforced as the download's size cap and against the
/// size the server announces.
constexpr long long kMaxDownloadBytes = 2ll << 30;

/// What an item looks like to the UI (a copy, taken under the queue's lock).
struct View {
    int id = 0;
    std::string url, title, dest, kind, author, itemId;
    long long total = 0, received = 0;   ///< bytes; total 0 = not known
    Status status = Status::Queued;
    double bytesPerSec = 0.0;            ///< the recent speed (0 while not known)
    float Fraction() const;              ///< 0..1 (1 when Done; 0 when the size is not known)
    bool IsZip() const;
};

/// Seconds left at `bytesPerSec` (-1 when it cannot be told: size or speed not known).
double SecondsLeft(long long received, long long total, double bytesPerSec);
/// The time left in words: "About 3 min left", "Less than a minute left", "" when not known.
std::string TimeLeftText(double seconds);
/// "12.4 MB" ("--" for 0 or less).
std::string HumanBytes(long long bytes);
/// A file name from a URL (its last path segment, query and fragment stripped, made safe for the file system).
std::string FileNameFromUrl(const std::string& url, const std::string& fallback);
/// The size the server announces for `url` (a HEAD request through the HTTP seam; 0 when not known).
long long HeadSize(const std::string& url);
/// Unpack a .zip into `destDir` with the system's own tar (Windows 10 and later have it), else PowerShell's Expand-Archive
/// (Windows) or unzip; started with an argument list through okay's one process starter (no shell). True when it worked.
bool ExtractZip(const std::string& zip, const std::string& destDir);

/// How one item is fetched: GET `url` into `dest`, calling `progress(bytes so far, total or 0)` and stopping when `stop()`
/// says so. Returns 0 done, 1 failed, 2 stopped. The default is the HTTP seam (DefaultFetch); tests give their own.
using Fetch = std::function<int(const std::string& url, const fs::path& dest,
                                const std::function<void(long long, long long)>& progress, const std::function<bool()>& stop)>;
Fetch DefaultFetch();

class Queue {
public:
    /// `downloadsDir` is where files land; `nowSec` a clock in seconds (the speed); `maxActive` how many run at once.
    explicit Queue(fs::path downloadsDir, Fetch fetch = DefaultFetch(), int maxActive = 2);
    ~Queue();
    Queue(const Queue&) = delete;
    Queue& operator=(const Queue&) = delete;

    /// Queue a download (writes the .okayasset note). Returns its id (0 for an empty URL).
    int Add(const std::string& url, const std::string& title, const std::string& kind = {}, const std::string& author = {},
            const std::string& itemId = {});
    /// Once a frame (or so): start what may start, work out the speeds. `nowSec` is any steady clock in seconds.
    void Pump(double nowSec);
    bool Cancel(int id);   ///< stop it (Queued / Downloading / Paused); the part file is removed
    bool Pause(int id);    ///< Queued or Downloading -> Paused
    bool Resume(int id);   ///< Paused / Failed / Cancelled -> Queued (from the beginning)
    bool Remove(int id);   ///< forget a finished or paused one (waits for its worker)
    bool MoveToFront(int id);   ///< a waiting one goes first in line (it starts when a place is free)
    /// A waiting item's place in line (1 = next), 0 when it is not waiting.
    int PlaceInLine(int id) const;
    void ClearFinished();
    std::vector<View> Items() const;
    bool Find(int id, View& out) const;
    int Active() const;    ///< queued + downloading (the Downloads badge)
    /// Stop everything and wait for the workers (the program is closing). Called by the destructor too.
    void Shutdown();
    /// A row with no worker, for the demo screens and the screenshots (OKAY_UI_DEMO_*).
    void AddForDemo(const View& v);
    const fs::path& Dir() const { return dir_; }

private:
    struct Item;
    static int Worker(void* data);
    fs::path dir_;
    Fetch fetch_;
    int maxActive_ = 2;
    okay::thr::Mutex* mutex_ = nullptr;
    std::vector<std::shared_ptr<Item>> items_;
    int nextId_ = 1;
};

}  // namespace okaydl
