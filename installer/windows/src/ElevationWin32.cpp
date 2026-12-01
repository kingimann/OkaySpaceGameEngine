// Starting an elevated copy of the installer (Elevation.hpp), Windows only. Written from Microsoft's pages for
// ShellExecuteExW and SHELLEXECUTEINFOW (the "runas" verb; SEE_MASK_NOCLOSEPROCESS for the process handle;
// SEE_MASK_NOASYNC because we wait right after; SEE_MASK_FLAG_NO_UI so a failure comes back as an error code, not a
// dialog), WaitForSingleObject, GetExitCodeProcess, and the system error codes. The consent prompt is Windows' own;
// nothing here changes or works around UAC. Compiled with MinGW; NOT run on Windows (unverified). Our own code.
// Long paths (stage 8): `program` is given in the ordinary form. ShellExecuteExW is a shell function, not one of the file
// functions Microsoft's "Naming Files, Paths, and Namespaces" lets take "\\?\"; past 260 characters it relies on the
// PC's LongPathsEnabled setting (plan section 10e).
#include "okayinstall/win/WinText.hpp"
#include "okayinstall/win/CommandLine.hpp"
#include "okayinstall/win/Elevation.hpp"

#include <shellapi.h>

namespace okayinstall::win {

using detail::Wide;

RelaunchResult RelaunchElevated(const std::string& program, const std::vector<std::string>& args) {
    RelaunchResult r;
    const std::wstring file = Wide(program);
    const std::wstring params = Wide(JoinArgs(ElevatedArgs(args)));
    SHELLEXECUTEINFOW sei;
    ZeroMemory(&sei, sizeof sei);
    sei.cbSize = sizeof sei;
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    sei.lpVerb = L"runas";
    sei.lpFile = file.c_str();
    sei.lpParameters = params.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) {
        const DWORD e = GetLastError();
        r.declined = e == ERROR_CANCELLED;
        r.error = RelaunchFailureText(e);
        return r;
    }
    if (!sei.hProcess) {
        r.error = "Windows started the installer with administrator rights but gave no way to wait for it.";
        return r;
    }
    WaitForSingleObject(sei.hProcess, INFINITE);
    DWORD code = 0;
    if (GetExitCodeProcess(sei.hProcess, &code)) {
        r.started = true;
        r.exitCode = code;
    } else {
        r.error = "could not read the elevated installer's result";
    }
    CloseHandle(sei.hProcess);
    return r;
}

}  // namespace okayinstall::win
