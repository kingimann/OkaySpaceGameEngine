#pragma once
// OkayInput.exe's operating-system parts (stage 7): the output host (Windows: SendInput, the low-level hooks, the crash
// release and the watchdog process; elsewhere the fake sink), the "Start with Windows" Run value, and the watchdog mode
// (`OkayInput.exe --watchdog <pid> <held file>`). AppHost.cpp; the Windows code is written from Microsoft's documentation
// of CreateProcessW, OpenProcess, WaitForSingleObject, GetModuleFileNameW, RegOpenKeyExW / RegSetValueExW /
// RegQueryValueExW / RegDeleteValueW (HKEY_CURRENT_USER only), and checks the message values of Watchdog.hpp against the
// SDK. No elevation, no service, no driver.
#include "AppModel.hpp"
#include <memory>
#include <string>

namespace okay::inputapp {

/// The output host for this build. `log` gets the fake sink's lines (the Linux build prints what it would send).
std::unique_ptr<OutputHost> MakeOutputHost(std::function<void(const std::string&)> log);
/// The Run value store (Windows), or null.
std::unique_ptr<AutostartStore> MakeAutostartStore();
/// This program's full path ("" when unknown) and process id.
std::string SelfExePath();
unsigned long SelfPid();
/// The watchdog mode: wait for `pid` to end, then release what `heldFile` lists. Returns the exit code.
int RunWatchdogProcess(unsigned long pid, const std::string& heldFile);

} // namespace okay::inputapp
