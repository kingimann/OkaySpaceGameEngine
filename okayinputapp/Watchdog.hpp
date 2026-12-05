#pragma once
// OkayInput.exe (stage 7, docs/engine/input_plan.md sections 8, 11 and 13.6): the safety net under virtual output.
//
//  1. The held file. While virtual output runs, the app writes the keys and mouse buttons it has sent DOWN to a small
//     text file in its settings folder every time that set changes (written to a temporary name, then renamed over the
//     old one, so a reader never sees half a file). A clean exit deletes it.
//  2. The watchdog. A second copy of OkayInput.exe, started with `--watchdog <app pid> <held file>`, has no window and
//     does one thing: it waits for the app's process to end. If the app ended with the held file still there (it was
//     killed, or it crashed past its own crash filter), the watchdog sends a release for every key and button in it,
//     tagged as ours like everything we send, deletes the file and ends. If the file is gone (a clean exit), it just ends.
//  3. Sleep, lock and sign-out. The window messages Windows sends for those (WM_POWERBROADCAST, WM_WTSSESSION_CHANGE,
//     WM_ENDSESSION) are classified here; the app turns virtual output off and releases everything on each of them
//     (AppModel::OnSystemEvent).
//
// Everything here is pure (no OS calls): the file format, the release list, the classification and the watchdog's loop
// over a small environment interface (the Windows one waits on the process handle; tests and the Linux build use fakes
// or kill(pid, 0)). Tested by okayinput_watchdog and okayinput_watchdog_process.
//
// Written for this project from the plan and Microsoft's documentation of WM_POWERBROADCAST (PBT_APMSUSPEND 0x4,
// PBT_APMRESUMESUSPEND 0x7, PBT_APMRESUMEAUTOMATIC 0x12), WM_WTSSESSION_CHANGE (WTS_CONSOLE_DISCONNECT 0x2,
// WTS_REMOTE_DISCONNECT 0x4, WTS_SESSION_LOGOFF 0x6, WTS_SESSION_LOCK 0x7, WTS_SESSION_UNLOCK 0x8) and WM_ENDSESSION
// (0x16); the Windows file checks these values against the SDK with static_assert. No outside code.
#include "okay/Input/VirtualOutput.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace okay::inputapp {

// ---- The held file ------------------------------------------------------------------------------------------------

/// What virtual output has sent down and not released yet.
struct HeldSnapshot {
    std::vector<char> keys;     ///< Input key codes, each once, in code order
    unsigned buttons = 0;       ///< mouse buttons: bit 0 left, 1 right, 2 middle, 3 back, 4 forward
    bool Empty() const { return keys.empty() && buttons == 0; }
    bool operator==(const HeldSnapshot& o) const { return keys == o.keys && buttons == o.buttons; }
    bool operator!=(const HeldSnapshot& o) const { return !(*this == o); }
};
/// What `vo` holds down now (VirtualOutput::KeyDown / MouseDown).
HeldSnapshot SnapshotOf(const vout::VirtualOutput& vo);
/// The file's text:
///   okayinput-held 1
///   keys 20 61 e1        (hex key codes; the line is "keys" alone when none)
///   buttons 1            (hex mouse-button bits)
std::string EncodeHeld(const HeldSnapshot& s);
/// False for text that is not a held file of this version (the watchdog then releases nothing). Unknown lines are skipped.
bool DecodeHeld(const std::string& text, HeldSnapshot& out);
/// The releases to send for `s`: a key up for every key, then a button up for every button.
std::vector<vout::OutEvent> ReleaseEvents(const HeldSnapshot& s);
/// Write the file safely: `path`.tmp first, then renamed over `path`. False when the folder cannot be written.
bool WriteHeldFile(const std::string& path, const HeldSnapshot& s);
/// Read it (false when missing or unreadable).
bool ReadHeldFile(const std::string& path, HeldSnapshot& out);

// ---- The watchdog -------------------------------------------------------------------------------------------------

/// What the watchdog needs from the system.
class WatchdogEnv {
public:
    virtual ~WatchdogEnv() = default;
    /// Wait up to `ms` for the app's process to end. True once it has ended (or never existed).
    virtual bool WaitParentEnded(int ms) = 0;
    /// The held file's text. False when the file is not there (a clean exit).
    virtual bool ReadHeld(std::string& text) = 0;
    virtual void RemoveHeld() = 0;
    /// Where the releases go (Windows: SendInput with our tag; tests: a fake sink).
    virtual vout::OutputSink& Sink() = 0;
    virtual void Log(const std::string& line) = 0;
};
struct WatchdogResult {
    bool parentEnded = false;   ///< false: it gave up waiting (maxWaitMs)
    bool cleanExit = false;     ///< the app ended with no held file (nothing to do)
    int released = 0;           ///< keys and buttons released
};
/// Wait for the app to end (in steps of `stepMs`; `maxWaitMs` < 0: for ever), then release what the held file lists.
WatchdogResult RunWatchdog(WatchdogEnv& env, int stepMs = 500, long long maxWaitMs = -1);
/// The watchdog's command line after the program's own path: {"--watchdog", "<pid>", "<held file>"}.
std::vector<std::string> WatchdogArgs(unsigned long pid, const std::string& heldFile);
constexpr const char* kWatchdogFlag = "--watchdog";
/// Reads `--watchdog <pid> <file>` from the arguments (after the program's name). False when they are not there or bad.
bool ParseWatchdogArgs(const std::vector<std::string>& args, unsigned long& pid, std::string& heldFile);

// ---- Sleep, lock, sign-out -------------------------------------------------------------------------------------------

enum class SystemEvent { None, Sleep, Resume, Lock, Unlock, Disconnect, SignOut };
/// Window messages and their wParam, from Microsoft's documentation (checked against the SDK in AppWin32.cpp).
namespace sysmsg {
constexpr unsigned WmEndSession = 0x0016, WmPowerBroadcast = 0x0218, WmWtsSessionChange = 0x02B1;
constexpr unsigned PbtApmSuspend = 0x0004, PbtApmResumeSuspend = 0x0007, PbtApmResumeAutomatic = 0x0012;
constexpr unsigned WtsConsoleDisconnect = 0x2, WtsRemoteDisconnect = 0x4, WtsSessionLogoff = 0x6, WtsSessionLock = 0x7,
                   WtsSessionUnlock = 0x8;
} // namespace sysmsg
SystemEvent ClassifySystemMessage(unsigned msg, std::uint64_t wParam);
/// True for the events on which everything we hold is released and virtual output is turned off.
bool ReleasesOn(SystemEvent e);
/// "the computer went to sleep", "the session was locked" ... (for the log and the window).
const char* SystemEventText(SystemEvent e);

} // namespace okay::inputapp
