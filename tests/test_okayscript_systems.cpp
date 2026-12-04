#include "test_framework.hpp"
#include "okay/Core/ImageWrite.hpp"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <vector>

// Engine systems compiled from OkayScript (cmake/OkayScriptSystems.cmake, docs/status/okayscript_migration.md),
// checked inside the engine build against their C++ versions, which stay as the fallback: the same results on random
// inputs, and the time of each. In a build without OkayScript systems both paths are the C++ one and the test still
// checks that. Our own code.
namespace {
std::uint64_t g_seed = 0x9E3779B97F4A7C15ull;
std::uint64_t Next() {  // SplitMix64 (a published mixing function), our own code
    std::uint64_t z = (g_seed += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}
double Seconds(std::chrono::steady_clock::time_point a) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - a).count();
}
}  // namespace

int main() {
#if defined(OKAY_OKAYSCRIPT_CHECKSUMS)
    std::printf("CHECKSUMS: OkayScript (okayscript/engine/core/checksum.okay)\n");
#else
    std::printf("CHECKSUMS: C++ fallback (this build has no OkayScript systems)\n");
#endif
    RUN_SUITE("CRC-32: OkayScript against C++");
    {
        int same = 0, cases = 0;
        std::vector<std::uint8_t> buf;
        for (int c = 0; c < 20000; ++c) {
            const std::size_t n = c < 64 ? static_cast<std::size_t>(c) : static_cast<std::size_t>(Next() % 4096);
            buf.resize(n);
            for (auto& b : buf) b = static_cast<std::uint8_t>(Next());
            const std::uint32_t start = (c % 3 == 0) ? 0u : static_cast<std::uint32_t>(Next());
            const std::uint32_t a = okay::ImageWrite::Crc32(buf.data(), n, start);
            const std::uint32_t b = okay::ImageWrite::Crc32Cpp(buf.data(), n, start);
            // Continued over two pieces gives the same as the whole.
            const std::size_t cut = n ? static_cast<std::size_t>(Next() % (n + 1)) : 0;
            const std::uint32_t p = okay::ImageWrite::Crc32(buf.data() + cut, n - cut,
                                                            okay::ImageWrite::Crc32(buf.data(), cut, start));
            ++cases;
            if (a == b && p == b) ++same;
        }
        std::printf("  %d of %d buffers give the same CRC-32 (whole and in two pieces)\n", same, cases);
        CHECK(same == cases);
        // Known values: "123456789" is 0xCBF43926 (the check value of the CRC-32 used by PNG, gzip and ZIP).
        const char* nine = "123456789";
        CHECK(okay::ImageWrite::Crc32(reinterpret_cast<const std::uint8_t*>(nine), 9) == 0xCBF43926u);
        CHECK(okay::ImageWrite::Crc32(nullptr, 0) == 0u);
    }
    RUN_SUITE("CRC-32: time over 16 MiB");
    {
        std::vector<std::uint8_t> big(16u << 20);
        for (auto& b : big) b = static_cast<std::uint8_t>(Next());
        double best[2] = {1e9, 1e9};
        std::uint32_t r[2] = {0, 0};
        for (int round = 0; round < 5; ++round) {
            auto t = std::chrono::steady_clock::now();
            r[0] = okay::ImageWrite::Crc32(big.data(), big.size());
            best[0] = std::min(best[0], Seconds(t));
            t = std::chrono::steady_clock::now();
            r[1] = okay::ImageWrite::Crc32Cpp(big.data(), big.size());
            best[1] = std::min(best[1], Seconds(t));
        }
        std::printf("  engine path %.2f ns/byte, C++ %.2f ns/byte (ratio %.2f; best of 5)\n",
                    best[0] * 1e9 / big.size(), best[1] * 1e9 / big.size(), best[0] / best[1]);
        CHECK(r[0] == r[1]);
    }
    TEST_MAIN_RESULT();
}
