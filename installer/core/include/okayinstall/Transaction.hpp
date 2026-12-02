#pragma once
// Plans and transactions: every change to an install (install, repair, modify, update, uninstall) is a list of small
// steps applied with a journal on the disk, so it can be rolled back when a step fails, and rolled back or finished
// after a crash or a power cut (owner request 2026-11-30, section 3).
//
// The steps ("ops"):
//   MakeDir     create one folder (undo: remove it if it is still empty and we made it)
//   PutFile     move a verified staged file into place; an existing file is first moved aside into the backup folder
//               (undo: put the old file back, or remove the new one when there was none)
//   RemoveFile  move a file aside into the backup folder (undo: move it back)
//   RemoveDir   remove a folder if it is empty (undo: create it again)
//   Custom      a platform step done by a handler the caller registers (a registry entry, a shortcut: stage 2); the
//               handler's undo must be safe to run twice
//
// The journal lives in <root>/.okayinstall/txn/: plan.json (the steps; written once, durably, before anything is
// touched) and state.json (the phase and a cursor; replaced whole with WriteDurable, Durable.hpp, before each step).
// "cursor = N" means steps 0..N-1 are done and step N may be partly done. Whatever a step needs its undo to know is put
// on the disk BEFORE the step changes anything: the old file is moved into txn/backup/<N>, or (when there was none) an
// empty marker txn/backup/<N>.none is written and flushed first. So every undo is correct whether the step ran fully,
// partly or not at all, and recovery never has to guess. Moves stay inside the install folder (one file system), so
// each one is a single rename. One durable write per step keeps a 100 000-file install linear, not quadratic.
//
// When every step is done the state says "committed" (on the disk), then the backups and the staging folder are
// deleted and the journal is removed. A crash after "committed" finishes the clean-up; a crash before it rolls back
// (RecoverMode::RollBack, the default) or carries on where it stopped (RecoverMode::Resume).
//
// Our own design, written from the general write-ahead-logging idea (log the intent durably, then act, then log the
// result) in our own words, and the POSIX rename(2) / fsync(2) pages. No code from any installer (MSI, NSIS, Inno
// Setup, WiX, Squirrel) was looked at.
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "okayinstall/Common.hpp"

namespace okayinstall {

class InstallLog;

enum class OpKind { MakeDir, PutFile, RemoveFile, RemoveDir, Custom };
enum class TxnKind { Install, Repair, Modify, Update, Uninstall };
const char* OpKindName(OpKind k);
const char* TxnKindName(TxnKind k);   ///< "install", "repair", "modify", "update", "uninstall"

struct Op {
    OpKind kind = OpKind::PutFile;
    std::string path;          ///< relative to the root, forward slashes (Custom: a label for the log)
    std::string staged;        ///< PutFile: the staged file, relative to <root>/.okayinstall/staging
    std::uint64_t size = 0;    ///< PutFile: expected size and SHA-256 (checked again just before the move)
    std::string sha256;
    std::string handler;       ///< Custom: the handler's name
    std::string args;          ///< Custom: its arguments (text the handler understands)
};

/// The install record's place, the one path inside .okayinstall a step may name.
inline constexpr const char* kRecordRel = ".okayinstall/record.json";

struct Plan {
    TxnKind kind = TxnKind::Install;
    fs::path root;
    /// The root folder did not exist before this change (it was made for staging): a rollback removes the installer's
    /// folder and the root again when nothing else is in it.
    bool rootIsNew = false;
    std::vector<Op> ops;
};

/// A platform step (Custom op). Both functions return false with a reason. `undo` must be safe to run when `apply` ran
/// fully, partly or not at all, and `apply` must be safe to run again after a partial run (Resume does that).
struct CustomHandler {
    std::function<bool(const Op&, std::string& err)> apply;
    std::function<bool(const Op&, std::string& err)> undo;
};

/// Test hook: called at every point where a crash or a failure could happen ("op3:before-journal", "op3:after-move",
/// "commit", ...). Fail makes the step fail (the transaction rolls back); Crash stops everything at once, as a power
/// cut would, leaving the disk as it is for Recover.
enum class Fault { None, Fail, Crash };
using FaultHook = std::function<Fault(const std::string& point)>;

struct TxnHooks {
    std::map<std::string, CustomHandler> custom;
    FaultHook fault;
    InstallLog* log = nullptr;
    std::function<void(std::size_t done, std::size_t total)> progress;
    std::function<bool()> cancelled;   ///< asked between steps; a cancel rolls back
    /// Told the plan just before it is applied (a log, a page that shows the steps, tests that map fault points).
    std::function<void(const Plan&)> planned;
};

enum class Outcome {
    Ok,              ///< every step done and committed
    RolledBack,      ///< a step failed (or was cancelled) and everything was put back
    RollbackFailed,  ///< a step failed and putting things back failed too: the journal stays for the next Recover
    Crashed,         ///< test only: a Fault::Crash stopped it
    Busy,            ///< another transaction is pending for this root (run Recover first)
    BadPlan          ///< a step's path is unsafe, or the plan is empty
};
const char* OutcomeName(Outcome o);

struct TxnResult {
    Outcome outcome = Outcome::BadPlan;
    std::string error;       ///< what failed, plain words
    std::size_t opsDone = 0;
};

/// The folders the transaction uses (all inside <root>/.okayinstall).
fs::path MetaFolder(const fs::path& root);
fs::path StagingFolder(const fs::path& root);
fs::path TxnFolder(const fs::path& root);
fs::path JournalPath(const fs::path& root);   ///< txn/plan.json: present while a transaction is open

/// Apply `plan`. The staged files it names must already be in StagingFolder(root) (the staging step checks their
/// SHA-256; PutFile checks it again just before the move). The caller holds the install's lock.
TxnResult Apply(const Plan& plan, TxnHooks& hooks);

/// A transaction was interrupted at `root` (its journal is there).
bool HasPending(const fs::path& root);

enum class RecoverMode { RollBack, Resume };
struct RecoverResult {
    bool found = false;      ///< there was something to recover
    TxnKind kind = TxnKind::Install;
    bool rootIsNew = false;  ///< the change was a fresh install into a new folder
    Outcome outcome = Outcome::Ok;   ///< Ok: finished (Resume or an already committed journal); RolledBack; RollbackFailed
    std::string error;
    /// RollbackFailed because the journal itself cannot be read (InspectJournal): nothing was touched, and nothing ever
    /// will be from it. The way out is SetAsideDamagedJournal, then a full check and repair.
    bool damaged = false;
    fs::path journalFile;    ///< the damaged file (plan.json or state.json)
};
/// Finish an interrupted transaction: roll it back (the default) or resume it. A committed journal is always finished.
/// Resume falls back to a rollback when a step cannot be finished (its staged file is gone or wrong).
RecoverResult Recover(const fs::path& root, RecoverMode mode, TxnHooks& hooks);

// ---- a journal damaged beyond reading (stage 7, follow-up 13) -----------------------------------------------------------
//
// WriteDurable never leaves a half-written journal file, but a disk fault, a person editing the file or another program
// can still damage one. Recover then refuses to touch anything (it never guesses an undo from a journal it cannot read),
// and every later change to the folder answers Busy. The explicit way out, offered to the person and never taken on its
// own: SetAsideDamagedJournal renames the whole journal folder (txn/, with its backups) to
// ".okayinstall/txn-<UTC date and time>.damaged" (never deleted: the person may want to look at it, and an old file may be
// in its backups), after writing a "full check owed" marker. Then every file is checked against the manifest or record
// and the bad ones repaired; ClearFullCheckOwed removes the marker when that check is complete. A crash before the
// rename leaves the damaged journal as it was (setting it aside can be asked again); a crash after it leaves the marker,
// so the folder still says it needs its full check (the launcher's version lists skip such a version).

/// What the journal of `root` is like, read without changing anything.
struct JournalCheck {
    bool pending = false;    ///< a journal is there (HasPending)
    bool damaged = false;    ///< ... and it cannot be read or makes no sense (recovery refuses it)
    fs::path file;           ///< the damaged file
    std::string why;         ///< plain words
};
JournalCheck InspectJournal(const fs::path& root);

/// The suffix of a journal folder that was set aside.
inline constexpr const char* kDamagedSuffix = ".damaged";
/// <root>/.okayinstall/full-check-owed: written before a damaged journal is set aside, removed by ClearFullCheckOwed.
fs::path FullCheckMarker(const fs::path& root);
bool FullCheckOwed(const fs::path& root);
/// Remove the marker (after a complete check found or made every file right). True when it is gone.
bool ClearFullCheckOwed(const fs::path& root);

struct SetAsideResult {
    bool ok = false;
    bool busy = false;       ///< another program holds the folder's lock
    bool crashed = false;    ///< tests: a Fault::Crash stopped it
    fs::path movedTo;        ///< the journal's new name
    std::string error;       ///< plain words when not ok
};
/// Set a damaged journal aside (see above). Takes the folder's lock. Refuses a journal that can be read (that one is
/// recovered, never set aside) and a folder without a journal. Fault points: "set-aside:begin", "set-aside:marked",
/// "set-aside:moved".
SetAsideResult SetAsideDamagedJournal(const fs::path& root, const FaultHook& fault = {}, InstallLog* log = nullptr);

}  // namespace okayinstall
