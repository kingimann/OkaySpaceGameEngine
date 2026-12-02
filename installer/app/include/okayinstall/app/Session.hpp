#pragma once
// One job of the installer program: install, modify, repair, verify, update, uninstall or recover, run through the core
// (Operations.hpp) with pause, resume and cancel, progress for the page, the log, and an exit code for the command line.
//
//   * Pause: the job waits before the next file it fetches and before the next step it applies (TxnHooks::cancelled
//     waits while paused). A download in progress stops and keeps its part file; Resume continues it with a Range
//     request (Download.hpp). Nothing is half-done while paused: the journal is on the disk.
//   * Cancel: the job stops at the next file or step and the core puts everything back (a cancel is a rollback). For a
//     fresh install the staged files, the entry in the list of installs and the new folder are removed too, so a
//     cancelled install leaves nothing behind. (A failure that is not a cancel keeps the staged files, so the next run
//     reuses them: the core's decision 4.)
//   * The maintenance program: before an install or an update, this program (without an appended payload) is copied to
//     <list of installs folder>/programs/<key>/OkayInstaller[.exe] (key: "OkayInstaller.<product>.<12 hex of the folder>",
//     the Apps & features key name); the entry's Modify and Uninstall commands start that copy. It lives OUTSIDE the
//     install, so an uninstall never runs from the folder it removes (Windows cannot delete a running program). After an
//     uninstall it is removed; a copy that was running then is removed by the next run (SweepMaintenancePrograms).
//
// Run() blocks; the window runs it on a worker thread (okay::thr) and reads Progress() every frame. Pause, Resume, Cancel
// and Progress are safe from another thread (atomics; the current file's name behind an okay::thr mutex). Our own design.
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "okayinstall/Detect.hpp"
#include "okayinstall/InstallLog.hpp"
#include "okayinstall/Operations.hpp"
#include "okayinstall/app/Args.hpp"
#include "okayinstall/app/Source.hpp"

namespace okayinstall::app {

/// What a job needs from the machine. The program fills it with HostEnvironment(); tests fill it by hand.
struct Environment {
    const Platform* platform = nullptr;
    fs::path userIndexFolder, systemIndexFolder;   ///< empty = IndexFolder(platform, scope)
    SystemFacts facts;
    Requirements requirements;
    FreeSpaceFn freeSpace = FreeSpace;
    /// Adds the platform's steps to a context (Windows: Apps & features entry and shortcuts; installer/windows). It gets
    /// the maintenance program's path and the shortcut choices. Null: no platform steps (Linux, tests).
    std::function<void(Context& ctx, const fs::path& maintenanceExe, bool startMenu, bool desktop, bool sideBySide)> attachPlatformSteps;
    FaultHook fault;                               ///< tests: a failure or a crash at a named point
    fs::path selfExe;                              ///< this program (copied as the maintenance program; "" = no copy)
    std::uint64_t selfBytes = 0;                   ///< the program's own bytes (without an appended payload); 0 = the whole file
    /// Files written next to the maintenance copy (name, bytes): a game's branding (stage 4), so Modify and Uninstall from
    /// Apps & features show the game's look too. The folder is removed with the copy.
    std::vector<std::pair<std::string, std::string>> maintenanceFiles;
    fs::path logFolder;                            ///< where logs go when --log is not given
    TransferFn transfer;                           ///< online downloads (default: PlatformTransfer())
    DownloadOptions downloadOptions;               ///< retries and waits (tests make them short)
};

/// The folder for logs: <userData>/OkayInstaller/logs.
fs::path DefaultLogFolder(const Platform& p);
/// <IndexFolderOf(env, scope)>/programs/<key>/OkayInstaller.exe (okay-installer elsewhere); see the top of the file.
fs::path MaintenanceProgramPath(const Environment& env, Scope scope, const std::string& product, const fs::path& root);
/// Remove maintenance copies whose install is no longer in the list (a copy that is running stays). Returns how many.
int SweepMaintenancePrograms(const Environment& env);
/// The folder of the list of installs of one scope in `env`.
fs::path IndexFolderOf(const Environment& env, Scope s);
/// Every install `env` knows (both scopes), optionally of one product.
std::vector<Installation> DetectInstalls(const Environment& env, const std::string& product = {});

struct JobRequest {
    Action action = Action::Install;
    RecoverChoice recover = RecoverChoice::Undo;
    fs::path root;                         ///< the install's folder ("" for Install: the default folder)
    Scope scope = Scope::PerUser;
    bool componentsGiven = false;          ///< false: Install takes the default components; Modify keeps what is there
    std::vector<std::string> components;
    bool startMenu = true, desktop = false;
    bool sideBySide = false;
    fs::path logFile;                      ///< "" = <logFolder>/<kind>-<time>.log
    /// Repair only: set a damaged journal aside first (Options::setAsideJournal; stage 7, follow-up 13).
    bool setAsideJournal = false;
};

enum class Phase { Idle, Preparing, Getting, Applying, Finishing, Done };
const char* PhaseText(Phase p);            ///< "Getting ready", "Getting files", "Installing", ...

struct ProgressSnapshot {
    Phase phase = Phase::Idle;
    std::uint64_t bytesDone = 0, bytesTotal = 0;   ///< files fetched (Getting)
    std::size_t stepsDone = 0, stepsTotal = 0;     ///< steps applied (Applying)
    bool paused = false, cancelling = false;
    std::string current;                           ///< the file being fetched ("" = none)
    float Fraction() const;                        ///< 0..1 over the whole job (fetching counts 80 %, applying 20 %)
};

struct JobResult {
    int exitCode = kExitInternal;
    Outcome outcome = Outcome::BadPlan;
    std::string message;                   ///< one plain sentence for the page and the console
    OpReport report;
    std::vector<std::string> bad;          ///< Verify / Repair: files that were missing or changed
    std::vector<std::string> kept;         ///< Uninstall: files kept in the folder
    std::vector<RecoverResult> recovered;  ///< Recover
    fs::path root, logFile;
    bool nothingToDo = false;
    bool journalDamaged = false;           ///< the job stopped at a damaged journal (exit 13); nothing was changed
    fs::path journalFile;                  ///< that journal's file
    fs::path setAsideTo;                   ///< Repair with setAsideJournal: where the damaged journal now is
    bool ok() const { return exitCode == kExitOk; }
};

class Session {
public:
    /// `source` may be null (no files: Verify, Uninstall and undoing a recovery still work). Both must outlive the session.
    Session(const Environment& env, const Source* source);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    JobResult Run(const JobRequest& req);

    void Pause();
    void Resume();
    void Cancel();
    bool Paused() const { return paused_.load(); }
    ProgressSnapshot Progress() const;
    /// The log lines of the last Run (read it after Run returned).
    const std::vector<std::string>& LogLines() const { return log_.Lines(); }

private:
    bool WaitWhilePaused();                // true = cancelled
    Context MakeContext(const JobRequest& req, const fs::path& maintenanceExe);
    JobResult Finish(JobResult r, const OpReport& rep);
    void DiscardFreshInstall(const fs::path& root, Scope scope);

    const Environment& env_;
    const Source* source_;
    InstallLog log_;
    std::unique_ptr<Downloader> downloader_;
    std::atomic<bool> paused_{false}, cancel_{false};
    std::atomic<int> phase_{0};
    std::atomic<std::uint64_t> bytesDone_{0}, bytesTotal_{0};
    std::atomic<std::size_t> stepsDone_{0}, stepsTotal_{0};
    void* currentLock_ = nullptr;          // okay::thr::Mutex (kept out of this header)
    std::string current_;
};

/// The exit code for a core outcome (Ok, RolledBack, ... ) and a report's error (preflight, folder, busy).
int ExitCodeFor(const OpReport& rep, bool cancelled);

/// Check every installed file against the install's record (size and SHA-256) without changing anything: the launcher's
/// "Verify files" on the core (plan follow-up 2, read side). `bad` gets the files that are missing or changed.
bool VerifyInstall(const fs::path& root, std::vector<std::string>& bad, std::string& err,
                   const std::function<bool()>& cancelled = {});

}  // namespace okayinstall::app
