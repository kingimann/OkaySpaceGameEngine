// The pure half of FileLocks.hpp: what a Restart Manager scan means, and which files to ask about. Our own code.
#include "okayinstall/win/FileLocks.hpp"

#include "okayinstall/LongPath.hpp"
#include "okayinstall/SafePath.hpp"

namespace okayinstall::win {

const char* AppKindName(AppKind k) {
    switch (k) {
    case AppKind::MainWindow: return "program";
    case AppKind::OtherWindow: return "program window";
    case AppKind::Service: return "service";
    case AppKind::Explorer: return "Windows Explorer";
    case AppKind::Console: return "console program";
    case AppKind::Critical: return "critical system process";
    case AppKind::Unknown: break;
    }
    return "program";
}

LockVerdict InterpretLocks(const LockScan& scan, std::uint32_t selfPid) {
    LockVerdict v;
    if (!scan.ok) {
        v.unknown = true;
        v.lines.push_back("Could not check which programs use the files (" + (scan.error.empty() ? std::string("no answer") : scan.error) +
                          "). If a file is in use, the change stops and everything is put back.");
        return v;
    }
    for (const LockingApp& a : scan.apps)
        if (a.pid != selfPid) v.apps.push_back(a);
    bool critical = false;
    for (const LockingApp& a : v.apps) {
        if (a.kind == AppKind::Critical) critical = true;
        std::string name = a.name.empty() ? (a.service.empty() ? "a program" : a.service) : a.name;
        std::string line = name + " (" + AppKindName(a.kind) + ", process " + std::to_string(a.pid) + ") is using files of this install.";
        if (a.kind == AppKind::Service) line += " It is a service: stop it, or restart Windows, first.";
        else if (a.kind == AppKind::Critical) line += " Windows needs it; restart Windows, then try again.";
        else line += " Close it, then try again.";
        v.lines.push_back(line);
    }
    // RM_REBOOT_REASON: None 0, PermissionDenied 1, SessionMismatch 2, CriticalProcess 4, CriticalService 8,
    // DetectedSelf 0x10. DetectedSelf is this installer itself (left out above); any other bit means the files cannot
    // be freed without restarting Windows (or without rights this process does not have).
    const std::uint32_t reasons = scan.rebootReasons & ~std::uint32_t(0x10);
    if (critical || reasons != 0) {
        v.needsRestart = true;
        v.lines.push_back("Some files cannot be freed without restarting Windows. Restart, then run the installer again.");
    }
    v.mustClose = !v.apps.empty();
    v.clear = v.apps.empty() && !v.needsRestart;
    return v;
}

std::vector<fs::path> FilesToCheck(const fs::path& root, const Record& record, std::size_t max) {
    std::vector<fs::path> out;
    for (const FileEntry& f : record.manifest.files) {
        if (out.size() >= max) break;
        const fs::path p = ResolveInside(root, f.path);
        if (p.empty()) continue;
        std::error_code ec;
        if (fs::is_regular_file(fs::symlink_status(SysPath(p), ec))) out.push_back(p);
    }
    return out;
}

LockFinder HostLockFinder() { return [](const std::vector<fs::path>& files) { return FindLockingApps(files); }; }

LockVerdict CheckInstallInUse(const fs::path& root, const Record& record, const LockFinder& finder, std::uint32_t selfPid) {
    const std::vector<fs::path> files = FilesToCheck(root, record);
    if (files.empty()) {
        LockVerdict v;
        v.clear = true;
        return v;
    }
    return InterpretLocks(finder ? finder(files) : LockScan{false, "no checker", {}, 0}, selfPid);
}

#if !defined(_WIN32)
LockScan FindLockingApps(const std::vector<fs::path>&) {
    LockScan s;
    s.error = "the Restart Manager is only available on Windows";
    return s;
}
#endif

}  // namespace okayinstall::win
