// The C++ side of varargs.okay: C functions with `...` that OkayScript calls, and the same calls made from C++; the
// two answers are printed side by side. Our own code.
#include "c_abi.hpp"
#include <stdarg.h>
#include <cstdint>
#include <cstdio>

// The windows-stand-ins run defines OKAY_C as the Microsoft x64 convention on Linux: GCC reads such a function's
// further arguments with its ms_va_list built-ins.
#ifdef OKAY_MS_STANDINS
#define VA_LIST __builtin_ms_va_list
#define VA_START __builtin_ms_va_start
#define VA_END __builtin_ms_va_end
#else
#define VA_LIST va_list
#define VA_START va_start
#define VA_END va_end
#endif

// Each kind: i an int, l a long long, d a double, p a char pointer (its first byte counts). The sum weights the k-th
// value by k + 1, so a value read from the wrong place changes the answer.
extern "C" OKAY_C double host_mix(int count, const char* kinds, ...) {
    VA_LIST ap;
    VA_START(ap, kinds);
    double sum = 0;
    for (int k = 0; k < count; ++k) {
        double v = 0;
        switch (kinds[k]) {
        case 'i': v = va_arg(ap, int); break;
        case 'l': v = (double)va_arg(ap, long long); break;
        case 'd': v = va_arg(ap, double); break;
        case 'p': v = (unsigned char)*va_arg(ap, const char*); break;
        default: v = -1e9;
        }
        sum += (k + 1) * v;
    }
    VA_END(ap);
    return sum;
}

extern "C" OKAY_C long long host_ints(int n, ...) {
    VA_LIST ap;
    VA_START(ap, n);
    long long sum = 0;
    for (int k = 0; k < n; ++k) sum = sum * 3 + va_arg(ap, int);
    VA_END(ap);
    return sum;
}

extern "C" OKAY_C double okay_mix_small();
extern "C" OKAY_C double okay_mix_promoted();
extern "C" OKAY_C double okay_mix_many();
extern "C" OKAY_C long long okay_ints();

int main() {
    std::printf("small: %.17g %.17g\n", okay_mix_small(), host_mix(3, "idd", 7, 1.5, 2.25));
    std::printf("promoted: %.17g %.17g\n", okay_mix_promoted(),
                host_mix(6, "iiiidp", -5, 200, 1, 'Z', 0.375, "hello"));
    std::printf("many: %.17g %.17g\n", okay_mix_many(),
                host_mix(21, "lldddddlllldddiiidddd", 100000000000LL, -2LL, 0.5, 1.5, 2.5, 3.5, 4.5, 3LL, 4LL, 5LL, 6LL,
                         5.5, 6.5, 7.5, -7, 8, 9, 8.5, 9.5, 10.5, 11.5));
    std::printf("ints: %lld %lld\n", okay_ints(), host_ints(4, 1, -300, 65000, 2147483647));
    return 0;
}
