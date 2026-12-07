// okay.net used from OkayScript code linked into a C++ program (net_obj.okay, design note 96): UDP datagrams between two
// sockets over 127.0.0.1 with an echo thread OkayScript starts, and a TCP echo of okay.async tasks on okay.net's
// reactor thread, and okay.async tasks computing Fibonacci numbers; from the main thread, then from four C++ threads at once. Our own code.
#include "c_abi.hpp"
#include <cstdint>
#include <cstdio>
#ifdef _WIN32
#include <windows.h>  // MinGW's win32 thread model has no std::thread (CLAUDE.md rule 21a)
#else
#include <thread>
#endif

extern "C" OKAY_C int64_t os_udp(int64_t count);
extern "C" OKAY_C int64_t os_tcp_async(int64_t count);
extern "C" OKAY_C int64_t os_async(int64_t n, int64_t fan);

namespace {

const int kThreads = 4;

struct Work {
    int64_t udp = 0, tcp = 0, async = 0;
};

void Run(Work* w) {
    w->udp = os_udp(20);
    w->tcp = os_tcp_async(5);
    w->async = os_async(12, 50);
}

#ifdef _WIN32
DWORD WINAPI RunWin(LPVOID p) {
    Run(static_cast<Work*>(p));
    return 0;
}
#endif

}  // namespace

int main() {
    std::printf("udp %lld\n", static_cast<long long>(os_udp(20)));
    std::printf("tcp %lld\n", static_cast<long long>(os_tcp_async(5)));
    std::printf("async %lld\n", static_cast<long long>(os_async(15, 200)));
    Work work[kThreads];
#ifdef _WIN32
    HANDLE threads[kThreads];
    for (int t = 0; t < kThreads; ++t) threads[t] = CreateThread(nullptr, 0, RunWin, &work[t], 0, nullptr);
    WaitForMultipleObjects(kThreads, threads, TRUE, INFINITE);
    for (HANDLE h : threads) CloseHandle(h);
#else
    std::thread threads[kThreads];
    for (int t = 0; t < kThreads; ++t) threads[t] = std::thread(Run, &work[t]);
    for (std::thread& t : threads) t.join();
#endif
    for (int t = 0; t < kThreads; ++t)
        std::printf("thread %d: udp %lld, tcp %lld, async %lld\n", t, static_cast<long long>(work[t].udp),
                    static_cast<long long>(work[t].tcp), static_cast<long long>(work[t].async));
    return 0;
}
