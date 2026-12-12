// The targets and the system call table (Target.hpp). The numbers are the Linux kernel's documented system call ABI:
// x86-64 from its syscall_64.tbl, arm64 from the generic table asm-generic/unistd.h that arm64 uses. Our own code.
#include "Target.hpp"

namespace okayscript {
namespace native {

const char* TargetName(Target t) {
    switch (t) {
    case Target::LinuxArm64: return "linux-arm64";
    case Target::WindowsX64: return "windows-x64";
    case Target::Wasm32: return "wasm32";
    default: return "linux-x64";
    }
}

const char* TargetOs(Target t) {
    if (t == Target::WindowsX64) return "windows";
    if (t == Target::Wasm32) return "web";
    return "linux";
}

const char* TargetArch(Target t) {
    if (t == Target::LinuxArm64) return "arm64";
    if (t == Target::Wasm32) return "wasm32";
    return "x64";
}

bool ParseTarget(const std::string& name, Target& t) {
    for (Target c : {Target::LinuxX64, Target::LinuxArm64, Target::WindowsX64, Target::Wasm32})
        if (name == TargetName(c)) {
            t = c;
            return true;
        }
    return false;
}

std::string TargetNames() { return "linux-x64, linux-arm64, windows-x64, wasm32"; }

const std::vector<OsCall>& OsCalls() {
    static const std::vector<OsCall> calls = {
        {"READ", 0, 63, "__okay_os_read", 3, nullptr},
        {"WRITE", 1, 64, "__okay_os_write", 3, nullptr},
        {"OPEN", 2, -1, nullptr, 3, "arm64 has only openat"},
        {"CLOSE", 3, 57, nullptr, 1, nullptr},
        // openat(dirfd, path, flags, mode): okay.os.layer's Linux file opens files and folders with it (AT_FDCWD -100
        // for a path from the current folder); x86-64 257, arm64 56. Windows: CreateFileW in okay/os/windows.okay.
        {"OPENAT", 257, 56, nullptr, 4, nullptr},
        {"WRITEV", 20, 66, "__okay_os_writev", 3, nullptr},
        {"GETPID", 39, 172, "__okay_os_getpid", 0, nullptr},
        {"EXIT", 60, 93, "__okay_os_exit", 1, nullptr},
        {"EXIT_GROUP", 231, 94, "__okay_os_exit", 1, nullptr},
        // the heap's pages (okay.mem): mmap(addr, length, prot, flags, fd, offset) and munmap(addr, length)
        {"MMAP", 9, 222, "__okay_os_mmap", 6, nullptr},
        {"MUNMAP", 11, 215, "__okay_os_munmap", 2, nullptr},
        // threads (okay.sync, okay.thread; design note 30): futex(addr, op, value, timeout, addr2, value3),
        // sched_yield(), mprotect(addr, length, prot) for a thread stack's guard page. On windows-x64 these come with
        // the thread part of the OS layer (WindowsOs.cpp): futex with slim reader/writer locks and condition variables.
        {"FUTEX", 202, 98, "__okay_os_futex", 6, nullptr},
        {"SCHED_YIELD", 24, 124, "__okay_os_yield", 0, nullptr},
        {"MPROTECT", 10, 226, "__okay_os_mprotect", 3, nullptr},
        // okay.os.layer's Linux file (okayscript/okay/os/linux.okay, design note 28): files, folders, clocks, processes.
        // Windows does these through kernel32 in the layer's Windows file (okay/os/windows.okay), so they have no
        // Windows function here. Calls arm64 lacks are not used: fork (clone with SIGCHLD does it on both), dup2
        // (dup3), renameat (renameat2), stat/newfstatat (statx: one layout on every architecture).
        {"GETDENTS64", 217, 61, nullptr, 3, nullptr},
        {"STATX", 332, 291, nullptr, 5, nullptr},
        {"MKDIRAT", 258, 34, nullptr, 3, nullptr},
        {"UNLINKAT", 263, 35, nullptr, 3, nullptr},
        {"RENAMEAT2", 316, 276, nullptr, 5, nullptr},
        {"GETCWD", 79, 17, nullptr, 2, nullptr},
        // clock_gettime(clock, ts); on windows-x64 CLOCK_MONOTONIC only, with the thread part of the OS layer
        // (QueryPerformanceCounter, WindowsOs.cpp): okay.sync's timed waits measure the time left with it.
        {"CLOCK_GETTIME", 228, 113, "__okay_os_clock_gettime", 2, nullptr},
        {"NANOSLEEP", 35, 101, nullptr, 2, nullptr},
        {"SCHED_GETAFFINITY", 204, 123, nullptr, 3, nullptr},
        {"PIPE2", 293, 59, nullptr, 2, nullptr},
        {"DUP3", 292, 24, nullptr, 3, nullptr},
        {"CLONE", 56, 220, nullptr, 5, nullptr},
        {"EXECVE", 59, 221, nullptr, 3, nullptr},
        {"WAIT4", 61, 260, nullptr, 4, nullptr},
        // okay.fs File.Seek/ReadAt/WriteAt and a started program's working folder (2026-12-05): lseek(fd, offset,
        // whence), pread64 and pwrite64(fd, buffer, count, offset), chdir(path) in the started copy before execve.
        {"LSEEK", 8, 62, nullptr, 3, nullptr},
        {"PREAD64", 17, 67, nullptr, 4, nullptr},
        {"PWRITE64", 18, 68, nullptr, 4, nullptr},
        {"CHDIR", 80, 49, nullptr, 1, nullptr},
        // okay.fs File.Truncate and File.Sync (2026-12-09): ftruncate(fd, length) and fsync(fd). Windows:
        // SetFileInformationByHandle (FileEndOfFileInfo) and FlushFileBuffers in okay/os/windows.okay.
        {"FTRUNCATE", 77, 46, nullptr, 2, nullptr},
        {"FSYNC", 74, 82, nullptr, 1, nullptr},
        // the stack overflow handler of okay.core (Linux only; Windows has no such calls here): rt_sigaction(sig, act,
        // old, 8), sigaltstack(new, old), kill(pid, sig)
        {"RT_SIGACTION", 13, 134, nullptr, 4, nullptr},
        {"SIGALTSTACK", 131, 132, nullptr, 2, nullptr},
        {"KILL", 62, 129, nullptr, 2, nullptr},
        // okay.os signal watching (2026-12-12; Linux only, the Windows file says it is not supported there):
        // rt_sigprocmask(how, set, old, 8) blocks the watched signals, signalfd4(-1, set, 8, flags) reads them as data
        // (rt_sigprocmask(2), signalfd(2); x86-64 14 and 289, arm64 135 and 74)
        {"RT_SIGPROCMASK", 14, 135, nullptr, 4, nullptr},
        {"SIGNALFD4", 289, 74, nullptr, 4, nullptr},
        // okay.process (design note 73.7): a descriptor that is readable when a child has ended, and a signal through it
        // (Linux 5.3 and 5.1; both numbers are the same on x86-64 and arm64, the generic table's newer calls)
        {"PIDFD_OPEN", 434, 434, nullptr, 2, nullptr},
        {"PIDFD_SEND_SIGNAL", 424, 424, nullptr, 4, nullptr},
        // okay.net.layer's Linux file (okayscript/okay/net/linux.okay, stage 14): sockets, waiting for one (ppoll; arm64
        // has no poll), the non-blocking flag (fcntl), and the poller (epoll_create1, epoll_ctl, epoll_pwait: arm64 has
        // no epoll_wait; eventfd2 to wake it). Windows does these through ws2_32 in okay/net/windows.okay.
        {"SOCKET", 41, 198, nullptr, 3, nullptr},
        {"CONNECT", 42, 203, nullptr, 3, nullptr},
        {"ACCEPT4", 288, 242, nullptr, 4, nullptr},
        {"SENDTO", 44, 206, nullptr, 6, nullptr},
        {"RECVFROM", 45, 207, nullptr, 6, nullptr},
        {"SHUTDOWN", 48, 210, nullptr, 2, nullptr},
        {"BIND", 49, 200, nullptr, 3, nullptr},
        {"LISTEN", 50, 201, nullptr, 2, nullptr},
        {"GETSOCKNAME", 51, 204, nullptr, 3, nullptr},
        {"GETPEERNAME", 52, 205, nullptr, 3, nullptr},
        {"SETSOCKOPT", 54, 208, nullptr, 5, nullptr},
        {"GETSOCKOPT", 55, 209, nullptr, 5, nullptr},
        {"FCNTL", 72, 25, nullptr, 3, nullptr},
        {"PPOLL", 271, 73, nullptr, 5, nullptr},
        {"EPOLL_CREATE1", 291, 20, nullptr, 1, nullptr},
        {"EPOLL_CTL", 233, 21, nullptr, 4, nullptr},
        {"EPOLL_PWAIT", 281, 22, nullptr, 6, nullptr},
        {"EVENTFD2", 290, 19, nullptr, 2, nullptr},
        // okay.crypto's secure random bytes (getrandom(2), Linux 3.17): buffer, length, flags. Windows: BCryptGenRandom.
        {"GETRANDOM", 318, 278, nullptr, 3, nullptr},
    };
    return calls;
}

const OsCall* FindOsCall(long long x64Number) {
    for (const OsCall& c : OsCalls())
        if (c.x64 == x64Number) return &c;
    return nullptr;
}

}  // namespace native
}  // namespace okayscript
