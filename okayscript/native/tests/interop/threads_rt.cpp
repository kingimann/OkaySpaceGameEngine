// Two OkayScript systems with one shared runtime (threads_rt.okay, threads_rt_b.okay; design notes 78 and 96), called
// from four C++ threads at once: each thread counts its own calls in a threadlocal variable of one system, and asks the
// other system to start threads that call the first. Our own code.
#include "c_abi.hpp"
#include <cstdint>
#include <cstdio>
#ifdef _WIN32
#include <windows.h>  // MinGW's win32 thread model has no std::thread (CLAUDE.md rule 21a)
#else
#include <thread>
#endif

extern "C" OKAY_C int64_t okay_rt_count();
extern "C" OKAY_C int64_t okay_rt_b_spawn(int64_t threads, int64_t k);
extern "C" OKAY_C int64_t okay_rt_b_total();

namespace {

struct Work {
    int64_t own = 0, spawned = 0;
};

void Run(Work* w) {
    for (int i = 0; i < 500; ++i) w->own = okay_rt_count();
    w->spawned = okay_rt_b_spawn(3, 100);
}

#ifdef _WIN32
DWORD WINAPI RunWin(LPVOID p) {
    Run(static_cast<Work*>(p));
    return 0;
}
#endif

}  // namespace

int main() {
    Work work[4];
#ifdef _WIN32
    HANDLE threads[4];
    for (int t = 0; t < 4; ++t) threads[t] = CreateThread(nullptr, 0, RunWin, &work[t], 0, nullptr);
    WaitForMultipleObjects(4, threads, TRUE, INFINITE);
    for (HANDLE h : threads) CloseHandle(h);
#else
    std::thread threads[4];
    for (int t = 0; t < 4; ++t) threads[t] = std::thread(Run, &work[t]);
    for (std::thread& t : threads) t.join();
#endif
    for (int t = 0; t < 4; ++t)
        std::printf("thread %d: own %lld, spawned %lld\n", t, static_cast<long long>(work[t].own),
                    static_cast<long long>(work[t].spawned));
    std::printf("total %lld\n", static_cast<long long>(okay_rt_b_total()));
    return 0;
}
