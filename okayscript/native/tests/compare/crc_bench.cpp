// Comparative test (docs/scripting/okayscript_systems_design.md sections 22 and 32): the same work as crc_bench.okay;
// it must print the same checksum. Built with g++ -O2. Our own code.
#include <cstdint>
#include <cstdio>
#include <vector>

int main() {
    std::uint32_t table[256];
    for (std::uint32_t n = 0; n < 256; ++n) {
        std::uint32_t c = n;
        for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;  // dup-allow: the benchmark's C++ twin must do the .okay side's work
        table[n] = c;
    }
    const std::uint64_t size = 1048576;
    std::vector<std::uint8_t> buf;
    std::uint64_t seed = 12345;
    for (std::uint64_t i = 0; i < size; ++i) {
        seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;  // dup-allow: the benchmark's C++ twin must do the .okay side's work
        buf.push_back(static_cast<std::uint8_t>(seed >> 56));
    }
    std::uint32_t all = 0;
    for (std::uint64_t round = 0; round < 40; ++round) {
        buf[round * 977 % size] = static_cast<std::uint8_t>(round & 255);
        std::uint32_t crc = 0xFFFFFFFFu;
        for (std::uint64_t i = 0; i < size; ++i) crc = table[(crc ^ buf[i]) & 255] ^ (crc >> 8);
        crc ^= 0xFFFFFFFFu;
        all ^= crc + static_cast<std::uint32_t>(round);
    }
    std::printf("%u\n", all);
    return 0;
}
