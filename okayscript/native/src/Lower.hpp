#pragma once
// Lowering: a checked Program (Check.hpp) to OkayCodegen's IR (tools/okaycodegen/ir/ir.hpp), design note 6.2: the
// checker's tree goes straight into the shared three-address IR, as okay-cc's lower.cpp does for C and C++. Our own
// code.
//
// How values are kept (OkayScript's own convention between its functions; C's layout and calls are stage 9):
// - Integers, bool and pointers are one 64-bit virtual register, always sign-extended (signed types) or
//   zero-extended (unsigned, bool, pointers) from their width, so 64-bit compares, divides and shifts give the
//   narrow type's answer; after + - * << the result is cut back to the width (two's complement wrapping).
// - Structs and str live in memory (a Local of the IR) and are handled by their address. A struct argument is the
//   address of a copy the caller made; a struct result is written through a hidden first argument, the address of
//   the caller's result space. str is 16 bytes: the address of the bytes, then the length.
// - A local whose address is taken (`&x`) lives in memory too.
#include "Check.hpp"

#include "arm64/c_edge.hpp"
#include "ir/ir.hpp"
#include "x64/windows_pe.hpp"

#include <string>
#include <vector>

namespace okayscript {
namespace native {

struct MapEntry {
    std::string kind;    // "func" or "data"
    std::string name;    // the symbol
    std::string module;  // the module it came from
};

struct LowerOptions {
    // Debug build: + - * and unary - on integers panic when the result does not fit the type. Release build
    // (`okayscript build --release`): they wrap, as two's complement does. Bounds, division by zero, the most
    // negative value divided by -1 and shifts past the width are checked in both.
    bool overflowChecks = true;
    // The machine the program is for (Target.hpp): it decides what a system call of okay.arch.linux_x64 becomes.
    Target target = Target::LinuxX64;
    // `okayscript build --emit obj` (section 21): an object for a C or C++ program. Only `export "C"` functions are
    // global symbols (everything else is local to the object, so two OkayScript objects link side by side); there is
    // no trace table (a panic shows only the failed check's own position); data that holds addresses is writable, so
    // a position-independent executable needs no relocations in read-only memory.
    bool objectFile = false;
    // The kernel32 stand-ins of --windows-stand-ins (Driver.cpp AddStandIns): an object whose threads are the Windows
    // program's, whose fs is 0 (OkayCodegen's CreateThread stand-in); okay.mem's heap lock tells them apart by gettid.
    bool standIns = false;
};

// A function of the program's own module (the file given to the compiler), not of a module it imports.
inline bool OwnModule(const Program& p, const FuncInfo& f) { return !p.files.empty() && f.module == p.files[0]->name; }

okaycodegen::Module LowerProgram(const Program& p, std::vector<MapEntry>& map, const LowerOptions& options);

// windows-x64 objects (section 33): each `export "C"` function's C name, the System V body LowerProgram wrote for it and
// the caller's argument slots (the shadow space and the stack arguments), for OkayCodegen's Microsoft x64 entries
// (x64/windows_pe.hpp, WindowsObjectOptions).
std::vector<okaycodegen::x64::WindowsObjectOptions::Export> WindowsCExports(const Program& p);

// linux-arm64 objects (design note 37): the AAPCS64 edge stubs (arm64/c_edge.hpp) of the program's C functions whose
// result goes through x8 or is an HFA of 2-4 members: an export stub per such `export "C"` function, and a call stub per
// such C function that the lowered module `m` calls.
std::vector<okaycodegen::arm64::CEdge> Arm64CEdges(const Program& p, const okaycodegen::Module& m);

}  // namespace native
}  // namespace okayscript
