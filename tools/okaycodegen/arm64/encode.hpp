#pragma once

#include "obj/image.hpp"

#include <cstdint>
#include <string>

namespace okaycodegen {
namespace arm64 {

// The AArch64 (A64) instruction encoder, written from the Arm Architecture Reference Manual for
// A-profile, the A64 instruction set encoding tables (data processing immediate and register,
// loads and stores, branches, and scalar floating point). Each function appends one instruction
// (a fixed 4 bytes, little-endian) to an Image. A branch, ADRP, ADD or load/store to a label or
// symbol appends the instruction with a zero immediate and a Fix; resolveLocal and resolveAll
// (obj/elf.hpp) fill the immediate in. A value that does not fit its field sets im.bad and im.why
// and appends nothing. `is64` chooses the X (64-bit) or W (32-bit) form of an instruction.

// Register 31 is the stack pointer or the zero register, as the instruction says.
enum Reg {
    X0 = 0, X1, X2, X3, X4, X5, X6, X7, X8, X9, X10, X11, X12, X13, X14, X15,
    X16 = 16,  // IP0, a scratch register for the linker's veneers and for us
    X17 = 17,  // IP1, the same
    X18, X19, X20, X21, X22, X23, X24, X25, X26, X27, X28,
    X29 = 29,  // the frame pointer
    X30 = 30,  // the link register
    Sp = 31,
    Zr = 31
};

enum Cond { EQ = 0, NE, CS, CC, MI, PL, VS, VC, HI, LS, GE, LT, GT, LE, AL };
inline int invert(int cond) { return cond ^ 1; }

// Shift types of the shifted-register forms.
enum Shift { LSL = 0, LSR = 1, ASR = 2, ROR = 3 };

void emit32(Image& im, std::uint32_t word);

// Add and subtract. Immediates are 0..4095 (shift12: that value times 4096).
void addImm(Image& im, int rd, int rn, unsigned imm12, bool is64 = true, bool shift12 = false);
void subImm(Image& im, int rd, int rn, unsigned imm12, bool is64 = true, bool shift12 = false);
void addsImm(Image& im, int rd, int rn, unsigned imm12, bool is64 = true);
void subsImm(Image& im, int rd, int rn, unsigned imm12, bool is64 = true);
void cmpImm(Image& im, int rn, unsigned imm12, bool is64 = true);
void movSp(Image& im, int rd, int rn);  // ADD rd, rn, #0: the form that can name SP
void addReg(Image& im, int rd, int rn, int rm, bool is64 = true, int shift = LSL, int amount = 0);
void subReg(Image& im, int rd, int rn, int rm, bool is64 = true, int shift = LSL, int amount = 0);
void addsReg(Image& im, int rd, int rn, int rm, bool is64 = true, int shift = LSL, int amount = 0);
void subsReg(Image& im, int rd, int rn, int rm, bool is64 = true, int shift = LSL, int amount = 0);
void cmpReg(Image& im, int rn, int rm, bool is64 = true);
void negReg(Image& im, int rd, int rm, bool is64 = true);
// The extended-register forms (64-bit, UXTX), the ones that accept SP as a destination.
void addExt(Image& im, int rd, int rn, int rm);
void subExt(Image& im, int rd, int rn, int rm);

// Logical (shifted register).
void andReg(Image& im, int rd, int rn, int rm, bool is64 = true, int shift = LSL, int amount = 0);
void orrReg(Image& im, int rd, int rn, int rm, bool is64 = true, int shift = LSL, int amount = 0);
void eorReg(Image& im, int rd, int rn, int rm, bool is64 = true, int shift = LSL, int amount = 0);
void andsReg(Image& im, int rd, int rn, int rm, bool is64 = true, int shift = LSL, int amount = 0);
void tstReg(Image& im, int rn, int rm, bool is64 = true);
void movReg(Image& im, int rd, int rm, bool is64 = true);  // ORR rd, ZR, rm
void mvnReg(Image& im, int rd, int rm, bool is64 = true);  // ORN rd, ZR, rm

// Move wide: hw is the 16-bit piece (0..3, or 0..1 for W). movImm picks the shortest sequence
// (MOVZ or MOVN, then MOVK) for any 64-bit value.
void movz(Image& im, int rd, unsigned imm16, int hw = 0, bool is64 = true);
void movk(Image& im, int rd, unsigned imm16, int hw = 0, bool is64 = true);
void movn(Image& im, int rd, unsigned imm16, int hw = 0, bool is64 = true);
void movImm(Image& im, int rd, std::int64_t value);

// Multiply, divide, shifts by a register, shifts by a constant, extensions.
void mul(Image& im, int rd, int rn, int rm, bool is64 = true);
void madd(Image& im, int rd, int rn, int rm, int ra, bool is64 = true);  // rd = ra + rn * rm
void msub(Image& im, int rd, int rn, int rm, int ra, bool is64 = true);  // rd = ra - rn * rm
void smulh(Image& im, int rd, int rn, int rm);
void umulh(Image& im, int rd, int rn, int rm);
void sdiv(Image& im, int rd, int rn, int rm, bool is64 = true);
void udiv(Image& im, int rd, int rn, int rm, bool is64 = true);
// Data processing, one source (Arm ARM C6.2: RBIT, REV, CLZ) and the rotate by a register (RORV).
void rbit(Image& im, int rd, int rn, bool is64 = true);  // the bits in the opposite order
void rev(Image& im, int rd, int rn, bool is64 = true);   // the bytes in the opposite order
void clz(Image& im, int rd, int rn, bool is64 = true);   // the count of leading 0 bits (the width for 0)
void rorv(Image& im, int rd, int rn, int rm, bool is64 = true);
// CNT Vd.16B, Vn.16B (each byte its count of 1 bits) and ADDV Bd, Vn.16B (the sum of the 16 bytes), Arm ARM C7.2.
void cnt16b(Image& im, int vd, int vn);
void addv16b(Image& im, int vd, int vn);
void lslv(Image& im, int rd, int rn, int rm, bool is64 = true);
void lsrv(Image& im, int rd, int rn, int rm, bool is64 = true);
void asrv(Image& im, int rd, int rn, int rm, bool is64 = true);
void lslImm(Image& im, int rd, int rn, unsigned shift, bool is64 = true);
void lsrImm(Image& im, int rd, int rn, unsigned shift, bool is64 = true);
void asrImm(Image& im, int rd, int rn, unsigned shift, bool is64 = true);
void sxtb(Image& im, int rd, int rn, bool is64 = true);
void sxth(Image& im, int rd, int rn, bool is64 = true);
void sxtw(Image& im, int rd, int rn);  // 64-bit result
void uxtb(Image& im, int rd, int rn);  // writing a W register clears the upper half
void uxth(Image& im, int rd, int rn);

// Conditional select; cset is CSINC rd, ZR, ZR, invert(cond).
void csel(Image& im, int rd, int rn, int rm, int cond, bool is64 = true);
void csinc(Image& im, int rd, int rn, int rm, int cond, bool is64 = true);
void cset(Image& im, int rd, int cond, bool is64 = true);

// Loads and stores of the general registers; size is 1, 2, 4 or 8 bytes. ldr and str take any
// offset the instruction can hold: the scaled unsigned form for a multiple of the size in
// 0..4095*size, else the unscaled form for -256..255. ldrs sign-extends (to 64 bits, or 32).
void ldr(Image& im, int rt, int rn, int offset, int size);
void ldrs(Image& im, int rt, int rn, int offset, int size, bool to64 = true);
void str(Image& im, int rt, int rn, int offset, int size);
void ldur(Image& im, int rt, int rn, int imm9, int size);
void stur(Image& im, int rt, int rn, int imm9, int size);
void ldrIndexed(Image& im, int rt, int rn, int imm9, int size, bool pre);  // post-index when !pre
void strIndexed(Image& im, int rt, int rn, int imm9, int size, bool pre);
void ldrR(Image& im, int rt, int rn, int rm, int size);  // [rn, rm]
void strR(Image& im, int rt, int rn, int rm, int size);
void ldrswIndex(Image& im, int rt, int rn, int rm);  // LDRSW rt, [rn, rm, LSL #2]: a 32-bit entry, sign-extended
// Pairs of 64-bit (or 32-bit) registers; mode 0 signed offset, 1 pre-index, 2 post-index.
void ldp(Image& im, int rt, int rt2, int rn, int offset, int mode = 0, bool is64 = true);
void stp(Image& im, int rt, int rt2, int rn, int offset, int mode = 0, bool is64 = true);

// Exclusive and ordering instructions; size 1, 2, 4 or 8. stxr/stlxr write 0 to ws on success.
void ldxr(Image& im, int rt, int rn, int size);
void ldaxr(Image& im, int rt, int rn, int size);
void stxr(Image& im, int ws, int rt, int rn, int size);
void stlxr(Image& im, int ws, int rt, int rn, int size);
// LDAR (load-acquire) and STLR (store-release), size 1, 2, 4 or 8.
void ldar(Image& im, int rt, int rn, int size);
void stlr(Image& im, int rt, int rn, int size);
void dmbIsh(Image& im);

// Branches. The Rel forms take a signed offset in instructions (words), the label forms add a Fix.
void bRel(Image& im, std::int32_t words);
void blRel(Image& im, std::int32_t words);
void bCondRel(Image& im, int cond, std::int32_t words);
void cbzRel(Image& im, int rt, std::int32_t words, bool is64 = true);
void cbnzRel(Image& im, int rt, std::int32_t words, bool is64 = true);
void b(Image& im, const std::string& label);
void bl(Image& im, const std::string& symbol);
void bCond(Image& im, int cond, const std::string& label);
void cbz(Image& im, int rt, const std::string& label, bool is64 = true);
void cbnz(Image& im, int rt, const std::string& label, bool is64 = true);
void br(Image& im, int rn);
void blr(Image& im, int rn);
void ret(Image& im, int rn = X30);

// Addresses: ADR (bytes from the instruction), ADRP (4 KiB pages from the instruction's page), and
// the symbol forms for a whole address: adrp, then addLo12 (or a load or store with ldrLo12 and
// strLo12 through the same register).
void adrRel(Image& im, int rd, std::int32_t bytes);
void adrpRel(Image& im, int rd, std::int32_t pages);
void adrp(Image& im, int rd, const std::string& symbol);
void addLo12(Image& im, int rd, int rn, const std::string& symbol);
void ldrLo12(Image& im, int rt, int rn, const std::string& symbol, int size, bool signExtend = false);
// rd = the address of this thread's copy of the thread-local `symbol` (Inst::tls), the initial-exec model of ELF for the
// Arm 64-bit Architecture (TLS relocations): mrs rd, tpidr_el0; adrp scratch, :gottprel:symbol; ldr scratch, [scratch,
// :gottprel_lo12:symbol] (the symbol's offset from the thread pointer, from its GOT entry); add rd, rd, scratch.
void leaTls(Image& im, int rd, int scratch, const std::string& symbol);
void strLo12(Image& im, int rt, int rn, const std::string& symbol, int size);

// System.
void svc(Image& im, unsigned imm16);
void brk(Image& im, unsigned imm16);
void nop(Image& im);

// Scalar floating point and SIMD&FP registers 0..31 (d = double when `dbl`, else single).
void ldrF(Image& im, int ft, int rn, int offset, int size);  // size 4, 8 or 16 (Q)
void strF(Image& im, int ft, int rn, int offset, int size);
void ldrFR(Image& im, int ft, int rn, int rm, int size);
void strFR(Image& im, int ft, int rn, int rm, int size);
void fadd(Image& im, int fd, int fn, int fm, bool dbl);
void fsub(Image& im, int fd, int fn, int fm, bool dbl);
void fmul(Image& im, int fd, int fn, int fm, bool dbl);
void fdiv(Image& im, int fd, int fn, int fm, bool dbl);
void fsqrt(Image& im, int fd, int fn, bool dbl);
void fmovFp(Image& im, int fd, int fn, bool dbl);
void fcmp(Image& im, int fn, int fm, bool dbl);
void fcvt(Image& im, int fd, int fn, bool toDouble);  // single to double, or double to single
void scvtf(Image& im, int fd, int rn, bool dbl, bool is64 = true);    // signed integer to float
void fcvtzs(Image& im, int rd, int fn, bool dbl, bool is64 = true);   // float to signed integer, toward zero
void fmovToGp(Image& im, int rd, int fn, bool dbl);    // the bits of d/s into x/w
void fmovFromGp(Image& im, int fd, int rn, bool dbl);  // the bits of x/w into d/s

}  // namespace arm64
}  // namespace okaycodegen
