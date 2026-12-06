// Round E8 (X27): the C side of export_list.okay. Each slice is a pointer and a count, each `ref` parameter and the
// `this` of a method that changes it a pointer, the `this` of a method that only reads it the struct by value. Our own
// code.
#include "c_abi.hpp"
#include <cstdint>
#include <cstdio>

struct Counter {
    int64_t total;
    int64_t steps;
};

extern "C" {
OKAY_C void okay_el_add(Counter* c, int64_t by);
OKAY_C int64_t okay_el_average(Counter c);
OKAY_C int64_t okay_el_sum(const int64_t* items, uint64_t count);
OKAY_C uint64_t okay_el_reverse(const int64_t* from, uint64_t fromCount, int64_t* to, uint64_t toCount);
OKAY_C bool okay_el_min_max(const int64_t* items, uint64_t count, int64_t* low, int64_t* high);
}

int main() {
    Counter c{0, 0};
    const int64_t adds[6] = {4, 8, 15, 16, 23, 42};
    for (int i = 0; i < 6; ++i) okay_el_add(&c, adds[i]);
    std::printf("total %lld steps %lld average %lld\n", (long long)c.total, (long long)c.steps, (long long)okay_el_average(c));
    int64_t items[5] = {3, -7, 12, 5, 0};
    std::printf("sum %lld, empty %lld\n", (long long)okay_el_sum(items, 5), (long long)okay_el_sum(nullptr, 0));
    int64_t out[3] = {0, 0, 0};
    uint64_t n = okay_el_reverse(items, 5, out, 3);
    std::printf("reverse %llu: %lld %lld %lld\n", (unsigned long long)n, (long long)out[0], (long long)out[1], (long long)out[2]);
    int64_t lo = 0, hi = 0;
    bool ok = okay_el_min_max(items, 5, &lo, &hi);
    std::printf("min_max %d %lld %lld, empty %d\n", ok ? 1 : 0, (long long)lo, (long long)hi, okay_el_min_max(items, 0, &lo, &hi) ? 1 : 0);
    return 0;
}
