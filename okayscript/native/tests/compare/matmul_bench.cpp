// Comparative test (docs/scripting/okayscript_systems_design.md sections 22 and 32): the same work as
// matmul_bench.okay with std::vector; it must print the same checksum. Built with g++ -O2. Our own code.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

int main() {
    const std::uint64_t n = 160;
    std::vector<double> a, b, c;
    for (std::uint64_t i = 0; i < n * n; ++i) {
        a.push_back(static_cast<double>(i % 17) * 0.25 - 1.5);
        b.push_back(static_cast<double>(i % 13) * 0.5 - 2.0);
        c.push_back(0.0);
    }
    double check = 0.0;
    for (std::uint64_t rep = 0; rep < 30; ++rep) {
        a[rep * 31 % (n * n)] = static_cast<double>(rep);
        for (std::uint64_t i = 0; i < n * n; ++i) c[i] = 0.0;
        for (std::uint64_t i = 0; i < n; ++i)
            for (std::uint64_t k = 0; k < n; ++k) {
                double aik = a[i * n + k];
                for (std::uint64_t j = 0; j < n; ++j) c[i * n + j] = c[i * n + j] + aik * b[k * n + j];
            }
        for (std::uint64_t i = 0; i < n * n; ++i) check = check + c[i] * static_cast<double>(i % 7);
    }
    std::uint64_t u;
    std::memcpy(&u, &check, 8);
    std::printf("%llu\n", static_cast<unsigned long long>(u));
    return 0;
}
