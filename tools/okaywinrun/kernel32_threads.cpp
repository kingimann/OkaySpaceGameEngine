// okay-winrun's own kernel32: threads, thread-local slots, locks, condition variables, events and waits.
// Each function follows Microsoft's public documentation of it (parameters, return values, the flags and error codes
// named here); the code is our own, on Linux threads and futexes.
//
// Thread control (SuspendThread, GetThreadContext, SetThreadContext) is written from Microsoft's documentation of those
// functions, of CONTEXT's x64 layout and CONTEXT_* flags (its FltSave area is the FXSAVE layout, which Linux's signal
// frame also uses), and from Linux's signal(7) / ucontext: a suspended thread is stopped inside a signal handler that
// saves its registers as a CONTEXT and waits until its suspend count is back at zero.
//
// Threads: CreateThread starts a Linux thread that first makes its own thread block (NewThreadBlock: its TLS copies,
// GS), runs every image's TLS callbacks with DLL_THREAD_ATTACH, calls the start routine in the Microsoft convention,
// then the callbacks with DLL_THREAD_DETACH. The thread object becomes signalled when it ends.
// CRITICAL_SECTION (40 bytes the program owns, made by InitializeCriticalSection): its first field holds a pointer to
// our own recursive mutex. SRWLOCK and CONDITION_VARIABLE are pointer-sized and may be zero-initialised by the program
// (SRWLOCK_INIT, CONDITION_VARIABLE_INIT), so they keep their whole state in their own 32-bit word, with futexes.
#include "files.hpp"
#include "handles.hpp"
#include "text.hpp"
#include "winrun.hpp"
#include "okay/Core/StringId.hpp"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <climits>
#include <csetjmp>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <linux/futex.h>
#include <signal.h>
#include <sys/ucontext.h>
#include <map>
#include <mutex>
#include <pthread.h>
#include <sched.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <thread>
#include <unistd.h>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

using BOOL = int;
using DWORD = uint32_t;
using HANDLE = void*;
using StartRoutine = DWORD(WINAPI*)(void*);

constexpr DWORD kCreateSuspended = 0x00000004;
constexpr DWORD kStillActive = 259;
constexpr DWORD kTlsOutOfIndexes = 0xFFFFFFFF;
constexpr size_t kTlsSlotCount = 64;

// ---- futex helpers (Linux futex(2) on a 32-bit word) ----
long Futex(std::atomic<uint32_t>* word, int op, uint32_t value, const timespec* timeout) {
    return syscall(SYS_futex, reinterpret_cast<uint32_t*>(word), op | FUTEX_PRIVATE_FLAG, value, timeout, nullptr, 0);
}
// Waits while *word == value, at most `ms` (kInfinite: no limit). False on time-out.
bool FutexWait(std::atomic<uint32_t>* word, uint32_t value, DWORD ms) {
    if (ms == kInfinite) {
        Futex(word, FUTEX_WAIT, value, nullptr);
        return true;
    }
    timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = static_cast<long>(ms % 1000) * 1000000L;
    return !(Futex(word, FUTEX_WAIT, value, &ts) == -1 && errno == ETIMEDOUT);
}
void FutexWake(std::atomic<uint32_t>* word, int count) { Futex(word, FUTEX_WAKE, static_cast<uint32_t>(count), nullptr); }

std::atomic<uint32_t>* Word(void* p) { return reinterpret_cast<std::atomic<uint32_t>*>(p); }

// ---- threads ----
constexpr size_t kContextBytes = 0x4D0;

uint64_t FileTimeNow() {  // 100-nanosecond units since 1601-01-01 (FILETIME)
    timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (static_cast<uint64_t>(ts.tv_sec) + 11644473600ull) * 10000000ull + static_cast<uint64_t>(ts.tv_nsec) / 100;
}

struct ThreadObject : KernelObject {
    StartRoutine start = nullptr;
    void* param = nullptr;
    bool done = false;                 // under WaitLock
    DWORD exitCode = kStillActive;     // under WaitLock
    std::atomic<uint32_t> suspendCount{0};  // CREATE_SUSPENDED starts at 1; the thread waits while it is above 0
    std::atomic<DWORD> tid{0};
    pthread_t thread{};
    std::atomic<int> priority{0};      // SetThreadPriority's value: kept, not applied (see SetThreadPriority)
    uint64_t creationTime = FileTimeNow(), exitTime = 0;
    uint64_t kernelTime = 0, userTime = 0;  // GetThreadTimes' values when the thread ended
    // A thread stopped by SuspendThread waits in SuspendHandler with its registers in `context`.
    std::atomic<uint32_t> parked{0};
    std::atomic<bool> ran{false};      // past the start: no longer waiting for its first ResumeThread
    uint8_t context[kContextBytes] = {};
    uint32_t changedParts = 0;         // CONTEXT_* parts SetThreadContext changed while it was parked
    bool Signalled() const override { return done; }
};

// ExitThread jumps back here (Windows does not unwind the thread's frames either).
thread_local sigjmp_buf* tThreadExit = nullptr;
thread_local DWORD tExitCode = 0;
// The calling thread's own object: made by CreateThread, or on first need (the main thread, GetCurrentThread).
thread_local std::shared_ptr<ThreadObject> tSelf;
thread_local ThreadObject* tSelfRaw = nullptr;  // the same, for the signal handler (a plain pointer)

DWORD WINAPI GetCurrentThreadId();

// Every thread's object by thread id, for OpenThread (round 6). Threads register as they start; the main thread at
// start (RegisterProgramMainThread, called by the loader).
std::mutex& ThreadIdsLock() {
    static std::mutex m;
    return m;
}
std::map<DWORD, std::weak_ptr<ThreadObject>>& ThreadIds() {
    static std::map<DWORD, std::weak_ptr<ThreadObject>> ids;
    return ids;
}
void RegisterThread(const std::shared_ptr<ThreadObject>& t) {
    std::lock_guard<std::mutex> lock(ThreadIdsLock());
    ThreadIds()[t->tid.load()] = t;
}

std::shared_ptr<ThreadObject> SelfObject() {
    if (!tSelf) {
        tSelf = std::make_shared<ThreadObject>();
        tSelf->tid.store(static_cast<DWORD>(syscall(SYS_gettid)));  // the TEB's ClientId (it may not be made yet)
        tSelf->thread = pthread_self();
        tSelf->ran.store(true);
        tSelfRaw = tSelf.get();
        RegisterThread(tSelf);
    }
    return tSelf;
}

// The thread behind a handle, GetCurrentThread()'s pseudo handle included.
std::shared_ptr<ThreadObject> ThreadOf(HANDLE h) {
    if (h == CurrentThreadPseudoHandle()) return SelfObject();
    return HandleAs<ThreadObject>(h);
}

// User and kernel time of a Linux thread, in 100-nanosecond units, from /proc/self/task/<tid>/stat (fields 14 and 15,
// in clock ticks; proc(5)).
void ThreadCpuTimes(DWORD tid, uint64_t& kernel, uint64_t& user) {
    kernel = user = 0;
    char path[64];
    std::snprintf(path, sizeof path, "/proc/self/task/%u/stat", tid);
    FILE* f = std::fopen(path, "r");
    if (!f) return;
    char line[1024];
    const size_t n = std::fread(line, 1, sizeof line - 1, f);
    std::fclose(f);
    line[n] = 0;
    const char* p = std::strrchr(line, ')');  // the command name may hold spaces; fields count from after it
    if (!p) return;
    unsigned long long ut = 0, st = 0;
    int field = 2;
    for (; *p && field < 14; ++p)
        if (*p == ' ') ++field;
    if (std::sscanf(p, "%llu %llu", &ut, &st) != 2) return;
    const long hz = sysconf(_SC_CLK_TCK);
    const uint64_t per = hz > 0 ? 10000000ull / static_cast<uint64_t>(hz) : 100000ull;
    user = ut * per;
    kernel = st * per;
}

void* ThreadMain(void* arg) {
    auto keep = *static_cast<std::shared_ptr<ThreadObject>*>(arg);
    delete static_cast<std::shared_ptr<ThreadObject>*>(arg);
    void* teb = NewThreadBlock();
    if (!teb || !EnterThreadBlock(teb)) _exit(127);
    tSelf = keep;
    tSelfRaw = keep.get();
    keep->tid.store(static_cast<DWORD>(syscall(SYS_gettid)));
    RegisterThread(keep);
    FutexWake(Word(&keep->tid), INT_MAX);
    for (uint32_t c; (c = keep->suspendCount.load()) > 0;) FutexWait(&keep->suspendCount, c, kInfinite);
    {   // every Windows thread starts with the documented floating-point state (see RunImage)
        const uint16_t fpcsr = 0x027F;
        const uint32_t mxcsr = 0x1F80;
        __asm__ volatile("fldcw %0\n\tldmxcsr %1" : : "m"(fpcsr), "m"(mxcsr));
    }
    keep->ran.store(true);
    RunTlsCallbacks(2);  // DLL_THREAD_ATTACH
    sigjmp_buf exitPoint;
    DWORD code;
    if (sigsetjmp(exitPoint, 0) == 0) {
        tThreadExit = &exitPoint;
        code = keep->start(keep->param);
    } else {
        code = tExitCode;  // ExitThread
    }
    tThreadExit = nullptr;
    RunTlsCallbacks(3);  // DLL_THREAD_DETACH
    uint64_t kernel = 0, user = 0;
    ThreadCpuTimes(keep->tid.load(), kernel, user);
    {
        std::lock_guard<std::mutex> lock(WaitLock());
        keep->kernelTime = kernel;
        keep->userTime = user;
        keep->exitTime = FileTimeNow();
        keep->done = true;
        keep->exitCode = code;
    }
    NotifyWaiters();
    tSelfRaw = nullptr;
    return nullptr;
}

HANDLE WINAPI CreateThread(void* /*security*/, uint64_t stackSize, StartRoutine start, void* param, DWORD flags, DWORD* id) {
    if (!start) { SetLastErrorValue(kErrorInvalidParameter); return nullptr; }
    auto t = std::make_shared<ThreadObject>();
    t->start = start;
    t->param = param;
    t->suspendCount.store((flags & kCreateSuspended) ? 1 : 0);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, stackSize >= (256u << 10) ? stackSize : (1u << 20));  // Windows' default: 1 MiB
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t pt;
    auto* arg = new std::shared_ptr<ThreadObject>(t);
    const int rc = pthread_create(&pt, &attr, ThreadMain, arg);
    pthread_attr_destroy(&attr);
    if (rc != 0) { delete arg; SetLastErrorValue(kErrorNotEnoughMemory); return nullptr; }
    t->thread = pt;
    while (t->tid.load() == 0) FutexWait(Word(&t->tid), 0, kInfinite);
    if (id) *id = t->tid.load();
    return NewHandle(t);
}

// ExitThread: ends the calling thread with `code`. On a thread made by CreateThread it returns to that thread's start
// (above). On the program's main thread it ends the process: our simplification (Windows would keep the process while
// other threads run, then end it with the last thread's code).
[[noreturn]] void WINAPI ExitThread(DWORD code) {
    if (tThreadExit) {
        tExitCode = code;
        siglongjmp(*tThreadExit, 1);
    }
    RunProcessExitHooks();
    _exit(static_cast<int>(code));
}

// ---- suspending, and the registers of a suspended thread ----
// CONTEXT (x64) offsets used here (documented layout): ContextFlags 0x30, MxCsr 0x34, SegCs 0x38, SegDs 0x3A, SegEs 0x3C,
// SegFs 0x3E, SegGs 0x40, SegSs 0x42, EFlags 0x44, Dr0..Dr7 0x48..0x78, Rax..R15 0x78..0xF8 (Rsp at 0x98), Rip 0xF8,
// FltSave (512 bytes, FXSAVE layout) 0x100.
constexpr uint32_t kCtxControl = 0x100001, kCtxInteger = 0x100002, kCtxSegments = 0x100004, kCtxFloat = 0x100008,
                   kCtxDebug = 0x100010;
constexpr size_t kOffRsp = 0x98, kOffRip = 0xF8, kOffEFlags = 0x44, kOffFltSave = 0x100;

template <typename T>
void Put(uint8_t* ctx, size_t off, T v) { std::memcpy(ctx + off, &v, sizeof v); }
template <typename T>
T Get(const uint8_t* ctx, size_t off) { T v; std::memcpy(&v, ctx + off, sizeof v); return v; }

// The Linux register number of each CONTEXT integer register, in CONTEXT order (RAX RCX RDX RBX RSP RBP RSI RDI R8..R15).
const int kGregOf[16] = {REG_RAX, REG_RCX, REG_RDX, REG_RBX, REG_RSP, REG_RBP, REG_RSI, REG_RDI,
                         REG_R8,  REG_R9,  REG_R10, REG_R11, REG_R12, REG_R13, REG_R14, REG_R15};

void ContextFromSignal(uint8_t* ctx, const ucontext_t* u) {
    std::memset(ctx, 0, kContextBytes);
    Put<uint32_t>(ctx, 0x30, kCtxControl | kCtxInteger | kCtxSegments | kCtxFloat);
    // Windows' x64 selector values: CS 0x33, data and stack 0x2B, FS 0x53.
    Put<uint16_t>(ctx, 0x38, 0x33);
    Put<uint16_t>(ctx, 0x3A, 0x2B); Put<uint16_t>(ctx, 0x3C, 0x2B); Put<uint16_t>(ctx, 0x3E, 0x53);
    Put<uint16_t>(ctx, 0x40, 0x2B); Put<uint16_t>(ctx, 0x42, 0x2B);
    for (int i = 0; i < 16; ++i) Put<uint64_t>(ctx, 0x78 + 8 * i, static_cast<uint64_t>(u->uc_mcontext.gregs[kGregOf[i]]));
    Put<uint64_t>(ctx, kOffRip, static_cast<uint64_t>(u->uc_mcontext.gregs[REG_RIP]));
    Put<uint32_t>(ctx, kOffEFlags, static_cast<uint32_t>(u->uc_mcontext.gregs[REG_EFL]));
    if (u->uc_mcontext.fpregs) {
        std::memcpy(ctx + kOffFltSave, u->uc_mcontext.fpregs, 512);
        Put<uint32_t>(ctx, 0x34, u->uc_mcontext.fpregs->mxcsr);
    }
}

void SignalFromContext(ucontext_t* u, const uint8_t* ctx, uint32_t parts) {
    if ((parts & kCtxControl) == kCtxControl) {
        u->uc_mcontext.gregs[REG_RSP] = static_cast<greg_t>(Get<uint64_t>(ctx, kOffRsp));
        u->uc_mcontext.gregs[REG_RIP] = static_cast<greg_t>(Get<uint64_t>(ctx, kOffRip));
        u->uc_mcontext.gregs[REG_EFL] = static_cast<greg_t>(Get<uint32_t>(ctx, kOffEFlags));
    }
    if ((parts & kCtxInteger) == kCtxInteger)
        for (int i = 0; i < 16; ++i)
            if (i != 4) u->uc_mcontext.gregs[kGregOf[i]] = static_cast<greg_t>(Get<uint64_t>(ctx, 0x78 + 8 * i));
    if ((parts & kCtxFloat) == kCtxFloat && u->uc_mcontext.fpregs) {
        std::memcpy(u->uc_mcontext.fpregs, ctx + kOffFltSave, 512);
        u->uc_mcontext.fpregs->mxcsr = Get<uint32_t>(ctx, 0x34);
    }
}

// Copies the parts of a CONTEXT that `flags` names (CONTEXT_CONTROL, _INTEGER, _SEGMENTS, _FLOATING_POINT,
// _DEBUG_REGISTERS: the documented groups), leaving the rest of `to` as it is.
void CopyContextParts(uint8_t* to, const uint8_t* from, uint32_t flags) {
    if ((flags & kCtxControl) == kCtxControl) {
        std::memcpy(to + 0x38, from + 0x38, 2);
        std::memcpy(to + 0x42, from + 0x42, 2);
        std::memcpy(to + kOffEFlags, from + kOffEFlags, 4);
        std::memcpy(to + kOffRsp, from + kOffRsp, 8);
        std::memcpy(to + kOffRip, from + kOffRip, 8);
    }
    if ((flags & kCtxInteger) == kCtxInteger)
        for (int i = 0; i < 16; ++i)
            if (i != 4) std::memcpy(to + 0x78 + 8 * i, from + 0x78 + 8 * i, 8);
    if ((flags & kCtxSegments) == kCtxSegments) std::memcpy(to + 0x3A, from + 0x3A, 8);
    if ((flags & kCtxFloat) == kCtxFloat) {
        std::memcpy(to + 0x34, from + 0x34, 4);
        std::memcpy(to + kOffFltSave, from + kOffFltSave, 512);
    }
    if ((flags & kCtxDebug) == kCtxDebug) std::memcpy(to + 0x48, from + 0x48, 48);
}

int SuspendSignal() { return SIGRTMIN + 7; }

// Runs on the suspended thread: saves its registers, says it is parked, waits until its count is back at zero, then
// puts back any registers SetThreadContext changed meanwhile.
void SuspendHandler(int, siginfo_t*, void* raw) {
    ThreadObject* t = tSelfRaw;
    if (!t) return;
    const int savedErrno = errno;
    auto* u = static_cast<ucontext_t*>(raw);
    ContextFromSignal(t->context, u);
    t->changedParts = 0;
    t->parked.store(1);
    FutexWake(&t->parked, INT_MAX);
    for (uint32_t c; (c = t->suspendCount.load()) > 0;) FutexWait(&t->suspendCount, c, kInfinite);
    if (t->changedParts) SignalFromContext(u, t->context, t->changedParts);
    t->parked.store(0);
    errno = savedErrno;
}

void InstallSuspendHandler() {
    static std::once_flag once;
    std::call_once(once, [] {
        struct sigaction sa{};
        sa.sa_sigaction = SuspendHandler;
        sa.sa_flags = SA_SIGINFO | SA_RESTART;
        sigemptyset(&sa.sa_mask);
        sigaction(SuspendSignal(), &sa, nullptr);
    });
}

bool IsDone(const std::shared_ptr<ThreadObject>& t) {
    std::lock_guard<std::mutex> lock(WaitLock());
    return t->done;
}

// SuspendThread: raises the suspend count and returns the count before. The first suspension of a running thread stops
// it (and, for another thread, waits until it has stopped, as Windows' SuspendThread returns once it is suspended).
DWORD WINAPI SuspendThread(HANDLE h) {
    auto t = ThreadOf(h);
    if (!t) { SetLastErrorValue(kErrorInvalidHandle); return 0xFFFFFFFF; }
    const uint32_t before = t->suspendCount.fetch_add(1);
    if (before >= 127) {  // MAXIMUM_SUSPEND_COUNT
        t->suspendCount.fetch_sub(1);
        SetLastErrorValue(156);  // ERROR_SIGNAL_REFUSED
        return 0xFFFFFFFF;
    }
    if (before == 0 && !IsDone(t)) {
        InstallSuspendHandler();
        if (t.get() == tSelfRaw) {
            pthread_kill(t->thread, SuspendSignal());  // stops right here until another thread resumes it
        } else if (pthread_kill(t->thread, SuspendSignal()) == 0) {
            while (t->parked.load() == 0 && !IsDone(t)) FutexWait(&t->parked, 0, 10);
        }
    }
    return before;
}

DWORD WINAPI ResumeThread(HANDLE h) {
    auto t = ThreadOf(h);
    if (!t) {
        if (auto r = HandleAs<ResumableObject>(h)) return r->ResumeOnce();  // another process's first thread
        SetLastErrorValue(kErrorInvalidHandle);
        return 0xFFFFFFFF;
    }
    uint32_t before = t->suspendCount.load();
    while (before > 0 && !t->suspendCount.compare_exchange_weak(before, before - 1)) {}
    if (before == 1) FutexWake(&t->suspendCount, INT_MAX);
    return before;
}

extern "C" WINAPI void okaywinrun_rtl_capture_context(uint8_t* ctx);  // seh.cpp

// GetThreadContext: the calling thread's own registers (Microsoft: valid only as a snapshot), or a suspended thread's
// saved ones. A running thread is suspended for the copy and resumed. A thread that has ended: ERROR_ACCESS_DENIED.
BOOL WINAPI GetThreadContext(HANDLE h, uint8_t* ctx) {
    auto t = ThreadOf(h);
    if (!t || !ctx) { SetLastErrorValue(t ? kErrorInvalidParameter : kErrorInvalidHandle); return 0; }
    const uint32_t flags = Get<uint32_t>(ctx, 0x30);
    if (t.get() == tSelfRaw) {
        uint8_t now[kContextBytes];
        okaywinrun_rtl_capture_context(now);
        CopyContextParts(ctx, now, flags);
        return 1;
    }
    if (IsDone(t)) { SetLastErrorValue(5); return 0; }
    if (t->start && !t->ran.load() && t->parked.load() == 0) {
        // created suspended and never run: the documented start state (RIP at the start routine, RCX its argument)
        uint8_t start[kContextBytes] = {};
        Put<uint64_t>(start, kOffRip, reinterpret_cast<uint64_t>(t->start));
        Put<uint64_t>(start, 0x80, reinterpret_cast<uint64_t>(t->param));
        Put<uint32_t>(start, 0x34, 0x1F80);
        CopyContextParts(ctx, start, flags);
        return 1;
    }
    const bool own = t->parked.load() == 0;
    if (own) SuspendThread(h);
    CopyContextParts(ctx, t->context, flags);
    if (own) ResumeThread(h);
    return 1;
}

// SetThreadContext: changes the saved registers of a suspended thread; they take effect when it resumes. Microsoft
// documents it for suspended threads only: for a running thread (or the calling one) ERROR_INVALID_PARAMETER here.
BOOL WINAPI SetThreadContext(HANDLE h, const uint8_t* ctx) {
    auto t = ThreadOf(h);
    if (!t || !ctx) { SetLastErrorValue(t ? kErrorInvalidParameter : kErrorInvalidHandle); return 0; }
    if (t.get() == tSelfRaw || t->parked.load() == 0) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    const uint32_t flags = Get<uint32_t>(ctx, 0x30);
    CopyContextParts(t->context, ctx, flags);
    t->changedParts |= flags & (kCtxControl | kCtxInteger | kCtxFloat);
    return 1;
}

HANDLE WINAPI GetCurrentThread() { return CurrentThreadPseudoHandle(); }

// Thread priority: the documented levels (THREAD_PRIORITY_IDLE -15, LOWEST -2 .. HIGHEST 2, TIME_CRITICAL 15) and the
// background mode values for the calling thread. The value is kept and given back by GetThreadPriority; Linux does not
// let an ordinary user raise a thread's priority, so it does not change scheduling.
BOOL WINAPI SetThreadPriority(HANDLE h, int priority) {
    auto t = ThreadOf(h);
    if (!t) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    if (priority == 0x00010000 || priority == 0x00020000) {  // THREAD_MODE_BACKGROUND_BEGIN / END
        if (t.get() != tSelfRaw) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
        return 1;
    }
    if (!(priority == -15 || priority == 15 || (priority >= -2 && priority <= 2))) {
        SetLastErrorValue(kErrorInvalidParameter);
        return 0;
    }
    t->priority.store(priority);
    return 1;
}
int WINAPI GetThreadPriority(HANDLE h) {
    auto t = ThreadOf(h);
    if (!t) { SetLastErrorValue(kErrorInvalidHandle); return 0x7FFFFFFF; }  // THREAD_PRIORITY_ERROR_RETURN
    return t->priority.load();
}

// GetThreadTimes: FILETIMEs of creation and exit (0 while it runs), and its kernel and user time.
BOOL WINAPI GetThreadTimes(HANDLE h, uint64_t* creation, uint64_t* exitTime, uint64_t* kernel, uint64_t* user) {
    auto t = ThreadOf(h);
    if (!t) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    uint64_t k = 0, u = 0, ex = 0;
    {
        std::lock_guard<std::mutex> lock(WaitLock());
        if (t->done) { k = t->kernelTime; u = t->userTime; ex = t->exitTime; }
    }
    if (!ex) ThreadCpuTimes(t->tid.load(), k, u);
    if (creation) *creation = t->creationTime;
    if (exitTime) *exitTime = ex;
    if (kernel) *kernel = k;
    if (user) *user = u;
    return 1;
}

BOOL WINAPI GetExitCodeThread(HANDLE h, DWORD* code) {
    auto t = ThreadOf(h);
    if (!t || !code) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    std::lock_guard<std::mutex> lock(WaitLock());
    *code = t->exitCode;
    return 1;
}

DWORD WINAPI GetThreadId(HANDLE h) {
    auto t = ThreadOf(h);
    if (!t) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    return t->tid.load();
}

DWORD WINAPI GetCurrentThreadId() {
    uint64_t tid;
    __asm__ volatile("movq %%gs:0x48, %0" : "=r"(tid));  // TEB.ClientId.UniqueThread
    return static_cast<DWORD>(tid);
}

void WINAPI Sleep(DWORD ms) {
    if (ms == kInfinite) for (;;) pause();
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

BOOL WINAPI SwitchToThread() { return sched_yield() == 0 ? 1 : 0; }

// ---- thread-local slots: TEB.TlsSlots (64 pointers at 0x1480) ----
std::mutex gTlsLock;
bool gTlsUsed[kTlsSlotCount];

void** SlotArray() {
    uint8_t* teb;
    __asm__ volatile("movq %%gs:0x30, %0" : "=r"(teb));
    return reinterpret_cast<void**>(teb + kTebTlsSlots);
}

DWORD WINAPI TlsAlloc() {
    std::lock_guard<std::mutex> lock(gTlsLock);
    for (DWORD i = 0; i < kTlsSlotCount; ++i)
        if (!gTlsUsed[i]) {
            gTlsUsed[i] = true;
            SlotArray()[i] = nullptr;
            return i;
        }
    SetLastErrorValue(kErrorNotEnoughMemory);
    return kTlsOutOfIndexes;
}
BOOL WINAPI TlsFree(DWORD i) {
    std::lock_guard<std::mutex> lock(gTlsLock);
    if (i >= kTlsSlotCount || !gTlsUsed[i]) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    gTlsUsed[i] = false;
    return 1;
}
void* WINAPI TlsGetValue(DWORD i) {
    if (i >= kTlsSlotCount) { SetLastErrorValue(kErrorInvalidParameter); return nullptr; }
    SetLastErrorValue(0);  // documented: TlsGetValue clears the last error on success
    return SlotArray()[i];
}
BOOL WINAPI TlsSetValue(DWORD i, void* v) {
    if (i >= kTlsSlotCount) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    SlotArray()[i] = v;
    return 1;
}

// ---- critical sections: the first 8 bytes (DebugInfo) point at our recursive mutex ----
std::recursive_mutex*& CsMutex(void* cs) { return *reinterpret_cast<std::recursive_mutex**>(cs); }

void WINAPI InitializeCriticalSection(void* cs) {
    std::memset(cs, 0, 40);
    CsMutex(cs) = new std::recursive_mutex;
}
BOOL WINAPI InitializeCriticalSectionAndSpinCount(void* cs, DWORD /*spin*/) {
    InitializeCriticalSection(cs);
    return 1;
}
void WINAPI DeleteCriticalSection(void* cs) {
    delete CsMutex(cs);
    CsMutex(cs) = nullptr;
}
void WINAPI EnterCriticalSection(void* cs) { CsMutex(cs)->lock(); }
BOOL WINAPI TryEnterCriticalSection(void* cs) { return CsMutex(cs)->try_lock() ? 1 : 0; }
void WINAPI LeaveCriticalSection(void* cs) { CsMutex(cs)->unlock(); }

// ---- SRW locks: the low 32-bit word. 0 free; kExclusive held exclusively; else 2 * number of shared holders ----
constexpr uint32_t kExclusive = 1;
void WINAPI InitializeSRWLock(void* lock) { std::memset(lock, 0, sizeof(void*)); }
BOOL WINAPI TryAcquireSRWLockExclusive(void* lock) {
    uint32_t free = 0;
    return Word(lock)->compare_exchange_strong(free, kExclusive, std::memory_order_acquire) ? 1 : 0;
}
void WINAPI AcquireSRWLockExclusive(void* lock) {
    for (;;) {
        uint32_t seen = 0;
        if (Word(lock)->compare_exchange_weak(seen, kExclusive, std::memory_order_acquire)) return;
        FutexWait(Word(lock), seen, kInfinite);
    }
}
void WINAPI ReleaseSRWLockExclusive(void* lock) {
    Word(lock)->store(0, std::memory_order_release);
    FutexWake(Word(lock), INT_MAX);
}
BOOL WINAPI TryAcquireSRWLockShared(void* lock) {
    uint32_t seen = Word(lock)->load();
    while (seen != kExclusive)
        if (Word(lock)->compare_exchange_weak(seen, seen + 2, std::memory_order_acquire)) return 1;
    return 0;
}
void WINAPI AcquireSRWLockShared(void* lock) {
    for (;;) {
        uint32_t seen = Word(lock)->load();
        if (seen != kExclusive && Word(lock)->compare_exchange_weak(seen, seen + 2, std::memory_order_acquire)) return;
        if (seen == kExclusive) FutexWait(Word(lock), kExclusive, kInfinite);
    }
}
void WINAPI ReleaseSRWLockShared(void* lock) {
    if (Word(lock)->fetch_sub(2, std::memory_order_release) == 2) FutexWake(Word(lock), INT_MAX);
}

// ---- condition variables: the low 32-bit word counts wake-ups; a sleeper waits for it to change ----
void WINAPI InitializeConditionVariable(void* cv) { std::memset(cv, 0, sizeof(void*)); }
void WINAPI WakeConditionVariable(void* cv) {
    Word(cv)->fetch_add(1, std::memory_order_release);
    FutexWake(Word(cv), 1);
}
void WINAPI WakeAllConditionVariable(void* cv) {
    Word(cv)->fetch_add(1, std::memory_order_release);
    FutexWake(Word(cv), INT_MAX);
}
BOOL WINAPI SleepConditionVariableCS(void* cv, void* cs, DWORD ms) {
    const uint32_t seq = Word(cv)->load(std::memory_order_acquire);
    LeaveCriticalSection(cs);
    const bool woke = FutexWait(Word(cv), seq, ms);
    EnterCriticalSection(cs);
    if (!woke) { SetLastErrorValue(kErrorTimeout); return 0; }
    return 1;
}
constexpr DWORD kConditionVariableLockModeShared = 0x1;
BOOL WINAPI SleepConditionVariableSRW(void* cv, void* lock, DWORD ms, DWORD flags) {
    const bool shared = (flags & kConditionVariableLockModeShared) != 0;
    const uint32_t seq = Word(cv)->load(std::memory_order_acquire);
    if (shared) ReleaseSRWLockShared(lock); else ReleaseSRWLockExclusive(lock);
    const bool woke = FutexWait(Word(cv), seq, ms);
    if (shared) AcquireSRWLockShared(lock); else AcquireSRWLockExclusive(lock);
    if (!woke) { SetLastErrorValue(kErrorTimeout); return 0; }
    return 1;
}

// ---- events ----
struct EventObject : KernelObject {
    bool manualReset = false;
    bool set = false;  // under WaitLock
    bool Signalled() const override { return set; }
    void Acquire() override { if (!manualReset) set = false; }
};

HANDLE WINAPI CreateEventW(void* /*security*/, BOOL manualReset, BOOL initialState, const void* /*name*/) {
    auto e = std::make_shared<EventObject>();
    e->manualReset = manualReset != 0;
    e->set = initialState != 0;
    return NewHandle(e);
}
HANDLE WINAPI CreateEventA(void* security, BOOL manualReset, BOOL initialState, const char* /*name*/) {
    return CreateEventW(security, manualReset, initialState, nullptr);
}
BOOL WINAPI SetEvent(HANDLE h) {
    auto e = HandleAs<EventObject>(h);
    if (!e) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    {
        std::lock_guard<std::mutex> lock(WaitLock());
        e->set = true;
    }
    NotifyWaiters();
    return 1;
}
BOOL WINAPI ResetEvent(HANDLE h) {
    auto e = HandleAs<EventObject>(h);
    if (!e) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    std::lock_guard<std::mutex> lock(WaitLock());
    e->set = false;
    return 1;
}

// ---- semaphores (Microsoft's CreateSemaphore / ReleaseSemaphore: a count between 0 and a maximum; a successful wait
// takes one). Names are not shared between processes here: a named semaphore is a new, unnamed one. ----
struct SemaphoreObject : KernelObject {
    int32_t count = 0, maximum = 1;  // under WaitLock
    bool Signalled() const override { return count > 0; }
    void Acquire() override { --count; }
};
HANDLE WINAPI CreateSemaphoreW(void* /*security*/, int32_t initial, int32_t maximum, const char16_t* /*name*/) {
    if (maximum <= 0 || initial < 0 || initial > maximum) { SetLastErrorValue(kErrorInvalidParameter); return nullptr; }
    auto s = std::make_shared<SemaphoreObject>();
    s->count = initial;
    s->maximum = maximum;
    return NewHandle(s);
}
HANDLE WINAPI CreateSemaphoreA(void* security, int32_t initial, int32_t maximum, const char* /*name*/) {
    return CreateSemaphoreW(security, initial, maximum, nullptr);
}
BOOL WINAPI ReleaseSemaphore(HANDLE h, int32_t count, int32_t* previous) {
    auto s = HandleAs<SemaphoreObject>(h);
    if (!s) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    if (count <= 0) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    {
        std::lock_guard<std::mutex> lock(WaitLock());
        if (s->count > s->maximum - count) { SetLastErrorValue(298); return 0; }  // ERROR_TOO_MANY_POSTS
        if (previous) *previous = s->count;
        s->count += count;
    }
    NotifyWaiters();
    return 1;
}

// ---- mutexes (Microsoft's CreateMutex / OpenMutex / ReleaseMutex: a mutex is signalled while no thread owns it; the
// owning thread may wait on it again, and must release it as many times as it acquired it; ReleaseMutex by another
// thread fails with ERROR_NOT_OWNER). A name is shared inside this process (a second CreateMutex of the same name gives
// a handle to the same mutex and ERROR_ALREADY_EXISTS). Round 7: that a named mutex exists is also seen by other
// okay-winrun processes of the same Linux user, so a program's "is another copy running?" check works: CreateMutex
// gives ERROR_ALREADY_EXISTS (and no initial ownership, as documented for an existing mutex) and OpenMutex succeeds
// while another process holds a handle of that name. Ownership and waiting are not shared between processes: each
// process's handle is its own mutex. An owner that ends without releasing is not detected (no WAIT_ABANDONED). ----
struct MutexObject : KernelObject {
    long owner = 0;  // Linux thread id of the owner, 0 when free (under WaitLock)
    int depth = 0;
    int nameFd = -1;  // the name's lock file, read-locked while this process has the mutex (NameLock below)
    ~MutexObject() override {
        if (nameFd >= 0) close(nameFd);  // the lock goes with the descriptor
    }
    bool Signalled() const override { return depth == 0 || owner == static_cast<long>(syscall(SYS_gettid)); }
    void Acquire() override {
        owner = static_cast<long>(syscall(SYS_gettid));
        ++depth;
    }
};
std::mutex& MutexNamesLock() {
    static std::mutex m;
    return m;
}
std::vector<std::pair<std::u16string, std::weak_ptr<MutexObject>>>& MutexNames() {
    static std::vector<std::pair<std::u16string, std::weak_ptr<MutexObject>>> names;
    return names;
}
std::shared_ptr<MutexObject> FindMutex(const std::u16string& name) {
    auto& names = MutexNames();
    for (size_t i = 0; i < names.size();) {
        if (names[i].second.expired()) { names.erase(names.begin() + static_cast<long>(i)); continue; }  // all handles closed
        if (names[i].first == name) return names[i].second.lock();
        ++i;
    }
    return nullptr;
}
// A named mutex's presence between processes: a file per name in a folder of this Linux user's, holding a shared open
// file description lock (fcntl F_OFD_SETLK, man 2 fcntl) while a process has the mutex. Taking a write lock first tells
// whether another process holds one; the write lock is then turned into a read lock in one step (a lock conversion is
// atomic). The file name is the engine's string hash (okay::StringId::HashOf) of the name's UTF-8 text. Returns the descriptor (or -1 when the
// folder cannot be used: then the name is only shared inside this process) and whether another process has the name.
int NameLock(const std::u16string& name, bool create, bool& elsewhere) {
    elsewhere = false;
    const std::string dir = "/tmp/okay-winrun-" + std::to_string(getuid());
    if (mkdir(dir.c_str(), 0700) != 0 && errno != EEXIST) return -1;
    struct stat st;
    if (lstat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid()) return -1;
    const uint64_t h = okay::StringId::HashOf(Utf16ToUtf8(name.c_str()));
    char file[64];
    std::snprintf(file, sizeof file, "/mutex-%016llx", static_cast<unsigned long long>(h));
    const int fd = open((dir + file).c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW | (create ? O_CREAT : 0), 0600);
    if (fd < 0) return -1;
    struct flock fl;
    std::memset(&fl, 0, sizeof fl);
    fl.l_whence = SEEK_SET;
    fl.l_len = 1;
    fl.l_type = F_WRLCK;
    if (fcntl(fd, F_OFD_SETLK, &fl) != 0) elsewhere = true;
    fl.l_type = F_RDLCK;
    int r;
    do r = fcntl(fd, F_OFD_SETLKW, &fl); while (r != 0 && errno == EINTR);
    if (r != 0) { close(fd); return -1; }
    return fd;
}

std::u16string WideFromAnsi(const char* s) {
    std::u16string w;
    if (s) w = Utf8ToUtf16(s);
    return w;
}
constexpr uint32_t kErrorAlreadyExists = 183, kErrorNotOwner = 288, kErrorFileNotFound = 2;
HANDLE WINAPI CreateMutexW(void* /*security*/, BOOL initialOwner, const char16_t* name) {
    std::shared_ptr<MutexObject> m;
    bool existed = false;
    {
        std::lock_guard<std::mutex> lock(MutexNamesLock());
        if (name && *name) m = FindMutex(name);
        existed = m != nullptr;
        if (!m) {
            m = std::make_shared<MutexObject>();
            if (name && *name) {
                bool elsewhere = false;
                m->nameFd = NameLock(name, true, elsewhere);
                existed = elsewhere;  // another process has it: ERROR_ALREADY_EXISTS, no initial ownership
                MutexNames().push_back({std::u16string(name), m});
            }
        }
    }
    if (initialOwner && !existed) {
        std::lock_guard<std::mutex> lock(WaitLock());
        m->Acquire();
    }
    HANDLE h = NewHandle(m);
    if (!h) { SetLastErrorValue(kErrorNotEnoughMemory); return nullptr; }
    SetLastErrorValue(existed ? kErrorAlreadyExists : 0);
    return h;
}
HANDLE WINAPI CreateMutexA(void* security, BOOL initialOwner, const char* name) {
    const std::u16string w = WideFromAnsi(name);
    return CreateMutexW(security, initialOwner, name ? w.c_str() : nullptr);
}
HANDLE WINAPI OpenMutexW(DWORD /*access*/, BOOL /*inherit*/, const char16_t* name) {
    std::shared_ptr<MutexObject> m;
    {
        std::lock_guard<std::mutex> lock(MutexNamesLock());
        if (name && *name) m = FindMutex(name);
        if (!m && name && *name) {  // another process's: a mutex of this process's own under that name
            bool elsewhere = false;
            const int fd = NameLock(name, false, elsewhere);
            if (fd >= 0 && elsewhere) {
                m = std::make_shared<MutexObject>();
                m->nameFd = fd;
                MutexNames().push_back({std::u16string(name), m});
            } else if (fd >= 0) {
                close(fd);
            }
        }
    }
    if (!m) { SetLastErrorValue(kErrorFileNotFound); return nullptr; }
    return NewHandle(m);
}
HANDLE WINAPI OpenMutexA(DWORD access, BOOL inherit, const char* name) {
    const std::u16string w = WideFromAnsi(name);
    return OpenMutexW(access, inherit, name ? w.c_str() : nullptr);
}
BOOL WINAPI ReleaseMutex(HANDLE h) {
    auto m = HandleAs<MutexObject>(h);
    if (!m) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    {
        std::lock_guard<std::mutex> lock(WaitLock());
        if (m->depth == 0 || m->owner != static_cast<long>(syscall(SYS_gettid))) {
            SetLastErrorValue(kErrorNotOwner);
            return 0;
        }
        if (--m->depth == 0) m->owner = 0;
    }
    NotifyWaiters();
    return 1;
}

// ---- fibers (round 6; Microsoft's ConvertThreadToFiber, CreateFiber(Ex), SwitchToFiber, DeleteFiber, IsThreadAFiber,
// ConvertFiberToThread, and the documented TEB fields: NT_TIB.StackBase 0x08, StackLimit 0x10, FiberData 0x20, which
// GetCurrentFiber reads; GetFiberData reads the fiber's first field, its parameter). A fiber is our own Fiber record:
// its parameter first, then its saved stack pointer and stack. SwitchToFiber saves the System V callee-saved
// registers on the current stack and loads the other fiber's (okwr_fiber_switch below, our own assembly); the
// Microsoft-only callee-saved registers (rsi, rdi, xmm6-xmm15) are saved by the compiler around that call, because
// SwitchToFiber is a Microsoft-convention function calling a System V one. A fiber whose start routine returns ends
// its thread, as documented. ----
struct Fiber {
    void* parameter = nullptr;  // offset 0: GetFiberData
    void* sp = nullptr;         // the saved stack pointer while not running
    void* stack = nullptr;      // mmap'ed stack (null for a converted thread)
    size_t stackSize = 0;
    void* stackBase = nullptr, *stackLimit = nullptr;  // the TEB bounds while it runs
    void(WINAPI* start)(void*) = nullptr;
    bool converted = false;     // made by ConvertThreadToFiber
};

extern "C" void okwr_fiber_switch(void** saveSp, void* newSp);
extern "C" void okwr_fiber_entry();
extern "C" __attribute__((used)) void okwr_fiber_run(Fiber* f);
asm(R"(
    .text
    .globl okwr_fiber_switch
    .type okwr_fiber_switch, @function
okwr_fiber_switch:
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    subq $8, %rsp
    stmxcsr (%rsp)
    fnstcw 4(%rsp)
    movq %rsp, (%rdi)
    movq %rsi, %rsp
    ldmxcsr (%rsp)
    fldcw 4(%rsp)
    addq $8, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    ret
    .size okwr_fiber_switch, .-okwr_fiber_switch

    .globl okwr_fiber_entry
    .type okwr_fiber_entry, @function
okwr_fiber_entry:
    movq %r12, %rdi
    call okwr_fiber_run
    ud2
    .size okwr_fiber_entry, .-okwr_fiber_entry
)");

void* TebField(int offset) {
    void* v;
    asm volatile("movq %%gs:(%1), %0" : "=r"(v) : "r"(static_cast<intptr_t>(offset)));
    return v;
}
void SetTebField(int offset, void* v) { asm volatile("movq %0, %%gs:(%1)" : : "r"(v), "r"(static_cast<intptr_t>(offset)) : "memory"); }
constexpr int kTebStackBase = 0x08, kTebStackLimit = 0x10, kTebFiberData = 0x20;
thread_local bool tIsFiber = false;

void* WINAPI ConvertThreadToFiberEx(void* parameter, DWORD /*flags*/) {
    if (tIsFiber) { SetLastErrorValue(1280); return nullptr; }  // ERROR_ALREADY_FIBER
    Fiber* f = new Fiber;
    f->parameter = parameter;
    f->converted = true;
    f->stackBase = TebField(kTebStackBase);
    f->stackLimit = TebField(kTebStackLimit);
    SetTebField(kTebFiberData, f);
    tIsFiber = true;
    return f;
}
void* WINAPI ConvertThreadToFiber(void* parameter) { return ConvertThreadToFiberEx(parameter, 0); }
BOOL WINAPI ConvertFiberToThread() {
    if (!tIsFiber) { SetLastErrorValue(1281); return 0; }  // ERROR_ALREADY_THREAD
    Fiber* f = static_cast<Fiber*>(TebField(kTebFiberData));
    SetTebField(kTebFiberData, nullptr);
    tIsFiber = false;
    if (f && f->converted) delete f;
    return 1;
}
BOOL WINAPI IsThreadAFiber() { return tIsFiber ? 1 : 0; }

void* WINAPI CreateFiberEx(size_t /*commit*/, size_t reserve, DWORD /*flags*/, void(WINAPI* start)(void*), void* parameter) {
    const size_t page = 4096;
    size_t size = reserve ? reserve : (1u << 20);  // the documented default: the executable's reserve, 1 MB for ours
    size = (size + page - 1) / page * page;
    void* mem = mmap(nullptr, size + page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (mem == MAP_FAILED) { SetLastErrorValue(kErrorNotEnoughMemory); return nullptr; }
    mprotect(mem, page, PROT_NONE);  // a guard page below the stack
    Fiber* f = new Fiber;
    f->parameter = parameter;
    f->start = start;
    f->stack = mem;
    f->stackSize = size + page;
    f->stackLimit = static_cast<char*>(mem) + page;
    f->stackBase = static_cast<char*>(mem) + size + page;
    // The first switch "returns" into okwr_fiber_entry with r12 = the fiber; the frame matches okwr_fiber_switch's
    // pops: control words, r15, r14, r13, r12, rbx, rbp, then the return address. The stack is 16-byte aligned at the
    // entry's call, as System V wants.
    uint64_t* top = reinterpret_cast<uint64_t*>(f->stackBase);
    *--top = 0;                                             // alignment: rsp is 16-byte aligned after the
    *--top = 0;                                             // return into okwr_fiber_entry, before its call
    *--top = reinterpret_cast<uint64_t>(&okwr_fiber_entry);  // return address
    *--top = 0;                                             // rbp
    *--top = 0;                                             // rbx
    *--top = reinterpret_cast<uint64_t>(f);                 // r12
    *--top = 0;                                             // r13
    *--top = 0;                                             // r14
    *--top = 0;                                             // r15
    uint32_t mxcsr;
    uint16_t fpcw;
    asm volatile("stmxcsr %0" : "=m"(mxcsr));
    asm volatile("fnstcw %0" : "=m"(fpcw));
    uint64_t words = mxcsr | (static_cast<uint64_t>(fpcw) << 32);
    *--top = words;
    f->sp = top;
    return f;
}
void* WINAPI CreateFiber(size_t stackSize, void(WINAPI* start)(void*), void* parameter) {
    return CreateFiberEx(stackSize, stackSize, 0, start, parameter);
}

void WINAPI SwitchToFiber(void* to) {
    Fiber* next = static_cast<Fiber*>(to);
    Fiber* cur = static_cast<Fiber*>(TebField(kTebFiberData));
    if (!next || !cur || next == cur) return;
    cur->stackBase = TebField(kTebStackBase);
    cur->stackLimit = TebField(kTebStackLimit);
    SetTebField(kTebFiberData, next);
    SetTebField(kTebStackBase, next->stackBase);
    SetTebField(kTebStackLimit, next->stackLimit);
    okwr_fiber_switch(&cur->sp, next->sp);
}

void WINAPI DeleteFiber(void* fiber) {
    Fiber* f = static_cast<Fiber*>(fiber);
    if (!f) return;
    if (f == TebField(kTebFiberData)) ExitThread(0);  // deleting the running fiber ends the thread, as documented
    if (f->stack) munmap(f->stack, f->stackSize);
    delete f;
}

extern "C" __attribute__((used)) void okwr_fiber_run(Fiber* f) {
    f->start(f->parameter);
    ExitThread(0);  // a fiber's start routine returned: its thread ends
}

// OpenThread: a new handle to a thread of this process by its id (ERROR_INVALID_PARAMETER for an id that names no live
// thread, as documented). The access rights are not checked.
HANDLE WINAPI OpenThread(DWORD /*access*/, BOOL /*inherit*/, DWORD id) {
    std::shared_ptr<ThreadObject> t;
    {
        std::lock_guard<std::mutex> lock(ThreadIdsLock());
        auto it = ThreadIds().find(id);
        if (it != ThreadIds().end()) t = it->second.lock();
    }
    bool live = false;
    if (t) {
        std::lock_guard<std::mutex> lock(WaitLock());
        live = !t->done;
    }
    if (!live) { SetLastErrorValue(kErrorInvalidParameter); return nullptr; }
    return NewHandle(t);
}

// ---- DuplicateHandle (within this process only) and GetHandleInformation ----
BOOL WINAPI DuplicateHandle(HANDLE sourceProcess, HANDLE source, HANDLE targetProcess, HANDLE* target, DWORD /*access*/,
                            BOOL /*inherit*/, DWORD options) {
    if (!IsCurrentProcess(sourceProcess) || !IsCurrentProcess(targetProcess)) {
        SetLastErrorValue(kErrorInvalidHandle);
        return 0;
    }
    constexpr DWORD kCloseSource = 0x1;
    HANDLE made = nullptr;
    if (source == CurrentProcessPseudoHandle()) {
        auto p = std::make_shared<ProcessObject>();
        p->pid = getpid();
        made = NewHandle(p);
    } else if (source == CurrentThreadPseudoHandle()) {
        made = NewHandle(SelfObject());
    } else if (auto object = HandleObject(source)) {
        made = NewHandle(object);
    } else if (FdOfHandle(source) >= 0) {  // a console handle: a new handle on a copy of its descriptor
        const int fd = dup(FdOfHandle(source));
        made = fd >= 0 ? NewFileHandle(fd, true) : nullptr;
    } else {
        SetLastErrorValue(kErrorInvalidHandle);
        return 0;
    }
    if (!made) { SetLastErrorValue(kErrorNotEnoughMemory); return 0; }
    if (options & kCloseSource) CloseHandleImpl(source);
    if (target) *target = made;
    else CloseHandleImpl(made);
    return 1;
}

// GetHandleInformation: HANDLE_FLAG_INHERIT (1) and HANDLE_FLAG_PROTECT_FROM_CLOSE (2) are never set here.
BOOL WINAPI GetHandleInformation(HANDLE h, DWORD* flags) {
    if (!HandleObject(h) && FdOfHandle(h) < 0) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    if (flags) *flags = 0;
    return 1;
}

// ---- waits ----
DWORD WINAPI WaitForMultipleObjects(DWORD count, HANDLE const* handles, BOOL waitAll, DWORD ms) {
    if (count == 0 || count > 64 || !handles) { SetLastErrorValue(kErrorInvalidParameter); return kWaitFailed; }
    std::vector<std::shared_ptr<KernelObject>> objects;
    for (DWORD i = 0; i < count; ++i) {
        auto o = HandleObject(handles[i]);
        if (!o) { SetLastErrorValue(kErrorInvalidHandle); return kWaitFailed; }
        objects.push_back(o);
    }
    const int which = WaitOn(objects, waitAll != 0, ms);
    return which < 0 ? kWaitTimeout : kWaitObject0 + static_cast<DWORD>(which);
}
DWORD WINAPI WaitForSingleObject(HANDLE h, DWORD ms) { return WaitForMultipleObjects(1, &h, 0, ms); }

const Export kThreadExports[] = {
    {"kernel32.dll", "CreateThread", reinterpret_cast<void*>(&CreateThread)},
    {"kernel32.dll", "ResumeThread", reinterpret_cast<void*>(&ResumeThread)},
    {"kernel32.dll", "SuspendThread", reinterpret_cast<void*>(&SuspendThread)},
    {"kernel32.dll", "GetThreadContext", reinterpret_cast<void*>(&GetThreadContext)},
    {"kernel32.dll", "SetThreadContext", reinterpret_cast<void*>(&SetThreadContext)},
    {"kernel32.dll", "GetCurrentThread", reinterpret_cast<void*>(&GetCurrentThread)},
    {"kernel32.dll", "SetThreadPriority", reinterpret_cast<void*>(&SetThreadPriority)},
    {"kernel32.dll", "GetThreadPriority", reinterpret_cast<void*>(&GetThreadPriority)},
    {"kernel32.dll", "GetThreadTimes", reinterpret_cast<void*>(&GetThreadTimes)},
    {"kernel32.dll", "CreateSemaphoreW", reinterpret_cast<void*>(&CreateSemaphoreW)},
    {"kernel32.dll", "CreateSemaphoreA", reinterpret_cast<void*>(&CreateSemaphoreA)},
    {"kernel32.dll", "ReleaseSemaphore", reinterpret_cast<void*>(&ReleaseSemaphore)},
    {"kernel32.dll", "CreateMutexW", reinterpret_cast<void*>(&CreateMutexW)},
    {"kernel32.dll", "OpenThread", reinterpret_cast<void*>(&OpenThread)},
    {"kernel32.dll", "ConvertThreadToFiber", reinterpret_cast<void*>(&ConvertThreadToFiber)},
    {"kernel32.dll", "ConvertThreadToFiberEx", reinterpret_cast<void*>(&ConvertThreadToFiberEx)},
    {"kernel32.dll", "ConvertFiberToThread", reinterpret_cast<void*>(&ConvertFiberToThread)},
    {"kernel32.dll", "IsThreadAFiber", reinterpret_cast<void*>(&IsThreadAFiber)},
    {"kernel32.dll", "CreateFiber", reinterpret_cast<void*>(&CreateFiber)},
    {"kernel32.dll", "CreateFiberEx", reinterpret_cast<void*>(&CreateFiberEx)},
    {"kernel32.dll", "SwitchToFiber", reinterpret_cast<void*>(&SwitchToFiber)},
    {"kernel32.dll", "DeleteFiber", reinterpret_cast<void*>(&DeleteFiber)},
    {"kernel32.dll", "CreateMutexA", reinterpret_cast<void*>(&CreateMutexA)},
    {"kernel32.dll", "OpenMutexW", reinterpret_cast<void*>(&OpenMutexW)},
    {"kernel32.dll", "OpenMutexA", reinterpret_cast<void*>(&OpenMutexA)},
    {"kernel32.dll", "ReleaseMutex", reinterpret_cast<void*>(&ReleaseMutex)},
    {"kernel32.dll", "DuplicateHandle", reinterpret_cast<void*>(&DuplicateHandle)},
    {"kernel32.dll", "GetHandleInformation", reinterpret_cast<void*>(&GetHandleInformation)},
    {"kernel32.dll", "ExitThread", reinterpret_cast<void*>(&ExitThread)},
    {"kernel32.dll", "GetExitCodeThread", reinterpret_cast<void*>(&GetExitCodeThread)},
    {"kernel32.dll", "GetThreadId", reinterpret_cast<void*>(&GetThreadId)},
    {"kernel32.dll", "GetCurrentThreadId", reinterpret_cast<void*>(&GetCurrentThreadId)},
    {"kernel32.dll", "Sleep", reinterpret_cast<void*>(&Sleep)},
    {"kernel32.dll", "SwitchToThread", reinterpret_cast<void*>(&SwitchToThread)},
    {"kernel32.dll", "TlsAlloc", reinterpret_cast<void*>(&TlsAlloc)},
    {"kernel32.dll", "TlsFree", reinterpret_cast<void*>(&TlsFree)},
    {"kernel32.dll", "TlsGetValue", reinterpret_cast<void*>(&TlsGetValue)},
    {"kernel32.dll", "TlsSetValue", reinterpret_cast<void*>(&TlsSetValue)},
    {"kernel32.dll", "InitializeCriticalSection", reinterpret_cast<void*>(&InitializeCriticalSection)},
    {"kernel32.dll", "InitializeCriticalSectionAndSpinCount", reinterpret_cast<void*>(&InitializeCriticalSectionAndSpinCount)},
    {"kernel32.dll", "DeleteCriticalSection", reinterpret_cast<void*>(&DeleteCriticalSection)},
    {"kernel32.dll", "EnterCriticalSection", reinterpret_cast<void*>(&EnterCriticalSection)},
    {"kernel32.dll", "TryEnterCriticalSection", reinterpret_cast<void*>(&TryEnterCriticalSection)},
    {"kernel32.dll", "LeaveCriticalSection", reinterpret_cast<void*>(&LeaveCriticalSection)},
    {"kernel32.dll", "InitializeSRWLock", reinterpret_cast<void*>(&InitializeSRWLock)},
    {"kernel32.dll", "AcquireSRWLockExclusive", reinterpret_cast<void*>(&AcquireSRWLockExclusive)},
    {"kernel32.dll", "TryAcquireSRWLockExclusive", reinterpret_cast<void*>(&TryAcquireSRWLockExclusive)},
    {"kernel32.dll", "ReleaseSRWLockExclusive", reinterpret_cast<void*>(&ReleaseSRWLockExclusive)},
    {"kernel32.dll", "AcquireSRWLockShared", reinterpret_cast<void*>(&AcquireSRWLockShared)},
    {"kernel32.dll", "TryAcquireSRWLockShared", reinterpret_cast<void*>(&TryAcquireSRWLockShared)},
    {"kernel32.dll", "ReleaseSRWLockShared", reinterpret_cast<void*>(&ReleaseSRWLockShared)},
    {"kernel32.dll", "InitializeConditionVariable", reinterpret_cast<void*>(&InitializeConditionVariable)},
    {"kernel32.dll", "WakeConditionVariable", reinterpret_cast<void*>(&WakeConditionVariable)},
    {"kernel32.dll", "WakeAllConditionVariable", reinterpret_cast<void*>(&WakeAllConditionVariable)},
    {"kernel32.dll", "SleepConditionVariableCS", reinterpret_cast<void*>(&SleepConditionVariableCS)},
    {"kernel32.dll", "SleepConditionVariableSRW", reinterpret_cast<void*>(&SleepConditionVariableSRW)},
    {"kernel32.dll", "CreateEventW", reinterpret_cast<void*>(&CreateEventW)},
    {"kernel32.dll", "CreateEventA", reinterpret_cast<void*>(&CreateEventA)},
    {"kernel32.dll", "SetEvent", reinterpret_cast<void*>(&SetEvent)},
    {"kernel32.dll", "ResetEvent", reinterpret_cast<void*>(&ResetEvent)},
    {"kernel32.dll", "WaitForSingleObject", reinterpret_cast<void*>(&WaitForSingleObject)},
    {"kernel32.dll", "WaitForMultipleObjects", reinterpret_cast<void*>(&WaitForMultipleObjects)},
};
const RegisterExports<sizeof(kThreadExports) / sizeof(kThreadExports[0])> gThreadExports(kThreadExports);

}  // namespace

void RegisterProgramMainThread() { SelfObject(); }

std::shared_ptr<KernelObject> EventObjectOf(void* h) { return HandleAs<EventObject>(h); }
void SignalEventObject(const std::shared_ptr<KernelObject>& event) {
    auto* e = dynamic_cast<EventObject*>(event.get());
    if (!e) return;
    {
        std::lock_guard<std::mutex> lock(WaitLock());
        e->set = true;
    }
    NotifyWaiters();
}

}  // namespace okaywinrun
