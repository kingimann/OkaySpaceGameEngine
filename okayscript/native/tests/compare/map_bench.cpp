// Comparative test (docs/scripting/okayscript_systems_design.md section 22): the same work as map_bench.okay with
// std::unordered_map; it must print the same checksums. Built with g++ -O2. Our own code.
#include <cstdint>
#include <cstdio>
#include <unordered_map>

// The same sequence as the .okay side, which cannot call okay::Random.
static std::uint64_t Step(std::uint64_t x) {
    return x * 6364136223846793005ULL + 1442695040888963407ULL;  // dup-allow: must match the .okay side
}

int main() {
    const std::uint64_t n = 1000000;
    std::unordered_map<std::uint64_t, std::uint64_t> m;
    std::uint64_t seed = 1;
    for (std::uint64_t i = 0; i < n; ++i) {
        seed = Step(seed);
        m[seed >> 20] = i;
    }
    std::printf("%zu\n", m.size());
    std::uint64_t sum = 0, found = 0;
    seed = 1;
    for (std::uint64_t i = 0; i < n; ++i) {
        seed = Step(seed);
        auto it = m.find(seed >> 20);
        if (it != m.end()) {
            ++found;
            sum += it->second;
        }
    }
    std::printf("%llu\n%llu\n", (unsigned long long)found, (unsigned long long)sum);
    std::uint64_t misses = 0, other = 7;
    for (std::uint64_t i = 0; i < n; ++i) {
        other = Step(other);
        if (m.find((other >> 20) | 17592186044416ULL) == m.end()) ++misses;
    }
    std::printf("%llu\n", (unsigned long long)misses);
    seed = 1;
    std::uint64_t removed = 0;
    for (std::uint64_t i = 0; i < n; ++i) {
        seed = Step(seed);
        if (i % 2 == 0 && m.erase(seed >> 20)) ++removed;
    }
    std::printf("%llu\n%zu\n", (unsigned long long)removed, m.size());
    sum = 0;
    seed = 1;
    for (std::uint64_t i = 0; i < n; ++i) {
        seed = Step(seed);
        auto it = m.find(seed >> 20);
        if (it != m.end()) sum += it->second;
    }
    std::printf("%llu\n", (unsigned long long)sum);
    return 0;
}
