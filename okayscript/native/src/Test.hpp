#pragma once
// `okayscript test [files or folders] [--filter text] [--release]`: runs the tests of OkayScript module files (design
// note 114, the tools table of design note 10). Our own design and code.
//
// A test is a function marked `@test` (okay.test's attribute, okayscript/okay/test.okay) in a module file that imports
// okay.test: no parameters, no result. Its checks are okay.test's (`test.Equal`, `test.True`, `test.Near`).
//
// How it runs, in plain words:
//   - the files named (a folder: every .okay file under it; none: the current folder) that import okay.test are read
//     and their `@test` functions found by the parser (no compiling yet)
//   - each such file is compiled once, for this machine, with a `main` added after its last line that runs the one
//     test named by the program's first argument (so line numbers are the file's own); `--release` builds it as
//     `okayscript build --release` does
//   - the program is started once per test, with its output captured: exit code 0 is a pass; a failed check or a
//     panic ends that process only, and the report gives the message and the line and column in the test file (from
//     the panic's stack trace); the other tests still run
//   - a summary at the end; exit 0 when every test passed (or there were none), 1 when one failed, 2 when a test file
//     has a mistake (the other files still run), 64 usage, 66 a file can't be read, 73 the program can't be written
#include <functional>
#include <string>
#include <vector>

namespace okayscript {
namespace native {

// What the command needs from the compiler's driver (Driver.cpp).
struct TestBuild {
    // Compile `source` (the test file `path`'s text with the runner's `main` added) to an executable for this
    // machine; 0, or the exit code after the driver reported the mistake.
    std::function<int(const std::string& path, const std::string& source, bool release, std::vector<unsigned char>& exe)>
        compile;
    // Write the executable's bytes to `path`, runnable; false when it can't be written.
    std::function<bool(const std::string& path, const std::vector<unsigned char>& exe)> write;
};

int TestCommand(int argc, char** argv, const TestBuild& build);

}  // namespace native
}  // namespace okayscript
