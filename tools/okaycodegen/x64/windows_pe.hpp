#pragma once

#include "ir/ir.hpp"
#include "obj/coff.hpp"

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
    // The DLL of an import that is not from kernel32.dll (for example "ws2_32.dll" for Winsock's functions); every
    // import not listed here is kernel32.dll's. The adapters are the same whatever the DLL.
    std::map<std::string, std::string> importDlls;
    // Debug information for Microsoft's debuggers (obj/pdb.hpp), with the overload below that returns the PDB: the
    // .exe's debug directory names `pdbPath` (where the PDB will be; a debugger looks there, then beside the .exe) and
    // the PDB holds the functions, line rows, variables and types. `pdbSourceDir`: put in front of the module's
    // relative source paths (Module::files) in the PDB, so a debugger finds the files; empty leaves them as they are.
    std::string pdbPath;
    std::string pdbSourceDir;
};
std::vector<unsigned char> peExecutable(const Module& m, std::string& error, const PeOptions& options);
// The same, and with options.pdbPath set (systemVInside only) the PDB in `pdb`. Empty, with the reason, as above.
std::vector<unsigned char> peExecutable(const Module& m, std::string& error, const PeOptions& options,
                                        std::vector<unsigned char>& pdb);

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

// An object for a C or C++ program linked by a Windows linker (MinGW's ld or link.exe) whose code is System V inside, as
// in a systemVInside .exe (OkayScript's `--target windows-x64 --emit obj`, design note section 33). A relocatable COFF
// object (AMD64) with:
//  - the module's functions as System V code (Target::SysVOnWindows);
//  - `imports`: kernel32.dll functions, each with its adapter `__okay_win_<Name>` as in peExecutable, but calling
//    through `__imp_<Name>` (call [rip + __imp_Name]), the pointer an import library for kernel32.dll defines;
//  - `exports`: for each, a global function `name` with the Microsoft x64 convention that keeps rsi, rdi and xmm6-xmm15
//    for its caller, copies the caller's stack argument slots 4 to `slots` - 1 down and calls the local function `body`
//    (System V code that reads its arguments where the Microsoft x64 convention puts them: rcx, rdx, r8, r9, xmm0-xmm3
//    and the stack slots above the shadow space) with the registers as they came; the result comes back as it is;
//  - the unwind tables .pdata and .xdata for every function, adapter and entry (unwindTables, x64/windows_coff.hpp).
// Empty, with the reason in `error`, when a function cannot be selected or a label is missing.
struct WindowsObjectOptions {
    std::vector<std::string> imports;
    std::map<std::string, int> importArgs;  // as PeOptions::importArgs
    struct Export {
        std::string name;  // the C name
        std::string body;  // the System V function that does the work
        int slots = 4;     // the caller's argument slots (8 bytes each, at least the 4 of the shadow space)
    };
    std::vector<Export> exports;
};
std::vector<unsigned char> coffObject(const Module& m, std::string& error, const WindowsObjectOptions& options);

// The same code as that object, for a test on Linux: written as an ELF relocatable object (with .note.GNU-stack), each
// import that has a built-in stand-in (standInElf) gets it, and `__imp_<Name>` is a local pointer to it; an import with
// no stand-in is left out (a call of it fails to link). A C or C++ test compiled with g++ for Linux reaches the
// exports with __attribute__((ms_abi)) and is called back the same way. No unwind tables (an ELF object).
std::vector<unsigned char> standInObject(const Module& m, std::string& error, const WindowsObjectOptions& options);

// The Windows x64 unwind tables of the code in `im` (Microsoft Learn, "x64 exception handling": RUNTIME_FUNCTION,
// UNWIND_INFO, UNWIND_CODE), from Image::frames, so the system unwinder (a C++ exception thrown through the code, a
// debugger, a stack walk) can step from any return address in it to its caller. The UNWIND_INFO records are encoded by
// okay-ms's encoder (okayms/unwind.hpp: one encoder for both). No frame register is named: every frame here keeps one
// stack pointer between its prologue and its epilogue, except around a call with stack arguments. So each function is
// one or more stretches of code, each with its record:
//  - the first stretch, from the start, has the prologue's codes (pushes, allocation, register saves) at their offsets;
//  - a stretch where a call's stack arguments are pushed (Image::FrameAdjust) is described as the frame is there: that
//    much more allocated, every save that much further up;
//  - every other stretch has the prologue's codes with a prologue size of 0 (it is not a prologue, so all codes apply).
// A prologue over 255 bytes (a frame of many pages, touched one at a time) gets a prologue size of 0 and every code at
// offset 0: still exact from any return address, which is where a C++ exception or a debugger's stack walk meets it.
// False, with the reason in `error`, for a frame these codes cannot describe.
bool unwindTables(const Image& im, CoffUnwind& out, std::string& error);

// The prefix of the adapters' names.
extern const char* const kWin64AdapterPrefix;
// The prefix of an import's pointer in the import address table (`__imp_`), and of an export's body
// (`__okay_cbody.`, the System V function a Microsoft x64 entry calls).
extern const char* const kImportPointerPrefix;
extern const char* const kExportBodyPrefix;
// The prefix of a front end's own stand-ins (`__okay_standin_`), and the start hook (`__okay_standin_start`).
extern const char* const kStandInPrefix;
extern const char* const kStandInStart;

}  // namespace x64
}  // namespace okaycodegen
