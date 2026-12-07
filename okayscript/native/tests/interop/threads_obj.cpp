// Threads in OkayScript objects linked into a C++ program (threads_obj.okay, design note 96): OkayScript code that
// starts threads, uses a Channel, Atomic and thread.Gather, called from the main thread and from eight C++ threads at
// once, each with its own threadlocal copy. Every number printed is the same on every run. Our own code.
#include "c_abi.hpp"
#include <cstdint>
#include <cstdio>
#ifdef _WIN32
#include <windows.h>  // MinGW's win32 thread model has no std::thread (CLAUDE.md rule 21a)
#else
#include <thread>
#endif

extern "C" OKAY_C int64_t os_add(int64_t k);
extern "C" OKAY_C int64_t os_calls();
extern "C" OKAY_C int64_t os_thread_number();
extern "C" OKAY_C int64_t os_spawn(int64_t n, int64_t parts);
extern "C" OKAY_C int64_t os_live_blocks();

namespace {

const int kThreads = 8;
const int kCalls = 2000;

struct Work {
    int id = 0;
    int64_t last = 0, spawned = 0, number = -1;
};

void Run(Work* w) {
    for (int i = 0; i < kCalls; ++i) w->last = os_add(i + w->id);
    w->spawned = os_spawn(200 + w->id, 3);
    w->number = os_thread_number();
}

#ifdef _WIN32
DWORD WINAPI RunWin(LPVOID p) {
    Run(static_cast<Work*>(p));
    return 0;
}
#endif

}  // namespace

int main() {
    std::printf("main thread number %lld\n", static_cast<long long>(os_thread_number()));
    std::printf("spawn %lld\n", static_cast<long long>(os_spawn(1000, 4)));
    int64_t mine = 0;
    for (int i = 0; i < 5; ++i) mine = os_add(i);
    std::printf("main's own count %lld\n", static_cast<long long>(mine));
    const int64_t before = os_live_blocks();
    Work work[kThreads];
#ifdef _WIN32
    HANDLE threads[kThreads];
    for (int t = 0; t < kThreads; ++t) {
        work[t].id = t;
        threads[t] = CreateThread(nullptr, 0, RunWin, &work[t], 0, nullptr);
    }
    WaitForMultipleObjects(kThreads, threads, TRUE, INFINITE);
    for (HANDLE h : threads) CloseHandle(h);
#else
    std::thread threads[kThreads];
    for (int t = 0; t < kThreads; ++t) {
        work[t].id = t;
        threads[t] = std::thread(Run, &work[t]);
    }
    for (std::thread& t : threads) t.join();
#endif
    for (const Work& w : work)
        std::printf("thread %d: own count %lld, spawn %lld, number %lld\n", w.id, static_cast<long long>(w.last),
                    static_cast<long long>(w.spawned), static_cast<long long>(w.number));
    std::printf("calls %lld\n", static_cast<long long>(os_calls()));
    std::printf("heap blocks back: %s\n", os_live_blocks() == before ? "yes" : "no");
    return 0;
}
