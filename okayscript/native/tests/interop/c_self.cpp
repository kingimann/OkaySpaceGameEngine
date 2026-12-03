// Calls c_self.okay's okay_self_calls, which calls its own `export "C"` functions with the C convention (structs,
// HFAs, results through x8 on linux-arm64, stack arguments) and returns the number of the first wrong answer, or 0.
// Only an int crosses to C++, so it runs in every interop mode. Our own code.
#include "c_abi.hpp"
#include <cstdio>

extern "C" OKAY_C int okay_self_calls();

int main() {
    std::printf("self calls: %d\n", okay_self_calls());
    return 0;
}
