#pragma once

#include "ir/ir.hpp"
#include "obj/image.hpp"

namespace okaycodegen {
namespace arm64 {

// AArch64 instruction selection for one function: its machine code (prologue, every IR
// instruction, epilogue) is appended to im.bytes, its label and its block labels to im.labels, and
// a symbol for it to im.pubs. The same IR operations as x64/select.hpp, and the same plan: every
// value has a stack slot below the frame pointer, assignRegs (ir/ir.hpp) gives some a register
// (x19-x23 kept across calls, x9-x14 not), and x0-x2, x16 and x17 are scratch. Calls follow AAPCS64
// (arm64/abi_aapcs64.hpp). The frame record (x29, x30) sits at the frame pointer, so a function's
// stack arguments are at x29 + 16 as the CallConv says. Sets im.bad for an IR instruction this
// back end cannot encode (an x86-only intrinsic such as __okay_cpuid).
void selectFunction(Image& im, const Function& f);

}  // namespace arm64
}  // namespace okaycodegen
