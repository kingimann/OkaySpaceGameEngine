// okay-winrun's own kernel32 and msvcrt: other processes (round 6). CreateProcessW / A, GetExitCodeProcess,
// TerminateProcess, GetProcessId, anonymous pipes (CreatePipe, PeekNamedPipe), SetHandleInformation, job objects
// (CreateJobObjectW, AssignProcessToJobObject, SetInformationJobObject's kill-on-close, TerminateJobObject), the
// attribute lists of STARTUPINFOEX (InitializeProcThreadAttributeList, UpdateProcThreadAttribute,
// DeleteProcThreadAttributeList), ReadProcessMemory of this process, and msvcrt's _spawn* / _wspawn*, _cwait and system.
//
// Written from Microsoft's documentation of each function and structure: CreateProcess (how lpApplicationName and
// lpCommandLine name the program, ".exe" added to a name without an extension, the search order: the folder of the
// calling program, the current folder, then PATH; CREATE_UNICODE_ENVIRONMENT; lpCurrentDirectory; STARTUPINFO's
// STARTF_USESTDHANDLES and its x64 layout: hStdInput at offset 80, hStdOutput 88, hStdError 96, dwFlags 60;
// PROCESS_INFORMATION), "Parsing C command-line arguments" (backslashes and quotes, the program name read up to its
// closing quote), GetExitCodeProcess (STILL_ACTIVE 259), JOBOBJECT_EXTENDED_LIMIT_INFORMATION (LimitFlags at offset
// 16, JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE 0x2000), PeekNamedPipe and ERROR_BROKEN_PIPE (109) once the writer has gone,
// and _spawn's modes (_P_WAIT 0 gives the exit code, _P_NOWAIT 1 / _P_NOWAITO 3 a process handle). Linux side:
// fork(2), execve(2), waitpid(2), pipe2(2), close_range(2), process_vm_readv(2). Our own code.
//
// What it does: a program that starts a Windows program (a file that begins with "MZ") gets a new okay-winrun process
// running it (/proc/self/exe), with the arguments the documented parsing gives, its environment block, folder and
// standard handles. Anything else (a Linux program, a .bat file) fails with ERROR_BAD_EXE_FORMAT (193), as a file
// that is not a Windows program does on Windows. Exit codes are Linux's, so only the low 8 bits arrive (a program's
// 0xC0000005 is 5). There is no cmd.exe: system() runs its command with Linux's /bin/sh instead (below).
// CREATE_SUSPENDED (round 7): the new okay-winrun waits before it starts the program until ResumeThread is called on
// the thread handle CreateProcess gave (a byte on a pipe); a child never resumed ends (exit code 1) once its process
// handle is closed, where Windows would keep it suspended.
#include "files.hpp"
#include "handles.hpp"
#include "msvcrt.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "winrun.hpp"

#include <atomic>
#include <cerrno>
#include <climits>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <poll.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

#define WINAPI __attribute__((ms_abi))

extern char** environ;

namespace okaywinrun {
namespace {

using BOOL = int;
using DWORD = uint32_t;
using HANDLE = void*;

constexpr DWORD kStillActive = 259;
constexpr DWORD kErrorFileNotFound = 2, kErrorAccessDenied = 5, kErrorBadExeFormat = 193, kErrorBrokenPipe = 109,
                kErrorInsufficientBuffer = 122;

// A process this one started. The reaper thread waits for it and keeps its exit code.
struct ChildProcess : KernelObject {
    int pid = 0;
    int goFd = -1;               // CREATE_SUSPENDED: the pipe end whose byte lets the child start
    ~ChildProcess() override {
        if (goFd >= 0) close(goFd);
    }
    bool done = false;           // under WaitLock
    DWORD exitCode = kStillActive;
    std::atomic<bool> terminated{false};
    DWORD terminateCode = 1;     // what TerminateProcess asked for
    bool Signalled() const override { return done; }
};

std::mutex& ChildrenLock() {
    static std::mutex m;
    return m;
}
std::map<int, std::weak_ptr<ChildProcess>>& Children() {
    static std::map<int, std::weak_ptr<ChildProcess>> c;
    return c;
}

// The thread handle of a started process: waits end with the process; ResumeThread starts a suspended one.
struct ChildThread : ResumableObject {
    std::shared_ptr<ChildProcess> child;
    uint32_t suspendCount = 0;
    bool Signalled() const override { return child->done; }
    uint32_t ResumeOnce() override {
        std::lock_guard<std::mutex> lock(WaitLock());
        const uint32_t before = suspendCount;
        if (suspendCount > 0 && --suspendCount == 0 && child->goFd >= 0) {
            const char go = 1;
            ssize_t r;
            do r = write(child->goFd, &go, 1); while (r < 0 && errno == EINTR);
            close(child->goFd);
            child->goFd = -1;
        }
        return before;
    }
};

void Reap(std::shared_ptr<ChildProcess> child) {
    int status = 0;
    while (waitpid(child->pid, &status, 0) < 0 && errno == EINTR) {}
    {
        std::lock_guard<std::mutex> lock(WaitLock());
        if (child->terminated.load()) child->exitCode = child->terminateCode;
        else if (WIFEXITED(status)) child->exitCode = static_cast<DWORD>(WEXITSTATUS(status));
        else child->exitCode = 128u + static_cast<DWORD>(WTERMSIG(status));
        child->done = true;
    }
    NotifyWaiters();
}

// ---- the command line (Microsoft's "Parsing C command-line arguments") ----
std::vector<std::string> ParseCommandLine(const std::u16string& line) {
    std::vector<std::string> args;
    size_t i = 0;
    const size_t n = line.size();
    auto space = [](char16_t c) { return c == u' ' || c == u'\t'; };
    // The program name: up to the closing quote when it starts with one, else up to white space; no escapes.
    std::u16string first;
    if (i < n && line[i] == u'"') {
        ++i;
        while (i < n && line[i] != u'"') first += line[i++];
        if (i < n) ++i;
    } else {
        while (i < n && !space(line[i])) first += line[i++];
    }
    args.push_back(Utf16ToUtf8(first.c_str()));
    for (;;) {
        while (i < n && space(line[i])) ++i;
        if (i >= n) break;
        std::u16string arg;
        bool quoted = false;
        while (i < n && (quoted || !space(line[i]))) {
            if (line[i] == u'\\') {
                size_t slashes = 0;
                while (i < n && line[i] == u'\\') { ++slashes; ++i; }
                if (i < n && line[i] == u'"') {
                    arg.append(slashes / 2, u'\\');
                    if (slashes % 2) { arg += u'"'; ++i; }  // an escaped quote
                } else {
                    arg.append(slashes, u'\\');  // backslashes not before a quote are themselves
                }
            } else if (line[i] == u'"') {
                if (quoted && i + 1 < n && line[i + 1] == u'"') { arg += u'"'; i += 2; }  // "" inside quotes: a quote
                else { quoted = !quoted; ++i; }
            } else {
                arg += line[i++];
            }
        }
        args.push_back(Utf16ToUtf8(arg.c_str()));
    }
    return args;
}

bool IsFile(const std::string& p) {
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

// The Linux path of the program a Windows name means: as given when it names a folder, else the calling program's
// folder, the current folder, then PATH; ".exe" is added when the last part has no extension.
std::string FindProgram(const std::string& name, bool search) {
    std::string base = name;
    const size_t slash = base.find_last_of("\\/");
    const std::string last = slash == std::string::npos ? base : base.substr(slash + 1);
    if (last.find('.') == std::string::npos) base += ".exe";
    const std::string linux = LinuxPathFromAnsi(base.c_str());
    if (!search || slash != std::string::npos || (base.size() > 1 && base[1] == ':')) return IsFile(linux) ? linux : "";
    std::vector<std::string> dirs;
    if (!ProgramArguments().empty()) {
        char* full = realpath(ProgramArguments()[0].c_str(), nullptr);
        if (full) {
            std::string d = full;
            std::free(full);
            const size_t cut = d.find_last_of('/');
            if (cut != std::string::npos) dirs.push_back(d.substr(0, cut));
        }
    }
    dirs.push_back(".");
    if (const char* path = std::getenv("PATH")) {
        std::string all = path;
        const char sep = all.find(';') != std::string::npos ? ';' : ':';
        size_t start = 0;
        while (start <= all.size()) {
            const size_t end = all.find(sep, start);
            const std::string part = all.substr(start, end == std::string::npos ? std::string::npos : end - start);
            if (!part.empty()) dirs.push_back(LinuxPathFromAnsi(part.c_str()));
            if (end == std::string::npos) break;
            start = end + 1;
        }
    }
    for (const std::string& d : dirs) {
        const std::string p = d + "/" + linux;
        if (IsFile(p)) return p;
    }
    return "";
}

bool IsWindowsProgram(const std::string& path) {
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    char mz[2] = {0, 0};
    const bool ok = read(fd, mz, 2) == 2 && mz[0] == 'M' && mz[1] == 'Z';
    close(fd);
    return ok;
}

std::string SelfPath() {
    char buf[PATH_MAX];
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0) return "";
    buf[n] = 0;
    return buf;
}

// Starts `exe` (a Linux path to a Windows program) under a new okay-winrun with `args` (args[0] the program name).
// stdio: three descriptors for the child (-1: keep this process's). Returns the child, or null with the last error set.
std::shared_ptr<ChildProcess> Start(const std::string& exe, const std::vector<std::string>& args,
                                    const std::vector<std::string>* env, const std::string& cwd, const int stdio[3],
                                    bool suspended = false) {
    if (!IsWindowsProgram(exe)) { SetLastErrorValue(kErrorBadExeFormat); return nullptr; }
    const std::string self = SelfPath();
    if (self.empty()) { SetLastErrorValue(kErrorFileNotFound); return nullptr; }
    // Everything the child needs is made before fork: after it, only calls that are safe between fork and exec.
    std::vector<std::string> argStore;
    argStore.push_back(self);
    argStore.push_back(exe);
    for (size_t i = 1; i < args.size(); ++i) argStore.push_back(args[i]);
    std::vector<char*> argv;
    for (std::string& s : argStore) argv.push_back(&s[0]);
    argv.push_back(nullptr);
    std::vector<std::string> envStore;
    std::vector<char*> envp;
    if (env) {
        envStore = *env;
        for (std::string& s : envStore) envp.push_back(&s[0]);
    } else {
        for (char** e = environ; e && *e; ++e) envp.push_back(*e);
    }
    envp.push_back(nullptr);
    int go[2] = {-1, -1};
    if (suspended && pipe2(go, O_CLOEXEC) != 0) { SetLastErrorValue(8); return nullptr; }
    const pid_t pid = fork();
    if (pid < 0) {
        if (suspended) { close(go[0]); close(go[1]); }
        SetLastErrorValue(8);  // ERROR_NOT_ENOUGH_MEMORY
        return nullptr;
    }
    if (pid == 0) {
        if (suspended) {  // CREATE_SUSPENDED: wait for ResumeThread's byte; the parent gone without it: end
            close(go[1]);
            char c = 0;
            ssize_t r;
            do r = read(go[0], &c, 1); while (r < 0 && errno == EINTR);
            if (r != 1) _exit(1);
        }
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, nullptr);
        for (int i = 0; i < 3; ++i)
            if (stdio[i] >= 0 && stdio[i] != i) dup2(stdio[i], i);
        // Only the standard handles go to the child (handle inheritance beyond them is not carried over).
        syscall(SYS_close_range, 3u, ~0u, 0u);
        if (cwd.empty() || chdir(cwd.c_str()) == 0) execve(argv[0], argv.data(), envp.data());
        _exit(127);  // the folder or okay-winrun itself could not be used: the child ends as a missing program would
    }
    auto child = std::make_shared<ChildProcess>();
    child->pid = pid;
    if (suspended) {
        close(go[0]);
        child->goFd = go[1];
    }
    {
        std::lock_guard<std::mutex> lock(ChildrenLock());
        Children()[pid] = child;
    }
    std::thread(Reap, child).detach();
    return child;
}

std::vector<std::string> EnvironmentBlock(const void* block, bool wide) {
    std::vector<std::string> out;
    if (wide) {
        for (const char16_t* p = static_cast<const char16_t*>(block); *p;) {
            std::u16string s(p);
            p += s.size() + 1;
            if (!s.empty() && s[0] != u'=') out.push_back(Utf16ToUtf8(s.c_str()));  // "=C:=C:\..." entries are drive folders
        }
    } else {
        for (const char* p = static_cast<const char*>(block); *p;) {
            std::string s(p);
            p += s.size() + 1;
            if (!s.empty() && s[0] != '=') out.push_back(s);
        }
    }
    return out;
}

BOOL CreateProcessCommon(const std::string* appName, const std::u16string& commandLine, DWORD flags, const void* envBlock,
                         const std::string* cwd, const uint8_t* startup, uint8_t* info) {
    std::vector<std::string> args = ParseCommandLine(commandLine);
    std::string exe;
    if (appName) {
        exe = LinuxPathFromAnsi(appName->c_str());  // no search and no ".exe" added, as documented
        if (!IsFile(exe)) exe.clear();
    } else if (!args.empty() && !args[0].empty()) {
        exe = FindProgram(args[0], true);
    }
    if (exe.empty()) { SetLastErrorValue(kErrorFileNotFound); return 0; }
    std::vector<std::string> env;
    if (envBlock) env = EnvironmentBlock(envBlock, (flags & 0x400) != 0);  // CREATE_UNICODE_ENVIRONMENT
    int stdio[3] = {-1, -1, -1};
    int devNull = -1;
    if (startup) {
        DWORD stFlags;
        std::memcpy(&stFlags, startup + 60, 4);
        if (stFlags & 0x100) {  // STARTF_USESTDHANDLES
            for (int i = 0; i < 3; ++i) {
                HANDLE h;
                std::memcpy(&h, startup + 80 + 8 * i, 8);
                int fd = FdOfHandle(h);
                if (fd < 0) {
                    if (devNull < 0) devNull = open("/dev/null", O_RDWR | O_CLOEXEC);
                    fd = devNull;
                }
                stdio[i] = fd;
            }
        }
    }
    const bool suspended = (flags & 0x4) != 0;  // CREATE_SUSPENDED
    auto child = Start(exe, args, envBlock ? &env : nullptr, cwd ? *cwd : std::string(), stdio, suspended);
    if (devNull >= 0) close(devNull);
    if (!child) return 0;
    auto thread = std::make_shared<ChildThread>();
    thread->child = child;
    thread->suspendCount = suspended ? 1 : 0;
    if (info) {  // PROCESS_INFORMATION: hProcess, hThread, dwProcessId, dwThreadId
        HANDLE hp = NewHandle(child), ht = NewHandle(thread);
        const DWORD id = static_cast<DWORD>(child->pid);
        std::memcpy(info, &hp, 8);
        std::memcpy(info + 8, &ht, 8);
        std::memcpy(info + 16, &id, 4);
        std::memcpy(info + 20, &id, 4);
    }
    return 1;
}

BOOL WINAPI CreateProcessW(const char16_t* app, char16_t* cmd, void*, void*, BOOL, DWORD flags, void* env,
                           const char16_t* cwd, const uint8_t* startup, uint8_t* info) {
    std::string appUtf8, cwdLinux;
    if (app) appUtf8 = Utf16ToUtf8(app);
    if (cwd) cwdLinux = LinuxPathFromWide(cwd);
    std::u16string line = cmd ? std::u16string(cmd) : std::u16string();
    if (line.empty() && app) line = u"\"" + std::u16string(app) + u"\"";
    return CreateProcessCommon(app ? &appUtf8 : nullptr, line, flags, env, cwd ? &cwdLinux : nullptr, startup, info);
}
BOOL WINAPI CreateProcessA(const char* app, char* cmd, void*, void*, BOOL, DWORD flags, void* env, const char* cwd,
                           const uint8_t* startup, uint8_t* info) {
    std::string appUtf8, cwdLinux;
    if (app) appUtf8 = app;
    if (cwd) cwdLinux = LinuxPathFromAnsi(cwd);
    std::u16string line = cmd ? Utf8ToUtf16(cmd) : std::u16string();
    if (line.empty() && app) line = u"\"" + Utf8ToUtf16(app) + u"\"";
    return CreateProcessCommon(app ? &appUtf8 : nullptr, line, flags & ~0x400u, env, cwd ? &cwdLinux : nullptr, startup, info);
}

BOOL WINAPI GetExitCodeProcess(HANDLE h, DWORD* code) {
    if (!code) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    if (IsCurrentProcess(h)) { *code = kStillActive; return 1; }
    if (auto c = HandleAs<ChildProcess>(h)) {
        std::lock_guard<std::mutex> lock(WaitLock());
        *code = c->done ? c->exitCode : kStillActive;
        return 1;
    }
    if (auto p = HandleAs<ProcessObject>(h)) {  // OpenProcess of a process we did not start: no exit code to read
        *code = p->Signalled() ? 0 : kStillActive;
        return 1;
    }
    SetLastErrorValue(kErrorInvalidHandle);
    return 0;
}

BOOL WINAPI TerminateProcess(HANDLE h, DWORD code) {
    if (IsCurrentProcess(h)) crt::ExitProcessWith(static_cast<int>(code));
    if (auto c = HandleAs<ChildProcess>(h)) {
        {
            std::lock_guard<std::mutex> lock(WaitLock());
            if (c->done) { SetLastErrorValue(kErrorAccessDenied); return 0; }  // as Windows answers for an ended process
            c->terminateCode = code;
            c->terminated.store(true);
        }
        kill(c->pid, SIGKILL);
        return 1;
    }
    if (auto p = HandleAs<ProcessObject>(h)) return kill(p->pid, SIGKILL) == 0 ? 1 : (SetLastErrorValue(kErrorAccessDenied), 0);
    SetLastErrorValue(kErrorInvalidHandle);
    return 0;
}

DWORD WINAPI GetProcessId(HANDLE h) {
    if (h == CurrentProcessPseudoHandle()) return static_cast<DWORD>(getpid());
    if (auto c = HandleAs<ChildProcess>(h)) return static_cast<DWORD>(c->pid);
    if (auto p = HandleAs<ProcessObject>(h)) return static_cast<DWORD>(p->pid);
    SetLastErrorValue(kErrorInvalidHandle);
    return 0;
}

// ---- anonymous pipes ----
BOOL WINAPI CreatePipe(HANDLE* readEnd, HANDLE* writeEnd, void* /*security*/, DWORD /*size*/) {
    if (!readEnd || !writeEnd) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0) { SetLastErrorValue(kErrorAccessDenied); return 0; }
    *readEnd = NewFileHandle(fds[0], true);
    *writeEnd = NewFileHandle(fds[1], true);
    return 1;
}

// PeekNamedPipe: how many bytes wait (FIONREAD), and up to `size` of them copied into `buffer` without taking them from
// the pipe (Linux's tee(2) duplicates a pipe's bytes into a second pipe, which is then read). The writer gone and
// nothing left: ERROR_BROKEN_PIPE, as documented. lpBytesLeftThisMessage is 0 (a byte pipe has no messages).
BOOL WINAPI PeekNamedPipe(HANDLE h, void* buffer, DWORD size, DWORD* bytesRead, DWORD* available, DWORD* left) {
    const int fd = FdOfHandle(h);
    if (fd < 0) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    int n = 0;
    if (ioctl(fd, FIONREAD, &n) != 0) n = 0;
    if (n == 0) {
        pollfd p{fd, POLLIN, 0};
        if (poll(&p, 1, 0) == 1 && (p.revents & POLLHUP)) { SetLastErrorValue(kErrorBrokenPipe); return 0; }
    }
    DWORD copied = 0;
    if (buffer && size > 0 && n > 0) {
        int tmp[2];
        if (pipe2(tmp, O_CLOEXEC | O_NONBLOCK) == 0) {
            const size_t want = static_cast<size_t>(n) < size ? static_cast<size_t>(n) : size;
            const ssize_t t = tee(fd, tmp[1], want, SPLICE_F_NONBLOCK);
            if (t > 0) {
                const ssize_t r = read(tmp[0], buffer, static_cast<size_t>(t));
                if (r > 0) copied = static_cast<DWORD>(r);
            }
            close(tmp[0]);
            close(tmp[1]);
        }
    }
    if (bytesRead) *bytesRead = copied;
    if (available) *available = static_cast<DWORD>(n);
    if (left) *left = 0;
    return 1;
}

// SetHandleInformation: HANDLE_FLAG_INHERIT / PROTECT_FROM_CLOSE are accepted and not kept (only the standard handles
// reach a child here, whatever the flag).
BOOL WINAPI SetHandleInformation(HANDLE h, DWORD /*mask*/, DWORD /*flags*/) {
    if (!HandleObject(h) && FdOfHandle(h) < 0) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    return 1;
}

// ---- job objects ----
struct JobObject : KernelObject {
    std::vector<std::weak_ptr<ChildProcess>> members;  // under WaitLock
    bool killOnClose = false;
    void KillAll(DWORD code) {
        std::vector<std::shared_ptr<ChildProcess>> live;
        {
            std::lock_guard<std::mutex> lock(WaitLock());
            for (auto& w : members)
                if (auto c = w.lock())
                    if (!c->done) { c->terminateCode = code; c->terminated.store(true); live.push_back(c); }
        }
        for (auto& c : live) kill(c->pid, SIGKILL);
    }
    ~JobObject() override {
        if (killOnClose) KillAll(1);
    }
};
HANDLE WINAPI CreateJobObjectW(void* /*security*/, const char16_t* /*name*/) { return NewHandle(std::make_shared<JobObject>()); }
HANDLE WINAPI CreateJobObjectA(void* /*security*/, const char* /*name*/) { return NewHandle(std::make_shared<JobObject>()); }
BOOL WINAPI AssignProcessToJobObject(HANDLE job, HANDLE process) {
    auto j = HandleAs<JobObject>(job);
    auto c = HandleAs<ChildProcess>(process);
    if (!j) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    if (!c) { SetLastErrorValue(kErrorAccessDenied); return 0; }  // only our own children can be put in a job here
    std::lock_guard<std::mutex> lock(WaitLock());
    j->members.push_back(c);
    return 1;
}
BOOL WINAPI SetInformationJobObject(HANDLE job, int infoClass, const void* info, DWORD size) {
    auto j = HandleAs<JobObject>(job);
    if (!j) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    // JobObjectBasicLimitInformation (2) and JobObjectExtendedLimitInformation (9) start with the basic limits, whose
    // LimitFlags is at offset 16; only JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE (0x2000) has an effect here.
    if ((infoClass == 2 || infoClass == 9) && info && size >= 20) {
        DWORD limits;
        std::memcpy(&limits, static_cast<const uint8_t*>(info) + 16, 4);
        j->killOnClose = (limits & 0x2000) != 0;
    }
    return 1;
}
BOOL WINAPI TerminateJobObject(HANDLE job, DWORD code) {
    auto j = HandleAs<JobObject>(job);
    if (!j) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    j->KillAll(code);
    return 1;
}

// ---- STARTUPINFOEX attribute lists: the size is asked first (ERROR_INSUFFICIENT_BUFFER), then the list is made. The
// attributes (a handle list, a parent process, ...) are accepted and have no effect here. ----
constexpr size_t kAttributeListBytes = 64;
BOOL WINAPI InitializeProcThreadAttributeList(void* list, DWORD /*count*/, DWORD flags, size_t* size) {
    if (!size || flags) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    if (!list || *size < kAttributeListBytes) {
        *size = kAttributeListBytes;
        SetLastErrorValue(kErrorInsufficientBuffer);
        return 0;
    }
    std::memset(list, 0, kAttributeListBytes);
    return 1;
}
BOOL WINAPI UpdateProcThreadAttribute(void* list, DWORD, uintptr_t, void*, size_t, void*, size_t*) {
    if (!list) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    return 1;
}
void WINAPI DeleteProcThreadAttributeList(void*) {}

// ReadProcessMemory of this process: a read that faults fails (ERROR_PARTIAL_COPY 299) instead of crashing, which is
// what a crash handler wants it for. Another process: ERROR_ACCESS_DENIED.
BOOL WINAPI ReadProcessMemory(HANDLE h, const void* address, void* buffer, size_t size, size_t* read) {
    if (read) *read = 0;
    if (!IsCurrentProcess(h)) { SetLastErrorValue(kErrorAccessDenied); return 0; }
    iovec local{buffer, size}, remote{const_cast<void*>(address), size};
    const ssize_t n = process_vm_readv(getpid(), &local, 1, &remote, 1, 0);
    if (n < 0) { SetLastErrorValue(299); return 0; }
    if (read) *read = static_cast<size_t>(n);
    if (static_cast<size_t>(n) != size) { SetLastErrorValue(299); return 0; }
    return 1;
}

// ---- msvcrt: _spawn*, _cwait, system ----
// The C runtime's process handles are the same handles; _P_WAIT (0) waits and gives the exit code, _P_NOWAIT (1) and
// _P_NOWAITO (3) give the handle, _P_OVERLAY (2) runs the program and ends this one with its code (Linux has no way to
// replace a Windows program's process image while keeping the process, so it waits first).
intptr_t SpawnArgs(int mode, const std::string& program, bool search, std::vector<std::string> args,
                   const std::vector<std::string>* env) {
    const std::string exe = FindProgram(program, search);
    if (exe.empty()) { crt::Errno() = 2; return -1; }  // ENOENT
    const int stdio[3] = {-1, -1, -1};
    if (args.empty()) args.push_back(program);
    auto child = Start(exe, args, env, std::string(), stdio);
    if (!child) { crt::Errno() = 8; return -1; }  // ENOEXEC
    if (mode == 1 || mode == 3) return reinterpret_cast<intptr_t>(NewHandle(child));
    std::vector<std::shared_ptr<KernelObject>> one{child};
    WaitOn(one, false, kInfinite);
    if (mode == 2) crt::ExitProcessWith(static_cast<int>(child->exitCode));
    return static_cast<intptr_t>(child->exitCode);
}
std::vector<std::string> NarrowList(const char* const* list) {
    std::vector<std::string> out;
    for (; list && *list; ++list) out.push_back(*list);
    return out;
}
std::vector<std::string> WideList(const char16_t* const* list) {
    std::vector<std::string> out;
    for (; list && *list; ++list) out.push_back(Utf16ToUtf8(*list));
    return out;
}
intptr_t MSABI SpawnV(int mode, const char* path, const char* const* argv) {
    return path ? SpawnArgs(mode, path, false, NarrowList(argv), nullptr) : (crt::Errno() = crt::kEINVAL, -1);
}
intptr_t MSABI SpawnVP(int mode, const char* path, const char* const* argv) {
    return path ? SpawnArgs(mode, path, true, NarrowList(argv), nullptr) : (crt::Errno() = crt::kEINVAL, -1);
}
intptr_t MSABI SpawnVE(int mode, const char* path, const char* const* argv, const char* const* envp) {
    if (!path) { crt::Errno() = crt::kEINVAL; return -1; }
    const std::vector<std::string> env = NarrowList(envp);
    return SpawnArgs(mode, path, false, NarrowList(argv), envp ? &env : nullptr);
}
intptr_t MSABI SpawnVPE(int mode, const char* path, const char* const* argv, const char* const* envp) {
    if (!path) { crt::Errno() = crt::kEINVAL; return -1; }
    const std::vector<std::string> env = NarrowList(envp);
    return SpawnArgs(mode, path, true, NarrowList(argv), envp ? &env : nullptr);
}
intptr_t MSABI WSpawnV(int mode, const char16_t* path, const char16_t* const* argv) {
    return path ? SpawnArgs(mode, Utf16ToUtf8(path), false, WideList(argv), nullptr) : (crt::Errno() = crt::kEINVAL, -1);
}
intptr_t MSABI WSpawnVP(int mode, const char16_t* path, const char16_t* const* argv) {
    return path ? SpawnArgs(mode, Utf16ToUtf8(path), true, WideList(argv), nullptr) : (crt::Errno() = crt::kEINVAL, -1);
}
// The list forms (_spawnl, _spawnlp): the arguments follow the path, one 8-byte slot each, up to a null.
intptr_t SpawnList(int mode, const char* path, bool search, const char* args) {
    std::vector<std::string> list;
    for (;;) {
        const char* a;
        std::memcpy(&a, args, 8);
        args += 8;
        if (!a) break;
        list.push_back(a);
    }
    return path ? SpawnArgs(mode, path, search, list, nullptr) : (crt::Errno() = crt::kEINVAL, -1);
}
intptr_t MSABI SpawnL(int mode, const char* path, ...) {
    __builtin_ms_va_list ap;
    __builtin_ms_va_start(ap, path);
    const intptr_t r = SpawnList(mode, path, false, ap);
    __builtin_ms_va_end(ap);
    return r;
}
intptr_t MSABI SpawnLP(int mode, const char* path, ...) {
    __builtin_ms_va_list ap;
    __builtin_ms_va_start(ap, path);
    const intptr_t r = SpawnList(mode, path, true, ap);
    __builtin_ms_va_end(ap);
    return r;
}
// _cwait: waits for a process handle from _spawn and gives its exit code in *status; returns the handle.
intptr_t MSABI CWait(int* status, intptr_t handle, int /*action*/) {
    auto c = HandleAs<ChildProcess>(reinterpret_cast<void*>(handle));
    if (!c) { crt::Errno() = 10; return -1; }  // ECHILD
    std::vector<std::shared_ptr<KernelObject>> one{c};
    WaitOn(one, false, kInfinite);
    if (status) *status = static_cast<int>(c->exitCode);
    return handle;
}
// system: there is no cmd.exe here, so Linux's /bin/sh stands in as the command interpreter: a command runs as
// `/bin/sh -c command` in this process's folder with its standard handles and environment, and system gives back its
// exit code (simple commands such as "exit 3" or running a program mean the same to both; cmd.exe's own commands and
// quoting do not). system(NULL) is non-zero: an interpreter is there. The C runtime's streams are written out first.
int RunShell(const std::string& command) {
    crt::FlushAllStreams();
    const pid_t pid = fork();
    if (pid < 0) { crt::Errno() = 12; return -1; }  // ENOMEM
    if (pid == 0) {
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, nullptr);
        syscall(SYS_close_range, 3u, ~0u, 0u);
        execl("/bin/sh", "sh", "-c", command.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}
int MSABI System(const char* command) { return command ? RunShell(command) : 1; }
int MSABI WSystem(const char16_t* command) { return command ? RunShell(Utf16ToUtf8(command)) : 1; }

#define K(name) {"kernel32.dll", #name, reinterpret_cast<void*>(&name)}
#define C(name, fn) {"msvcrt.dll", name, reinterpret_cast<void*>(&fn)}
const Export kProcessExports[] = {
    K(CreateProcessW), K(CreateProcessA), K(GetExitCodeProcess), K(TerminateProcess), K(GetProcessId), K(CreatePipe),
    K(PeekNamedPipe), K(SetHandleInformation), K(CreateJobObjectW), K(CreateJobObjectA), K(AssignProcessToJobObject),
    K(SetInformationJobObject), K(TerminateJobObject), K(InitializeProcThreadAttributeList),
    K(UpdateProcThreadAttribute), K(DeleteProcThreadAttributeList), K(ReadProcessMemory),
    C("_spawnv", SpawnV), C("_spawnvp", SpawnVP), C("_spawnve", SpawnVE), C("_spawnvpe", SpawnVPE),
    C("_spawnl", SpawnL), C("_spawnlp", SpawnLP), C("_wspawnv", WSpawnV), C("_wspawnvp", WSpawnVP),
    C("_cwait", CWait), C("system", System), C("_wsystem", WSystem),
};
#undef K
#undef C
const RegisterExports<sizeof(kProcessExports) / sizeof(kProcessExports[0])> gProcessExports(kProcessExports);

}  // namespace
}  // namespace okaywinrun
