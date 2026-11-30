#pragma once
// OkayConsole system services: start at Windows sign-in, and the guard that keeps a broken start from trapping the
// person (docs/platform/okayconsole.md "System services").
//
// Start at sign-in (optional, off by default) is one per-user value in HKCU\Software\Microsoft\Windows\CurrentVersion\Run
// (Microsoft's "Run and RunOnce Registry Keys" page): the value "OkayConsole" holds OkayConsole.exe's command line with
// kAtSignInArg, so it opens full screen when the person signs in. It is NOT a shell replacement: Explorer and the desktop
// start as always, underneath. The registry goes through OkayInstaller's Registry interface (installer/windows,
// okayinstall::win::Registry; FakeRegistry in the tests) and the command line through its QuoteProgram / JoinCommandLine.
// Registry::Write makes a key hold exactly the values given, so the other programs' Run values are read first and
// written back unchanged; a Run key that cannot be kept exactly (subkeys, odd value types) is left alone with a reason.
//
// The boot-loop guard: a start at sign-in counts as failed until OkayConsole calls MarkGood (it reached Home and stayed
// up). After kMaxFailedStarts failed sign-in starts in a row the next sign-in does not start it ("paused"): the desktop
// stays, and a start by hand that reaches MarkGood clears the count and the pause. The count lives in a small text file
// in OkayConsole's data folder, written with okayinstall::WriteDurable. Pure decisions; no threads (rule 21a). Our own code.
#include <string>
#include <vector>

namespace okayinstall::win { class Registry; }

namespace okay::console::sys {

// ---- start at sign-in --------------------------------------------------------------------------------------------------
constexpr const char* kRunKey = "Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const char* kRunValue = "OkayConsole";
constexpr const char* kAtSignInArg = "--at-sign-in";     ///< marks a start from the Run value (the guard counts these)
constexpr const char* kFullScreenArg = "--fullscreen";

/// The Run value's text: the quoted program, then --fullscreen --at-sign-in. "" when the path is unusable.
std::string StartupCommand(const std::string& exePath);
/// Whether these arguments (without the program name) are a start at sign-in.
bool LaunchedAtSignIn(const std::vector<std::string>& args);

enum class StartupState {
    Off,            ///< no Run value
    On,             ///< the Run value starts this OkayConsole.exe as StartupCommand writes it
    OtherCommand,   ///< there is a Run value, but for another copy or another command line (SetStartup(on) fixes it)
    Unknown         ///< the registry could not be read
};
const char* StartupStateName(StartupState s);
/// Read the Run value. `current` gets its text when there is one.
StartupState QueryStartup(okayinstall::win::Registry& reg, const std::string& exePath, std::string* current, std::string& err);
/// Add (on) or remove (off) the Run value, keeping every other value of the Run key. Safe to run again.
bool SetStartup(okayinstall::win::Registry& reg, bool on, const std::string& exePath, std::string& err);

// ---- the boot-loop guard -----------------------------------------------------------------------------------------------
constexpr int kMaxFailedStarts = 3;
constexpr const char* kGuardFile = "okayconsole_signin.txt";

struct GuardState {
    int failedStarts = 0;   ///< starts at sign-in in a row that never reached MarkGood
    bool paused = false;    ///< start at sign-in is paused until a start by hand reaches MarkGood
    bool operator==(const GuardState& o) const { return failedStarts == o.failedStarts && paused == o.paused; }
};
/// "failed <n>\npaused <0|1>\n".
std::string GuardText(const GuardState& g);
/// Reads GuardText; false (and a clean state) for anything else, so a damaged file never blocks a start for ever.
bool ParseGuard(const std::string& text, GuardState& out);

struct SignInDecision {
    bool start = true;        ///< false: quit at once and leave the desktop
    GuardState next;          ///< what to write before going on
    std::string message;      ///< plain words for the log and, on the next start by hand, a notification ("" = none)
};
/// A start at sign-in: counts it, or refuses it once kMaxFailedStarts are reached (and stays paused).
SignInDecision DecideAtSignIn(const GuardState& now, int maxFailedStarts = kMaxFailedStarts);

/// The guard file in a folder.
class BootGuard {
public:
    explicit BootGuard(std::string dataDir);
    GuardState Read() const;
    /// Call first thing on a start with kAtSignInArg: decides and records it.
    SignInDecision BeginSignInStart(int maxFailedStarts = kMaxFailedStarts);
    /// Call once OkayConsole is up and working (Home drawn, a few seconds without a crash), from any kind of start.
    bool MarkGood();
    const std::string& File() const { return file_; }

private:
    bool Write(const GuardState& g);
    std::string file_;
};

}  // namespace okay::console::sys
