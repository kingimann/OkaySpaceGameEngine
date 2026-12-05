// Comparative test (round E6, design note 70): the same work as query_bench.okay with loops written by hand; it must
// print the same checksums. Built with g++ -O2. Our own code.
#include <cstdint>
#include <cstdio>
#include <unordered_map>
#include <vector>

template <class T, class F>
static std::uint64_t CountWhere(const std::vector<T>& items, F keep) {
    std::uint64_t n = 0;
    for (const T& x : items)
        if (keep(x)) ++n;
    return n;
}

int main() {
    const std::uint64_t n = 10000000;
    std::vector<std::int64_t> xs;
    xs.reserve(n);
    for (std::uint64_t i = 0; i < n; ++i) xs.push_back(static_cast<std::int64_t>((i * 7919) % 1000000));
    std::uint64_t check = 0;
    for (std::int64_t round = 0; round < 5; ++round) {
        const std::int64_t limit = 500000 + round;
        std::int64_t t = 0;
        for (std::int64_t x : xs)
            if (x > limit) t += x;
        check += static_cast<std::uint64_t>(t);
        std::uint64_t c = 0;
        for (std::int64_t x : xs)
            if (x % 3 == round % 3) ++c;
        check += c;
        std::int64_t t2 = 0;
        for (std::int64_t x : xs) {
            std::int64_t y = x * 3 + round;
            if (y % 7 == 0) t2 += y;
        }
        check += static_cast<std::uint64_t>(t2);
        bool any = false;
        for (std::int64_t x : xs)
            if (x == 999999 - round) {
                any = true;
                break;
            }
        if (any) check += 1;
        check += CountWhere(xs, [&](std::int64_t x) { return x < limit / 2; });
    }
    std::printf("%lld\n", static_cast<long long>(check));
    std::unordered_map<std::int64_t, std::vector<std::int64_t>> groups;
    for (std::uint64_t i = 0; i < 1000000; ++i) groups[xs[i] % 16].push_back(xs[i]);
    std::int64_t five = 0;
    for (std::int64_t x : groups[5]) five += x;
    std::printf("%zu\n%zu\n%lld\n", groups.size(), groups[3].size(), static_cast<long long>(five));
    return 0;
}
