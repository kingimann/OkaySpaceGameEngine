#pragma once
// The Win32 side of a tray icon (shared/TrayIcon.hpp TrayShell): Shell_NotifyIconW, the tray menu, hiding and showing the
// window. Shared by the launcher (launcher/TrayLogic.hpp) and OkayInput.exe (okayinputapp/AppTray.hpp); moved here from
// launcher/ in OkayInput stage 7. Built on Windows only (shared/TrayWin32.cpp); nothing here includes <windows.h>.
#include "TrayIcon.hpp"
#include <cstdint>
#include <memory>

namespace okaytray {

/// Called on the main thread with every message for the tray's own window that the launcher may care about: the
/// icon's callback message, "TaskbarCreated", and every other registered (0xC000 and up) broadcast message, such as
/// the second-launch "come forward" message.
using MessageSink = void (*)(unsigned msg, uint64_t wParam, int64_t lParam);

/// What differs between the programs that use the shell. The defaults are the launcher's.
struct ShellOptions {
    const wchar_t* className = L"OkaySpaceLauncherTray";       ///< the hidden tray window's class (one per program)
    const wchar_t* windowTitle = L"OkaySpace Launcher tray";   ///< its title (never shown)
    int fallbackMenuId = 1;   ///< what RunMenu returns when the menu could not be made (the launcher's "Open Launcher")
    /// Also hand WM_POWERBROADCAST (sleep), WM_WTSSESSION_CHANGE (lock; the window registers for it with
    /// WTSRegisterSessionNotification) and WM_ENDSESSION to the sink. OkayInput uses them to release held keys.
    bool forwardPowerAndSession = false;
};

/// A shell for the program's main window (its HWND). The icon belongs to a hidden window of our own with its own
/// window procedure, so its clicks reach us whatever the platform backend (SDL2's message hook never sees the
/// messages the shell sends, only posted ones). Null off Windows, or when that window cannot be made.
std::unique_ptr<TrayShell> MakeWin32Shell(void* mainHwnd, MessageSink sink, const ShellOptions& options = ShellOptions());
/// The message the icon sends to the tray window (WM_USER + 0x51).
unsigned CallbackMessage();
/// The NIM_SETVERSION the shell accepted for the icon (4, or 0 when it refused: the old message layout).
unsigned IconVersion();
/// RegisterWindowMessageW(L"TaskbarCreated"): sent to every top-level window when Explorer (re)starts.
unsigned TaskbarCreatedMessage();
/// True while either Shift key is down (Shift + X really quits).
bool ShiftHeld();
/// Take the icon away if the program crashes (an unhandled exception or std::terminate), then let the earlier
/// handler run. Call once, after the shell exists.
void InstallCrashCleanup();

} // namespace okaytray
