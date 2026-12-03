// arm64_run: runs a linux-arm64 program made by `okayscript build --target linux-arm64` in OkayCodegen's AArch64
// simulator (tools/okaycodegen/tests/arm64_sim.hpp), for the exit test on a machine that is not ARM64.
//   arm64_run <executable>
// What the program writes to file descriptors 1 and 2 goes to this process's standard output and standard error, and
// it ends with the program's exit code. A simulator stop (an undecoded instruction, a bad address, the step limit) is
// reported on standard error as "arm64_run: ..." with exit code 125. The stack is 8 MiB, as Linux gives by default.
// Our own code.
#include "tests/arm64_sim.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: arm64_run <executable>\n");
        return 64;
    }
    std::ifstream in(argv[1], std::ios::binary);
    if (!in) {
        std::fprintf(stderr, "arm64_run: can't read %s\n", argv[1]);
        return 66;
    }
    std::vector<unsigned char> elf((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    arm64sim::Machine m;
    m.stackBytes = 8u << 20;
    // OKAY_ARM64_SEED picks the order in which the program's threads take turns (arm64_sim.hpp); 1 unless set.
    if (const char* seed = std::getenv("OKAY_ARM64_SEED")) m.seed = std::strtoull(seed, nullptr, 10);
    arm64sim::Result r = m.run(elf, 4000000000ULL);
    std::fwrite(r.out1.data(), 1, r.out1.size(), stdout);
    std::fwrite(r.out2.data(), 1, r.out2.size(), stderr);
    // OKAY_ARM64_STEPS=1: the number of instructions run, on standard error (a measure that the machine's load does not
    // change, for before/after comparisons of the code a change makes).
    if (std::getenv("OKAY_ARM64_STEPS"))
        std::fprintf(stderr, "arm64_run: %llu steps\n", static_cast<unsigned long long>(r.steps));
    if (!r.ok) {
        std::fprintf(stderr, "arm64_run: %s (after %llu steps)\n", r.error.c_str(), static_cast<unsigned long long>(r.steps));
        return 125;
    }
    return r.exitCode;
}
