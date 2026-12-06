// x86-64 SSE2 selection of the vector instructions (design note 61); see x64/vector.hpp. Every form here is SSE2: an
// operation SSE2 has no instruction for is a short sequence of SSE2 instructions (a 32-bit multiply from PMULUDQ, an
// unsigned compare from a signed one on numbers with the top bit flipped) or, where even that does not exist (8-bit
// shifts and multiplies, 64-bit multiplies, compares, minimum and maximum, the 64-bit float conversions), one lane after
// another through the general registers ("the lane path"): the same results, slower. Design note 61 lists which.
#include "x64/vector.hpp"

#include "ir/cpu_features.hpp"
#include "x64/encode.hpp"

#include <cstdint>
#include <string>

namespace okaycodegen {
namespace x64 {
namespace {

using V = Inst::VecOp;

class Sel {
public:
    Sel(Image& im, const Inst& in, const VecEnv& env) : im_(im), in_(in), env_(env) {}

    void run() {
        switch (in_.vop) {
        case V::Load: return load();
        case V::Store: return store();
        case V::Mov: {
            const int acc = dstHome() >= 0 ? dstHome() : 0;
            copyTo(in_.a, acc);
            return put(acc);
        }
        case V::Zero: {
            const int acc = dstHome() >= 0 ? dstHome() : 0;
            zero(acc);
            return put(acc);
        }
        case V::Splat: return splat();  // dup-allow: one dispatch per target over the same IR vector operations; each target's functions differ
        case V::Lanes: return lanesFromScalars();
        case V::Extract: return extract();
        case V::Insert: return insert();
        case V::Add: case V::Sub: case V::Mul: case V::Div: return arith();
        case V::Min: case V::Max: return minMax();
        case V::And: return bin("pand", 0x66, 0xDB, in_.a, in_.b);
        case V::Or: return bin("por", 0x66, 0xEB, in_.a, in_.b);
        case V::Xor: return bin("pxor", 0x66, 0xEF, in_.a, in_.b);
        case V::AndNot: return bin("pandn", 0x66, 0xDF, in_.b, in_.a);  // PANDN: dst = ~dst & src, so b first
        case V::Not: {
            const int acc = accFor(in_.a, Operand::none());
            copyTo(in_.a, acc);
            ones(1);
            p66("pxor", 0xEF, acc, 1);
            return put(acc);
        }
        case V::Neg: return negate();
        case V::Abs: return absolute();
        case V::Sqrt: {
            const int acc = dstHome() >= 0 ? dstHome() : 0;
            const int a = get(in_.a, 1);
            op(w() == 4 ? "sqrtps" : "sqrtpd", w() == 4 ? 0 : 0x66, 0x51, acc, a);
            return put(acc);
        }
        case V::Eq: case V::Ne: case V::Lt: case V::Le: case V::Gt: case V::Ge: return compare();
        case V::Shl: case V::Shr: return shift();
        case V::Shuffle: return shuffle();  // dup-allow: the same IR operations dispatched per target (see Splat above)
        case V::Sum: return sum();
        case V::Any: case V::All: return anyAll();
        case V::ToFloat: return toFloat();
        case V::ToInt: return toInt();
        }
    }

private:
    Image& im_;
    const Inst& in_;
    const VecEnv& env_;

    int w() const { return in_.extra == 1 || in_.extra == 2 || in_.extra == 8 ? in_.extra : 4; }
    // SSE4.1 and SSE4.2 forms (design note 74), only when the program is built for a CPU that has them (--cpu
    // x86-64-v2 and above): the default output stays SSE2.
    static bool sse41() { return targetCpu().sse41; }
    static bool sse42() { return targetCpu().sse42; }
    int lanes() const { return 16 / w(); }

    // ---- encodings (Intel SDM vol. 2)
    void op(const char* name, int prefix, int opcode, int reg, int rm) { sse(im_, name, prefix, opcode, reg, rm); }
    void p66(const char* name, int opcode, int reg, int rm) { op(name, 0x66, opcode, reg, rm); }
    // 66 [REX] 0F 38 opcode /r: the SSSE3, SSE4.1 and SSE4.2 packed integer instructions (Intel SDM vol. 2, opcode map
    // table A-4), register to register
    void p38(const char* name, int opcode, int reg, int rm) {
        note(im_, [&] { return std::string(name) + " xmm" + std::to_string(reg) + ", xmm" + std::to_string(rm); });
        u8(im_, 0x66);
        const int rex = 0x40 | ((reg & 8) ? 4 : 0) | ((rm & 8) ? 1 : 0);
        if (rex != 0x40) u8(im_, static_cast<unsigned>(rex));
        u8(im_, 0x0F);
        u8(im_, 0x38);
        u8(im_, static_cast<unsigned>(opcode));
        u8(im_, modrm(3, reg & 7, rm & 7));
    }
    // dst = first <op> second with a 0F 38 instruction
    void bin38(const char* name, int opcode, const Operand& first, const Operand& second) {
        const int acc = accFor(first, second);
        copyTo(first, acc);
        const int b = get(second, 1);
        p38(name, opcode, acc, b);
        put(acc);
    }
    void imm8(int v) { u8(im_, static_cast<unsigned>(v) & 0xffu); }
    void mov(int dst, int src) {
        if (dst != src) movaps(im_, dst, src);
    }
    void ones(int x) { p66("pcmpeqd", 0x76, x, x); }
    void zero(int x) { p66("pxor", 0xEF, x, x); }
    // 66 0F 71/72/73 /ext ib: the shifts by a constant (ext 2 right logical, 4 right arithmetic, 6 left; 73 /3 and /7
    // shift the whole register by bytes)
    void shiftImm(const char* name, int opcode, int ext, int x, int count) {
        op(name, 0x66, opcode, ext, x);
        imm8(count);
    }
    void pshufd(int d, int s, int imm) {
        p66("pshufd", 0x70, d, s);
        imm8(imm);
    }
    void loadFrame(int x, int disp) { sseMem(im_, "movups", 0, 0x10, x, Rbp, disp); }
    void storeFrame(int x, int disp) { sseMem(im_, "movups (store)", 0, 0x11, x, Rbp, disp); }
    // movd xmm, r32 (66 0F 6E) and movd r32, xmm (66 0F 7E); with REX.W the 64-bit movq
    void toXmm(int x, int gp, bool q) { sse(im_, q ? "movq" : "movd", 0x66, 0x6E, x, gp, false, true, q); }
    void fromXmm(int gp, int x, bool q) { sse(im_, q ? "movq" : "movd", 0x66, 0x7E, x, gp, false, true, q); }
    // A vector of `width`-byte lanes each `bits` (a 32-bit pattern), built in x through eax.
    void splatBits(int x, std::uint32_t bits) {
        movImm(im_, Rax, static_cast<std::int64_t>(bits));
        toXmm(x, Rax, false);
        pshufd(x, x, 0);
    }

    // ---- where values are
    int home(const Operand& o) const { return o.kind == Operand::Kind::Reg ? env_.xmmHome(o.reg) : -1; }
    int dstHome() const { return in_.dst >= 0 ? env_.xmmHome(in_.dst) : -1; }
    // The register that holds vector o: its home, or `scratch` loaded from its slot.
    int get(const Operand& o, int scratch) {
        const int h = home(o);
        if (h >= 0) return h;
        loadFrame(scratch, env_.vecSlot(o.reg));
        return scratch;
    }
    void copyTo(const Operand& o, int x) {
        const int h = home(o);
        if (h >= 0) mov(x, h);
        else loadFrame(x, env_.vecSlot(o.reg));
    }
    void put(int x) {
        const int d = dstHome();
        if (d >= 0) mov(d, x);
        else storeFrame(x, env_.vecSlot(in_.dst));
    }
    // The register to compute "first <op> second" in: the result's home, unless that is second's register (then
    // xmm0, as loading first would overwrite second).
    int accFor(const Operand& first, const Operand& second) const {
        const int d = dstHome();
        if (d < 0) return 0;
        if (second.kind == Operand::Kind::Reg && home(second) == d &&
            !(first.kind == Operand::Kind::Reg && first.reg == second.reg))
            return 0;
        return d;
    }
    // dst = first <op> second, one two-operand SSE instruction.
    void bin(const char* name, int prefix, int opcode, const Operand& first, const Operand& second) {
        const int acc = accFor(first, second);
        copyTo(first, acc);
        const int b = get(second, 1);
        op(name, prefix, opcode, acc, b);
        put(acc);
    }
    int addressReg(const Operand& o) {
        if (o.kind == Operand::Kind::Reg && env_.gpHome(o.reg) >= 0) return env_.gpHome(o.reg);
        env_.loadInt(Rax, o);
        return Rax;
    }

    // ---- the lane path: a's and b's lanes in the scratch memory, each lane worked out in rax (rcx the other operand
    // or the shift count), the result's lanes written back and read as one vector.
    template <class Body>
    void laneLoop(bool vectorB, Body body) {
        const int s = env_.scratch;
        copyTo(in_.a, 0);
        storeFrame(0, s);
        if (vectorB) {
            copyTo(in_.b, 1);
            storeFrame(1, s + 16);
        } else if (in_.b.kind != Operand::Kind::None) {
            env_.loadInt(Rcx, in_.b);
        }
        const int n = lanes();
        for (int i = 0; i < n; ++i) {
            loadMem(im_, Rax, Rbp, s + i * w(), w(), in_.uns || in_.fp);
            if (vectorB) loadMem(im_, Rcx, Rbp, s + 16 + i * w(), w(), in_.uns || in_.fp);
            body();
            storeMem(im_, Rbp, s + 32 + i * w(), Rax, w());
        }
        loadFrame(0, s + 32);
        put(0);
    }
    void cmpRaxRcx() { aluReg(im_, 0x39, Rax, Rcx); }  // cmp rax, rcx
    void cmovRaxRcx(int cc) {  // cmovcc rax, rcx (REX.W 0F 40+cc /r)
        note(im_, [&] { return "cmov" + ccName(0x90 | cc) + " rax, rcx"; });
        u8(im_, 0x48);
        u8(im_, 0x0F);
        u8(im_, 0x40 | (cc & 15));
        u8(im_, modrm(3, Rax, Rcx));
    }
    void maskFromFlags(int setccByte) {  // rax = all ones when the condition holds, else 0
        setcc(im_, setccByte);
        movzxAl(im_);
        unaryF7(im_, Rax, 3);  // neg rax
    }
    // The SETcc byte of a compare of lanes: signed or unsigned.
    int condition(V v) const {
        const bool u = in_.uns;
        switch (v) {
        case V::Eq: return 0x94;
        case V::Ne: return 0x95;
        case V::Lt: return u ? 0x92 : 0x9C;
        case V::Le: return u ? 0x96 : 0x9E;
        case V::Gt: return u ? 0x97 : 0x9F;
        default: return u ? 0x93 : 0x9D;  // Ge
        }
    }

    // ---- the operations
    void load() {
        const int base = addressReg(in_.a);
        const int acc = dstHome() >= 0 ? dstHome() : 0;
        sseMem(im_, "movups", 0, 0x10, acc, base, 0);
        put(acc);
    }
    void store() {
        const int base = addressReg(in_.a);
        const int x = get(in_.b, 0);
        sseMem(im_, "movups (store)", 0, 0x11, x, base, 0);
    }
    void splat() {
        const int acc = dstHome() >= 0 ? dstHome() : 0;
        if (in_.fp) {
            env_.loadFloat(in_.a, acc, w());
            if (w() == 4) {
                op("shufps", 0, 0xC6, acc, acc);
                imm8(0);
            } else {
                op("movlhps", 0, 0x16, acc, acc);
            }
            return put(acc);
        }
        env_.loadInt(Rax, in_.a);
        if (w() == 8) {
            toXmm(acc, Rax, true);
            p66("punpcklqdq", 0x6C, acc, acc);
            return put(acc);
        }
        if (w() < 4) {  // the low byte or word repeated in eax (zero-extended, then times 0x01010101 or 0x00010001)
            sextReg(im_, Rax, w(), true);
            imulImm(im_, Rax, Rax, w() == 1 ? 0x01010101 : 0x00010001);
        }
        toXmm(acc, Rax, false);
        pshufd(acc, acc, 0);
        put(acc);
    }
    void lanesFromScalars() {
        const int s = env_.scratch;
        for (std::size_t i = 0; i < in_.args.size() && static_cast<int>(i) < lanes(); ++i) {
            const int at = s + static_cast<int>(i) * w();
            if (in_.fp) {
                env_.loadFloat(in_.args[i], 1, w());
                xmmMem(im_, 1, at, w(), true);
            } else {
                env_.loadInt(Rax, in_.args[i]);
                storeMem(im_, Rbp, at, Rax, w());
            }
        }
        const int acc = dstHome() >= 0 ? dstHome() : 0;
        loadFrame(acc, s);
        put(acc);
    }
    void extract() {
        const int k = in_.lane;
        const int a = get(in_.a, 0);
        if (in_.fp) {
            int t = a;
            if (k != 0) {
                pshufd(1, a, w() == 4 ? k : 0xEE);
                t = 1;
            }
            env_.storeFloat(t, in_.dst, w());
            return;
        }
        if (w() >= 4) {
            int t = a;
            if (k != 0) {
                pshufd(1, a, w() == 4 ? k : 0xEE);
                t = 1;
            }
            fromXmm(Rax, t, w() == 8);
            if (w() == 4) sextReg(im_, Rax, 4, in_.uns);
        } else {
            // pextrw r32, xmm, imm (66 0F C5 /r ib): a word, zero-extended
            sse(im_, "pextrw", 0x66, 0xC5, Rax, a, true, false);
            imm8(w() == 2 ? k : k / 2);
            if (w() == 1 && (k & 1)) shiftImm8Rax(8);
            sextReg(im_, Rax, w(), in_.uns);
        }
        env_.storeInt(in_.dst, Rax);
    }
    void shiftImm8Rax(int n) {  // shr rax, n (REX.W C1 /5 ib)
        x64::shiftImm(im_, Rax, 5, n);
    }
    void insert() {
        const int k = in_.lane;
        const int acc = accFor(in_.a, Operand::none());
        if (!in_.fp && w() == 2) {
            copyTo(in_.a, acc);
            env_.loadInt(Rax, in_.b);
            // pinsrw xmm, r32, imm (66 0F C4 /r ib)
            sse(im_, "pinsrw", 0x66, 0xC4, acc, Rax, false, true);
            imm8(k);
            return put(acc);
        }
        if (in_.fp && k == 0) {  // movss / movsd between registers replace only the low lane
            copyTo(in_.a, acc);
            env_.loadFloat(in_.b, 1, w());
            op(w() == 4 ? "movss" : "movsd", w() == 4 ? 0xF3 : 0xF2, 0x10, acc, 1);
            return put(acc);
        }
        if (in_.fp && w() == 8) {  // lane 1: unpcklpd keeps lane 0 and takes the new value's low lane
            copyTo(in_.a, acc);
            env_.loadFloat(in_.b, 1, 8);
            p66("unpcklpd", 0x14, acc, 1);
            return put(acc);
        }
        // the vector in the scratch memory, the lane written there, the vector read back
        const int s = env_.scratch;
        copyTo(in_.a, 0);
        storeFrame(0, s);
        if (in_.fp) {
            env_.loadFloat(in_.b, 1, w());
            xmmMem(im_, 1, s + k * w(), w(), true);
        } else {
            env_.loadInt(Rax, in_.b);
            storeMem(im_, Rbp, s + k * w(), Rax, w());
        }
        loadFrame(acc, s);
        put(acc);
    }
    void arith() {
        const V v = in_.vop;
        if (in_.fp) {
            const int code = v == V::Add ? 0x58 : v == V::Sub ? 0x5C : v == V::Mul ? 0x59 : 0x5E;
            const char* names4[] = {"addps", "subps", "mulps", "divps"};
            const char* names8[] = {"addpd", "subpd", "mulpd", "divpd"};
            const int idx = v == V::Add ? 0 : v == V::Sub ? 1 : v == V::Mul ? 2 : 3;
            return bin(w() == 4 ? names4[idx] : names8[idx], w() == 4 ? 0 : 0x66, code, in_.a, in_.b);
        }
        static const int addOp[] = {0xFC, 0xFD, 0, 0xFE, 0, 0, 0, 0xD4};
        static const int subOp[] = {0xF8, 0xF9, 0, 0xFA, 0, 0, 0, 0xFB};
        if (v == V::Add) return bin("padd", 0x66, addOp[w() - 1], in_.a, in_.b);
        if (v == V::Sub) return bin("psub", 0x66, subOp[w() - 1], in_.a, in_.b);
        // Mul (Div of integer lanes does not exist: the checker refuses it)
        if (w() == 2) return bin("pmullw", 0x66, 0xD5, in_.a, in_.b);
        if (w() == 4 && sse41()) return bin38("pmulld", 0x40, in_.a, in_.b);
        if (w() == 4) {
            // PMULUDQ multiplies lanes 0 and 2 into 64-bit products; the odd lanes moved down give lanes 1 and 3; the low
            // halves of the four products, put back in order, are the wrapped 32-bit products (signed or not alike).
            const int acc = dstHome() >= 0 ? dstHome() : 0;
            copyTo(in_.a, 2);
            copyTo(in_.b, 3);
            mov(acc, 2);
            p66("pmuludq", 0xF4, acc, 3);
            shiftImm("psrlq", 0x73, 2, 2, 32);
            shiftImm("psrlq", 0x73, 2, 3, 32);
            p66("pmuludq", 0xF4, 2, 3);
            pshufd(acc, acc, 0x08);
            pshufd(2, 2, 0x08);
            p66("punpckldq", 0x62, acc, 2);
            return put(acc);
        }
        laneLoop(true, [&] { imulReg(im_, Rax, Rcx); });  // 8-bit and 64-bit lanes
    }
    // Signed a > b into xmm0 for lanes of 1, 2 or 4 bytes; a and b in xmm2 and xmm3 (not changed).
    void greaterMask() {
        static const int gtOp[] = {0x64, 0x65, 0, 0x66};
        mov(0, 2);
        p66("pcmpgt", gtOp[w() - 1], 0, 3);
    }
    // xmm2 and xmm3 = a and b with the top bit of each lane flipped: their signed order is a's and b's unsigned order.
    void flippedCopies() {
        copyTo(in_.a, 2);
        copyTo(in_.b, 3);
        signBits(1);
        p66("pxor", 0xEF, 2, 1);
        p66("pxor", 0xEF, 3, 1);
    }
    void signBits(int x) {  // each lane's top bit
        if (w() == 1) {
            splatBits(x, 0x80808080u);
        } else {
            ones(x);
            shiftImm(w() == 2 ? "psllw" : w() == 4 ? "pslld" : "psllq", w() == 2 ? 0x71 : w() == 4 ? 0x72 : 0x73, 6, x,
                     8 * w() - 1);
        }
    }
    void minMax() {
        const bool isMin = in_.vop == V::Min;
        if (in_.fp)
            return bin(isMin ? (w() == 4 ? "minps" : "minpd") : (w() == 4 ? "maxps" : "maxpd"), w() == 4 ? 0 : 0x66,
                       isMin ? 0x5D : 0x5F, in_.a, in_.b);
        if (w() == 8) {
            const bool u = in_.uns;
            laneLoop(true, [&] {
                cmpRaxRcx();
                // Min: a > b takes b; Max: a < b takes b
                cmovRaxRcx(isMin ? (u ? 0x7 : 0xF) : (u ? 0x2 : 0xC));
            });
            return;
        }
        if (w() == 1 && in_.uns) return bin(isMin ? "pminub" : "pmaxub", 0x66, isMin ? 0xDA : 0xDE, in_.a, in_.b);
        if (sse41() && w() != 8 && !(w() == 2 && !in_.uns)) {
            // PMINSB 38, PMINSD 39, PMINUW 3A, PMINUD 3B; the maximum is 4 more
            const int code = (w() == 1 ? 0x38 : w() == 2 ? 0x3A : in_.uns ? 0x3B : 0x39) + (isMin ? 0 : 4);
            return bin38(isMin ? "pmin" : "pmax", code, in_.a, in_.b);
        }
        if (w() == 2 && !in_.uns) return bin(isMin ? "pminsw" : "pmaxsw", 0x66, isMin ? 0xEA : 0xEE, in_.a, in_.b);
        if (w() == 2) {  // u16: flip the top bits, the signed minimum or maximum, flip back
            flippedCopies();
            mov(0, 2);
            p66(isMin ? "pminsw" : "pmaxsw", isMin ? 0xEA : 0xEE, 0, 3);
            signBits(1);
            p66("pxor", 0xEF, 0, 1);
            return put(0);
        }
        // i8, i32, u32: a mask from a compare, then the lanes picked by it (u32 on flipped copies, flipped back)
        if (in_.uns) {
            flippedCopies();
        } else {
            copyTo(in_.a, 2);
            copyTo(in_.b, 3);
        }
        greaterMask();  // xmm0 = a > b
        // Min: b where a > b, else a; Max: a where a > b, else b
        mov(1, isMin ? 3 : 2);
        p66("pand", 0xDB, 1, 0);
        p66("pandn", 0xDF, 0, isMin ? 2 : 3);
        p66("por", 0xEB, 0, 1);
        if (in_.uns) {
            signBits(1);
            p66("pxor", 0xEF, 0, 1);
        }
        put(0);
    }
    void negate() {
        if (in_.fp) {
            const int acc = accFor(in_.a, Operand::none());
            copyTo(in_.a, acc);
            signBits(1);
            op("xorps", 0, 0x57, acc, 1);
            return put(acc);
        }
        static const int subOp[] = {0xF8, 0xF9, 0, 0xFA, 0, 0, 0, 0xFB};
        copyTo(in_.a, 1);
        zero(0);
        p66("psub", subOp[w() - 1], 0, 1);
        put(0);
    }
    void absolute() {
        if (in_.fp) {
            const int acc = accFor(in_.a, Operand::none());
            copyTo(in_.a, acc);
            signBits(1);
            op("andnps", 0, 0x55, 1, acc);  // xmm1 = ~sign & a
            mov(acc, 1);
            return put(acc);
        }
        if (in_.uns) {
            const int acc = dstHome() >= 0 ? dstHome() : 0;
            copyTo(in_.a, acc);
            return put(acc);
        }
        copyTo(in_.a, 0);
        if (w() == 1 || w() == 2) {
            // -a, then the unsigned minimum of a and -a (bytes) or the signed maximum (words): |a|, the most negative
            // value staying itself
            zero(1);
            p66("psub", w() == 1 ? 0xF8 : 0xF9, 1, 0);
            if (w() == 1) p66("pminub", 0xDA, 0, 1);
            else p66("pmaxsw", 0xEE, 0, 1);
            return put(0);
        }
        // s = each lane's sign spread over the lane (0 or all ones); |a| = (a ^ s) - s
        mov(1, 0);
        shiftImm("psrad", 0x72, 4, 1, 31);
        if (w() == 8) pshufd(1, 1, 0xF5);  // the high half's sign over the whole 64-bit lane
        p66("pxor", 0xEF, 0, 1);
        p66(w() == 4 ? "psubd" : "psubq", w() == 4 ? 0xFA : 0xFB, 0, 1);
        put(0);
    }
    void compare() {
        const V v = in_.vop;
        if (in_.fp) {
            // CMPPS / CMPPD predicates: 0 equal, 1 less, 2 less or equal, 4 not equal; a > b is b < a
            const bool swap = v == V::Gt || v == V::Ge;
            const int pred = v == V::Eq ? 0 : v == V::Ne ? 4 : (v == V::Lt || v == V::Gt) ? 1 : 2;
            const Operand& first = swap ? in_.b : in_.a;
            const Operand& second = swap ? in_.a : in_.b;
            const int acc = accFor(first, second);
            copyTo(first, acc);
            const int b = get(second, 1);
            op(w() == 4 ? "cmpps" : "cmppd", w() == 4 ? 0 : 0x66, 0xC2, acc, b);
            imm8(pred);
            return put(acc);
        }
        if (v == V::Eq || v == V::Ne) {
            static const int eqOp[] = {0x74, 0x75, 0, 0x76, 0, 0, 0, 0x76};
            const int acc = accFor(in_.a, in_.b);
            copyTo(in_.a, acc);
            const int b = get(in_.b, 1);
            if (w() == 8 && sse41()) p38("pcmpeqq", 0x29, acc, b);
            else p66("pcmpeq", eqOp[w() - 1], acc, b);
            if (w() == 8 && !sse41()) {  // both 32-bit halves equal
                pshufd(1, acc, 0xB1);
                p66("pand", 0xDB, acc, 1);
            }
            if (v == V::Ne) {
                ones(1);
                p66("pxor", 0xEF, acc, 1);
            }
            return put(acc);
        }
        if (w() == 8) return compare64(v);
        // a > b or b > a, signed (on flipped copies for unsigned lanes); <= and >= are the opposites
        if (in_.uns) {
            flippedCopies();
        } else {
            copyTo(in_.a, 2);
            copyTo(in_.b, 3);
        }
        static const int gtOp[] = {0x64, 0x65, 0, 0x66};
        const bool bFirst = v == V::Lt || v == V::Ge;  // b > a
        mov(0, bFirst ? 3 : 2);
        p66("pcmpgt", gtOp[w() - 1], 0, bFirst ? 2 : 3);
        if (v == V::Le || v == V::Ge) {
            ones(1);
            p66("pxor", 0xEF, 0, 1);
        }
        put(0);
    }
    // A 64-bit lane compare in SSE2 registers (SSE2 has no PCMPGTQ; design note 74 replaced the lane path here). A lane
    // is two 32-bit halves: a > b when the high halves compare greater, or are equal and the low halves compare greater
    // as unsigned numbers. PCMPGTD compares signed halves, so the top bit of each half that must compare unsigned is
    // flipped first in both operands (the low half always, the high half too for unsigned lanes); then one PCMPGTD gives
    // both halves' "greater", PCMPEQD the high halves' "equal", and the low half's answer is copied up beside it
    // (PSHUFD 0xA0), combined, and the high half's result copied to the whole lane (PSHUFD 0xF5).
    void compare64(V v) {
        copyTo(in_.a, 2);
        copyTo(in_.b, 3);
        const bool bFirst = v == V::Lt || v == V::Ge;  // b > a
        const int x = bFirst ? 3 : 2, y = bFirst ? 2 : 3;
        if (sse42()) {  // PCMPGTQ (66 0F 38 37): signed; unsigned lanes compare with their top bits flipped
            if (in_.uns) {
                ones(1);
                shiftImm("psllq", 0x73, 6, 1, 63);
                p66("pxor", 0xEF, 2, 1);
                p66("pxor", 0xEF, 3, 1);
            }
            mov(0, x);
            p38("pcmpgtq", 0x37, 0, y);
            if (v == V::Le || v == V::Ge) {
                ones(1);
                p66("pxor", 0xEF, 0, 1);
            }
            return put(0);
        }
        ones(1);
        if (in_.uns) {
            shiftImm("pslld", 0x72, 6, 1, 31);  // 0x80000000 in every half
        } else {
            shiftImm("psllq", 0x73, 6, 1, 63);
            shiftImm("psrlq", 0x73, 2, 1, 32);  // 0x80000000 in the low half of each lane
        }
        p66("pxor", 0xEF, 2, 1);
        p66("pxor", 0xEF, 3, 1);
        mov(0, x);
        p66("pcmpgtd", 0x66, 0, y);
        mov(1, x);
        p66("pcmpeqd", 0x76, 1, y);
        pshufd(2, 0, 0xA0);
        p66("pand", 0xDB, 2, 1);
        p66("por", 0xEB, 0, 2);
        pshufd(0, 0, 0xF5);
        if (v == V::Le || v == V::Ge) {
            ones(1);
            p66("pxor", 0xEF, 0, 1);
        }
        put(0);
    }
    void shift() {
        const bool left = in_.vop == V::Shl;
        const bool arithmetic = !left && !in_.uns;
        if (w() == 1 || (w() == 8 && arithmetic)) {
            laneLoop(false, [&] { shiftCl(im_, Rax, left ? 4 : arithmetic ? 7 : 5); });
            return;
        }
        // PSLLW/D/Q, PSRLW/D/Q, PSRAW/D: by a constant (66 0F 71/72/73 /6, /2, /4 ib) or by xmm's low 64 bits
        const int acc = accFor(in_.a, Operand::none());
        copyTo(in_.a, acc);
        const int ext = left ? 6 : arithmetic ? 4 : 2;
        const int immOp = w() == 2 ? 0x71 : w() == 4 ? 0x72 : 0x73;
        const char* name = left ? (w() == 2 ? "psllw" : w() == 4 ? "pslld" : "psllq")
                                : arithmetic ? (w() == 2 ? "psraw" : "psrad") : (w() == 2 ? "psrlw" : w() == 4 ? "psrld" : "psrlq");
        if (in_.b.kind == Operand::Kind::Imm) {
            shiftImm(name, immOp, ext, acc, static_cast<int>(in_.b.imm));
        } else {
            env_.loadInt(Rax, in_.b);
            toXmm(1, Rax, true);
            const int regOp = left ? (w() == 2 ? 0xF1 : w() == 4 ? 0xF2 : 0xF3)
                                   : arithmetic ? (w() == 2 ? 0xE1 : 0xE2) : (w() == 2 ? 0xD1 : w() == 4 ? 0xD2 : 0xD3);
            p66(name, regOp, acc, 1);
        }
        put(acc);
    }
    void shuffle() {
        const int n = lanes();
        const std::vector<int>& p = in_.pick;
        bool fromA = true;
        for (int x : p) fromA = fromA && x < n;
        if (w() == 4 && static_cast<int>(p.size()) == 4) {
            const int acc = dstHome() >= 0 ? dstHome() : 0;
            if (fromA) {
                const int a = get(in_.a, 1);
                pshufd(acc, a, p[0] | (p[1] << 2) | (p[2] << 4) | (p[3] << 6));
                return put(acc);
            }
            // SHUFPS: lanes 0 and 1 from the destination's register, 2 and 3 from the source's
            const bool ab = p[0] < 4 && p[1] < 4 && p[2] >= 4 && p[3] >= 4;
            const bool ba = p[0] >= 4 && p[1] >= 4 && p[2] < 4 && p[3] < 4;
            if (ab || ba) {
                const Operand& first = ab ? in_.a : in_.b;
                const Operand& second = ab ? in_.b : in_.a;
                const int acc2 = accFor(first, second);
                copyTo(first, acc2);
                const int b = get(second, 1);
                op("shufps", 0, 0xC6, acc2, b);
                imm8((p[0] & 3) | ((p[1] & 3) << 2) | ((p[2] & 3) << 4) | ((p[3] & 3) << 6));
                return put(acc2);
            }
        }
        if (w() == 8 && static_cast<int>(p.size()) == 2) {
            if (fromA) {
                const int acc = dstHome() >= 0 ? dstHome() : 0;
                const int a = get(in_.a, 1);
                pshufd(acc, a, (p[0] ? 0x0E : 0x04) | (p[1] ? 0xE0 : 0x40));
                return put(acc);
            }
            const bool ab = p[0] < 2 && p[1] >= 2;
            const bool ba = p[0] >= 2 && p[1] < 2;
            if (ab || ba) {  // SHUFPD: lane 0 from the destination's register, lane 1 from the source's
                const Operand& first = ab ? in_.a : in_.b;
                const Operand& second = ab ? in_.b : in_.a;
                const int acc2 = accFor(first, second);
                copyTo(first, acc2);
                const int b = get(second, 1);
                p66("shufpd", 0xC6, acc2, b);
                imm8((p[0] & 1) | ((p[1] & 1) << 1));
                return put(acc2);
            }
        }
        // any other choice: both vectors in the scratch memory, the result put together lane by lane
        const int s = env_.scratch;
        copyTo(in_.a, 0);
        storeFrame(0, s);
        if (in_.b.kind == Operand::Kind::Reg) {
            copyTo(in_.b, 1);
            storeFrame(1, s + 16);
        }
        for (int i = 0; i < n && i < static_cast<int>(p.size()); ++i) {
            loadMem(im_, Rax, Rbp, s + p[static_cast<std::size_t>(i)] * w(), w(), true);
            storeMem(im_, Rbp, s + 32 + i * w(), Rax, w());
        }
        loadFrame(0, s + 32);
        put(0);
    }
    void sum() {
        copyTo(in_.a, 0);
        if (in_.fp && w() == 4) {  // (l0 + l1) + (l2 + l3)
            pshufd(1, 0, 0xB1);
            op("addps", 0, 0x58, 0, 1);
            pshufd(1, 0, 0x4E);
            op("addps", 0, 0x58, 0, 1);
            env_.storeFloat(0, in_.dst, 4);
            return;
        }
        if (in_.fp) {  // l0 + l1
            pshufd(1, 0, 0x4E);
            p66("addpd", 0x58, 0, 1);
            env_.storeFloat(0, in_.dst, 8);
            return;
        }
        if (w() == 1) {  // PSADBW against zero: the two halves' byte sums, then their sum; the low byte is the wrapped sum
            zero(1);
            p66("psadbw", 0xF6, 0, 1);
            pshufd(1, 0, 0x4E);
            p66("paddq", 0xD4, 0, 1);
        } else if (w() == 2) {  // PMADDWD with ones: four sums of two words, then as 32-bit lanes
            ones(1);
            shiftImm("psrlw", 0x71, 2, 1, 15);
            p66("pmaddwd", 0xF5, 0, 1);
        }
        if (w() == 2 || w() == 4) {
            pshufd(1, 0, 0xB1);
            p66("paddd", 0xFE, 0, 1);
            pshufd(1, 0, 0x4E);
            p66("paddd", 0xFE, 0, 1);
        } else if (w() == 8) {
            pshufd(1, 0, 0x4E);
            p66("paddq", 0xD4, 0, 1);
        }
        fromXmm(Rax, 0, w() == 8);
        if (w() < 8) sextReg(im_, Rax, w(), in_.uns);
        env_.storeInt(in_.dst, Rax);
    }
    void anyAll() {
        static const int eqOp[] = {0x74, 0x75, 0, 0x76, 0, 0, 0, 0x76};
        copyTo(in_.a, 0);
        zero(1);
        p66("pcmpeq", eqOp[w() - 1], 0, 1);  // the lanes that are 0
        if (w() == 8) {
            pshufd(1, 0, 0xB1);
            p66("pand", 0xDB, 0, 1);
        }
        // pmovmskb eax, xmm0 (66 0F D7 /r): one bit per byte
        sse(im_, "pmovmskb", 0x66, 0xD7, Rax, 0, true, false);
        if (in_.vop == V::Any) {
            note(im_, [] { return std::string("cmp eax, 0xffff"); });
            u8(im_, 0x3D);  // cmp eax, imm32
            i32(im_, 0xFFFF);
            setcc(im_, 0x95);
        } else {
            note(im_, [] { return std::string("test eax, eax"); });
            u8(im_, 0x85);
            u8(im_, modrm(3, Rax, Rax));
            setcc(im_, 0x94);
        }
        movzxAl(im_);
        env_.storeInt(in_.dst, Rax);
    }
    void toFloat() {
        if (w() == 4 && !in_.uns) {
            const int acc = dstHome() >= 0 ? dstHome() : 0;
            const int a = get(in_.a, 1);
            op("cvtdq2ps", 0, 0x5B, acc, a);
            return put(acc);
        }
        if (w() == 4) {
            // u32: (high 16 bits as a float) * 65536 + (low 16 bits as a float): both parts and the product are exact,
            // so the one rounding is the sum's, the correctly rounded result
            copyTo(in_.a, 2);
            mov(3, 2);
            shiftImm("psrld", 0x72, 2, 2, 16);
            shiftImm("pslld", 0x72, 6, 3, 16);
            shiftImm("psrld", 0x72, 2, 3, 16);
            op("cvtdq2ps", 0, 0x5B, 2, 2);
            op("cvtdq2ps", 0, 0x5B, 3, 3);
            splatBits(1, 0x47800000u);  // 65536.0f
            op("mulps", 0, 0x59, 2, 1);
            op("addps", 0, 0x58, 2, 3);
            return put(2);
        }
        // i64: each lane through CVTSI2SD (F2 REX.W 0F 2A), rounded to nearest as MXCSR says by default
        laneLoop(false, [&] {
            sse(im_, "cvtsi2sd", 0xF2, 0x2A, 1, Rax, false, true, true);
            movqXmmGp(im_, 1, Rax, false);
        });
    }
    void toInt() {
        // CVTTPS2DQ / CVTTSD2SI give the "integer indefinite" (the most negative number) for NaN and for numbers out
        // of range; then lanes at or above 2^31 (2^63) flip it to the largest number, and NaN lanes are cleared
        copyTo(in_.a, 2);  // kept in xmm2 for the fixes; the lane path uses only xmm0, xmm1, rax and rcx
        if (w() == 4) {
            op("cvttps2dq", 0xF3, 0x5B, 0, 2);
        } else {
            laneLoop(false, [&] {
                movqXmmGp(im_, 1, Rax, true);
                sse(im_, "cvttsd2si", 0xF2, 0x2C, Rax, 1, true, false, true);
            });  // leaves the converted lanes in xmm0 too
        }
        if (w() == 4) {
            splatBits(1, 0x4F000000u);  // 2^31 as an f32
            op("cmpps", 0, 0xC2, 1, 2);
            imm8(2);  // 2^31 <= a
        } else {
            movImm(im_, Rax, 0x43E0000000000000LL);  // 2^63 as an f64
            toXmm(1, Rax, true);
            p66("punpcklqdq", 0x6C, 1, 1);
            p66("cmppd", 0xC2, 1, 2);
            imm8(2);
        }
        p66("pxor", 0xEF, 0, 1);
        mov(1, 2);
        op(w() == 4 ? "cmpps" : "cmppd", w() == 4 ? 0 : 0x66, 0xC2, 1, 2);
        imm8(7);  // ordered: not NaN
        p66("pand", 0xDB, 0, 1);
        put(0);
    }
};

}  // namespace

void emitVector(Image& im, const Inst& in, const VecEnv& env) {
    Sel s(im, in, env);
    s.run();
}

}  // namespace x64
}  // namespace okaycodegen
