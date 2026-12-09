// Constant folding, constant and copy propagation, and simple algebra, on the IR's mutable registers.
//
// The analysis is a forward dataflow over the blocks. Each register has a cell: unknown yet, a constant, a copy of
// another register, or many values; two paths join to the cell both agree on. A branch on a constant is followed
// to one side only, so code that can never run adds nothing to the facts (the idea of Wegman and Zadeck, "Constant
// Propagation with Conditional Branches", 1991, on a form that is not SSA). The integer rules are those of two's
// complement and ISO/IEC 9899: results wrap, a division by a constant zero or INT64_MIN / -1 is left for run
// time, and a shift count outside 0..63 is not folded. Float instructions whose operands are all constants are folded
// by foldFloatConstant (below) only when the IEEE 754 result is the same bits on every target.
#include "opt/opt.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace okaycodegen {
namespace opt {
namespace {

std::int64_t fitWidth(std::int64_t v, int width, bool uns) {
    if (width >= 8 || width <= 0) return v;
    std::uint64_t mask = width >= 4 ? 0xffffffffull : width == 2 ? 0xffffull : 0xffull;
    std::uint64_t bits = static_cast<std::uint64_t>(v) & mask;
    if (!uns && (bits & (1ull << (width * 8 - 1)))) bits |= ~mask;
    return static_cast<std::int64_t>(bits);
}

bool asImm(const Operand& o, std::int64_t& v) {
    if (o.kind != Operand::Kind::Imm) return false;
    v = o.imm;
    return true;
}

bool cmpFold(Inst::Op op, std::uint64_t x, std::uint64_t y, bool uns, bool& out) {
    std::int64_t sx = static_cast<std::int64_t>(x);
    std::int64_t sy = static_cast<std::int64_t>(y);
    switch (op) {
    case Inst::Op::Ceq: out = x == y; return true;
    case Inst::Op::Cne: out = x != y; return true;
    case Inst::Op::Clt: out = uns ? x < y : sx < sy; return true;
    case Inst::Op::Cle: out = uns ? x <= y : sx <= sy; return true;
    case Inst::Op::Cgt: out = uns ? x > y : sx > sy; return true;
    case Inst::Op::Cge: out = uns ? x >= y : sx >= sy; return true;
    default: return false;
    }
}

// The value of an integer instruction whose operands are constants, when it is safe to compute it here.
bool foldInst(const Inst& in, std::int64_t& out) {
    if (in.fp) return false;
    std::int64_t x = 0;
    std::int64_t y = 0;
    if (in.op == Inst::Op::Mov && asImm(in.a, x)) {
        out = fitWidth(x, in.extra, in.uns);
        return true;
    }
    if (in.op == Inst::Op::Neg && asImm(in.a, x)) {
        out = static_cast<std::int64_t>(0 - static_cast<std::uint64_t>(x));
        return true;
    }
    if (in.op == Inst::Op::Not && asImm(in.a, x)) {
        out = static_cast<std::int64_t>(~static_cast<std::uint64_t>(x));
        return true;
    }
    if (in.op == Inst::Op::Bit) {  // a bit operation or overflow test of constants (ir/ir.hpp foldBit)
        if (!asImm(in.a, x) || (!bitUnary(bitOp(in)) && !asImm(in.b, y))) return false;
        out = static_cast<std::int64_t>(foldBit(in, static_cast<std::uint64_t>(x), static_cast<std::uint64_t>(y)));
        return true;
    }
    if (!asImm(in.a, x) || !asImm(in.b, y)) return false;
    switch (in.op) {
    case Inst::Op::Add:
        out = static_cast<std::int64_t>(static_cast<std::uint64_t>(x) + static_cast<std::uint64_t>(y));
        return true;
    case Inst::Op::Sub:
        out = static_cast<std::int64_t>(static_cast<std::uint64_t>(x) - static_cast<std::uint64_t>(y));
        return true;
    case Inst::Op::Mul:
        out = static_cast<std::int64_t>(static_cast<std::uint64_t>(x) * static_cast<std::uint64_t>(y));
        return true;
    case Inst::Op::And: out = x & y; return true;
    case Inst::Op::Or: out = x | y; return true;
    case Inst::Op::Xor: out = x ^ y; return true;
    case Inst::Op::Shl:
    case Inst::Op::Shr: {
        if (y < 0 || y > 63) return false;
        auto ux = static_cast<std::uint64_t>(x);
        unsigned s = static_cast<unsigned>(y);
        if (in.op == Inst::Op::Shr && in.arith) out = x < 0 ? ~static_cast<std::int64_t>(~ux >> s) : static_cast<std::int64_t>(ux >> s);
        else out = static_cast<std::int64_t>(in.op == Inst::Op::Shl ? (ux << s) : (ux >> s));
        return true;
    }
    case Inst::Op::Div:
    case Inst::Op::Mod:
        if (y == 0 || (!in.uns && x == INT64_MIN && y == -1)) return false;
        if (in.uns) {
            auto ux = static_cast<std::uint64_t>(x), uy = static_cast<std::uint64_t>(y);
            out = static_cast<std::int64_t>(in.op == Inst::Op::Div ? ux / uy : ux % uy);
            return true;
        }
        out = in.op == Inst::Op::Div ? x / y : x % y;
        return true;
    default:
        break;
    }
    bool bit = false;
    if (!cmpFold(in.op, static_cast<std::uint64_t>(x), static_cast<std::uint64_t>(y), in.uns, bit)) return false;
    out = bit ? 1 : 0;
    return true;
}

void makeConst(Inst& in, std::int64_t v) {
    in.op = Inst::Op::Mov;
    in.a = Operand::number(v);
    in.b = Operand::none();
    in.extra = 8;
    in.uns = false;
    in.arith = false;
    in.args.clear();
    in.memArgs.clear();
    in.fpArgs.clear();
    in.fpWidths.clear();
    in.func.clear();
    in.label.clear();
    in.label2.clear();
    in.labels.clear();
}

void makeCopy(Inst& in, const Operand& from) {
    Operand x = from;
    makeConst(in, 0);
    in.a = x;
}

bool isReg(const Operand& o) { return o.kind == Operand::Kind::Reg; }
// The float constant v (an f32's bits in the low 32 bits when width is 4) is a NaN: all exponent bits set and a
// fraction that is not zero (IEEE 754-2019 3.4).
bool floatImmIsNan(std::int64_t v, int width) {
    const auto u = static_cast<std::uint64_t>(v);
    if (width == 4) return ((u >> 23) & 0xff) == 0xff && (u & 0x7fffff) != 0;
    return ((u >> 52) & 0x7ff) == 0x7ff && (u & 0xfffffffffffffull) != 0;
}
bool isImmOf(const Operand& o, std::int64_t v) { return o.kind == Operand::Kind::Imm && o.imm == v; }
bool sameReg(const Operand& a, const Operand& b) { return isReg(a) && isReg(b) && a.reg == b.reg; }

bool floatFoldable(Inst::Op op) {
    switch (op) {
    case Inst::Op::Add: case Inst::Op::Sub: case Inst::Op::Mul: case Inst::Op::Div: case Inst::Op::Sqrt:
    case Inst::Op::Xor: case Inst::Op::Cvt: case Inst::Op::Ceq: case Inst::Op::Cne: case Inst::Op::Clt:
    case Inst::Op::Cle: case Inst::Op::Cgt: case Inst::Op::Cge:
        return true;
    default:
        return false;
    }
}

// Folds an integer instruction whose operands are known, or rewrites it by an algebraic identity into a copy, a
// constant or a cheaper operation. A branch on a constant becomes a jump. With floats, a float instruction whose
// operands are constants is folded too (foldFloatConstant).
void simplify(Inst& in, bool floats) {
    if (in.op == Inst::Op::Vec) return;  // design note 61: nothing to fold
    if (in.op == Inst::Op::Switch) {
        foldSwitch(in);
        return;
    }
    if (in.op == Inst::Op::Br) {
        if (in.a.kind == Operand::Kind::Imm) {
            in.label = in.a.imm != 0 ? in.label : in.label2;
            in.op = Inst::Op::Jmp;
            in.label2.clear();
            in.a = Operand::none();
        }
        return;
    }
    if (in.op == Inst::Op::Select) {
        // a known condition, or the same value on both sides: a copy
        const Operand no = in.args.empty() ? Operand::none() : in.args[0];
        const bool same = in.b.kind == no.kind && (in.b.kind == Operand::Kind::Reg ? in.b.reg == no.reg : in.b.imm == no.imm);
        if (in.a.kind == Operand::Kind::Imm || same) makeCopy(in, in.a.kind == Operand::Kind::Imm && in.a.imm == 0 ? no : in.b);
        return;
    }
    if (in.fp && (in.op == Inst::Op::Add || in.op == Inst::Op::Mul) && in.a.kind == Operand::Kind::Imm && isReg(in.b) &&
        !floatImmIsNan(in.a.imm, in.extra)) {
        // A float sum or product is the same value in either order (IEEE 754-2019 6.3 and 5.4.1: also the sign of a
        // zero); with one NaN operand the result is that NaN either way, so only a constant that is not a NaN moves.
        // The constant goes second: the register can then share the result's register (ir/ir.cpp's hint) and the
        // constant be the instruction's memory operand (x86-64's constant pool).
        std::swap(in.a, in.b);
    }
    if (in.fp && in.dst >= 0) {
        std::int64_t v = 0;
        if (floats && foldFloatConstant(in, v)) {
            makeConst(in, v);
            in.fp = false;
            in.fpB = false;
        }
        return;
    }
    if (in.dst < 0) return;
    std::int64_t folded = 0;
    if (foldInst(in, folded)) {
        // A Mov that is already "mov v, imm" with the full width is left as it is.
        if (!(in.op == Inst::Op::Mov && in.extra >= 8 && in.a.kind == Operand::Kind::Imm)) makeConst(in, folded);
        return;
    }
    switch (in.op) {
    case Inst::Op::Add:
    case Inst::Op::Mul:
    case Inst::Op::And:
    case Inst::Op::Or:
    case Inst::Op::Xor:
        if (in.a.kind == Operand::Kind::Imm && isReg(in.b)) std::swap(in.a, in.b);  // the constant goes second
        break;
    default:
        break;
    }
    const Operand a = in.a;
    const Operand b = in.b;
    switch (in.op) {
    case Inst::Op::Add:
    case Inst::Op::Sub:
    case Inst::Op::Or:
    case Inst::Op::Xor:
        if (isImmOf(b, 0)) makeCopy(in, a);
        else if (in.op == Inst::Op::Sub && sameReg(a, b)) makeConst(in, 0);
        else if (in.op == Inst::Op::Xor && sameReg(a, b)) makeConst(in, 0);
        else if (in.op == Inst::Op::Or && sameReg(a, b)) makeCopy(in, a);
        else if (in.op == Inst::Op::Or && isImmOf(b, -1)) makeConst(in, -1);
        break;
    case Inst::Op::Mul:
        if (isImmOf(b, 1)) makeCopy(in, a);
        else if (isImmOf(b, 0)) makeConst(in, 0);
        else if (b.kind == Operand::Kind::Imm && b.imm > 1 && (b.imm & (b.imm - 1)) == 0) {
            int k = 0;
            while ((std::int64_t{1} << k) != b.imm) ++k;
            in.op = Inst::Op::Shl;
            in.b = Operand::number(k);
            in.uns = false;
        }
        break;
    case Inst::Op::And:
        if (isImmOf(b, 0)) makeConst(in, 0);
        else if (isImmOf(b, -1) || sameReg(a, b)) makeCopy(in, a);
        break;
    case Inst::Op::Shl:
    case Inst::Op::Shr:
        if (isImmOf(b, 0)) makeCopy(in, a);
        break;
    case Inst::Op::Div:
        if (isImmOf(b, 1)) {
            makeCopy(in, a);
        } else if (in.uns && b.kind == Operand::Kind::Imm && b.imm > 1 && (b.imm & (b.imm - 1)) == 0) {
            // unsigned x / 2^k is a logical shift right by k, exactly
            int k = 0;
            while ((std::int64_t{1} << k) != b.imm) ++k;
            in.op = Inst::Op::Shr;
            in.b = Operand::number(k);
            in.arith = false;
        }
        break;
    case Inst::Op::Mod:
        if (isImmOf(b, 1)) {
            makeConst(in, 0);
        } else if (in.uns && b.kind == Operand::Kind::Imm && b.imm > 1 && (b.imm & (b.imm - 1)) == 0) {
            // unsigned x % 2^k keeps the low k bits, exactly
            in.op = Inst::Op::And;
            in.b = Operand::number(b.imm - 1);
            in.uns = false;
        }
        break;
    case Inst::Op::Ceq:
    case Inst::Op::Cle:
    case Inst::Op::Cge:
        if (sameReg(a, b)) makeConst(in, 1);
        break;
    case Inst::Op::Cne:
    case Inst::Op::Clt:
    case Inst::Op::Cgt:
        if (sameReg(a, b)) makeConst(in, 0);
        break;
    default:
        break;
    }
}

// ---- the facts ----

struct Cell {
    // 16 bytes, not 24 (the fields in this order): propagate keeps two of these per register per block (design note 115)
    std::int32_t kind;  // 0 unknown yet, 1 constant, 2 copy of src, 3 many values
    std::int32_t src;
    std::int64_t n;
    Cell(int k = 0, std::int64_t value = 0, int from = -1) : kind(k), src(from), n(value) {}
};
static_assert(sizeof(Cell) == 16, "a cell is two words");
const Cell kMany{3, 0, -1};

Cell joinCell(const Cell& a, const Cell& b) {
    if (a.kind == 0) return b;
    if (b.kind == 0) return a;
    if (a.kind == 3 || b.kind == 3) return kMany;
    if (a.kind == 1 && b.kind == 1 && a.n == b.n) return a;
    if (a.kind == 2 && b.kind == 2 && a.src == b.src) return a;
    return kMany;
}

void joinState(std::vector<Cell>& dst, const std::vector<Cell>& src) {
    if (dst.size() < src.size()) dst.resize(src.size());
    for (std::size_t i = 0; i < dst.size(); ++i) dst[i] = joinCell(dst[i], i < src.size() ? src[i] : Cell{});
}

bool sameState(const std::vector<Cell>& a, const std::vector<Cell>& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (a[i].kind != b[i].kind || a[i].n != b[i].n || a[i].src != b[i].src) return false;
    return true;
}

void defReg(std::vector<Cell>& st, int r, Cell now) {
    if (r < 0) return;
    if (r >= static_cast<int>(st.size())) st.resize(static_cast<std::size_t>(r + 1));
    for (Cell& c : st)
        if (c.kind == 2 && c.src == r) c = kMany;
    if (now.kind == 2 && now.src == r) now = kMany;
    st[static_cast<std::size_t>(r)] = now;
}

bool isTaken(const std::vector<char>& taken, int r) {
    return r >= 0 && r < static_cast<int>(taken.size()) && taken[static_cast<std::size_t>(r)];
}

void transfer(const Inst& in, std::vector<Cell>& st, const std::vector<char>& taken) {
    if (in.op == Inst::Op::Call && in.b.kind == Operand::Kind::Reg) defReg(st, in.b.reg, kMany);
    if (in.dst < 0) return;
    if (isTaken(taken, in.dst)) {
        defReg(st, in.dst, kMany);
        return;
    }
    // a copy of all 8 bytes of a register nobody takes the address of
    auto fullCopy = [&] {
        return in.op == Inst::Op::Mov && in.a.kind == Operand::Kind::Reg && in.extra >= 8 && !isTaken(taken, in.a.reg);
    };
    // what the copy's result is: the source's constant (integers only) or the register the source copies
    auto copied = [&](bool constants) {
        Cell now{2, 0, in.a.reg};
        if (in.a.reg >= 0 && in.a.reg < static_cast<int>(st.size())) {
            const Cell& s = st[static_cast<std::size_t>(in.a.reg)];
            if (constants && s.kind == 1) now = Cell{1, s.n, -1};
            else if (s.kind == 2 && s.src >= 0) now = Cell{2, 0, s.src};
        }
        return now;
    };
    if (in.op == Inst::Op::Vec) {  // a vector copy (all 16 bytes) is a copy (design note 61); other results are not known
        const bool vecCopy = in.vop == Inst::VecOp::Mov && in.a.kind == Operand::Kind::Reg && !isTaken(taken, in.a.reg);
        defReg(st, in.dst, vecCopy ? copied(false) : kMany);
        return;
    }
    if (in.fp) {  // a float copy (all 8 bytes) is a copy; any other float result is not known here
        defReg(st, in.dst, fullCopy() ? copied(false) : kMany);
        return;
    }
    if (in.op == Inst::Op::Mov && in.a.kind == Operand::Kind::Imm) {
        defReg(st, in.dst, Cell{1, fitWidth(in.a.imm, in.extra, in.uns), -1});
        return;
    }
    // A narrowing move (extra below 8: the low bytes, sign- or zero-extended) is not a copy: (unsigned
    // char)c of a char parameter c kept c's sign bits, (int)v of a long v all of v.
    if (fullCopy()) {
        defReg(st, in.dst, copied(true));
        return;
    }
    defReg(st, in.dst, kMany);
}

void applyCell(Operand& o, const std::vector<Cell>& st, bool asValue) {
    if (o.kind != Operand::Kind::Reg || o.reg < 0 || o.reg >= static_cast<int>(st.size())) return;
    const Cell& c = st[static_cast<std::size_t>(o.reg)];
    if (asValue && c.kind == 1) {
        o = Operand::number(c.n);
        return;
    }
    if (c.kind == 2 && c.src >= 0 && c.src != o.reg) o.reg = c.src;
}

// Puts known constants and the originals of copies into an instruction's operands. A float instruction is left
// alone (its operands are not integers), and so are float call arguments, Lea's operand (a register whose address
// is taken) and a Call's second result.
void rewriteUses(Inst& in, const std::vector<Cell>& st, bool floats) {
    if (in.op == Inst::Op::Lea) return;
    if (in.op == Inst::Op::Vec) {
        // design note 61: a vector operand reads the original of a copy only; a scalar one (a lane value, a shift count)
        // may take a constant; a load's or store's address stays a register
        std::vector<const Operand*> vecs;
        forVecOperands(in, [&](Operand& o) { vecs.push_back(&o); });
        auto isVec = [&](const Operand& o) { return std::find(vecs.begin(), vecs.end(), &o) != vecs.end(); };
        const bool address = in.vop == Inst::VecOp::Load || in.vop == Inst::VecOp::Store;
        applyCell(in.a, st, !isVec(in.a) && !address && !in.fp);
        applyCell(in.b, st, !isVec(in.b) && !in.fp);
        for (Operand& arg : in.args) applyCell(arg, st, !in.fp);
        return;
    }
    // a float operand, argument or result can still read the original of a copy (the same bits); it takes no constant
    for (Operand& arg : in.fpArgs) applyCell(arg, st, false);
    if (floats && in.fp && in.dst >= 0 && floatFoldable(in.op)) {
        // every operand a known constant and the result one the targets agree on: take the constants (simplify folds)
        Inst probe = in;
        applyCell(probe.a, st, true);
        if (in.op != Inst::Op::Sqrt && in.op != Inst::Op::Cvt) applyCell(probe.b, st, true);
        std::int64_t v = 0;
        if (foldFloatConstant(probe, v)) {
            in.a = probe.a;
            in.b = probe.b;
            return;
        }
    }
    if (in.fp) {
        applyCell(in.a, st, false);
        if (in.op != Inst::Op::Call) applyCell(in.b, st, false);
        for (Operand& arg : in.args) applyCell(arg, st, true);
        return;
    }
    bool addrA = in.op == Inst::Op::Load || in.op == Inst::Op::Store || (in.op == Inst::Op::Call && in.func.empty());
    applyCell(in.a, st, !addrA);
    if (in.op != Inst::Op::Call) applyCell(in.b, st, true);
    for (Operand& arg : in.args) applyCell(arg, st, true);
    for (Operand& word : in.memArgs) applyCell(word, st, true);
}

// Runs one block over a state. With mutate, the instructions are rewritten; without, a copy is analysed. feasible
// gets the blocks control can go to next.
void walk(Block& b, std::vector<Cell>& st, const std::vector<char>& taken, bool mutate, const Cfg& g, int self,
          std::vector<int>* feasible) {
    bool ended = false;
    for (std::size_t k = 0; k < b.code.size(); ++k) {
        Inst scratch;
        Inst* p = &b.code[k];
        if (!mutate) {
            scratch = *p;
            p = &scratch;
        }
        // Floats are folded only when rewriting, with the facts of the finished analysis. Folding them while the
        // analysis still runs would be optimistic: on its first pass round a loop, a loop counter is still its
        // starting value, so "i as double" would be a constant whose copies, once the counter is known to vary, are
        // joined with a register copy into "many values" that the next rounds keep (the iteration below replaces
        // states, it does not search for the least one), losing copy propagation the integer facts already had.
        rewriteUses(*p, st, mutate);
        simplify(*p, mutate);
        transfer(*p, st, taken);
        auto go = [&](const std::string& label) {
            if (!feasible) return;
            auto it = g.id.find(label);
            if (it != g.id.end()) feasible->push_back(it->second);
        };
        if (terminatesBlock(p->op)) {
            forEachSuccessor(*p, go);
            ended = true;
        }
        if (ended) break;
    }
    if (!ended && feasible && self + 1 < g.n) feasible->push_back(self + 1);
}

// Cells for every block at once: n blocks times registers. A function bigger than this keeps only the
// per-block folding below; the pass only improves code, so leaving it out changes no result.
constexpr long long kMaxCells = 8000000;

bool propagate(Function& f, const std::vector<char>& taken) {
    const int n = static_cast<int>(f.blocks.size());
    const int regs = registerCount(f);
    if (static_cast<long long>(n) * regs > kMaxCells) return false;
    Cfg g = buildCfg(f);
    std::vector<std::vector<Cell>> inS(static_cast<std::size_t>(n));
    std::vector<std::vector<Cell>> outS(static_cast<std::size_t>(n));
    std::vector<std::vector<int>> feas(static_cast<std::size_t>(n));
    std::vector<char> ready(static_cast<std::size_t>(n), 0);
    // Every parameter has a value on entry that is not known here: the integer ones and those that arrive in float
    // registers (a float parameter left "unknown" would join with one branch's copy and be replaced by it).
    std::vector<Cell> entry(static_cast<std::size_t>(f.params), kMany);
    for (int s : f.fpParams) {
        if (s < 0) continue;
        if (s >= static_cast<int>(entry.size())) entry.resize(static_cast<std::size_t>(s + 1));
        entry[static_cast<std::size_t>(s)] = kMany;
    }
    // Registers that are never written in the function (and are not parameters) hold whatever the stack had:
    // they are not constants either, but they stay "unknown" and are never replaced, which is safe.
    long long budget = static_cast<long long>(n) * 4 + 64;
    // A block is walked again only when a predecessor's facts changed after its last walk (design note 115): walking
    // it on the same facts gives the same result, so skipping it changes nothing but the time (each walk copies and
    // joins a state of every register, and a big function after inlining has thousands of both).
    long long tick = 0;
    std::vector<long long> walkedAt(static_cast<std::size_t>(n), -1), changedAt(static_cast<std::size_t>(n), -1);
    bool changed = true;
    while (changed) {
        if (budget-- <= 0) return false;
        changed = false;
        for (int i = 0; i < n; ++i) {
            bool stale = walkedAt[static_cast<std::size_t>(i)] < 0 && i == 0;
            for (int p : g.pred[static_cast<std::size_t>(i)])
                stale = stale || changedAt[static_cast<std::size_t>(p)] > walkedAt[static_cast<std::size_t>(i)] ||
                        (p == i && changedAt[static_cast<std::size_t>(p)] == walkedAt[static_cast<std::size_t>(i)] &&
                         walkedAt[static_cast<std::size_t>(i)] >= 0);
            if (!stale) continue;
            const long long now = tick++;
            walkedAt[static_cast<std::size_t>(i)] = now;
            std::vector<Cell> joined;
            bool any = false;
            if (i == 0) {
                joined = entry;
                any = true;
            }
            for (int p : g.pred[static_cast<std::size_t>(i)]) {
                if (!ready[static_cast<std::size_t>(p)]) continue;
                const std::vector<int>& fs = feas[static_cast<std::size_t>(p)];
                if (std::find(fs.begin(), fs.end(), i) == fs.end()) continue;
                if (!any) {
                    joined = outS[static_cast<std::size_t>(p)];
                    any = true;
                } else {
                    joinState(joined, outS[static_cast<std::size_t>(p)]);
                }
            }
            if (!any) continue;  // nothing reaches it (yet)
            std::vector<Cell> st = joined;
            std::vector<int> fs;
            walk(f.blocks[static_cast<std::size_t>(i)], st, taken, false, g, i, &fs);
            if (!ready[static_cast<std::size_t>(i)] || !sameState(joined, inS[static_cast<std::size_t>(i)]) ||
                !sameState(st, outS[static_cast<std::size_t>(i)]) || fs != feas[static_cast<std::size_t>(i)]) {
                inS[static_cast<std::size_t>(i)] = std::move(joined);
                outS[static_cast<std::size_t>(i)] = std::move(st);
                feas[static_cast<std::size_t>(i)] = std::move(fs);
                ready[static_cast<std::size_t>(i)] = 1;
                changedAt[static_cast<std::size_t>(i)] = now;
                changed = true;
            }
        }
    }
    for (int i = 0; i < n; ++i) {
        if (!ready[static_cast<std::size_t>(i)]) continue;  // unreachable: simplifyCfg removes it
        std::vector<Cell> st = inS[static_cast<std::size_t>(i)];
        walk(f.blocks[static_cast<std::size_t>(i)], st, taken, true, g, i, nullptr);
    }
    return true;
}

// The cheap fallback for a function too big for propagate: constants known inside one block.
void foldLocal(Function& f, const std::vector<char>& taken) {
    for (Block& b : f.blocks) {
        std::map<int, std::int64_t> known;
        for (Inst& in : b.code) {
            if (!in.fp && in.op != Inst::Op::Lea && in.op != Inst::Op::Vec) {
                bool addrA = in.op == Inst::Op::Load || in.op == Inst::Op::Store || (in.op == Inst::Op::Call && in.func.empty());
                auto sub = [&](Operand& o, bool asValue) {
                    if (!asValue || o.kind != Operand::Kind::Reg) return;
                    auto it = known.find(o.reg);
                    if (it != known.end()) o = Operand::number(it->second);
                };
                sub(in.a, !addrA);
                if (in.op != Inst::Op::Call) sub(in.b, true);
                for (Operand& o : in.args) sub(o, true);
                for (Operand& o : in.memArgs) sub(o, true);
            }
            simplify(in, true);  // one block in order: only constants written in it, nothing optimistic
            if (in.op == Inst::Op::Call && in.b.kind == Operand::Kind::Reg) known.erase(in.b.reg);
            if (in.dst < 0) continue;
            if (!in.fp && !isTaken(taken, in.dst) && in.op == Inst::Op::Mov && in.a.kind == Operand::Kind::Imm)
                known[in.dst] = fitWidth(in.a.imm, in.extra, in.uns);
            else
                known.erase(in.dst);
        }
    }
}

// Demanded bytes (the idea of "demanded bits", Warren, "Hacker's Delight", 2-1: the low bits of a sum, difference,
// product or bitwise result depend only on the low bits of its operands). For each register, the number of low bytes
// any reader looks at: a store of w bytes, a narrowing move to w bytes, a float operation of width w (4: the
// float's 32 bits) and a narrow return read w; add, subtract, multiply, the bitwise operations and a left shift
// read as many as their result is read; everything else reads all 8. A narrowing move whose result is read only in
// its low w bytes is then a plain copy (copy propagation may remove it): the bytes it would clear are never looked
// at. Floats kept in registers need this, as their 4-byte parts are moved with narrowing moves after
// opt/promote.cpp.
void relaxNarrowing(Function& f, const std::vector<char>& taken) {
    const int regs = registerCount(f);
    std::vector<int> want(static_cast<std::size_t>(regs), 0);
    auto need = [&](const Operand& o, int bytes, bool& grew) {
        if (o.kind != Operand::Kind::Reg || o.reg < 0 || o.reg >= regs) return;
        int& w = want[static_cast<std::size_t>(o.reg)];
        if (bytes > w) {
            w = bytes;
            grew = true;
        }
    };
    auto low = [](int w) { return w == 1 || w == 2 || w == 4 ? w : 8; };
    for (int r = 0; r < regs; ++r)
        if (taken[static_cast<std::size_t>(r)]) want[static_cast<std::size_t>(r)] = 8;
    for (bool grew = true; grew;) {
        grew = false;
        for (const Block& b : f.blocks)
            for (const Inst& in : b.code) {
                const int out = in.dst >= 0 && in.dst < regs ? std::max(1, want[static_cast<std::size_t>(in.dst)]) : 8;
                switch (in.op) {
                case Inst::Op::Store:
                    need(in.a, 8, grew);
                    need(in.b, in.fp ? 8 : low(in.extra == 0 ? 8 : in.extra), grew);
                    continue;
                case Inst::Op::Mov:
                    need(in.a, in.fp ? 8 : std::min(low(in.extra), out), grew);
                    continue;
                case Inst::Op::Add: case Inst::Op::Sub: case Inst::Op::Mul: case Inst::Op::And: case Inst::Op::Or:
                case Inst::Op::Xor: case Inst::Op::Not: case Inst::Op::Neg:
                    if (in.fp) {
                        need(in.a, low(in.extra), grew);
                        need(in.b, low(in.extra), grew);
                    } else {
                        need(in.a, out, grew);
                        need(in.b, out, grew);
                    }
                    continue;
                case Inst::Op::Shl:
                    need(in.a, in.fp ? 8 : out, grew);
                    need(in.b, 8, grew);
                    continue;
                case Inst::Op::Div: case Inst::Op::Ceq: case Inst::Op::Cne: case Inst::Op::Clt: case Inst::Op::Cle:
                case Inst::Op::Cgt: case Inst::Op::Cge: case Inst::Op::Sqrt:
                    need(in.a, in.fp ? low(in.extra) : 8, grew);
                    need(in.b, in.fp ? low(in.extra) : 8, grew);
                    continue;
                case Inst::Op::Cvt:
                    need(in.a, in.fp && (in.extra == 4 || in.extra == 8) ? in.extra : 8, grew);
                    need(in.b, 8, grew);
                    continue;
                case Inst::Op::Ret:
                    need(in.a, in.fp ? low(in.extra) : (in.extra > 0 ? low(in.extra) : 8), grew);
                    need(in.b, 8, grew);
                    continue;
                case Inst::Op::Call:
                    need(in.a, 8, grew);
                    for (const Operand& o : in.args) need(o, 8, grew);
                    for (const Operand& o : in.memArgs) need(o, 8, grew);
                    for (std::size_t i = 0; i < in.fpArgs.size(); ++i)
                        need(in.fpArgs[i], i < in.fpWidths.size() ? low(in.fpWidths[i]) : 8, grew);
                    continue;
                default:
                    forUses(in, [&](const Operand& o) { need(o, 8, grew); });
                    continue;
                }
            }
    }
    for (Block& b : f.blocks)
        for (Inst& in : b.code)
            if (in.op == Inst::Op::Mov && !in.fp && in.extra < 8 && in.extra > 0 && in.dst >= 0 && in.dst < regs &&
                !taken[static_cast<std::size_t>(in.dst)] && want[static_cast<std::size_t>(in.dst)] <= in.extra) {
                in.extra = 8;
                in.uns = false;
            }
    // A narrowing move of a value that is already that narrow is a plain copy too: every definition of its source is
    // a load of at most w bytes that extends the same way (a zero-extending load of fewer bytes also fits a signed w;
    // `p[i] as unsigned int` after a byte load, a signed char table entry `as int`). Parameters and registers whose
    // address is taken have definitions not seen here.
    std::vector<int> loadWidth(static_cast<std::size_t>(regs), 0);  // 0 none seen, -1 not only narrow loads
    std::vector<char> loadUns(static_cast<std::size_t>(regs), 1), loadSigned(static_cast<std::size_t>(regs), 1);
    for (int r = 0; r < f.params && r < regs; ++r) loadWidth[static_cast<std::size_t>(r)] = -1;
    for (int r : f.fpParams)
        if (r >= 0 && r < regs) loadWidth[static_cast<std::size_t>(r)] = -1;
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code) {
            if (in.op == Inst::Op::Call && in.b.kind == Operand::Kind::Reg && in.b.reg >= 0 && in.b.reg < regs)
                loadWidth[static_cast<std::size_t>(in.b.reg)] = -1;  // a call's second result
            if (in.dst < 0 || in.dst >= regs) continue;
            int& w = loadWidth[static_cast<std::size_t>(in.dst)];
            if (in.op != Inst::Op::Load || in.fp || in.extra < 1 || in.extra > 4 || w < 0) {
                w = -1;
                continue;
            }
            w = std::max(w, in.extra);
            if (in.uns) loadSigned[static_cast<std::size_t>(in.dst)] = 0;
            else loadUns[static_cast<std::size_t>(in.dst)] = 0;
        }
    for (Block& b : f.blocks)
        for (Inst& in : b.code) {
            if (in.op != Inst::Op::Mov || in.fp || in.extra < 1 || in.extra > 4 || in.a.kind != Operand::Kind::Reg ||
                in.a.reg < 0 || in.a.reg >= regs || taken[static_cast<std::size_t>(in.a.reg)] || in.dst < 0 ||
                in.dst >= regs || taken[static_cast<std::size_t>(in.dst)])
                continue;
            const auto s = static_cast<std::size_t>(in.a.reg);
            const int w = loadWidth[s];
            if (w <= 0) continue;
            const bool same = (loadUns[s] && (w < in.extra || (w == in.extra && in.uns))) ||
                              (loadSigned[s] && !in.uns && w <= in.extra);
            if (same) {
                in.extra = 8;
                in.uns = false;
            }
        }
}

// Copy propagation the other way (the copy coalescing of Chaitin's allocator, done on the IR, Muchnick 16.3.6):
// "t = E; x = t" where t is set only there and read only by the copy and later in the same block, before x changes,
// becomes "x = E", and those reads of t read x. A loop's "i2 = i + 1; i = i2; test i2" is then "i = i + 1; test i":
// one register, no copy.
void coalesceCopies(Function& f, const std::vector<char>& taken) {
    const int regs = registerCount(f);
    std::vector<int> defs(static_cast<std::size_t>(regs), 0), uses(static_cast<std::size_t>(regs), 0);
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code) {
            forDefs(in, [&](int d) { defs[static_cast<std::size_t>(d)] += 1; });
            forUses(in, [&](const Operand& o) {
                if (o.kind == Operand::Kind::Reg && o.reg >= 0) uses[static_cast<std::size_t>(o.reg)] += 1;
            });
        }
    for (Block& b : f.blocks) {
        for (std::size_t k = 0; k + 1 < b.code.size(); ++k) {
            Inst& e = b.code[k];
            const Inst& mv = b.code[k + 1];
            if (e.dst < 0 || e.op == Inst::Op::Call || e.op == Inst::Op::Local || e.op == Inst::Op::Lea ||
                terminatesBlock(e.op))
                continue;
            // a full copy: 8 bytes of a scalar of the same kind, or a vector result's 16 bytes (design note 61)
            const bool vecCopy = mv.op == Inst::Op::Vec && mv.vop == Inst::VecOp::Mov && e.op == Inst::Op::Vec && vecResult(e);
            const bool scalarCopy = mv.op == Inst::Op::Mov && mv.extra >= 8 && mv.fp == e.fp && !(e.op == Inst::Op::Vec && vecResult(e));
            if (!(vecCopy || scalarCopy) || mv.a.kind != Operand::Kind::Reg || mv.a.reg != e.dst || mv.dst < 0 ||
                mv.dst == e.dst)
                continue;
            const int t = e.dst;
            const int x = mv.dst;
            if (isTaken(taken, t) || isTaken(taken, x) || defs[static_cast<std::size_t>(t)] != 1) continue;
            int seen = 1;  // the copy
            std::size_t end = k + 2;
            for (; end < b.code.size(); ++end) {
                const Inst& in = b.code[end];
                forUses(in, [&](const Operand& o) {
                    if (o.kind == Operand::Kind::Reg && o.reg == t) ++seen;
                });
                bool setsX = false;
                forDefs(in, [&](int d) { setsX = setsX || d == x; });
                if (setsX || terminatesBlock(in.op)) {
                    ++end;
                    break;
                }
            }
            if (seen != uses[static_cast<std::size_t>(t)]) continue;
            for (std::size_t j = k + 2; j < end && j < b.code.size(); ++j)
                forUses(b.code[j], [&](Operand& o) {
                    if (o.kind == Operand::Kind::Reg && o.reg == t) o.reg = x;
                });
            e.dst = x;
            b.code.erase(b.code.begin() + static_cast<std::ptrdiff_t>(k + 1));
            defs[static_cast<std::size_t>(t)] = 0;
            uses[static_cast<std::size_t>(t)] = 0;
        }
    }
}

}  // namespace

// Float constant folding. A float value is its bits: a double's 64, a float's 32 in the low half (the high half is not
// read; results are written zero-extended, as the front end writes float constants). The host computes each operation
// once in its own type: C++ on an IEEE 754 machine with round-to-nearest-even and no flush of subnormals, which is what
// both targets do (SSE2 on x86-64, the A64 FP unit with FPCR's default on Linux and Windows), and one operation per
// statement, so nothing can be fused or kept wider. NaN is the one result the targets write differently (x86-64's
// default NaN has the sign set, AArch64's does not, and payloads pass through differently), so an operand or result
// that is a NaN is not folded, nor is a float-to-integer conversion out of the integer's range (CVTTSD2SI gives
// 2^63, FCVTZS saturates; the front end only converts values it checked). Written from IEEE 754-2019 (5.4, 5.6, 5.8,
// 6.3) and the two instruction-set manuals; our own code.
bool foldFloatConstant(const Inst& in, std::int64_t& out) {
    if (!in.fp || in.a.kind != Operand::Kind::Imm) return false;
    const auto bitsA = static_cast<std::uint64_t>(in.a.imm);
    auto asDouble = [](std::uint64_t u) {
        double d = 0;
        std::memcpy(&d, &u, 8);
        return d;
    };
    auto asFloat = [](std::uint64_t u) {
        const auto w = static_cast<std::uint32_t>(u);
        float f = 0;
        std::memcpy(&f, &w, 4);
        return f;
    };
    auto ofDouble = [](double d) {
        std::uint64_t u = 0;
        std::memcpy(&u, &d, 8);
        return static_cast<std::int64_t>(u);
    };
    auto ofFloat = [](float f) {
        std::uint32_t u = 0;
        std::memcpy(&u, &f, 4);
        return static_cast<std::int64_t>(u);
    };
    if (in.op == Inst::Op::Cvt) {
        const int src = in.extra;
        if (in.b.kind != Operand::Kind::Imm) return false;
        const std::int64_t code = in.b.imm;
        if (src == 0) {  // a signed 64-bit integer to a float, rounded once
            const auto n = static_cast<std::int64_t>(bitsA);
            if (code == 8) out = ofDouble(static_cast<double>(n));
            else if (code == 4) out = ofFloat(static_cast<float>(n));
            else return false;
            return true;
        }
        if (src != 4 && src != 8) return false;
        const double v = src == 8 ? asDouble(bitsA) : static_cast<double>(asFloat(bitsA));  // float to double is exact
        if (std::isnan(v)) return false;
        if (code == -8 || code == -4) {  // toward zero, only inside the range
            const double t = std::trunc(v);
            const double lim = code == -8 ? 9223372036854775808.0 : 2147483648.0;
            if (!(t >= -lim && t < lim)) return false;
            out = static_cast<std::int64_t>(t);
            return true;
        }
        if (code == 8) out = ofDouble(v);
        else if (code == 4) out = src == 4 ? ofFloat(asFloat(bitsA)) : ofFloat(static_cast<float>(v));
        else return false;
        return true;
    }
    if (in.extra != 4 && in.extra != 8) return false;
    const bool single = in.extra == 4;
    if (in.op == Inst::Op::Xor) {  // a sign flip: the bits themselves
        if (in.b.kind != Operand::Kind::Imm) return false;
        const std::uint64_t r = bitsA ^ static_cast<std::uint64_t>(in.b.imm);
        out = static_cast<std::int64_t>(single ? (r & 0xffffffffull) : r);
        return true;
    }
    const bool unary = in.op == Inst::Op::Sqrt;
    if (!unary && in.b.kind != Operand::Kind::Imm) return false;
    const auto bitsB = static_cast<std::uint64_t>(in.b.imm);
    if (single) {
        const float x = asFloat(bitsA);
        const float y = unary ? 0.0f : asFloat(bitsB);
        if (std::isnan(x) || std::isnan(y)) return false;
        float r = 0;
        switch (in.op) {
        case Inst::Op::Add: r = x + y; break;
        case Inst::Op::Sub: r = x - y; break;
        case Inst::Op::Mul: r = x * y; break;
        case Inst::Op::Div: r = x / y; break;
        case Inst::Op::Sqrt: r = std::sqrt(x); break;
        case Inst::Op::Ceq: out = x == y; return true;
        case Inst::Op::Cne: out = x != y; return true;
        case Inst::Op::Clt: out = x < y; return true;
        case Inst::Op::Cle: out = x <= y; return true;
        case Inst::Op::Cgt: out = x > y; return true;
        case Inst::Op::Cge: out = x >= y; return true;
        default: return false;
        }
        if (std::isnan(r)) return false;
        out = ofFloat(r);
        return true;
    }
    const double x = asDouble(bitsA);
    const double y = unary ? 0.0 : asDouble(bitsB);
    if (std::isnan(x) || std::isnan(y)) return false;
    double r = 0;
    switch (in.op) {
    case Inst::Op::Add: r = x + y; break;
    case Inst::Op::Sub: r = x - y; break;
    case Inst::Op::Mul: r = x * y; break;
    case Inst::Op::Div: r = x / y; break;
    case Inst::Op::Sqrt: r = std::sqrt(x); break;
    case Inst::Op::Ceq: out = x == y; return true;
    case Inst::Op::Cne: out = x != y; return true;
    case Inst::Op::Clt: out = x < y; return true;
    case Inst::Op::Cle: out = x <= y; return true;
    case Inst::Op::Cgt: out = x > y; return true;
    case Inst::Op::Cge: out = x >= y; return true;
    default: return false;
    }
    if (std::isnan(r)) return false;
    out = ofDouble(r);
    return true;
}

void foldAndPropagate(Function& f) {
    if (!understood(f)) return;
    std::vector<char> taken = addressTaken(f);
    relaxNarrowing(f, taken);
    if (!propagate(f, taken)) foldLocal(f, taken);
    coalesceCopies(f, taken);
}

}  // namespace opt
}  // namespace okaycodegen
