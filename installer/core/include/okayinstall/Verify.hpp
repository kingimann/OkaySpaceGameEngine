#pragma once
// Checking and repairing files against a list, with or without an install record (docs/engine/okayinstaller_plan.md,
// follow-ups 2 and 3: "one repair, not two").
//
// Repair (Operations.hpp) needs an install record. The launcher's install folder (made by the old Setup or by unzipping
// the release) has none: there the list comes from the release's install-manifest.json, and only the files that are
// wrong are put back. These two functions are that check and that repair, so the launcher's "Verify files", the
// installer program's Verify and the core's own Repair all use one check, and every repair goes through a journal.
//
//   CheckFiles   every listed file: missing, changed (size, then SHA-256) or unreadable; extra files beside the listed
//                ones (only listed, never touched); our own staging leftovers removed.
//   RepairFiles  each bad file is fetched to a staging name, its size and SHA-256 are checked, and only then is it put in
//                place by a small transaction (Transaction.hpp): the old file is moved into the journal's backup folder,
//                or (for a running program) kept beside it under another name, and everything is put back if the step
//                fails or the program crashes half-way (the next RepairFiles, or Recover, rolls it back). One transaction
//                per file: a file that cannot be replaced does not undo the others, and a cancel stops between files.
//
// Rules: a path that leads outside the folder, through a link, or that the caller marks as refused (user data) is never
// written; a download that does not match is deleted and the installed file is left as it was.
// Our own design, written for this repository from the launcher's earlier Verify files rules (launcher/InstallVerify.cpp,
// #1458), which this replaces.
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "okayinstall/Common.hpp"
#include "okayinstall/Manifest.hpp"
#include "okayinstall/Operations.hpp"
#include "okayinstall/Transaction.hpp"

namespace okayinstall {

class InstallLog;

enum class FileState { Ok, Missing, Changed, Unreadable };
const char* FileStateWord(FileState s);   ///< "OK", "missing", "changed", "could not be read"

struct FileCheck {
    std::size_t index = 0;   ///< into the list that was checked
    FileState state = FileState::Ok;
    std::string detail;      ///< plain words ("12 KB, expected 14 KB")
};

struct CheckProgress {
    std::size_t index = 0, count = 0;
    std::uint64_t doneBytes = 0, totalBytes = 0;
    std::string path;
};

/// The SHA-256 of a file with a cancel and a byte count (default: HashFile). False when it cannot be read or on a cancel.
using CheckHashFn = std::function<bool(const fs::path& file, std::string& sha256, const std::function<bool()>& cancelled,
                                       const std::function<void(std::uint64_t)>& onBytes)>;

struct CheckOptions {
    std::function<bool()> cancelled;
    std::function<void(const CheckProgress&)> progress;
    CheckHashFn hash;
    /// Look for files the list does not name, one level deep in each folder that holds listed files.
    bool listExtra = true;
    /// Never listed as extra (user data: settings, logs, projects). `rel` is relative to the root, forward slashes.
    std::function<bool(std::string_view rel)> skipExtra;
    /// "<listed file><suffix>" is our own leftover of a repair that did not finish: removed ("" = none).
    std::string leftoverSuffix;
};

struct CheckReport {
    bool cancelled = false;
    std::size_t checked = 0, ok = 0;
    std::vector<FileCheck> bad;          ///< in list order
    std::vector<std::string> extra;      ///< sorted per folder
    std::vector<std::string> leftovers;  ///< removed
    std::uint64_t bytes = 0;             ///< bytes hashed
};

/// Check every file of `files` under `root`.
CheckReport CheckFiles(const fs::path& root, const std::vector<FileEntry>& files, const CheckOptions& opt = {});

struct FileRepairOptions {
    /// Writes the published copy of a file to `dest`. Its size and SHA-256 are checked afterwards.
    Payload payload;
    /// Where the payload writes: "<target><suffix>" beside the file ("" = the core's staging folder). The launcher keeps
    /// ".verify-new", so a crash during a download leaves a name CheckFiles knows.
    std::string stageSuffix;
    std::function<bool()> cancelled;
    std::function<void(std::size_t k, std::size_t count, const FileEntry& f)> progress;
    /// True when the file belongs to a program that is running: it is skipped ("close it first").
    std::function<bool(const FileEntry& f)> inUse;
    /// True for paths a repair must never write (user data).
    std::function<bool(std::string_view rel)> refused;
    /// Non-empty: the replaced file is kept at this path (inside the root) instead of being deleted (the running
    /// program: Windows cannot delete it until it exits). Default: moved into the journal and deleted at the end.
    std::function<fs::path(const fs::path& target)> keepOldAt;
    FaultHook fault;                     ///< tests
    InstallLog* log = nullptr;
};

struct FileRepairResult {
    std::vector<std::string> repaired;                         ///< paths
    std::vector<std::pair<std::string, std::string>> failed;   ///< path, plain reason
    bool cancelled = false;
    std::size_t notTried = 0;                                  ///< bad files left after a cancel
    bool crashed = false;                                      ///< tests: a Fault::Crash stopped it
    bool ok() const { return failed.empty() && !cancelled && notTried == 0 && !crashed; }
};

/// The custom step RepairFiles uses to keep a running program's old file (registered by RepairFiles and by
/// RecoverFolder; another Recover of a folder that needs it must register it too).
inline constexpr const char* kKeepOldHandler = "okayinstall.keep-old";
void AddRepairHandlers(const fs::path& root, TxnHooks& hooks);

/// Repair the files `which` (indexes into `files`, normally the bad ones of CheckFiles). Only those files are written.
FileRepairResult RepairFiles(const fs::path& root, const std::vector<FileEntry>& files, const std::vector<std::size_t>& which,
                             const FileRepairOptions& opt);

/// Finish an interrupted change in a folder that may have no record (a repair by RepairFiles, a version folder): takes
/// the lock, rolls back (or resumes), and removes the installer's folder when nothing but empty leftovers is in it.
/// found = false when there was nothing to recover; Busy when another program holds the lock.
RecoverResult RecoverFolder(const fs::path& root, RecoverMode mode = RecoverMode::RollBack, InstallLog* log = nullptr);

/// Remove the installer's own folder from `root` when it holds nothing that matters (no record, no journal): the lock
/// file, an empty staging folder, temporary files. Returns true when it is gone (or was never there).
bool TidyMetaFolder(const fs::path& root);

}  // namespace okayinstall
