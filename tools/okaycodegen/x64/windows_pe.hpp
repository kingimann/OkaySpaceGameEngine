#pragma once

#include "ir/ir.hpp"

#include <cstdint>
#include <map>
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
    // How many arguments an import takes, for those that take more than 6 (CreateFileW 7, CreateProcessW 10): System V
    // passes the 7th and later on the stack above the return address, the adapter copies them to the Microsoft x64
    // places (above the shadow space and the 5th and 6th). Imports not listed take at most 6.
    std::map<std::string, int> importArgs;
    std::uint64_t stackReserve = 0;    // bytes of address space for the stack; 0 is the linker's default (1 MiB)
};
std::vector<unsigned char> peExecutable(const Module& m, std::string& error, const PeOptions& options);

// A test of that path on Linux: the same code, adapters, start code and trace table as peExecutable with systemVInside
// makes, written as a static Linux ELF executable in which each import is a stand-in that checks the Microsoft x64
// convention (stack alignment, shadow space, the stack argument) and does its job with a Linux system call (x64/
// windows_pe.cpp, standIn). Only the PE file and kernel32 itself are left out. Stand-ins exist for GetStdHandle,
// WriteFile, ReadFile, GetLastError, GetCurrentProcessId, ExitProcess, VirtualAlloc and VirtualFree. A front end can
// bring its own: when the module defines `__okay_standin_<Name>` (System V, one argument: the address of the Microsoft
// x64 argument slots, 8 bytes each, the four register ones copied into the shadow space first), the stand-in for Name
// checks the convention as the others do and calls it, keeping rsi and rdi; it wins over a built-in one. When the
// module defines `__okay_standin_start`, the start code calls it first with the stack pointer Linux started the
// program with (argc, argv, the environment). Another import is refused.
std::vector<unsigned char> standInElf(const Module& m, std::string& error, const PeOptions& options);

// The prefix of the adapters' names.
extern const char* const kWin64AdapterPrefix;
// The prefix of a front end's own stand-ins (`__okay_standin_`), and the start hook (`__okay_standin_start`).
extern const char* const kStandInPrefix;
extern const char* const kStandInStart;

}  // namespace x64
}  // namespace okaycodegen
