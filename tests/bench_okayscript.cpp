// OkayScript hot loops through the engine's OkayScriptVM (the code every game script runs on).
//   bench_okayscript [--count] arith|calls|deep|list|text
// Each case is one Load (the loop runs in the script's top level). With --count it reads the CPU's counter of retired
// user-space instructions (perf_event_open, instruction_counter.hpp, shared with count_insns) around that Load call
// only, so the count is the script alone, and prints "bench_okayscript: N instructions" on standard error. Without a
// hardware counter it prints "bench_okayscript: no hardware counter (<reason>)" and ends with 125.
// tests/okayscript_bench.cmake runs every case with --count and compares with tests/okayscript_bench_baseline.txt
// (the okayscript_bench test).
#include <Okay.hpp>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "instruction_counter.hpp"

int main(int argc, char** argv) {
    bool count = false;
    int arg = 1;
    if (arg < argc && !std::strcmp(argv[arg], "--count")) {
        count = true;
        ++arg;
    }
    const char* which = arg < argc ? argv[arg] : "calls";
    std::string src;
    if (!std::strcmp(which, "arith")) {
        src = "var s = 0\nfor (var i = 0; i < 100000; i++) { s = s + i * 2 - 1; }\n";
    } else if (!std::strcmp(which, "calls")) {
        src = "function f(a) { return a + 1; }\nvar s = 0\nfor (var i = 0; i < 50000; i++) { s = f(s); }\n";
    } else if (!std::strcmp(which, "deep")) {
        // A global read from 50 calls deep: every read searches the whole scope stack.
        src = "var g = 1\nvar s = 0\nfunction d(n) {\n  if (n > 0) return d(n - 1);\n"
              "  for (var i = 0; i < 20000; i++) s = s + g;\n  return s;\n}\nd(50)\n";
    } else if (!std::strcmp(which, "list")) {
        // List work: append, index reads and writes, then a foreach over the list.
        src = "var xs = []\nfor (var i = 0; i < 20000; i++) { xs.Add(i); }\n"
              "for (var i = 0; i < 20000; i++) { xs[i] = xs[i] * 2; }\n"
              "var s = 0\nforeach (var x in xs) { s = s + x; }\n";
    } else if (!std::strcmp(which, "text")) {
        // Building a string piece by piece, numbers mixed in.
        src = "var t = \"\"\nfor (var i = 0; i < 20000; i++) { t = t + \"a\" + (i % 10); }\nvar s = t.Length\n";
    } else {
        std::fprintf(stderr, "usage: bench_okayscript [--count] arith|calls|deep|list|text\n");
        return 2;
    }
    auto vm = okay::CreateScriptVM("okayscript");
    if (!vm) { std::fprintf(stderr, "no okayscript VM\n"); return 1; }
    int fd = -1;
    if (count) {
        fd = insncount::OpenInstructionCounter(0, false);
        if (fd < 0) {
            std::fprintf(stderr, "bench_okayscript: no hardware counter (%s)\n", std::strerror(errno));
            return 125;
        }
        if (!insncount::Start(fd)) {
            std::fprintf(stderr, "bench_okayscript: no hardware counter (it could not be started)\n");
            return 125;
        }
    }
    std::string err;
    const bool loaded = vm->Load(src, &err);
    if (count) {
        insncount::Stop(fd);
        std::uint64_t n = 0;
        const bool read = insncount::Read(fd, n);
        insncount::Close(fd);
        if (!read || n == 0) {  // a counter that never moves is a virtual one with nothing behind it
            std::fprintf(stderr, "bench_okayscript: no hardware counter (the count could not be read)\n");
            return 125;
        }
        std::fprintf(stderr, "bench_okayscript: %llu instructions\n", static_cast<unsigned long long>(n));
    }
    if (!loaded) { std::fprintf(stderr, "load failed: %s\n", err.c_str()); return 1; }
    std::printf("%s: s = %s\n", which, vm->GetGlobal("s").AsString().c_str());
    return 0;
}
