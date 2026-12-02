#pragma once
// OkayConsole system services: the Windows calls, behind one interface (docs/platform/okayconsole.md "System services").
// The real host (SystemHostWin32.cpp) is built on Windows only, written from Microsoft's pages for SetSuspendState,
// IsPwrSuspendAllowed, ExitWindowsEx (with SE_SHUTDOWN_NAME enabled through OpenProcessToken, LookupPrivilegeValueW and
// AdjustTokenPrivileges, as the ExitWindowsEx page shows), LockWorkStation, GetSystemPowerStatus, SetThreadExecutionState,
// EnumWindows, ShowWindow and GetShellWindow. Tests use their own recording host. Our own code.
#include "okayconsole/system/Power.hpp"
#include <memory>
#include <string>

namespace okay::console::sys {

class SystemHost {
public:
    virtual ~SystemHost() = default;
    /// Sleep, restart, shut down, sign out or lock. False with a plain reason.
    virtual bool Perform(PowerAction a, std::string& err) = 0;
    /// Whether this PC can sleep at all (IsPwrSuspendAllowed).
    virtual bool CanSleep() = 0;
    /// The battery and mains state now.
    virtual bool ReadPower(PowerStatus& out) = 0;
    /// Hold the display and the PC awake (true) or let Windows' own timeouts work again (false).
    virtual bool SetKeepAwake(bool on) = 0;
    /// "Return to desktop": minimise this program's windows and bring the Windows desktop forward. OkayConsole keeps
    /// running (the guide button or the taskbar brings it back); closing instead is the app's own choice.
    virtual bool ShowDesktop(std::string& err) = 0;
    /// Whether the program with this process id has a visible top-level window yet (EnumWindows,
    /// GetWindowThreadProcessId, IsWindowVisible): 1 yes, 0 not yet, -1 cannot tell (OkayConsole's "Starting <game>" screen
    /// steps aside when the game's window is up).
    virtual int ProgramHasWindow(unsigned long pid) { (void)pid; return -1; }
};

/// The host for this machine: the Windows one on Windows, null elsewhere (every model then works without it).
std::unique_ptr<SystemHost> MakeHostSystem();

}  // namespace okay::console::sys
