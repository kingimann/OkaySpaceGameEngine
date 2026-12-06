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

// __okay_os_write, __okay_os_read, __okay_os_writev, __okay_os_exit, __okay_os_getpid, __okay_os_mmap,
// __okay_os_munmap; with `threads` (a program with threads or threadlocal variables, design note 30) also
// __okay_os_futex, __okay_os_yield, __okay_os_mprotect, __okay_os_tp_get, __okay_os_tp_set, __okay_os_thread_start
// and __okay_os_thread_exit.
std::vector<okaycodegen::Function> WindowsOsFunctions(bool threads = false);
// Their data (with `threads`: the futex buckets and the TLS slot).
std::vector<okaycodegen::Global> WindowsOsGlobals(bool threads);
// The kernel32.dll functions they call (each gets an adapter).
const std::vector<std::string>& WindowsImports(bool threads = false);
// The DLL a standard library `extern "C"` function of a windows-x64 program comes from: "ws2_32.dll" for the Winsock
// functions okay.net's Windows layer declares (stage 14), "kernel32.dll" for every other.
const char* WindowsImportDll(const std::string& name);

}  // namespace native
}  // namespace okayscript
