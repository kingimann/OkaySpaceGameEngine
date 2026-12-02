#pragma once

#include "ir/ir.hpp"

#include <string>
#include <vector>

namespace okaycodegen {
namespace x64 {

// A whole module for x86-64 Linux: a relocatable ELF64 object, or empty with the reason in
// `error` (undefined names stay relocations for the linker, link/link.hpp).
std::vector<unsigned char> elfObject(const Module& m, std::string& error);

// What an object carries beyond its code (additive: elfObject(m, error) is the same as options all off).
//  - noteGnuStack: an empty .note.GNU-stack section, so the GNU linkers keep the stack of the program it is linked into
//    not executable (obj/image.hpp, Image::noteGnuStack). For objects that g++/ld link into a C or C++ program.
struct ObjectOptions {
    bool noteGnuStack = false;
};
std::vector<unsigned char> elfObject(const Module& m, std::string& error, const ObjectOptions& options);

// A whole module as a static ELF64 executable on its own (no linker): start code that runs the
// __okay_init_* functions, calls main(argc, argv, envp), runs the __okay_fini_* functions and
// exits with main's result. Empty with the reason in `error` (no main, a name not defined).
std::vector<unsigned char> elfExecutable(const Module& m, std::string& error);

// What an executable carries beyond its code (additive: elfExecutable(m, error) is the same as options all off).
//  - A module global named "__okay_trace" (read-only data, 8-byte aligned, with an 8-byte relocation at offset 0 to the
//    symbol "_start") is filled in with the trace table: the function ranges, the source rows (Inst::pos) and the file
//    names, as image offsets, so a program can find the function and the line of a return address while it runs (a stack
//    trace). The layout is kTraceMagic's and is described in docs/scripting/okayscript_systems_design.md section 17.
//  - debugLine: a DWARF 5 .debug_line section with the same rows, for outside debuggers (obj/elf.hpp writeDebugLine).
struct ExecutableOptions {
    bool debugLine = false;
};
std::vector<unsigned char> elfExecutable(const Module& m, std::string& error, const ExecutableOptions& options);

// The trace table global's name, and the 4 bytes "OKTR" at offset 8 of it.
extern const char* const kTraceGlobal;

}  // namespace x64
}  // namespace okaycodegen
