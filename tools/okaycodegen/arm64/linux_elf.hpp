#pragma once

#include "ir/ir.hpp"
#include "obj/elf.hpp"

#include <string>
#include <vector>

namespace okaycodegen {
namespace arm64 {

// A whole module for AArch64 Linux: a relocatable ELF64 object (EM_AARCH64), or empty with the
// reason in `error`. Calls to other functions and the address and data accesses of globals stay
// R_AARCH64_CALL26, ADR_PREL_PG_HI21, ADD_ABS_LO12_NC, LDST*_ABS_LO12_NC and ABS64 relocations
// for a linker.
std::vector<unsigned char> elfObject(const Module& m, std::string& error);

// A whole module as a static ELF64 executable on its own (no linker): start code that runs the
// __okay_init_* functions, calls main(argc, argv, envp), runs the __okay_fini_* functions and
// exits with main's result (exit, system call 93). Empty with the reason in `error` (no main, a
// name not defined, an instruction with no AArch64 form).
std::vector<unsigned char> elfExecutable(const Module& m, std::string& error);

// The same, with what obj/elf.hpp's ExecutableOptions adds: the trace table global filled in (the frame record at x29
// is { caller's x29, return address }, the same chain a panic walks on x86-64) and, with debugLine, DWARF .debug_line.
std::vector<unsigned char> elfExecutable(const Module& m, std::string& error, const ExecutableOptions& options);

}  // namespace arm64
}  // namespace okaycodegen
