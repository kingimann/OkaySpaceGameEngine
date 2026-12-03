// count_insns: runs a program and prints how many instructions the CPU retired for it in user space, read from the
// processor's own counter through Linux's perf_event_open system call (written from the perf_event_open(2) manual
// page). Used by bench_check.py (design note 32.5) for its x86-64 count; no other program is involved.
//   count_insns <program> [arguments...]
// Prints "count_insns: N instructions" on standard error and ends with the program's exit code. When the counter
// cannot be opened (perf_event_paranoid above 2, a virtual machine or runner without the hardware counter), it prints
// "count_insns: no hardware counter (<reason>)", does not run the program, and ends with 125.
// The counter is opened for the child before it calls execve and starts at the execve (enable_on_exec), counts user
// space only (exclude_kernel, exclude_hv) and includes the program's threads (inherit), so the count is the
// program's own work.
#include <linux/perf_event.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

long openCounter(pid_t pid) {
    perf_event_attr attr;
    std::memset(&attr, 0, sizeof attr);
    attr.size = sizeof attr;
    attr.type = PERF_TYPE_HARDWARE;
    attr.config = PERF_COUNT_HW_INSTRUCTIONS;
    attr.disabled = 1;
    attr.enable_on_exec = 1;
    attr.inherit = 1;
    attr.exclude_kernel = 1;
    attr.exclude_hv = 1;
    return syscall(SYS_perf_event_open, &attr, pid, -1, -1, 0);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: count_insns <program> [arguments...]\n");
        return 64;
    }
    int go[2];
    if (pipe(go) != 0) {
        std::perror("count_insns: pipe");
        return 125;
    }
    pid_t child = fork();
    if (child < 0) {
        std::perror("count_insns: fork");
        return 125;
    }
    if (child == 0) {
        // wait until the parent has the counter open (or has given up: then the pipe closes with nothing in it)
        close(go[1]);
        char c = 0;
        if (read(go[0], &c, 1) != 1) _exit(125);
        close(go[0]);
        execv(argv[1], argv + 1);
        std::fprintf(stderr, "count_insns: can't run %s: %s\n", argv[1], std::strerror(errno));
        _exit(127);
    }
    close(go[0]);
    long fd = openCounter(child);
    if (fd < 0) {
        const int err = errno;
        close(go[1]);
        int status = 0;
        waitpid(child, &status, 0);
        std::fprintf(stderr, "count_insns: no hardware counter (%s)\n", std::strerror(err));
        return 125;
    }
    char c = 1;
    if (write(go[1], &c, 1) != 1) {
        std::perror("count_insns: write");
        return 125;
    }
    close(go[1]);
    int status = 0;
    if (waitpid(child, &status, 0) < 0) {
        std::perror("count_insns: waitpid");
        return 125;
    }
    std::uint64_t count = 0;
    if (read(static_cast<int>(fd), &count, sizeof count) != static_cast<ssize_t>(sizeof count)) {
        std::fprintf(stderr, "count_insns: no hardware counter (the count could not be read)\n");
        return 125;
    }
    close(static_cast<int>(fd));
    std::fprintf(stderr, "count_insns: %llu instructions\n", static_cast<unsigned long long>(count));
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    return 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
}
