// Calls an OkayScript function that builds, reads and drops a tree of class objects (interop/classes.okay). Our own code.
#include "c_abi.hpp"
#include <cstdint>
#include <cstdio>

extern "C" OKAY_C int64_t okay_tree(int64_t);

int main() {
    std::printf("%lld\n", (long long)okay_tree(100));
    std::printf("%lld\n", (long long)okay_tree(3));
    return 0;
}
