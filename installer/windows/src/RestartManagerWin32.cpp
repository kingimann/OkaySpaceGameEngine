// The Restart Manager scan (FileLocks.hpp), Windows only. Written from Microsoft's pages for RmStartSession (a session
// key buffer of CCH_RM_SESSION_KEY + 1 characters), RmRegisterResources (file names; it may be called several times),
// RmGetList (call with no buffer to learn the count, ERROR_MORE_DATA when the list grew in between), RM_PROCESS_INFO,
// RM_APP_TYPE, RM_REBOOT_REASON and RmEndSession. It only lists; RmShutdown and RmRestart are never called. Compiled
// with MinGW; run under Wine by the probe; the file names are given in the ordinary form (PlainPath): the
// RmRegisterResources page asks for full file names and does not name the "\\?\" form (stage 8, plan section 10e); NOT run on Windows (unverified). Our own code.
#include "okayinstall/win/WinText.hpp"
#include "okayinstall/win/FileLocks.hpp"
#include "okayinstall/LongPath.hpp"

#include <restartmanager.h>

#include <vector>

namespace okayinstall::win {

using detail::ErrorText;
using detail::Utf8;

LockScan FindLockingApps(const std::vector<fs::path>& files) {
    LockScan s;
    DWORD session = 0;
    WCHAR key[CCH_RM_SESSION_KEY + 1] = {};
    DWORD rc = RmStartSession(&session, 0, key);
    if (rc != ERROR_SUCCESS) { s.error = "RmStartSession: " + ErrorText(rc); return s; }
    struct End { DWORD h; ~End() { RmEndSession(h); } } end{session};

    std::vector<std::wstring> names;
    names.reserve(files.size());
    for (const fs::path& f : files) names.push_back(PlainPath(f).wstring());
    const std::size_t group = 256;
    for (std::size_t at = 0; at < names.size(); at += group) {
        std::vector<LPCWSTR> ptrs;
        for (std::size_t i = at; i < names.size() && i < at + group; ++i) ptrs.push_back(names[i].c_str());
        rc = RmRegisterResources(session, UINT(ptrs.size()), ptrs.data(), 0, nullptr, 0, nullptr);
        if (rc != ERROR_SUCCESS) { s.error = "RmRegisterResources: " + ErrorText(rc); return s; }
    }

    std::vector<RM_PROCESS_INFO> info;
    for (int tries = 0; tries < 5; ++tries) {
        UINT needed = 0, count = UINT(info.size());
        DWORD reasons = 0;
        rc = RmGetList(session, &needed, &count, info.empty() ? nullptr : info.data(), &reasons);
        if (rc == ERROR_MORE_DATA) { info.resize(needed + 4); continue; }
        if (rc != ERROR_SUCCESS) { s.error = "RmGetList: " + ErrorText(rc); return s; }
        s.rebootReasons = reasons;
        for (UINT i = 0; i < count && i < info.size(); ++i) {
            const RM_PROCESS_INFO& p = info[i];
            LockingApp a;
            a.pid = p.Process.dwProcessId;
            a.name = Utf8(std::wstring(p.strAppName));
            a.service = Utf8(std::wstring(p.strServiceShortName));
            a.kind = static_cast<AppKind>(p.ApplicationType);
            switch (p.ApplicationType) {
            case RmUnknownApp: case RmMainWindow: case RmOtherWindow: case RmService: case RmExplorer: case RmConsole:
            case RmCritical: break;
            default: a.kind = AppKind::Unknown; break;
            }
            a.restartable = p.bRestartable != FALSE;
            s.apps.push_back(std::move(a));
        }
        s.ok = true;
        return s;
    }
    s.error = "RmGetList: the list kept changing";
    return s;
}

}  // namespace okayinstall::win
