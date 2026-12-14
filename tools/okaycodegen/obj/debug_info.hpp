#pragma once
// The DWARF 5 debugging information entries of an executable: .debug_abbrev and .debug_info, one compilation unit with
// the module's types (Image::debugTypes) and one subprogram per function (Image::debugFuncs) with its parameters and
// variables and their locations. With .debug_line (obj/elf.hpp, writeDebugLine) a debugger such as gdb then shows
// functions, lines, `info locals`, `info args` and `print` of a struct, an array or an enum.
// Written from the DWARF Debugging Information Format, version 5: section 7.5 (the unit header and the abbreviation
// table), 7.5.4 to 7.5.6 (attribute forms), 3.1.1 (the compile unit), 3.3 (subprograms), 4.1 (variables), 5.1 to 5.7
// (types), 2.5 and 2.6 (location expressions), 7.6 (LEB128). Our own code.

#include "obj/image.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace okaycodegen {

struct DebugInfoSections {
    std::vector<unsigned char> abbrev;  // .debug_abbrev
    std::vector<unsigned char> info;    // .debug_info
    std::vector<unsigned char> loclists;  // .debug_loclists (empty when no location is a list)
};

// The compile unit covers [payloadAddress, payloadAddress + codeEnd); its name is files[0] (the program's file), its line
// table the .debug_line section at offset 0. Empty sections when the image has no debug functions.
DebugInfoSections writeDebugInfo(const Image& im, const std::vector<std::string>& files, std::size_t codeEnd,
                                 std::uint64_t payloadAddress);

// Location expression helpers (DWARF 5 section 2.5.1, 2.6.1): a register, a register plus an offset, the frame base plus
// an offset, then read the address found there.
void dwarfOpReg(std::vector<unsigned char>& e, int dwarfReg);
void dwarfOpBreg(std::vector<unsigned char>& e, int dwarfReg, std::int64_t offset);
void dwarfOpFbreg(std::vector<unsigned char>& e, std::int64_t offset);
void dwarfOpDeref(std::vector<unsigned char>& e);

// Where a target's selector keeps a function's values, in DWARF register numbers (the target's psABI mapping), for
// recordDebugFunction. Every value has a stack slot `slot(v)` bytes from the frame base register; intReg and fpReg give
// the DWARF number of v's integer or float home register, or -1 when it has none.
struct DebugFrameMap {
    int frameReg = -1;
    std::function<int(int)> intReg;
    std::function<int(int)> fpReg;
    std::function<int(int)> slot;
};

// The debugger's view of function f just selected into im (Image::debugFuncs), shared by the x86-64 and AArch64
// selectors: its range [start, the end of im.bytes), the frame base (the frame register), and where each named variable
// (Function::debugVars) lives: its value's home register over that value's live interval (a location list), else its
// stack slot; a variable held by address is the memory at that address (a Local's own place in the frame, at localOff
// in the order of the Local instructions, when the address is one). A variable whose value no instruction mentions any
// more (the optimizer folded it away) or that is a vector gets no location.
void recordDebugFunction(Image& im, const Function& f, std::size_t start, const std::vector<int>& localOff,
                         const RegHomes& homes, const DebugFrameMap& map);

}  // namespace okaycodegen
