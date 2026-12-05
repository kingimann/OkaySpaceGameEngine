// If-conversion: a small if or if-else whose sides only compute values becomes straight-line code that computes both
// sides and picks the results with Select (a conditional move), so a branch that the processor cannot predict (a
// filter over random data) costs no misprediction. The Faster-Than-Cpp plan, item S1
// (docs/wiki/okayscript/Faster-Than-Cpp.md).
//
// Written from: Allen, Kennedy, Porterfield and Warren, "Conversion of Control Dependence to Data Dependence" (POPL
// 1983), the idea of turning a branch into a data dependence; Muchnick, "Advanced Compiler Design and Implementation"
// (1997), the shapes of the "hammock" regions (a branch whose sides meet again at one block); and the Intel and Arm
// manuals for what CMOVcc and CSEL do. The code is ours.
//
// The shapes (B ends with "br c, T, E"):
//   triangle:  T's only predecessor is B, and T goes on to E (or the mirror image: E only from B, going on to T)
//   diamond:   T and E each have B as their only predecessor and go on to the same block J
//   returns:   T and E each have B as their only predecessor and end with a return of an integer (one return of a select)
// A side qualifies when it has at most kMaxSide instructions besides its jump, each one integer, pure and cheap (no
// load, no division, no float operation, no call). Its results are given registers of their own (so running it when
// the branch would not have does not change anything), and each register a side set that is read after the join gets
// "r = select c, <the then side's value or r>, <the else side's value or r>". The branch becomes a jump to the join,
// and opt/cfg.cpp joins the blocks.
#include "opt/opt.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace okaycodegen {
namespace opt {
namespace {

constexpr int kMaxSide = 3;     // instructions on one side (gcc and clang use similar small limits)
constexpr int kMaxSelects = 3;  // registers chosen at one join

// Instructions a side may hold: they only write their register, cannot fault, and cost about one cycle.
bool cheap(const Inst& in) {
    if (in.fp || in.dst < 0 || in.op == Inst::Op::Vec) return false;
    switch (in.op) {
    case Inst::Op::Mov: case Inst::Op::Add: case Inst::Op::Sub: case Inst::Op::Mul: case Inst::Op::And:
    case Inst::Op::Or: case Inst::Op::Xor: case Inst::Op::Shl: case Inst::Op::Shr: case Inst::Op::Neg:
    case Inst::Op::Not: case Inst::Op::Ceq: case Inst::Op::Cne: case Inst::Op::Clt: case Inst::Op::Cle:
    case Inst::Op::Cgt: case Inst::Op::Cge: case Inst::Op::Select:
        return true;
    default:
        return false;
    }
}

// Registers that hold a float or a vector somewhere in the function: a choice between them would move their bits
// through integer registers, which costs more than the branch.
std::vector<char> floatish(const Function& f, int regs) {
    std::vector<char> out(static_cast<std::size_t>(regs), 0);
    auto mark = [&](int r) {
        if (r >= 0 && r < regs) out[static_cast<std::size_t>(r)] = 1;
    };
    auto markOp = [&](const Operand& o) {
        if (o.kind == Operand::Kind::Reg) mark(o.reg);
    };
    for (int r : f.fpParams) mark(r);
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code) {
            for (const Operand& o : in.fpArgs) markOp(o);
            if (in.fpB) markOp(in.b);
            if (in.fp || in.op == Inst::Op::Vec) {
                mark(in.dst);
                markOp(in.a);
                markOp(in.b);
                for (const Operand& o : in.args) markOp(o);
            }
        }
    return out;
}

struct Side {
    int block = -1;      // -1: the side is empty (a triangle's missing side)
    std::vector<Inst> code;  // its instructions, without the jump
};

// The block control goes to after block i, when it has exactly one way out (a jump, or falling into the next block).
int onlySuccessor(const Function& f, const Cfg& g, int i) {
    const Block& b = f.blocks[static_cast<std::size_t>(i)];
    for (const Inst& in : b.code) {
        if (in.op == Inst::Op::Jmp) {
            auto it = g.id.find(in.label);
            return it == g.id.end() ? -1 : it->second;
        }
        if (terminatesBlock(in.op)) return -1;
    }
    return i + 1 < g.n ? i + 1 : -1;
}

// Block s as a side reached from b only, going on to `join`: its code, or false.
bool sideOf(const Function& f, const Cfg& g, int b, int s, int join, const std::vector<char>& taken, Side& out) {
    if (s == 0 || s == b || g.pred[static_cast<std::size_t>(s)].size() != 1 || g.pred[static_cast<std::size_t>(s)][0] != b)
        return false;
    if (onlySuccessor(f, g, s) != join) return false;
    out.block = s;
    out.code.clear();
    for (const Inst& in : f.blocks[static_cast<std::size_t>(s)].code) {
        if (in.op == Inst::Op::Jmp) break;
        if (!cheap(in)) return false;
        bool ok = !taken[static_cast<std::size_t>(in.dst)];
        forUses(in, [&](const Operand& o) {
            if (o.kind == Operand::Kind::Reg && taken[static_cast<std::size_t>(o.reg)]) ok = false;
        });
        if (!ok) return false;
        out.code.push_back(in);
    }
    return static_cast<int>(out.code.size()) <= kMaxSide;
}

// Block s as a side reached from b only that returns: its code before the Ret, and the Ret, or false.
bool returningSide(const Function& f, const Cfg& g, int b, int s, const std::vector<char>& taken, Side& out, Inst& ret) {
    if (s == 0 || s == b || g.pred[static_cast<std::size_t>(s)].size() != 1 || g.pred[static_cast<std::size_t>(s)][0] != b)
        return false;
    out.block = s;
    out.code.clear();
    for (const Inst& in : f.blocks[static_cast<std::size_t>(s)].code) {
        if (in.op == Inst::Op::Ret) {
            if (in.fp || in.fpB || in.b.kind != Operand::Kind::None || in.a.kind == Operand::Kind::None) return false;
            if (in.a.kind == Operand::Kind::Reg && taken[static_cast<std::size_t>(in.a.reg)]) return false;
            ret = in;
            return static_cast<int>(out.code.size()) <= kMaxSide;
        }
        if (!cheap(in) || taken[static_cast<std::size_t>(in.dst)]) return false;
        bool ok = true;
        forUses(in, [&](const Operand& o) {
            if (o.kind == Operand::Kind::Reg && taken[static_cast<std::size_t>(o.reg)]) ok = false;
        });
        if (!ok) return false;
        out.code.push_back(in);
    }
    return false;
}

// Renames a side's results to new registers (reads of an earlier result follow it); ren maps old to new.
void renameSide(Side& s, int& next, std::map<int, int>& ren) {
    for (Inst& in : s.code) {
        forUses(in, [&](Operand& o) {
            if (o.kind != Operand::Kind::Reg) return;
            auto it = ren.find(o.reg);
            if (it != ren.end()) o.reg = it->second;
        });
        const int fresh = next++;
        ren[in.dst] = fresh;
        in.dst = fresh;
    }
}

// One conversion in f, or false when there is none left.
bool convertOne(Function& f) {
    Cfg g = buildCfg(f);
    const int regs = registerCount(f);
    std::vector<char> taken = addressTaken(f);
    taken.resize(static_cast<std::size_t>(regs), 0);
    std::vector<char> fl = floatish(f, regs);
    Liveness live;
    const bool haveLive = computeLiveness(f, g, taken, live);
    for (int bi = 0; bi < g.n; ++bi) {
        Block& b = f.blocks[static_cast<std::size_t>(bi)];
        if (b.code.empty() || b.code.back().op != Inst::Op::Br) continue;
        for (std::size_t k = 0; k + 1 < b.code.size(); ++k)
            if (terminatesBlock(b.code[k].op)) goto next_block;  // a block that ends before its last instruction
        {
            const Inst br = b.code.back();
            if (br.a.kind != Operand::Kind::Reg || taken[static_cast<std::size_t>(br.a.reg)] || br.label == br.label2) continue;
            auto ti = g.id.find(br.label), ei = g.id.find(br.label2);
            if (ti == g.id.end() || ei == g.id.end()) continue;
            const int t = ti->second, e = ei->second;
            Side yes, no;
            int join = -1;
            if (sideOf(f, g, bi, t, e, taken, yes)) {
                join = e;  // triangle: only the then side
            } else if (sideOf(f, g, bi, e, t, taken, no)) {
                join = t;  // triangle: only the else side
            } else {
                const int j = onlySuccessor(f, g, t);
                if (j >= 0 && j != t && j != e && sideOf(f, g, bi, t, j, taken, yes) && sideOf(f, g, bi, e, j, taken, no))
                    join = j;
            }
            if (join < 0) {
                // both sides return (`return if (c) a else b`, or an if with a return on each side): one return of a
                // select
                Inst retYes, retNo;
                if (!returningSide(f, g, bi, t, taken, yes, retYes) || !returningSide(f, g, bi, e, taken, no, retNo) ||
                    retYes.extra != retNo.extra || retYes.uns != retNo.uns)
                    continue;
                bool flt = false;
                for (const Inst* r : {&retYes, &retNo})
                    if (r->a.kind == Operand::Kind::Reg && fl[static_cast<std::size_t>(r->a.reg)]) flt = true;
                if (flt) continue;
                int next = regs;
                std::map<int, int> renYes, renNo;
                renameSide(yes, next, renYes);
                renameSide(no, next, renNo);
                auto value = [](const Inst& r, const std::map<int, int>& ren) {
                    Operand o = r.a;
                    if (o.kind == Operand::Kind::Reg) {
                        auto it = ren.find(o.reg);
                        if (it != ren.end()) o.reg = it->second;
                    }
                    return o;
                };
                b.code.pop_back();
                for (const Side* sd : {&yes, &no})
                    for (const Inst& in : sd->code) b.code.push_back(in);
                Inst sel;
                sel.op = Inst::Op::Select;
                sel.dst = next++;
                sel.a = br.a;
                sel.b = value(retYes, renYes);
                sel.args.push_back(value(retNo, renNo));
                sel.pos = br.pos;
                // the compare that makes the condition goes after the sides, next to the select (x64 keeps its flags)
                std::size_t sideCount = yes.code.size() + no.code.size();
                std::size_t cmpAt = b.code.size() - sideCount;
                if (cmpAt > 0 && b.code[cmpAt - 1].dst == br.a.reg) {
                    bool reads = false;
                    for (std::size_t k = cmpAt; k < b.code.size(); ++k)
                        forUses(b.code[k], [&](const Operand& o) { reads = reads || (o.kind == Operand::Kind::Reg && o.reg == br.a.reg); });
                    if (!reads) {
                        Inst cmp = b.code[cmpAt - 1];
                        b.code.erase(b.code.begin() + static_cast<std::ptrdiff_t>(cmpAt - 1));
                        b.code.push_back(cmp);
                    }
                }
                b.code.push_back(sel);
                Inst r = retYes;
                r.a = Operand::vreg(sel.dst);
                b.code.push_back(r);
                return true;
            }
            if (join == bi) continue;
            // the registers the sides set that are read after the join
            std::set<int> set;
            for (const Inst& in : yes.code) set.insert(in.dst);
            for (const Inst& in : no.code) set.insert(in.dst);
            std::vector<int> merged;
            bool ok = true;
            for (int r : set) {
                if (haveLive && !live.in[static_cast<std::size_t>(join)][static_cast<std::size_t>(r)]) continue;
                if (fl[static_cast<std::size_t>(r)]) ok = false;
                merged.push_back(r);
            }
            if (!ok || merged.empty() || static_cast<int>(merged.size()) > kMaxSelects) continue;
            int next = regs;
            std::map<int, int> renYes, renNo;
            renameSide(yes, next, renYes);
            renameSide(no, next, renNo);
            const int c = br.a.reg;
            // A side that reads the condition register sees it as it is at the branch; so do the selects. The one that
            // sets the condition register itself goes last.
            std::stable_partition(merged.begin(), merged.end(), [&](int r) { return r != c; });
            b.code.pop_back();
            // The sides go in front of the compare that makes the condition, when that is the block's last
            // instruction and no side reads it: the compare then stays next to the selects (x64/select.cpp keeps its
            // flags for them).
            std::size_t at = b.code.size();
            if (at > 0 && b.code[at - 1].dst == c) {
                bool reads = false;
                for (const Side* s : {&yes, &no})
                    for (const Inst& in : s->code)
                        forUses(in, [&](const Operand& o) { reads = reads || (o.kind == Operand::Kind::Reg && o.reg == c); });
                if (!reads) at -= 1;
            }
            std::vector<Inst> sides;
            for (const Side* s : {&yes, &no})
                for (const Inst& in : s->code) sides.push_back(in);
            b.code.insert(b.code.begin() + static_cast<std::ptrdiff_t>(at), sides.begin(), sides.end());
            for (int r : merged) {
                auto y = renYes.find(r), n = renNo.find(r);
                Inst s;
                s.op = Inst::Op::Select;
                s.dst = r;
                s.a = Operand::vreg(c);
                s.b = Operand::vreg(y != renYes.end() ? y->second : r);
                s.args.push_back(Operand::vreg(n != renNo.end() ? n->second : r));
                s.pos = br.pos;
                b.code.push_back(s);
            }
            Inst j;
            j.op = Inst::Op::Jmp;
            j.label = f.blocks[static_cast<std::size_t>(join)].name;
            j.pos = br.pos;
            b.code.push_back(j);
            return true;  // the graph changed: the caller looks again
        }
    next_block:;
    }
    return false;
}

}  // namespace

bool convertToSelects(Function& f) {
    if (!understood(f)) return false;
    bool any = false;
    for (int round = 0; round < 64 && convertOne(f); ++round) {
        any = true;
        simplifyCfg(f);  // drops the sides (no longer reached) and joins the blocks
    }
    return any;
}

}  // namespace opt
}  // namespace okaycodegen
