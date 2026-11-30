// okay-winrun's own Restart Manager (rstrtmgr.dll): which running programs hold a file open. RmStartSession,
// RmRegisterResources, RmGetList and RmEndSession; RmShutdown and RmRestart (closing and restarting other programs) are
// not here, so a program that calls them stops with okay-winrun's "does not have yet" message rather than being told
// they worked.
//
// Written from Microsoft's documentation of RmStartSession (the session handle; the session key, CCH_RM_SESSION_KEY =
// 32 characters and a zero), RmRegisterResources (file names, applications and services, which may be registered
// over several calls), RmGetList (pnProcInfoNeeded, pnProcInfo in and out, ERROR_MORE_DATA (234) when the array is too
// small; lpdwRebootReasons, RmRebootReasonNone 0), RM_PROCESS_INFO (RM_UNIQUE_PROCESS: dwProcessId and the FILETIME
// ProcessStartTime; strAppName[CCH_RM_MAX_APP_NAME + 1 = 256]; strServiceShortName[CCH_RM_MAX_SVC_NAME + 1 = 64];
// ApplicationType, AppStatus, TSSessionId, bRestartable: 668 bytes), RM_APP_TYPE (RmUnknownApp 0) and RM_APP_STATUS
// (RmStatusRunning 1), and RmEndSession; on the Linux side, proc(5): /proc/PID/fd, /proc/PID/stat's start time and
// /proc/stat's btime. Our own code.
//
// What holds a file is read from Linux: every process this user may look at whose open descriptors include the file
// (this process too). The name shown is the Windows program's file name for an okay-winrun process, else the Linux
// command name. Services are never listed (there are none). Processes of other users are not seen.
#include "handles.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "winrun.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

using DWORD = uint32_t;
constexpr DWORD kSuccess = 0, kInvalidHandle = 6, kBadArguments = 160, kMoreData = 234;
constexpr size_t kInfoSize = 668, kAppNameChars = 256, kServiceChars = 64;

struct Session {
    std::vector<std::string> files;  // Linux paths
};
std::mutex& SessionLock() {
    static std::mutex m;
    return m;
}
std::map<DWORD, Session>& Sessions() {
    static std::map<DWORD, Session> s;
    return s;
}
DWORD gNextSession = 1;

std::string ReadSmall(const std::string& path) {
    std::string out;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        char buf[4096];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0 && out.size() < (1u << 16)) out.append(buf, n);
        std::fclose(f);
    }
    return out;
}

// The start time of a process as a FILETIME (proc(5): field 22 of /proc/PID/stat, clock ticks after boot).
uint64_t StartTime(int pid) {
    const std::string stat = ReadSmall("/proc/" + std::to_string(pid) + "/stat");
    const size_t close = stat.rfind(')');
    if (close == std::string::npos) return 0;
    const char* p = stat.c_str() + close + 1;
    for (int field = 2; *p && field < 22; ++p)
        if (*p == ' ') ++field;
    const unsigned long long ticks = std::strtoull(p, nullptr, 10);
    unsigned long long boot = 0;
    const std::string all = ReadSmall("/proc/stat");
    const size_t at = all.find("\nbtime ");
    if (at != std::string::npos) boot = std::strtoull(all.c_str() + at + 7, nullptr, 10);
    const long hz = sysconf(_SC_CLK_TCK);
    if (!boot || hz <= 0) return 0;
    constexpr uint64_t kUnixEpochIn1601 = 116444736000000000ull;
    return kUnixEpochIn1601 + boot * 10000000ull + ticks * 10000000ull / static_cast<unsigned long long>(hz);
}

// The name to show: the Windows program for an okay-winrun process (the first argument after its options), else the
// Linux command name.
std::string AppName(int pid) {
    const std::string base = "/proc/" + std::to_string(pid);
    char self[4096], exe[4096];
    const ssize_t a = readlink("/proc/self/exe", self, sizeof self - 1);
    const ssize_t b = readlink((base + "/exe").c_str(), exe, sizeof exe - 1);
    if (a > 0 && b == a && std::memcmp(self, exe, static_cast<size_t>(a)) == 0) {
        const std::string cmd = ReadSmall(base + "/cmdline");
        size_t at = cmd.find('\0');
        while (at != std::string::npos && at + 1 < cmd.size()) {
            const std::string arg = cmd.substr(at + 1, cmd.find('\0', at + 1) - at - 1);
            at = cmd.find('\0', at + 1);
            if (arg.rfind("--", 0) == 0) continue;
            const size_t cut = arg.find_last_of("/\\");
            return cut == std::string::npos ? arg : arg.substr(cut + 1);
        }
    }
    std::string comm = ReadSmall(base + "/comm");
    while (!comm.empty() && (comm.back() == '\n' || comm.back() == '\r')) comm.pop_back();
    return comm;
}

// Every process (this user may look at) with one of the files open.
std::vector<int> Holders(const std::vector<std::string>& files) {
    std::set<std::pair<dev_t, ino_t>> wanted;
    for (const std::string& f : files) {
        struct stat st;
        if (stat(f.c_str(), &st) == 0) wanted.insert({st.st_dev, st.st_ino});
    }
    std::vector<int> out;
    if (wanted.empty()) return out;
    DIR* proc = opendir("/proc");
    if (!proc) return out;
    while (dirent* e = readdir(proc)) {
        const int pid = std::atoi(e->d_name);
        if (pid <= 0) continue;
        const std::string fdDir = "/proc/" + std::string(e->d_name) + "/fd";
        DIR* fds = opendir(fdDir.c_str());
        if (!fds) continue;  // another user's process, or gone
        bool holds = false;
        while (dirent* f = readdir(fds)) {
            if (f->d_name[0] == '.') continue;
            struct stat st;
            if (stat((fdDir + "/" + f->d_name).c_str(), &st) == 0 && wanted.count({st.st_dev, st.st_ino})) {
                holds = true;
                break;
            }
        }
        closedir(fds);
        if (holds) out.push_back(pid);
    }
    closedir(proc);
    return out;
}

DWORD WINAPI RmStartSession(DWORD* handle, DWORD flags, char16_t* key) {
    if (!handle || !key || flags != 0) return kBadArguments;
    std::lock_guard<std::mutex> lock(SessionLock());
    const DWORD h = gNextSession++;
    Sessions()[h] = Session();
    // A key of 32 hex digits, unique in this process (its id and the session number).
    char text[40];
    std::snprintf(text, sizeof text, "%08x%08x%016llx", static_cast<unsigned>(getpid()), h,
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(&Sessions()) ^ (uint64_t(h) << 40)));
    for (int i = 0; i < 32; ++i) key[i] = static_cast<char16_t>(text[i]);
    key[32] = 0;
    *handle = h;
    return kSuccess;
}

DWORD WINAPI RmEndSession(DWORD handle) {
    std::lock_guard<std::mutex> lock(SessionLock());
    return Sessions().erase(handle) ? kSuccess : kInvalidHandle;
}

DWORD WINAPI RmRegisterResources(DWORD handle, uint32_t nFiles, const char16_t* const* files, uint32_t nApps,
                                 const void* apps, uint32_t nServices, const char16_t* const* services) {
    if ((nFiles && !files) || (nApps && !apps) || (nServices && !services)) return kBadArguments;
    std::lock_guard<std::mutex> lock(SessionLock());
    auto it = Sessions().find(handle);
    if (it == Sessions().end()) return kInvalidHandle;
    for (uint32_t i = 0; i < nFiles; ++i) {
        if (!files[i]) return kBadArguments;
        it->second.files.push_back(AbsoluteLinuxPath(LinuxPathFromWide(files[i])));
    }
    return kSuccess;  // applications and services: nothing to look up for them here
}

DWORD WINAPI RmGetList(DWORD handle, uint32_t* needed, uint32_t* count, uint8_t* info, DWORD* reasons) {
    if (!needed || !count || !reasons || (*count && !info)) return kBadArguments;
    std::vector<std::string> files;
    {
        std::lock_guard<std::mutex> lock(SessionLock());
        auto it = Sessions().find(handle);
        if (it == Sessions().end()) return kInvalidHandle;
        files = it->second.files;
    }
    const std::vector<int> pids = Holders(files);
    *needed = static_cast<uint32_t>(pids.size());
    *reasons = 0;  // RmRebootReasonNone
    if (pids.size() > *count) {
        *count = 0;
        return kMoreData;
    }
    for (size_t i = 0; i < pids.size(); ++i) {
        uint8_t* p = info + i * kInfoSize;
        std::memset(p, 0, kInfoSize);
        const DWORD pid = static_cast<DWORD>(pids[i]);
        const uint64_t start = StartTime(pids[i]);
        std::memcpy(p, &pid, 4);
        std::memcpy(p + 4, &start, 8);
        std::u16string name = Utf8ToUtf16(AppName(pids[i]));
        if (name.size() > kAppNameChars - 1) name.resize(kAppNameChars - 1);
        std::memcpy(p + 12, name.c_str(), (name.size() + 1) * 2);
        const DWORD type = 0, status = 1, session = 0, restartable = 0;  // RmUnknownApp, RmStatusRunning
        const size_t tail = 12 + kAppNameChars * 2 + kServiceChars * 2;
        std::memcpy(p + tail, &type, 4);
        std::memcpy(p + tail + 4, &status, 4);
        std::memcpy(p + tail + 8, &session, 4);
        std::memcpy(p + tail + 12, &restartable, 4);
    }
    *count = static_cast<uint32_t>(pids.size());
    return kSuccess;
}

#define X(name) {"rstrtmgr.dll", #name, reinterpret_cast<void*>(&name)}
const Export kRestartExports[] = {X(RmStartSession), X(RmEndSession), X(RmRegisterResources), X(RmGetList)};
#undef X
const RegisterExports<sizeof(kRestartExports) / sizeof(kRestartExports[0])> gRestartExports(kRestartExports);

}  // namespace
}  // namespace okaywinrun
