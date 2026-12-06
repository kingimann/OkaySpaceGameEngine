// Two OkayScript systems compiled separately against one shared runtime (design note 75): memory one allocates the
// other frees, in both directions, one heap counts both, and the second calls the first through `import`. Our own code.
#include "c_abi.hpp"
#include <cstdint>
#include <cstdio>
#include <initializer_list>

extern "C" OKAY_C unsigned char* okay_sr_a_make(uint64_t n, unsigned char fill);
extern "C" OKAY_C uint64_t okay_sr_a_free(unsigned char* p, uint64_t n);
extern "C" OKAY_C int64_t okay_sr_a_live();
extern "C" OKAY_C int64_t okay_sr_a_list(int64_t n);
extern "C" OKAY_C uint64_t okay_sr_b_take(unsigned char* p, uint64_t n);
extern "C" OKAY_C unsigned char* okay_sr_b_make(uint64_t n);
extern "C" OKAY_C uint64_t okay_sr_b_roundtrip(uint64_t n);
extern "C" OKAY_C int64_t okay_sr_b_live();
extern "C" OKAY_C int64_t okay_sr_b_list(int64_t n);

int main() {
    const int64_t start = okay_sr_a_live();
    std::printf("same heap at start: %d\n", start == okay_sr_b_live() ? 1 : 0);
    // A allocates, B frees: small blocks (the size classes) and a large one (pages of its own).
    unsigned long long sums = 0;
    for (uint64_t n : {1ull, 24ull, 100ull, 5000ull, 300000ull}) {
        unsigned char* p = okay_sr_a_make(n, 2);
        std::printf("A made %llu: live A %lld B %lld\n", (unsigned long long)n, (long long)(okay_sr_a_live() - start),
                    (long long)(okay_sr_b_live() - start));
        sums += okay_sr_b_take(p, n);
    }
    std::printf("B freed them: sum %llu, live %lld\n", sums, (long long)(okay_sr_a_live() - start));
    // B allocates, A frees; then the freed blocks are reused by the other system.
    sums = 0;
    for (uint64_t n : {8ull, 64ull, 4096ull, 200000ull}) {
        unsigned char* p = okay_sr_b_make(n);
        sums += okay_sr_a_free(p, n);
    }
    unsigned char* again = okay_sr_a_make(64, 1);
    unsigned char* mine = okay_sr_b_make(64);
    std::printf("A freed them: sum %llu, live %lld\n", sums, (long long)(okay_sr_b_live() - start));
    std::printf("reused: %llu %llu\n", (unsigned long long)okay_sr_b_take(again, 64), (unsigned long long)okay_sr_a_free(mine, 64));
    // Through the import: B calls A's MakeBlock and reads A's module variable.
    const uint64_t first = okay_sr_b_roundtrip(10);
    const uint64_t second = okay_sr_b_roundtrip(4);
    std::printf("roundtrip: %llu %llu\n", (unsigned long long)first, (unsigned long long)second);
    std::printf("lists: %lld %lld\n", (long long)okay_sr_a_list(100), (long long)okay_sr_b_list(100));
    std::printf("live at end: %lld %lld\n", (long long)(okay_sr_a_live() - start), (long long)(okay_sr_b_live() - start));
    return 0;
}
