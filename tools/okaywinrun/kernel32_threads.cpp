// okay-winrun's own kernel32: threads, thread-local slots, locks, condition variables, events and waits.
// Each function follows Microsoft's public documentation of it (parameters, return values, the flags and error codes
// named here); the code is our own, on Linux threads and futexes.
//
// Threads: CreateThread starts a Linux thread that first makes its own thread block (NewThreadBlock: its TLS copies,
// GS), runs every image's TLS callbacks with DLL_THREAD_ATTACH, calls the start routine in the Microsoft convention,
// then the callbacks with DLL_THREAD_DETACH. The thread object becomes signalled when it ends.
// CRITICAL_SECTION (40 bytes the program owns, made by InitializeCriticalSection): its first field holds a pointer to
// our own recursive mutex. SRWLOCK and CONDITION_VARIABLE are pointer-sized and may be zero-initialised by the program
// (SRWLOCK_INIT, CONDITION_VARIABLE_INIT), so they keep their whole state in their own 32-bit word, with futexes.
#include "handles.hpp"
#include "winrun.hpp"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <climits>
#include <csetjmp>
#include <cstring>
#include <ctime>
#include <linux/futex.h>
#include <mutex>
#include <pthread.h>
#include <sched.h>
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
struct ThreadObject : KernelObject {
    StartRoutine start = nullptr;
    void* param = nullptr;
    bool done = false;                 // under WaitLock
    DWORD exitCode = kStillActive;     // under WaitLock
    std::atomic<uint32_t> resumed{0};  // CREATE_SUSPENDED: 0 until ResumeThread
    std::atomic<DWORD> tid{0};
    bool Signalled() const override { return done; }
};

// ExitThread jumps back here (Windows does not unwind the thread's frames either).
thread_local sigjmp_buf* tThreadExit = nullptr;
thread_local DWORD tExitCode = 0;

void* ThreadMain(void* arg) {
    auto keep = *static_cast<std::shared_ptr<ThreadObject>*>(arg);
    delete static_cast<std::shared_ptr<ThreadObject>*>(arg);
    void* teb = NewThreadBlock();
    if (!teb || !EnterThreadBlock(teb)) _exit(127);
    keep->tid.store(static_cast<DWORD>(syscall(SYS_gettid)));
    FutexWake(Word(&keep->tid), INT_MAX);
    while (keep->resumed.load() == 0) FutexWait(&keep->resumed, 0, kInfinite);
    {   // every Windows thread starts with the documented floating-point state (see RunImage)
        const uint16_t fpcsr = 0x027F;
        const uint32_t mxcsr = 0x1F80;
        __asm__ volatile("fldcw %0\n\tldmxcsr %1" : : "m"(fpcsr), "m"(mxcsr));
    }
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
    {
        std::lock_guard<std::mutex> lock(WaitLock());
        keep->done = true;
        keep->exitCode = code;
    }
    NotifyWaiters();
    return nullptr;
}

HANDLE WINAPI CreateThread(void* /*security*/, uint64_t stackSize, StartRoutine start, void* param, DWORD flags, DWORD* id) {
    if (!start) { SetLastErrorValue(kErrorInvalidParameter); return nullptr; }
    auto t = std::make_shared<ThreadObject>();
    t->start = start;
    t->param = param;
    t->resumed.store((flags & kCreateSuspended) ? 0 : 1);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, stackSize >= (256u << 10) ? stackSize : (1u << 20));  // Windows' default: 1 MiB
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t pt;
    auto* arg = new std::shared_ptr<ThreadObject>(t);
    const int rc = pthread_create(&pt, &attr, ThreadMain, arg);
    pthread_attr_destroy(&attr);
    if (rc != 0) { delete arg; SetLastErrorValue(kErrorNotEnoughMemory); return nullptr; }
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

DWORD WINAPI ResumeThread(HANDLE h) {
    auto t = HandleAs<ThreadObject>(h);
    if (!t) { SetLastErrorValue(kErrorInvalidHandle); return 0xFFFFFFFF; }
    const DWORD before = t->resumed.exchange(1) ? 0 : 1;  // the suspend count before this call
    FutexWake(&t->resumed, INT_MAX);
    return before;
}

BOOL WINAPI GetExitCodeThread(HANDLE h, DWORD* code) {
    auto t = HandleAs<ThreadObject>(h);
    if (!t || !code) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    std::lock_guard<std::mutex> lock(WaitLock());
    *code = t->exitCode;
    return 1;
}

DWORD WINAPI GetThreadId(HANDLE h) {
    auto t = HandleAs<ThreadObject>(h);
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
}  // namespace okaywinrun
