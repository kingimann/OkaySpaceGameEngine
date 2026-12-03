#pragma once

#include "obj/image.hpp"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace okaycodegen {

// The DWARF call frame information of an Image's functions as an ELF .eh_frame section (one writer for both machines),
// so C++ exceptions, debuggers and profilers can walk through the code: one CIE (common information entry) and one FDE
// (frame description entry) per Image::frames entry, the FDE's rules made from the frame's recorded steps (obj/image.hpp:
// the prologue, the frame register, the stretches around stack arguments, the epilogue).
// Written from the DWARF 5 standard, chapter 6.4 "Call Frame Information" (the CIE and FDE layout, the DW_CFA_*
// instructions and their factored operands), the Linux Standard Base Core specification's ".eh_frame" section (the "zR"
// augmentation and the DW_EH_PE_pcrel | DW_EH_PE_sdata4 pointer encoding), the System V AMD64 psABI 3.6 (DWARF register
// numbers: rax 0, rdx 1, rcx 2, rbx 3, rsi 4, rdi 5, rbp 6, rsp 7, r8-r15 8-15, return address 16, xmm0-15 17-32) and
// "DWARF for the Arm 64-bit Architecture" (x0-x30 0-30, sp 31, v0-v31 64-95; the return address is x30).
//
// The CIE (per machine):
//   x86-64:  code alignment 1, data alignment -8, return address column 16; CFA = rsp + 8, the return address at CFA - 8
//   AArch64: code alignment 4, data alignment -8, return address column 30 (x30); CFA = sp + 0 (x30 holds it)
// Each FDE: pc_begin (4 bytes, pc-relative: `textRefs` lists it for a 32-bit place-relative relocation against .text,
// R_X86_64_PC32 / R_AARCH64_PREL32), pc_range (4 bytes), no augmentation data, then the rules:
//   - each prologue step at its end offset: a push or allocation moves the CFA offset while the stack pointer is the CFA
//     register; a saved register is at CFA + (bytes - the whole prologue's depth);
//   - frameReg at frameRegAt: the CFA register becomes the frame pointer (its offset unchanged);
//   - without a frame register, each FrameAdjust stretch adds its bytes to the CFA offset and takes them off after;
//   - at epilog: the entry's rule again (CFA = sp + 8 / sp + 0) and every saved register restored.
// No terminator: the linker ends the section of the whole program. Every entry is padded with DW_CFA_nop to a multiple
// of 8 bytes. A frame the rules cannot describe (an offset that is not a multiple of 8) sets `error`.
struct EhFrame {
    std::vector<unsigned char> bytes;
    std::vector<std::pair<std::size_t, std::size_t>> textRefs;  // (offset of a pc_begin field, the code offset it means)
    std::string error;
};
EhFrame ehFrame(const Image& im);

// The DWARF register number of an encoder register (x64/encode.hpp Reg, arm64/encode.hpp Reg) or float register.
int dwarfRegister(Arch arch, int reg, bool fp);

}  // namespace okaycodegen
