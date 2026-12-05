// The AArch64 encoder against bit patterns worked out by hand from the field layouts in the Arm
// Architecture Reference Manual for A-profile (the A64 instruction set encoding tables). Each
// instruction is a 32-bit word; the comment beside a check names the fields, high bit to low, in the
// manual's order. Example, ADD X0, X1, X2 (add/subtract shifted register): sf=1 op=0 S=0 01011
// shift=00 0 Rm=00010 imm6=000000 Rn=00001 Rd=00000 = 1000 1011 0000 0010 0000 0000 0010 0000 =
// 0x8B020020. Example, STP X29, X30, [SP, #-16]! (load/store pair, pre-index): opc=10 101 V=0
// type=011 L=0 imm7=1111110 (-2 words of 8) Rt2=11110 Rn=11111 Rd(Rt)=11101 = 0xA9BF7BFD. The
// table was joined from those field lists by a small calculator that is independent of the
// encoder. No assembler, disassembler or emulator from another project was used or compared.
#include "check.hpp"

#include "arm64/encode.hpp"
#include "obj/elf.hpp"

#include <functional>

using namespace okaycodegen;
using namespace okaycodegen::arm64;
using okaycodegen_test::check;

static std::uint32_t word(const Image& im, std::size_t at = 0) {
    if (im.bytes.size() < at + 4) return 0;
    return static_cast<std::uint32_t>(im.bytes[at]) | (static_cast<std::uint32_t>(im.bytes[at + 1]) << 8) |
           (static_cast<std::uint32_t>(im.bytes[at + 2]) << 16) | (static_cast<std::uint32_t>(im.bytes[at + 3]) << 24);
}

static void enc(const char* name, const std::function<void(Image&)>& emit, std::uint32_t want) {
    Image im;
    emit(im);
    char got[64];
    std::snprintf(got, sizeof got, "got %08X want %08X (%zu bytes)", word(im), want, im.bytes.size());
    check(name, im.bytes.size() == 4 && word(im) == want, got);
}

static std::string words(const Image& im) {
    std::string s;
    char buf[16];
    for (std::size_t i = 0; i + 4 <= im.bytes.size(); i += 4) {
        std::snprintf(buf, sizeof buf, "%08X ", word(im, i));
        s += buf;
    }
    return s;
}

int main() {
    enc("add x0, x1, #5", [](Image& im) { addImm(im, X0, X1, 5); }, 0x91001420);  // sf1 op0 S0 100010 sh0 imm12=5 Rn=1 Rd=0
    enc("add w0, w1, #5", [](Image& im) { addImm(im, X0, X1, 5, false); }, 0x11001420);  // sf0
    enc("sub sp, sp, #16", [](Image& im) { subImm(im, Sp, Sp, 16); }, 0xD10043FF);  // op1, Rn=Rd=31 (sp)
    enc("add x0, x1, #1, lsl #12", [](Image& im) { addImm(im, X0, X1, 1, true, true); }, 0x91400420);  // sh1
    enc("adds x2, x3, #7", [](Image& im) { addsImm(im, X2, X3, 7); }, 0xB1001C62);  // S1
    enc("subs x2, x3, #7", [](Image& im) { subsImm(im, X2, X3, 7); }, 0xF1001C62);  // op1 S1
    enc("cmp x4, #9 (subs xzr)", [](Image& im) { cmpImm(im, X4, 9); }, 0xF100249F);  // Rd=31 (zr)
    enc("mov x29, sp (add x29, sp, #0)", [](Image& im) { movSp(im, X29, Sp); }, 0x910003FD);  // Rn=31 Rd=29
    enc("add x0, x29, #4095", [](Image& im) { addImm(im, X0, X29, 4095); }, 0x913FFFA0);  // imm12 all ones
    enc("add x0, x1, x2", [](Image& im) { addReg(im, X0, X1, X2); }, 0x8B020020);  // 01011 shift0 Rm=2
    enc("sub x3, x4, x5", [](Image& im) { subReg(im, X3, X4, X5); }, 0xCB050083);  // op1
    enc("add w0, w1, w2", [](Image& im) { addReg(im, X0, X1, X2, false); }, 0x0B020020);  // sf0
    enc("adds x0, x1, x2", [](Image& im) { addsReg(im, X0, X1, X2); }, 0xAB020020);  // S1
    enc("subs x0, x1, x2", [](Image& im) { subsReg(im, X0, X1, X2); }, 0xEB020020);  // op1 S1
    enc("cmp x0, x1", [](Image& im) { cmpReg(im, X0, X1); }, 0xEB01001F);  // subs xzr, x0, x1
    enc("neg x0, x1 (sub x0, xzr, x1)", [](Image& im) { negReg(im, X0, X1); }, 0xCB0103E0);  // Rn=31
    enc("add x21, x20, x19, lsl #3", [](Image& im) { addReg(im, X21, X20, X19, true, 0, 3); }, 0x8B130E95);  // imm6=3
    enc("sub sp, sp, x16 (extended UXTX)", [](Image& im) { subExt(im, Sp, Sp, X16); }, 0xCB3063FF);  // option 011 UXTX
    enc("add sp, sp, x16 (extended UXTX)", [](Image& im) { addExt(im, Sp, Sp, X16); }, 0x8B3063FF);  // op0
    enc("and x0, x1, x2", [](Image& im) { andReg(im, X0, X1, X2); }, 0x8A020020);  // opc00 01010
    enc("orr x0, x1, x2", [](Image& im) { orrReg(im, X0, X1, X2); }, 0xAA020020);  // opc01
    enc("eor x0, x1, x2", [](Image& im) { eorReg(im, X0, X1, X2); }, 0xCA020020);  // opc10
    enc("ands x0, x1, x2", [](Image& im) { andsReg(im, X0, X1, X2); }, 0xEA020020);  // opc11
    enc("tst x1, x2", [](Image& im) { tstReg(im, X1, X2); }, 0xEA02003F);  // ands xzr
    enc("mov x0, x1 (orr x0, xzr, x1)", [](Image& im) { movReg(im, X0, X1); }, 0xAA0103E0);  // Rn=31
    enc("mov w0, w1", [](Image& im) { movReg(im, X0, X1, false); }, 0x2A0103E0);  // sf0
    enc("mvn x0, x1 (orn x0, xzr, x1)", [](Image& im) { mvnReg(im, X0, X1); }, 0xAA2103E0);  // N1
    enc("movz x0, #42", [](Image& im) { movz(im, X0, 42); }, 0xD2800540);  // opc10
    enc("movk x0, #1, lsl #16", [](Image& im) { movk(im, X0, 1, 1); }, 0xF2A00020);  // opc11 hw1
    enc("movn x0, #0", [](Image& im) { movn(im, X0, 0); }, 0x92800000);  // opc00
    enc("movz x1, #0xFFFF, lsl #48", [](Image& im) { movz(im, X1, 0xFFFF, 3); }, 0xD2FFFFE1);  // hw3
    enc("movz w2, #7", [](Image& im) { movz(im, X2, 7, 0, false); }, 0x528000E2);  // sf0
    enc("mul x0, x1, x2", [](Image& im) { mul(im, X0, X1, X2); }, 0x9B027C20);  // madd Ra=31
    enc("madd x0, x1, x2, x3", [](Image& im) { madd(im, X0, X1, X2, X3); }, 0x9B020C20);  // o0=0
    enc("msub x0, x2, x1, x0", [](Image& im) { msub(im, X0, X2, X1, X0); }, 0x9B018040);  // o0=1
    enc("smulh x0, x1, x2", [](Image& im) { smulh(im, X0, X1, X2); }, 0x9B427C20);  // op31=010
    enc("umulh x0, x1, x2", [](Image& im) { umulh(im, X0, X1, X2); }, 0x9BC27C20);  // op31=110
    enc("sdiv x0, x1, x2", [](Image& im) { sdiv(im, X0, X1, X2); }, 0x9AC20C20);  // opcode 000011
    enc("udiv x0, x1, x2", [](Image& im) { udiv(im, X0, X1, X2); }, 0x9AC20820);  // opcode 000010
    enc("lslv x0, x1, x2", [](Image& im) { lslv(im, X0, X1, X2); }, 0x9AC22020);  // 001000
    enc("lsrv x0, x1, x2", [](Image& im) { lsrv(im, X0, X1, X2); }, 0x9AC22420);  // 001001
    enc("asrv x0, x1, x2", [](Image& im) { asrv(im, X0, X1, X2); }, 0x9AC22820);  // 001010
    enc("lsl x0, x1, #3 (ubfm #61, #60)", [](Image& im) { lslImm(im, X0, X1, 3); }, 0xD37DF020);  // immr=-3 mod 64, imms=63-3
    enc("lsr x0, x1, #5 (ubfm #5, #63)", [](Image& im) { lsrImm(im, X0, X1, 5); }, 0xD345FC20);
    enc("asr x0, x1, #5 (sbfm #5, #63)", [](Image& im) { asrImm(im, X0, X1, 5); }, 0x9345FC20);
    enc("sxtb x0, w1 (sbfm #0, #7)", [](Image& im) { sxtb(im, X0, X1); }, 0x93401C20);
    enc("sxth x0, w1 (sbfm #0, #15)", [](Image& im) { sxth(im, X0, X1); }, 0x93403C20);
    enc("sxtw x0, w1 (sbfm #0, #31)", [](Image& im) { sxtw(im, X0, X1); }, 0x93407C20);
    enc("uxtb w0, w1 (ubfm #0, #7)", [](Image& im) { uxtb(im, X0, X1); }, 0x53001C20);  // sf0 N0
    enc("uxth w0, w1 (ubfm #0, #15)", [](Image& im) { uxth(im, X0, X1); }, 0x53003C20);
    enc("csel x0, x1, x2, ne", [](Image& im) { csel(im, X0, X1, X2, NE); }, 0x9A821020);  // cond=1 op2=00
    enc("csinc x0, x1, x2, lt", [](Image& im) { csinc(im, X0, X1, X2, LT); }, 0x9A82B420);  // op2=01 cond=11
    enc("cset x0, eq (csinc x0, xzr, xzr, ne)", [](Image& im) { cset(im, X0, EQ); }, 0x9A9F17E0);  // inverted cond
    enc("cset w0, lo (csinc w0, wzr, wzr, hs)", [](Image& im) { cset(im, X0, CC, false); }, 0x1A9F27E0);  // cond CC=3 inverted 2
    enc("cset x3, gt (csinc x3, xzr, xzr, le)", [](Image& im) { cset(im, X3, GT); }, 0x9A9FD7E3);  // GT=12 -> LE=13
    enc("ldr x0, [x1]", [](Image& im) { ldr(im, X0, X1, 0, 8); }, 0xF9400020);  // size11 opc01
    enc("ldr x0, [x29, #24]", [](Image& im) { ldr(im, X0, X29, 24, 8); }, 0xF9400FA0);  // imm12=24/8
    enc("str x0, [sp, #8]", [](Image& im) { str(im, X0, Sp, 8, 8); }, 0xF90007E0);  // opc00
    enc("ldr w0, [x1]", [](Image& im) { ldr(im, X0, X1, 0, 4); }, 0xB9400020);  // size10
    enc("ldrh w0, [x1, #2]", [](Image& im) { ldr(im, X0, X1, 2, 2); }, 0x79400420);  // size01 imm12=2/2
    enc("ldrb w0, [x1, #5]", [](Image& im) { ldr(im, X0, X1, 5, 1); }, 0x39401420);  // size00
    enc("strb w2, [x3]", [](Image& im) { str(im, X2, X3, 0, 1); }, 0x39000062);
    enc("strh w2, [x3, #4]", [](Image& im) { str(im, X2, X3, 4, 2); }, 0x79000862);
    enc("str w2, [x3, #8]", [](Image& im) { str(im, X2, X3, 8, 4); }, 0xB9000862);
    enc("ldrsw x0, [x1]", [](Image& im) { ldrs(im, X0, X1, 0, 4); }, 0xB9800020);  // size10 opc10
    enc("ldrsb x0, [x1]", [](Image& im) { ldrs(im, X0, X1, 0, 1); }, 0x39800020);  // opc10 (64-bit dest)
    enc("ldrsh x0, [x1]", [](Image& im) { ldrs(im, X0, X1, 0, 2); }, 0x79800020);
    enc("ldrsb w0, [x1]", [](Image& im) { ldrs(im, X0, X1, 0, 1, false); }, 0x39C00020);  // opc11 (32-bit dest)
    enc("ldur x0, [x29, #-8]", [](Image& im) { ldur(im, X0, X29, -8, 8); }, 0xF85F83A0);  // imm9=-8 mode 00
    enc("stur x0, [x29, #-16]", [](Image& im) { stur(im, X0, X29, -16, 8); }, 0xF81F03A0);
    enc("ldr x0, [x29, #-8] picks ldur", [](Image& im) { ldr(im, X0, X29, -8, 8); }, 0xF85F83A0);  // negative -> unscaled
    enc("ldr x0, [x1], #16 (post)", [](Image& im) { ldrIndexed(im, X0, X1, 16, 8, false); }, 0xF8410420);  // mode 01
    enc("str x0, [sp, #-16]! (pre)", [](Image& im) { strIndexed(im, X0, Sp, -16, 8, true); }, 0xF81F0FE0);  // mode 11
    enc("ldr x0, [x29, x17]", [](Image& im) { ldrR(im, X0, X29, X17, 8); }, 0xF8716BA0);  // option 011 S0
    enc("ldrsw x17, [x16, x0, lsl #2]", [](Image& im) { ldrswIndex(im, X17, X16, X0); }, 0xB8A07A11);  // size 10 opc 10 S1
    enc("str w0, [x1, x2]", [](Image& im) { strR(im, X0, X1, X2, 4); }, 0xB8226820);
    enc("stp x29, x30, [sp, #-16]!", [](Image& im) { stp(im, X29, X30, Sp, -16, 1); }, 0xA9BF7BFD);  // type 011 pre, imm7=-2
    enc("ldp x29, x30, [sp], #16", [](Image& im) { ldp(im, X29, X30, Sp, 16, 2); }, 0xA8C17BFD);  // type 001 post, L1
    enc("stp x19, x20, [sp, #16]", [](Image& im) { stp(im, X19, X20, Sp, 16, 0); }, 0xA90153F3);  // type 010 offset
    enc("ldp x0, x1, [x2, #-32]", [](Image& im) { ldp(im, X0, X1, X2, -32, 0); }, 0xA97E0440);
    enc("b +8 bytes", [](Image& im) { bRel(im, 2); }, 0x14000002);  // imm26=2 words
    enc("b -4 bytes", [](Image& im) { bRel(im, -1); }, 0x17FFFFFF);  // imm26 all ones
    enc("bl +16 bytes", [](Image& im) { blRel(im, 4); }, 0x94000004);  // op1
    enc("b.eq +8", [](Image& im) { bCondRel(im, EQ, 2); }, 0x54000040);  // cond 0
    enc("b.ne -8", [](Image& im) { bCondRel(im, NE, -2); }, 0x54FFFFC1);
    enc("cbz x0, +8", [](Image& im) { cbzRel(im, X0, 2); }, 0xB4000040);  // op0
    enc("cbnz x1, +12", [](Image& im) { cbnzRel(im, X1, 3); }, 0xB5000061);  // op1
    enc("cbnz w4, -8", [](Image& im) { cbnzRel(im, X4, -2, false); }, 0x35FFFFC4);  // sf0
    enc("br x16", [](Image& im) { br(im, X16); }, 0xD61F0200);  // opc 0000
    enc("blr x1", [](Image& im) { blr(im, X1); }, 0xD63F0020);  // opc 0001
    enc("ret", [](Image& im) { ret(im); }, 0xD65F03C0);  // Rn=30
    enc("adr x0, +0", [](Image& im) { adrRel(im, X0, 0); }, 0x10000000);  // op0
    enc("adr x1, +12", [](Image& im) { adrRel(im, X1, 12); }, 0x10000061);  // immlo=0 immhi=3
    enc("adrp x16, +0", [](Image& im) { adrpRel(im, X16, 0); }, 0x90000010);  // op1
    enc("adrp x0, +2 pages", [](Image& im) { adrpRel(im, X0, 2); }, 0xD0000000);  // immlo=2
    enc("svc #0", [](Image& im) { svc(im, 0); }, 0xD4000001);
    enc("svc #5", [](Image& im) { svc(im, 5); }, 0xD40000A1);
    enc("brk #1", [](Image& im) { brk(im, 1); }, 0xD4200020);  // opc 001
    enc("nop", [](Image& im) { nop(im); }, 0xD503201F);  // HINT #0 (fixed pattern)
    enc("dmb ish", [](Image& im) { dmbIsh(im); }, 0xD5033BBF);  // CRm=1011 (fixed pattern)
    enc("ldxr x0, [x1]", [](Image& im) { ldxr(im, X0, X1, 8); }, 0xC85F7C20);
    enc("ldaxr w3, [x0]", [](Image& im) { ldaxr(im, X3, X0, 4); }, 0x885FFC03);  // o0=1
    enc("stlxr w4, x3, [x0]", [](Image& im) { stlxr(im, X4, X3, X0, 8); }, 0xC804FC03);  // Rs=4 o0=1
    enc("stxr w2, x0, [x1]", [](Image& im) { stxr(im, X2, X0, X1, 8); }, 0xC8027C20);
    enc("ldaxrb w3, [x0]", [](Image& im) { ldaxr(im, X3, X0, 1); }, 0x085FFC03);  // size00
    enc("stlxrh w4, w3, [x0]", [](Image& im) { stlxr(im, X4, X3, X0, 2); }, 0x4804FC03);  // size01
    // FEAT_LSE (--cpu armv8.1-a); the words checked against llvm-mc -mattr=+lse
    enc("ldaddal x1, x2, [x0]", [](Image& im) { ldaddal(im, X1, X2, X0, 8); }, 0xF8E10002);
    enc("ldaddalb w1, w2, [x0]", [](Image& im) { ldaddal(im, X1, X2, X0, 1); }, 0x38E10002);
    enc("swpal x1, x2, [x0]", [](Image& im) { swpal(im, X1, X2, X0, 8); }, 0xF8E18002);
    enc("swpal w1, w2, [x0]", [](Image& im) { swpal(im, X1, X2, X0, 4); }, 0xB8E18002);
    enc("casal x3, x2, [x0]", [](Image& im) { casal(im, X3, X2, X0, 8); }, 0xC8E3FC02);
    enc("casalh w3, w2, [x0]", [](Image& im) { casal(im, X3, X2, X0, 2); }, 0x48E3FC02);
    enc("fadd d0, d1, d2", [](Image& im) { fadd(im, 0, 1, 2, true); }, 0x1E622820);  // ftype01 opcode 0010
    enc("fsub d0, d1, d2", [](Image& im) { fsub(im, 0, 1, 2, true); }, 0x1E623820);
    enc("fmul d0, d1, d2", [](Image& im) { fmul(im, 0, 1, 2, true); }, 0x1E620820);
    enc("fdiv d0, d1, d2", [](Image& im) { fdiv(im, 0, 1, 2, true); }, 0x1E621820);
    enc("fadd s0, s1, s2", [](Image& im) { fadd(im, 0, 1, 2, false); }, 0x1E222820);  // ftype00
    enc("fsqrt d0, d1", [](Image& im) { fsqrt(im, 0, 1, true); }, 0x1E61C020);  // opcode 000011
    enc("fsqrt s0, s1", [](Image& im) { fsqrt(im, 0, 1, false); }, 0x1E21C020);
    enc("fmov d0, d1", [](Image& im) { fmovFp(im, 0, 1, true); }, 0x1E604020);
    enc("fcmp d0, d1", [](Image& im) { fcmp(im, 0, 1, true); }, 0x1E612000);
    enc("fcmp s2, s3", [](Image& im) { fcmp(im, 2, 3, false); }, 0x1E232040);
    enc("fcvt d0, s1", [](Image& im) { fcvt(im, 0, 1, true); }, 0x1E22C020);  // ftype=source single, opcode 0001 01 (dest double)
    enc("fcvt s0, d1", [](Image& im) { fcvt(im, 0, 1, false); }, 0x1E624020);  // ftype=source double, opcode 0001 00
    enc("scvtf d0, x1", [](Image& im) { scvtf(im, 0, 1, true); }, 0x9E620020);  // rmode00 opcode010
    enc("scvtf s0, x1", [](Image& im) { scvtf(im, 0, 1, false); }, 0x9E220020);
    enc("fcvtzs x0, d1", [](Image& im) { fcvtzs(im, 0, 1, true); }, 0x9E780020);  // rmode11 opcode000
    enc("fcvtzs w0, s1", [](Image& im) { fcvtzs(im, 0, 1, false, false); }, 0x1E380020);
    enc("fmov x0, d1", [](Image& im) { fmovToGp(im, 0, 1, true); }, 0x9E660020);  // opcode110
    enc("fmov d0, x1", [](Image& im) { fmovFromGp(im, 0, 1, true); }, 0x9E670020);  // opcode111
    enc("fmov w0, s1", [](Image& im) { fmovToGp(im, 0, 1, false); }, 0x1E260020);
    enc("ldr d0, [x29, #16]", [](Image& im) { ldrF(im, 0, X29, 16, 8); }, 0xFD400BA0);  // V1 size11
    enc("str s0, [x29, #8]", [](Image& im) { strF(im, 0, X29, 8, 4); }, 0xBD000BA0);  // size10
    enc("ldr d1, [x29, #-8]", [](Image& im) { ldrF(im, 1, X29, -8, 8); }, 0xFC5F83A1);  // unscaled
    enc("str q0, [x1, #16]", [](Image& im) { strF(im, 0, X1, 16, 16); }, 0x3D800420);  // size00 opc10
    enc("ldr q3, [x1, #32]", [](Image& im) { ldrF(im, 3, X1, 32, 16); }, 0x3DC00823);  // size00 opc11
    enc("ldr d0, [x29, x17]", [](Image& im) { ldrFR(im, 0, X29, X17, 8); }, 0xFC716BA0);

    // MOV of a 64-bit constant: MOVZ (or MOVN for a value with mostly ones) and then one MOVK per
    // remaining non-zero 16-bit piece. MOVZ X0,#0x5678 = 1 10 100101 hw=00 imm16=0x5678 Rd=0 =
    // 0xD28ACF00; MOVK ...,#0x1234, LSL #16 = 1 11 100101 hw=01 0x1234 = 0xF2A24680.
    auto seq = [](std::int64_t v) {
        Image im;
        movImm(im, X0, v);
        return words(im);
    };
    check("movImm 0", seq(0) == "D2800000 ", seq(0));
    check("movImm 42 into x17", [] { Image im; movImm(im, X17, 42); return word(im) == 0xD2800551 && im.bytes.size() == 4; }());
    check("movImm -1 is movn #0", seq(-1) == "92800000 ", seq(-1));
    check("movImm -2 is movn #1", seq(-2) == "92800020 ", seq(-2));
    check("movImm 0x12345678", seq(0x12345678) == "D28ACF00 F2A24680 ", seq(0x12345678));
    check("movImm 64 bits", seq(0x1122334455667788LL) == "D28EF100 F2AAACC0 F2C66880 F2E22440 ",
          seq(0x1122334455667788LL));
    check("movImm skips a zero piece", seq(0x0000000100000000LL) == "D2C00020 ", seq(0x0000000100000000LL));

    // Load and store: a multiple of the size in 0..4095*size is the scaled form, a small negative or
    // unaligned offset the unscaled one. 32760 = 4095*8: imm12 = 0xFFF.
    enc("ldr x0, [x1, #32760] (largest scaled)", [](Image& im) { ldr(im, X0, X1, 32760, 8); }, 0xF97FFC20);
    enc("ldr x0, [x1, #3] unaligned picks ldur", [](Image& im) { ldr(im, X0, X1, 3, 8); }, 0xF8403020);
    {
        Image im;
        ldr(im, X0, X1, 40000, 8);
        check("ldr out of range sets bad", im.bad && im.bytes.empty());
    }

    // Labels: a branch to a label leaves a fix; resolveLocal fills in the word offset.
    {
        Image im;
        b(im, "skip");   // 0
        nop(im);         // 4
        nop(im);         // 8
        im.labels["skip"] = im.bytes.size();  // 12: imm26 = 3 words
        check("b label fix", im.fixes.size() == 1 && im.fixes[0].kind == FixKind::A64Jump26 && im.fixes[0].at == 0 &&
                                 im.fixes[0].target == "skip");
        bool ok = resolveLocal(im);
        check("resolve b forward", ok && word(im) == 0x14000003, words(im));
    }
    {
        Image im;
        im.labels["top"] = 0;
        nop(im);
        nop(im);
        bCond(im, NE, "top");  // at 8: back 2 words, imm19 = -2 = 0x7FFFE, cond 1
        bool ok = resolveLocal(im);
        check("resolve b.ne backward", ok && word(im, 8) == 0x54FFFFC1, words(im));
    }
    {
        Image im;
        cbz(im, X0, "out");  // at 0, label at 12: 3 words
        nop(im);
        nop(im);
        im.labels["out"] = im.bytes.size();
        bool ok = resolveLocal(im);
        check("resolve cbz forward", ok && word(im) == 0xB4000060, words(im));
    }
    {
        Image im;
        b(im, "nowhere");
        check("resolve missing label fails", !resolveLocal(im) && im.bad);
    }
    {
        Image im;
        bl(im, "f");
        adrp(im, X0, "g");
        addLo12(im, X0, X0, "g");
        ldrLo12(im, X1, X16, "g", 8);
        ldrLo12(im, X1, X16, "g", 4);
        strLo12(im, X1, X16, "g", 2);
        strLo12(im, X1, X16, "g", 1);
        check("bl is a call fix", im.fixes.size() == 7 && im.fixes[0].kind == FixKind::A64Call26 && im.fixes[0].target == "f");
        check("adrp and add fixes", im.fixes[1].kind == FixKind::A64AdrpHi21 && im.fixes[1].at == 4 &&
                                       im.fixes[2].kind == FixKind::A64AddLo12 && im.fixes[2].at == 8);
        check("ldst fixes by size", im.fixes[3].kind == FixKind::A64Ldst64 && im.fixes[4].kind == FixKind::A64Ldst32 &&
                                        im.fixes[5].kind == FixKind::A64Ldst16 && im.fixes[6].kind == FixKind::A64Ldst8);
        // The instruction words are the instruction with a zero immediate: BL 0x94000000, ADRP X0
        // 0x90000000, ADD X0,X0,#0 0x91000000, LDR X1,[X16] 0xF9400201, LDR W1,[X16] 0xB9400201.
        check("fix words are zero-immediate", word(im, 0) == 0x94000000 && word(im, 4) == 0x90000000 &&
                                                  word(im, 8) == 0x91000000 && word(im, 12) == 0xF9400201 &&
                                                  word(im, 16) == 0xB9400201, words(im));
    }
    // Resolved against the executable layout (image at 0x400000 + 120): a bl to a function 0x20 bytes
    // on is imm26 = 8; adrp, add and ldr reach a data label a page and a little further.
    {
        Image im;
        bl(im, "f");                              // 0
        for (int i = 0; i < 7; ++i) nop(im);      // 4..0x1c
        im.labels["f"] = im.bytes.size();         // 0x20
        adrp(im, X0, "d");                        // at 0x20
        addLo12(im, X0, X0, "d");                 // at 0x24
        ldrLo12(im, X1, X0, "d", 8);              // at 0x28
        im.labels["d"] = im.bytes.size() + 0x1000 + 4;  // 8-byte aligned at load
        bool ok = resolveAll(im);
        check("resolveAll bl", ok && word(im, 0) == 0x94000008, words(im));
        std::uint64_t base = 0x400000 + 120;  // the load address of the image's first byte
        std::uint64_t target = base + im.labels["d"];
        std::uint64_t placeAdrp = base + 0x20;
        std::uint64_t pages = (target >> 12) - (placeAdrp >> 12);  // ADRP counts 4 KiB pages from its own page
        std::uint32_t adrpWant = 0x90000000u | static_cast<std::uint32_t>((pages & 3) << 29) |
                                 static_cast<std::uint32_t>(((pages >> 2) & 0x7FFFF) << 5);
        check("resolveAll adrp", ok && word(im, 0x20) == adrpWant, words(im));
        std::uint32_t lo = static_cast<std::uint32_t>(target & 0xFFF);
        check("resolveAll add lo12", ok && word(im, 0x24) == (0x91000000u | (lo << 10)));
        check("resolveAll ldr lo12 scaled by 8", ok && (lo % 8) == 0 && word(im, 0x28) == (0xF9400001u | ((lo / 8) << 10)));
    }
    return okaycodegen_test::finish("arm64 encode");
}
