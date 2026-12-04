#include "test_framework.hpp"
#include "okay/Core/ImageWrite.hpp"
#include "okay/Core/Random.hpp"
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
okay::Random g_random(0x5EEDu);  // a fixed seed: the same inputs every run
std::uint64_t Next() { return g_random.NextUInt64(); }
double Seconds(std::chrono::steady_clock::time_point a) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - a).count();
}

using Checksum = std::uint32_t (*)(const std::uint8_t*, std::size_t, std::uint32_t);

// The engine's path (OkayScript when built with it) against the C++ version on 20,000 random buffers (every length up
// to 63, then up to 12 KiB, past Adler-32's 5552-byte run), whole and continued over two pieces, from random running
// values (`fresh` every third: the checksum's own starting value).
void CompareRandom(const char* name, Checksum engine, Checksum cpp, std::uint32_t fresh) {
    int same = 0, cases = 0;
    std::vector<std::uint8_t> buf;
    for (int c = 0; c < 20000; ++c) {
        const std::size_t n = c < 64 ? static_cast<std::size_t>(c) : static_cast<std::size_t>(Next() % 12288);
        buf.resize(n);
        const bool ones = c % 10 == 0;  // all 0xFF: the largest sums
        for (auto& b : buf) b = ones ? 0xFFu : static_cast<std::uint8_t>(Next());
        const std::uint32_t start = (c % 3 == 0) ? fresh : static_cast<std::uint32_t>(Next());
        const std::uint32_t a = engine(buf.data(), n, start);
        const std::uint32_t b = cpp(buf.data(), n, start);
        const std::size_t cut = n ? static_cast<std::size_t>(Next() % (n + 1)) : 0;
        const std::uint32_t p = engine(buf.data() + cut, n - cut, engine(buf.data(), cut, start));
        ++cases;
        if (a == b && p == b) ++same;
    }
    std::printf("  %d of %d buffers give the same %s (whole and in two pieces)\n", same, cases, name);
    CHECK(same == cases);
}

// Both paths over the same 16 MiB, best of 5.
void Time(Checksum engine, Checksum cpp, std::uint32_t fresh) {
    std::vector<std::uint8_t> big(16u << 20);
    for (auto& b : big) b = static_cast<std::uint8_t>(Next());
    double best[2] = {1e9, 1e9};
    std::uint32_t r[2] = {0, 0};
    for (int round = 0; round < 5; ++round)
        for (int k = 0; k < 2; ++k) {
            auto t = std::chrono::steady_clock::now();
            r[k] = (k == 0 ? engine : cpp)(big.data(), big.size(), fresh);
            best[k] = std::min(best[k], Seconds(t));
        }
    std::printf("  engine path %.2f ns/byte, C++ %.2f ns/byte (ratio %.2f; best of 5)\n", best[0] * 1e9 / big.size(),
                best[1] * 1e9 / big.size(), best[0] / best[1]);
    CHECK(r[0] == r[1]);
}

std::uint32_t Crc(const std::uint8_t* p, std::size_t n, std::uint32_t c) { return okay::ImageWrite::Crc32(p, n, c); }
std::uint32_t CrcCpp(const std::uint8_t* p, std::size_t n, std::uint32_t c) { return okay::ImageWrite::Crc32Cpp(p, n, c); }
std::uint32_t Adler(const std::uint8_t* p, std::size_t n, std::uint32_t a) { return okay::ImageWrite::Adler32(p, n, a); }
std::uint32_t AdlerCpp(const std::uint8_t* p, std::size_t n, std::uint32_t a) {
    return okay::ImageWrite::Adler32Cpp(p, n, a);
}
}  // namespace

int main() {
#if defined(OKAY_OKAYSCRIPT_CHECKSUMS)
    std::printf("CHECKSUMS: OkayScript (okayscript/engine/core/checksum.okay)\n");
#else
    std::printf("CHECKSUMS: C++ fallback (this build has no OkayScript systems)\n");
#endif
    const auto* nine = reinterpret_cast<const std::uint8_t*>("123456789");
    RUN_SUITE("CRC-32: OkayScript against C++");
    CompareRandom("CRC-32", Crc, CrcCpp, 0u);
    // "123456789" is 0xCBF43926: the check value of the CRC-32 used by PNG, gzip and ZIP.
    CHECK(okay::ImageWrite::Crc32(nine, 9) == 0xCBF43926u);
    CHECK(okay::ImageWrite::Crc32(nullptr, 0) == 0u);
    RUN_SUITE("CRC-32: time over 16 MiB");
    Time(Crc, CrcCpp, 0u);
    RUN_SUITE("Adler-32: OkayScript against C++");
    CompareRandom("Adler-32", Adler, AdlerCpp, 1u);
    // "Wikipedia" is 0x11E60398 (RFC 1950's two sums worked by hand: 920 and 4582); nothing is 1.
    CHECK(okay::ImageWrite::Adler32(reinterpret_cast<const std::uint8_t*>("Wikipedia"), 9) == 0x11E60398u);
    CHECK(okay::ImageWrite::Adler32(nullptr, 0) == 1u);
    CHECK(okay::ImageWrite::Adler32(nine, 9) == 0x091E01DEu);
    RUN_SUITE("Adler-32: time over 16 MiB");
    Time(Adler, AdlerCpp, 1u);
    TEST_MAIN_RESULT();
}
