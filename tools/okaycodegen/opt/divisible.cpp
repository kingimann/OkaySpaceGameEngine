// "Does d divide x?" without a division (the Faster-Than-Cpp plan, item M8).
//
// `x % d == 0` (or `!= 0`) with d a constant becomes a multiply and an unsigned compare. For an odd d0 there is an
// inverse inv with d0 * inv == 1 (mod 2^64), and multiplying by it is a bijection of the 64-bit numbers that maps the
// multiples of d0 from 0 to floor((2^64 - 1) / d0) onto 0, 1, 2, ..., in order, and everything else above that. So
//     x % d0 == 0   exactly when   x * inv <=u floor((2^64 - 1) / d0).
// For d = d0 * 2^k the low k bits must also be 0; rotating x * inv right by k moves them to the top, where any 1 makes
// the value larger than the limit, so
//     x % d == 0   exactly when   rotr(x * inv, k) <=u floor((2^64 - 1) / d).
// A signed x is divisible by d exactly when |x| is by |d|; |x| as an unsigned number is exact even for the smallest x
// (2^63). A power of two needs no multiply: x & (d - 1) == 0, signed or not (two's complement).
// Written from Granlund and Montgomery, "Division by Invariant Integers using Multiplication" (PLDI 1994), section 9,
// and Warren, "Hacker's Delight" (2nd ed.), 10-17, in our own structure; the inverse is Newton's iteration
// x = x * (2 - d0 * x), each step doubling the correct low bits (d0 is its own inverse to 3 bits). The tests in
// tests/test_opt.cpp check the identity on many values against the division.
//
// Only where it is plainly the same: the compare reads the remainder of a Mod in the same block, nothing between them
// sets x, and the Mod itself is left in place (dead code removal drops it when nothing else reads it).
#include "opt/opt.hpp"

#include <cstdint>

namespace okaycodegen {
namespace opt {
namespace {

std::uint64_t inverseOdd(std::uint64_t d) {
    std::uint64_t x = d;
    for (int k = 0; k < 5; ++k) x *= 2 - d * x;
    return x;
}

bool zeroImm(const Operand& o) { return o.kind == Operand::Kind::Imm && o.imm == 0; }

}  // namespace

bool divisibilityTests(Function& f) {
    if (!understood(f)) return false;
    int next = registerCount(f);
    bool changed = false;
    for (Block& b : f.blocks) {
        for (std::size_t j = 0; j < b.code.size(); ++j) {
            const Inst cmp = b.code[j];
            if ((cmp.op != Inst::Op::Ceq && cmp.op != Inst::Op::Cne) || cmp.fp || cmp.low32 || cmp.dst < 0) continue;
            Operand m;
            if (zeroImm(cmp.b) && cmp.a.kind == Operand::Kind::Reg) m = cmp.a;
            else if (zeroImm(cmp.a) && cmp.b.kind == Operand::Kind::Reg) m = cmp.b;
            else continue;
            // the remainder's last setting before the compare, in this block
            std::size_t k = j;
            while (k > 0 && b.code[k - 1].dst != m.reg) --k;
            if (k == 0) continue;
            const Inst mod = b.code[k - 1];
            if (mod.op != Inst::Op::Mod || mod.fp || mod.low32 || mod.b.kind != Operand::Kind::Imm ||
                (mod.a.kind != Operand::Kind::Reg && mod.a.kind != Operand::Kind::Imm))
                continue;
            if (mod.a.kind == Operand::Kind::Reg && mod.a.reg == m.reg) continue;  // x % d into x itself
            bool xSet = false;
            for (std::size_t t = k; t < j; ++t) forDefs(b.code[t], [&](int d) { xSet = xSet || (mod.a.kind == Operand::Kind::Reg && d == mod.a.reg); });
            if (xSet) continue;
            // the divisor as an unsigned magnitude
            std::uint64_t d = static_cast<std::uint64_t>(mod.b.imm);
            if (!mod.uns) {
                if (mod.b.imm == INT64_MIN) continue;
                d = static_cast<std::uint64_t>(mod.b.imm < 0 ? -mod.b.imm : mod.b.imm);
            }
            if (d < 2) continue;
            std::vector<Inst> add;
            auto mk = [&](Inst::Op op, Operand a, Operand bb) {
                Inst x;
                x.op = op;
                x.dst = next++;
                x.a = a;
                x.b = bb;
                x.pos = cmp.pos;
                add.push_back(x);
                return Operand::vreg(x.dst);
            };
            Inst out = cmp;
            if ((d & (d - 1)) == 0) {
                // low bits only
                out.a = mk(Inst::Op::And, mod.a, Operand::number(static_cast<std::int64_t>(d - 1)));
                out.b = Operand::number(0);
            } else {
                Operand x = mod.a;
                if (!mod.uns) {
                    // |x|: x < 0 ? -x : x, branch-free
                    const Operand neg = mk(Inst::Op::Neg, x, Operand::none());
                    const Operand below = mk(Inst::Op::Clt, x, Operand::number(0));
                    Inst sel;
                    sel.op = Inst::Op::Select;
                    sel.dst = next++;
                    sel.a = below;
                    sel.b = neg;
                    sel.args.push_back(x);
                    sel.pos = cmp.pos;
                    add.push_back(sel);
                    x = Operand::vreg(sel.dst);
                }
                int s = 0;
                std::uint64_t d0 = d;
                while ((d0 & 1) == 0) {
                    d0 >>= 1;
                    ++s;
                }
                Operand q = mk(Inst::Op::Mul, x, Operand::number(static_cast<std::int64_t>(inverseOdd(d0))));
                if (s > 0) {
                    const Operand lo = mk(Inst::Op::Shr, q, Operand::number(s));  // logical (arith stays false)
                    const Operand hi = mk(Inst::Op::Shl, q, Operand::number(64 - s));
                    q = mk(Inst::Op::Or, lo, hi);
                }
                out.op = cmp.op == Inst::Op::Ceq ? Inst::Op::Cle : Inst::Op::Cgt;
                out.uns = true;
                out.a = q;
                out.b = Operand::number(static_cast<std::int64_t>(UINT64_MAX / d));
            }
            add.push_back(out);
            b.code.erase(b.code.begin() + static_cast<std::ptrdiff_t>(j));
            b.code.insert(b.code.begin() + static_cast<std::ptrdiff_t>(j), add.begin(), add.end());
            j += add.size() - 1;
            changed = true;
        }
    }
    return changed;
}

}  // namespace opt
}  // namespace okaycodegen
