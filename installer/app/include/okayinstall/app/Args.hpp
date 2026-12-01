#pragma once
// OkayInstaller's command line (docs/engine/okayinstaller_plan.md, stage 3; docs/engine/okayinstaller_app.md has the table).
//
//   OkayInstaller [--install | --modify | --repair | --verify | --update | --uninstall | --recover finish|undo | --list
//                  | --sdks [--json] [--details] [--targets windows,web,xbox,android|all]] [--set-aside-damaged-journal]
//                 [--dir <folder>] [--scope user|machine] [--components a,b] [--channel stable|beta|experimental]
//                 [--quiet] [--log <file>] [--accept-licence] [--payload <file or folder>] [--source-url <url>]
//                 [--manifest-sha256 <hex>] [--side-by-side] [--no-start-menu] [--desktop-shortcut] [--help] [--version]
//
// Without --quiet the window opens (on the page the action names: "--modify --dir X", which Apps & features starts, opens
// the maintenance page of that install). With --quiet nothing is shown and the exit code says what happened (ExitCode).
// "--root" is read as "--dir" (stage 2's Apps & features entry writes --root), "--accept-license" as "--accept-licence",
// "system" as "machine". Every option is taken once; an unknown one is an error, never ignored.
// Our own design; parsing is plain string work (tested by installer_app).
#include <string>
#include <vector>

#include "okayinstall/Manifest.hpp"

namespace okayinstall::app {

enum class Action { None, Install, Modify, Repair, Verify, Update, Uninstall, Recover, List, Sdks };
const char* ActionName(Action a);   ///< "install", ...; "" for None

enum class RecoverChoice { Ask, Finish, Undo };

/// Exit codes of the program (documented in docs/engine/okayinstaller_app.md; stable: scripts test them).
enum ExitCode : int {
    kExitOk = 0,              ///< done (also "nothing to do", and --verify with every file right)
    kExitInternal = 1,        ///< an unexpected error
    kExitUsage = 2,           ///< the command line is wrong (the message says what)
    kExitLicence = 3,         ///< --quiet --install without --accept-licence
    kExitSource = 4,          ///< no files to install from, or the payload / manifest is damaged or refused
    kExitFolder = 5,          ///< the folder cannot be used, or no install was found there
    kExitPreflight = 6,       ///< the checks before installing failed (space, system)
    kExitRolledBack = 7,      ///< a step failed; everything was put back as it was
    kExitRollbackFailed = 8,  ///< a step failed and putting things back failed too; the next run recovers it
    kExitBusy = 9,            ///< another installer is working on this install
    kExitCancelled = 10,      ///< cancelled; everything was put back
    kExitElevation = 11,      ///< administrator rights were needed and not given (the person said No, or none here)
    kExitDamaged = 12,        ///< --verify: files are missing or changed (nothing was changed)
    kExitJournalDamaged = 13  ///< the journal of an earlier change is damaged beyond reading; nothing was changed
                              ///< (--repair --set-aside-damaged-journal sets it aside and checks every file)
};
/// One plain sentence per exit code.
const char* ExitCodeText(int code);

struct Options {
    Action action = Action::None;
    RecoverChoice recover = RecoverChoice::Ask;
    std::string dir;                       ///< --dir / --root
    bool scopeGiven = false;
    Scope scope = Scope::PerUser;          ///< --scope user|machine
    bool componentsGiven = false;
    std::vector<std::string> components;   ///< --components a,b ("" items dropped; "none" = only the required ones)
    bool channelGiven = false;
    Channel channel = Channel::Stable;     ///< --channel
    bool lts = false;                      ///< --channel lts: the LTS line of stable (release_channels.md)
    bool quiet = false;
    std::string log;                       ///< --log <file>
    bool acceptLicence = false;
    std::string payload;                   ///< --payload <container file or folder>
    std::string sourceUrl;                 ///< --source-url <base address> (online install)
    std::string manifestSha256;            ///< --manifest-sha256 <64 hex>: pins the online manifest
    bool sideBySide = false;               ///< --side-by-side: the default folder gets the version (<programs>/<name>/<version>)
    bool startMenu = true;                 ///< --no-start-menu turns it off
    bool desktop = false;                  ///< --desktop-shortcut turns it on
    bool help = false, version = false;
    bool elevatedCopy = false;             ///< the elevated relaunch's marker (installer/windows Elevation.hpp)
    /// --set-aside-damaged-journal (only with --repair; stage 7, follow-up 13): when the journal of an earlier change is
    /// damaged beyond reading, rename it to .okayinstall/txn-<date>.damaged (never deleted), then check every file and
    /// repair what is wrong. Never undoes anything from the damaged journal.
    bool setAsideJournal = false;
    // --sdks (stage 5, the development tools check): only with --sdks
    bool json = false;                     ///< --json: the report as JSON (okayinstaller_app.md section 11)
    bool details = false;                  ///< --details: every copy found, with its folder and the oldest version accepted
    unsigned sdkTargets = 0;               ///< --targets: okayinstall::sdk::Target bits (0 = the saved choice)
};

/// Read the arguments (without the program name). False with a plain reason.
bool ParseArgs(const std::vector<std::string>& args, Options& out, std::string& err);
/// The arguments that run `o` again (for the elevated relaunch and the Advanced page's "command line" line). The marker,
/// --help and --version are not written.
std::vector<std::string> ToArgs(const Options& o);
/// The --help text.
std::string UsageText();

/// "stable", "beta", "experimental", "lts" and the release server's names "latest" and "dev" (aliases). False otherwise.
bool ParseChannelArg(const std::string& text, Channel& channel, bool& lts);

/// Which folder of the release server a channel reads (docs/release/release_channels.md): stable is "latest" (the normal
/// releases), stable with lts is "lts" (the LTS line), experimental is "dev" (test builds). There is no beta channel on the
/// server yet, so beta reads "latest" and `note` says so. Safe default picked in stage 3 (plan section 11).
struct ServerChannel {
    std::string name;   ///< "latest", "lts" or "dev"
    std::string note;   ///< "" or one plain sentence
};
ServerChannel ServerChannelFor(Channel c, bool lts);

}  // namespace okayinstall::app
