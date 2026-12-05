// AArch64 Advanced SIMD selection of the vector instructions (design note 61); see arm64/vector.hpp. Almost every
// operation is one NEON instruction on the 128-bit registers. The exceptions: Min and Max of float lanes are a compare
// and a bitwise select (FMIN/FMAX give NaN for a NaN, design note 61 wants b, as x86-64's MINPS does); Min, Max and
// Mul of 64-bit integer lanes, which NEON has no instruction for, are a compare and select, or the two lanes through
// the general registers.
#include "arm64/vector.hpp"

#include "arm64/encode.hpp"

#include <cstdint>

namespace okaycodegen {
namespace arm64 {
namespace {

using V = Inst::VecOp;
using U32 = std::uint32_t;

U32 u(int v) { return static_cast<U32>(v); }

// ---- encodings, Arm ARM A64 "Advanced SIMD" tables (all with Q = 1: the 128-bit register)
// three same: 0 Q U 01110 size 1 Rm opcode 1 Rn Rd
void three(Image& im, int uBit, int size, int opcode, int rd, int rn, int rm) {
    emit32(im, 0x4E200400u | u(uBit) << 29 | u(size) << 22 | u(rm) << 16 | u(opcode) << 11 | u(rn) << 5 | u(rd));
}
// two-register miscellaneous: 0 Q U 01110 size 10000 opcode 10 Rn Rd
void misc(Image& im, int uBit, int size, int opcode, int rd, int rn) {
    emit32(im, 0x4E200800u | u(uBit) << 29 | u(size) << 22 | u(opcode) << 12 | u(rn) << 5 | u(rd));
}
// across lanes: 0 Q U 01110 size 11000 opcode 10 Rn Rd
void across(Image& im, int uBit, int size, int opcode, int rd, int rn) {
    emit32(im, 0x4E300800u | u(uBit) << 29 | u(size) << 22 | u(opcode) << 12 | u(rn) << 5 | u(rd));
}
// copy: 0 Q op 01110000 imm5 0 imm4 1 Rn Rd (DUP, INS, SMOV, UMOV)
void copy(Image& im, int q, int op, int imm5, int imm4, int rd, int rn) {
    emit32(im, 0x0E000400u | u(q) << 30 | u(op) << 29 | u(imm5) << 16 | u(imm4) << 11 | u(rn) << 5 | u(rd));
}
// shift by immediate: 0 Q U 011110 immh:immb opcode 1 Rn Rd
void shiftBy(Image& im, int uBit, int immhb, int opcode, int rd, int rn) {
    emit32(im, 0x4F000400u | u(uBit) << 29 | u(immhb) << 16 | u(opcode) << 11 | u(rn) << 5 | u(rd));
}
// TBL: 0 Q 001110 000 Rm 0 len 0 00 Rn Rd (len + 1 table registers from Rn)
void tbl(Image& im, int rd, int rn, int len, int rm) {
    emit32(im, 0x4E000000u | u(rm) << 16 | u(len) << 13 | u(rn) << 5 | u(rd));
}
void orrV(Image& im, int rd, int rn) { three(im, 0, 2, 0x03, rd, rn, rn); }  // MOV Vd.16B, Vn.16B

class Sel {
public:
    Sel(Image& im, const Inst& in, const VecEnv& env) : im_(im), in_(in), env_(env) {}

    void run() {
        switch (in_.vop) {
        case V::Load: {
            env_.loadInt(X0, in_.a);
            ldrF(im_, acc(), X0, 0, 16);
            return put(acc());
        }
        case V::Store: {
            env_.loadInt(X0, in_.a);
            strF(im_, get(in_.b, 1), X0, 0, 16);
            return;
        }
        case V::Mov: return put(get(in_.a, 0));
        case V::Zero: three(im_, 1, 0, 0x03, acc(), acc(), acc()); return put(acc());  // EOR
        case V::Splat: return splat();  // dup-allow: one dispatch per target over the same IR vector operations; each target's functions differ
        case V::Lanes: return lanesFromScalars();
        case V::Extract: return extract();
        case V::Insert: return insert();
        case V::Add: case V::Sub: case V::Mul: case V::Div: return arith();
        case V::Min: case V::Max: return minMax();
        case V::And: return two(0, 0, 0x03);  // AND
        case V::Or: return two(0, 2, 0x03);   // ORR
        case V::Xor: return two(1, 0, 0x03);  // EOR
        case V::AndNot: return two(0, 1, 0x03);  // BIC: a & ~b
        case V::Not: return one(1, 0, 0x05);  // NOT
        case V::Neg: return in_.fp ? one(1, 2 | sz(), 0x0F) : one(1, size(), 0x0B);  // FNEG, NEG
        case V::Abs:
            if (in_.fp) return one(0, 2 | sz(), 0x0F);  // FABS
            if (in_.uns) return put(get(in_.a, 0));
            return one(0, size(), 0x0B);  // ABS
        case V::Sqrt: return one(1, 2 | sz(), 0x1F);  // FSQRT
        case V::Eq: case V::Ne: case V::Lt: case V::Le: case V::Gt: case V::Ge: return compare();
        case V::Shl: case V::Shr: return shift();
        case V::Shuffle: return shuffle();  // dup-allow: the same IR operations dispatched per target (see Splat above)
        case V::Sum: return sum();
        case V::Any: case V::All: return anyAll();
        case V::ToFloat: return one(in_.uns ? 1 : 0, sz(), 0x1D);  // SCVTF, UCVTF (vector)
        case V::ToInt: return one(0, 2 | sz(), 0x1B);              // FCVTZS (vector): saturating, NaN gives 0
        }
    }

private:
    Image& im_;
    const Inst& in_;
    const VecEnv& env_;

    int w() const { return in_.extra == 1 || in_.extra == 2 || in_.extra == 8 ? in_.extra : 4; }
    int size() const { return w() == 1 ? 0 : w() == 2 ? 1 : w() == 4 ? 2 : 3; }
    int sz() const { return w() == 8 ? 1 : 0; }
    int bits() const { return 8 * w(); }
    int imm5(int index) const { return (index << (size() + 1)) | (1 << size()); }

    int home(const Operand& o) const { return o.kind == Operand::Kind::Reg ? env_.vHome(o.reg) : -1; }
    int acc() const { return in_.dst >= 0 && env_.vHome(in_.dst) >= 0 ? env_.vHome(in_.dst) : 0; }
    int get(const Operand& o, int scratch) {
        const int h = home(o);
        if (h >= 0) return h;
        env_.frameAddress(X16, env_.vecSlot(o.reg));
        ldrF(im_, scratch, X16, 0, 16);
        return scratch;
    }
    void put(int x) {
        const int d = in_.dst >= 0 ? env_.vHome(in_.dst) : -1;
        if (d >= 0) {
            if (d != x) orrV(im_, d, x);
            return;
        }
        env_.frameAddress(X16, env_.vecSlot(in_.dst));
        strF(im_, x, X16, 0, 16);
    }
    // dst = a op b, one three-same instruction (it reads both before writing, so the result's register may be either)
    void two(int uBit, int sizeField, int opcode) { pair(uBit, sizeField, opcode, in_.a, in_.b); }
    void pair(int uBit, int sizeField, int opcode, const Operand& x, const Operand& y) {
        const int rn = get(x, 1), rm = get(y, 2);
        three(im_, uBit, sizeField, opcode, acc(), rn, rm);
        put(acc());
    }
    void one(int uBit, int sizeField, int opcode) {
        misc(im_, uBit, sizeField, opcode, acc(), get(in_.a, 1));
        put(acc());
    }

    void splat() {
        if (in_.fp) {
            env_.loadFloat(in_.a, 1, w());
            copy(im_, 1, 0, imm5(0), 0, acc(), 1);  // DUP Vd.T, V1.T[0]
        } else {
            env_.loadInt(X0, in_.a);
            copy(im_, 1, 0, imm5(0), 1, acc(), X0);  // DUP Vd.T, Xn
        }
        put(acc());
    }
    void lanesFromScalars() {
        const int d = acc();
        three(im_, 1, 0, 0x03, d, d, d);  // EOR: lanes not given are 0
        const int n = 16 / w();
        for (std::size_t i = 0; i < in_.args.size() && static_cast<int>(i) < n; ++i) {
            const int k = static_cast<int>(i);
            if (in_.fp) {
                env_.loadFloat(in_.args[i], 1, w());
                copy(im_, 1, 1, imm5(k), 0, d, 1);  // INS Vd.T[k], V1.T[0]
            } else {
                env_.loadInt(X0, in_.args[i]);
                copy(im_, 1, 0, imm5(k), 3, d, X0);  // INS Vd.T[k], Xn
            }
        }
        put(d);
    }
    void extract() {
        const int a = get(in_.a, 1);
        if (in_.fp) {
            copy(im_, 1, 0, imm5(in_.lane), 0, 0, a);  // DUP V0.T, Va.T[k]: the lane in lane 0
            env_.storeFloat(0, in_.dst, w());
            return;
        }
        if (w() == 8 || in_.uns) copy(im_, w() == 8 ? 1 : 0, 0, imm5(in_.lane), 7, X0, a);  // UMOV
        else copy(im_, 1, 0, imm5(in_.lane), 5, X0, a);                                     // SMOV Xd
        env_.storeInt(in_.dst, X0);
    }
    void insert() {
        const int d = acc();
        const int a = get(in_.a, d);
        if (a != d) orrV(im_, d, a);
        if (in_.fp) {
            env_.loadFloat(in_.b, 1, w());
            copy(im_, 1, 1, imm5(in_.lane), 0, d, 1);
        } else {
            env_.loadInt(X0, in_.b);
            copy(im_, 1, 0, imm5(in_.lane), 3, d, X0);
        }
        put(d);
    }
    void arith() {
        const V v = in_.vop;
        if (in_.fp) {
            if (v == V::Add) return two(0, sz(), 0x1A);       // FADD
            if (v == V::Sub) return two(0, 2 | sz(), 0x1A);   // FSUB
            if (v == V::Mul) return two(1, sz(), 0x1B);       // FMUL
            return two(1, sz(), 0x1F);                        // FDIV
        }
        if (v == V::Add) return two(0, size(), 0x10);  // ADD
        if (v == V::Sub) return two(1, size(), 0x10);  // SUB
        if (w() < 8) return two(0, size(), 0x13);      // MUL
        // 64-bit lanes: each product in the general registers (MUL keeps the low 64 bits: the wrapped product)
        const int a = get(in_.a, 1), b = get(in_.b, 2);
        for (int k = 0; k < 2; ++k) {
            copy(im_, 1, 0, imm5(k), 7, X0, a);
            copy(im_, 1, 0, imm5(k), 7, X1, b);
            mul(im_, X0, X0, X1);
            copy(im_, 1, 0, imm5(k), 3, 0, X0);  // INS V0.D[k], X0
        }
        put(0);
    }
    // v0 = mask ? a : b (BSL), the mask computed into v0 by `maskOf`
    template <class Mask>
    void selectBy(Mask maskOf) {
        const int a = get(in_.a, 1), b = get(in_.b, 2);
        maskOf(a, b);
        three(im_, 1, 1, 0x03, 0, a, b);  // BSL V0, Va, Vb
        put(0);
    }
    void minMax() {
        const bool isMin = in_.vop == V::Min;
        if (in_.fp) {  // Min: b > a picks a; Max: a > b picks a; otherwise (also with a NaN) b
            selectBy([&](int a, int b) { three(im_, 1, 2 | sz(), 0x1C, 0, isMin ? b : a, isMin ? a : b); });  // FCMGT
            return;
        }
        if (w() < 8) return two(in_.uns ? 1 : 0, size(), isMin ? 0x0D : 0x0C);  // SMIN, UMIN, SMAX, UMAX
        selectBy([&](int a, int b) { three(im_, in_.uns ? 1 : 0, 3, 0x06, 0, isMin ? b : a, isMin ? a : b); });  // CMGT, CMHI
    }
    void compare() {
        const V v = in_.vop;
        const bool swap = v == V::Lt || v == V::Le;  // a < b is b > a
        const Operand& x = swap ? in_.b : in_.a;
        const Operand& y = swap ? in_.a : in_.b;
        if (in_.fp) {
            if (v == V::Eq || v == V::Ne) pair(0, sz(), 0x1C, in_.a, in_.b);                 // FCMEQ
            else if (v == V::Gt || v == V::Lt) pair(1, 2 | sz(), 0x1C, x, y);                // FCMGT
            else pair(1, sz(), 0x1C, x, y);                                                  // FCMGE
        } else {
            if (v == V::Eq || v == V::Ne) pair(1, size(), 0x11, in_.a, in_.b);               // CMEQ
            else if (v == V::Gt || v == V::Lt) pair(in_.uns ? 1 : 0, size(), 0x06, x, y);    // CMGT, CMHI
            else pair(in_.uns ? 1 : 0, size(), 0x07, x, y);                                  // CMGE, CMHS
        }
        if (v == V::Ne) {
            misc(im_, 1, 0, 0x05, acc(), acc());  // NOT
            put(acc());
        }
    }
    void shift() {
        const bool left = in_.vop == V::Shl;
        const int a = get(in_.a, 1);
        if (in_.b.kind == Operand::Kind::Imm) {
            const int c = static_cast<int>(in_.b.imm);
            if (c == 0) return put(a);
            if (left) shiftBy(im_, 0, bits() + c, 0x0A, acc(), a);                      // SHL
            else shiftBy(im_, in_.uns ? 1 : 0, 2 * bits() - c, 0x00, acc(), a);         // SSHR, USHR
            return put(acc());
        }
        // by a register: every lane of v2 the count (negative for a right shift), then SSHL or USHL
        env_.loadInt(X0, in_.b);
        if (!left) negReg(im_, X0, X0);
        copy(im_, 1, 0, imm5(0), 1, 2, X0);  // DUP V2.T, X0
        three(im_, in_.uns ? 1 : 0, size(), 0x08, acc(), a, 2);
        put(acc());
    }
    void shuffle() {
        // TBL with byte indexes: result byte j is byte (pick[j / w] * w + j % w) of a (0-15) or b (16-31)
        std::uint64_t half[2] = {0, 0};
        for (int j = 0; j < 16; ++j) {
            const int lane = j / w();
            const int p = lane < static_cast<int>(in_.pick.size()) ? in_.pick[static_cast<std::size_t>(lane)] : 0;
            const std::uint64_t byte = static_cast<std::uint64_t>(p * w() + j % w()) & 0xFF;
            half[j / 8] |= byte << (8 * (j % 8));
        }
        movImm(im_, X16, static_cast<std::int64_t>(half[0]));
        fmovFromGp(im_, 3, X16, true);
        movImm(im_, X16, static_cast<std::int64_t>(half[1]));
        copy(im_, 1, 0, 0x08 | (1 << 4), 3, 3, X16);  // INS V3.D[1], X16
        if (in_.b.kind == Operand::Kind::Reg) {
            const int a = get(in_.a, 4);
            if (a != 4) orrV(im_, 4, a);
            const int b = get(in_.b, 5);
            if (b != 5) orrV(im_, 5, b);
            tbl(im_, 0, 4, 1, 3);
        } else {
            tbl(im_, 0, get(in_.a, 4), 0, 3);
        }
        put(0);
    }
    void sum() {
        const int a = get(in_.a, 1);
        if (in_.fp) {
            three(im_, 1, sz(), 0x1A, 0, a, a);              // FADDP: (l0 + l1), (l2 + l3), ...
            if (w() == 4) three(im_, 1, 0, 0x1A, 0, 0, 0);   // then their sum in lane 0
            env_.storeFloat(0, in_.dst, w());
            return;
        }
        if (w() == 8) {
            copy(im_, 1, 0, imm5(0), 7, X0, a);
            copy(im_, 1, 0, imm5(1), 7, X1, a);
            addReg(im_, X0, X0, X1);
        } else {
            across(im_, 0, size(), 0x1B, 0, a);  // ADDV: the sum, wrapped to the lane width
            if (in_.uns) copy(im_, 0, 0, imm5(0), 7, X0, 0);
            else copy(im_, 1, 0, imm5(0), 5, X0, 0);
        }
        env_.storeInt(in_.dst, X0);
    }
    void anyAll() {
        const int a = get(in_.a, 1);
        if (in_.vop == V::Any) {
            across(im_, 1, 0, 0x0A, 0, a);  // UMAXV: some byte is not 0
        } else {
            three(im_, 0, size(), 0x11, 0, a, a);  // CMTST: all ones in each lane that is not 0
            across(im_, 1, 0, 0x1A, 0, 0);         // UMINV: no lane was 0
        }
        copy(im_, 0, 0, 1, 7, X0, 0);  // UMOV W0, V0.B[0]
        cmpImm(im_, X0, 0, false);
        cset(im_, X0, NE);
        env_.storeInt(in_.dst, X0);
    }
};

}  // namespace

void emitVector(Image& im, const Inst& in, const VecEnv& env) {
    Sel s(im, in, env);
    s.run();
}

}  // namespace arm64
}  // namespace okaycodegen
