// instruction_counter.hpp: opens the CPU's own counter of retired user-space instructions through Linux's
// perf_event_open system call (written from the perf_event_open(2) manual page). Shared by count_insns.cpp (counts a
// whole child program) and tests/bench_okayscript.cpp (counts inside one call, OkayScriptVM::Load). No other program
// or library is involved.
// The counter starts disabled, counts user space only (exclude_kernel, exclude_hv) and includes threads the counted
// process starts later (inherit). On anything but Linux, and where the counter cannot be opened (perf_event_paranoid
// above 2, a virtual machine or runner without the hardware counter), OpenInstructionCounter returns -1 with errno set.
#pragma once

#include <cerrno>
#include <cstdint>

#if defined(__linux__)
#include <linux/perf_event.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>

#include <cstring>
#endif

namespace insncount {

#if defined(__linux__)

// pid 0 is the calling process; enableOnExec starts the count at the pid's next execve (count_insns), otherwise the
// caller starts and stops it with Start and Stop.
inline int OpenInstructionCounter(pid_t pid, bool enableOnExec) {
    perf_event_attr attr;
    std::memset(&attr, 0, sizeof attr);
    attr.size = sizeof attr;
    attr.type = PERF_TYPE_HARDWARE;
    attr.config = PERF_COUNT_HW_INSTRUCTIONS;
    attr.disabled = 1;
    attr.enable_on_exec = enableOnExec ? 1 : 0;
    attr.inherit = 1;
    attr.exclude_kernel = 1;
    attr.exclude_hv = 1;
    return static_cast<int>(syscall(SYS_perf_event_open, &attr, pid, -1, -1, 0));
}

inline bool Start(int fd) {
    return ioctl(fd, PERF_EVENT_IOC_RESET, 0) == 0 && ioctl(fd, PERF_EVENT_IOC_ENABLE, 0) == 0;
}

inline bool Stop(int fd) { return ioctl(fd, PERF_EVENT_IOC_DISABLE, 0) == 0; }

// The count so far; false when it cannot be read.
inline bool Read(int fd, std::uint64_t& count) {
    count = 0;
    return read(fd, &count, sizeof count) == static_cast<ssize_t>(sizeof count);
}

inline void Close(int fd) { close(fd); }

#else

inline int OpenInstructionCounter(int, bool) {
    errno = ENOSYS;
    return -1;
}
inline bool Start(int) { return false; }
inline bool Stop(int) { return false; }
inline bool Read(int, std::uint64_t& count) {
    count = 0;
    return false;
}
inline void Close(int) {}

#endif

}  // namespace insncount
