#pragma once

#include "arm64/c_edge.hpp"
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

// The same with what obj/elf.hpp's ObjectOptions adds (.note.GNU-stack, .eh_frame), and the AAPCS64 edge stubs of the
// object's C functions (arm64/c_edge.hpp) after the module's code.
std::vector<unsigned char> elfObject(const Module& m, std::string& error, const ObjectOptions& options,
                                     const std::vector<CEdge>& edges);

// A whole module as a static ELF64 executable on its own (no linker): start code that runs the
// __okay_init_* functions, calls main(argc, argv, envp), runs the __okay_fini_* functions and
// exits with main's result (exit, system call 93). Empty with the reason in `error` (no main, a
// name not defined, an instruction with no AArch64 form).
// The trace table global (obj/image.hpp) is filled in (the frame record at x29 is { caller's x29, return address }, the
// same chain a panic walks on x86-64); options.debugLine adds DWARF .debug_line.
std::vector<unsigned char> elfExecutable(const Module& m, std::string& error,
                                         const ExecutableOptions& options = ExecutableOptions());

}  // namespace arm64
}  // namespace okaycodegen
