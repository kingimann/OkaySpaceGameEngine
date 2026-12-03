// The targets and the system call table (Target.hpp). The numbers are the Linux kernel's documented system call ABI:
// x86-64 from its syscall_64.tbl, arm64 from the generic table asm-generic/unistd.h that arm64 uses. Our own code.
#include "Target.hpp"

namespace okayscript {
namespace native {

const char* TargetName(Target t) {
    switch (t) {
    case Target::LinuxArm64: return "linux-arm64";
    case Target::WindowsX64: return "windows-x64";
    default: return "linux-x64";
    }
}

bool ParseTarget(const std::string& name, Target& t) {
    for (Target c : {Target::LinuxX64, Target::LinuxArm64, Target::WindowsX64})
        if (name == TargetName(c)) {
            t = c;
            return true;
        }
    return false;
}

std::string TargetNames() { return "linux-x64, linux-arm64, windows-x64"; }

const std::vector<OsCall>& OsCalls() {
    static const std::vector<OsCall> calls = {
        {"READ", 0, 63, "__okay_os_read", 3, nullptr},
        {"WRITE", 1, 64, "__okay_os_write", 3, nullptr},
        {"OPEN", 2, -1, nullptr, 3, "arm64 has only openat"},
        {"CLOSE", 3, 57, nullptr, 1, nullptr},
        // openat(dirfd, path, flags, mode): std.fs opens files with it (AT_FDCWD -100 for a path from the current
        // folder); x86-64 257, arm64 56. Not on windows-x64 yet (CreateFileW and a handle table, design note 27).
        {"OPENAT", 257, 56, nullptr, 4, nullptr},
        {"WRITEV", 20, 66, "__okay_os_writev", 3, nullptr},
        {"GETPID", 39, 172, "__okay_os_getpid", 0, nullptr},
        {"EXIT", 60, 93, "__okay_os_exit", 1, nullptr},
        {"EXIT_GROUP", 231, 94, "__okay_os_exit", 1, nullptr},
        // the heap's pages (std.mem): mmap(addr, length, prot, flags, fd, offset) and munmap(addr, length)
        {"MMAP", 9, 222, "__okay_os_mmap", 6, nullptr},
        {"MUNMAP", 11, 215, "__okay_os_munmap", 2, nullptr},
        // threads (std.sync, std.thread; design note 30): futex(addr, op, value, timeout, addr2, value3),
        // sched_yield(), mprotect(addr, length, prot) for a thread stack's guard page. On windows-x64 these come with
        // the thread part of the OS layer (WindowsOs.cpp): futex with slim reader/writer locks and condition variables.
        {"FUTEX", 202, 98, "__okay_os_futex", 6, nullptr},
        {"SCHED_YIELD", 24, 124, "__okay_os_yield", 0, nullptr},
        {"MPROTECT", 10, 226, "__okay_os_mprotect", 3, nullptr},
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
