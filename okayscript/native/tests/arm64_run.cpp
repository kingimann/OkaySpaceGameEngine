// arm64_run: runs a linux-arm64 program made by `okayscript build --target linux-arm64` in OkayCodegen's AArch64
// simulator (tools/okaycodegen/tests/arm64_sim.hpp), for the exit test on a machine that is not ARM64.
//   arm64_run <executable>
// What the program writes to file descriptors 1 and 2 goes to this process's standard output and standard error, and
// it ends with the program's exit code. A simulator stop (an undecoded instruction, a bad address, the step limit) is
// reported on standard error as "arm64_run: ..." with exit code 125. The stack is 8 MiB, as Linux gives by default.
// Our own code.
#include "tests/arm64_sim.hpp"

#include <cstdio>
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
    arm64sim::Result r = m.run(elf, 4000000000ULL);
    std::fwrite(r.out1.data(), 1, r.out1.size(), stdout);
    std::fwrite(r.out2.data(), 1, r.out2.size(), stderr);
    if (!r.ok) {
        std::fprintf(stderr, "arm64_run: %s (after %llu steps)\n", r.error.c_str(), static_cast<unsigned long long>(r.steps));
        return 125;
    }
    return r.exitCode;
}
