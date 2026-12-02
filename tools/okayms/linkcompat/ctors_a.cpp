// OkayLink compatibility test: static constructors and destructors in two objects, atexit, and a start-up hook placed
// in the .CRT$XCU table by hand (the table MSVC's and MinGW's runtimes both run before main).
#include <cstdio>
#include <cstdlib>

struct Noisy {
    const char* n;
    Noisy(const char* s) : n(s) { std::printf("make %s\n", n); }
    ~Noisy() { std::printf("drop %s\n", n); }
};
Noisy a("a");
extern int from_b();

static void crt_hook() { std::printf("crt hook\n"); }
#if defined(_MSC_VER)
#pragma section(".CRT$XCU", read)
__declspec(allocate(".CRT$XCU")) static void (*hook_ptr)() = crt_hook;
#else
__attribute__((section(".CRT$XCU"), used)) static void (*hook_ptr)() = crt_hook;
#endif

static void bye() { std::printf("atexit\n"); }

int main() {
    std::atexit(bye);
    std::printf("main %d\n", from_b());
    return 11;
}
