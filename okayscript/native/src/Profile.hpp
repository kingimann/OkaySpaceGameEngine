#pragma once
// `okayscript profile <file.okay> [args...]`: a simple sampling profiler (stage 12 of the roadmap). The program is
// compiled as `okayscript run` compiles it and started under ptrace; every millisecond its main thread is stopped with a
// thread-directed SIGSTOP (tgkill), its instruction pointer read (PTRACE_GETREGS) and the thread let go again with the
// signal dropped. When the program ends, the functions and source lines the samples fell in are printed on standard
// error, the most first, found through the program's own trace table (the "OKTR" table the panic routine walks:
// function ranges and address-to-line rows). Written from the Linux man pages ptrace(2), tgkill(2), waitpid(2) and
// fork(2) and our trace table's layout (OkayCodegen obj/image.hpp, withTraceTable). Our own code.
// Linux x86-64 only: elsewhere it says so and exits 64. Only the main thread is sampled (a program's other threads run
// untouched and are not counted).
#include <string>
#include <vector>

namespace okayscript {
namespace native {

// Run `exe` (a linux-x64 executable's bytes) with `args`, sampling it; returns the program's exit code.
int ProfileExecutable(const std::vector<unsigned char>& exe, std::vector<std::string>& args);

}  // namespace native
}  // namespace okayscript
