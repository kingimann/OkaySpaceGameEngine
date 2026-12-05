// Comparative test (round E3, design note 67): the same work as derive_bench.okay with a hand-written operator==,
// std::hash specialization and operator<, std::unordered_map and std::sort; it must print the same checksums. Built
// with g++ -O2. Our own code.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <unordered_map>
#include <vector>

struct Key {
    int a;
    int b;
    long c;
    bool operator==(const Key& o) const { return a == o.a && b == o.b && c == o.c; }
    bool operator<(const Key& o) const {
        if (a != o.a) return a < o.a;
        if (b != o.b) return b < o.b;
        return c < o.c;
    }
};
struct KeyHash {
    std::size_t operator()(const Key& k) const {
        std::size_t h = std::hash<int>()(k.a);
        h = h * 31 + std::hash<int>()(k.b);
        return h * 31 + std::hash<long>()(k.c);
    }
};

// The same sequence as the .okay side.
static std::uint64_t Step(std::uint64_t x) {
    return x * 6364136223846793005ULL + 1442695040888963407ULL;  // dup-allow: must match the .okay side
}

int main() {
    const std::uint64_t n = 400000;
    std::unordered_map<Key, long, KeyHash> m;
    std::vector<Key> keys;
    std::uint64_t seed = 1;
    for (std::uint64_t i = 0; i < n; ++i) {
        seed = Step(seed);
        Key k{static_cast<int>((seed >> 33) % 1000), static_cast<int>((seed >> 43) % 500), static_cast<long>((seed >> 53) % 50)};
        keys.push_back(k);
        m[k] = static_cast<long>(i);
    }
    std::printf("%zu\n", m.size());
    std::uint64_t found = 0;
    for (int round = 0; round < 4; ++round) {
        for (const Key& key : keys) {
            Key k = key;
            k.c = k.c + round;
            auto it = m.find(k);
            if (it != m.end()) found += static_cast<std::uint64_t>(it->second);
        }
    }
    std::printf("%lld\n", static_cast<long long>(found));
    std::sort(keys.begin(), keys.end());
    std::uint64_t check = 0;
    for (const Key& k : keys)
        check = check * 31 + static_cast<std::uint64_t>(k.a) * 1000003 + static_cast<std::uint64_t>(k.b) * 1009 +
                static_cast<std::uint64_t>(k.c);
    std::printf("%lld\n", static_cast<long long>(check));
    return 0;
}
