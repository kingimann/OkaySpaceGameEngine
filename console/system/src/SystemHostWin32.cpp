// OkayConsole system services: the Windows host (SystemHost.hpp). Windows only. Written from Microsoft's pages for
// SetSuspendState and IsPwrSuspendAllowed (powrprof), ExitWindowsEx and "How to Shut Down the System" (enable
// SE_SHUTDOWN_NAME with OpenProcessToken, LookupPrivilegeValueW and AdjustTokenPrivileges, then check GetLastError for
// ERROR_NOT_ALL_ASSIGNED), LockWorkStation, GetSystemPowerStatus / SYSTEM_POWER_STATUS, SetThreadExecutionState
// (ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED while held; ES_CONTINUOUS alone to let go), EnumWindows,
// GetWindowThreadProcessId, IsWindowVisible, ShowWindow (SW_MINIMIZE), GetShellWindow and SetForegroundWindow.
// Compiled with MinGW; not run on Windows yet (unverified). Our own code.
#include "okayinstall/win/WinText.hpp"   // windows.h with the backend's settings, detail::ErrorText
#include "okayconsole/system/SystemHost.hpp"
#include <powrprof.h>

namespace okay::console::sys {
namespace {

using okayinstall::win::detail::ErrorText;   // FormatMessageW text for a Win32 error code (installer/windows WinText.hpp)

bool EnableShutdownPrivilege(std::string& err) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        err = "could not open this program's token: " + ErrorText(GetLastError());
        return false;
    }
    TOKEN_PRIVILEGES tp = {};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    bool ok = LookupPrivilegeValueW(nullptr, L"SeShutdownPrivilege" /* SE_SHUTDOWN_NAME */, &tp.Privileges[0].Luid) != 0;
    if (ok) {
        SetLastError(ERROR_SUCCESS);
        ok = AdjustTokenPrivileges(token, FALSE, &tp, 0, nullptr, nullptr) != 0 && GetLastError() == ERROR_SUCCESS;
    }
    if (!ok) err = "Windows did not allow this account to shut down or restart the PC: " + ErrorText(GetLastError());
    CloseHandle(token);
    return ok;
}

struct MinimiseCtx { DWORD pid; int count; };
BOOL CALLBACK MinimiseOwn(HWND hwnd, LPARAM lp) {
    auto* c = reinterpret_cast<MinimiseCtx*>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == c->pid && IsWindowVisible(hwnd) && GetWindow(hwnd, GW_OWNER) == nullptr) {
        ShowWindow(hwnd, SW_MINIMIZE);
        ++c->count;
    }
    return TRUE;
}

class Win32Host final : public SystemHost {
public:
    bool Perform(PowerAction a, std::string& err) override {
        // The reason code: "Other (Planned)", from the "System Shutdown Reason Codes" page.
        const DWORD reason = SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_MINOR_OTHER | SHTDN_REASON_FLAG_PLANNED;
        switch (a) {
            case PowerAction::Sleep:
                if (!IsPwrSuspendAllowed()) { err = "this PC cannot sleep"; return false; }
                if (!SetSuspendState(FALSE, FALSE, FALSE)) { err = "Windows did not go to sleep: " + ErrorText(GetLastError()); return false; }
                return true;   // returns after the PC wakes up again
            case PowerAction::Restart:
            case PowerAction::ShutDown:
                if (!EnableShutdownPrivilege(err)) return false;
                if (!ExitWindowsEx(a == PowerAction::Restart ? EWX_REBOOT : EWX_POWEROFF, reason)) {
                    err = std::string("Windows did not ") + (a == PowerAction::Restart ? "restart" : "shut down") + ": " +
                          ErrorText(GetLastError());
                    return false;
                }
                return true;   // asynchronous: Windows now asks every program to close
            case PowerAction::SignOut:
                if (!ExitWindowsEx(EWX_LOGOFF, reason)) { err = "Windows did not sign out: " + ErrorText(GetLastError()); return false; }
                return true;
            case PowerAction::Lock:
                if (!LockWorkStation()) { err = "Windows did not lock: " + ErrorText(GetLastError()); return false; }
                return true;
        }
        err = "unknown power action";
        return false;
    }
    bool CanSleep() override { return IsPwrSuspendAllowed() != FALSE; }
    bool ReadPower(PowerStatus& out) override {
        SYSTEM_POWER_STATUS s = {};
        if (!GetSystemPowerStatus(&s)) { out = PowerStatus{}; return false; }
        out = FromWin32Fields(s.ACLineStatus, s.BatteryFlag, s.BatteryLifePercent, s.BatteryLifeTime);
        return true;
    }
    bool SetKeepAwake(bool on) override {
        const EXECUTION_STATE st = on ? (ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED) : ES_CONTINUOUS;
        return SetThreadExecutionState(st) != 0;
    }
    int ProgramHasWindow(unsigned long pid) override {
        if (pid == 0) return -1;
        struct Find { DWORD pid; bool found; } f{(DWORD)pid, false};
        EnumWindows([](HWND h, LPARAM lp) -> BOOL {
            Find* f = reinterpret_cast<Find*>(lp);
            DWORD owner = 0;
            GetWindowThreadProcessId(h, &owner);
            if (owner == f->pid && IsWindowVisible(h) && GetWindow(h, GW_OWNER) == nullptr) { f->found = true; return FALSE; }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&f));
        return f.found ? 1 : 0;
    }
    bool ShowDesktop(std::string& err) override {
        MinimiseCtx c{GetCurrentProcessId(), 0};
        EnumWindows(MinimiseOwn, reinterpret_cast<LPARAM>(&c));
        if (HWND shell = GetShellWindow()) SetForegroundWindow(shell);   // best effort: Windows may refuse the focus change
        if (c.count == 0) { err = "OkayConsole has no window to minimise"; return false; }
        return true;
    }
};

}  // namespace

std::unique_ptr<SystemHost> MakeHostSystem() { return std::make_unique<Win32Host>(); }

}  // namespace okay::console::sys
