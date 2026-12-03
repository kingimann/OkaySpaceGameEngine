// Comparative test (docs/scripting/okayscript_systems_design.md sections 22 and 32): the same work as
// string_bench.okay with std::string and std::to_string; it must print the same checksums. Built with g++ -O2.
// Our own code.
#include <cstdint>
#include <cstdio>
#include <string>

static std::uint64_t Fnv(const std::string& s) {
    std::uint64_t h = 14695981039346656037ULL;  // dup-allow: the benchmark's C++ twin must do the .okay side's work
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ULL;
    return h;
}
int main() {
    std::string line;
    std::uint64_t total = 0, mix = 0;
    for (std::uint64_t i = 0; i < 200000; ++i) {
        line.clear();
        line += "frame ";
        line += std::to_string(i);
        line += " hp=";
        line += std::to_string(static_cast<long long>(i * 7919 % 2001) - 1000);
        line += " pos=";
        line += std::to_string(i * 31 % 1024);
        line += ',';
        line += std::to_string(i * 17 % 768);
        total += line.size();
        mix ^= Fnv(line) + i;
    }
    std::printf("%llu\n%llu\n", static_cast<unsigned long long>(total), static_cast<unsigned long long>(mix));
    std::string big;
    for (std::uint64_t i = 0; i < 300000; ++i) {
        big += std::to_string(i * 2654435761ULL % 1000000007ULL);
        big += ' ';
    }
    std::printf("%llu\n%llu\n", static_cast<unsigned long long>(big.size()), static_cast<unsigned long long>(Fnv(big)));
    return 0;
}
