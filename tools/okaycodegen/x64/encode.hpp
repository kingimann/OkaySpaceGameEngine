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
std::string r32(int reg);     // "eax" .. "r15d"
std::string r16(int reg);     // "ax" .. "r15w"
std::string r8(int reg);      // "al" .. "r15b" (sil, dil with a REX prefix)
std::string memAt(int base, int disp, int index = -1, int scale = 1);  // "[rbx+8]", "[rbx+rsi*8+8]"
std::string ccName(int cc);   // the condition of a SETcc or Jcc opcode byte: 0x94 "e", 0x9C "l"

void rexW(Image& im, int reg, int rm);
int modrm(int mod, int reg, int rm);
void opReg(Image& im, int opcode, int dstRm, int srcReg);
void movReg(Image& im, int dst, int src);
void sext(Image& im, int width, bool uns);
void sextReg(Image& im, int reg, int width, bool uns);  // sext on any register
void sextFrom(Image& im, int dst, int src, int width, bool uns);  // dst = src narrowed and extended (movsxd, movzx, ...)
void movImm(Image& im, int dst, std::int64_t v);
void aluReg(Image& im, int opcode, int dst, int src);
void aluImm(Image& im, int dst, std::int32_t imm, int ext);
void imulReg(Image& im, int dst, int src);
// The same operations on the low 32 bits (no REX.W: Intel SDM vol. 1, 3.4.1.1, a 32-bit result is zero-extended into the
// whole 64-bit register): dst = (dst op src) mod 2^32, the upper half zero.
void aluReg32(Image& im, int opcode, int dst, int src);
void aluImm32(Image& im, int dst, std::int32_t imm, int ext);
void imulReg32(Image& im, int dst, int src);
void imulImm32(Image& im, int dst, int src, std::int32_t imm);
void shiftCl(Image& im, int dst, int ext);
void unaryF7(Image& im, int dst, int ext);
void setcc(Image& im, int cc);
void movzxAl(Image& im);
void rel32(Image& im, const std::string& target, FixKind kind = FixKind::Rel32);
void jmpRel(Image& im, const std::string& target);
void jmpReg(Image& im, int reg);  // jmp reg
std::size_t leaRipHere(Image& im, int dst);  // lea dst, [rip+disp]; returns where disp is (0 until filled in)
void jneRel(Image& im, const std::string& target);
void callRel(Image& im, const std::string& target);
void pushReg(Image& im, int reg);
void popReg(Image& im, int reg);
void leaRaxRbp(Image& im, std::int32_t disp);
void leaRaxRip(Image& im, const std::string& target);
void leaRip(Image& im, int dst, const std::string& target);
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

// Memory through any base register: the ModRM (and SIB, displacement) of [base + disp], or of [base + index * scale +
// disp] with an index register (scale 1, 2, 4 or 8; the index's REX.X bit is in the prefix the forms below write), then
// the forms that use it.
void memOperand(Image& im, int reg, int base, int disp, int index = -1, int scale = 1);
void loadMem(Image& im, int dst, int base, int disp, int width, bool uns, int index = -1,
             int scale = 1);  // widened like loadMemRax
void storeMem(Image& im, int base, int disp, int src, int width, int index = -1, int scale = 1);
// C6 / C7 /0 (8 bytes: sign-extended)
void storeMemImm(Image& im, int base, int disp, std::int32_t imm, int width, int index = -1, int scale = 1);
// reg = reg <op> [rbp+disp]: opcode 03 add, 2B sub, 23 and, 0B or, 33 xor, 3B cmp, AF imul (0F AF).
void aluFrame(Image& im, int opcode, int reg, int disp);
void shiftImm(Image& im, int dst, int ext, int count);  // C1 /ext ib: SHL /4, SHR /5, SAR /7
void imulImm(Image& im, int dst, int src, std::int32_t imm);  // 69 /r id
void jccRel(Image& im, int cc, const std::string& target);  // 0F 80+cc: cc is the condition nibble (or a SETcc byte)
void leaRbp(Image& im, int dst, std::int32_t disp);
void setccReg(Image& im, int cc, int reg);  // mov reg32, 0; setcc reg8 (the 0/1 of a condition in reg)
// cmovcc dst, src (REX.W 0F 40+cc /r, Intel SDM vol. 2 "CMOVcc"): dst = src when the condition holds; flags unchanged.
// cc is a condition nibble (or a SETcc/Jcc byte: only its low 4 bits are used).
void cmovReg(Image& im, int cc, int dst, int src);
// lea dst, [base + index * scale + disp] (REX.W 8D /r): an add into a third register, flags unchanged.
void leaMem(Image& im, int dst, int base, int disp, int index = -1, int scale = 1);

// SSE forms with any of xmm0-xmm15 (a REX prefix after the mandatory prefix when a register is xmm8 or above, Intel
// SDM vol. 2 section 2.2.1). `prefix` is 0 (none), 0x66, 0xF2 or 0xF3; `opcode` the byte after 0F; `name` the
// mnemonic for the listing. sse: reg, rm both registers (xmm unless gpReg / gpRm say a general register; w adds
// REX.W). sseFrame: reg and the memory operand [rbp+disp].
void sse(Image& im, const char* name, int prefix, int opcode, int reg, int rm, bool gpReg = false, bool gpRm = false,
         bool w = false);
void sseFrame(Image& im, const char* name, int prefix, int opcode, int reg, int disp);
// sseMem: reg and the memory operand [base + disp] for any base register (the vector loads and stores of design note 61:
// movups, movdqu).
void sseMem(Image& im, const char* name, int prefix, int opcode, int reg, int base, int disp, int index = -1,
            int scale = 1);
// sseRip: reg and the memory operand [rip + label] (ModRM mod 00, r/m 101: RIP + disp32, Intel SDM vol. 2, 2.2.1.6), the
// disp32 a Rel32 fix to `label` inside the image (the constant pool after a function, x64/select.cpp).
void sseRip(Image& im, const char* name, int prefix, int opcode, int reg, const std::string& label);
// movaps dst, src (0F 28): the whole register, no dependency on dst's old value.
void movaps(Image& im, int dst, int src);
// movq xmm, r64 (66 REX.W 0F 6E) when toXmm, else movq r64, xmm (66 REX.W 0F 7E).
void movqXmmGp(Image& im, int xmm, int gp, bool toXmm);
// movups [rbp+disp], xmm (0F 11) when store, else movups xmm, [rbp+disp] (0F 10): all 16 bytes, any alignment.
void movupsFrame(Image& im, int xmm, int disp, bool store);
// movss / movsd (F3 / F2 0F 10, 11) between xmm and [base + disp] for a base register (not rbp-relative slots).
void xmmBase(Image& im, int xmm, int base, int disp, int width, bool store, int index = -1, int scale = 1);

}  // namespace x64
}  // namespace okaycodegen
