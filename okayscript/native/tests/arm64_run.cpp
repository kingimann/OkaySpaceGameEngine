// arm64_run: runs a linux-arm64 program made by `okayscript build --target linux-arm64` in OkayCodegen's AArch64
// simulator (tools/okaycodegen/tests/arm64_sim.hpp), for the exit test on a machine that is not ARM64.
//   arm64_run [--argv0 NAME] <executable> [arguments...]
// The program gets the arguments (argv[0] is NAME, or the executable's path) and this process's environment, laid out
// on its stack as Linux does. Its system calls for files, folders, clocks and processes are done by this machine's
// Linux kernel on its behalf (Hook below): the arm64 call number is turned into the same call here, the program's
// addresses into this process's, so files are real files, descriptors are this process's descriptors (what it writes to
// 1 and 2 goes straight to our standard output and error), and a directory listing is the real one. clone with only
// SIGCHLD is fork(2) of the simulator; execve of an AArch64 ELF starts this simulator again on it (another program, a
// host one such as /bin/sh, is started as it is). It ends with the program's exit code. A simulator stop (an undecoded
// instruction, a bad address, the step limit) is reported on standard error as "arm64_run: ..." with exit code 125.
// The stack is 8 MiB, as Linux gives by default.
// The structure layouts the calls use (struct statx, linux_dirent64, struct timespec) are the same on arm64 and x86-64
// (the kernel's generic UAPI headers), so they are passed through unchanged; only the open(2) flags that differ between
// the two (O_DIRECTORY, O_NOFOLLOW, O_DIRECT, O_LARGEFILE) are translated. Our own code, written from the Linux man pages
// and the kernel's generic system call table (asm-generic/unistd.h).
#include "tests/arm64_sim.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <fcntl.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace {

std::string self;  // this program's path, to run another AArch64 program

long Result(long r) { return r < 0 ? -errno : r; }

std::string Text(arm64sim::Machine& m, std::uint64_t addr) {
    std::string s;
    while (true) {
        unsigned char c = *m.bytes(addr + s.size(), 1);
        if (c == 0) return s;
        s.push_back(static_cast<char>(c));
    }
}

std::vector<std::string> Texts(arm64sim::Machine& m, std::uint64_t list) {
    std::vector<std::string> out;
    if (list == 0) return out;
    for (std::uint64_t i = 0;; ++i) {
        std::uint64_t p = 0;
        std::memcpy(&p, m.bytes(list + 8 * i, 8), 8);
        if (p == 0) return out;
        out.push_back(Text(m, p));
    }
}

// arm64 open(2) flags as this machine's (asm-generic/fcntl.h against arch/arm64's fcntl.h).
long OpenFlags(std::uint64_t f) {
    struct Pair {
        std::uint64_t arm64;
        long host;
    };
    static const Pair moved[] = {{040000, O_DIRECTORY}, {0100000, O_NOFOLLOW}, {0200000, O_DIRECT}, {0400000, O_LARGEFILE}};
    long out = static_cast<long>(f & ~static_cast<std::uint64_t>(0740000));
    for (const Pair& p : moved)
        if (f & p.arm64) out |= p.host;
    return out;
}

bool IsArm64Elf(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    unsigned char h[20] = {};
    if (!in.read(reinterpret_cast<char*>(h), 20)) return false;
    return h[0] == 0x7F && h[1] == 'E' && h[2] == 'L' && h[3] == 'F' && h[18] == 183 && h[19] == 0;
}

std::vector<char*> Pointers(std::vector<std::string>& v) {
    std::vector<char*> p;
    for (std::string& s : v) p.push_back(&s[0]);
    p.push_back(nullptr);
    return p;
}

bool Hook(arm64sim::Machine& m, void*) {
    const std::uint64_t a0 = m.reg(0), a1 = m.reg(1), a2 = m.reg(2), a3 = m.reg(3), a4 = m.reg(4);
    const long fd = static_cast<long>(a0);
    long r = 0;
    switch (m.reg(8)) {
    case 63: r = Result(read(static_cast<int>(fd), m.bytes(a1, a2), a2)); break;
    case 64: r = Result(write(static_cast<int>(fd), m.bytes(a1, a2), a2)); break;
    case 66: {  // writev
        std::vector<iovec> iov(a2);
        for (std::uint64_t i = 0; i < a2; ++i) {
            std::uint64_t base = 0, len = 0;
            std::memcpy(&base, m.bytes(a1 + 16 * i, 8), 8);
            std::memcpy(&len, m.bytes(a1 + 16 * i + 8, 8), 8);
            iov[i].iov_base = m.bytes(base, len);
            iov[i].iov_len = len;
        }
        r = Result(writev(static_cast<int>(fd), iov.data(), static_cast<int>(a2)));
        break;
    }
    case 56: r = Result(syscall(SYS_openat, fd, Text(m, a1).c_str(), OpenFlags(a2), a3)); break;
    case 57: r = Result(close(static_cast<int>(fd))); break;
    case 61: r = Result(syscall(SYS_getdents64, fd, m.bytes(a1, a2), a2)); break;
    case 291: r = Result(syscall(SYS_statx, fd, Text(m, a1).c_str(), a2, a3, m.bytes(a4, 256))); break;
    case 34: r = Result(syscall(SYS_mkdirat, fd, Text(m, a1).c_str(), a2)); break;
    case 35: r = Result(syscall(SYS_unlinkat, fd, Text(m, a1).c_str(), a2)); break;
    case 276: r = Result(syscall(SYS_renameat2, fd, Text(m, a1).c_str(), a2, Text(m, a3).c_str(), a4)); break;
    case 17: r = Result(syscall(SYS_getcwd, m.bytes(a0, a1), a1)); break;
    case 113: r = Result(syscall(SYS_clock_gettime, a0, m.bytes(a1, 16))); break;
    case 101: r = Result(syscall(SYS_nanosleep, m.bytes(a0, 16), a1 ? m.bytes(a1, 16) : nullptr)); break;
    case 123: r = Result(syscall(SYS_sched_getaffinity, a0, a1, m.bytes(a2, a1))); break;
    case 59: r = Result(syscall(SYS_pipe2, m.bytes(a0, 8), a1)); break;
    case 24: r = Result(syscall(SYS_dup3, a0, a1, a2)); break;
    case 260:  // wait4: no resource usage here
        if (a3 != 0) return false;
        r = Result(syscall(SYS_wait4, a0, a1 ? m.bytes(a1, 4) : nullptr, a2, nullptr));
        break;
    case 220:  // clone with SIGCHLD only: fork(2) of the whole simulator
        if (a0 != 17 || a1 != 0) return false;
        r = Result(fork());
        break;
    case 221: {  // execve
        std::string path = Text(m, a0);
        std::vector<std::string> argv = Texts(m, a1), envp = Texts(m, a2);
        if (IsArm64Elf(path)) {
            std::vector<std::string> run = {self, "--argv0", argv.empty() ? path : argv[0], path};
            for (std::size_t i = 1; i < argv.size(); ++i) run.push_back(argv[i]);
            argv = run;
            path = self;
        }
        std::vector<char*> av = Pointers(argv), ev = Pointers(envp);
        execve(path.c_str(), av.data(), ev.data());
        r = -errno;
        break;
    }
    default: return false;  // the simulator's own (exit, getpid, brk, mmap, ...)
    }
    m.reg(0) = static_cast<std::uint64_t>(r);
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    int at = 1;
    std::string argv0;
    if (argc > 2 && std::strcmp(argv[1], "--argv0") == 0) {
        argv0 = argv[2];
        at = 3;
    }
    if (at >= argc) {
        std::fprintf(stderr, "usage: arm64_run [--argv0 NAME] <executable> [arguments...]\n");
        return 64;
    }
    char resolved[4096];
    ssize_t n = readlink("/proc/self/exe", resolved, sizeof resolved - 1);
    self = n > 0 ? std::string(resolved, static_cast<std::size_t>(n)) : std::string(argv[0]);
    std::ifstream in(argv[at], std::ios::binary);
    if (!in) {
        std::fprintf(stderr, "arm64_run: can't read %s\n", argv[at]);
        return 66;
    }
    std::vector<unsigned char> elf((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    arm64sim::Machine m;
    m.stackBytes = 8u << 20;
    // OKAY_ARM64_SEED picks the order in which the program's threads take turns (arm64_sim.hpp); 1 unless set.
    if (const char* seed = std::getenv("OKAY_ARM64_SEED")) m.seed = std::strtoull(seed, nullptr, 10);
    m.args.push_back(argv0.empty() ? argv[at] : argv0);
    for (int i = at + 1; i < argc; ++i) m.args.push_back(argv[i]);
    for (char** e = environ; *e; ++e) m.env.push_back(*e);
    m.hook = Hook;
    arm64sim::Result r = m.run(elf, 4000000000ULL);
    std::fwrite(r.out1.data(), 1, r.out1.size(), stdout);
    std::fwrite(r.out2.data(), 1, r.out2.size(), stderr);
    // OKAY_ARM64_STEPS=1: the number of instructions run, on standard error (a measure that the machine's load does not
    // change, for before/after comparisons of the code a change makes).
    if (std::getenv("OKAY_ARM64_STEPS"))
        std::fprintf(stderr, "arm64_run: %llu steps\n", static_cast<unsigned long long>(r.steps));
    if (!r.ok) {
        std::fprintf(stderr, "arm64_run: %s (after %llu steps)\n", r.error.c_str(), static_cast<unsigned long long>(r.steps));
        return 125;
    }
    return r.exitCode;
}
