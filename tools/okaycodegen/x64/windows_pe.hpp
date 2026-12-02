#pragma once

#include "ir/ir.hpp"

#include <cstdint>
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

// A program whose own functions follow System V inside (PeOptions::systemVInside): a front end that lowers for System V
// (OkayScript's native compiler) gets a Windows program without the Microsoft x64 cases select.cpp does not do yet (an
// integer and a float argument in one call). Only the calls into Windows cross conventions, through one small adapter per
// imported function: `__okay_win_<Name>` takes System V arguments (rdi, rsi, rdx, rcx, r8, r9), puts them where the
// Microsoft x64 convention wants them (rcx, rdx, r8, r9, then the stack above 32 bytes of shadow space) and calls Name.
// That is safe both ways: Windows keeps every register System V asks a callee to keep (and rsi, rdi, xmm6-xmm15 too).
// The start code `_start` sets rbp to 0 (the end of the frame chain a stack trace walks), runs the __okay_init_*
// functions, calls main(), runs the __okay_fini_* functions and gives main's result to __okay_win_ExitProcess (so
// ExitProcess must be in `imports`). The trace table global (obj/image.hpp) is filled in as on Linux. Nothing else is
// added: the module's own functions do all their work through the adapters.
struct PeOptions {
    bool systemVInside = false;
    std::vector<std::string> imports;  // kernel32.dll function names, each with an adapter (systemVInside only)
    std::uint64_t stackReserve = 0;    // bytes of address space for the stack; 0 is the linker's default (1 MiB)
};
std::vector<unsigned char> peExecutable(const Module& m, std::string& error, const PeOptions& options);

// A test of that path on Linux: the same code, adapters, start code and trace table as peExecutable with systemVInside
// makes, written as a static Linux ELF executable in which each import is a stand-in that checks the Microsoft x64
// convention (stack alignment, shadow space, the stack argument) and does its job with a Linux system call (x64/
// windows_pe.cpp, standIn). Only the PE file and kernel32 itself are left out. Stand-ins exist for GetStdHandle,
// WriteFile, ReadFile, GetLastError, GetCurrentProcessId and ExitProcess; another import is refused.
std::vector<unsigned char> standInElf(const Module& m, std::string& error, const PeOptions& options);

// The prefix of the adapters' names.
extern const char* const kWin64AdapterPrefix;

}  // namespace x64
}  // namespace okaycodegen
