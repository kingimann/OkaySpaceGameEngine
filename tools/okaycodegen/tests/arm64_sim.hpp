#pragma once

// A small AArch64 interpreter for the tests: it loads a static ELF64 executable made by
// arm64/linux_elf.hpp and runs it, so the programs the back end emits can be executed without
// ARM64 hardware. It decodes only the instructions the back end emits (the A64 families of the
// Arm Architecture Reference Manual: data processing immediate and register, loads and stores,
// branches, scalar floating point, the Advanced SIMD vector forms of design note 61, SVC) and answers the Linux arm64 system calls exit (93),
// exit_group (94), write (64) and writev (66, an array of { base, length }), getpid (172) with Machine::pid and gettid
// (178) with the thread's own number (the first thread's is the pid); a caller may answer more (Machine::hook; arm64_host.hpp passes files, sockets and processes on to the
// host). Signals the program sends itself are modelled here as Linux delivers them (signal(7), sigaction(2)): kill
// and tgkill to its own pid, rt_sigaction, rt_sigprocmask, rt_sigtimedwait of a pending signal and rt_sigreturn. A
// signal is delivered when the system call that made it ready returns: a handler runs on the program's stack with
// x0 the signal (SA_SIGINFO: x1 a siginfo with si_signo, si_code SI_USER and si_pid; x2, the ucontext, is 0, not
// modelled) and returns through the restorer it gave (SA_RESTORER) to rt_sigreturn, which puts every register back;
// a default action that ends the program ends the run with Result::signal. Not modelled: signals from outside the
// program (another process, a timer), stop and continue, and waiting for a signal that is not already pending. With
// threads, actions are one table for the process, kill sends to the process and tgkill to one thread, each thread has
// its own blocked set and handler frames, and a signal is taken by the thread whose system call returns first without
// blocking it (a thread asleep in futex is not woken by a signal; not modelled).
// Machine::stackBytes sets the size of the stack (1 MiB unless set). Written from the manual's instruction descriptions and decode
// tables, without looking at the encoder; it is a test tool, not a faithful model (no caches, floating point uses the
// host's IEEE arithmetic). A real ARM64 machine remains the proof (stage 13's exit test).
//
// Threads (OkayScript stage 10, design note 30): clone (220) with CLONE_VM | CLONE_THREAD starts another thread of the
// same memory (CLONE_CHILD_CLEARTID: the kernel writes 0 to the tid word and wakes it when the thread ends), exit (93)
// ends one thread, exit_group (94) all of them, futex (98) FUTEX_WAIT and FUTEX_WAKE (private or not) block and wake,
// sched_yield (124) and YIELD give the turn away, and TPIDR_EL0 is a register of each thread (MRS and MSR). A
// FUTEX_WAIT with a timeout ends with ETIMEDOUT only when every thread waits (timeOut: simulated time passes only then). The threads
// take turns on one host thread: each runs a slice of 1 to 64 instructions, picked by a seeded generator (Machine::seed),
// so different seeds give different interleavings. That models every interleaving of instructions as sequentially
// consistent memory, not the weaker ordering of real ARM64 hardware (a missing barrier is not found here; the real ARM64
// runner is the proof). The exclusive monitor is per thread: LDXR/LDAXR set it, a turn change clears it (as the
// kernel's exception return does), and STXR/STLXR succeed only while it is set on the same address, so another
// thread's store between the two makes the loop go round again. All threads waiting, none with a timeout, is reported as
// a deadlock.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace arm64sim {

struct Result {
    bool ok = false;      // the program called exit
    int exitCode = 0;
    std::string out;      // what it wrote to file descriptors 1 and 2
    std::string out1;     // what it wrote to file descriptor 1 alone (standard output)
    std::string out2;     // and to 2 alone (standard error)
    std::string error;    // why it stopped when !ok
    std::uint64_t steps = 0;
    int signal = 0;       // the signal whose default action ended it (ok, exitCode 128 + signal), or 0
};

class Machine {
public:
    Result run(const std::vector<unsigned char>& elf, std::uint64_t maxSteps = 200000000ULL);
    std::size_t stackBytes = 1u << 20;
    std::uint64_t seed = 1;  // picks the slice lengths, so the order in which threads take turns
    // The program's arguments and environment ("NAME=value"), laid out on the stack as Linux does (argc, argv, 0,
    // the environment, 0, an empty auxiliary vector). No arguments: one, "prog".
    std::vector<std::string> args, env;
    // A system call handler of the caller's, asked first (x8 the number, x0 to x5 the arguments): true when it did the
    // call (and put the result in x0). It may use reg() and bytes(); a bad address there stops the run as one here does.
    bool (*hook)(Machine& m, void* context) = nullptr;
    void* hookContext = nullptr;
    // The process number getpid and gettid answer; kill and tgkill to it are signals to the program itself.
    long pid = 1;
    // deviceBytes > 0: plain memory at deviceBase, as a bare-metal program's device registers would be (a
    // --freestanding program, which has no system calls, writes its results there); bytes() reads it after run.
    std::uint64_t deviceBase = 0, deviceBytes = 0;
    std::uint64_t& reg(unsigned r) { return x_[r]; }
    // The host address of `n` bytes of the program's memory at `addr` (all in one region), or a stop.
    unsigned char* bytes(std::uint64_t addr, std::uint64_t n) { return n == 0 ? nullptr : at(addr, static_cast<int>(n)); }
    // For a hook's host call that would block the one host thread all simulated threads take turns on (an epoll wait
    // with no time limit, okay.net's reactor): whether another thread could run meanwhile, and callAgain, which gives
    // the turn away and makes the thread do the same system call again when its turn comes back (its registers are not
    // changed, so the program sees one call that waited).
    bool othersCanRun() const {
        for (std::size_t i = 0; i < threads_.size(); ++i)
            if (i != cur_ && threads_[i].alive && !threads_[i].waiting) return true;
        return false;
    }
    void callAgain() {
        resumePc_ = pc_;
        switchNow_ = true;
    }

private:
    struct Fault {
        std::string why;
    };
    struct Region {
        std::uint64_t base = 0;
        std::vector<unsigned char> data;
    };
    __extension__ typedef unsigned __int128 U128;
    __extension__ typedef __int128 S128;

    std::uint64_t x_[31] = {};
    std::uint64_t sp_ = 0;
    std::uint64_t pc_ = 0;
    bool n_ = false, z_ = false, c_ = false, v_ = false;
    std::uint64_t f_[32][2] = {};
    std::vector<Region> regions_;
    Result res_;
    bool done_ = false;
    static constexpr std::uint64_t kHeapBase = 0x20000000ULL;  // brk area, grown by brk
    static constexpr std::uint64_t kHeapMax = 256ULL << 20;
    std::size_t heap_ = 0;                                      // the brk area's index in regions_
    std::uint64_t mmapNext_ = 0x40000000ULL;                    // where the next anonymous mmap goes
    std::uint64_t resumePc_ = 0;  // where the program goes on after the system call being answered

    // Signals (see the top): each one's action as rt_sigaction gave it (one table for the process), the signals sent
    // to the whole process (kill) and not taken yet, and for the running thread its blocked set, the signals sent to it
    // alone (tgkill) and what its running handlers interrupted, for rt_sigreturn (bit sig - 1); the other threads keep
    // theirs in threads_.
    struct SigAction {
        std::uint64_t handler = 0, flags = 0, restorer = 0, mask = 0;
    };
    struct Interrupted {
        std::uint64_t x[31], sp, pc, f[32][2], blocked;
        bool n, z, c, v;
    };
    SigAction sig_[65];
    std::uint64_t pending_ = 0;
    std::uint64_t blocked_ = 0, threadPending_ = 0;
    std::vector<Interrupted> handlers_;
    bool signalCall(std::uint64_t nr);
    void deliver();

    // Threads: the running one's registers and signal state are the members above; the others wait in threads_.
    std::uint64_t tpidr_ = 0;
    bool monitor_ = false;           // the exclusive monitor is set (by LDXR or LDAXR) ...
    std::uint64_t monitorAddr_ = 0;  // ... on this address
    struct Thread {
        std::uint64_t x[31] = {};
        std::uint64_t sp = 0, pc = 0, tpidr = 0;
        bool n = false, z = false, c = false, v = false;
        std::uint64_t f[32][2] = {};
        bool alive = true;
        bool waiting = false;         // in FUTEX_WAIT on waitAddr
        std::uint64_t waitAddr = 0;
        std::uint64_t waitNs = 0;     // a FUTEX_WAIT with a timeout: the nanoseconds left (0: none)
        std::uint64_t clearTid = 0;   // CLONE_CHILD_CLEARTID's word, or 0
        long id = 0;                  // what gettid answers: the first thread's is the pid
        std::uint64_t blocked = 0, pending = 0;
        std::vector<Interrupted> handlers;
    };
    std::vector<Thread> threads_;
    std::size_t cur_ = 0;
    std::uint64_t sliceLeft_ = 0;
    std::uint64_t rng_ = 1;
    bool switchNow_ = false;  // the running thread gave its turn away (yield, a wait, its end)
    void saveThread(Thread& t) const {
        for (int i = 0; i < 31; ++i) t.x[i] = x_[i];
        t.sp = sp_;
        t.pc = pc_;
        t.tpidr = tpidr_;
        t.n = n_;
        t.z = z_;
        t.c = c_;
        t.v = v_;
        std::memcpy(t.f, f_, sizeof f_);
    }
    void loadThread(const Thread& t) {
        for (int i = 0; i < 31; ++i) x_[i] = t.x[i];
        sp_ = t.sp;
        pc_ = t.pc;
        tpidr_ = t.tpidr;
        n_ = t.n;
        z_ = t.z;
        c_ = t.c;
        v_ = t.v;
        std::memcpy(f_, t.f, sizeof f_);
    }
    std::uint64_t nextRandom() {
        rng_ ^= rng_ << 13;  // xorshift64 (Marsaglia, "Xorshift RNGs", 2003: shifts 13, 7, 17); the state is never 0
        rng_ ^= rng_ >> 7;
        rng_ ^= rng_ << 17;
        return rng_ >> 11;
    }
    // Give the turn to the next thread that can run (round robin from a random start), or report a deadlock.
    void schedule() {
        switchNow_ = false;
        monitor_ = false;
        sliceLeft_ = 1 + nextRandom() % 64;
        if (threads_.size() < 2 && threads_[cur_].alive && !threads_[cur_].waiting) return;
        saveThread(threads_[cur_]);
        threads_[cur_].blocked = blocked_;
        threads_[cur_].pending = threadPending_;
        threads_[cur_].handlers = std::move(handlers_);
        std::size_t n = threads_.size(), start = static_cast<std::size_t>(nextRandom() % n);
        for (int round = 0; round < 2; ++round) {
            for (std::size_t k = 0; k < n; ++k) {
                std::size_t i = (start + k) % n;
                if (threads_[i].alive && !threads_[i].waiting) {
                    cur_ = i;
                    loadThread(threads_[i]);
                    blocked_ = threads_[i].blocked;
                    threadPending_ = threads_[i].pending;
                    handlers_ = std::move(threads_[i].handlers);
                    return;
                }
            }
            if (round == 0 && !timeOut()) break;
        }
        fail("deadlock: every thread is waiting");
    }
    // Every thread waits: time passes until the first timed wait runs out (the time model: the clock of a wait moves
    // only while no thread can run, so a timed wait ends with ETIMEDOUT exactly when nothing else could wake it). The
    // waits with the fewest nanoseconds left end; the others' times go down by as much. False when no wait is timed.
    bool timeOut() {
        std::uint64_t least = 0;
        for (const Thread& t : threads_)
            if (t.alive && t.waiting && t.waitNs && (!least || t.waitNs < least)) least = t.waitNs;
        if (!least) return false;
        for (Thread& t : threads_)
            if (t.alive && t.waiting && t.waitNs) {
                t.waitNs -= least;
                if (!t.waitNs) {
                    t.waiting = false;
                    t.x[0] = static_cast<std::uint64_t>(-110);  // ETIMEDOUT
                }
            }
        return true;
    }
    int wake(std::uint64_t addr, std::uint64_t count) {
        int woken = 0;
        for (std::size_t i = 0; i < threads_.size() && static_cast<std::uint64_t>(woken) < count; ++i)
            if (i != cur_ && threads_[i].alive && threads_[i].waiting && threads_[i].waitAddr == addr) {
                threads_[i].waiting = false;
                threads_[i].waitNs = 0;
                threads_[i].x[0] = 0;
                ++woken;
            }
        return woken;
    }
    // The running thread ends (exit, 93): its tid word is cleared and woken; the last one ends the program.
    void endThread(int code) {
        Thread& t = threads_[cur_];
        t.alive = false;
        if (t.clearTid) {
            write(t.clearTid, 0, 4);
            wake(t.clearTid, ~0ULL);
        }
        bool any = false;
        for (const Thread& o : threads_) any = any || o.alive;
        if (!any) {
            res_.ok = true;
            res_.exitCode = code & 0xFF;
            done_ = true;
            return;
        }
        switchNow_ = true;
    }

    [[noreturn]] void fail(const std::string& why) { throw Fault{why}; }

    unsigned char* at(std::uint64_t addr, int n) {
        for (Region& r : regions_)
            if (addr >= r.base && addr + static_cast<std::uint64_t>(n) <= r.base + r.data.size() && addr + n >= addr)
                return &r.data[addr - r.base];
        char buf[64];
        std::snprintf(buf, sizeof buf, "bad address 0x%llx", static_cast<unsigned long long>(addr));
        fail(buf);
    }
    std::uint64_t read(std::uint64_t addr, int n) {
        unsigned char* p = at(addr, n);
        std::uint64_t v = 0;
        for (int i = n - 1; i >= 0; --i) v = (v << 8) | p[i];
        return v;
    }
    void write(std::uint64_t addr, std::uint64_t v, int n) {
        unsigned char* p = at(addr, n);
        for (int i = 0; i < n; ++i) p[i] = static_cast<unsigned char>(v >> (8 * i));
    }

    static std::uint64_t maskOf(bool is64) { return is64 ? ~0ULL : 0xFFFFFFFFULL; }
    static std::int64_t sext(std::uint64_t v, int bits) {
        if (bits >= 64) return static_cast<std::int64_t>(v);
        std::uint64_t m = 1ULL << (bits - 1);
        v &= (1ULL << bits) - 1;
        return static_cast<std::int64_t>((v ^ m) - m);
    }

    // Register 31 is the zero register unless spForm.
    std::uint64_t getX(unsigned r, bool is64, bool spForm = false) const {
        std::uint64_t v = r == 31 ? (spForm ? sp_ : 0) : x_[r];
        return v & maskOf(is64);
    }
    void setX(unsigned r, std::uint64_t v, bool is64, bool spForm = false) {
        v &= maskOf(is64);
        if (r == 31) {
            if (spForm) sp_ = v;
        } else {
            x_[r] = v;
        }
    }

    bool cond(unsigned c) const {
        bool r = false;
        switch (c >> 1) {
        case 0: r = z_; break;
        case 1: r = c_; break;
        case 2: r = n_; break;
        case 3: r = v_; break;
        case 4: r = c_ && !z_; break;
        case 5: r = n_ == v_; break;
        case 6: r = n_ == v_ && !z_; break;
        default: r = true; break;
        }
        return (c & 1) && c != 15 ? !r : r;
    }

    // AddWithCarry from the manual's pseudocode.
    std::uint64_t addc(std::uint64_t a, std::uint64_t b, unsigned cin, bool is64, bool setFlags) {
        int bits = is64 ? 64 : 32;
        a &= maskOf(is64);
        b &= maskOf(is64);
        U128 us = static_cast<U128>(a) + b + cin;
        S128 ss = static_cast<S128>(sext(a, bits)) + sext(b, bits) + cin;
        std::uint64_t r = static_cast<std::uint64_t>(us) & maskOf(is64);
        if (setFlags) {
            n_ = (r >> (bits - 1)) & 1;
            z_ = r == 0;
            c_ = static_cast<std::uint64_t>(us >> bits) & 1;
            v_ = ss != static_cast<S128>(sext(r, bits));
        }
        return r;
    }

    static std::uint64_t shiftValue(std::uint64_t v, unsigned type, unsigned amount, bool is64) {
        int bits = is64 ? 64 : 32;
        v &= maskOf(is64);
        amount %= static_cast<unsigned>(bits);
        if (amount == 0) return v;
        switch (type) {
        case 0: return (v << amount) & maskOf(is64);
        case 1: return v >> amount;
        case 2: return static_cast<std::uint64_t>(sext(v, bits) >> amount) & maskOf(is64);
        default: return ((v >> amount) | (v << (bits - amount))) & maskOf(is64);
        }
    }

    static double asDouble(std::uint64_t v) {
        double d;
        std::memcpy(&d, &v, 8);
        return d;
    }
    static std::uint64_t fromDouble(double d) {
        std::uint64_t v;
        std::memcpy(&v, &d, 8);
        return v;
    }
    static float asFloat(std::uint64_t v) {
        std::uint32_t u = static_cast<std::uint32_t>(v);
        float f;
        std::memcpy(&f, &u, 4);
        return f;
    }
    static std::uint64_t fromFloat(float f) {
        std::uint32_t u;
        std::memcpy(&u, &f, 4);
        return u;
    }

    void syscall();
    void step();
    void loadStore(std::uint32_t w);
    void loadStorePair(std::uint32_t w);
    void floatOp(std::uint32_t w);
    bool simdOp(std::uint32_t w);  // the Advanced SIMD (NEON) instructions of design note 61; false: not one of them
};

inline void Machine::syscall() {
    resumePc_ = pc_ + 4;
    std::uint64_t nr = x_[8];
    const long pidBefore = pid;
    if (signalCall(nr) || (hook && hook(*this, hookContext))) {
        if (pid != pidBefore) {  // the hook forked and this is the child: only the calling thread goes on (fork(2))
            Thread me = threads_[cur_];
            me.id = pid;
            threads_.assign(1, me);
            cur_ = 0;
        }
        deliver();
        return;
    }
    if (nr == 94) {
        res_.ok = true;
        res_.exitCode = static_cast<int>(x_[0] & 0xFF);
        done_ = true;
    } else if (nr == 93) {  // exit: this thread only
        endThread(static_cast<int>(x_[0]));
    } else if (nr == 220) {  // clone(flags, stack, ...): threads of the same memory only
        const std::uint64_t kNeed = 0x100 | 0x800 | 0x10000;  // CLONE_VM, CLONE_SIGHAND, CLONE_THREAD
        if ((x_[0] & kNeed) != kNeed || x_[1] == 0) {
            x_[0] = static_cast<std::uint64_t>(-22);  // EINVAL: processes are the hook's (fork); no other clone here
        } else {
            Thread child;
            saveThread(child);
            child.x[0] = 0;
            child.sp = x_[1];
            child.pc = pc_ + 4;
            child.id = pid + static_cast<long>(threads_.size());  // a thread number of its own, not the pid
            child.blocked = blocked_;  // a new thread starts with its creator's mask and nothing pending (clone(2))
            // CLONE_CHILD_CLEARTID: the tid word is in x4 (or x2/x3: the callers here pass it in all three)
            if (x_[0] & 0x200000) child.clearTid = x_[4];
            threads_.push_back(child);
            x_[0] = static_cast<std::uint64_t>(child.id);
        }
    } else if (nr == 98) {  // futex(addr, op, value, timeout)
        unsigned op = static_cast<unsigned>(x_[1] & 127);
        if (op == 0) {  // FUTEX_WAIT: sleep while *addr == value; a timeout is a relative timespec at x3 (timeOut)
            std::uint64_t ns = 0;
            if (x_[3] != 0) ns = read(x_[3], 8) * 1000000000ULL + read(x_[3] + 8, 8);
            if (read(x_[0], 4) != (x_[2] & 0xFFFFFFFFULL)) {
                x_[0] = static_cast<std::uint64_t>(-11);  // EAGAIN
            } else if (x_[3] != 0 && ns == 0) {
                x_[0] = static_cast<std::uint64_t>(-110);  // a timeout of 0: ETIMEDOUT at once
            } else {
                threads_[cur_].waiting = true;
                threads_[cur_].waitAddr = x_[0];
                threads_[cur_].waitNs = ns;
                x_[0] = 0;
                switchNow_ = true;
            }
        } else if (op == 1) {  // FUTEX_WAKE
            x_[0] = static_cast<std::uint64_t>(wake(x_[0], x_[2]));
        } else {
            x_[0] = static_cast<std::uint64_t>(-38);
        }
    } else if (nr == 124) {  // sched_yield
        x_[0] = 0;
        switchNow_ = true;
    } else if (nr == 178) {  // gettid: each thread its own number, the first thread the pid
        x_[0] = static_cast<std::uint64_t>(threads_[cur_].id);
    } else if (nr == 64 || nr == 66) {  // write(fd, buf, count), writev(fd, iov, count)
        std::uint64_t fd = x_[0];
        if (fd == 1 || fd == 2) {
            std::uint64_t pieces = nr == 64 ? 1 : x_[2], total = 0;
            for (std::uint64_t i = 0; i < pieces; ++i) {
                std::uint64_t buf = x_[1], n = x_[2];
                if (nr == 66) {
                    buf = read(x_[1] + 16 * i, 8);
                    n = read(x_[1] + 16 * i + 8, 8);
                }
                const unsigned char* p = n ? at(buf, static_cast<int>(n)) : nullptr;
                std::string text(reinterpret_cast<const char*>(p), static_cast<std::size_t>(n));
                res_.out += text;
                (fd == 1 ? res_.out1 : res_.out2) += text;
                total += n;
            }
            x_[0] = total;
        } else {
            x_[0] = static_cast<std::uint64_t>(-9);  // EBADF
        }
    } else if (nr == 172) {  // getpid
        x_[0] = static_cast<std::uint64_t>(pid);
    } else if (nr == 214) {  // brk(addr): an address outside the area just asks where it ends
        Region& h = regions_[heap_];
        std::uint64_t cur = h.base + h.data.size();
        if (x_[0] >= h.base && x_[0] - h.base <= kHeapMax) {
            h.data.resize(static_cast<std::size_t>(x_[0] - h.base), 0);
            cur = x_[0];
        }
        x_[0] = cur;
    } else if (nr == 222) {  // mmap(addr, len, prot, flags, fd, off): anonymous memory only
        std::uint64_t len = (x_[1] + 4095) & ~4095ULL;
        if ((x_[3] & 0x20) == 0 || len == 0 || len > kHeapMax) {
            x_[0] = static_cast<std::uint64_t>(-22);  // EINVAL
        } else {
            Region r;
            r.base = mmapNext_;
            r.data.assign(static_cast<std::size_t>(len), 0);
            mmapNext_ += len + 4096;
            regions_.push_back(std::move(r));
            x_[0] = regions_.back().base;
        }
    } else if (nr == 215) {  // munmap: a whole mapping that mmap made goes away
        for (std::size_t i = 0; i < regions_.size(); ++i)
            if (regions_[i].base == x_[0] && x_[0] >= 0x40000000ULL && i > heap_) {
                regions_.erase(regions_.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        x_[0] = 0;
    } else if (nr == 226 || nr == 57) {  // mprotect (a guard page is not modelled), close: nothing to do
        x_[0] = 0;
    } else if (nr == 233 && x_[2] <= 3) {  // madvise NORMAL, RANDOM, SEQUENTIAL, WILLNEED: no change to the memory
        x_[0] = 0;
    } else if (nr == 63) {  // read: every descriptor is at its end
        x_[0] = 0;
    } else if (nr == 56) {  // openat: there are no files
        x_[0] = static_cast<std::uint64_t>(-2);  // ENOENT
    } else {
        x_[0] = static_cast<std::uint64_t>(-38);  // ENOSYS
    }
    deliver();
}

// The signal calls about this program itself (true: answered, result in x0).
inline bool Machine::signalCall(std::uint64_t nr) {
    const std::uint64_t kUnblockable = (1ULL << 8) | (1ULL << 18);  // SIGKILL, SIGSTOP
    auto self = [&](std::uint64_t p) { return static_cast<std::int32_t>(p) == static_cast<std::int32_t>(pid); };
    auto bit = [](std::uint64_t sig) { return 1ULL << (sig - 1); };
    std::uint64_t sig = 0;
    std::uint64_t* to = &pending_;  // kill: the process; tgkill: one thread
    switch (nr) {
    case 129:  // kill(pid, sig): to itself (or its process group, 0)
        if (!self(x_[0]) && static_cast<std::int32_t>(x_[0]) != 0) return false;
        sig = x_[1];
        break;
    case 131: {  // tgkill(pid, tid, sig): to one thread of the program
        if (!self(x_[0])) return false;
        sig = x_[2];
        to = nullptr;
        for (std::size_t i = 0; i < threads_.size(); ++i)
            if (threads_[i].alive && static_cast<std::int32_t>(threads_[i].id) == static_cast<std::int32_t>(x_[1]))
                to = i == cur_ ? &threadPending_ : &threads_[i].pending;
        if (!to) {
            x_[0] = static_cast<std::uint64_t>(-3);  // ESRCH
            return true;
        }
        break;
    }
    case 134: {  // rt_sigaction(sig, act, old, 8): { handler, flags, restorer, mask }
        sig = x_[0];
        if (sig < 1 || sig > 64 || ((sig == 9 || sig == 19) && x_[1])) {
            x_[0] = static_cast<std::uint64_t>(-22);  // EINVAL
            return true;
        }
        SigAction& a = sig_[sig];
        if (x_[2]) {
            write(x_[2], a.handler, 8);
            write(x_[2] + 8, a.flags, 8);
            write(x_[2] + 16, a.restorer, 8);
            write(x_[2] + 24, a.mask, 8);
        }
        if (x_[1]) {
            a.handler = read(x_[1], 8);
            a.flags = read(x_[1] + 8, 8);
            a.restorer = read(x_[1] + 16, 8);
            a.mask = read(x_[1] + 24, 8) & ~kUnblockable;
        }
        x_[0] = 0;
        return true;
    }
    case 135: {  // rt_sigprocmask(how, set, old, 8)
        std::uint64_t old = blocked_;
        if (x_[1]) {
            std::uint64_t set = read(x_[1], 8) & ~kUnblockable;
            if (x_[0] == 0) blocked_ |= set;
            else if (x_[0] == 1) blocked_ &= ~set;
            else if (x_[0] == 2) blocked_ = set;
            else {
                x_[0] = static_cast<std::uint64_t>(-22);
                return true;
            }
        }
        if (x_[2]) write(x_[2], old, 8);
        x_[0] = 0;
        return true;
    }
    case 137: {  // rt_sigtimedwait(set, info, timeout, 8): a signal already pending, or none at once
        std::uint64_t want = read(x_[0], 8), ready = (threadPending_ | pending_) & want;
        if (!ready) {
            if (!x_[2] || read(x_[2], 8) != 0 || read(x_[2] + 8, 8) != 0)
                fail("rt_sigtimedwait would wait for a signal from outside the program (not modelled)");
            x_[0] = static_cast<std::uint64_t>(-11);  // EAGAIN
            return true;
        }
        std::uint64_t& from = (threadPending_ & want) ? threadPending_ : pending_;  // its own signals first
        sig = static_cast<std::uint64_t>(__builtin_ctzll(from & want)) + 1;
        from &= ~bit(sig);
        if (x_[1]) {
            for (int k = 0; k < 128; k += 8) write(x_[1] + k, 0, 8);
            write(x_[1], sig, 4);
            write(x_[1] + 16, static_cast<std::uint64_t>(pid), 4);
        }
        x_[0] = sig;
        return true;
    }
    case 139: {  // rt_sigreturn: back to what the handler interrupted
        if (handlers_.empty()) fail("rt_sigreturn with no signal handler running");
        const Interrupted& i = handlers_.back();
        std::memcpy(x_, i.x, sizeof x_);
        std::memcpy(f_, i.f, sizeof f_);
        sp_ = i.sp;
        resumePc_ = i.pc;
        blocked_ = i.blocked;
        n_ = i.n;
        z_ = i.z;
        c_ = i.c;
        v_ = i.v;
        handlers_.pop_back();
        return true;
    }
    default: return false;
    }
    // kill or tgkill to itself
    if (sig > 64) {
        x_[0] = static_cast<std::uint64_t>(-22);
        return true;
    }
    if (sig) *to |= bit(sig);
    x_[0] = 0;
    return true;
}

// The lowest pending signal that the running thread does not block, as its system call returns: one sent to this
// thread first, then one sent to the process (which goes to the first thread that does not block it and makes a system
// call; a thread waiting in futex is not interrupted, not modelled).
inline void Machine::deliver() {
    if (done_ || !threads_[cur_].alive || threads_[cur_].waiting) return;  // it ended, or it sleeps in futex
    std::uint64_t& from = (threadPending_ & ~blocked_) ? threadPending_ : pending_;
    std::uint64_t ready = from & ~blocked_;
    if (!ready) return;
    std::uint64_t sig = static_cast<std::uint64_t>(__builtin_ctzll(ready)) + 1;
    from &= ~(1ULL << (sig - 1));
    SigAction& a = sig_[sig];
    if (a.handler == 1) return;  // SIG_IGN
    if (a.handler == 0) {        // SIG_DFL: ignored (SIGCHLD, SIGCONT, SIGURG, SIGWINCH) or the end of the program
        if (sig == 17 || sig == 18 || sig == 23 || sig == 28) return;
        if (sig >= 19 && sig <= 22) fail("a stop signal (not modelled)");
        res_.ok = true;
        res_.signal = static_cast<int>(sig);
        res_.exitCode = 128 + static_cast<int>(sig);
        done_ = true;
        return;
    }
    if (!(a.flags & 0x04000000)) fail("a signal handler with no restorer (SA_RESTORER)");
    Interrupted i;
    std::memcpy(i.x, x_, sizeof x_);
    std::memcpy(i.f, f_, sizeof f_);
    i.sp = sp_;
    i.pc = resumePc_;
    i.blocked = blocked_;
    i.n = n_;
    i.z = z_;
    i.c = c_;
    i.v = v_;
    handlers_.push_back(i);
    std::uint64_t info = (sp_ - 128) & ~15ULL;  // the siginfo, below what the program was using
    for (int k = 0; k < 128; k += 8) write(info + k, 0, 8);
    write(info, sig, 4);
    write(info + 16, static_cast<std::uint64_t>(pid), 4);
    blocked_ |= a.mask | ((a.flags & 0x40000000) ? 0 : (1ULL << (sig - 1)));  // SA_NODEFER
    std::uint64_t handler = a.handler, restorer = a.restorer;
    if (a.flags & 0x80000000) a.handler = 0;  // SA_RESETHAND
    x_[0] = sig;
    x_[1] = (a.flags & 4) ? info : 0;  // SA_SIGINFO
    x_[2] = 0;
    x_[30] = restorer;
    sp_ = info - 16;
    resumePc_ = handler;
}

inline void Machine::loadStorePair(std::uint32_t w) {
    // opc 101 V type L imm7 Rt2 Rn Rt; type 001 post-index, 010 signed offset, 011 pre-index.
    unsigned opc = w >> 30, type = (w >> 23) & 7, load = (w >> 22) & 1;
    unsigned rt2 = (w >> 10) & 31, rn = (w >> 5) & 31, rt = w & 31;
    if (((w >> 26) & 1) || opc == 1 || opc == 3) fail("unsupported pair");
    bool is64 = opc == 2;
    int bytes = is64 ? 8 : 4;
    std::int64_t off = sext((w >> 15) & 0x7F, 7) * bytes;
    std::uint64_t base = getX(rn, true, true);
    std::uint64_t addr = type == 1 ? base : base + static_cast<std::uint64_t>(off);
    if (type != 1 && type != 2 && type != 3) fail("unsupported pair type");
    if (load) {
        std::uint64_t a = read(addr, bytes), b = read(addr + bytes, bytes);
        setX(rt, a, is64);
        setX(rt2, b, is64);
    } else {
        write(addr, getX(rt, is64), bytes);
        write(addr + bytes, getX(rt2, is64), bytes);
    }
    if (type == 1) setX(rn, base + static_cast<std::uint64_t>(off), true, true);
    if (type == 3) setX(rn, addr, true, true);
}

inline void Machine::loadStore(std::uint32_t w) {
    unsigned size = w >> 30, vec = (w >> 26) & 1, opc = (w >> 22) & 3;
    unsigned rn = (w >> 5) & 31, rt = w & 31;
    std::uint64_t base = getX(rn, true, true);
    int bytes = 1 << size;
    if (vec && size == 0 && opc >= 2) bytes = 16;
    std::uint64_t addr = 0;
    unsigned mode = 0;  // 0 plain, 1 post, 3 pre
    if ((w >> 24) & 1) {
        addr = base + static_cast<std::uint64_t>((w >> 10) & 0xFFF) * static_cast<std::uint64_t>(bytes);
    } else if ((w >> 21) & 1) {
        if (((w >> 10) & 3) != 2) fail("unsupported register-offset form");
        unsigned rm = (w >> 16) & 31, option = (w >> 13) & 7, s = (w >> 12) & 1;
        if (option != 3) fail("unsupported extend");
        std::uint64_t idx = getX(rm, true);
        if (s) idx <<= size;
        addr = base + idx;
    } else {
        mode = (w >> 10) & 3;
        std::int64_t imm9 = sext((w >> 12) & 0x1FF, 9);
        if (mode == 2) fail("unprivileged access");
        addr = mode == 1 ? base : base + static_cast<std::uint64_t>(imm9);
        if (mode == 1) setX(rn, base + static_cast<std::uint64_t>(imm9), true, true);
        if (mode == 3) setX(rn, addr, true, true);
    }
    if (vec) {
        bool isLoad = opc & 1;
        if (isLoad) {
            f_[rt][0] = read(addr, bytes > 8 ? 8 : bytes);
            f_[rt][1] = bytes == 16 ? read(addr + 8, 8) : 0;
        } else {
            write(addr, f_[rt][0], bytes > 8 ? 8 : bytes);
            if (bytes == 16) write(addr + 8, f_[rt][1], 8);
        }
        return;
    }
    if (opc == 0) {
        write(addr, getX(rt, true), bytes);
    } else if (opc == 1) {
        setX(rt, read(addr, bytes), true);
    } else {  // sign-extending load: opc 10 to a 64-bit register, 11 to a 32-bit one
        std::uint64_t v = static_cast<std::uint64_t>(sext(read(addr, bytes), bytes * 8));
        setX(rt, v, opc == 2);
    }
}

inline void Machine::floatOp(std::uint32_t w) {
    unsigned ftype = (w >> 22) & 3, rn = (w >> 5) & 31, rd = w & 31, rm = (w >> 16) & 31;
    bool dbl = ftype == 1;
    if (ftype > 1) fail("half precision not supported");
    auto get = [&](unsigned r) { return dbl ? f_[r][0] : (f_[r][0] & 0xFFFFFFFFULL); };
    auto put = [&](unsigned r, std::uint64_t bitsValue) {
        f_[r][0] = dbl ? bitsValue : (bitsValue & 0xFFFFFFFFULL);
        f_[r][1] = 0;
    };
    auto val = [&](unsigned r) { return dbl ? asDouble(f_[r][0]) : static_cast<double>(asFloat(f_[r][0])); };
    auto store = [&](unsigned r, double d) { put(r, dbl ? fromDouble(d) : fromFloat(static_cast<float>(d))); };
    if (((w >> 10) & 3) == 2 && ((w >> 21) & 1)) {  // two sources: opcode at bit 12
        unsigned opcode = (w >> 12) & 0xF;
        if (dbl) {
            double a = asDouble(f_[rn][0]), b = asDouble(f_[rm][0]), r = 0;
            switch (opcode) {
            case 0: r = a * b; break;
            case 1: r = a / b; break;
            case 2: r = a + b; break;
            case 3: r = a - b; break;
            default: fail("unsupported float operation");
            }
            put(rd, fromDouble(r));
        } else {
            float a = asFloat(f_[rn][0]), b = asFloat(f_[rm][0]), r = 0;
            switch (opcode) {
            case 0: r = a * b; break;
            case 1: r = a / b; break;
            case 2: r = a + b; break;
            case 3: r = a - b; break;
            default: fail("unsupported float operation");
            }
            put(rd, fromFloat(r));
        }
        return;
    }
    if (((w >> 10) & 0x3F) == 8 && ((w >> 21) & 1)) {  // FCMP Rn, Rm (and the zero form)
        double a = val(rn), b = ((w >> 3) & 1) ? 0.0 : val(rm);
        if (a != a || b != b) { n_ = false; z_ = false; c_ = true; v_ = true; }
        else if (a == b) { n_ = false; z_ = true; c_ = true; v_ = false; }
        else if (a < b) { n_ = true; z_ = false; c_ = false; v_ = false; }
        else { n_ = false; z_ = false; c_ = true; v_ = false; }
        return;
    }
    if (((w >> 10) & 0x1F) == 0x10 && ((w >> 21) & 1)) {  // one source
        unsigned opcode = (w >> 15) & 0x3F;
        if (opcode == 0) put(rd, get(rn));
        else if (opcode == 3) store(rd, dbl ? std::sqrt(asDouble(f_[rn][0])) : static_cast<double>(std::sqrt(asFloat(f_[rn][0]))));
        else if (opcode == 4 && dbl) {  // FCVT Sd, Dn
            f_[rd][0] = fromFloat(static_cast<float>(asDouble(f_[rn][0])));
            f_[rd][1] = 0;
        } else if (opcode == 5 && !dbl) {  // FCVT Dd, Sn
            f_[rd][0] = fromDouble(static_cast<double>(asFloat(f_[rn][0])));
            f_[rd][1] = 0;
        } else fail("unsupported one-source float operation");
        return;
    }
    if (((w >> 10) & 0x3F) == 0 && ((w >> 21) & 1)) {  // between integer and float registers
        bool is64 = (w >> 31) & 1;
        unsigned rmode = (w >> 19) & 3, opcode = (w >> 16) & 7;
        if (rmode == 0 && opcode == 2) {  // SCVTF
            double d = static_cast<double>(sext(getX(rn, is64), is64 ? 64 : 32));
            if (dbl) put(rd, fromDouble(d));
            else put(rd, fromFloat(static_cast<float>(sext(getX(rn, is64), is64 ? 64 : 32))));
        } else if (rmode == 3 && opcode == 0) {  // FCVTZS: toward zero, saturating, NaN is 0
            double d = val(rn);
            std::int64_t lo = is64 ? INT64_MIN : INT32_MIN, hi = is64 ? INT64_MAX : INT32_MAX;
            std::int64_t r;
            if (d != d) r = 0;
            else if (d >= static_cast<double>(hi)) r = hi;
            else if (d <= static_cast<double>(lo)) r = lo;
            else r = static_cast<std::int64_t>(d);
            setX(rd, static_cast<std::uint64_t>(r), is64);
        } else if (rmode == 0 && opcode == 6) {  // FMOV general <- float
            setX(rd, dbl ? f_[rn][0] : (f_[rn][0] & 0xFFFFFFFFULL), is64);
        } else if (rmode == 0 && opcode == 7) {  // FMOV float <- general
            f_[rd][0] = getX(rn, is64);
            f_[rd][1] = 0;
        } else {
            fail("unsupported float/integer conversion");
        }
        return;
    }
    fail("unsupported floating-point instruction");
}

// Advanced SIMD, the 128-bit forms (Q = 1) the vector selection emits (arm64/vector.cpp), from the manual's encoding
// tables and instruction descriptions: three same (integer and float arithmetic, compares, min/max, shifts by register,
// logic and BSL, pairwise adds), two-register miscellaneous (NOT, ABS, NEG, FABS, FNEG, FSQRT, SCVTF, UCVTF, FCVTZS),
// across lanes (ADDV, UMAXV, UMINV), copy (DUP, INS, SMOV, UMOV), shift by immediate (SHL, SSHR, USHR) and TBL. Each
// lane is computed on its own; float lanes with the host's IEEE arithmetic in their own width.
inline bool Machine::simdOp(std::uint32_t w) {
    unsigned rd = w & 31, rn = (w >> 5) & 31, rm = (w >> 16) & 31;
    unsigned q = (w >> 30) & 1, uBit = (w >> 29) & 1, size = (w >> 22) & 3;
    unsigned char a[16], b[16], d[16], r[16] = {};
    std::memcpy(a, f_[rn], 16);
    std::memcpy(b, f_[rm], 16);
    std::memcpy(d, f_[rd], 16);
    auto lane = [](const unsigned char* v, int es, int i) {
        std::uint64_t x = 0;
        std::memcpy(&x, v + i * es, static_cast<std::size_t>(es));
        return x;
    };
    auto setLane = [](unsigned char* v, int es, int i, std::uint64_t x) { std::memcpy(v + i * es, &x, static_cast<std::size_t>(es)); };
    auto signedOf = [](std::uint64_t x, int es) { return sext(x, 8 * es); };
    auto ones = [](int es) { return es == 8 ? ~0ULL : ((1ULL << (8 * es)) - 1); };
    auto writeBack = [&]() {
        std::memcpy(f_[rd], r, 16);
        if (!q) f_[rd][1] = 0;
    };
    auto fl = [](std::uint64_t x) { return asFloat(x); };
    auto db = [](std::uint64_t x) { return asDouble(x); };
    if ((w & 0x9F200400u) == 0x0E200400u) {  // three same
        unsigned opcode = (w >> 11) & 31;
        if (!q) fail("64-bit SIMD form not supported");
        if (opcode >= 0x18) {  // floating point: size = a:sz
            bool dblLane = size & 1, aBit = (size >> 1) & 1;
            int es = dblLane ? 8 : 4, n = 16 / es;
            for (int i = 0; i < n; ++i) {
                std::uint64_t x = lane(a, es, i), y = lane(b, es, i), out = 0;
                auto arith = [&](int k) {
                    if (dblLane) {
                        double p = db(x), s2 = db(y), o = k == 0 ? p + s2 : k == 1 ? p - s2 : k == 2 ? p * s2 : p / s2;
                        return fromDouble(o);
                    }
                    float p = fl(x), s2 = fl(y), o = k == 0 ? p + s2 : k == 1 ? p - s2 : k == 2 ? p * s2 : p / s2;
                    return fromFloat(o);
                };
                auto cmp = [&](int k) {  // 0 eq, 1 ge, 2 gt: false for an unordered pair
                    double p = dblLane ? db(x) : static_cast<double>(fl(x)), s2 = dblLane ? db(y) : static_cast<double>(fl(y));
                    bool t = k == 0 ? p == s2 : k == 1 ? p >= s2 : p > s2;
                    return t ? ones(es) : 0;
                };
                if (opcode == 0x1A && !uBit) out = arith(aBit ? 1 : 0);  // FADD, FSUB
                else if (opcode == 0x1A && uBit && !aBit) {               // FADDP: pairs of a, then pairs of b
                    const unsigned char* src = i < n / 2 ? a : b;
                    int j = (i % (n / 2)) * 2;
                    x = lane(src, es, j);
                    y = lane(src, es, j + 1);
                    out = arith(0);
                } else if (opcode == 0x1B && uBit && !aBit) out = arith(2);  // FMUL
                else if (opcode == 0x1F && uBit && !aBit) out = arith(3);    // FDIV
                else if (opcode == 0x1C && !uBit && !aBit) out = cmp(0);     // FCMEQ
                else if (opcode == 0x1C && uBit) out = cmp(aBit ? 2 : 1);    // FCMGT, FCMGE
                else fail("unsupported SIMD float operation");
                setLane(r, es, i, out);
            }
            writeBack();
            return true;
        }
        int es = 1 << size, n = 16 / es, nbits = 8 * es;
        if (opcode == 0x03) {  // logic on all 128 bits
            for (int i = 0; i < 16; ++i) {
                unsigned x = a[i], y = b[i], z = d[i], o = 0;
                if (!uBit && size == 0) o = x & y;           // AND
                else if (!uBit && size == 1) o = x & ~y;     // BIC
                else if (!uBit && size == 2) o = x | y;      // ORR
                else if (uBit && size == 0) o = x ^ y;       // EOR
                else if (uBit && size == 1) o = (z & x) | (~z & y);  // BSL
                else fail("unsupported SIMD logical operation");
                r[i] = static_cast<unsigned char>(o);
            }
            writeBack();
            return true;
        }
        for (int i = 0; i < n; ++i) {
            std::uint64_t x = lane(a, es, i), y = lane(b, es, i), out = 0;
            std::int64_t sx = signedOf(x, es), sy = signedOf(y, es);
            switch (opcode) {
            case 0x10: out = uBit ? x - y : x + y; break;  // SUB, ADD
            case 0x13:
                if (uBit || size == 3) fail("unsupported SIMD multiply");
                out = x * y;  // MUL
                break;
            case 0x06: out = (uBit ? x > y : sx > sy) ? ones(es) : 0; break;    // CMHI, CMGT
            case 0x07: out = (uBit ? x >= y : sx >= sy) ? ones(es) : 0; break;  // CMHS, CMGE
            case 0x11: out = (uBit ? x == y : (x & y) != 0) ? ones(es) : 0; break;  // CMEQ, CMTST
            case 0x0C: case 0x0D: {  // SMAX, SMIN, UMAX, UMIN
                if (size == 3) fail("unsupported 64-bit SIMD min/max");
                bool greater = uBit ? x > y : sx > sy;
                out = (opcode == 0x0C) == greater ? x : y;
                break;
            }
            case 0x08: {  // SSHL, USHL: by the signed low byte of y's lane; negative shifts right
                int sh = static_cast<int>(static_cast<std::int8_t>(y & 0xFF));
                if (sh >= 0) out = sh >= nbits ? 0 : x << sh;
                else if (uBit) out = -sh >= nbits ? 0 : x >> -sh;
                else out = static_cast<std::uint64_t>(sx >> (-sh >= nbits ? nbits - 1 : -sh));
                break;
            }
            case 0x17: {  // ADDP: pairs of a, then pairs of b
                if (uBit) fail("unsupported SIMD pairwise operation");
                const unsigned char* src = i < n / 2 ? a : b;
                int j = (i % (n / 2)) * 2;
                out = lane(src, es, j) + lane(src, es, j + 1);
                break;
            }
            default: fail("unsupported SIMD integer operation");
            }
            setLane(r, es, i, out & ones(es));
        }
        writeBack();
        return true;
    }
    if ((w & 0x9F3E0C00u) == 0x0E200800u) {  // two-register miscellaneous
        unsigned opcode = (w >> 12) & 31;
        if (!q) fail("64-bit SIMD form not supported");
        if (opcode == 0x05 && !uBit && size == 0) {  // CNT: each byte its count of 1 bits
            for (int i = 0; i < 16; ++i) {
                unsigned n = 0;
                for (unsigned v = a[i]; v != 0; v &= v - 1) ++n;
                r[i] = static_cast<unsigned char>(n);
            }
            writeBack();
            return true;
        }
        if (opcode == 0x05 && uBit && size == 0) {  // NOT
            for (int i = 0; i < 16; ++i) r[i] = static_cast<unsigned char>(~a[i]);
            writeBack();
            return true;
        }
        if (opcode == 0x0B) {  // ABS, NEG
            int es = 1 << size;
            for (int i = 0; i < 16 / es; ++i) {
                std::uint64_t x = lane(a, es, i);
                std::int64_t sx = signedOf(x, es);
                std::uint64_t out = uBit ? 0 - x : (sx < 0 ? 0 - x : x);
                setLane(r, es, i, out & ones(es));
            }
            writeBack();
            return true;
        }
        bool dblLane = size & 1;
        int es = dblLane ? 8 : 4;
        for (int i = 0; i < 16 / es; ++i) {
            std::uint64_t x = lane(a, es, i), out = 0;
            std::uint64_t sign = dblLane ? (1ULL << 63) : (1ULL << 31);
            if (opcode == 0x0F && size >= 2) out = uBit ? x ^ sign : x & ~sign;  // FNEG, FABS
            else if (opcode == 0x1F && size >= 2 && uBit)                        // FSQRT
                out = dblLane ? fromDouble(std::sqrt(db(x))) : fromFloat(std::sqrt(fl(x)));
            else if (opcode == 0x1D && size < 2) {  // SCVTF, UCVTF
                if (dblLane) out = fromDouble(uBit ? static_cast<double>(x) : static_cast<double>(static_cast<std::int64_t>(x)));
                else out = fromFloat(uBit ? static_cast<float>(static_cast<std::uint32_t>(x))
                                          : static_cast<float>(static_cast<std::int32_t>(static_cast<std::uint32_t>(x))));
            } else if (opcode == 0x1B && size >= 2 && !uBit) {  // FCVTZS: toward zero, saturating, NaN is 0
                double v = dblLane ? db(x) : static_cast<double>(fl(x));
                double hi = dblLane ? 9223372036854775808.0 : 2147483648.0;
                std::int64_t o;
                if (v != v) o = 0;
                else if (v >= hi) o = dblLane ? INT64_MAX : INT32_MAX;
                else if (v <= -hi) o = dblLane ? INT64_MIN : INT32_MIN;
                else o = static_cast<std::int64_t>(v);
                out = static_cast<std::uint64_t>(o) & ones(es);
            } else {
                fail("unsupported SIMD two-register operation");
            }
            setLane(r, es, i, out);
        }
        writeBack();
        return true;
    }
    if ((w & 0x9F3E0C00u) == 0x0E300800u) {  // across lanes: the result in lane 0, the rest of the register 0
        unsigned opcode = (w >> 12) & 31;
        int es = 1 << size;
        if (!q || size == 3) fail("unsupported across-lanes form");
        std::uint64_t acc = lane(a, es, 0);
        for (int i = 1; i < 16 / es; ++i) {
            std::uint64_t x = lane(a, es, i);
            if (opcode == 0x1B && !uBit) acc += x;                 // ADDV
            else if (opcode == 0x0A && uBit) acc = x > acc ? x : acc;  // UMAXV
            else if (opcode == 0x1A && uBit) acc = x < acc ? x : acc;  // UMINV
            else fail("unsupported across-lanes operation");
        }
        f_[rd][0] = acc & ones(es);
        f_[rd][1] = 0;
        return true;
    }
    if ((w & 0x9FE08400u) == 0x0E000400u) {  // copy
        unsigned op = uBit, imm5 = (w >> 16) & 31, imm4 = (w >> 11) & 15;
        int sh = 0;
        while (sh < 4 && !((imm5 >> sh) & 1)) ++sh;
        if (sh == 4) fail("bad SIMD copy size");
        int es = 1 << sh, index = static_cast<int>(imm5 >> (sh + 1));
        if (op == 1) {  // INS (element)
            if (!q) fail("bad INS");
            std::memcpy(r, d, 16);
            setLane(r, es, index, lane(a, es, static_cast<int>(imm4 >> sh)));
            writeBack();
            return true;
        }
        if (imm4 == 0 || imm4 == 1) {  // DUP (element), DUP (general)
            std::uint64_t x = imm4 == 0 ? lane(a, es, index) : (getX(rn, true) & ones(es));
            for (int i = 0; i < 16 / es; ++i) setLane(r, es, i, x);
            writeBack();
            return true;
        }
        if (imm4 == 3 && q) {  // INS (general)
            std::memcpy(r, d, 16);
            setLane(r, es, index, getX(rn, true) & ones(es));
            writeBack();
            return true;
        }
        if (imm4 == 5) {  // SMOV
            setX(rd, static_cast<std::uint64_t>(signedOf(lane(a, es, index), es)) & maskOf(q), q);
            return true;
        }
        if (imm4 == 7) {  // UMOV
            setX(rd, lane(a, es, index), q);
            return true;
        }
        fail("unsupported SIMD copy");
    }
    if ((w & 0x9F800400u) == 0x0F000400u && ((w >> 19) & 15)) {  // shift by immediate
        unsigned immh = (w >> 19) & 15, immhb = (w >> 16) & 127, opcode = (w >> 11) & 31;
        if (!q) fail("64-bit SIMD form not supported");
        int es = immh >= 8 ? 8 : immh >= 4 ? 4 : immh >= 2 ? 2 : 1, nbits = 8 * es;
        for (int i = 0; i < 16 / es; ++i) {
            std::uint64_t x = lane(a, es, i), out = 0;
            if (opcode == 0x0A && !uBit) out = x << (static_cast<int>(immhb) - nbits);  // SHL
            else if (opcode == 0x00) {                                                 // SSHR, USHR
                int sh = 2 * nbits - static_cast<int>(immhb);
                if (uBit) out = sh >= 64 ? 0 : x >> sh;
                else out = static_cast<std::uint64_t>(signedOf(x, es) >> (sh >= nbits ? nbits - 1 : sh));
            } else {
                fail("unsupported SIMD shift");
            }
            setLane(r, es, i, out & ones(es));
        }
        writeBack();
        return true;
    }
    if ((w & 0xBFE08C00u) == 0x0E000000u) {  // TBL
        unsigned len = (w >> 13) & 3;
        unsigned char table[64];
        for (unsigned k = 0; k <= len; ++k) std::memcpy(table + 16 * k, f_[(rn + k) % 32], 16);
        for (int i = 0; i < 16; ++i) r[i] = b[i] < 16 * (len + 1) ? table[b[i]] : 0;
        writeBack();
        return true;
    }
    return false;
}

inline void Machine::step() {
    std::uint32_t w = static_cast<std::uint32_t>(read(pc_, 4));
    std::uint64_t next = pc_ + 4;
    unsigned rd = w & 31, rn = (w >> 5) & 31, rm = (w >> 16) & 31;
    bool sf = (w >> 31) & 1;
    if (w == 0xD503201F || (w & 0xFFFFF0FF) == 0xD50330BF) {  // NOP; DMB
    } else if (w == 0xD503203F) {  // YIELD: give the turn away
        switchNow_ = true;
    } else if ((w & 0xFFFFFFE0u) == 0xD53BD040u) {  // MRS Xt, TPIDR_EL0
        setX(rd, tpidr_, true);
    } else if ((w & 0xFFFFFFE0u) == 0xD51BD040u) {  // MSR TPIDR_EL0, Xt
        tpidr_ = getX(rd, true);
    } else if (simdOp(w)) {  // Advanced SIMD (design note 61)
    } else if (((w >> 23) & 0x3F) == 0x22) {  // add/subtract immediate
        unsigned op = (w >> 30) & 1, s = (w >> 29) & 1, sh = (w >> 22) & 1;
        std::uint64_t imm = static_cast<std::uint64_t>((w >> 10) & 0xFFF) << (sh ? 12 : 0);
        std::uint64_t a = getX(rn, sf, true);
        std::uint64_t r = op ? addc(a, ~imm, 1, sf, s) : addc(a, imm, 0, sf, s);
        setX(rd, r, sf, !s);
    } else if (((w >> 23) & 0x3F) == 0x25) {  // move wide
        unsigned opc = (w >> 29) & 3, hw = (w >> 21) & 3;
        std::uint64_t imm = static_cast<std::uint64_t>((w >> 5) & 0xFFFF) << (16 * hw);
        if (opc == 2) setX(rd, imm, sf);
        else if (opc == 0) setX(rd, ~imm, sf);
        else if (opc == 3) setX(rd, (getX(rd, sf) & ~(0xFFFFULL << (16 * hw))) | imm, sf);
        else fail("bad move wide");
    } else if (((w >> 23) & 0x3F) == 0x26) {  // bitfield
        unsigned opc = (w >> 29) & 3, immr = (w >> 16) & 0x3F, imms = (w >> 10) & 0x3F;
        int bits = sf ? 64 : 32;
        std::uint64_t src = getX(rn, sf), r = 0;
        if (opc == 1) fail("BFM not supported");
        if (imms >= immr) {  // extract imms-immr+1 bits starting at immr to bit 0
            int width = static_cast<int>(imms - immr + 1);
            r = (src >> immr) & (width == 64 ? ~0ULL : ((1ULL << width) - 1));
            if (opc == 0) r = static_cast<std::uint64_t>(sext(r, width));
        } else {  // insert imms+1 bits from bit 0 at bit (bits - immr)
            int width = static_cast<int>(imms + 1), pos = bits - static_cast<int>(immr);
            r = (src & ((1ULL << width) - 1)) << pos;
            if (opc == 0) r = static_cast<std::uint64_t>(sext(r, width + pos));
        }
        setX(rd, r, sf);
    } else if (((w >> 24) & 0x1F) == 0x10) {  // ADR, ADRP
        std::int64_t imm = sext(((w >> 5) & 0x7FFFF) << 2 | ((w >> 29) & 3), 21);
        if (sf) setX(rd, (pc_ & ~0xFFFULL) + static_cast<std::uint64_t>(imm << 12), true);
        else setX(rd, pc_ + static_cast<std::uint64_t>(imm), true);
    } else if (((w >> 26) & 0x1F) == 0x05) {  // B, BL
        if (sf) x_[30] = pc_ + 4;
        next = pc_ + static_cast<std::uint64_t>(sext(w & 0x3FFFFFF, 26) * 4);
    } else if ((w >> 24) == 0x54 && !(w & 0x10)) {  // B.cond
        if (cond(w & 15)) next = pc_ + static_cast<std::uint64_t>(sext((w >> 5) & 0x7FFFF, 19) * 4);
    } else if (((w >> 25) & 0x3F) == 0x1A) {  // CBZ, CBNZ
        std::uint64_t v = getX(w & 31, sf);
        bool nz = (w >> 24) & 1;
        if ((v == 0) != nz) next = pc_ + static_cast<std::uint64_t>(sext((w >> 5) & 0x7FFFF, 19) * 4);
    } else if ((w >> 25) == 0x6B) {  // BR, BLR, RET
        unsigned opc = (w >> 21) & 0xF;
        std::uint64_t target = getX(rn, true);
        if (opc == 1) x_[30] = pc_ + 4;
        else if (opc != 0 && opc != 2) fail("unsupported branch");
        next = target;
    } else if ((w >> 21) == 0x6A0 && (w & 0x1F) == 1) {  // SVC
        syscall();
        next = resumePc_;
    } else if ((w >> 21) == 0x6A1 && (w & 0x1F) == 0) {  // BRK
        fail("brk executed");
    } else if (((w >> 24) & 0x3F) == 0x08) {  // exclusive load/store
        unsigned size = w >> 30, load = (w >> 22) & 1, rs = (w >> 16) & 31, ordered = (w >> 23) & 1;
        int bytes = 1 << size;
        std::uint64_t addr = getX(rn, true, true);
        if (ordered) {  // LDAR, STLR
            if (load) setX(rd, read(addr, bytes), true);
            else write(addr, getX(rd, true), bytes);
        } else if (load) {  // LDXR, LDAXR: the monitor is set on the address
            setX(rd, read(addr, bytes), true);
            monitor_ = true;
            monitorAddr_ = addr;
        } else {  // STXR, STLXR: only while the monitor still holds this address (status 0), else 1
            bool okStore = monitor_ && monitorAddr_ == addr;
            if (okStore) write(addr, getX(rd, true), bytes);
            monitor_ = false;
            setX(rs, okStore ? 0 : 1, false);
        }
    } else if (((w >> 24) & 0x1F) == 0x0B) {  // add/subtract shifted or extended register
        unsigned op = (w >> 30) & 1, s = (w >> 29) & 1;
        bool extended = (w >> 21) & 1;
        std::uint64_t b = 0;
        if (extended) {  // only UXTX (option 011), with a left shift of imm3
            if (((w >> 13) & 7) != 3) fail("unsupported extend");
            b = getX(rm, true) << ((w >> 10) & 7);
        } else {
            b = shiftValue(getX(rm, sf), (w >> 22) & 3, (w >> 10) & 0x3F, sf);
        }
        std::uint64_t a = getX(rn, sf, extended);  // only the extended form names sp
        std::uint64_t r = op ? addc(a, ~b, 1, sf, s) : addc(a, b, 0, sf, s);
        setX(rd, r, sf, extended && !s);
    } else if (((w >> 24) & 0x1F) == 0x0A) {  // logical shifted register
        unsigned opc = (w >> 29) & 3, inv = (w >> 21) & 1;
        std::uint64_t a = getX(rn, sf), b = shiftValue(getX(rm, sf), (w >> 22) & 3, (w >> 10) & 0x3F, sf);
        if (inv) b = ~b & maskOf(sf);
        std::uint64_t r = opc == 1 ? (a | b) : opc == 2 ? (a ^ b) : (a & b);
        if (opc == 3) {
            n_ = (r >> (sf ? 63 : 31)) & 1;
            z_ = r == 0;
            c_ = false;
            v_ = false;
        }
        setX(rd, r, sf);
    } else if (((w >> 21) & 0xFF) == 0xD6 && ((w >> 30) & 1) && ((w >> 16) & 31) == 0) {  // one source
        unsigned opcode = (w >> 10) & 0x3F;
        const int bits = sf ? 64 : 32;
        std::uint64_t a = getX(rn, sf), r = 0;
        if (opcode == 0) {  // RBIT
            for (int i = 0; i < bits; ++i) r |= ((a >> i) & 1) << (bits - 1 - i);
        } else if (opcode == (sf ? 3u : 2u)) {  // REV
            for (int i = 0; i < bits / 8; ++i) r |= ((a >> (8 * i)) & 0xFF) << (bits - 8 - 8 * i);
        } else if (opcode == 4) {  // CLZ
            while (r < static_cast<std::uint64_t>(bits) && !((a >> (bits - 1 - r)) & 1)) ++r;
        } else {
            fail("unsupported one-source operation");
        }
        setX(rd, r, sf);
    } else if (((w >> 21) & 0xFF) == 0xD6 && !((w >> 30) & 1)) {  // two sources
        unsigned opcode = (w >> 10) & 0x3F;
        std::uint64_t a = getX(rn, sf), b = getX(rm, sf), r = 0;
        int bits = sf ? 64 : 32;
        if (opcode == 2) r = b == 0 ? 0 : a / b;
        else if (opcode == 3) {
            std::int64_t sa = sext(a, bits), sb = sext(b, bits);
            if (sb == 0) r = 0;
            else if (sb == -1) r = static_cast<std::uint64_t>(0) - static_cast<std::uint64_t>(sa);
            else r = static_cast<std::uint64_t>(sa / sb);
        } else if (opcode >= 8 && opcode <= 11) r = shiftValue(a, opcode - 8, static_cast<unsigned>(b % static_cast<std::uint64_t>(bits)), sf);
        else fail("unsupported two-source operation");
        setX(rd, r, sf);
    } else if (((w >> 24) & 0x1F) == 0x1B) {  // three sources
        unsigned op31 = (w >> 21) & 7, o0 = (w >> 15) & 1, ra = (w >> 10) & 31;
        std::uint64_t a = getX(rn, sf), b = getX(rm, sf), r = 0;
        if (op31 == 0) {
            std::uint64_t prod = a * b;
            r = o0 ? getX(ra, sf) - prod : getX(ra, sf) + prod;
        } else if (op31 == 2) {
            r = static_cast<std::uint64_t>((static_cast<S128>(static_cast<std::int64_t>(a)) * static_cast<std::int64_t>(b)) >> 64);
        } else if (op31 == 6) {
            r = static_cast<std::uint64_t>((static_cast<U128>(a) * b) >> 64);
        } else {
            fail("unsupported three-source operation");
        }
        setX(rd, r, sf);
    } else if (((w >> 21) & 0xFF) == 0xD4) {  // conditional select
        unsigned op = (w >> 30) & 1, op2 = (w >> 10) & 3;
        std::uint64_t a = getX(rn, sf), b = getX(rm, sf), r;
        if (cond((w >> 12) & 15)) r = a;
        else if (op == 0 && op2 == 0) r = b;
        else if (op == 0 && op2 == 1) r = b + 1;
        else if (op == 1 && op2 == 0) r = ~b;
        else r = static_cast<std::uint64_t>(0) - b;
        setX(rd, r, sf);
    } else if (((w >> 24) & 0x1F) == 0x1E) {
        floatOp(w);
    } else if (((w >> 27) & 7) == 5 && !((w >> 25) & 1)) {  // load/store pair (bits 29-27 = 101, bit 25 = 0)
        loadStorePair(w);
    } else if (((w >> 27) & 7) == 7 && ((w >> 24) & 3) < 2) {  // load/store register
        loadStore(w);
    } else {
        char buf[64];
        std::snprintf(buf, sizeof buf, "undecoded instruction %08X", w);
        fail(buf);
    }
    pc_ = next;
}

inline Result Machine::run(const std::vector<unsigned char>& elf, std::uint64_t maxSteps) {
    res_ = Result();
    try {
        auto rd = [&](std::size_t off, int n) {
            if (off + static_cast<std::size_t>(n) > elf.size()) fail("truncated ELF");
            std::uint64_t v = 0;
            for (int i = n - 1; i >= 0; --i) v = (v << 8) | elf[off + static_cast<std::size_t>(i)];
            return v;
        };
        if (elf.size() < 64 || elf[0] != 0x7F || elf[1] != 'E' || elf[2] != 'L' || elf[3] != 'F') fail("not an ELF file");
        if (rd(18, 2) != 183) fail("not an AArch64 ELF file");
        std::uint64_t entry = rd(24, 8), phoff = rd(32, 8);
        unsigned phnum = static_cast<unsigned>(rd(56, 2));
        for (unsigned i = 0; i < phnum; ++i) {
            std::size_t p = static_cast<std::size_t>(phoff) + 56 * i;
            if (rd(p, 4) != 1) continue;  // PT_LOAD
            std::uint64_t off = rd(p + 8, 8), vaddr = rd(p + 16, 8), filesz = rd(p + 32, 8), memsz = rd(p + 40, 8);
            if (off + filesz > elf.size() || memsz < filesz || memsz > (64u << 20)) fail("bad segment");
            Region r;
            r.base = vaddr;
            r.data.assign(static_cast<std::size_t>(memsz), 0);
            for (std::uint64_t k = 0; k < filesz; ++k) r.data[static_cast<std::size_t>(k)] = elf[static_cast<std::size_t>(off + k)];
            regions_.push_back(r);
        }
        Region stack;
        stack.base = 0x7FF00000ULL + (1u << 20) - stackBytes;
        stack.data.assign(stackBytes, 0);
        regions_.push_back(stack);
        Region heap;
        heap.base = kHeapBase;
        heap_ = regions_.size();
        regions_.push_back(heap);
        if (deviceBytes > 0) {
            Region device;
            device.base = deviceBase;
            device.data.assign(static_cast<std::size_t>(deviceBytes), 0);
            regions_.push_back(device);
        }
        mmapNext_ = 0x40000000ULL;
        std::uint64_t top = stack.base + stack.data.size();
        std::vector<std::string> argv = args.empty() ? std::vector<std::string>{"prog"} : args;
        std::vector<std::uint64_t> where;  // the texts at the top of the stack, each with its 0 byte
        std::uint64_t at = top - 16;
        for (const std::vector<std::string>* list : {&argv, &env})
            for (const std::string& t : *list) {
                at -= t.size() + 1;
                for (std::size_t k = 0; k < t.size(); ++k) write(at + k, static_cast<unsigned char>(t[k]), 1);
                write(at + t.size(), 0, 1);
                where.push_back(at);
            }
        std::uint64_t words = 1 + argv.size() + 1 + env.size() + 1 + 2;
        sp_ = ((at - 8 * words) & ~15ULL) - 16;
        std::uint64_t w = sp_;
        write(w, argv.size(), 8);  // argc
        for (std::size_t i = 0; i < where.size(); ++i) {
            write(w += 8, where[i], 8);
            if (i + 1 == argv.size()) write(w += 8, 0, 8);  // argv end
        }
        write(w += 8, 0, 8);  // envp end
        write(w += 8, 0, 8);  // AT_NULL
        write(w += 8, 0, 8);
        pc_ = entry;
        threads_.assign(1, Thread());
        threads_[0].id = pid;
        cur_ = 0;
        rng_ = seed * 2 + 1;
        schedule();
        while (!done_ && res_.steps < maxSteps) {
            step();
            ++res_.steps;
            if (done_) break;
            if (switchNow_ || --sliceLeft_ == 0) schedule();
        }
        if (!done_) res_.error = "step limit reached";
    } catch (const Fault& f) {
        char buf[32];
        std::snprintf(buf, sizeof buf, " at pc 0x%llx", static_cast<unsigned long long>(pc_));
        res_.ok = false;
        res_.error = f.why + buf;
    }
    return res_;
}

}  // namespace arm64sim
