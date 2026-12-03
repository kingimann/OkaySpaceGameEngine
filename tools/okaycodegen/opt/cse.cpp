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
#include "opt/opt.hpp"

#include <algorithm>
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
    int dst = -1;
    bool lasting = false;
    bool memory = false;
};

// A compare known to give `value` (canonical form: Clt, Cle, Ceq or Cne).
struct Fact {
    Key key;
    bool value = false;
    bool lasting = false;
};

struct State {
    std::vector<Entry> entries;
    std::vector<Fact> facts;
};

bool isCompare(Inst::Op op) {
    return op == Inst::Op::Ceq || op == Inst::Op::Cne || op == Inst::Op::Clt || op == Inst::Op::Cle ||
           op == Inst::Op::Cgt || op == Inst::Op::Cge;
}

// Instructions an entry may be made from: no effect but their register (a Div or Mod may fault, but a second one
// after the first ran faults no more than the first did; a load of plain memory reads what the first one read).
bool eligible(const Inst& in, bool plainLoads) {
    if (in.dst < 0) return false;
    switch (in.op) {
    case Inst::Op::Add: case Inst::Op::Sub: case Inst::Op::Mul: case Inst::Op::Div: case Inst::Op::Mod:
    case Inst::Op::And: case Inst::Op::Or: case Inst::Op::Xor: case Inst::Op::Shl: case Inst::Op::Shr:
    case Inst::Op::Neg: case Inst::Op::Not: case Inst::Op::Ceq: case Inst::Op::Cne: case Inst::Op::Clt:
    case Inst::Op::Cle: case Inst::Op::Cgt: case Inst::Op::Cge: case Inst::Op::LeaSym: case Inst::Op::Cvt:
    case Inst::Op::Sqrt:
        return true;
    case Inst::Op::Load: case Inst::Op::GLoad:
        return plainLoads;
    default:
        return false;
    }
}

bool writesMemory(const Inst& in) {
    return in.op == Inst::Op::Store || in.op == Inst::Op::GStore || in.op == Inst::Op::Call;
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
            State s = enter(top.block, c, top.state);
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
    }

    // The table a dominator-tree child c of p starts with.
    State enter(int p, int c, const State& at) const {
        const auto& preds = g_.pred[static_cast<std::size_t>(c)];
        if (preds.size() != 1 || preds[0] != p) {
            State s;
            for (const Entry& e : at.entries)
                if (e.lasting) s.entries.push_back(e);
            for (const Fact& x : at.facts)
                if (x.lasting) s.facts.push_back(x);
            return s;
        }
        State s = at;
        const Block& pb = f_.blocks[static_cast<std::size_t>(p)];
        const Inst* br = nullptr;
        for (const Inst& in : pb.code)
            if (isTerminator(in.op)) {
                br = &in;
                break;
            }
        if (br && br->op == Inst::Op::Br && br->label != br->label2 && br->a.kind == Operand::Kind::Reg) {
            const std::string& name = f_.blocks[static_cast<std::size_t>(c)].name;
            const bool taken = name == br->label;
            const int cond = br->a.reg;
            for (const Entry& e : at.entries) {
                if (e.dst != cond || e.memory || (e.key.flags & 2) != 0) continue;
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
                        if (!(e.key == k) || e.dst == in.dst) continue;
                        const int from = e.dst;
                        toCopy(in, from);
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
            if (writesMemory(in))
                s.entries.erase(std::remove_if(s.entries.begin(), s.entries.end(), [](const Entry& e) { return e.memory; }),
                                s.entries.end());
            defined(s, in, marked);
            if (isTerminator(in.op)) break;
        }
    }

    void defined(State& s, const Inst& in, std::vector<int>& marked) {
        forDefs(in, [&](int d) {
            kill(s, d);
            if (d >= 0 && d < static_cast<int>(passed_.size()) && !passed_[static_cast<std::size_t>(d)]) {
                passed_[static_cast<std::size_t>(d)] = 1;
                marked.push_back(d);
            }
        });
    }

    Function& f_;
    Cfg g_;
    std::vector<int> idom_;
    std::vector<char> taken_;
    std::vector<int> defs_;
    std::vector<char> passed_;
    std::vector<int> rep_;
    std::vector<std::vector<int>> kids_;
};

}  // namespace

void eliminateRedundancy(Function& f) {
    if (!understood(f)) return;
    Pass(f).run();
}

}  // namespace opt
}  // namespace okaycodegen
