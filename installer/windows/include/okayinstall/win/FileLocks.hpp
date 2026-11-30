#pragma once
// Which programs hold files of an install open, found before a change replaces or removes them.
//
// Windows' Restart Manager answers that question: RmStartSession, RmRegisterResources (the files), RmGetList (the
// programs and services using them, and whether a restart of Windows would be needed), RmEndSession. Written from
// Microsoft's pages for those four functions, RM_PROCESS_INFO, RM_APP_TYPE and RM_REBOOT_REASON. The installer only
// REPORTS what it finds and asks the person to close those programs; it never closes or restarts anything itself
// (RmShutdown is not used).
//
// The interpretation (who is listed, what the page says, whether the change may go on) is pure and tested on Linux.
// FindLockingApps is Windows only: compiled with MinGW, run under Wine, NOT run on Windows (unverified).
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "okayinstall/Common.hpp"
#include "okayinstall/Manifest.hpp"

namespace okayinstall::win {

/// RM_APP_TYPE.
enum class AppKind { Unknown = 0, MainWindow = 1, OtherWindow = 2, Service = 3, Explorer = 4, Console = 5, Critical = 1000 };

struct LockingApp {
    std::uint32_t pid = 0;
    std::string name;            ///< strAppName
    std::string service;         ///< strServiceShortName (services only)
    AppKind kind = AppKind::Unknown;
    bool restartable = false;
};

struct LockScan {
    bool ok = false;             ///< the Restart Manager answered
    std::string error;           ///< when not ok
    std::vector<LockingApp> apps;
    std::uint32_t rebootReasons = 0;   ///< RM_REBOOT_REASON bits (0 = none)
};

struct LockVerdict {
    bool clear = false;          ///< nothing holds the files: go ahead
    bool mustClose = false;      ///< programs must be closed first (listed in `apps`)
    bool needsRestart = false;   ///< a critical process or a Windows restart is involved: the change cannot go on now
    bool unknown = false;        ///< the scan failed: go ahead carefully (a file in use will fail its step and roll back)
    std::vector<LockingApp> apps;     ///< without this installer's own process
    std::vector<std::string> lines;   ///< plain sentences for the page and the log
};

/// What a scan means. `selfPid` (this process) is left out: the installer holds its own log and lock.
LockVerdict InterpretLocks(const LockScan& scan, std::uint32_t selfPid);
const char* AppKindName(AppKind k);

/// The files a change to the install at `root` would replace or remove, that exist now: every file of `record`
/// (its manifest's files). At most `max` (the Restart Manager is asked in groups anyway).
std::vector<fs::path> FilesToCheck(const fs::path& root, const Record& record, std::size_t max = 100000);

using LockFinder = std::function<LockScan(const std::vector<fs::path>& files)>;
/// The Restart Manager of this machine (Windows). Elsewhere: not ok, "not available".
LockScan FindLockingApps(const std::vector<fs::path>& files);
/// FindLockingApps as a LockFinder (tests pass a fake one).
LockFinder HostLockFinder();
/// Scan an install before a change and interpret the answer.
LockVerdict CheckInstallInUse(const fs::path& root, const Record& record, const LockFinder& finder, std::uint32_t selfPid);

}  // namespace okayinstall::win
