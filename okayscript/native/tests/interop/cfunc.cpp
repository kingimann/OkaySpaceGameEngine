// The C++ side of cfunc.okay: C function pointers in both directions. Our own code.
#include "c_abi.hpp"
#include <cstdint>
#include <cstdio>

typedef int (OKAY_C *BeforeFn)(const int64_t*, const int64_t*);
typedef int64_t (OKAY_C *I64Fn)(int64_t);
typedef double (OKAY_C *ScaleFn)(double, int);

// An insertion sort that asks `before` whether a should come before b.
extern "C" OKAY_C void host_sort(int64_t* items, int64_t count, BeforeFn before) {
    for (int64_t i = 1; i < count; ++i) {
        int64_t v = items[i];
        int64_t j = i - 1;
        while (j >= 0 && before(&v, &items[j])) {
            items[j + 1] = items[j];
            --j;
        }
        items[j + 1] = v;
    }
}
extern "C" OKAY_C int64_t host_apply(I64Fn f, int64_t x) { return f(x) + 1; }

static OKAY_C int64_t plus_one(int64_t x) { return x + 1; }
static OKAY_C int64_t times_three(int64_t x) { return x * 3; }
extern "C" OKAY_C I64Fn host_pick(int which) { return which == 0 ? plus_one : times_three; }
extern "C" OKAY_C int64_t host_double(int64_t x) { return x * 2; }
extern "C" OKAY_C uint32_t host_mask(uint8_t hi, uint8_t lo) { return (static_cast<uint32_t>(hi) << 8) | lo; }

static OKAY_C double add_half(double v, int n) { return v + 0.5 * n; }

extern "C" OKAY_C int64_t okay_sort_through_c();
extern "C" OKAY_C int64_t okay_apply_square();
extern "C" OKAY_C int64_t okay_use_picked();
extern "C" OKAY_C int64_t okay_name_c();
extern "C" OKAY_C double okay_call_given(ScaleFn g, double v);
extern "C" OKAY_C double okay_scale_twice(double v, int times);
extern "C" OKAY_C uint64_t okay_unsigned_words(uint16_t x);
extern "C" OKAY_C int8_t okay_negate_byte(int8_t v);

int main() {
    std::printf("sorted: %lld\n", (long long)okay_sort_through_c());
    std::printf("apply: %lld\n", (long long)okay_apply_square());
    std::printf("picked: %lld\n", (long long)okay_use_picked());
    std::printf("named: %lld\n", (long long)okay_name_c());
    std::printf("given: %.17g\n", okay_call_given(add_half, 4.0));
    std::printf("own: %.17g\n", okay_call_given(okay_scale_twice, 4.0));
    std::printf("unsigned: %llu\n", (unsigned long long)okay_unsigned_words(1000));
    std::printf("signed char: %d\n", (int)okay_negate_byte(-100));
    return 0;
}
