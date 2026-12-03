// Comparative test (docs/scripting/okayscript_systems_design.md sections 22 and 32): the same work as
// lexer_bench.okay; it must print the same checksums. Built with g++ -O2. Our own code.
#include <cstdint>
#include <cstdio>
#include <vector>

static bool IsIdStart(std::uint8_t c) { return (c >= 97 && c <= 122) || (c >= 65 && c <= 90) || c == 95; }
static bool IsDigit(std::uint8_t c) { return c >= 48 && c <= 57; }
int main() {
    std::vector<std::uint8_t> src;
    std::uint64_t seed = 99;
    while (src.size() < 2000000) {
        seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;  // dup-allow: the benchmark's C++ twin must do the .okay side's work
        std::uint64_t r = seed >> 33, kind = r % 8;
        if (kind < 3) {
            std::uint64_t len = 1 + r / 8 % 9;
            for (std::uint64_t i = 0; i < len; ++i) src.push_back(static_cast<std::uint8_t>(97 + (r >> (i % 20)) % 26));
        } else if (kind == 3) {
            std::uint64_t v = r % 100000;
            while (true) {
                src.push_back(static_cast<std::uint8_t>(48 + v % 10));
                v /= 10;
                if (v == 0) break;
            }
        } else if (kind == 4) {
            src.push_back(34);
            for (std::uint64_t i = 0; i < r % 12; ++i) src.push_back(static_cast<std::uint8_t>(32 + ((r >> i) % 2) * 65));
            src.push_back(34);
        } else if (kind == 5) {
            for (std::uint8_t b : {47, 47, 32, 120, 10}) src.push_back(b);
        } else if (kind == 6) {
            std::uint64_t o = r % 6;
            if (o == 0) { src.push_back(61); src.push_back(61); }
            else if (o == 1) src.push_back(43);
            else if (o == 2) { src.push_back(60); src.push_back(61); }
            else if (o == 3) src.push_back(40);
            else if (o == 4) src.push_back(41);
            else src.push_back(59);
        }
        src.push_back(32);
        if (r % 13 == 0) src.push_back(10);
    }
    const std::uint64_t n = src.size();
    std::uint64_t ids = 0, nums = 0, strs = 0, ops = 0, lines = 1, idHash = 0;
    for (int rep = 0; rep < 10; ++rep) {
        std::uint64_t i = 0;
        while (i < n) {
            std::uint8_t c = src[i];
            if (c == 32) {
                ++i;
            } else if (c == 10) {
                ++lines;
                ++i;
            } else if (IsIdStart(c)) {
                std::uint64_t h = 5381;
                while (i < n && (IsIdStart(src[i]) || IsDigit(src[i]))) {
                    h = h * 33 + src[i];
                    ++i;
                }
                idHash = idHash * 3 + h;
                ++ids;
            } else if (IsDigit(c)) {
                while (i < n && IsDigit(src[i])) ++i;
                ++nums;
            } else if (c == 34) {
                ++i;
                while (i < n && src[i] != 34) ++i;
                ++i;
                ++strs;
            } else if (c == 47 && i + 1 < n && src[i + 1] == 47) {
                while (i < n && src[i] != 10) ++i;
            } else {
                if (i + 1 < n && src[i + 1] == 61) i += 2;
                else ++i;
                ++ops;
            }
        }
    }
    std::printf("%llu\n%llu\n%llu\n%llu\n%llu\n%llu\n%llu\n", (unsigned long long)n, (unsigned long long)ids,
                (unsigned long long)nums, (unsigned long long)strs, (unsigned long long)ops, (unsigned long long)lines,
                (unsigned long long)idHash);
    return 0;
}
