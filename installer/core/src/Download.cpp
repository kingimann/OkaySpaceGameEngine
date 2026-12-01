// OkayInstaller core: the download queue (Download.hpp). Our own design: exponential back-off between tries (the
// general idea, in our own words), and an independent SHA-256 check with the engine's own hash after every download.
#include "okayinstall/Download.hpp"
#include "okayinstall/LongPath.hpp"

#include <chrono>
#include <system_error>

#include "okayinstall/InstallLog.hpp"

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#else
#  include <time.h>
#endif

namespace okayinstall {

const char* ItemStateName(ItemState s) {
    switch (s) {
    case ItemState::Pending: return "pending";
    case ItemState::Partial: return "paused part-way";
    case ItemState::Done: return "done";
    case ItemState::Failed: return "failed";
    }
    return "?";
}

bool DownloadReport::AllDone() const {
    for (ItemState s : states)
        if (s != ItemState::Done) return false;
    return true;
}

fs::path PartPathFor(const fs::path& dest) { return dest.parent_path() / (dest.filename().u8string() + ".part"); }

Downloader::Downloader(TransferFn transfer, DownloadOptions options) : transfer_(std::move(transfer)), opt_(std::move(options)) {}

namespace {

void NapMs(int ms) {
#if defined(_WIN32)
    Sleep(DWORD(ms));
#else
    timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = long(ms % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) != 0) {}
#endif
}

bool HasRightFile(const fs::path& p, const std::string& sha, std::uint64_t size) {
    std::error_code ec;
    if (!fs::is_regular_file(SysPath(p), ec)) return false;
    if (size && fs::file_size(SysPath(p), ec) != size) return false;
    std::string got;
    return HashFile(p, got) && got == sha;
}

std::uint64_t SizeOr0(const fs::path& p) {
    std::error_code ec;
    const auto n = fs::file_size(SysPath(p), ec);
    return ec ? 0 : std::uint64_t(n);
}

}  // namespace

DownloadReport Downloader::Run(const std::vector<DownloadItem>& items) {
    DownloadReport r;
    r.states.assign(items.size(), ItemState::Pending);
    r.errors.assign(items.size(), "");
    r.attempts.assign(items.size(), 0);
    r.resumedFrom.assign(items.size(), 0);
    auto log = [&](LogLevel lv, const std::string& m) { if (opt_.log) opt_.log->Write(lv, m); };
    auto wait = [&](int ms) {
        if (opt_.sleep) { opt_.sleep(ms); return; }
        for (int left = ms; left > 0 && !Paused(); left -= 50) NapMs(left < 50 ? left : 50);
    };

    std::uint64_t total = 0, finished = 0;
    for (const DownloadItem& it : items) total += it.size;

    for (std::size_t i = 0; i < items.size(); ++i) {
        const DownloadItem& it = items[i];
        if (!IsHex64(it.sha256)) {
            r.states[i] = ItemState::Failed;
            r.errors[i] = "no SHA-256 for " + RedactUrl(it.url) + ": refused (a file is never installed unchecked)";
            log(LogLevel::Error, r.errors[i]);
            return r;
        }
        if (HasRightFile(it.dest, it.sha256, it.size)) {   // already here from an earlier run
            r.states[i] = ItemState::Done;
            finished += it.size;
            continue;
        }
        if (Paused()) { r.paused = true; r.states[i] = SizeOr0(PartPathFor(it.dest)) ? ItemState::Partial : ItemState::Pending; return r; }
        std::error_code ec;
        MakeDirs(it.dest.parent_path(), ec);
        bool freshRetryUsed = false;
        int tries = 0;
        for (;;) {
            if (Paused()) {
                r.paused = true;
                r.states[i] = SizeOr0(PartPathFor(it.dest)) ? ItemState::Partial : ItemState::Pending;
                log(LogLevel::Info, "download paused: " + RedactUrl(it.url));
                return r;
            }
            ++tries;
            ++r.attempts[i];
            TransferRequest q;
            q.url = it.url;
            q.part = PartPathFor(it.dest);
            q.dest = it.dest;
            q.sha256 = it.sha256;
            q.size = it.size;
            q.cancel = [this] { return Paused(); };
            q.progress = [&](std::uint64_t bytes) { if (opt_.progress) opt_.progress(finished + bytes, total); };
            const std::uint64_t had = SizeOr0(q.part);
            log(LogLevel::Info, "download " + RedactUrl(it.url) + (had ? " (resuming at " + SizeText(had) + ")" : ""));
            const TransferResult tr = transfer_ ? transfer_(q) : TransferResult{TransferStatus::Fatal, "no download method", 0};
            r.resumedFrom[i] = tr.resumedFrom;
            if (tr.status == TransferStatus::Ok) {
                if (HasRightFile(it.dest, it.sha256, it.size)) {
                    r.states[i] = ItemState::Done;
                    finished += it.size;
                    log(LogLevel::Info, "downloaded and checked: " + PathText(it.dest.filename()));
                    break;
                }
                fs::remove(SysPath(it.dest), ec);   // the transfer said Ok but our own check disagrees: never keep it
                log(LogLevel::Error, "SHA-256 mismatch after download: " + RedactUrl(it.url));
                if (!freshRetryUsed) { freshRetryUsed = true; fs::remove(SysPath(q.part), ec); continue; }
                r.states[i] = ItemState::Failed;
                r.errors[i] = "the downloaded file does not match its SHA-256";
                return r;
            }
            if (tr.status == TransferStatus::Cancelled) continue;   // the loop top sees the pause
            if (tr.status == TransferStatus::Mismatch) {
                fs::remove(SysPath(q.part), ec);
                fs::remove(SysPath(it.dest), ec);
                log(LogLevel::Error, "SHA-256 mismatch: " + RedactUrl(it.url) + ": " + tr.message);
                if (!freshRetryUsed) { freshRetryUsed = true; continue; }
                r.states[i] = ItemState::Failed;
                r.errors[i] = "the downloaded file does not match its SHA-256";
                return r;
            }
            if (tr.status == TransferStatus::Retryable && tries < opt_.maxAttempts) {
                long long d = (long long)opt_.baseDelayMs << (tries - 1 < 20 ? tries - 1 : 20);
                if (d > opt_.maxDelayMs) d = opt_.maxDelayMs;
                log(LogLevel::Warn, "download interrupted (" + tr.message + "); trying again in " + std::to_string(d) + " ms");
                wait(int(d));
                continue;
            }
            r.states[i] = SizeOr0(q.part) ? ItemState::Partial : ItemState::Failed;
            if (r.states[i] == ItemState::Partial && tr.status == TransferStatus::Fatal) r.states[i] = ItemState::Failed;
            r.errors[i] = tr.message.empty() ? "the download failed" : tr.message;
            log(LogLevel::Error, "download failed: " + RedactUrl(it.url) + ": " + r.errors[i]);
            return r;
        }
    }
    return r;
}

}  // namespace okayinstall
