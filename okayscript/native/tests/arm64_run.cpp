// arm64_run: runs a linux-arm64 program made by `okayscript build --target linux-arm64` in OkayCodegen's AArch64
// simulator (tools/okaycodegen/tests/arm64_sim.hpp), for the exit test on a machine that is not ARM64.
//   arm64_run [--argv0 NAME] <executable> [arguments...]
// The program gets the arguments (argv[0] is NAME, or the executable's path) and this process's environment, laid out
// on its stack as Linux does. Its system calls for files, folders, clocks and processes are done by this machine's
// Linux kernel on its behalf (tools/okaycodegen/tests/arm64_host.hpp, shared with okay-cc's test_arm64), so files are
// real files and what it writes to 1 and 2 goes straight to our standard output and error; execve of an AArch64 ELF
// starts this program again on it. It ends with the program's exit code (or the signal that ended it). A simulator
// stop (an undecoded instruction, a bad address, the step limit) is reported on standard error as "arm64_run: ..."
// with exit code 125. The stack is 8 MiB, as Linux gives by default.
#include "tests/arm64_host.hpp"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <unistd.h>

extern char** environ;

int main(int argc, char** argv) {
    int at = 1;
    std::string argv0;
    if (argc > 2 && std::strcmp(argv[1], "--argv0") == 0) {
        argv0 = argv[2];
        at = 3;
    }
    if (at >= argc) {
        std::fprintf(stderr, "usage: arm64_run [--argv0 NAME] <executable> [arguments...]\n");
        return 64;
    }
    char resolved[4096];
    ssize_t n = readlink("/proc/self/exe", resolved, sizeof resolved - 1);
    arm64sim::Host host;
    host.self = n > 0 ? std::string(resolved, static_cast<std::size_t>(n)) : std::string(argv[0]);
    std::ifstream in(argv[at], std::ios::binary);
    if (!in) {
        std::fprintf(stderr, "arm64_run: can't read %s\n", argv[at]);
        return 66;
    }
    std::vector<unsigned char> elf((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    arm64sim::Machine m;
    m.stackBytes = 8u << 20;
    // OKAY_ARM64_SEED picks the order in which the program's threads take turns (arm64_sim.hpp); 1 unless set.
    if (const char* seed = std::getenv("OKAY_ARM64_SEED")) m.seed = std::strtoull(seed, nullptr, 10);
    m.args.push_back(argv0.empty() ? argv[at] : argv0);
    for (int i = at + 1; i < argc; ++i) m.args.push_back(argv[i]);
    for (char** e = environ; *e; ++e) m.env.push_back(*e);
    m.hook = arm64sim::hostCalls;
    m.hookContext = &host;
    m.pid = getpid();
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
    arm64sim::exitAs(r);
}
