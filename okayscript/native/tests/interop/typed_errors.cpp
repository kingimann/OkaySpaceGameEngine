// Calls typed_errors.okay's exports (design note 35): errors stay inside the object and come out as values. Our own code.
#include "c_abi.hpp"
#include <cstdint>
#include <cstdio>

extern "C" OKAY_C int64_t okay_div_or(int64_t, int64_t, int64_t);
extern "C" OKAY_C int32_t okay_div_code(int64_t, int64_t, int64_t*);
extern "C" OKAY_C int64_t okay_describe_length(int64_t, int64_t);
extern "C" OKAY_C int64_t okay_live_blocks();

int main() {
    std::printf("%lld %lld %lld\n", (long long)okay_div_or(10, 3, -1), (long long)okay_div_or(10, 0, -1),
                (long long)okay_div_or(2000000, 2, -7));
    int64_t q = 0;
    int c1 = okay_div_code(42, 6, &q);
    std::printf("%d %lld\n", c1, (long long)q);
    q = 0;
    int c2 = okay_div_code(1, 0, &q);
    int c3 = okay_div_code(5000000, 5, &q);
    std::printf("%d %d %lld\n", c2, c3, (long long)q);
    std::printf("%lld %lld\n", (long long)okay_describe_length(100, 7), (long long)okay_describe_length(100, 0));
    std::printf("%lld\n", (long long)okay_live_blocks());
    return 0;
}
