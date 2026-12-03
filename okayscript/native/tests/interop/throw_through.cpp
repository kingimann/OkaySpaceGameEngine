// A C++ exception thrown by host_step, called from OkayScript frames (throw_through.okay), caught in main: the unwinder
// walks through the OkayScript frames with the object's unwind tables (Windows: .pdata/.xdata and the Microsoft x64
// entry; Linux x86-64 and AArch64: .eh_frame, design note 37), and main's own callee-saved registers (its loop values)
// come back intact. Not in the windows-stand-ins run, whose ELF objects stand in for COFF ones (throw_through.only).
// Our own code.
#include "c_abi.hpp"
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>

extern "C" {
OKAY_C int64_t okay_descend(int64_t depth, int64_t start, double scale, int64_t limit);

OKAY_C int64_t host_step(int64_t a, int64_t b, int64_t c, int64_t d, int64_t e, double f, int64_t limit) {
    if (limit < 0) throw std::runtime_error("thrown at depth sum " + std::to_string(a));
    return a + b + c + d + e + static_cast<int64_t>(f * 10.0) + limit;
}
}

int main() {
    int64_t total = 0;
    double weight = 1.0;
    int caught = 0;
    for (int i = 0; i < 6; ++i) {
        try {
            total += okay_descend(4 + i, 100 * i, 0.25, (i % 2) ? -1 : 7);
            weight *= 1.5;
        } catch (const std::runtime_error& e) {
            ++caught;
            std::printf("caught: %s\n", e.what());
        }
    }
    std::printf("total %lld, weight %.4f, caught %d\n", static_cast<long long>(total), weight, caught);
    return caught == 3 ? 0 : 1;
}
