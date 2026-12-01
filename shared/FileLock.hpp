#pragma once
// File lock: one exclusive lock on a file that works across programs (the launcher, OkayConsole, OkayInstaller). Moved out
// of OkayInstaller's okayinstall::FileLock (installer/core, which now uses this one) and given a wait with a time limit, so
// the launcher and OkayConsole can take turns on the files they both write (launcher.cfg, playtime.txt, chat_seen_*.cfg,
// notifications.cfg, console.cfg, the download queue's files: docs/platform/okayconsole.md "One experience").
//
// The lock is a separate file (`<file>.lock` for RewriteLocked): a handle opened with no sharing on Windows (CreateFileW,
// dwShareMode 0: a second open fails with ERROR_SHARING_VIOLATION until the first handle closes) and flock(2) LOCK_EX on
// POSIX. Both are dropped by the operating system when the process ends, even after a crash, so a stale lock never blocks
// the next run. Each FileLock has its own handle, so two FileLocks in one process exclude each other too (the tests use
// that). Written from Microsoft's CreateFileW documentation and the POSIX/Linux flock(2) and rename(2) pages. No threads
// (rule 21a): a wait is a loop of short sleeps (okay::thr::SleepMs).
#include <filesystem>
#include <functional>
#include <string>

namespace okayfile {
namespace fs = std::filesystem;

class FileLock {
public:
    FileLock() = default;
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;
    ~FileLock() { Release(); }
    /// Take the lock now or not at all. False with a reason when another holder has it ("busy") or it cannot be made.
    /// Creates the parent folder. `busy` (optional) is set when the only problem is another holder.
    bool TryAcquire(const fs::path& file, std::string& err, bool* busy = nullptr);
    /// Wait up to `timeoutMs` for the lock (polling every few milliseconds). False when it did not come in time.
    bool Acquire(const fs::path& file, int timeoutMs, std::string& err);
    void Release();
    bool Held() const { return handle_ != kNone; }

private:
    static constexpr long long kNone = -1;
    long long handle_ = kNone;
};

/// The lock file that guards `file` ("<file>.lock" beside it).
fs::path LockPathFor(const fs::path& file);

/// Read-modify-write `file` under its lock: wait (up to `timeoutMs`) for `<file>.lock`, read the file ("" when there is none),
/// let `edit` change the text (return false to write nothing), then write it to a temporary file and rename it over the old
/// one. When the lock does not come in time the write still happens (a program that hangs must never stop the other from
/// saving); `err` then says so and the result is still true when the write worked. False when the write failed.
bool RewriteLocked(const fs::path& file, const std::function<bool(std::string& text)>& edit, std::string* err = nullptr,
                   int timeoutMs = 2000);

/// Write `text` to `file` through a temporary file in the same folder and a rename (readers see the old or the new file,
/// never half of one). No lock: callers hold one (RewriteLocked) or are the only writer.
bool ReplaceFile(const fs::path& file, const std::string& text, std::string* err = nullptr);
/// The whole file ("" when it is missing).
std::string ReadAll(const fs::path& file);

}  // namespace okayfile
