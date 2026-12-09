// Redundancy elimination over the dominator tree: common subexpressions, repeated loads, and compares that a
// dominating branch already decided.
//
// Written from: Muchnick, "Advanced Compiler Design and Implementation", 13.1 (common-subexpression elimination,
// available expressions) and 12.4 (the dominator tree as the scope of a value); Aho, Lam, Sethi, Ullman, "Compilers",
// 9.2.6 (available expressions); the idea of a scoped table walked down the dominator tree is that of Briggs, Cooper
// and Simpson, "Value Numbering" (1997). The form here is our own, for an IR that is not SSA.
//
// The blocks are visited down the dominator tree. A table holds the instructions seen so far on the way from the
// entry: an instruction J that computes what an entry already holds (same operation, same operands, same width and
// flags) becomes a copy of the entry's register. Two kinds of entry:
//   - lasting: every register it reads is set at most once in the function, by an instruction already passed on the
//     way down (or is a parameter, set nowhere), and its own register is set only by it. Its register then holds that
//     value wherever the instruction dominates, so the entry goes to every block below.
//   - passing: anything else. It holds only while none of its registers is set again, and goes only to a block whose
//     single predecessor is the block it came from (straight-line code, where "set again" is seen in order).
// A load is a passing entry that also ends at any store or call (anything that may write memory); loads are merged
// only when the front end promises plain memory (Function::plainLoads: no volatile, no other thread's writes outside
// a call). A branch on a compare tells the block it leads to (when that block has no other predecessor) that the
// compare is true or false there; a later compare of the same operands, or of the opposite sense, becomes 1 or 0.
// That removes a bounds check after a loop test that already checked the same index (OkayScript's `for` over a
// string or slice).
// Registers whose address is taken take no part: a store may change them.
//
// Ranges (interval analysis on the same walk; Cousot and Cousot, "Abstract interpretation" (1977), the interval domain,
// and Moore, "Interval Analysis" (1966), for the arithmetic): a float register may be known to lie in [lo, hi] whenever
// it is not a NaN, and may be known not to be a NaN. A branch on a compare of the register with a constant gives
// both sides a bound (and the true side of <, <=, >, >= and == "not a NaN"); a float add, subtract or multiply of
// known registers and constants gives its result the interval of its operands' corners: IEEE 754 rounding is monotone,
// so the rounded result lies between the rounded corners, with no widening. A result is not a NaN when its operands
// are not and their bounds are finite (no inf - inf, no 0 * inf). An integer "x & m" (m >= 0) lies in [0, m] and a
// logical "x >> s" in [0, 2^(64-s) - 1], and an f64 converted to i64 between its bounds converted. A compare that the range decides becomes 0 or 1. This removes the NaN and range
// checks of `f64 as i64` when the value is known to be a small whole number, and the bounds check of `table[k & 63]`
// for a table of 64 or more entries.
#include "opt/opt.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <tuple>

namespace okaycodegen {
namespace opt {
namespace {

struct Key {
    int op = 0;
    int extra = 0;
    int flags = 0;
    int aKind = 0;
    int aReg = -1;
    std::int64_t aImm = 0;
    int bKind = 0;
    int bReg = -1;
    std::int64_t bImm = 0;
    std::string func;
    bool operator==(const Key& o) const {
        return std::tie(op, extra, flags, aKind, aReg, aImm, bKind, bReg, bImm, func) ==
               std::tie(o.op, o.extra, o.flags, o.aKind, o.aReg, o.aImm, o.bKind, o.bReg, o.bImm, o.func);
    }
};

struct Entry {
    Key key;
    int dst = -1;  // the register that holds the value; -1: the constant imm (a forwarded store of a constant)
    std::int64_t imm = 0;
    int width = 8;     // a forwarded store read by a narrower integer load: the low `width` bytes of dst, extended
    bool uns = false;
    bool lasting = false;
    bool memory = false;
};

// A compare known to give `value` (canonical form: Clt, Cle, Ceq or Cne).
struct Fact {
    Key key;
    bool value = false;
    bool lasting = false;
};

// What is known of a register's value: for a float (fp), every value that is not a NaN is in [lo, hi], and nn says
// it is not a NaN; for an integer, it is in [ilo, ihi] (signed).
struct Range {
    int reg = -1;
    bool fp = false;
    double lo = -std::numeric_limits<double>::infinity();
    double hi = std::numeric_limits<double>::infinity();
    bool nn = false;
    std::int64_t ilo = std::numeric_limits<std::int64_t>::min();
    std::int64_t ihi = std::numeric_limits<std::int64_t>::max();
    bool lasting = false;
};

struct State {
    std::vector<Entry> entries;
    std::vector<Fact> facts;
    std::vector<Range> ranges;
};

double asDouble(std::int64_t bits) {
    double d = 0;
    std::memcpy(&d, &bits, sizeof d);
    return d;
}

bool isCompare(Inst::Op op) {
    return op == Inst::Op::Ceq || op == Inst::Op::Cne || op == Inst::Op::Clt || op == Inst::Op::Cle ||
           op == Inst::Op::Cgt || op == Inst::Op::Cge;
}

// Instructions an entry may be made from: no effect but their register (a Div or Mod may fault, but a second one
// after the first ran faults no more than the first did; a load of plain memory reads what the first one read).
bool eligible(const Inst& in, bool plainLoads) {
    if (in.dst < 0) return false;
    switch (in.op) {
    case Inst::Op::Select:
        return false;  // its third operand (args[0]) is not in the key
    case Inst::Op::Vec:
        return false;  // a vector operation's key would need its vop, lane and picks (design note 61): not shared
    case Inst::Op::Mov: case Inst::Op::Lea: case Inst::Op::LeaFrame: case Inst::Op::Local:
        return false;  // copies are copy propagation's; frame addresses are not values to share
    case Inst::Op::Div: case Inst::Op::Mod:
        return true;
    case Inst::Op::Load: case Inst::Op::GLoad:
        return plainLoads;
    default:
        return pureOp(in);
    }
}

// The low w bytes of v, sign- or zero-extended (what a load of w bytes gives).
std::int64_t narrowed(std::int64_t v, int w, bool uns) {
    if (w >= 8) return v;
    const int bits = 8 * w;
    const std::uint64_t mask = (std::uint64_t{1} << bits) - 1;
    std::uint64_t u = static_cast<std::uint64_t>(v) & mask;
    if (!uns && (u >> (bits - 1)) != 0) u |= ~mask;
    return static_cast<std::int64_t>(u);
}

bool writesMemory(const Inst& in) {
    return in.op == Inst::Op::Store || in.op == Inst::Op::GStore || in.op == Inst::Op::Call ||
           (in.op == Inst::Op::Vec && in.vop == Inst::VecOp::Store);
}

class Pass {
public:
    Pass(Function& f) : f_(f) {}

    void run() {
        g_ = buildCfg(f_);
        idom_ = dominators(g_);
        taken_ = addressTaken(f_);
        const int regs = registerCount(f_);
        defs_.assign(static_cast<std::size_t>(regs), 0);
        for (const Block& b : f_.blocks)
            for (const Inst& in : b.code) forDefs(in, [&](int d) {
                    if (d >= 0 && d < regs) defs_[static_cast<std::size_t>(d)] += 1;
                });
        passed_.assign(static_cast<std::size_t>(regs), 0);
        rep_.assign(static_cast<std::size_t>(regs), -1);
        findAddresses();
        kids_.assign(static_cast<std::size_t>(g_.n), {});
        for (int b = 1; b < g_.n; ++b) {
            const int d = idom_[static_cast<std::size_t>(b)];
            if (d >= 0) kids_[static_cast<std::size_t>(d)].push_back(b);
        }
        // An explicit stack (depth-first down the dominator tree): a long chain of blocks must not overflow the
        // machine stack.
        struct Frame {
            int block;
            State state;
            std::size_t next = 0;
            std::vector<int> marked;  // registers this block marked as passed
        };
        std::vector<Frame> stack;
        stack.push_back({0, State{}, 0, {}});
        visit(stack.back().block, stack.back().state, stack.back().marked);
        while (!stack.empty()) {
            Frame& top = stack.back();
            const auto& ks = kids_[static_cast<std::size_t>(top.block)];
            if (top.next >= ks.size()) {
                for (int r : top.marked) passed_[static_cast<std::size_t>(r)] = 0;
                stack.pop_back();
                continue;
            }
            const int c = ks[top.next++];
            State s = top.next == ks.size() ? enter(top.block, c, std::move(top.state)) : enter(top.block, c, top.state);
            stack.push_back({c, std::move(s), 0, {}});
            Frame& now = stack.back();
            visit(now.block, now.state, now.marked);
        }
    }

private:
    bool takenReg(int r) const {
        return r >= 0 && r < static_cast<int>(taken_.size()) && taken_[static_cast<std::size_t>(r)];
    }
    int find(int r) const {
        // only once its one definition is passed: a read the definition does not dominate sees something else
        while (r >= 0 && r < static_cast<int>(rep_.size()) && rep_[static_cast<std::size_t>(r)] >= 0 &&
               passed_[static_cast<std::size_t>(r)])
            r = rep_[static_cast<std::size_t>(r)];
        return r;
    }
    // Set at most once and that one time already passed on the way down (or never set: a parameter).
    bool stable(int r) const {
        if (r < 0 || r >= static_cast<int>(defs_.size()) || takenReg(r)) return false;
        const int d = defs_[static_cast<std::size_t>(r)];
        return d == 0 || (d == 1 && passed_[static_cast<std::size_t>(r)]);
    }

    Key keyOf(const Inst& in) const {
        Key k;
        k.op = static_cast<int>(in.op);
        k.extra = in.extra;
        k.flags = (in.uns ? 1 : 0) | (in.fp ? 2 : 0) | (in.arith ? 4 : 0) | (in.fpB ? 8 : 0);
        Operand a = in.a;
        Operand b = in.b;
        if (a.kind == Operand::Kind::Reg) a.reg = find(a.reg);
        if (b.kind == Operand::Kind::Reg) b.reg = find(b.reg);
        // Ceq and Cne, and the commutative integer operations, do not care about operand order.
        bool commutes = !in.fp && (in.op == Inst::Op::Add || in.op == Inst::Op::Mul || in.op == Inst::Op::And ||
                                   in.op == Inst::Op::Or || in.op == Inst::Op::Xor || in.op == Inst::Op::Ceq ||
                                   in.op == Inst::Op::Cne);
        // Cgt and Cge are Clt and Cle with the operands swapped.
        if (!in.fp && in.op == Inst::Op::Cgt) {
            k.op = static_cast<int>(Inst::Op::Clt);
            std::swap(a, b);
        } else if (!in.fp && in.op == Inst::Op::Cge) {
            k.op = static_cast<int>(Inst::Op::Cle);
            std::swap(a, b);
        }
        if (commutes && std::make_tuple(static_cast<int>(b.kind), b.reg, b.imm) <
                            std::make_tuple(static_cast<int>(a.kind), a.reg, a.imm))
            std::swap(a, b);
        k.aKind = static_cast<int>(a.kind);
        k.aReg = a.kind == Operand::Kind::Reg ? a.reg : -1;
        k.aImm = a.kind == Operand::Kind::Imm ? a.imm : 0;
        k.bKind = static_cast<int>(b.kind);
        k.bReg = b.kind == Operand::Kind::Reg ? b.reg : -1;
        k.bImm = b.kind == Operand::Kind::Imm ? b.imm : 0;
        k.func = in.func;
        return k;
    }
    // The opposite compare (integers only): !(a < b) is b <= a, !(a <= b) is b < a, !(a == b) is a != b.
    static Key negated(const Key& k) {
        Key n = k;
        if (k.op == static_cast<int>(Inst::Op::Ceq)) n.op = static_cast<int>(Inst::Op::Cne);
        else if (k.op == static_cast<int>(Inst::Op::Cne)) n.op = static_cast<int>(Inst::Op::Ceq);
        else {
            n.op = static_cast<int>(k.op == static_cast<int>(Inst::Op::Clt) ? Inst::Op::Cle : Inst::Op::Clt);
            std::swap(n.aKind, n.bKind);
            std::swap(n.aReg, n.bReg);
            std::swap(n.aImm, n.bImm);
        }
        return n;
    }
    static bool mentions(const Key& k, int r) { return k.aReg == r || k.bReg == r; }

    bool readsTaken(const Inst& in) const {
        bool bad = takenReg(in.dst);
        forUses(in, [&](const Operand& o) {
            if (o.kind == Operand::Kind::Reg && takenReg(o.reg)) bad = true;
        });
        return bad;
    }

    // Forget what a new value of r makes stale.
    void kill(State& s, int r) const {
        s.entries.erase(std::remove_if(s.entries.begin(), s.entries.end(),
                                       [&](const Entry& e) { return !e.lasting && (e.dst == r || mentions(e.key, r)); }),
                        s.entries.end());
        s.facts.erase(std::remove_if(s.facts.begin(), s.facts.end(),
                                     [&](const Fact& x) { return !x.lasting && mentions(x.key, r); }),
                      s.facts.end());
        s.ranges.erase(std::remove_if(s.ranges.begin(), s.ranges.end(), [&](const Range& x) { return x.reg == r; }),
                       s.ranges.end());
    }

    // ---- ranges ----
    const Range* rangeOf(const State& s, int r) const {
        for (auto it = s.ranges.rbegin(); it != s.ranges.rend(); ++it)
            if (it->reg == r) return &*it;
        return nullptr;
    }
    // The float range of an operand of width 8: a constant is its own range; false when nothing is known.
    bool floatRange(const State& s, const Operand& o, Range& out) const {
        if (o.kind == Operand::Kind::Imm) {
            const double v = asDouble(o.imm);
            out = Range();
            out.fp = true;
            if (std::isnan(v)) return true;  // bounds say nothing; not "not a NaN"
            out.lo = out.hi = v;
            out.nn = true;
            return true;
        }
        if (o.kind != Operand::Kind::Reg || takenReg(o.reg)) return false;
        const Range* r = rangeOf(s, o.reg);
        if (!r) r = rangeOf(s, find(o.reg));
        if (!r || !r->fp) return false;
        out = *r;
        return true;
    }
    bool intRange(const State& s, const Operand& o, std::int64_t& lo, std::int64_t& hi) const {
        if (o.kind == Operand::Kind::Imm) {
            lo = hi = o.imm;
            return true;
        }
        if (o.kind != Operand::Kind::Reg || takenReg(o.reg)) return false;
        const Range* r = rangeOf(s, o.reg);
        if (!r) r = rangeOf(s, find(o.reg));
        if (!r || r->fp) return false;
        lo = r->ilo;
        hi = r->ihi;
        return true;
    }
    // A compare that the ranges decide: true, and its value in v.
    bool decided(const State& s, const Inst& in, bool& v) const {
        if (!isCompare(in.op) || in.dst < 0) return false;
        if (in.fp) {
            if (in.extra != 8) return false;
            if (in.a.kind == Operand::Kind::Reg && in.b.kind == Operand::Kind::Reg && in.a.reg == in.b.reg) {
                Range x;  // x == x and x != x: only a NaN differs from itself
                if (!floatRange(s, in.a, x) || !x.nn) return false;
                if (in.op == Inst::Op::Ceq || in.op == Inst::Op::Cle || in.op == Inst::Op::Cge) v = true;
                else v = false;
                return true;
            }
            Range a, b;
            if (!floatRange(s, in.a, a) || !floatRange(s, in.b, b)) return false;
            if (in.a.kind == Operand::Kind::Imm && in.b.kind == Operand::Kind::Imm) return false;  // the folder's
            // A false answer holds for a NaN too (an ordered compare with a NaN is false); a true one needs both not NaN.
            const bool nn = a.nn && b.nn;
            switch (in.op) {
            case Inst::Op::Clt:
                if (nn && a.hi < b.lo) return v = true, true;
                if (a.lo >= b.hi) return v = false, true;
                return false;
            case Inst::Op::Cle:
                if (nn && a.hi <= b.lo) return v = true, true;
                if (a.lo > b.hi) return v = false, true;
                return false;
            case Inst::Op::Cgt:
                if (nn && a.lo > b.hi) return v = true, true;
                if (a.hi <= b.lo) return v = false, true;
                return false;
            case Inst::Op::Cge:
                if (nn && a.lo >= b.hi) return v = true, true;
                if (a.hi < b.lo) return v = false, true;
                return false;
            default:
                return false;
            }
        }
        std::int64_t alo = 0, ahi = 0, blo = 0, bhi = 0;
        if (!intRange(s, in.a, alo, ahi) || !intRange(s, in.b, blo, bhi)) return false;
        if (in.a.kind == Operand::Kind::Imm && in.b.kind == Operand::Kind::Imm) return false;
        if (in.uns && (alo < 0 || blo < 0)) return false;  // unsigned order is the signed one only for values >= 0
        switch (in.op) {
        case Inst::Op::Clt:
            if (ahi < blo) return v = true, true;
            if (alo >= bhi) return v = false, true;
            return false;
        case Inst::Op::Cle:
            if (ahi <= blo) return v = true, true;
            if (alo > bhi) return v = false, true;
            return false;
        case Inst::Op::Cgt:
            if (alo > bhi) return v = true, true;
            if (ahi <= blo) return v = false, true;
            return false;
        case Inst::Op::Cge:
            if (alo >= bhi) return v = true, true;
            if (ahi < blo) return v = false, true;
            return false;
        case Inst::Op::Ceq:
            if (ahi < blo || alo > bhi) return v = false, true;
            return false;
        case Inst::Op::Cne:
            if (ahi < blo || alo > bhi) return v = true, true;
            return false;
        default:
            return false;
        }
    }
    // The range an instruction gives its result, from its operands' (before the result is written).
    bool resultRange(const State& s, const Inst& in, Range& out) const {
        if (in.dst < 0 || takenReg(in.dst)) return false;
        out = Range();
        out.reg = in.dst;
        if (in.fp && in.op == Inst::Op::Cvt) {
            // f64 to i64 (toward zero): a value that is not a NaN and lies strictly inside (-2^63, 2^63) converts
            // exactly, and the conversion is monotone, so the result lies between the converted bounds.
            Range a;
            if (in.extra != 8 || in.b.kind != Operand::Kind::Imm || in.b.imm != -8 || !floatRange(s, in.a, a)) return false;
            const double lim = 9223372036854775808.0;
            if (!a.nn || !(a.lo > -lim) || !(a.hi < lim)) return false;
            out.ilo = static_cast<std::int64_t>(a.lo);
            out.ihi = static_cast<std::int64_t>(a.hi);
            return true;
        }
        if (in.fp) {
            if (in.extra != 8) return false;
            Range a, b;
            if (in.op == Inst::Op::Mov) {
                if (!floatRange(s, in.a, a)) return false;
                out.fp = true;
                out.lo = a.lo;
                out.hi = a.hi;
                out.nn = a.nn;
                return true;
            }
            if (in.op != Inst::Op::Add && in.op != Inst::Op::Sub && in.op != Inst::Op::Mul) return false;
            if (!floatRange(s, in.a, a) || !floatRange(s, in.b, b)) return false;
            if (!std::isfinite(a.lo) || !std::isfinite(a.hi) || !std::isfinite(b.lo) || !std::isfinite(b.hi)) return false;
            out.fp = true;
            if (in.op == Inst::Op::Add) {
                out.lo = a.lo + b.lo;
                out.hi = a.hi + b.hi;
            } else if (in.op == Inst::Op::Sub) {
                out.lo = a.lo - b.hi;
                out.hi = a.hi - b.lo;
            } else {
                const double c[4] = {a.lo * b.lo, a.lo * b.hi, a.hi * b.lo, a.hi * b.hi};
                out.lo = std::min(std::min(c[0], c[1]), std::min(c[2], c[3]));
                out.hi = std::max(std::max(c[0], c[1]), std::max(c[2], c[3]));
            }
            out.nn = a.nn && b.nn;  // finite operands: no inf - inf or 0 * inf
            return true;
        }
        if (in.op == Inst::Op::And && in.b.kind == Operand::Kind::Imm && in.b.imm >= 0) {
            out.ilo = 0;
            out.ihi = in.b.imm;
            return true;
        }
        if (in.op == Inst::Op::Shr && !in.arith && in.b.kind == Operand::Kind::Imm && in.b.imm >= 1 && in.b.imm <= 63) {
            out.ilo = 0;
            out.ihi = static_cast<std::int64_t>((~std::uint64_t{0}) >> in.b.imm);
            return true;
        }
        if (in.op == Inst::Op::Mov && in.uns && (in.extra == 1 || in.extra == 2 || in.extra == 4)) {
            out.ilo = 0;
            out.ihi = static_cast<std::int64_t>((std::uint64_t{1} << (8 * in.extra)) - 1);
            return true;
        }
        if (in.op == Inst::Op::Mov && in.extra == 8) {
            std::int64_t lo = 0, hi = 0;
            if (in.a.kind != Operand::Kind::Reg || !intRange(s, in.a, lo, hi)) return false;
            out.ilo = lo;
            out.ihi = hi;
            return true;
        }
        return false;
    }
    // What the branch of block p on a float compare tells the side `taken` about the compared register.
    void edgeRange(State& s, const Key& k, bool taken) const {
        if ((k.flags & 2) == 0 || k.extra != 8) return;
        const auto op = static_cast<Inst::Op>(k.op);
        const bool regA = k.aKind == static_cast<int>(Operand::Kind::Reg);
        const bool regB = k.bKind == static_cast<int>(Operand::Kind::Reg);
        if (regA && regB && k.aReg == k.bReg) {  // x != x false or x == x true: x is not a NaN
            if ((op == Inst::Op::Cne && !taken) || (op == Inst::Op::Ceq && taken)) narrow(s, k.aReg, -HUGE_VAL, HUGE_VAL, true);
            return;
        }
        int r = -1;
        double c = 0;
        Inst::Op rel = op;  // the compare as "r rel c"
        if (regA && k.bKind == static_cast<int>(Operand::Kind::Imm)) {
            r = k.aReg;
            c = asDouble(k.bImm);
        } else if (regB && k.aKind == static_cast<int>(Operand::Kind::Imm)) {
            r = k.bReg;
            c = asDouble(k.aImm);
            if (op == Inst::Op::Clt) rel = Inst::Op::Cgt;
            else if (op == Inst::Op::Cle) rel = Inst::Op::Cge;
            else if (op == Inst::Op::Cgt) rel = Inst::Op::Clt;
            else if (op == Inst::Op::Cge) rel = Inst::Op::Cle;
        } else {
            return;
        }
        if (std::isnan(c) || r < 0 || takenReg(r)) return;
        const double inf = HUGE_VAL;
        switch (rel) {
        case Inst::Op::Clt:
        case Inst::Op::Cle:  // true: r <= c, not a NaN; false: r >= c or a NaN
            if (taken) narrow(s, r, -inf, c, true);
            else narrow(s, r, c, inf, false);
            break;
        case Inst::Op::Cgt:
        case Inst::Op::Cge:
            if (taken) narrow(s, r, c, inf, true);
            else narrow(s, r, -inf, c, false);
            break;
        case Inst::Op::Ceq:
            if (taken) narrow(s, r, c, c, true);
            break;
        case Inst::Op::Cne:
            if (!taken) narrow(s, r, c, c, true);
            break;
        default:
            break;
        }
    }
    // r's float range met with [lo, hi] (and "not a NaN" when nn).
    void narrow(State& s, int r, double lo, double hi, bool nn) const {
        Range now;
        now.fp = true;
        const Range* old = rangeOf(s, r);
        if (old && old->fp) now = *old;
        now.reg = r;
        now.fp = true;
        now.lo = std::max(now.lo, lo);
        now.hi = std::min(now.hi, hi);
        now.nn = now.nn || nn;
        now.lasting = stable(r);
        s.ranges.push_back(now);
    }

    // The table a dominator-tree child c of p starts with.
    // `at` by value: the walk moves the parent's state in for its last child, which it no longer needs (design note
    // 115: a long chain of blocks, each the one child of the one before, copied its whole table at every step).
    State enter(int p, int c, State at) const {
        const auto& preds = g_.pred[static_cast<std::size_t>(c)];
        if (preds.size() != 1 || preds[0] != p) {
            State s;
            for (const Entry& e : at.entries)
                if (e.lasting) s.entries.push_back(e);
            for (const Fact& x : at.facts)
                if (x.lasting) s.facts.push_back(x);
            for (const Range& x : at.ranges)
                if (x.lasting) s.ranges.push_back(x);
            return s;
        }
        State s = std::move(at);
        const Block& pb = f_.blocks[static_cast<std::size_t>(p)];
        const Inst* br = nullptr;
        for (const Inst& in : pb.code)
            if (terminatesBlock(in.op)) {
                br = &in;
                break;
            }
        if (br && br->op == Inst::Op::Br && br->label != br->label2 && br->a.kind == Operand::Kind::Reg) {
            const std::string& name = f_.blocks[static_cast<std::size_t>(c)].name;
            const bool taken = name == br->label;
            const int cond = br->a.reg;
            for (const Entry& e : s.entries) {  // the parent's entries: this loop adds only facts and ranges
                if (e.dst != cond || e.memory || !isCompare(static_cast<Inst::Op>(e.key.op))) continue;
                if ((e.key.flags & 2) != 0) {
                    edgeRange(s, e.key, taken);
                    break;
                }
                const auto op = static_cast<Inst::Op>(e.key.op);
                if (!isCompare(op)) continue;
                Fact x;
                x.key = e.key;
                x.value = taken;
                x.lasting = (e.key.aKind != static_cast<int>(Operand::Kind::Reg) || stable(e.key.aReg)) &&
                            (e.key.bKind != static_cast<int>(Operand::Kind::Reg) || stable(e.key.bReg));
                s.facts.push_back(x);
                break;
            }
        }
        return s;
    }

    void toCopy(Inst& in, int from) const {
        const bool fp = in.fp;
        Inst c;
        c.op = Inst::Op::Mov;
        c.dst = in.dst;
        c.a = Operand::vreg(from);
        c.extra = 8;
        c.fp = fp;
        c.pos = in.pos;
        in = c;
    }
    void toValue(Inst& in, std::int64_t v) const {
        Inst c;
        c.op = Inst::Op::Mov;
        c.dst = in.dst;
        c.a = Operand::number(v);
        c.extra = 8;
        c.pos = in.pos;
        in = c;
    }
    void toConst(Inst& in, bool v) const {
        Inst c;
        c.op = Inst::Op::Mov;
        c.dst = in.dst;
        c.a = Operand::number(v ? 1 : 0);
        c.extra = 8;
        c.pos = in.pos;
        in = c;
    }

    void visit(int b, State& s, std::vector<int>& marked) {
        Block& blk = f_.blocks[static_cast<std::size_t>(b)];
        for (Inst& in : blk.code) {
            if (in.op == Inst::Op::Call && in.noReturn) break;  // nothing after it runs
            bool done = false;
            bool known = false;
            if (!readsTaken(in) && decided(s, in, known)) {
                toConst(in, known);
                defined(s, in, marked);
                continue;
            }
            if (eligible(in, f_.plainLoads) && !readsTaken(in)) {
                Key k = keyOf(in);
                bool selfRead = k.aReg == in.dst || k.bReg == in.dst;
                if (!in.fp && isCompare(in.op)) {
                    for (const Fact& x : s.facts) {
                        if (x.key == k) {
                            toConst(in, x.value);
                            done = true;
                            break;
                        }
                        if (x.key == negated(k)) {
                            toConst(in, !x.value);
                            done = true;
                            break;
                        }
                    }
                }
                if (!done) {
                    for (const Entry& e : s.entries) {
                        if (!(e.key == k) || (e.dst == in.dst && e.dst >= 0)) continue;
                        if (e.dst < 0) {
                            toValue(in, e.imm);
                        } else {
                            toCopy(in, e.dst);
                            if (e.width < 8) {  // a narrowing move: the bytes a narrow load reads, extended as it does
                                in.extra = e.width;
                                in.uns = e.uns;
                            }
                        }
                        done = true;
                        break;
                    }
                }
                if (done) {
                    defined(s, in, marked);
                    // a register set once, now a copy of a register that never changes: read through it
                    const int d = in.dst;
                    if (in.op == Inst::Op::Mov && in.a.kind == Operand::Kind::Reg && stable(d) && stable(in.a.reg))
                        rep_[static_cast<std::size_t>(d)] = in.a.reg;
                    continue;
                }
                defined(s, in, marked);
                if (!selfRead) {
                    Entry e;
                    e.key = k;
                    e.dst = in.dst;
                    e.memory = in.op == Inst::Op::Load || in.op == Inst::Op::GLoad;
                    e.lasting = !e.memory && stable(in.dst) &&
                                (k.aKind != static_cast<int>(Operand::Kind::Reg) || stable(k.aReg)) &&
                                (k.bKind != static_cast<int>(Operand::Kind::Reg) || stable(k.bReg));
                    s.entries.push_back(e);
                }
                continue;
            }
            if (in.op == Inst::Op::Store) {
                // a load stays known when its bytes cannot be the stored ones (same base register, other offsets)
                s.entries.erase(std::remove_if(s.entries.begin(), s.entries.end(),
                                               [&](const Entry& e) {
                                                   return e.memory && !disjoint(e.key, in.a, in.extra == 0 ? 8 : in.extra);
                                               }),
                                s.entries.end());
            } else if (writesMemory(in)) {
                s.entries.erase(std::remove_if(s.entries.begin(), s.entries.end(), [](const Entry& e) { return e.memory; }),
                                s.entries.end());
            }
            defined(s, in, marked);
            if (in.op == Inst::Op::Store && f_.plainLoads) forward(s, in);
            if (terminatesBlock(in.op)) break;
        }
    }

    // Where an address register points: a base register (set at most once, address not taken) and a byte offset,
    // through "r = b + constant" chains of registers set once.
    struct Addr {
        int base = -1;
        std::int64_t off = 0;
    };
    void findAddresses() {
        addr_.assign(defs_.size(), Addr{});
        for (std::size_t r = 0; r < defs_.size(); ++r)
            if (defs_[r] <= 1 && !takenReg(static_cast<int>(r))) addr_[r] = Addr{static_cast<int>(r), 0};
        for (int round = 0; round < 4; ++round)
            for (const Block& b : f_.blocks)
                for (const Inst& in : b.code) {
                    if (in.op != Inst::Op::Add || in.fp || in.dst < 0 || in.a.kind != Operand::Kind::Reg || in.a.reg == in.dst ||
                        in.b.kind != Operand::Kind::Imm || in.a.reg < 0 || in.a.reg >= static_cast<int>(addr_.size()))
                        continue;
                    const auto d = static_cast<std::size_t>(in.dst);
                    const Addr from = addr_[static_cast<std::size_t>(in.a.reg)];
                    if (addr_[d].base < 0 || from.base < 0 || in.b.imm > (1 << 30) || in.b.imm < -(1 << 30)) continue;
                    addr_[d] = Addr{from.base, from.off + in.b.imm};
                }
    }
    // True when a load of the entry's address and width cannot overlap a store of `width` bytes at `at`.
    bool disjoint(const Key& load, const Operand& at, int width) const {
        if (load.aKind != static_cast<int>(Operand::Kind::Reg) || at.kind != Operand::Kind::Reg) return false;
        if (load.aReg < 0 || at.reg < 0 || load.aReg >= static_cast<int>(addr_.size()) ||
            at.reg >= static_cast<int>(addr_.size()))
            return false;
        const Addr x = addr_[static_cast<std::size_t>(load.aReg)];
        const Addr y = addr_[static_cast<std::size_t>(find(at.reg))];
        if (x.base < 0 || x.base != y.base) return false;
        return x.off + load.extra <= y.off || y.off + width <= x.off;
    }
    // After "store at, v, w": a load of w bytes at `at` reads v's low w bytes (store-to-load forwarding): an integer
    // load becomes a narrowing move of v (or the constant, narrowed), a float load of 4 or 8 bytes a copy of v (a float's
    // upper bytes are unspecified).
    void forward(State& s, const Inst& st) const {
        if (st.a.kind != Operand::Kind::Reg || takenReg(st.a.reg)) return;
        const int w = st.extra == 0 ? 8 : st.extra;
        const bool reg = st.b.kind == Operand::Kind::Reg && !takenReg(st.b.reg);
        if (!reg && st.b.kind != Operand::Kind::Imm) return;
        Inst ld;
        ld.op = Inst::Op::Load;
        ld.a = st.a;
        ld.extra = w;
        if (w != 1 && w != 2 && w != 4 && w != 8) return;
        auto add = [&](bool fp, bool uns) {
            ld.fp = fp;
            ld.uns = uns;
            Entry e;
            e.key = keyOf(ld);
            e.memory = true;
            e.dst = reg ? st.b.reg : -1;
            e.imm = reg ? 0 : narrowed(st.b.imm, w, uns);
            e.width = fp ? 8 : w;
            e.uns = uns;
            s.entries.push_back(e);
        };
        add(false, false);
        add(false, true);
        if (reg && (w == 4 || w == 8)) add(true, false);
    }

    void defined(State& s, const Inst& in, std::vector<int>& marked) {
        Range r;
        const bool ranged = resultRange(s, in, r);
        forDefs(in, [&](int d) {
            kill(s, d);
            if (d >= 0 && d < static_cast<int>(passed_.size()) && !passed_[static_cast<std::size_t>(d)]) {
                passed_[static_cast<std::size_t>(d)] = 1;
                marked.push_back(d);
            }
        });
        if (ranged) {
            r.lasting = stable(r.reg);
            s.ranges.push_back(r);
        }
    }

    Function& f_;
    Cfg g_;
    std::vector<int> idom_;
    std::vector<char> taken_;
    std::vector<int> defs_;
    std::vector<char> passed_;
    std::vector<int> rep_;
    std::vector<Addr> addr_;
    std::vector<std::vector<int>> kids_;
};

}  // namespace

void eliminateRedundancy(Function& f) {
    if (!understood(f)) return;
    Pass(f).run();
}

}  // namespace opt
}  // namespace okaycodegen
