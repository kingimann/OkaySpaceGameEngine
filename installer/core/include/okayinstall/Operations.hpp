#pragma once
// The five things the installation core does to an install (owner request 2026-11-30: "support installation, repair,
// modification and uninstallation"; "integrate with our existing updater without requiring complete reinstallation";
// "preserve user projects, settings and personal files"):
//
//   Install    a product version into a folder, with the chosen components (required ones always)
//   Repair     check every installed file against the record (size and SHA-256) and put back only the bad ones
//   Modify     add or remove optional components of the installed version
//   Update     move an install to another version in place: only changed files are replaced, files the new version no
//              longer has are removed (nothing is downloaded twice, nothing else is touched)
//   Uninstall  remove exactly the files the record lists, and folders that end up empty
//
// Each one: takes the install's lock, recovers an interrupted earlier change, checks the folder (SafePath.hpp), runs
// the preflight checks (Preflight.hpp), stages every new file in <root>/.okayinstall/staging and checks its SHA-256,
// then applies one transaction (Transaction.hpp) and updates the record and the list of installs. A file the record
// does not list (a project, a save, a setting, anything the person made) is never written, moved or deleted.
// Our own design.
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "okayinstall/Common.hpp"
#include "okayinstall/Detect.hpp"
#include "okayinstall/Manifest.hpp"
#include "okayinstall/Platform.hpp"
#include "okayinstall/Preflight.hpp"
#include "okayinstall/SafePath.hpp"
#include "okayinstall/Transaction.hpp"

namespace okayinstall {

class Downloader;

/// Where new files come from. `fetch` writes the file `f` to `dest` (in the staging folder); the core checks its size
/// and SHA-256 afterwards, so a payload never has to be trusted.
struct Payload {
    std::function<bool(const FileEntry& f, const fs::path& dest, std::string& err)> fetch;
};
/// An offline installer: the files are in `folder` (at f.source, or f.path when it has none).
Payload FolderPayload(const fs::path& folder);
/// An online installer: each file is downloaded from urlFor(f) through `downloader` (resumable; see Download.hpp).
Payload DownloadPayload(Downloader& downloader, std::function<std::string(const FileEntry&)> urlFor);

/// What a platform step builder is told about the change being planned (stage 2: Apps & features entries and shortcuts
/// on Windows, installer/windows). `old` is null for an Install, `next` is null for an Uninstall.
struct StepRequest {
    TxnKind kind = TxnKind::Install;
    Scope scope = Scope::PerUser;
    fs::path root;
    const Record* old = nullptr;
    const Manifest* next = nullptr;
    std::set<std::string> selection;   ///< the components installed after the change (empty for an Uninstall)
};
/// Adds Custom steps (Transaction.hpp) to a change. They run after the files and before the install record, inside the
/// same transaction, so a failure anywhere undoes them too. Every step must name a handler in TxnHooks::custom.
/// False with a reason stops the change before anything is touched.
using PlatformSteps = std::function<bool(const StepRequest& req, std::vector<Op>& out, std::string& err)>;

struct Context {
    const Platform* platform = nullptr;
    /// The list-of-installs folders; empty = IndexFolder(platform, scope).
    fs::path userIndexFolder, systemIndexFolder;
    Payload payload;
    TxnHooks hooks;                    ///< faults (tests), custom platform steps, the log, progress, cancel
    Requirements requirements;
    SystemFacts facts;                 ///< filled by the caller (ProbeSystemFacts in the installer program)
    FreeSpaceFn freeSpace = FreeSpace;
    RecoverMode recoverMode = RecoverMode::RollBack;
    PlatformSteps platformSteps;       ///< optional: the platform's own steps (Windows: installer/windows)
};

struct InstallRequest {
    Manifest manifest;
    fs::path root;
    Scope scope = Scope::PerUser;
    std::vector<std::string> components;   ///< optional ones to add to the required ones
    bool useDefaults = true;               ///< with `components` empty: the components marked default
};

struct OpReport {
    Outcome outcome = Outcome::BadPlan;
    std::string error;                     ///< plain words when not Ok
    TargetVerdict target;
    PreflightReport preflight;
    std::size_t filesWritten = 0, filesRemoved = 0;
    std::vector<std::string> badFiles;     ///< Repair: the files that were missing or changed
    std::vector<std::string> kept;         ///< Uninstall: files left in the folder because the install did not make them
    bool nothingToDo = false;
    /// An earlier change's journal is damaged beyond reading (RecoverResult::damaged): nothing was done. The way out is
    /// SetAsideDamagedJournal, then Repair (the installer program's --repair --set-aside-damaged-journal).
    bool journalDamaged = false;
    fs::path journalFile;
    bool ok() const { return outcome == Outcome::Ok; }
};

OpReport Install(const InstallRequest& req, Context& ctx);
OpReport Repair(const fs::path& root, Context& ctx);
/// `full` is the complete manifest of the installed version (the record only lists the installed components' files).
OpReport Modify(const fs::path& root, const Manifest& full, const std::vector<std::string>& components, Context& ctx);
OpReport Update(const fs::path& root, const Manifest& next, Context& ctx);
OpReport Uninstall(const fs::path& root, Context& ctx);

/// The folder does not exist, or holds nothing but the installer's own folder with no record in it (left by an install
/// that never finished): a fresh install would make it (the installer program asks this before it starts one).
bool NothingInstalledIn(const fs::path& root);

/// Read the record of the install at `root`. False with a reason.
bool ReadRecordAt(const fs::path& root, Record& out, std::string& err);

/// Recover every interrupted change in this machine's lists of installs (call when the installer starts).
std::vector<RecoverResult> RecoverAll(Context& ctx);

}  // namespace okayinstall
