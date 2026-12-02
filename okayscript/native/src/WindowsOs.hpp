#pragma once
// The operating system layer of a windows-x64 program (design note 20): the functions the compiler calls where the
// standard library makes a Linux system call (Target.hpp, OsCall::windows), written in OkayCodegen IR, and the kernel32
// functions they import. They are System V code like the rest of the program; OkayCodegen's adapters cross into the
// Microsoft x64 convention for each kernel32 call (x64/windows_pe.hpp, PeOptions::systemVInside). Our own code.
#include "ir/ir.hpp"

#include <string>
#include <vector>

namespace okayscript {
namespace native {

// __okay_os_write, __okay_os_read, __okay_os_writev, __okay_os_exit, __okay_os_getpid.
std::vector<okaycodegen::Function> WindowsOsFunctions();
// The kernel32.dll functions they call (each gets an adapter).
const std::vector<std::string>& WindowsImports();

}  // namespace native
}  // namespace okayscript
