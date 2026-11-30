#pragma once
// Downloads for the installation core (owner request 2026-11-30: "support pausing, resuming and retrying downloads";
// "verify downloaded files using cryptographic hashes").
//
// The queue keeps each file's bytes in "<dest>.part" next to its destination (in the install's staging folder), so a
// pause, a dropped connection, a closed installer or a power cut never loses what already arrived: the next run asks
// the server for the rest with an HTTP Range request. A file is only Done when the whole of it is at `dest` AND the
// core has hashed it again with the engine's SHA-256 and it matches the manifest; a mismatch deletes it (never "keep
// it anyway") and the file is fetched once more from byte 0 before it counts as failed. A file already at `dest` with
// the right SHA-256 is not downloaded again.
//
// The bytes come through a transfer function (the HTTP seam), so the queue is tested with a fake one and with a real
// local server. HttpTransfer() is the real one: on Linux our own HTTP client's DownloadToFile
// (engine/include/okay/Platform/OwnHttpDownload.hpp, -DOKAY_OWN_HTTP=ON: Range resume with If-Range, its own retries,
// SHA-256 while streaming). On Windows HttpTransfer() answers "not available": the Windows transfer
// is okayinstall::win::WinHttpTransfer() in the Windows backend (installer/windows/include/okayinstall/win/WinHttp.hpp,
// stage 2), which the installer program passes to the Downloader. Our own design; no download manager's code was used.
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "okayinstall/Common.hpp"

namespace okayinstall {

class InstallLog;

struct DownloadItem {
    std::string url;
    std::string sha256;          ///< 64 hex digits: required (no checksum, no download)
    std::uint64_t size = 0;      ///< expected size (0 = not checked before the hash)
    fs::path dest;
};

enum class ItemState { Pending, Partial, Done, Failed };
const char* ItemStateName(ItemState s);

struct TransferRequest {
    std::string url;
    fs::path part;               ///< where the bytes go; may already hold the start of the file (resume from its size)
    fs::path dest;               ///< renamed from `part` when the whole file is there
    std::string sha256;
    std::uint64_t size = 0;
    std::function<bool()> cancel;                       ///< true = stop now, keep `part`
    std::function<void(std::uint64_t bytes)> progress;  ///< bytes of the file so far
};

enum class TransferStatus {
    Ok,           ///< the whole file is at dest
    Cancelled,    ///< stopped by `cancel`; `part` kept
    Retryable,    ///< a dropped connection, a timeout, a 5xx / 408 / 429 answer: `part` kept, try again later
    Fatal,        ///< a 404, a refused address, a full disk: trying again will not help
    Mismatch      ///< the bytes do not match the SHA-256 (nothing kept)
};

struct TransferResult {
    TransferStatus status = TransferStatus::Fatal;
    std::string message;
    std::uint64_t resumedFrom = 0;   ///< bytes the transfer started from (0 = from the beginning)
};

using TransferFn = std::function<TransferResult(const TransferRequest&)>;

/// The real HTTP transfer for this platform (see the top of the file).
TransferFn HttpTransfer();
/// True when HttpTransfer() can download on this platform build.
bool HttpTransferAvailable();

struct DownloadOptions {
    int maxAttempts = 4;                         ///< tries per file for Retryable failures (the first one included)
    int baseDelayMs = 1000, maxDelayMs = 30000;  ///< wait before try n: base * 2^(n-2), capped
    std::function<void(int ms)> sleep;           ///< default: really wait (in slices, ending early on a pause)
    InstallLog* log = nullptr;
    /// Overall progress: bytes of finished files plus the current file's bytes, out of the total of the sizes.
    std::function<void(std::uint64_t done, std::uint64_t total)> progress;
};

struct DownloadReport {
    std::vector<ItemState> states;               ///< one per item
    std::vector<std::string> errors;             ///< one per item ("" when none)
    std::vector<int> attempts;                   ///< transfers tried per item in this run
    std::vector<std::uint64_t> resumedFrom;      ///< the last transfer's start byte per item
    bool paused = false;
    bool AllDone() const;
};

class Downloader {
public:
    explicit Downloader(TransferFn transfer, DownloadOptions options = {});
    /// Download every item that is not already complete, one after the other. Returns when all are done, when one
    /// failed for good (the rest are left Pending), or when Pause() was called (the current file keeps its part).
    DownloadReport Run(const std::vector<DownloadItem>& items);
    /// Ask a running Run to stop as soon as it can; safe from another thread (an atomic flag). Run again to resume.
    void Pause() { paused_.store(true); }
    void Unpause() { paused_.store(false); }
    bool Paused() const { return paused_.load(); }

private:
    TransferFn transfer_;
    DownloadOptions opt_;
    std::atomic<bool> paused_{false};
};

/// "<dest>.part".
fs::path PartPathFor(const fs::path& dest);

}  // namespace okayinstall
