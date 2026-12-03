// Links two OkayScript objects (two_modules.okay, two_modules_b.okay) and calls both. Our own code.
#include "c_abi.hpp"
#include <cstdint>
#include <cstdio>

extern "C" OKAY_C uint64_t okay_first(uint64_t);
extern "C" OKAY_C uint64_t okay_second(uint64_t);

int main() {
    std::fflush(stdout);
    uint64_t a = okay_first(5);
    uint64_t b = okay_second(7);
    uint64_t c = okay_first(6);
    std::printf("%llu %llu %llu\n", (unsigned long long)a, (unsigned long long)b, (unsigned long long)c);
    return 0;
}
