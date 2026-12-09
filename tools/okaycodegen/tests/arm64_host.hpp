#pragma once

// The host's half of the AArch64 simulator (arm64_sim.hpp) for programs that use files, folders, clocks, pipes,
// sockets and processes: hostCalls is a Machine::hook that does the program's Linux arm64 system call with this
// machine's Linux kernel on its behalf. The arm64 call number (the kernel's generic table, asm-generic/unistd.h) is
// turned into the same call here and the program's addresses into this process's, so files are real files,
// descriptors are this process's descriptors (what the program writes to 1 and 2 goes straight to our standard
// output and error) and a directory listing is the real one. Used by okayscript/native/tests/arm64_run.cpp (the
// OkayScript exit test) and tools/okaycc/tests/test_arm64.cpp (okay-cc's programs).
//
// struct epoll_event is not: x86-64 packs it into 12 bytes, arm64 has 16 (the data at 8), so epoll_ctl and
// epoll_pwait move it between the two. The other structures these calls pass are the same on arm64 and x86-64 (the
// kernel's generic UAPI: struct statx,
// linux_dirent64, timespec, pollfd, fd_set, statfs, sysinfo, utsname, sockaddr), so they go through unchanged;
// what holds pointers (iovec, msghdr) is rebuilt with this process's addresses, a ppoll or epoll wait with no time
// limit while other simulated threads can run looks without waiting and is asked again after their turn
// (Machine::callAgain), and the open(2) flags that differ (O_DIRECTORY, O_NOFOLLOW, O_DIRECT, O_LARGEFILE) are moved both ways. uname answers this kernel's names with the
// machine "aarch64", as an ARM64 machine would. clone with only SIGCHLD is fork(2) of the whole simulator; execve of
// an AArch64 ELF starts Host::self on it (another program, a host one such as /bin/sh, is started as it is). kill
// reaches only the program's own children (signals to the program itself are the simulator's, arm64_sim.hpp).
// What is not here is answered by the simulator (exit, brk, anonymous mmap, signals to itself) or is ENOSYS.
// Our own code, written from the Linux man pages and the kernel's generic system call table.
#include "tests/arm64_sim.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

namespace arm64sim {

struct Host {
    std::string self;          // a program that runs an AArch64 ELF (arm64_run): execve of one starts it; empty: ENOEXEC
    std::set<long> children;   // the processes the program made (fork), the only ones its kill reaches
};

namespace hostdetail {

inline long result(long r) { return r < 0 ? -errno : r; }

inline unsigned char* mem(Machine& m, std::uint64_t addr, std::uint64_t n) { return addr ? m.bytes(addr, n) : nullptr; }

inline std::string text(Machine& m, std::uint64_t addr) {
    std::string s;
    while (true) {
        unsigned char c = *m.bytes(addr + s.size(), 1);
        if (c == 0) return s;
        s.push_back(static_cast<char>(c));
    }
}

inline std::vector<std::string> texts(Machine& m, std::uint64_t list) {
    std::vector<std::string> out;
    if (list == 0) return out;
    for (std::uint64_t i = 0;; ++i) {
        std::uint64_t p = 0;
        std::memcpy(&p, m.bytes(list + 8 * i, 8), 8);
        if (p == 0) return out;
        out.push_back(text(m, p));
    }
}

inline std::uint64_t word(Machine& m, std::uint64_t addr) {
    std::uint64_t v = 0;
    std::memcpy(&v, m.bytes(addr, 8), 8);
    return v;
}

// The open(2) flags arm64 and this machine give other values (asm-generic/fcntl.h against arch/arm64's fcntl.h).
struct FlagPair {
    long arm64;
    long host;
};
inline const FlagPair* movedFlags() {
    static const FlagPair moved[] = {{040000, O_DIRECTORY}, {0100000, O_NOFOLLOW}, {0200000, O_DIRECT}, {0400000, O_LARGEFILE}, {0, 0}};
    return moved;
}
inline long hostFlags(std::uint64_t f) {
    long out = static_cast<long>(f & ~static_cast<std::uint64_t>(0740000));
    for (const FlagPair* p = movedFlags(); p->arm64; ++p)
        if (static_cast<long>(f) & p->arm64) out |= p->host;
    return out;
}
inline long armFlags(long f) {
    long out = f;
    for (const FlagPair* p = movedFlags(); p->arm64; ++p) out &= ~p->host;
    for (const FlagPair* p = movedFlags(); p->arm64; ++p)
        if (f & p->host) out |= p->arm64;
    return out;
}

inline bool isArm64Elf(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    unsigned char h[20] = {};
    if (!in.read(reinterpret_cast<char*>(h), 20)) return false;
    return h[0] == 0x7F && h[1] == 'E' && h[2] == 'L' && h[3] == 'F' && h[18] == 183 && h[19] == 0;
}

inline std::vector<char*> pointers(std::vector<std::string>& v) {
    std::vector<char*> p;
    for (std::string& s : v) p.push_back(&s[0]);
    p.push_back(nullptr);
    return p;
}

// An array of struct iovec { base, length } in the program's memory, as this process's.
inline std::vector<iovec> iovecs(Machine& m, std::uint64_t at, std::uint64_t count) {
    std::vector<iovec> iov(count);
    for (std::uint64_t i = 0; i < count; ++i) {
        std::uint64_t len = word(m, at + 16 * i + 8);
        iov[i].iov_base = mem(m, word(m, at + 16 * i), len);
        iov[i].iov_len = len;
    }
    return iov;
}

// sendmsg and recvmsg: struct msghdr (name, its length, iov, its count, control, its length, flags: 56 bytes).
inline long message(Machine& m, bool send, long fd, std::uint64_t at, long flags) {
    std::uint32_t nameLen = 0;
    std::memcpy(&nameLen, m.bytes(at + 8, 4), 4);
    std::uint64_t controlLen = word(m, at + 40);
    std::vector<iovec> iov = iovecs(m, word(m, at + 16), word(m, at + 24));
    msghdr h{};
    h.msg_name = mem(m, word(m, at), nameLen);
    h.msg_namelen = nameLen;
    h.msg_iov = iov.data();
    h.msg_iovlen = iov.size();
    h.msg_control = mem(m, word(m, at + 32), controlLen);
    h.msg_controllen = controlLen;
    long r = result(send ? sendmsg(static_cast<int>(fd), &h, static_cast<int>(flags))
                         : recvmsg(static_cast<int>(fd), &h, static_cast<int>(flags)));
    if (!send && r >= 0) {
        std::uint32_t nl = h.msg_namelen;
        std::uint64_t cl = h.msg_controllen;
        std::int32_t fl = h.msg_flags;
        std::memcpy(m.bytes(at + 8, 4), &nl, 4);
        std::memcpy(m.bytes(at + 40, 8), &cl, 8);
        std::memcpy(m.bytes(at + 48, 4), &fl, 4);
    }
    return r;
}

}  // namespace hostdetail

// The hook (Machine::hook); its context is a Host.
inline bool hostCalls(Machine& m, void* context) {
    using namespace hostdetail;
    Host* host = static_cast<Host*>(context);
    const std::uint64_t a0 = m.reg(0), a1 = m.reg(1), a2 = m.reg(2), a3 = m.reg(3), a4 = m.reg(4), a5 = m.reg(5);
    const long fd = static_cast<long>(static_cast<std::int32_t>(a0));
    const long dirfd = fd;  // AT_FDCWD (-100) is a 32-bit int too
    long r = 0;
    // A blocking socket read or accept (recvfrom, accept4) while other simulated threads could run: if nothing is
    // waiting on the socket yet, give them the turn and ask again (Machine::callAgain), so a thread that waits for
    // another thread's data does not stop the one host thread they all run on.
    if ((m.reg(8) == 207 || m.reg(8) == 242) && m.othersCanRun()) {
        const int flags = fcntl(static_cast<int>(fd), F_GETFL);
        const bool dontWait = m.reg(8) == 207 && (a3 & MSG_DONTWAIT) != 0;
        if (flags >= 0 && (flags & O_NONBLOCK) == 0 && !dontWait) {
            pollfd p = {static_cast<int>(fd), POLLIN, 0};
            if (poll(&p, 1, 0) == 0) {
                m.callAgain();
                return true;
            }
        }
    }
    switch (m.reg(8)) {
    case 63: r = result(read(static_cast<int>(fd), mem(m, a1, a2), a2)); break;
    case 64: r = result(write(static_cast<int>(fd), mem(m, a1, a2), a2)); break;
    case 65:
    case 66: {  // readv, writev
        std::vector<iovec> iov = iovecs(m, a1, a2);
        r = result(m.reg(8) == 65 ? readv(static_cast<int>(fd), iov.data(), static_cast<int>(a2))
                                  : writev(static_cast<int>(fd), iov.data(), static_cast<int>(a2)));
        break;
    }
    case 62: r = result(lseek(static_cast<int>(fd), static_cast<off_t>(a1), static_cast<int>(a2))); break;
    case 67: r = result(pread(static_cast<int>(fd), mem(m, a1, a2), a2, static_cast<off_t>(a3))); break;
    case 68: r = result(pwrite(static_cast<int>(fd), mem(m, a1, a2), a2, static_cast<off_t>(a3))); break;
    case 56: r = result(syscall(SYS_openat, dirfd, text(m, a1).c_str(), hostFlags(a2), a3)); break;
    case 57: r = result(close(static_cast<int>(fd))); break;
    case 23: r = result(dup(static_cast<int>(fd))); break;
    case 24: r = result(syscall(SYS_dup3, a0, a1, hostFlags(a2))); break;
    case 25: {  // fcntl: the calls whose argument is a number (dup, descriptor and status flags)
        int cmd = static_cast<int>(a1);
        if (cmd == F_GETFL) {
            r = result(fcntl(static_cast<int>(fd), cmd));
            if (r >= 0) r = armFlags(r);
        } else if (cmd == F_SETFL) {
            r = result(fcntl(static_cast<int>(fd), cmd, hostFlags(a2)));
        } else if (cmd == F_DUPFD || cmd == F_DUPFD_CLOEXEC || cmd == F_GETFD || cmd == F_SETFD) {
            r = result(fcntl(static_cast<int>(fd), cmd, static_cast<long>(a2)));
        } else {
            return false;
        }
        break;
    }
    case 29:  // ioctl: FIONREAD only (an int out)
        if (a1 != FIONREAD) return false;
        r = result(ioctl(static_cast<int>(fd), FIONREAD, m.bytes(a2, 4)));
        break;
    case 82: r = result(fsync(static_cast<int>(fd))); break;
    case 46: r = result(ftruncate(static_cast<int>(fd), static_cast<off_t>(a1))); break;
    case 166: r = static_cast<long>(umask(static_cast<mode_t>(a0))); break;
    case 61: r = result(syscall(SYS_getdents64, fd, mem(m, a1, a2), a2)); break;
    case 291: r = result(syscall(SYS_statx, dirfd, text(m, a1).c_str(), a2, a3, m.bytes(a4, 256))); break;
    case 43: r = result(syscall(SYS_statfs, text(m, a0).c_str(), m.bytes(a1, 120))); break;
    case 44: r = result(syscall(SYS_fstatfs, fd, m.bytes(a1, 120))); break;
    case 34: r = result(syscall(SYS_mkdirat, dirfd, text(m, a1).c_str(), a2)); break;
    case 35: r = result(syscall(SYS_unlinkat, dirfd, text(m, a1).c_str(), a2)); break;
    case 36: r = result(syscall(SYS_symlinkat, text(m, a0).c_str(), static_cast<long>(static_cast<std::int32_t>(a1)), text(m, a2).c_str())); break;
    case 48: r = result(syscall(SYS_faccessat, dirfd, text(m, a1).c_str(), a2, a3)); break;
    case 52: r = result(syscall(SYS_fchmod, fd, a1)); break;
    case 53: r = result(syscall(SYS_fchmodat, dirfd, text(m, a1).c_str(), a2)); break;
    case 78: r = result(syscall(SYS_readlinkat, dirfd, text(m, a1).c_str(), mem(m, a2, a3), a3)); break;
    case 88: r = result(syscall(SYS_utimensat, dirfd, a1 ? text(m, a1).c_str() : nullptr, mem(m, a2, 32), a3)); break;
    case 276: r = result(syscall(SYS_renameat2, dirfd, text(m, a1).c_str(), static_cast<long>(static_cast<std::int32_t>(a2)), text(m, a3).c_str(), a4)); break;
    case 17: r = result(syscall(SYS_getcwd, m.bytes(a0, a1), a1)); break;
    case 49: r = result(chdir(text(m, a0).c_str())); break;
    case 113: r = result(syscall(SYS_clock_gettime, a0, m.bytes(a1, 16))); break;
    case 101: r = result(syscall(SYS_nanosleep, m.bytes(a0, 16), mem(m, a1, 16))); break;
    case 123: r = result(syscall(SYS_sched_getaffinity, a0, a1, m.bytes(a2, a1))); break;
    case 179: r = result(syscall(SYS_sysinfo, m.bytes(a0, 112))); break;
    case 160: {  // uname, with this machine's names but an ARM64 machine's
        r = result(syscall(SYS_uname, m.bytes(a0, sizeof(utsname))));
        if (r == 0) {
            unsigned char* machine = m.bytes(a0 + offsetof(utsname, machine), sizeof(utsname{}.machine));
            std::memset(machine, 0, sizeof(utsname{}.machine));
            std::memcpy(machine, "aarch64", 7);
        }
        break;
    }
    case 278: r = result(syscall(SYS_getrandom, mem(m, a0, a1), a1, a2)); break;
    case 59: r = result(syscall(SYS_pipe2, m.bytes(a0, 8), hostFlags(a1))); break;
    case 73: {  // ppoll(fds, count, timeout, mask, mask size); no time limit while other threads could run: look and
                // ask again after their turn, as for epoll_pwait below
        const bool turns = a2 == 0 && m.othersCanRun();
        timespec now = {0, 0};
        r = result(syscall(SYS_ppoll, mem(m, a0, 8 * a1), a1, turns ? static_cast<void*>(&now) : static_cast<void*>(mem(m, a2, 16)), mem(m, a3, 8), a4));
        if (turns && r == 0) {
            m.callAgain();
            return true;
        }
        break;
    }
    case 72:  // pselect6: no signal mask here
        if (a5 != 0) return false;
        r = result(syscall(SYS_pselect6, a0, mem(m, a1, 128), mem(m, a2, 128), mem(m, a3, 128), mem(m, a4, 16), nullptr));
        break;
    case 19: r = result(syscall(SYS_eventfd2, a0, hostFlags(a1))); break;
    case 20: r = result(syscall(SYS_epoll_create1, hostFlags(a0))); break;
    case 21:    // epoll_ctl: arm64's struct epoll_event is 16 bytes (events, 4 bytes of padding, data); x86-64 packs it
    case 22: {  // epoll_pwait(epfd, events, max, timeout, mask, mask size)
        if (m.reg(8) == 21) {
            unsigned char host[12] = {};
            if (a3) {
                std::memcpy(host, m.bytes(a3, 16), 4);
                std::memcpy(host + 4, m.bytes(a3, 16) + 8, 8);
            }
            r = result(syscall(SYS_epoll_ctl, fd, a1, a2, a3 ? host : nullptr));
            break;
        }
        const long max = static_cast<long>(static_cast<std::int32_t>(a2));
        std::vector<unsigned char> host(max > 0 ? static_cast<std::size_t>(max) * 12 : 12);
        long wait = static_cast<long>(static_cast<std::int32_t>(a3));
        const bool turns = wait < 0 && m.othersCanRun();  // no time limit while other threads could run: look, then
        if (turns) wait = 0;                               // let them run and ask again (Machine::callAgain)
        r = result(syscall(SYS_epoll_pwait, fd, host.data(), a2, wait, mem(m, a4, 8), a5));
        if (turns && r == 0) {
            m.callAgain();
            return true;
        }
        for (long i = 0; i < r; ++i) {
            unsigned char* out = m.bytes(a1 + static_cast<std::uint64_t>(i) * 16, 16);
            std::memset(out, 0, 16);
            std::memcpy(out, host.data() + i * 12, 4);
            std::memcpy(out + 8, host.data() + i * 12 + 4, 8);
        }
        break;
    }
    case 26: r = result(syscall(SYS_inotify_init1, hostFlags(a0))); break;
    case 27: r = result(syscall(SYS_inotify_add_watch, fd, text(m, a1).c_str(), a2)); break;
    case 28: r = result(syscall(SYS_inotify_rm_watch, fd, a1)); break;
    case 198: r = result(socket(static_cast<int>(a0), static_cast<int>(a1), static_cast<int>(a2))); break;
    case 199: r = result(socketpair(static_cast<int>(a0), static_cast<int>(a1), static_cast<int>(a2), reinterpret_cast<int*>(m.bytes(a3, 8)))); break;
    case 200: r = result(syscall(SYS_bind, fd, mem(m, a1, a2), a2)); break;
    case 201: r = result(listen(static_cast<int>(fd), static_cast<int>(a1))); break;
    case 202:
    case 242: {  // accept, accept4: the address and its length, both optional
        socklen_t* len = reinterpret_cast<socklen_t*>(mem(m, a2, 4));
        r = result(syscall(SYS_accept4, fd, len ? mem(m, a1, *len) : nullptr, len, m.reg(8) == 242 ? hostFlags(a3) : 0));
        break;
    }
    case 203: r = result(syscall(SYS_connect, fd, mem(m, a1, a2), a2)); break;
    case 204:
    case 205: {  // getsockname, getpeername
        socklen_t* len = reinterpret_cast<socklen_t*>(m.bytes(a2, 4));
        r = result(syscall(m.reg(8) == 204 ? SYS_getsockname : SYS_getpeername, fd, mem(m, a1, *len), len));
        break;
    }
    case 206: r = result(syscall(SYS_sendto, fd, mem(m, a1, a2), a2, a3, mem(m, a4, a5), a5)); break;
    case 207: {
        socklen_t* len = reinterpret_cast<socklen_t*>(mem(m, a5, 4));
        r = result(syscall(SYS_recvfrom, fd, mem(m, a1, a2), a2, a3, len ? mem(m, a4, *len) : nullptr, len));
        break;
    }
    case 208: r = result(syscall(SYS_setsockopt, fd, a1, a2, mem(m, a3, a4), a4)); break;
    case 209: {
        socklen_t* len = reinterpret_cast<socklen_t*>(m.bytes(a4, 4));
        r = result(syscall(SYS_getsockopt, fd, a1, a2, mem(m, a3, *len), len));
        break;
    }
    case 210: r = result(shutdown(static_cast<int>(fd), static_cast<int>(a1))); break;
    case 211: r = message(m, true, fd, a1, static_cast<long>(a2)); break;
    case 212: r = message(m, false, fd, a1, static_cast<long>(a2)); break;
    case 173: r = getppid(); break;
    case 129: {  // kill: only the program's own children (and the simulator's own signals are not here)
        long pid = static_cast<long>(static_cast<std::int32_t>(a0));
        if (!host || host->children.count(pid) == 0) return false;
        r = result(kill(static_cast<pid_t>(pid), static_cast<int>(a1)));
        break;
    }
    case 260:  // wait4: no resource usage here
        if (a3 != 0) return false;
        r = result(syscall(SYS_wait4, static_cast<long>(static_cast<std::int32_t>(a0)), mem(m, a1, 4), a2, nullptr));
        if (r > 0 && host) host->children.erase(r);
        break;
    case 220:  // clone with SIGCHLD only: fork(2) of the whole simulator
        if (a0 != 17 || a1 != 0) return false;
        r = result(fork());
        if (r == 0) {
            m.pid = getpid();
            if (host) host->children.clear();
        } else if (r > 0 && host) {
            host->children.insert(r);
        }
        break;
    case 221: {  // execve
        std::string path = text(m, a0);
        std::vector<std::string> argv = texts(m, a1), envp = texts(m, a2);
        if (isArm64Elf(path)) {
            if (!host || host->self.empty()) {
                r = -ENOEXEC;
                break;
            }
            std::vector<std::string> run = {host->self, "--argv0", argv.empty() ? path : argv[0], path};
            for (std::size_t i = 1; i < argv.size(); ++i) run.push_back(argv[i]);
            argv = run;
            path = host->self;
        }
        std::vector<char*> av = pointers(argv), ev = pointers(envp);
        execve(path.c_str(), av.data(), ev.data());
        r = -errno;
        break;
    }
    default: return false;  // the simulator's own (exit, getpid, brk, mmap, signals, ...)
    }
    m.reg(0) = static_cast<std::uint64_t>(r);
    return true;
}

// Ends this process as the simulated one ended, after what stdio holds is written: its exit code, or the same
// signal (r.signal; no core file).
[[noreturn]] inline void exitAs(const Result& r) {
    std::fflush(nullptr);
    if (r.signal) {
        rlimit none{0, 0};
        setrlimit(RLIMIT_CORE, &none);
        ::signal(r.signal, SIG_DFL);
        sigset_t s;
        sigemptyset(&s);
        sigaddset(&s, r.signal);
        sigprocmask(SIG_UNBLOCK, &s, nullptr);
        kill(getpid(), r.signal);
    }
    _exit(r.exitCode);
}

}  // namespace arm64sim
