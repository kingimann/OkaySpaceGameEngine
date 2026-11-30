// okay-winrun's handle table and waits (handles.hpp says what they follow). Also CloseHandle, exported for every kind.
#include "handles.hpp"

#include "winrun.hpp"

#include <cerrno>
#include <chrono>
#include <cstring>
#include <signal.h>
#include <unistd.h>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

constexpr uintptr_t kFirstHandle = 0x2000;
constexpr size_t kMaxHandles = 1 << 16;

std::mutex& TableLock() {
    static std::mutex m;
    return m;
}
std::vector<std::shared_ptr<KernelObject>>& Table() {
    static std::vector<std::shared_ptr<KernelObject>> t;
    return t;
}

bool IndexOf(void* h, size_t& index) {
    const uintptr_t v = reinterpret_cast<uintptr_t>(h);
    if (v < kFirstHandle || (v - kFirstHandle) % 4 != 0) return false;
    index = (v - kFirstHandle) / 4;
    return true;
}

int WINAPI CloseHandle(void* h) {
    if (CloseHandleImpl(h)) return 1;
    SetLastErrorValue(kErrorInvalidHandle);
    return 0;
}

const Export kHandleExports[] = {
    {"kernel32.dll", "CloseHandle", reinterpret_cast<void*>(&CloseHandle)},
};
const RegisterExports<1> gHandleExports(kHandleExports);

}  // namespace

void* NewHandle(std::shared_ptr<KernelObject> object) {
    std::lock_guard<std::mutex> lock(TableLock());
    auto& t = Table();
    for (size_t i = 0; i < t.size(); ++i)
        if (!t[i]) {
            t[i] = std::move(object);
            return reinterpret_cast<void*>(kFirstHandle + 4 * i);
        }
    if (t.size() >= kMaxHandles) return nullptr;
    t.push_back(std::move(object));
    return reinterpret_cast<void*>(kFirstHandle + 4 * (t.size() - 1));
}

std::shared_ptr<KernelObject> HandleObject(void* h) {
    size_t i;
    if (!IndexOf(h, i)) return nullptr;
    std::lock_guard<std::mutex> lock(TableLock());
    return i < Table().size() ? Table()[i] : nullptr;
}

bool CloseHandleImpl(void* h) {
    size_t i;
    if (!IndexOf(h, i)) return false;
    std::shared_ptr<KernelObject> gone;  // destroyed after the table lock is released
    {
        std::lock_guard<std::mutex> lock(TableLock());
        if (i >= Table().size() || !Table()[i]) return false;
        gone = std::move(Table()[i]);
    }
    return true;
}

bool ProcessObject::Signalled() const { return kill(pid, 0) != 0 && errno == ESRCH; }

bool IsCurrentProcess(void* h) {
    if (h == CurrentProcessPseudoHandle()) return true;
    auto p = HandleAs<ProcessObject>(h);
    return p && p->pid == getpid();
}

std::mutex& WaitLock() {
    static std::mutex m;
    return m;
}
std::condition_variable& WaitChanged() {
    static std::condition_variable cv;
    return cv;
}
void NotifyWaiters() { WaitChanged().notify_all(); }

int WaitOn(const std::vector<std::shared_ptr<KernelObject>>& objects, bool all, uint32_t ms) {
    std::unique_lock<std::mutex> lock(WaitLock());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    for (;;) {
        if (all) {
            bool every = !objects.empty();
            for (const auto& o : objects) every = every && o && o->Signalled();
            if (every) {
                for (const auto& o : objects) o->Acquire();
                return 0;
            }
        } else {
            for (size_t i = 0; i < objects.size(); ++i)
                if (objects[i] && objects[i]->Signalled()) {
                    objects[i]->Acquire();
                    return static_cast<int>(i);
                }
        }
        if (ms == 0) return -1;
        bool poll = false;
        for (const auto& o : objects) poll = poll || (o && o->NeedsPolling());
        if (poll) {
            auto next = std::chrono::steady_clock::now() + std::chrono::milliseconds(20);
            if (ms != kInfinite && next > deadline) next = deadline;
            WaitChanged().wait_until(lock, next);
            if (ms != kInfinite && std::chrono::steady_clock::now() >= deadline) ms = 0;
        } else if (ms == kInfinite) {
            WaitChanged().wait(lock);
        } else if (WaitChanged().wait_until(lock, deadline) == std::cv_status::timeout) {
            // One last look, then time out (an object signalled exactly at the deadline still counts).
            ms = 0;
        }
    }
}

void SetLastErrorValue(uint32_t code) {
    __asm__ volatile("movl %0, %%gs:0x68" : : "r"(code) : "memory");
}
uint32_t LastErrorValue() {
    uint32_t code;
    __asm__ volatile("movl %%gs:0x68, %0" : "=r"(code) : : "memory");
    return code;
}

}  // namespace okaywinrun
