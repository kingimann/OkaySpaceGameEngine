#pragma once

#include "obj/image.hpp"

#include <cstdint>
#include <string>

namespace okaycodegen {
namespace x64 {

// The x86-64 instruction encoder: REX prefixes, ModRM and SIB bytes, immediates and the SSE
// forms, written from the Intel 64 and IA-32 Architectures Software Developer's Manual, vol. 2
// (instruction formats, chapter 2, and the instruction pages). Each function appends one
// instruction (or a fixed short sequence) to an Image; a jump, call or rip-relative operand to a
// label adds a fix. Moved here from okay-cc's elf.cpp, unchanged (OkayCodegen stage 1).

enum Reg {
    Rax = 0, Rcx = 1, Rdx = 2, Rbx = 3, Rsp = 4, Rbp = 5, Rsi = 6, Rdi = 7,
    R8 = 8, R9 = 9, R10 = 10, R11 = 11, R12 = 12, R13 = 13, R14 = 14, R15 = 15
};

// The listing: when im.listing is on, `text()` (the instruction about to be encoded, Intel
// syntax) is noted at the current offset; when it is off, text is not called.
template <class Text>
void note(Image& im, Text text) {
    if (im.listing) im.notes.emplace_back(im.bytes.size(), text());
}
std::string r64(int reg);     // "rax" .. "r15"
std::string rbpAt(int disp);  // "[rbp-8]"
std::string ccName(int cc);   // the condition of a SETcc or Jcc opcode byte: 0x94 "e", 0x9C "l"

void rexW(Image& im, int reg, int rm);
int modrm(int mod, int reg, int rm);
void opReg(Image& im, int opcode, int dstRm, int srcReg);
void movReg(Image& im, int dst, int src);
void sext(Image& im, int width, bool uns);
void movImm(Image& im, int dst, std::int64_t v);
void aluReg(Image& im, int opcode, int dst, int src);
void aluImm(Image& im, int dst, std::int32_t imm, int ext);
void imulReg(Image& im, int dst, int src);
void shiftCl(Image& im, int dst, int ext);
void unaryF7(Image& im, int dst, int ext);
void setcc(Image& im, int cc);
void movzxAl(Image& im);
void rel32(Image& im, const std::string& target, FixKind kind = FixKind::Rel32);
void jmpRel(Image& im, const std::string& target);
void jneRel(Image& im, const std::string& target);
void callRel(Image& im, const std::string& target);
void pushReg(Image& im, int reg);
void popReg(Image& im, int reg);
void leaRaxRbp(Image& im, std::int32_t disp);
void leaRaxRip(Image& im, const std::string& target);
void movRaxRip(Image& im, const std::string& target);
void movRipRax(Image& im, const std::string& target);
void movRaxMemRax(Image& im);
void movMemRaxRcx(Image& im);
void loadMemRax(Image& im, int width, bool uns);
void loadRipRax(Image& im, const std::string& target, int width, bool uns);
void storeMemRcx(Image& im, int width);
void storeRipRax(Image& im, const std::string& target, int width);
void xmmMem(Image& im, int xmm, int disp, int width, bool store);
void movqXmmRax(Image& im, int xmm, bool toXmm);
void fpBin(Image& im, int width, int opcode);
void movDisp(Image& im, int disp, int reg, bool store);

// SSE forms with any of xmm0-xmm15 (a REX prefix after the mandatory prefix when a register is xmm8 or above, Intel
// SDM vol. 2 section 2.2.1). `prefix` is 0 (none), 0x66, 0xF2 or 0xF3; `opcode` the byte after 0F; `name` the
// mnemonic for the listing. sse: reg, rm both registers (xmm unless gpReg / gpRm say a general register; w adds
// REX.W). sseFrame: reg and the memory operand [rbp+disp].
void sse(Image& im, const char* name, int prefix, int opcode, int reg, int rm, bool gpReg = false, bool gpRm = false,
         bool w = false);
void sseFrame(Image& im, const char* name, int prefix, int opcode, int reg, int disp);
// movaps dst, src (0F 28): the whole register, no dependency on dst's old value.
void movaps(Image& im, int dst, int src);
// movq xmm, r64 (66 REX.W 0F 6E) when toXmm, else movq r64, xmm (66 REX.W 0F 7E).
void movqXmmGp(Image& im, int xmm, int gp, bool toXmm);
// movups [rbp+disp], xmm (0F 11) when store, else movups xmm, [rbp+disp] (0F 10): all 16 bytes, any alignment.
void movupsFrame(Image& im, int xmm, int disp, bool store);
// movss / movsd (F3 / F2 0F 10, 11) between xmm and [base + disp] for a base register (not rbp-relative slots).
void xmmBase(Image& im, int xmm, int base, int disp, int width, bool store);

}  // namespace x64
}  // namespace okaycodegen
