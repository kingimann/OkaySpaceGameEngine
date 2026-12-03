// Comparative test (docs/scripting/okayscript_systems_design.md section 22): the same work as list_bench.okay with
// std::vector and std::sort; it must print the same checksums. Built with g++ -O2. Our own code.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <vector>

// The same sequence as the .okay side, which cannot call okay::Random.
static std::uint64_t Step(std::uint64_t x) {
    return x * 6364136223846793005ULL + 1442695040888963407ULL;  // dup-allow: must match the .okay side
}

int main() {
    const std::uint64_t n = 1000000;
    std::vector<std::int64_t> l;
    std::uint64_t seed = 3;
    for (std::uint64_t i = 0; i < n; ++i) {
        seed = Step(seed);
        l.push_back(static_cast<std::int64_t>(seed >> 24) - 549755813888LL);
    }
    std::uint64_t total = 0;
    for (std::uint64_t i = 0; i < n; ++i) total += static_cast<std::uint64_t>(l[i]);
    std::printf("%lld\n", static_cast<long long>(total));
    std::sort(l.begin(), l.end());
    std::uint64_t weighted = 0;
    for (std::uint64_t i = 0; i < n; ++i) weighted += static_cast<std::uint64_t>(l[i]) * (i + 1);
    std::printf("%lld\n%lld\n%llu\n", static_cast<long long>(l[0]), static_cast<long long>(l[n - 1]),
                static_cast<unsigned long long>(weighted));
    return 0;
}
