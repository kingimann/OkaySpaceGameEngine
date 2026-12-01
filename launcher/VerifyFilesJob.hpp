#pragma once
// The background job behind "Verify files" on the Versions page: read the version list, fetch the per-file list (checked against the SHA-256
// in versions.json), check every file, and later repair the bad ones from the same version's release. The rules are in InstallVerify.cpp; this
// only runs them on a worker thread (okay::thr) with the real download (VersionsNet.cpp) and the release zip. No ImGui.
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

#include "InstallVerify.hpp"
#include "VersionsManager.hpp"

namespace okay::thr { struct Thread; struct Mutex; }

namespace okayverifyjob {

struct Request {
    std::string version;                       ///< the version installed there (normalized)
    bool sideBySide = false;                   ///< an editor version under Versions/<v>/ (false: the launcher's own install)
    std::filesystem::path root;                ///< the install folder, or Versions/<v>
    std::filesystem::path selfExe;             ///< the running launcher: replaced through the self-update restart path
    okayversions::Sources sources;
    okayversions::FetchTextFn fetchText;
    bool editorBusy = false;                   ///< an editor from this folder is open: its files are not replaced
    /// "Set the damaged journal aside and check all files" (stage 7, follow-up 13): the journal in <root>/.okayinstall is damaged beyond
    /// reading; rename it to .okayinstall/txn-<date>.damaged (kept, never deleted) before checking. The check is always a full one, and the
    /// page starts the repair of what it finds by itself.
    bool setAsideJournal = false;
};

struct Job {
    Request req;
    bool repairing = false;                    ///< this run repairs (false: it checks)
    okay::thr::Thread* th = nullptr;
    okay::thr::Mutex* mu = nullptr;
    std::atomic<bool> done{false}, cancel{false};
    std::atomic<std::uint64_t> doneBytes{0}, totalBytes{0};
    std::atomic<int> index{0}, count{0};
    std::string step;                          ///< guarded by mu: "Checking Tools/OkayEngine.exe"

    // Results (read by the main thread only after `done`).
    std::string error;                         ///< the check could not run at all (no version list, version not listed): plain words
    okayverify::Expected expected;
    okayverify::Report report;
    okayverify::RepairResult repair;
    okayverify::Report recheck;                ///< after a repair: the same files checked again (valid when `rechecked`)
    bool rechecked = false;
    bool everything = false;                   ///< this repair downloads every checked file again ("Download the programs again")
    std::string bucketPath;                    ///< from the version list
    bool inBucket = true;                      ///< the version's files can still be downloaded
    bool launcherReplaced = false;             ///< the running launcher's file was repaired: restart to finish
    std::string installerUrl;                  ///< the installer of this version on the release server ("" = none)
    std::string damagedJournal;                ///< error: the journal of an earlier repair or install is damaged (its file); "" = not that
    std::string setAsideTo;                    ///< setAsideJournal: where the damaged journal now is
    ~Job();
};

/// Start checking. Null when the thread could not start.
std::unique_ptr<Job> StartVerify(const Request& req);
/// Start repairing what `checked` (a finished check) found bad, then check the same files again. Takes its results over. `everything`: download
/// every checked file again (the programs of a version without a per-file list, when they are fine but the person wants them fresh). Null when
/// the thread could not start.
std::unique_ptr<Job> StartRepair(std::unique_ptr<Job> checked, bool editorBusy, bool everything = false);
/// Wait for the thread (after `done`, or after setting `cancel`).
void Join(Job& j);
/// The step text (thread-safe copy).
std::string Step(Job& j);

}  // namespace okayverifyjob
