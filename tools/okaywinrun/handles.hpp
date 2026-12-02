#pragma once
// okay-winrun's kernel objects and handles: the one table every DLL file uses (files, threads, events, ...).
//
// A HANDLE given to the program is a small number (a multiple of 4 from 0x2000, as Windows handles are multiples of 4);
// it names a KernelObject. Waiting follows Microsoft's documented rules for WaitForSingleObject and
// WaitForMultipleObjects: an object is "signalled" or not, and a successful wait on some objects changes them (an
// auto-reset event goes back to unsignalled). All waits and all state changes that can wake a waiter happen under one
// lock (WaitLock), with one condition variable; that is slower than per-object queues but has no lost wake-ups, and a
// test runner needs correctness first. Our own design.
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace okaywinrun {

struct KernelObject {
    virtual ~KernelObject() = default;
    // Called with WaitLock held.
    virtual bool Signalled() const { return false; }
    // A wait on this object succeeded (WaitLock held): an auto-reset event or a semaphore takes its count here.
    virtual void Acquire() {}
    // True when nothing calls NotifyWaiters as the object becomes signalled (a process found by OpenProcess): a wait on
    // it looks again every 20 ms.
    virtual bool NeedsPolling() const { return false; }
};

// A process: OpenProcess, and DuplicateHandle of GetCurrentProcess()'s pseudo handle. Signalled once the process has
// ended (as a process handle is on Windows).
struct ProcessObject : KernelObject {
    int pid = 0;
    bool Signalled() const override;
    bool NeedsPolling() const override { return true; }
};
// The main thread of a process started with CREATE_SUSPENDED (kernel32_process.cpp): ResumeThread on its handle lets
// the program start. Returns the suspend count before the call.
struct ResumableObject : KernelObject {
    virtual uint32_t ResumeOnce() = 0;
};
// The pseudo handles of GetCurrentProcess() and GetCurrentThread(): (HANDLE)-1 and (HANDLE)-2, as documented.
inline void* CurrentProcessPseudoHandle() { return reinterpret_cast<void*>(static_cast<intptr_t>(-1)); }
inline void* CurrentThreadPseudoHandle() { return reinterpret_cast<void*>(static_cast<intptr_t>(-2)); }
// Whether `h` names this process: its pseudo handle, or a ProcessObject handle for our own process id.
bool IsCurrentProcess(void* h);

// Gives the program a new handle for `object`; null when the table is full.
void* NewHandle(std::shared_ptr<KernelObject> object);
// The object behind `h`, or null when `h` is not a live handle.
std::shared_ptr<KernelObject> HandleObject(void* h);
template <typename T>
std::shared_ptr<T> HandleAs(void* h) {
    return std::dynamic_pointer_cast<T>(HandleObject(h));
}
// Removes the handle; the object lives on while another handle or a running thread holds it. False for a bad handle.
bool CloseHandleImpl(void* h);

// The event object behind `h` (CreateEvent's), or null when `h` is not an event. Holding the pointer keeps the event
// alive after the program closes its handle.
std::shared_ptr<KernelObject> EventObjectOf(void* h);
// SetEvent on an event object from EventObjectOf, safe from any Linux thread (it never touches a thread's last error).
void SignalEventObject(const std::shared_ptr<KernelObject>& event);

// The lock and condition variable every wait and every signalling change uses (see the header comment).
std::mutex& WaitLock();
std::condition_variable& WaitChanged();
// Call after making any object signalled (with or without WaitLock held).
void NotifyWaiters();

// Waits until `all` (or, when !all, the first in order) of `objects` are signalled, or `ms` milliseconds pass
// (0xFFFFFFFF = INFINITE). Returns the index of the object that ended the wait (0 when `all`), or -1 on time-out.
int WaitOn(const std::vector<std::shared_ptr<KernelObject>>& objects, bool all, uint32_t ms);

// The calling thread's last-error value: the TEB's LastErrorValue at GS:0x68 (Microsoft's documented TEB field).
void SetLastErrorValue(uint32_t code);
uint32_t LastErrorValue();

// Error codes used by more than one file (values from Microsoft's "System Error Codes").
constexpr uint32_t kErrorInvalidHandle = 6;
constexpr uint32_t kErrorNotEnoughMemory = 8;
constexpr uint32_t kErrorInvalidParameter = 87;
constexpr uint32_t kErrorTimeout = 1460;
// Wait results (WaitForSingleObject's documented return values).
constexpr uint32_t kWaitObject0 = 0x00000000;
constexpr uint32_t kWaitTimeout = 0x00000102;
constexpr uint32_t kWaitFailed = 0xFFFFFFFF;
constexpr uint32_t kInfinite = 0xFFFFFFFF;

}  // namespace okaywinrun
