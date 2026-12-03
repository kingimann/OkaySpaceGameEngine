// Comparative test (design note 30): thread_sum.okay in C++17 with std::thread. Same work, same checksums.
#include <cstdint>
#include <cstdio>
#include <thread>
#include <vector>

static std::uint64_t Value(std::uint64_t i) {
    std::uint64_t x = (i ^ 0x9E3779B97F4A7C15ull) * 0xBF58476D1CE4E5B9ull;
    return x ^ (x >> 31);
}

static void Part(std::uint64_t first, std::uint64_t end, std::vector<std::uint64_t>* out) {
    out->assign(257, 0);
    std::uint64_t sum = 0;
    for (std::uint64_t i = first; i < end; ++i) {
        std::uint64_t v = Value(i);
        sum += v & 0xFFFF;
        (*out)[1 + (v >> 56)] += 1;
    }
    (*out)[0] = sum;
}

int main() {
    const std::uint64_t n = 200000000, parts = 4;
    std::vector<std::vector<std::uint64_t>> results(parts);
    std::vector<std::thread> ts;
    for (std::uint64_t p = 0; p < parts; ++p) ts.emplace_back(Part, n * p / parts, n * (p + 1) / parts, &results[p]);
    std::uint64_t sum = 0, weighted = 0, count = 0;
    for (std::uint64_t p = parts; p-- > 0;) {
        ts[p].join();
        sum += results[p][0];
        for (std::uint64_t b = 0; b < 256; ++b) {
            weighted += b * results[p][1 + b];
            count += results[p][1 + b];
        }
    }
    std::printf("%llu\n%llu\n%llu\n", (unsigned long long)sum, (unsigned long long)weighted, (unsigned long long)count);
}
