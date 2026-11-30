// __declspec(noinline) where __GNUC__ is not defined (dropped, as an attribute is), GCC's
// __attribute__((..)) of advice only (always_inline, noinline, used, const), and GCC's
// __builtin___clear_cache(begin, end), which does nothing on x86-64 but evaluates its operands.
#include <cstdio>
#if defined(__GNUC__)
#define NOINL __attribute__((noinline, used))
#else
#define NOINL __declspec(noinline)
#endif
extern "C" NOINL int target39(int x) { return x * 7 + 3; }
inline __attribute__((always_inline)) int sq(int v) { return v * v; }
__attribute__((const, __noinline__)) static int twice(int v) { return v * 2; }
static int calls = 0;
static char *at(char *p) {
    ++calls;
    return p;
}
int main() {
    char buf[16] = {1, 2, 3};
    __builtin___clear_cache(at(buf), at(buf) + 16);
    std::printf("%d %d %d %d %d\n", target39(5), calls, buf[2], sq(7), twice(4));
    return 0;
}
