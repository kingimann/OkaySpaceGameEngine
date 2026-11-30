// OkayLink compatibility test: thread_local with a constructor, in the main thread and a second thread.
#include <windows.h>
#include <cstdio>

struct Slot {
    int v;
    Slot() : v(100) {}
};
thread_local Slot slot;
thread_local int counter = 3;

static DWORD WINAPI worker(LPVOID p) {
    counter += static_cast<int>(reinterpret_cast<INT_PTR>(p));
    slot.v += 1;
    return static_cast<DWORD>(counter + slot.v);
}

int main() {
    HANDLE h = CreateThread(nullptr, 0, worker, reinterpret_cast<LPVOID>(5), 0, nullptr);
    WaitForSingleObject(h, INFINITE);
    DWORD code = 0;
    GetExitCodeThread(h, &code);
    CloseHandle(h);
    std::printf("thread %lu main %d %d\n", static_cast<unsigned long>(code), counter, slot.v);
    return static_cast<int>(code % 50);
}
