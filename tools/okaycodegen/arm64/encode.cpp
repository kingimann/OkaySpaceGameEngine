// The AArch64 encoder, written from the Arm Architecture Reference Manual for A-profile (the A64
// instruction set encoding tables). Every instruction is built from the manual's field list, high
// bit to low; the layout is written beside each group.
#include "arm64/encode.hpp"

namespace okaycodegen {
namespace arm64 {
namespace {

std::uint32_t u(int v) { return static_cast<std::uint32_t>(v); }

void bad(Image& im, const char* why) {
    im.bad = true;
    im.why = why;
}

void fixAt(Image& im, FixKind kind, const std::string& target) {
    Fix f;
    f.kind = kind;
    f.at = im.bytes.size();
    f.target = target;
    im.fixes.push_back(f);
}

// Add/subtract immediate: sf op S 100010 sh imm12 Rn Rd.
void addSubImm(Image& im, int op, int s, int rd, int rn, unsigned imm12, bool is64, bool shift12) {
    if (imm12 > 4095) return bad(im, "add/sub immediate out of range");
    emit32(im, (is64 ? 1u << 31 : 0) | u(op) << 30 | u(s) << 29 | 0x22u << 23 | (shift12 ? 1u << 22 : 0) |
                   imm12 << 10 | u(rn) << 5 | u(rd));
}

// Add/subtract shifted register: sf op S 01011 shift 0 Rm imm6 Rn Rd.
void addSubReg(Image& im, int op, int s, int rd, int rn, int rm, bool is64, int shift, int amount) {
    if (amount < 0 || amount > (is64 ? 63 : 31) || shift > ASR) return bad(im, "shift out of range");
    emit32(im, (is64 ? 1u << 31 : 0) | u(op) << 30 | u(s) << 29 | 0xBu << 24 | u(shift) << 22 | u(rm) << 16 |
                   u(amount) << 10 | u(rn) << 5 | u(rd));
}

// Add/subtract extended register: sf op S 01011 00 1 Rm option imm3 Rn Rd; option 011 is UXTX.
void addSubExt(Image& im, int op, int rd, int rn, int rm) {
    emit32(im, 1u << 31 | u(op) << 30 | 0xBu << 24 | 1u << 21 | u(rm) << 16 | 3u << 13 | u(rn) << 5 | u(rd));
}

// Logical shifted register: sf opc 01010 shift N Rm imm6 Rn Rd.
void logical(Image& im, int opc, int n, int rd, int rn, int rm, bool is64, int shift, int amount) {
    if (amount < 0 || amount > (is64 ? 63 : 31)) return bad(im, "shift out of range");
    emit32(im, (is64 ? 1u << 31 : 0) | u(opc) << 29 | 0xAu << 24 | u(shift) << 22 | u(n) << 21 | u(rm) << 16 |
                   u(amount) << 10 | u(rn) << 5 | u(rd));
}

// Move wide: sf opc 100101 hw imm16 Rd; opc 00 MOVN, 10 MOVZ, 11 MOVK.
void moveWide(Image& im, int opc, int rd, unsigned imm16, int hw, bool is64) {
    if (imm16 > 0xFFFF || hw < 0 || hw > (is64 ? 3 : 1)) return bad(im, "move wide field out of range");
    emit32(im, (is64 ? 1u << 31 : 0) | u(opc) << 29 | 0x25u << 23 | u(hw) << 21 | imm16 << 5 | u(rd));
}

// Bitfield: sf opc 100110 N immr imms Rn Rd; opc 00 SBFM, 10 UBFM; N equals sf.
void bitfield(Image& im, int opc, int rd, int rn, unsigned immr, unsigned imms, bool is64) {
    emit32(im, (is64 ? 1u << 31 : 0) | u(opc) << 29 | 0x26u << 23 | (is64 ? 1u << 22 : 0) | immr << 16 |
                   imms << 10 | u(rn) << 5 | u(rd));
}

// Data processing, two sources: sf 0 S 11010110 Rm opcode Rn Rd.
void dp2(Image& im, int opcode, int rd, int rn, int rm, bool is64) {
    emit32(im, (is64 ? 1u << 31 : 0) | 0xD6u << 21 | u(rm) << 16 | u(opcode) << 10 | u(rn) << 5 | u(rd));
}

// Data processing, three sources: sf 00 11011 op31 Rm o0 Ra Rn Rd.
void dp3(Image& im, int op31, int o0, int rd, int rn, int rm, int ra, bool is64) {
    emit32(im, (is64 ? 1u << 31 : 0) | 0x1Bu << 24 | u(op31) << 21 | u(rm) << 16 | u(o0) << 15 | u(ra) << 10 |
                   u(rn) << 5 | u(rd));
}

// Conditional select: sf op S 11010100 Rm cond op2 Rn Rd; CSEL op=0 op2=00, CSINC op=0 op2=01.
void condSelect(Image& im, int op2, int rd, int rn, int rm, int cond, bool is64) {
    emit32(im, (is64 ? 1u << 31 : 0) | 0xD4u << 21 | u(rm) << 16 | u(cond) << 12 | u(op2) << 10 | u(rn) << 5 | u(rd));
}

int sizeLog(int size) {
    switch (size) {
    case 1: return 0;
    case 2: return 1;
    case 4: return 2;
    case 8: return 3;
    default: return -1;
    }
}

// Load/store register, three forms of one family: size 111 V 01 opc imm12 Rn Rt (unsigned scaled
// offset); size 111 V 00 opc 0 imm9 mode Rn Rt (mode 00 unscaled, 01 post-index, 11 pre-index);
// size 111 V 00 opc 1 Rm option S 10 Rn Rt (register offset, option 011 = LSL/UXTX, S = 0).
// sizeField is the manual's `size`, `bytes` the access size the scaled offset counts in.
void lsScaled(Image& im, int sizeField, int v, int opc, int rt, int rn, unsigned imm12) {
    emit32(im, u(sizeField) << 30 | 7u << 27 | u(v) << 26 | 1u << 24 | u(opc) << 22 | imm12 << 10 | u(rn) << 5 | u(rt));
}
void lsUnscaled(Image& im, int sizeField, int v, int opc, int rt, int rn, int imm9, int mode) {
    emit32(im, u(sizeField) << 30 | 7u << 27 | u(v) << 26 | u(opc) << 22 | (u(imm9) & 0x1FFu) << 12 | u(mode) << 10 |
                   u(rn) << 5 | u(rt));
}
// The register-offset form, option 011 (LSL); scaled: the index shifted left by the access size's log (S, bit 12).
void lsRegister(Image& im, int sizeField, int v, int opc, int rt, int rn, int rm, bool scaled = false) {
    emit32(im, u(sizeField) << 30 | 7u << 27 | u(v) << 26 | u(opc) << 22 | 1u << 21 | u(rm) << 16 | 3u << 13 |
                   (scaled ? 1u : 0u) << 12 | 2u << 10 | u(rn) << 5 | u(rt));
}
// The offset forms: scaled when it fits, else unscaled.
void lsOffset(Image& im, int sizeField, int v, int opc, int rt, int rn, int offset, int bytes) {
    if (offset >= 0 && offset % bytes == 0 && offset / bytes <= 4095) {
        lsScaled(im, sizeField, v, opc, rt, rn, static_cast<unsigned>(offset / bytes));
    } else if (offset >= -256 && offset <= 255) {
        lsUnscaled(im, sizeField, v, opc, rt, rn, offset, 0);
    } else {
        bad(im, "load/store offset out of range");
    }
}

// The scalar FP/SIMD access sizes: S 4 bytes (size 10), D 8 (size 11), Q 16 (size 00, opc 1x).
bool fpForm(int size, int& sizeField, int& loadOpc, int& storeOpc) {
    switch (size) {
    case 4: sizeField = 2; loadOpc = 1; storeOpc = 0; return true;
    case 8: sizeField = 3; loadOpc = 1; storeOpc = 0; return true;
    case 16: sizeField = 0; loadOpc = 3; storeOpc = 2; return true;
    default: return false;
    }
}

// Load/store pair: opc 101 V type L imm7 Rt2 Rn Rt; opc 10 is 64-bit, 00 is 32-bit; type 001
// post-index, 011 pre-index, 010 signed offset.
void pair(Image& im, int load, int rt, int rt2, int rn, int offset, int mode, bool is64) {
    int scale = is64 ? 8 : 4;
    if (offset % scale != 0 || offset / scale < -64 || offset / scale > 63) return bad(im, "pair offset out of range");
    static const unsigned kType[3] = {2u, 3u, 1u};
    if (mode < 0 || mode > 2) return bad(im, "bad pair mode");
    emit32(im, (is64 ? 2u : 0u) << 30 | 5u << 27 | kType[mode] << 23 | u(load) << 22 | (u(offset / scale) & 0x7Fu) << 15 |
                   u(rt2) << 10 | u(rn) << 5 | u(rt));
}

// Exclusive: size 001000 o2 L o1 Rs o0 Rt2 Rn Rt (o2 = o1 = 0, Rt2 = 11111).
void exclusive(Image& im, int size, int load, int rs, int o0, int rt, int rn) {
    int sz = sizeLog(size);
    if (sz < 0) return bad(im, "bad exclusive size");
    emit32(im, u(sz) << 30 | 8u << 24 | u(load) << 22 | u(rs) << 16 | u(o0) << 15 | 31u << 10 | u(rn) << 5 | u(rt));
}

// Floating point, two sources: 000 11110 ftype 1 Rm opcode 10 Rn Rd (ftype 00 single, 01 double).
void fp2(Image& im, int opcode, int fd, int fn, int fm, bool dbl) {
    emit32(im, 0xFu << 25 | (dbl ? 1u << 22 : 0) | 1u << 21 | u(fm) << 16 | u(opcode) << 12 | 2u << 10 | u(fn) << 5 | u(fd));
}
// One source: 000 11110 ftype 1 opcode(6) 10000 Rn Rd.
void fp1(Image& im, int ftype, int opcode, int fd, int fn) {
    emit32(im, 0xFu << 25 | u(ftype) << 22 | 1u << 21 | u(opcode) << 15 | 0x10u << 10 | u(fn) << 5 | u(fd));
}
// Between integer and float registers: sf 0 0 11110 ftype 1 rmode opcode(3) 000000 Rn Rd.
void fpInt(Image& im, bool is64, int ftype, int rmode, int opcode, int rd, int rn) {
    emit32(im, (is64 ? 1u << 31 : 0) | 0xFu << 25 | u(ftype) << 22 | 1u << 21 | u(rmode) << 19 | u(opcode) << 16 |
                   u(rn) << 5 | u(rd));
}

}  // namespace

void emit32(Image& im, std::uint32_t word) { u32(im, word); }

// ---- add and subtract
void addImm(Image& im, int rd, int rn, unsigned imm12, bool is64, bool shift12) { addSubImm(im, 0, 0, rd, rn, imm12, is64, shift12); }
void subImm(Image& im, int rd, int rn, unsigned imm12, bool is64, bool shift12) { addSubImm(im, 1, 0, rd, rn, imm12, is64, shift12); }
void addsImm(Image& im, int rd, int rn, unsigned imm12, bool is64) { addSubImm(im, 0, 1, rd, rn, imm12, is64, false); }
void subsImm(Image& im, int rd, int rn, unsigned imm12, bool is64) { addSubImm(im, 1, 1, rd, rn, imm12, is64, false); }
void cmpImm(Image& im, int rn, unsigned imm12, bool is64) { subsImm(im, Zr, rn, imm12, is64); }
void movSp(Image& im, int rd, int rn) { addImm(im, rd, rn, 0); }
void addReg(Image& im, int rd, int rn, int rm, bool is64, int shift, int amount) { addSubReg(im, 0, 0, rd, rn, rm, is64, shift, amount); }
void subReg(Image& im, int rd, int rn, int rm, bool is64, int shift, int amount) { addSubReg(im, 1, 0, rd, rn, rm, is64, shift, amount); }
void addsReg(Image& im, int rd, int rn, int rm, bool is64, int shift, int amount) { addSubReg(im, 0, 1, rd, rn, rm, is64, shift, amount); }
void subsReg(Image& im, int rd, int rn, int rm, bool is64, int shift, int amount) { addSubReg(im, 1, 1, rd, rn, rm, is64, shift, amount); }
void cmpReg(Image& im, int rn, int rm, bool is64) { subsReg(im, Zr, rn, rm, is64); }
void negReg(Image& im, int rd, int rm, bool is64) { subReg(im, rd, Zr, rm, is64); }
void addExt(Image& im, int rd, int rn, int rm) { addSubExt(im, 0, rd, rn, rm); }
void subExt(Image& im, int rd, int rn, int rm) { addSubExt(im, 1, rd, rn, rm); }

// ---- logical
void andReg(Image& im, int rd, int rn, int rm, bool is64, int shift, int amount) { logical(im, 0, 0, rd, rn, rm, is64, shift, amount); }
void orrReg(Image& im, int rd, int rn, int rm, bool is64, int shift, int amount) { logical(im, 1, 0, rd, rn, rm, is64, shift, amount); }
void eorReg(Image& im, int rd, int rn, int rm, bool is64, int shift, int amount) { logical(im, 2, 0, rd, rn, rm, is64, shift, amount); }
void andsReg(Image& im, int rd, int rn, int rm, bool is64, int shift, int amount) { logical(im, 3, 0, rd, rn, rm, is64, shift, amount); }
void tstReg(Image& im, int rn, int rm, bool is64) { andsReg(im, Zr, rn, rm, is64); }
void movReg(Image& im, int rd, int rm, bool is64) { orrReg(im, rd, Zr, rm, is64); }
void mvnReg(Image& im, int rd, int rm, bool is64) { logical(im, 1, 1, rd, Zr, rm, is64, LSL, 0); }

// ---- move wide
void movz(Image& im, int rd, unsigned imm16, int hw, bool is64) { moveWide(im, 2, rd, imm16, hw, is64); }
void movk(Image& im, int rd, unsigned imm16, int hw, bool is64) { moveWide(im, 3, rd, imm16, hw, is64); }
void movn(Image& im, int rd, unsigned imm16, int hw, bool is64) { moveWide(im, 0, rd, imm16, hw, is64); }

void movImm(Image& im, int rd, std::int64_t value) {
    auto v = static_cast<std::uint64_t>(value);
    unsigned piece[4];
    int zeros = 0;
    int ones = 0;
    for (int i = 0; i < 4; ++i) {
        piece[i] = static_cast<unsigned>((v >> (16 * i)) & 0xFFFFu);
        if (piece[i] == 0) ++zeros;
        if (piece[i] == 0xFFFFu) ++ones;
    }
    // MOVZ starts from all zeros and sets the pieces that are not 0; MOVN starts from all ones (its
    // immediate is inverted) and sets the pieces that are not 0xFFFF. Use the one that needs fewer.
    bool useNot = ones > zeros;
    unsigned fill = useNot ? 0xFFFFu : 0u;
    int first = -1;
    for (int i = 0; i < 4 && first < 0; ++i)
        if (piece[i] != fill) first = i;
    if (first < 0) first = 0;  // 0 or -1: one instruction, piece 0
    if (useNot) movn(im, rd, ~piece[first] & 0xFFFFu, first);
    else movz(im, rd, piece[first], first);
    for (int i = 0; i < 4; ++i)
        if (i != first && piece[i] != fill) movk(im, rd, piece[i], i);
}

// ---- multiply, divide, shifts
void mul(Image& im, int rd, int rn, int rm, bool is64) { madd(im, rd, rn, rm, Zr, is64); }
void madd(Image& im, int rd, int rn, int rm, int ra, bool is64) { dp3(im, 0, 0, rd, rn, rm, ra, is64); }
void msub(Image& im, int rd, int rn, int rm, int ra, bool is64) { dp3(im, 0, 1, rd, rn, rm, ra, is64); }
void smulh(Image& im, int rd, int rn, int rm) { dp3(im, 2, 0, rd, rn, rm, Zr, true); }
void umulh(Image& im, int rd, int rn, int rm) { dp3(im, 6, 0, rd, rn, rm, Zr, true); }
void sdiv(Image& im, int rd, int rn, int rm, bool is64) { dp2(im, 3, rd, rn, rm, is64); }
void udiv(Image& im, int rd, int rn, int rm, bool is64) { dp2(im, 2, rd, rn, rm, is64); }
// Data processing, one source: sf 1 0 11010110 00000 opcode Rn Rd; RBIT 000000, REV 00001x (x = sf), CLZ 000100.
static void dp1(Image& im, unsigned opcode, int rd, int rn, bool is64) {
    emit32(im, (is64 ? 1u << 31 : 0) | 1u << 30 | 0xD6u << 21 | opcode << 10 | u(rn) << 5 | u(rd));
}
void rbit(Image& im, int rd, int rn, bool is64) { dp1(im, 0, rd, rn, is64); }
void rev(Image& im, int rd, int rn, bool is64) { dp1(im, is64 ? 3 : 2, rd, rn, is64); }
void clz(Image& im, int rd, int rn, bool is64) { dp1(im, 4, rd, rn, is64); }
void rorv(Image& im, int rd, int rn, int rm, bool is64) { dp2(im, 11, rd, rn, rm, is64); }
// Advanced SIMD two-register miscellaneous, CNT: 0 Q 0 01110 size 10000 00101 10 Rn Rd (Q = 1, size = 00); across
// lanes, ADDV: 0 Q 0 01110 size 11000 11011 10 Rn Rd.
void cnt16b(Image& im, int vd, int vn) { emit32(im, 0x4E205800u | u(vn) << 5 | u(vd)); }
void addv16b(Image& im, int vd, int vn) { emit32(im, 0x4E31B800u | u(vn) << 5 | u(vd)); }
void lslv(Image& im, int rd, int rn, int rm, bool is64) { dp2(im, 8, rd, rn, rm, is64); }
void lsrv(Image& im, int rd, int rn, int rm, bool is64) { dp2(im, 9, rd, rn, rm, is64); }
void asrv(Image& im, int rd, int rn, int rm, bool is64) { dp2(im, 10, rd, rn, rm, is64); }

// LSL #s is UBFM #(-s mod width), #(width-1-s); LSR #s is UBFM #s, #(width-1); ASR #s is SBFM #s, #(width-1).
void lslImm(Image& im, int rd, int rn, unsigned shift, bool is64) {
    unsigned width = is64 ? 64 : 32;
    if (shift >= width) return bad(im, "shift out of range");
    bitfield(im, 2, rd, rn, (width - shift) % width, width - 1 - shift, is64);
}
void lsrImm(Image& im, int rd, int rn, unsigned shift, bool is64) {
    unsigned width = is64 ? 64 : 32;
    if (shift >= width) return bad(im, "shift out of range");
    bitfield(im, 2, rd, rn, shift, width - 1, is64);
}
void asrImm(Image& im, int rd, int rn, unsigned shift, bool is64) {
    unsigned width = is64 ? 64 : 32;
    if (shift >= width) return bad(im, "shift out of range");
    bitfield(im, 0, rd, rn, shift, width - 1, is64);
}
void sxtb(Image& im, int rd, int rn, bool is64) { bitfield(im, 0, rd, rn, 0, 7, is64); }
void sxth(Image& im, int rd, int rn, bool is64) { bitfield(im, 0, rd, rn, 0, 15, is64); }
void sxtw(Image& im, int rd, int rn) { bitfield(im, 0, rd, rn, 0, 31, true); }
void uxtb(Image& im, int rd, int rn) { bitfield(im, 2, rd, rn, 0, 7, false); }
void uxth(Image& im, int rd, int rn) { bitfield(im, 2, rd, rn, 0, 15, false); }

// ---- conditional select
void csel(Image& im, int rd, int rn, int rm, int cond, bool is64) { condSelect(im, 0, rd, rn, rm, cond, is64); }
void csinc(Image& im, int rd, int rn, int rm, int cond, bool is64) { condSelect(im, 1, rd, rn, rm, cond, is64); }
void cset(Image& im, int rd, int cond, bool is64) { csinc(im, rd, Zr, Zr, invert(cond), is64); }

// ---- loads and stores
void ldr(Image& im, int rt, int rn, int offset, int size) {
    int sz = sizeLog(size);
    if (sz < 0) return bad(im, "bad access size");
    lsOffset(im, sz, 0, 1, rt, rn, offset, size);
}
void ldrs(Image& im, int rt, int rn, int offset, int size, bool to64) {
    int sz = sizeLog(size);
    if (sz < 0 || sz > 2 || (size == 4 && !to64)) return bad(im, "bad sign-extending load");
    lsOffset(im, sz, 0, to64 ? 2 : 3, rt, rn, offset, size);
}
void str(Image& im, int rt, int rn, int offset, int size) {
    int sz = sizeLog(size);
    if (sz < 0) return bad(im, "bad access size");
    lsOffset(im, sz, 0, 0, rt, rn, offset, size);
}
void ldur(Image& im, int rt, int rn, int imm9, int size) {
    int sz = sizeLog(size);
    if (sz < 0 || imm9 < -256 || imm9 > 255) return bad(im, "bad unscaled load");
    lsUnscaled(im, sz, 0, 1, rt, rn, imm9, 0);
}
void stur(Image& im, int rt, int rn, int imm9, int size) {
    int sz = sizeLog(size);
    if (sz < 0 || imm9 < -256 || imm9 > 255) return bad(im, "bad unscaled store");
    lsUnscaled(im, sz, 0, 0, rt, rn, imm9, 0);
}
void ldrIndexed(Image& im, int rt, int rn, int imm9, int size, bool pre) {
    int sz = sizeLog(size);
    if (sz < 0 || imm9 < -256 || imm9 > 255) return bad(im, "bad indexed load");
    lsUnscaled(im, sz, 0, 1, rt, rn, imm9, pre ? 3 : 1);
}
void strIndexed(Image& im, int rt, int rn, int imm9, int size, bool pre) {
    int sz = sizeLog(size);
    if (sz < 0 || imm9 < -256 || imm9 > 255) return bad(im, "bad indexed store");
    lsUnscaled(im, sz, 0, 0, rt, rn, imm9, pre ? 3 : 1);
}
void ldrR(Image& im, int rt, int rn, int rm, int size) {
    int sz = sizeLog(size);
    if (sz < 0) return bad(im, "bad access size");
    lsRegister(im, sz, 0, 1, rt, rn, rm);
}
void ldrswIndex(Image& im, int rt, int rn, int rm) { lsRegister(im, 2, 0, 2, rt, rn, rm, true); }
void strR(Image& im, int rt, int rn, int rm, int size) {
    int sz = sizeLog(size);
    if (sz < 0) return bad(im, "bad access size");
    lsRegister(im, sz, 0, 0, rt, rn, rm);
}
void ldp(Image& im, int rt, int rt2, int rn, int offset, int mode, bool is64) { pair(im, 1, rt, rt2, rn, offset, mode, is64); }
void stp(Image& im, int rt, int rt2, int rn, int offset, int mode, bool is64) { pair(im, 0, rt, rt2, rn, offset, mode, is64); }

void ldxr(Image& im, int rt, int rn, int size) { exclusive(im, size, 1, 31, 0, rt, rn); }
void ldaxr(Image& im, int rt, int rn, int size) { exclusive(im, size, 1, 31, 1, rt, rn); }
void stxr(Image& im, int ws, int rt, int rn, int size) { exclusive(im, size, 0, ws, 0, rt, rn); }
void stlxr(Image& im, int ws, int rt, int rn, int size) { exclusive(im, size, 0, ws, 1, rt, rn); }
// Load-acquire and store-release: the same class with o2 = 1 (bit 23), o0 = 1, Rs = Rt2 = 11111 (LDAR, STLR).
void ldar(Image& im, int rt, int rn, int size) {
    int sz = sizeLog(size);
    if (sz < 0) return bad(im, "bad ordered size");
    emit32(im, u(sz) << 30 | 8u << 24 | 1u << 23 | 1u << 22 | 31u << 16 | 1u << 15 | 31u << 10 | u(rn) << 5 | u(rt));
}
void stlr(Image& im, int rt, int rn, int size) {
    int sz = sizeLog(size);
    if (sz < 0) return bad(im, "bad ordered size");
    emit32(im, u(sz) << 30 | 8u << 24 | 1u << 23 | 31u << 16 | 1u << 15 | 31u << 10 | u(rn) << 5 | u(rt));
}
// DMB ISH: system instruction 1101010100 0 00 011 0011 CRm op2 11111, CRm = 1011 (inner shareable,
// loads and stores), op2 = 101.
void dmbIsh(Image& im) { emit32(im, 0xD5033BBFu); }

// ---- branches
// B: 0 00101 imm26; BL: 1 00101 imm26.
void bRel(Image& im, std::int32_t words) {
    if (words < -(1 << 25) || words >= (1 << 25)) return bad(im, "branch out of range");
    emit32(im, 0x14000000u | (static_cast<std::uint32_t>(words) & 0x3FFFFFFu));
}
void blRel(Image& im, std::int32_t words) {
    if (words < -(1 << 25) || words >= (1 << 25)) return bad(im, "branch out of range");
    emit32(im, 0x94000000u | (static_cast<std::uint32_t>(words) & 0x3FFFFFFu));
}
// B.cond: 0101010 0 imm19 0 cond. CBZ/CBNZ: sf 011010 op imm19 Rt.
void bCondRel(Image& im, int cond, std::int32_t words) {
    if (words < -(1 << 18) || words >= (1 << 18)) return bad(im, "conditional branch out of range");
    emit32(im, 0x54000000u | (static_cast<std::uint32_t>(words) & 0x7FFFFu) << 5 | u(cond));
}
void cbzRel(Image& im, int rt, std::int32_t words, bool is64) {
    if (words < -(1 << 18) || words >= (1 << 18)) return bad(im, "conditional branch out of range");
    emit32(im, (is64 ? 1u << 31 : 0) | 0x34000000u | (static_cast<std::uint32_t>(words) & 0x7FFFFu) << 5 | u(rt));
}
void cbnzRel(Image& im, int rt, std::int32_t words, bool is64) {
    if (words < -(1 << 18) || words >= (1 << 18)) return bad(im, "conditional branch out of range");
    emit32(im, (is64 ? 1u << 31 : 0) | 0x35000000u | (static_cast<std::uint32_t>(words) & 0x7FFFFu) << 5 | u(rt));
}
void b(Image& im, const std::string& label) {
    fixAt(im, FixKind::A64Jump26, label);
    emit32(im, 0x14000000u);
}
void bl(Image& im, const std::string& symbol) {
    fixAt(im, FixKind::A64Call26, symbol);
    emit32(im, 0x94000000u);
}
void bCond(Image& im, int cond, const std::string& label) {
    fixAt(im, FixKind::A64Branch19, label);
    emit32(im, 0x54000000u | u(cond));
}
void cbz(Image& im, int rt, const std::string& label, bool is64) {
    fixAt(im, FixKind::A64Branch19, label);
    emit32(im, (is64 ? 1u << 31 : 0) | 0x34000000u | u(rt));
}
void cbnz(Image& im, int rt, const std::string& label, bool is64) {
    fixAt(im, FixKind::A64Branch19, label);
    emit32(im, (is64 ? 1u << 31 : 0) | 0x35000000u | u(rt));
}
// BR, BLR, RET: 1101011 opc(4) 11111 000000 Rn 00000; opc 0000, 0001, 0010.
void br(Image& im, int rn) { emit32(im, 0xD61F0000u | u(rn) << 5); }
void blr(Image& im, int rn) { emit32(im, 0xD63F0000u | u(rn) << 5); }
void ret(Image& im, int rn) { emit32(im, 0xD65F0000u | u(rn) << 5); }

// ---- addresses: op immlo 10000 immhi Rd (op 0 ADR in bytes, 1 ADRP in pages).
void adrRel(Image& im, int rd, std::int32_t bytes) {
    if (bytes < -(1 << 20) || bytes >= (1 << 20)) return bad(im, "adr out of range");
    auto v = static_cast<std::uint32_t>(bytes);
    emit32(im, (v & 3u) << 29 | 0x10u << 24 | ((v >> 2) & 0x7FFFFu) << 5 | u(rd));
}
void adrpRel(Image& im, int rd, std::int32_t pages) {
    if (pages < -(1 << 20) || pages >= (1 << 20)) return bad(im, "adrp out of range");
    auto v = static_cast<std::uint32_t>(pages);
    emit32(im, 1u << 31 | (v & 3u) << 29 | 0x10u << 24 | ((v >> 2) & 0x7FFFFu) << 5 | u(rd));
}
void adrp(Image& im, int rd, const std::string& symbol) {
    fixAt(im, FixKind::A64AdrpHi21, symbol);
    emit32(im, 0x90000000u | u(rd));
}
void addLo12(Image& im, int rd, int rn, const std::string& symbol) {
    fixAt(im, FixKind::A64AddLo12, symbol);
    emit32(im, 0x91000000u | u(rn) << 5 | u(rd));
}
void ldrLo12(Image& im, int rt, int rn, const std::string& symbol, int size, bool signExtend) {
    int sz = sizeLog(size);
    if (sz < 0 || (signExtend && sz > 2)) return bad(im, "bad access size");
    static const FixKind kKind[4] = {FixKind::A64Ldst8, FixKind::A64Ldst16, FixKind::A64Ldst32, FixKind::A64Ldst64};
    fixAt(im, kKind[sz], symbol);
    lsScaled(im, sz, 0, signExtend ? 2 : 1, rt, rn, 0);
}
void leaTls(Image& im, int rd, int scratch, const std::string& symbol) {
    emit32(im, 0xD53BD040u | u(rd));  // mrs rd, tpidr_el0 (op0 3, op1 3, CRn 13, CRm 0, op2 2)
    fixAt(im, FixKind::A64TlsIeHi21, symbol);
    emit32(im, 0x90000000u | u(scratch));  // adrp
    fixAt(im, FixKind::A64TlsIeLo12, symbol);
    emit32(im, 0xF9400000u | u(scratch) << 5 | u(scratch));  // ldr (64-bit, unsigned offset)
    addReg(im, rd, rd, scratch);
}
void strLo12(Image& im, int rt, int rn, const std::string& symbol, int size) {
    int sz = sizeLog(size);
    if (sz < 0) return bad(im, "bad access size");
    static const FixKind kKind[4] = {FixKind::A64Ldst8, FixKind::A64Ldst16, FixKind::A64Ldst32, FixKind::A64Ldst64};
    fixAt(im, kKind[sz], symbol);
    lsScaled(im, sz, 0, 0, rt, rn, 0);
}

// ---- system: SVC 11010100 000 imm16 000 01; BRK 11010100 001 imm16 000 00; NOP is HINT #0.
void svc(Image& im, unsigned imm16) {
    if (imm16 > 0xFFFF) return bad(im, "svc immediate out of range");
    emit32(im, 0xD4000001u | imm16 << 5);
}
void brk(Image& im, unsigned imm16) {
    if (imm16 > 0xFFFF) return bad(im, "brk immediate out of range");
    emit32(im, 0xD4200000u | imm16 << 5);
}
void nop(Image& im) { emit32(im, 0xD503201Fu); }

// ---- floating point
void ldrF(Image& im, int ft, int rn, int offset, int size) {
    int sz = 0, lo = 0, so = 0;
    if (!fpForm(size, sz, lo, so)) return bad(im, "bad access size");
    lsOffset(im, sz, 1, lo, ft, rn, offset, size);
}
void strF(Image& im, int ft, int rn, int offset, int size) {
    int sz = 0, lo = 0, so = 0;
    if (!fpForm(size, sz, lo, so)) return bad(im, "bad access size");
    lsOffset(im, sz, 1, so, ft, rn, offset, size);
}
void ldrFR(Image& im, int ft, int rn, int rm, int size) {
    int sz = 0, lo = 0, so = 0;
    if (!fpForm(size, sz, lo, so)) return bad(im, "bad access size");
    lsRegister(im, sz, 1, lo, ft, rn, rm);
}
void strFR(Image& im, int ft, int rn, int rm, int size) {
    int sz = 0, lo = 0, so = 0;
    if (!fpForm(size, sz, lo, so)) return bad(im, "bad access size");
    lsRegister(im, sz, 1, so, ft, rn, rm);
}
void fadd(Image& im, int fd, int fn, int fm, bool dbl) { fp2(im, 2, fd, fn, fm, dbl); }
void fsub(Image& im, int fd, int fn, int fm, bool dbl) { fp2(im, 3, fd, fn, fm, dbl); }
void fmul(Image& im, int fd, int fn, int fm, bool dbl) { fp2(im, 0, fd, fn, fm, dbl); }
void fdiv(Image& im, int fd, int fn, int fm, bool dbl) { fp2(im, 1, fd, fn, fm, dbl); }
void fsqrt(Image& im, int fd, int fn, bool dbl) { fp1(im, dbl ? 1 : 0, 3, fd, fn); }
void fmovFp(Image& im, int fd, int fn, bool dbl) { fp1(im, dbl ? 1 : 0, 0, fd, fn); }
// FCMP: 000 11110 ftype 1 Rm 00 1000 Rn 00000.
void fcmp(Image& im, int fn, int fm, bool dbl) {
    emit32(im, 0xFu << 25 | (dbl ? 1u << 22 : 0) | 1u << 21 | u(fm) << 16 | 8u << 10 | u(fn) << 5);
}
// FCVT: one-source with opcode 0001 opc, opc the destination type (00 single, 01 double), ftype the source.
void fcvt(Image& im, int fd, int fn, bool toDouble) { fp1(im, toDouble ? 0 : 1, toDouble ? 5 : 4, fd, fn); }
// SCVTF: rmode 00 opcode 010; FCVTZS: rmode 11 opcode 000; FMOV to general: rmode 00 opcode 110;
// FMOV from general: opcode 111.
void scvtf(Image& im, int fd, int rn, bool dbl, bool is64) { fpInt(im, is64, dbl ? 1 : 0, 0, 2, fd, rn); }
void fcvtzs(Image& im, int rd, int fn, bool dbl, bool is64) { fpInt(im, is64, dbl ? 1 : 0, 3, 0, rd, fn); }
void fmovToGp(Image& im, int rd, int fn, bool dbl) { fpInt(im, dbl, dbl ? 1 : 0, 0, 6, rd, fn); }
void fmovFromGp(Image& im, int fd, int rn, bool dbl) { fpInt(im, dbl, dbl ? 1 : 0, 0, 7, fd, rn); }

}  // namespace arm64
}  // namespace okaycodegen
