// Calls okay_index in and then out of bounds; the second call panics (expected stderr and exit code 70). Our own code.
#include "c_abi.hpp"
#include <cstdint>
#include <cstdio>

extern "C" OKAY_C int32_t okay_index(int32_t i);

int main() {
    std::printf("%d\n", okay_index(2));
    std::fflush(stdout);  // a panic ends the process at once: C's buffered output must be out before
    std::printf("%d\n", okay_index(7));
    std::printf("not reached\n");
    return 0;
}
