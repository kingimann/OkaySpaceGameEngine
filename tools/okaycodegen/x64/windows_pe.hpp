#pragma once

#include "ir/ir.hpp"

#include <string>
#include <vector>

namespace okaycodegen {
namespace x64 {

// A whole module as a Windows x64 console program (a PE32+ .exe): the module's functions (x64/windows_coff.hpp),
// a start function `entry` that calls main() and gives its result to ExitProcess, and, when the module does not
// define them, the runtime functions __okay_write(pointer, length) and __okay_print_i64(value) (the number and a
// newline to standard output, through GetStdHandle and WriteFile). kernel32.dll supplies GetStdHandle, WriteFile
// and ExitProcess; obj/pe.hpp links the file with okay-link's linker. Empty, with the reason in `error`, when
// there is no main, or a Windows x64 case is not done yet, or a name is not defined.
std::vector<unsigned char> peExecutable(const Module& m, std::string& error);

// The two runtime functions peExecutable adds (as IR, so tests can run them with a stand-in for WriteFile).
Module windowsRuntime();

}  // namespace x64
}  // namespace okaycodegen
