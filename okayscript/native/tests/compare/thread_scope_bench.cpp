// Comparative test (design note 71): thread_scope_bench.okay in C++17 with std::thread. Same work, same checksums.
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <thread>
#include <vector>

static std::uint64_t Value(std::uint64_t i) {
    std::uint64_t x = (i ^ 0x9E3779B97F4A7C15ull) * 0xD1B54A32D192ED03ull;
    return x ^ (x >> 29);
}

static std::uint64_t Sum(std::uint64_t seed, std::uint64_t first, std::uint64_t end) {
    std::uint64_t s = 0;
    for (std::uint64_t i = first; i < end; ++i) s += Value(seed + i) & 0xFFFFF;
    return s;
}

int main() {
    const std::uint64_t seed = 12345, per = 20000;
    std::uint64_t total = 0;
    std::atomic<std::uint64_t> shared{0};
    for (std::uint64_t round = 0; round < 3000; ++round) {
        std::uint64_t parts[4];
        std::vector<std::thread> ts;
        for (std::uint64_t p = 0; p < 3; ++p)
            ts.emplace_back([&, p] { parts[p] = Sum(seed + round, p * per, (p + 1) * per); });
        parts[3] = Sum(seed + round, 3 * per, 4 * per);
        for (std::thread& t : ts) t.join();
        for (std::uint64_t v : parts) total += v;
        std::thread a([&] { shared.fetch_add(Sum(seed + round, 0, per), std::memory_order_relaxed); });
        std::thread b([&] { shared.fetch_add(Sum(seed + round, per, 2 * per), std::memory_order_relaxed); });
        shared.fetch_add(Sum(seed + round, 2 * per, 3 * per), std::memory_order_relaxed);
        a.join();
        b.join();
    }
    std::printf("%llu\n%llu\n", (unsigned long long)total, (unsigned long long)shared.load());
}
