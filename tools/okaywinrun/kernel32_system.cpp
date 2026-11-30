// okay-winrun's own kernel32: the debugger questions, console modes, the Windows folder, the user's locale name, other
// processes, processor affinity, the system clock's adjustment, locked pages and the overlapped-I/O calls.
//
// Written from Microsoft's documentation of each function: IsDebuggerPresent and CheckRemoteDebuggerPresent (the PEB's
// BeingDebugged byte at offset 2), OutputDebugString (the text goes to an attached debugger, else nowhere),
// GetConsoleMode / SetConsoleMode and the ENABLE_* bits, GetWindowsDirectory / GetSystemWindowsDirectory (the length
// rules), GetUserDefaultLocaleName (LOCALE_NAME_MAX_LENGTH 85, BCP 47 names), OpenProcess, GetProcessAffinityMask /
// SetProcessAffinityMask, GetSystemTimeAdjustment, SetSystemTime (needs SE_SYSTEMTIME_NAME), VirtualLock / VirtualUnlock,
// OVERLAPPED and GetOverlappedResult / CancelIoEx, and ReadDirectoryChangesW. The code is our own, on Linux calls.
#include "files.hpp"
#include "handles.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "winrun.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <map>
#include <mutex>
#include <sched.h>
#include <string>
#include <sys/mman.h>
#include <termios.h>
#include <unistd.h>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

using BOOL = int;
using DWORD = uint32_t;
using HANDLE = void*;

// ---- debugger: there is none (the PEB's BeingDebugged byte, which okay-winrun leaves at zero) ----
BOOL WINAPI IsDebuggerPresent() {
    const uint8_t* peb = static_cast<const uint8_t*>(ProcessBlock());
    return peb && peb[2] ? 1 : 0;
}
BOOL WINAPI CheckRemoteDebuggerPresent(HANDLE process, BOOL* present) {
    if (!present) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    if (IsCurrentProcess(process)) { *present = IsDebuggerPresent(); return 1; }
    if (HandleAs<ProcessObject>(process)) { *present = 0; return 1; }
    SetLastErrorValue(kErrorInvalidHandle);
    return 0;
}
// OutputDebugStringA: with no debugger the text goes nowhere, as on Windows. OKAY_WINRUN_DEBUG_STRINGS=1 prints it on
// stderr instead (a developer's view of what a debugger would see).
void WINAPI OutputDebugStringA(const char* text) {
    static const bool show = [] { const char* v = std::getenv("OKAY_WINRUN_DEBUG_STRINGS"); return v && *v == '1'; }();
    if (show && text) std::fprintf(stderr, "okay-winrun: debug string: %s\n", text);
}
void WINAPI OutputDebugStringW(const char16_t* text) {
    if (text) OutputDebugStringA(Utf16ToUtf8(text).c_str());
}

// ---- console modes: only a terminal is a console; the input mode's echo and line bits drive the terminal ----
constexpr DWORD kEnableLineInput = 0x2, kEnableEchoInput = 0x4;
constexpr DWORD kDefaultInputMode = 0x1F7;  // processed, line, echo, window, mouse, insert, quick edit, extended flags
constexpr DWORD kDefaultOutputMode = 0x3;   // processed output, wrap at end of line

std::mutex gConsoleLock;
std::map<int, DWORD>& ConsoleModes() {
    static std::map<int, DWORD> m;
    return m;
}

BOOL WINAPI GetConsoleMode(HANDLE h, DWORD* mode) {
    const int fd = FdOfHandle(h);
    if (fd < 0 || !isatty(fd) || !mode) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    std::lock_guard<std::mutex> lock(gConsoleLock);
    auto it = ConsoleModes().find(fd);
    *mode = it != ConsoleModes().end() ? it->second : (fd == 0 ? kDefaultInputMode : kDefaultOutputMode);
    return 1;
}
BOOL WINAPI SetConsoleMode(HANDLE h, DWORD mode) {
    const int fd = FdOfHandle(h);
    if (fd < 0 || !isatty(fd)) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    if (fd == 0) {
        termios t;
        if (tcgetattr(fd, &t) == 0) {
            if (mode & kEnableEchoInput) t.c_lflag |= ECHO; else t.c_lflag &= ~static_cast<tcflag_t>(ECHO);
            if (mode & kEnableLineInput) t.c_lflag |= ICANON; else t.c_lflag &= ~static_cast<tcflag_t>(ICANON);
            tcsetattr(fd, TCSANOW, &t);
        }
    }
    std::lock_guard<std::mutex> lock(gConsoleLock);
    ConsoleModes()[fd] = mode;
    return 1;
}

// ---- the Windows folder: C:\windows, the name Wine's prefix uses (it maps to /windows here: there is no such folder) ----
DWORD CopyOut(const std::u16string& text, char16_t* buffer, DWORD size) {
    const DWORD len = static_cast<DWORD>(text.size());
    if (!buffer || size <= len) return len + 1;  // too small: the size needed, with the terminating zero
    std::memcpy(buffer, text.c_str(), (len + 1) * sizeof(char16_t));
    return len;
}
DWORD WINAPI GetWindowsDirectoryW(char16_t* buffer, DWORD size) { return CopyOut(u"C:\\windows", buffer, size); }
DWORD WINAPI GetSystemWindowsDirectoryW(char16_t* buffer, DWORD size) { return CopyOut(u"C:\\windows", buffer, size); }
DWORD WINAPI GetSystemDirectoryW(char16_t* buffer, DWORD size) { return CopyOut(u"C:\\windows\\system32", buffer, size); }

// ---- the standard environment (round 6): every Windows process has USERPROFILE, APPDATA, LOCALAPPDATA, TEMP, TMP,
// SystemRoot, windir, USERNAME, COMPUTERNAME and OS (Microsoft's "Recognized environment variables" page), and programs
// build their settings paths from them (the engine's own_switches.cfg goes in %LOCALAPPDATA%\OkaySpace). Each one the
// Linux environment does not already have is set when okay-winrun starts, from the Linux folders that serve the same
// purpose: the home folder, ~/.config (roaming settings) and ~/.local/share (local data), TMPDIR or /tmp; they reach the
// program as Z: paths. Wine makes its own folders under its prefix instead. ----
struct StandardEnvironment {
    StandardEnvironment() {
        const char* home = std::getenv("HOME");
        const std::string h = (home && *home) ? home : "/tmp";
        auto win = [](const std::string& linux) { return Utf16ToUtf8(WidePathFromLinux(linux).c_str()); };
        const char* tmp = std::getenv("TMPDIR");
        const std::string t = (tmp && *tmp) ? tmp : "/tmp";
        char host[256] = "okay-winrun";
        gethostname(host, sizeof host - 1);
        const char* user = std::getenv("USER");
        const std::pair<const char*, std::string> vars[] = {
            {"USERPROFILE", win(h)}, {"APPDATA", win(h + "/.config")}, {"LOCALAPPDATA", win(h + "/.local/share")},
            {"TEMP", win(t)}, {"TMP", win(t)}, {"SystemRoot", "C:\\windows"}, {"windir", "C:\\windows"},
            {"USERNAME", (user && *user) ? user : "user"}, {"COMPUTERNAME", host}, {"OS", "Windows_NT"},
        };
        for (const auto& v : vars)
            if (!std::getenv(v.first)) setenv(v.first, v.second.c_str(), 0);
    }
} gStandardEnvironment;

// ---- the Windows version (round 6): RtlGetVersion fills RTL_OSVERSIONINFOW (or the EX form, by its size field: 276 or
// 284 bytes) with Windows 10 22H2, 10.0.19045, platform VER_PLATFORM_WIN32_NT (2), no service pack, a workstation
// (VER_NT_WORKSTATION 1). The same version as the frame sizes okay-winrun gives windows. Microsoft's RtlGetVersion
// page: it returns STATUS_SUCCESS and always tells the true version (no compatibility shim). ----
int32_t WINAPI RtlGetVersion(uint8_t* info) {
    if (!info) return static_cast<int32_t>(0xC000000D);  // STATUS_INVALID_PARAMETER
    uint32_t size;
    std::memcpy(&size, info, 4);
    if (size != 276 && size != 284) return static_cast<int32_t>(0xC000000D);
    std::memset(info + 4, 0, size - 4);
    const uint32_t fields[4] = {10, 0, 19045, 2};  // major, minor, build, platform
    std::memcpy(info + 4, fields, sizeof fields);
    if (size == 284) info[282] = 1;  // wProductType (after csd[128], two WORD service-pack numbers and wSuiteMask)
    return 0;
}

// ---- the user's locale name: from LANG / LC_ALL ("de_DE.UTF-8" -> "de-DE"), en-US for the C locale ----
std::string LocaleName() {
    const char* v = std::getenv("LC_ALL");
    if (!v || !*v) v = std::getenv("LANG");
    std::string s = v ? v : "";
    const size_t cut = s.find_first_of(".@");
    if (cut != std::string::npos) s.resize(cut);
    if (s.size() < 2 || s == "C" || s == "POSIX") return "en-US";
    for (char& c : s) if (c == '_') c = '-';
    return s;
}
int WINAPI GetUserDefaultLocaleName(char16_t* buffer, int size) {
    const std::u16string name = Utf8ToUtf16(LocaleName());
    const int need = static_cast<int>(name.size()) + 1;
    if (!buffer || size < need) { SetLastErrorValue(122); return 0; }  // ERROR_INSUFFICIENT_BUFFER
    std::memcpy(buffer, name.c_str(), static_cast<size_t>(need) * sizeof(char16_t));
    return need;
}

// ---- other processes ----
HANDLE WINAPI OpenProcess(DWORD /*access*/, BOOL /*inherit*/, DWORD pid) {
    char path[32];
    std::snprintf(path, sizeof path, "/proc/%u", pid);
    if (pid == 0 || access(path, F_OK) != 0) { SetLastErrorValue(kErrorInvalidParameter); return nullptr; }
    auto p = std::make_shared<ProcessObject>();
    p->pid = static_cast<int>(pid);
    return NewHandle(p);
}

// ---- processor affinity: bit n is processor n (the first 64) ----
uint64_t SystemMask() {
    const long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n >= 64 ? ~0ull : ((1ull << (n > 0 ? n : 1)) - 1);
}
BOOL WINAPI GetProcessAffinityMask(HANDLE process, uint64_t* processMask, uint64_t* systemMask) {
    if (!IsCurrentProcess(process) || !processMask || !systemMask) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    cpu_set_t set;
    CPU_ZERO(&set);
    uint64_t mask = 0;
    if (sched_getaffinity(0, sizeof set, &set) == 0) {
        for (int i = 0; i < 64; ++i)
            if (CPU_ISSET(i, &set)) mask |= 1ull << i;
    }
    *systemMask = SystemMask();
    *processMask = mask ? (mask & *systemMask) : *systemMask;
    return 1;
}
// SetProcessAffinityMask: every thread of the process (each Linux task) gets the mask; it must be a non-empty part of
// the system mask.
BOOL WINAPI SetProcessAffinityMask(HANDLE process, uint64_t mask) {
    if (!IsCurrentProcess(process) || mask == 0 || (mask & ~SystemMask())) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    cpu_set_t set;
    CPU_ZERO(&set);
    for (int i = 0; i < 64; ++i)
        if (mask & (1ull << i)) CPU_SET(i, &set);
    if (DIR* d = opendir("/proc/self/task")) {
        while (dirent* e = readdir(d))
            if (e->d_name[0] != '.') sched_setaffinity(std::atoi(e->d_name), sizeof set, &set);
        closedir(d);
    }
    return 1;
}

// ---- the system clock: kept by the system (adjustment disabled), at Windows' usual 15.625 ms tick; setting it needs
// a privilege an ordinary program does not hold, and okay-winrun never changes the Linux clock ----
BOOL WINAPI GetSystemTimeAdjustment(DWORD* adjustment, DWORD* increment, BOOL* disabled) {
    if (!adjustment || !increment || !disabled) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    *adjustment = 156250;
    *increment = 156250;
    *disabled = 1;
    return 1;
}
BOOL WINAPI SetSystemTime(const void* /*systemTime*/) {
    SetLastErrorValue(1314);  // ERROR_PRIVILEGE_NOT_HELD
    return 0;
}

// ---- locked pages ----
BOOL WINAPI VirtualLock(void* address, uint64_t size) {
    if (mlock(address, size) == 0) return 1;
    SetLastErrorValue(errno == ENOMEM ? 1453 : kErrorInvalidParameter);  // ERROR_WORKING_SET_QUOTA
    return 0;
}
BOOL WINAPI VirtualUnlock(void* address, uint64_t size) {
    if (munlock(address, size) == 0) return 1;
    SetLastErrorValue(158);  // ERROR_NOT_LOCKED
    return 0;
}

// ---- overlapped I/O: okay-winrun's file calls finish before they return, so nothing is ever pending ----
// OVERLAPPED (x64): Internal (the status) 0, InternalHigh (bytes moved) 8, Offset 16, OffsetHigh 20, hEvent 24.
BOOL WINAPI GetOverlappedResult(HANDLE file, const uint8_t* overlapped, DWORD* bytes, BOOL /*wait*/) {
    if (!overlapped || !bytes) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    if (!HandleObject(file) && FdOfHandle(file) < 0) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    uint64_t status = 0, moved = 0;
    std::memcpy(&status, overlapped, 8);
    std::memcpy(&moved, overlapped + 8, 8);
    *bytes = static_cast<DWORD>(moved);
    if (status != 0) { SetLastErrorValue(static_cast<DWORD>(status)); return 0; }
    return 1;
}
BOOL WINAPI CancelIoEx(HANDLE file, void* /*overlapped*/) {
    if (!HandleObject(file) && FdOfHandle(file) < 0) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    SetLastErrorValue(1168);  // ERROR_NOT_FOUND: no request of this handle is pending
    return 0;
}
// ReadDirectoryChangesW: not available. Microsoft documents ERROR_INVALID_FUNCTION for a file system that cannot report
// changes, so a program falls back to looking again itself (the engine's asset folder watch does).
BOOL WINAPI ReadDirectoryChangesW(HANDLE dir, void*, DWORD, BOOL, DWORD, DWORD*, void*, void*) {
    if (!HandleObject(dir)) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    SetLastErrorValue(1);  // ERROR_INVALID_FUNCTION
    return 0;
}

#define X(name) {"kernel32.dll", #name, reinterpret_cast<void*>(&name)}
const Export kSystemExports[] = {
    X(IsDebuggerPresent), X(CheckRemoteDebuggerPresent), X(OutputDebugStringA), X(OutputDebugStringW),
    X(GetConsoleMode), X(SetConsoleMode), X(GetWindowsDirectoryW), X(GetSystemWindowsDirectoryW), X(GetSystemDirectoryW),
    {"ntdll.dll", "RtlGetVersion", reinterpret_cast<void*>(&RtlGetVersion)},
    X(GetUserDefaultLocaleName), X(OpenProcess), X(GetProcessAffinityMask), X(SetProcessAffinityMask),
    X(GetSystemTimeAdjustment), X(SetSystemTime), X(VirtualLock), X(VirtualUnlock), X(GetOverlappedResult),
    X(CancelIoEx), X(ReadDirectoryChangesW),
};
#undef X
const RegisterExports<sizeof(kSystemExports) / sizeof(kSystemExports[0])> gSystemExports(kSystemExports);

}  // namespace
}  // namespace okaywinrun
