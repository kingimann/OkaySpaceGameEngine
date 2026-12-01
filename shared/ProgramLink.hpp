#pragma once
// Program link: how the launcher (OkaySpace.exe) and OkayConsole (OkayConsole.exe) find each other and hand over to each
// other, so the two feel like one program (docs/platform/okayconsole.md "One experience"). It is the launcher's own
// single-instance lock and its "come forward" hand-off (moved out of launcher/main.cpp: AcquireSingleInstance, the
// OkaySpaceLauncherShowWindow broadcast, and the --versions note file of launcher/VersionsManager.cpp), extended to
// OkayConsole; there is no second channel.
//
//  * One copy of each program: Instance::Hold. Windows: a named mutex (CreateMutexW, "Local\OkaySpaceLauncherSingleton" as
//    before, "Local\OkayConsoleSingleton"); ERROR_ALREADY_EXISTS means another copy runs. Elsewhere: a flock(2) on a file in
//    the temporary folder (okayspace_launcher.lock as before, okayconsole.lock). IsRunning asks the same question from the
//    other program (OpenMutexW / a flock that cannot be taken).
//  * Notes: a request for a running program is a line appended to its note file in the temporary folder
//    (okayspace_launcher_open.txt as before, okayconsole_open.txt), "<kind> <arg or -> <unix time> [<extra>]", written and
//    taken under the shared file lock (shared/FileLock.hpp) so no note is lost. The running program takes its notes a few
//    times a second; a note older than two minutes (a crash left it) is dropped. Kinds: "show" (come to the front),
//    "console" (the launcher: open OkayConsole), "versions" (the launcher's Versions page, the editor's --versions).
//  * Coming to the front on Windows: the asking program calls AllowSetForegroundWindow(ASFW_ANY) before it writes the note
//    (Microsoft's SetForegroundWindow remarks: the foreground program may let another take the foreground) and broadcasts the
//    program's registered "show" message, which the launcher already listens for.
//  * The decisions (what Console mode, a second start, Return to desktop, Exit and closing the window do) are pure
//    functions below, tested in tests/test_program_link.cpp on Linux with two in-process "programs" on a temporary folder.
//
// Written from Microsoft's CreateMutexW, OpenMutexW, RegisterWindowMessageW, PostMessageW (HWND_BROADCAST) and
// AllowSetForegroundWindow pages and the POSIX flock(2) page. Our own code; no threads (rule 21a).
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace okayfile { class FileLock; }

namespace okaylink {
namespace fs = std::filesystem;

enum class Program : int { Launcher, Console };
const char* Name(Program p);   ///< "OkaySpace" / "OkayConsole" (for messages)

// ---- One copy of each program ---------------------------------------------------------------------------------------

/// Holds the program's single-instance lock while it lives (the launcher and OkayConsole keep one for the whole run).
class Instance {
public:
    Instance();
    ~Instance();
    Instance(const Instance&) = delete;
    Instance& operator=(const Instance&) = delete;
    /// True when this is the only copy of `p` (the lock is now held). False when another copy holds it.
    bool Hold(Program p);
    void Release();
    bool Held() const;

private:
    void* mutex_ = nullptr;                    // Windows: the named mutex
    std::unique_ptr<okayfile::FileLock> lock_; // elsewhere: the flock
};
/// Is a copy of `p` running now (in any process, this one included when it holds the lock)?
bool IsRunning(Program p);

// ---- Notes for a running program --------------------------------------------------------------------------------------

struct Note {
    std::string kind;    ///< "show", "console", "versions"
    std::string arg;     ///< "" when none (written as "-")
    long long when = 0;  ///< unix seconds
    std::string extra;   ///< one more word ("verify" for versions), "" when none
};
/// The note file of `p` in the temporary folder (or the test folder).
fs::path NoteFile(Program p);
/// Add a note to `file` (under its lock). False when it could not be written.
bool AppendNote(const fs::path& file, const Note& n);
/// Take every note in `file` (under its lock; the file is removed). Notes more than two minutes from `now` are dropped.
std::vector<Note> TakeNotes(const fs::path& file, long long now);
/// Ask a running `to` for something: the note, and on Windows the foreground permission and the broadcast "show" message.
bool Ask(Program to, const std::string& kind, const std::string& arg, long long now, const std::string& extra = {});
/// The registered window message a program comes forward on (RegisterWindowMessageW; 0 off Windows).
unsigned ShowMessage(Program p);

/// Tests: keep the lock and note files in `dir` instead of the temporary folder ("" = back to the temporary folder).
void SetFolderForTests(const fs::path& dir);

// ---- Where the launcher is ---------------------------------------------------------------------------------------------

/// The folder the launcher and OkayConsole share data in (launcher.cfg, downloads/, notifications.cfg, chat_seen_*.cfg): the
/// launcher's folder. OkayConsole is installed in its Tools/ folder, so from <launcher>/Tools it is the parent; a folder that
/// holds the launcher itself (a development build: both in bin/) is used as it is.
fs::path SharedDataFolder(const fs::path& programDir);
/// The launcher program in `dataFolder` ("" when it is not there).
fs::path LauncherProgram(const fs::path& dataFolder);

// ---- The decisions (pure) ------------------------------------------------------------------------------------------------

/// What the launcher's Console mode (the button, --console, the pad's Guide button) does.
enum class ConsoleOpen : int { BringForward, Start, Install };
inline ConsoleOpen DecideConsoleOpen(bool consoleRunning, bool consoleInstalled) {
    if (consoleRunning) return ConsoleOpen::BringForward;   // never a second copy
    return consoleInstalled ? ConsoleOpen::Start : ConsoleOpen::Install;
}

/// What a start does when another copy of the same program already runs: ask it to come forward and end.
enum class StartStep : int { Run, HandOverAndQuit };
inline StartStep DecideStart(bool otherCopyRunning) { return otherCopyRunning ? StartStep::HandOverAndQuit : StartStep::Run; }

/// How OkayConsole is being left.
enum class Leave : int {
    ReturnToDesktop,   ///< the menu's "Return to desktop" or the 3-second hold: OkayConsole stays running in the background
    Exit,              ///< the top bar's Exit button or the menu's "Exit OkayConsole": OkayConsole ends
    WindowClosed,      ///< Alt+F4 or the window's close message: OkayConsole ends
    PowerAction,       ///< the PC sleeps, restarts, shuts down or signs out: nothing is started
};
struct LeaveStep {
    bool minimiseConsole = false;   ///< hide OkayConsole's window (it keeps running)
    bool quitConsole = false;       ///< end OkayConsole
    bool showLauncher = false;      ///< ask the running launcher to come forward
    bool startLauncher = false;     ///< start the launcher (it was not running)
    bool showDesktop = false;       ///< no launcher to go to: bring the desktop forward
};
/// `launcherRunning`: a launcher runs now; `launcherFound`: the launcher program is there to start.
inline LeaveStep DecideLeave(Leave how, bool launcherRunning, bool launcherFound) {
    LeaveStep s;
    if (how == Leave::PowerAction) { s.quitConsole = false; return s; }   // the power action itself ends the session
    if (how == Leave::ReturnToDesktop) s.minimiseConsole = true; else s.quitConsole = true;
    if (launcherRunning) s.showLauncher = true;
    else if (launcherFound) s.startLauncher = true;
    else s.showDesktop = how == Leave::ReturnToDesktop;
    return s;
}

}  // namespace okaylink
