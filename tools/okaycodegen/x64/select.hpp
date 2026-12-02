#pragma once

#include "ir/ir.hpp"
#include "obj/image.hpp"

namespace okaycodegen {
namespace x64 {

// x86-64 instruction selection for one function: its machine code (prologue, every IR
// instruction, epilogue) is appended to im.bytes, its label and its block labels to im.labels,
// and a symbol for it to im.pubs. Integer values use the registers assignRegs gives them; calls
// and parameters follow the System V AMD64 ABI (x64/abi_sysv.hpp).
void selectFunction(Image& im, const Function& f);

}  // namespace x64
}  // namespace okaycodegen
