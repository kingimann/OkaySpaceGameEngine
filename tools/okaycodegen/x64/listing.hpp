#pragma once

#include "ir/ir.hpp"

#include <string>

namespace okaycodegen {
namespace x64 {

// A listing of the machine code OkayCodegen makes for a module (okay-cc --asm): the instruction
// selection's own choices, as the encoder noted them (Intel syntax), with each instruction's
// offset in .text and its bytes, then the data (.rodata, .data) with labels, addresses
// (".quad name") and bytes. Jump, call and rip-relative targets are names, as in the object file
// before linking. It is for reading and for tests; it is not assembler input. The code bytes are
// the same as in the object file (x64/linux_elf.hpp), except that jumps between blocks are not
// filled in yet (four zero bytes, as in the object before resolveLocal).
std::string listing(const Module& m);

}  // namespace x64
}  // namespace okaycodegen
