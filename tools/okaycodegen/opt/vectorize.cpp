// Loop vectorization (docs/scripting/okayscript_systems_design.md section 72): an innermost counted loop over
// consecutive elements gets a copy that does 16 bytes of elements per step with OkayCodegen's vector instructions
// (Inst::Op::Vec, design note 61), in front of the original loop, which then does what is left.
//
// Written from: Allen and Kennedy, "Optimizing Compilers for Modern Architectures" (2001), chapters 2 and 5 (the
// dependence test for a single loop: accesses with stride one and a distance that a run-time check rules out, and
// reductions); Muchnick, "Advanced Compiler Design and Implementation" 14.1 (induction variables); Bik, Girkar,
// Grey and Tian, "Automatic Intra-Register Vectorization for the Intel Architecture" (2002), on loops with a vector part
// and a scalar remainder; the Intel SDM and the Arm ARM for what the vector instructions do. Our own code.
//
// What a loop must look like (after inlining, LICM and rotation; the IR is not SSA):
//   - a chain of blocks from the header h to the latch, each entered only from the one before it; a block in the chain
//     may branch out of the loop ("a guard", such as a bounds check to a panic) when its condition compares the index
//     (plus something fixed) with something fixed;
//   - the latch ends with "i = i + 1" (or "n = i + 1 ... i = n"), a compare of the new index with a limit set outside
//     the loop (<, <= or !=, signed or unsigned), and a branch back to h;
//   - every load and store has the same width W (1, 2, 4 or 8 bytes) and an address that grows by W per turn;
//   - the other values are the same in every turn ("uniform"), grow by a fixed step with the index ("affine": index
//     and address arithmetic), or are computed lane by lane from loads ("varying");
//   - a value carried from one turn to the next is the index or an integer reduction r = r + x (also ^, |, &) on 8-byte
//     values: wrapping integer arithmetic is exact in any order. Float sums are not reassociated (the language keeps
//     float results bit for bit), so a float reduction stays scalar. Float lane operations (+ - * / sqrt, sign changes)
//     are the same IEEE 754 operations on each lane, so their results are the same bits;
//   - no calls, no other memory than those loads and stores, nothing whose address is taken, and no value set in the
//     loop is read after it (except the index and the reductions).
// The vector loop runs only when, checked once in front of it:
//   - at least one vector step's worth of turns is left;
//   - no guard would leave the loop in the turns it does (the index expressions do not wrap, and each guard's compare
//     is false at the first and the last of those turns; a compare of a value that grows by one is then false in all);
//   - every stream of stores is disjoint from every other stream it could meet (the run-time overlap check of Allen
//     and Kennedy 2.4; OkayScript's distinct buffers make this true in practice, the check makes it true always).
// Otherwise the original loop runs from the start, so a panic happens at the same element with the same stores before
// it. After the vector loop, the original loop does the turns that are left (none when the count was a multiple).
#include "opt/opt.hpp"

#include "ir/cpu_features.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace okaycodegen {
namespace opt {
namespace {

using Op = Inst::Op;
using VO = Inst::VecOp;

constexpr int kMaxChain = 12;      // blocks from header to latch
constexpr int kMaxBody = 160;      // instructions in the loop
constexpr int kMaxPairs = 8;       // run-time overlap checks
constexpr int kUnrollUpTo = 24;    // vector operations in one copy of the body when the body is done twice per step

int termIndex(const Block& b) {
    for (std::size_t i = 0; i < b.code.size(); ++i)
        if (terminatesBlock(b.code[i].op)) return static_cast<int>(i);
    return -1;
}
bool isCmp(Op op) {
    return op == Op::Ceq || op == Op::Cne || op == Op::Clt || op == Op::Cle || op == Op::Cgt || op == Op::Cge;
}
Op negateCmp(Op op) {
    switch (op) {
    case Op::Ceq: return Op::Cne;
    case Op::Cne: return Op::Ceq;
    case Op::Clt: return Op::Cge;
    case Op::Cge: return Op::Clt;
    case Op::Cle: return Op::Cgt;
    default: return Op::Cle;  // Cgt
    }
}
Op swapCmp(Op op) {
    switch (op) {
    case Op::Clt: return Op::Cgt;
    case Op::Cgt: return Op::Clt;
    case Op::Cle: return Op::Cge;
    case Op::Cge: return Op::Cle;
    default: return op;  // == and != read the same both ways
    }
}
bool isReg(const Operand& o) { return o.kind == Operand::Kind::Reg && o.reg >= 0; }
bool isImm(const Operand& o, std::int64_t v) { return o.kind == Operand::Kind::Imm && o.imm == v; }

enum class Cls { U, A, V };  // uniform, affine in the index, varying (a vector)
struct Val {
    Cls c = Cls::U;
    std::int64_t k = 0;  // affine: the step per turn
    bool mask = false;   // varying: a compare's lanes (all ones or 0), which only a branch or a copy may read
};

struct Guard {
    int cond = -1;       // the register the guard branch reads (set by a compare in the loop)
    bool exitWhen = true;
    int affine = -1;     // 0 or 1: which operand of the compare grows with the index (-1: neither)
    int cmpPos = -1;
};
// "if (c) { ... }" inside the loop (if-conversion, Allen and Kennedy chapter 7): the block runs for every lane, and the
// reductions in it add only where the lane's c holds (their operand masked with c's lanes).
struct Mask {
    int cond = -1;        // the register the branch reads
    bool whenTrue = true; // the block runs when cond is true (else when it is false)
};
struct Reduction {
    int r = -1, t = -1;  // r carried; t the temporary of "t = r op x; r = t" (-1 for "r = r op x")
    Op op = Op::Add;
    int opPos = -1, movPos = -1;
    Operand x;
};

class LoopVectorizer {
public:
    LoopVectorizer(Function& f, const Cfg& g, const Liveness& live, const std::vector<char>& taken, int& next)
        : f_(f), g_(g), live_(live), taken_(taken), next_(next) {}

    bool run(int h, int latch);

private:
    Function& f_;
    const Cfg& g_;
    const Liveness& live_;
    const std::vector<char>& taken_;
    int& next_;

    // the loop
    int h_ = -1, latch_ = -1, exit_ = -1;
    std::vector<char> body_;
    std::vector<const Inst*> code_;          // the loop's instructions in chain order, terminators included
    std::vector<char> skip_;                 // per position: not part of the vector body (guards, the latch's tail)
    std::vector<int> condOf_;                // per position: the mask it runs under (index into masks_), or -1
    std::vector<Mask> masks_;
    std::map<int, int> maskBranch_;          // position of a branch around a conditional block -> mask
    std::map<int, int> defPos_;              // register -> position of its one definition in the loop
    std::map<int, int> defCount_;
    std::map<int, std::vector<int>> uses_;   // register -> positions that read it
    int iv_ = -1, ivNext_ = -1;              // the index; the "n = i + 1" register of the second form (-1 in the first)
    Op cont_ = Op::Clt;                      // the loop continues while (index after the step) cont_ limit
    bool contUns_ = false;
    Operand limit_;
    std::vector<Guard> guards_;
    std::vector<Reduction> reds_;
    std::map<int, int> redAt_;               // position -> index in reds_ (the op), and the mov (-1 - index)
    std::map<int, Val> val_;
    int w_ = 0;                              // lane width in bytes
    int vf_ = 0, uf_ = 1;
    std::vector<int> streams_;               // address registers of the loads and stores
    std::set<int> storeStreams_;
    std::map<int, int> lastLoad_, firstStore_;  // stream -> position of its last load, of its first store

    // emission
    std::vector<Inst> pre_;                  // splats and constants made once in front of the vector loop
    std::map<std::pair<std::pair<int, std::int64_t>, int>, int> splats_;  // ((reg or -1, imm), fp) -> vector
    std::map<std::int64_t, int> steps_;      // k -> the vector (0, k, 2k, ...)
    SrcPos pos_;

    bool inLoop(int r) const { return defCount_.count(r) > 0; }
    int fresh() { return next_++; }
    bool findChain();
    bool findLatch();
    bool collect();
    bool findReductions();
    bool classify();
    bool tooFewTurns() const;
    bool unchangedSince(int reg, const Inst* from) const;
    Val valOf(const Operand& o) const;
    Inst make(Op op, int dst, Operand a, Operand b = Operand::none()) const;
    Inst vec(VO vop, int dst, Operand a, Operand b = Operand::none(), bool fp = false) const;
    Operand evalAt(const Operand& o, const Operand& at, std::map<int, Operand>& memo, std::vector<Inst>& out);
    Operand scalarOf(const Operand& o, const Operand& viu, const std::map<int, int>& m) const;
    Operand vectorOf(const Operand& o, bool fp, const Operand& viu, std::map<int, int>& m, std::vector<Inst>& out);
    int splat(const Operand& o, bool fp);
    void emitBody(std::vector<Inst>& out, const Operand& viu, std::vector<std::vector<int>>& acc, int u);
    void transform();
};

Inst LoopVectorizer::make(Op op, int dst, Operand a, Operand b) const {
    Inst in;
    in.op = op;
    in.dst = dst;
    in.a = a;
    in.b = b;
    in.extra = 8;
    in.pos = pos_;
    return in;
}
Inst LoopVectorizer::vec(VO vop, int dst, Operand a, Operand b, bool fp) const {
    Inst in = make(Op::Vec, dst, a, b);
    in.vop = vop;
    in.extra = w_;
    in.fp = fp;
    return in;
}

// The blocks of the loop (those that reach the latch without passing h), then the chain h -> ... -> latch.
bool LoopVectorizer::findChain() {
    body_.assign(static_cast<std::size_t>(g_.n), 0);
    body_[static_cast<std::size_t>(h_)] = 1;
    std::vector<int> work;
    if (!body_[static_cast<std::size_t>(latch_)]) {
        body_[static_cast<std::size_t>(latch_)] = 1;
        work.push_back(latch_);
    }
    while (!work.empty()) {
        const int x = work.back();
        work.pop_back();
        for (int p : g_.pred[static_cast<std::size_t>(x)]) {
            if (body_[static_cast<std::size_t>(p)]) continue;
            body_[static_cast<std::size_t>(p)] = 1;
            work.push_back(p);
        }
    }
    std::vector<int> chain;
    int b = h_;
    int joined = -1;  // the block after a conditional block: entered from two places
    for (;;) {
        if (b < 0 || b >= g_.n || !body_[static_cast<std::size_t>(b)]) return false;
        if (static_cast<int>(chain.size()) >= kMaxChain || std::find(chain.begin(), chain.end(), b) != chain.end())
            return false;
        if (b != h_ && b != joined && g_.pred[static_cast<std::size_t>(b)].size() != 1) return false;
        chain.push_back(b);
        const Block& blk = f_.blocks[static_cast<std::size_t>(b)];
        const int ti = termIndex(blk);
        const int n = ti < 0 ? static_cast<int>(blk.code.size()) : ti + 1;
        for (int k = 0; k < n; ++k) {
            code_.push_back(&blk.code[static_cast<std::size_t>(k)]);
            condOf_.push_back(-1);
        }
        if (b == latch_) break;
        if (ti < 0) {
            b = b + 1;
            continue;
        }
        const Inst& t = blk.code[static_cast<std::size_t>(ti)];
        if (t.op == Op::Jmp) {
            b = g_.id.at(t.label);
            continue;
        }
        if (t.op != Op::Br || !isReg(t.a)) return false;
        auto xi = g_.id.find(t.label), yi = g_.id.find(t.label2);
        if (xi == g_.id.end() || yi == g_.id.end()) return false;
        const bool xin = body_[static_cast<std::size_t>(xi->second)] != 0;
        const bool yin = body_[static_cast<std::size_t>(yi->second)] != 0;
        if (xin && yin) {
            // a conditional block: entered only from here, it goes on to the branch's other side, which is entered
            // only from here and from it
            auto goesTo = [&](int t, int j) {
                if (t == h_ || t == latch_ || j == h_ || g_.pred[static_cast<std::size_t>(t)].size() != 1) return false;
                const Block& tb = f_.blocks[static_cast<std::size_t>(t)];
                const int tt = termIndex(tb);
                if (tt < 0) return t + 1 == j;
                return tb.code[static_cast<std::size_t>(tt)].op == Op::Jmp && g_.id.at(tb.code[static_cast<std::size_t>(tt)].label) == j;
            };
            int tBlock, jBlock;
            if (goesTo(xi->second, yi->second)) {
                tBlock = xi->second;
                jBlock = yi->second;
            } else if (goesTo(yi->second, xi->second)) {
                tBlock = yi->second;
                jBlock = xi->second;
            } else {
                return false;
            }
            if (g_.pred[static_cast<std::size_t>(jBlock)].size() != 2) return false;
            Mask mk;
            mk.cond = t.a.reg;
            mk.whenTrue = tBlock == xi->second;
            maskBranch_[static_cast<int>(code_.size()) - 1] = static_cast<int>(masks_.size());
            chain.push_back(tBlock);
            const Block& tb = f_.blocks[static_cast<std::size_t>(tBlock)];
            const int tt = termIndex(tb);
            const int tn = tt < 0 ? static_cast<int>(tb.code.size()) : tt + 1;
            for (int k = 0; k < tn; ++k) {
                code_.push_back(&tb.code[static_cast<std::size_t>(k)]);
                condOf_.push_back(static_cast<int>(masks_.size()));
            }
            masks_.push_back(mk);
            joined = jBlock;
            b = jBlock;
            continue;
        }
        Guard gd;
        gd.cond = t.a.reg;
        gd.exitWhen = !xin;
        guards_.push_back(gd);
        b = xin ? xi->second : yi->second;
    }
    // every block of the loop is on the chain, and h is entered from outside or from the latch only
    int inBody = 0;
    for (char c : body_) inBody += c ? 1 : 0;
    if (inBody != static_cast<int>(chain.size())) return false;
    for (int p : g_.pred[static_cast<std::size_t>(h_)])
        if (body_[static_cast<std::size_t>(p)] && p != latch_) return false;
    return static_cast<int>(code_.size()) <= kMaxBody;
}

// The latch's tail: "i = i + 1; c = i < L; br c, h, exit" or "n = i + 1 ... i = n; c = n < L; br c, h, exit".
bool LoopVectorizer::findLatch() {
    const int last = static_cast<int>(code_.size()) - 1;
    if (last < 2) return false;
    const Inst& br = *code_[static_cast<std::size_t>(last)];
    const Inst& cmp = *code_[static_cast<std::size_t>(last - 1)];
    const Inst& step = *code_[static_cast<std::size_t>(last - 2)];
    if (br.op != Op::Br || !isReg(br.a) || !isCmp(cmp.op) || cmp.dst != br.a.reg || cmp.fp) return false;
    auto xi = g_.id.find(br.label), yi = g_.id.find(br.label2);
    if (xi == g_.id.end() || yi == g_.id.end()) return false;
    bool contTrue;
    if (xi->second == h_ && !body_[static_cast<std::size_t>(yi->second)]) {
        contTrue = true;
        exit_ = yi->second;
    } else if (yi->second == h_ && !body_[static_cast<std::size_t>(xi->second)]) {
        contTrue = false;
        exit_ = xi->second;
    } else {
        return false;
    }
    // the index step
    if (step.op == Op::Add && step.dst >= 0 && isReg(step.a) && step.a.reg == step.dst && isImm(step.b, 1) &&
        !step.fp && step.extra == 8 && !step.low32) {
        iv_ = step.dst;
    } else if (step.op == Op::Mov && step.dst >= 0 && isReg(step.a) && step.extra == 8 && !step.fp) {
        iv_ = step.dst;
        ivNext_ = step.a.reg;
    } else {
        return false;
    }
    Op p = contTrue ? cmp.op : negateCmp(cmp.op);
    Operand n = cmp.a, l = cmp.b;
    auto isIndex = [&](const Operand& o) { return isReg(o) && (o.reg == iv_ || (ivNext_ >= 0 && o.reg == ivNext_)); };
    if (!isIndex(n)) {
        std::swap(n, l);
        p = swapCmp(p);
    }
    if (!isIndex(n) || isIndex(l)) return false;
    if (p != Op::Clt && p != Op::Cle && p != Op::Cne) return false;
    cont_ = p;
    contUns_ = cmp.uns;
    limit_ = l;
    skip_.assign(code_.size(), 0);
    skip_[static_cast<std::size_t>(last)] = 1;
    skip_[static_cast<std::size_t>(last - 1)] = 1;
    skip_[static_cast<std::size_t>(last - 2)] = 1;
    return true;
}

// Definitions and uses by position, and the instructions the vectorizer does not handle at all.
bool LoopVectorizer::collect() {
    for (std::size_t p = 0; p < code_.size(); ++p) {
        const Inst& in = *code_[p];
        switch (in.op) {
        case Op::Call: case Op::Ret: case Op::Switch: case Op::Local: case Op::Lea: case Op::LeaFrame:
        case Op::LeaSym: case Op::GLoad: case Op::GStore: case Op::Vec:
            return false;
        default:
            break;
        }
        bool bad = false;
        forDefs(in, [&](int d) {
            if (d < static_cast<int>(taken_.size()) && taken_[static_cast<std::size_t>(d)]) bad = true;
            defCount_[d] += 1;
            defPos_[d] = static_cast<int>(p);
        });
        forUses(in, [&](const Operand& o) {
            if (!isReg(o)) return;
            if (o.reg < static_cast<int>(taken_.size()) && taken_[static_cast<std::size_t>(o.reg)]) bad = true;
            uses_[o.reg].push_back(static_cast<int>(p));
        });
        if (bad) return false;
        if (in.op == Op::Load || in.op == Op::Store) {
            if (in.extra != 1 && in.extra != 2 && in.extra != 4 && in.extra != 8) return false;
            if (w_ == 0) w_ = in.extra;
            if (w_ != in.extra) return false;  // one lane width per loop
        }
    }
    if (w_ == 0) return false;  // nothing read or written: nothing for lanes to do
    vf_ = 16 / w_;
    if (defCount_[iv_] != 1) return false;
    if (ivNext_ >= 0) {
        if (defCount_[ivNext_] != 1) return false;
        const Inst& d = *code_[static_cast<std::size_t>(defPos_[ivNext_])];
        if (d.op != Op::Add || !isReg(d.a) || d.a.reg != iv_ || !isImm(d.b, 1) || d.fp || d.extra != 8 || d.low32)
            return false;
    }
    if (isReg(limit_) && inLoop(limit_.reg)) return false;
    return true;
}

// Values carried from one turn to the next: the index and integer reductions only.
bool LoopVectorizer::findReductions() {
    auto usesOf = [&](int r) -> const std::vector<int>& {
        static const std::vector<int> none;
        auto it = uses_.find(r);
        return it == uses_.end() ? none : it->second;
    };
    auto redOp = [](const Inst& in) {
        return !in.fp && in.extra == 8 && !in.low32 &&
               (in.op == Op::Add || in.op == Op::Xor || in.op == Op::Or || in.op == Op::And);
    };
    std::set<int> claimed = {iv_};
    if (ivNext_ >= 0) claimed.insert(ivNext_);
    for (const auto& d : defCount_) {
        const int r = d.first;
        if (claimed.count(r)) continue;
        const int dp = defPos_[r];
        const std::vector<int>& us = usesOf(r);
        bool carried = false;
        for (int u : us)
            if (u <= dp) carried = true;
        if (!carried) continue;
        if (d.second != 1) return false;
        const Inst& def = *code_[static_cast<std::size_t>(dp)];
        Reduction red;
        red.r = r;
        auto other = [&](const Inst& in, int self, Operand& x) {
            if (isReg(in.a) && in.a.reg == self) {
                x = in.b;
                return true;
            }
            if (isReg(in.b) && in.b.reg == self) {
                x = in.a;
                return true;
            }
            return false;
        };
        if (redOp(def) && other(def, r, red.x) && us.size() == 1) {
            red.op = def.op;
            red.opPos = dp;
        } else if (def.op == Op::Mov && def.extra == 8 && !def.fp && isReg(def.a) && us.size() == 1) {
            const int t = def.a.reg;
            if (claimed.count(t) || defCount_[t] != 1 || usesOf(t).size() != 1) return false;
            const Inst& op = *code_[static_cast<std::size_t>(defPos_[t])];
            if (!redOp(op) || defPos_[t] >= dp || !other(op, r, red.x) || us[0] != defPos_[t]) return false;
            red.t = t;
            red.op = op.op;
            red.opPos = defPos_[t];
            red.movPos = dp;
        } else {
            return false;
        }
        if (isReg(red.x) && (red.x.reg == r || red.x.reg == red.t)) return false;
        claimed.insert(r);
        if (red.t >= 0) claimed.insert(red.t);
        redAt_[red.opPos] = static_cast<int>(reds_.size());
        if (red.movPos >= 0) redAt_[red.movPos] = -1 - static_cast<int>(reds_.size());
        reds_.push_back(red);
    }
    // every other value set in the loop is set once, read only after it is set, and dead when the loop ends
    for (const auto& d : defCount_) {
        const int r = d.first;
        if (claimed.count(r)) continue;
        if (d.second != 1) return false;
        for (int u : usesOf(r))
            if (u <= defPos_[r]) return false;
        if (r < live_.regs && live_.in[static_cast<std::size_t>(exit_)][static_cast<std::size_t>(r)]) return false;
    }
    return true;
}

Val LoopVectorizer::valOf(const Operand& o) const {
    Val v;
    if (!isReg(o)) return v;
    if (o.reg == iv_) {
        v.c = Cls::A;
        v.k = 1;
        return v;
    }
    auto it = val_.find(o.reg);
    if (it != val_.end()) return it->second;
    return v;  // set outside the loop
}

// Which values are uniform, affine or varying, and whether each instruction can be done lane by lane.
bool LoopVectorizer::classify() {
    // the guards' compares
    std::map<int, int> guardOf;  // compare position -> guard
    for (std::size_t gi = 0; gi < guards_.size(); ++gi) {
        Guard& gd = guards_[gi];
        if (!inLoop(gd.cond) || uses_[gd.cond].size() != 1) return false;
        const int cp = defPos_[gd.cond];
        const Inst& c = *code_[static_cast<std::size_t>(cp)];
        if (!isCmp(c.op) || c.fp) return false;
        gd.cmpPos = cp;
        guardOf[cp] = static_cast<int>(gi);
        // the guard's branch itself
        skip_[static_cast<std::size_t>(uses_[gd.cond][0])] = 1;
        skip_[static_cast<std::size_t>(cp)] = 1;
    }
    for (const auto& mb : maskBranch_) {
        skip_[static_cast<std::size_t>(mb.first)] = 1;
        const int c = masks_[static_cast<std::size_t>(mb.second)].cond;
        if (!inLoop(c) || uses_[c].size() != 1) return false;
    }
    // what a conditional block sets is read only inside it (else the scalar loop would read an older value there)
    for (const auto& d : defPos_) {
        const int cnd = condOf_[static_cast<std::size_t>(d.second)];
        if (cnd < 0 || redAt_.count(d.second)) continue;
        for (int u : uses_[d.first])
            if (condOf_[static_cast<std::size_t>(u)] != cnd) return false;
    }
    int vectorOps = 0;
    for (std::size_t p = 0; p < code_.size(); ++p) {
        const Inst& in = *code_[p];
        const int pos = static_cast<int>(p);
        if (in.op == Op::Jmp) {
            skip_[p] = 1;
            continue;
        }
        if (condOf_[p] >= 0) {
            if (in.op == Op::Load || in.op == Op::Store) return false;  // memory only where the scalar loop touches it
            auto rd = redAt_.find(pos);
            if (rd != redAt_.end() && rd->second >= 0 && reds_[static_cast<std::size_t>(rd->second)].op == Op::And)
                return false;  // masked lanes must add nothing: 0 for + | ^
        }
        auto g = guardOf.find(pos);
        if (g != guardOf.end()) {
            Guard& gd = guards_[static_cast<std::size_t>(g->second)];
            const Val a = valOf(in.a), b = valOf(in.b);
            if (a.c == Cls::V || b.c == Cls::V) return false;
            if (a.c == Cls::A && b.c == Cls::A) return false;
            if (a.c == Cls::A || b.c == Cls::A) {
                const Val& x = a.c == Cls::A ? a : b;
                if (x.k != 1 || in.op == Op::Ceq || in.op == Op::Cne) return false;  // must grow by one, compare in order
                gd.affine = a.c == Cls::A ? 0 : 1;
            }
            continue;
        }
        if (skip_[p]) continue;
        auto rd = redAt_.find(pos);
        if (rd != redAt_.end()) {
            if (rd->second < 0) continue;  // "r = t" of a reduction
            const Reduction& red = reds_[static_cast<std::size_t>(rd->second)];
            const Val x = valOf(red.x);
            if (x.c == Cls::V && w_ != 8) return false;  // narrower lanes keep only their low bits
            if (x.c != Cls::U) vectorOps += 1;
            continue;
        }
        if (in.dst < 0 && in.op != Op::Store) return false;
        const Val a = valOf(in.a), b = valOf(in.b);
        Val out;
        if ((a.mask || b.mask) && in.op != Op::Mov) return false;  // a compare's lanes are -1, not 1: only copies
        if (isCmp(in.op) && (a.c != Cls::U || b.c != Cls::U)) {
            if (a.c == Cls::A && b.c == Cls::A) return false;
            if (in.fp ? in.extra != w_ : w_ != 8) return false;  // the compare's lanes are the loop's lanes
            // a 64-bit integer compare is one instruction on AArch64 and with SSE4.2 (PCMPGTQ); SSE2 needs nine,
            // which costs more than the predictable branch it replaces
            if (!in.fp && in.op != Op::Ceq && in.op != Op::Cne && !targetCpu().arm64 && !targetCpu().sse42)
                return false;
            if (in.fp && (a.c == Cls::A || b.c == Cls::A)) return false;
            out.c = Cls::V;
            out.mask = true;
            val_[in.dst] = out;
            vectorOps += 1;
            continue;
        }
        const bool anyV = a.c == Cls::V || b.c == Cls::V;
        const bool anyA = a.c == Cls::A || b.c == Cls::A;
        switch (in.op) {
        case Op::Load:
            if (a.c != Cls::A || a.k != w_) return false;
            out.c = Cls::V;
            break;
        case Op::Store:
            if (a.c != Cls::A || a.k != w_) return false;
            if (b.c == Cls::A && in.fp) return false;
            break;
        case Op::Mov:
            if (in.extra != 8 && (a.c != Cls::V || in.extra < w_) && a.c != Cls::U) return false;
            out = a;
            break;
        case Op::Add: case Op::Sub: case Op::Mul: case Op::Div: case Op::And: case Op::Or: case Op::Xor:
        case Op::Shl: case Op::Shr: case Op::Neg: case Op::Not: case Op::Sqrt: {
            if (!anyV && !anyA) {
                if (!pureOp(in)) return false;
                break;  // uniform
            }
            if (in.low32) return false;
            if (in.fp) {
                if (anyA) return false;  // an index used as a float: not handled
                if (in.op == Op::Add || in.op == Op::Sub || in.op == Op::Mul || in.op == Op::Div ||
                    in.op == Op::Neg || in.op == Op::Sqrt) {
                    if (in.extra != w_) return false;
                } else if (in.op == Op::And || in.op == Op::Or || in.op == Op::Xor) {
                    if (in.extra != w_ || (b.c != Cls::U)) return false;  // sign-bit masks on a float
                } else {
                    return false;
                }
                out.c = Cls::V;
                break;
            }
            if (!anyV) {  // affine arithmetic on the index
                const bool aA = a.c == Cls::A, bA = b.c == Cls::A;
                out.c = Cls::A;
                if (in.op == Op::Add) {
                    out.k = (aA ? a.k : 0) + (bA ? b.k : 0);
                    break;
                }
                if (in.op == Op::Sub) {
                    out.k = (aA ? a.k : 0) - (bA ? b.k : 0);
                    break;
                }
                if (in.op == Op::Neg) {
                    out.k = -a.k;
                    break;
                }
                if (in.op == Op::Shl && aA && in.b.kind == Operand::Kind::Imm && in.b.imm >= 0 && in.b.imm < 32) {
                    out.k = a.k << in.b.imm;
                    break;
                }
                if (in.op == Op::Mul && in.b.kind == Operand::Kind::Imm && aA && in.b.imm > -65536 && in.b.imm < 65536) {
                    out.k = a.k * in.b.imm;
                    break;
                }
                if (in.op == Op::Mul && in.a.kind == Operand::Kind::Imm && bA && in.a.imm > -65536 && in.a.imm < 65536) {
                    out.k = b.k * in.a.imm;
                    break;
                }
                // anything else on an index (a multiply by a variable, a division) becomes lanes of its own
            }
            // integer lanes; with lanes narrower than 8 bytes only operations whose low bits depend only on the
            // operands' low bits (the lanes keep nothing else)
            switch (in.op) {
            case Op::Add: case Op::Sub: case Op::And: case Op::Or: case Op::Xor: case Op::Neg: case Op::Not:
                break;
            case Op::Mul:
                if (w_ != 2 && w_ != 4) return false;  // SSE2 and NEON multiply 16- and 32-bit lanes directly
                break;
            case Op::Shl:
                if (w_ == 1 || in.b.kind != Operand::Kind::Imm || in.b.imm < 0 || in.b.imm >= 8 * w_) return false;
                break;
            case Op::Shr:
                if (w_ != 8 || in.arith || in.b.kind != Operand::Kind::Imm || in.b.imm < 0 || in.b.imm >= 64) return false;
                break;
            default:
                return false;
            }
            if (b.c == Cls::V && (in.op == Op::Shl || in.op == Op::Shr)) return false;
            out.c = Cls::V;
            break;
        }
        default:
            if (anyV || anyA || !pureOp(in)) return false;
            break;  // uniform
        }
        if (in.op == Op::Load || in.op == Op::Store) {
            if (std::find(streams_.begin(), streams_.end(), in.a.reg) == streams_.end()) streams_.push_back(in.a.reg);
            if (in.op == Op::Store) {
                storeStreams_.insert(in.a.reg);
                if (!firstStore_.count(in.a.reg)) firstStore_[in.a.reg] = pos;
            } else {
                lastLoad_[in.a.reg] = pos;
            }
        }
        if (out.c == Cls::V || in.op == Op::Store) vectorOps += 1;
        if (in.dst >= 0) val_[in.dst] = out;
    }
    if (vectorOps == 0) return false;
    for (const Mask& mk : masks_)
        if (!valOf(Operand::vreg(mk.cond)).mask) return false;
    // reduction operands that are affine or uniform are fine; one that is varying must be 8-byte integer lanes (above)
    int pairs = 0;
    for (int s : storeStreams_)
        for (int x : streams_)
            if (x != s && !(storeStreams_.count(x) && x < s)) pairs += 1;
    if (pairs > kMaxPairs) return false;
    uf_ = (w_ >= 4 && vectorOps <= kUnrollUpTo) ? 2 : 1;
    return true;
}

// The value of o in the turn whose index is `at`, computed in front of the loop by copying the pure instructions that
// make it (they are affine or uniform, so they cannot fault).
Operand LoopVectorizer::evalAt(const Operand& o, const Operand& at, std::map<int, Operand>& memo, std::vector<Inst>& out) {
    if (!isReg(o)) return o;
    if (o.reg == iv_) return at;
    if (!inLoop(o.reg)) return o;
    auto it = memo.find(o.reg);
    if (it != memo.end()) return it->second;
    Inst c = *code_[static_cast<std::size_t>(defPos_[o.reg])];
    c.a = evalAt(c.a, at, memo, out);
    c.b = evalAt(c.b, at, memo, out);
    c.dst = fresh();
    c.pos = pos_;
    out.push_back(c);
    const Operand r = Operand::vreg(c.dst);
    memo[o.reg] = r;
    return r;
}

int LoopVectorizer::splat(const Operand& o, bool fp) {
    const bool imm = o.kind == Operand::Kind::Imm;
    const auto key = std::make_pair(std::make_pair(imm ? -1 : o.reg, imm ? o.imm : 0), imm ? 0 : (fp ? 1 : 0));
    auto it = splats_.find(key);
    if (it != splats_.end()) return it->second;
    const int d = fresh();
    pre_.push_back(vec(VO::Splat, d, o, Operand::none(), fp && !imm));  // a constant's bits go in as an integer
    splats_[key] = d;
    return d;
}

Operand LoopVectorizer::scalarOf(const Operand& o, const Operand& viu, const std::map<int, int>& m) const {
    if (!isReg(o)) return o;
    if (o.reg == iv_) return viu;
    auto it = m.find(o.reg);
    return it == m.end() ? o : Operand::vreg(it->second);
}

Operand LoopVectorizer::vectorOf(const Operand& o, bool fp, const Operand& viu, std::map<int, int>& m,
                                 std::vector<Inst>& out) {
    const Val v = valOf(o);
    if (v.c == Cls::V) return Operand::vreg(m.at(o.reg));
    if (v.c == Cls::U) {
        if (!isReg(o) || !inLoop(o.reg)) return Operand::vreg(splat(o, fp));
        const int d = fresh();
        out.push_back(vec(VO::Splat, d, scalarOf(o, viu, m), Operand::none(), fp));
        return Operand::vreg(d);
    }
    // affine: its value in lane 0, plus (0, k, 2k, ...)
    auto st = steps_.find(v.k);
    if (st == steps_.end()) {
        Inst l = vec(VO::Lanes, fresh(), Operand::none());
        for (int i = 0; i < vf_; ++i) l.args.push_back(Operand::number(v.k * i));
        st = steps_.emplace(v.k, l.dst).first;
        pre_.push_back(l);
    }
    const int s = fresh();
    out.push_back(vec(VO::Splat, s, scalarOf(o, viu, m)));
    const int d = fresh();
    out.push_back(vec(VO::Add, d, Operand::vreg(s), Operand::vreg(st->second)));
    return Operand::vreg(d);
}

VO vecOpOf(Op op) {
    switch (op) {
    case Op::Ceq: return VO::Eq;
    case Op::Cne: return VO::Ne;
    case Op::Clt: return VO::Lt;
    case Op::Cle: return VO::Le;
    case Op::Cgt: return VO::Gt;
    case Op::Cge: return VO::Ge;
    case Op::Add: return VO::Add;
    case Op::Sub: return VO::Sub;
    case Op::Mul: return VO::Mul;
    case Op::Div: return VO::Div;
    case Op::And: return VO::And;
    case Op::Or: return VO::Or;
    case Op::Xor: return VO::Xor;
    case Op::Shl: return VO::Shl;
    case Op::Shr: return VO::Shr;
    case Op::Neg: return VO::Neg;
    case Op::Not: return VO::Not;
    default: return VO::Sqrt;
    }
}

// One copy of the loop body for the lanes starting at index viu.
void LoopVectorizer::emitBody(std::vector<Inst>& out, const Operand& viu, std::vector<std::vector<int>>& acc, int u) {
    std::map<int, int> m;
    for (std::size_t p = 0; p < code_.size(); ++p) {
        if (skip_[p]) continue;
        const Inst& in = *code_[p];
        auto rd = redAt_.find(static_cast<int>(p));
        if (rd != redAt_.end()) {
            if (rd->second < 0) continue;
            const Reduction& red = reds_[static_cast<std::size_t>(rd->second)];
            const int a = acc[static_cast<std::size_t>(rd->second)][static_cast<std::size_t>(u)];
            Operand x = vectorOf(red.x, false, viu, m, out);
            const int cnd = condOf_[p];
            if (cnd >= 0) {  // only the lanes whose condition holds
                const Mask& mk = masks_[static_cast<std::size_t>(cnd)];
                Operand mv = Operand::vreg(m.at(mk.cond));
                if (!mk.whenTrue) {
                    const int nm = fresh();
                    out.push_back(vec(VO::Not, nm, mv));
                    mv = Operand::vreg(nm);
                }
                const int xm = fresh();
                out.push_back(vec(VO::And, xm, x, mv));
                x = Operand::vreg(xm);
            }
            out.push_back(vec(vecOpOf(red.op), a, Operand::vreg(a), x));
            out.back().extra = 8;
            continue;
        }
        const bool varying = in.op == Op::Store || (in.dst >= 0 && val_[in.dst].c == Cls::V);
        if (!varying) {
            Inst c = in;
            c.a = scalarOf(in.a, viu, m);
            c.b = scalarOf(in.b, viu, m);
            c.dst = fresh();
            c.pos = pos_;
            m[in.dst] = c.dst;
            out.push_back(c);
            continue;
        }
        switch (in.op) {
        case Op::Load: {
            const int d = fresh();
            out.push_back(vec(VO::Load, d, scalarOf(in.a, viu, m)));
            m[in.dst] = d;
            break;
        }
        case Op::Store:
            out.push_back(vec(VO::Store, -1, scalarOf(in.a, viu, m), vectorOf(in.b, in.fp, viu, m, out)));
            break;
        case Op::Mov:
            m[in.dst] = m.at(in.a.reg);
            break;
        default: {
            const VO vo = in.op == Op::Sqrt ? VO::Sqrt : vecOpOf(in.op);
            const bool fpLanes = in.fp && !(in.op == Op::And || in.op == Op::Or || in.op == Op::Xor);
            Inst c = vec(vo, fresh(), vectorOf(in.a, fpLanes, viu, m, out));
            if (isCmp(in.op)) {
                c.b = vectorOf(in.b, fpLanes, viu, m, out);
                c.uns = in.uns;
            } else if (in.op == Op::Shl || in.op == Op::Shr) {
                c.b = in.b;  // the count, a constant
                c.uns = true;
            } else if (in.op != Op::Neg && in.op != Op::Not && in.op != Op::Sqrt) {
                c.b = vectorOf(in.b, fpLanes, viu, m, out);
            }
            c.fp = fpLanes;
            m[in.dst] = c.dst;
            out.push_back(c);
            break;
        }
        }
    }
}

void LoopVectorizer::transform() {
    const Block& hb = f_.blocks[static_cast<std::size_t>(h_)];
    pos_ = hb.code.empty() ? SrcPos{} : hb.code.front().pos;
    const std::string hName = hb.name, exitName = f_.blocks[static_cast<std::size_t>(exit_)].name;
    const std::string base = hName + ".vec";
    const std::string nPre = base + ".pre", nLt = base + ".lt", nCount = base + ".count", nCheck = base + ".check",
                      nBody = base + ".body", nDone = base + ".done";
    const int block = vf_ * uf_;
    const Operand i0 = Operand::vreg(iv_);
    auto cmpI = [&](Op op, int dst, Operand a, Operand b, bool uns) {
        Inst c = make(op, dst, a, b);
        c.uns = uns;
        return c;
    };
    auto br = [&](Operand c, const std::string& t, const std::string& e) {
        Inst b = make(Op::Br, -1, c);
        b.label = t;
        b.label2 = e;
        return b;
    };
    std::vector<Block> added;
    auto newBlock = [&](const std::string& name) -> Block& {
        added.emplace_back();
        added.back().name = name;
        return added.back();
    };

    // Is a vector step's worth of turns left? "i <= L" is "i < L + 1" unless L is the largest number (then the
    // original loop runs).
    Operand lim = limit_;
    const Op contOp = cont_ == Op::Cne ? Op::Cne : Op::Clt;
    if (cont_ == Op::Cle) {
        const std::int64_t mx = contUns_ ? -1 : INT64_MAX;
        if (limit_.kind == Operand::Kind::Imm) {
            if (limit_.imm == mx) return;  // checked by run() before anything changes
            lim = Operand::number(limit_.imm + 1);
        } else {
            Block& pre = newBlock(nPre);
            const int c = fresh(), l1 = fresh();
            pre.code.push_back(cmpI(Op::Ceq, c, limit_, Operand::number(mx), false));
            pre.code.push_back(make(Op::Add, l1, limit_, Operand::number(1)));
            pre.code.push_back(br(Operand::vreg(c), hName, nLt));
            lim = Operand::vreg(l1);
        }
    }
    {
        Block& lt = newBlock(added.empty() ? nPre : nLt);
        const int c = fresh();
        lt.code.push_back(cmpI(contOp, c, i0, lim, contUns_));
        lt.code.push_back(br(Operand::vreg(c), nCount, hName));
    }
    const int rem = fresh();
    {
        Block& count = newBlock(nCount);
        count.code.push_back(make(Op::Sub, rem, lim, i0));
        const int c = fresh();
        count.code.push_back(cmpI(Op::Clt, c, Operand::vreg(rem), Operand::number(block), true));
        count.code.push_back(br(Operand::vreg(c), hName, nCheck));
    }
    // The end of the vector turns, the guards and the overlaps.
    const int vlen = fresh(), e = fresh(), lastI = fresh();
    Operand badAny = Operand::none();  // set when a check can send the turns to the scalar loop
    {
        Block& check = newBlock(nCheck);
        std::vector<Inst>& cc = check.code;
        cc.push_back(make(Op::And, vlen, Operand::vreg(rem), Operand::number(-static_cast<std::int64_t>(block))));
        cc.push_back(make(Op::Add, e, i0, Operand::vreg(vlen)));
        cc.push_back(make(Op::Sub, lastI, Operand::vreg(e), Operand::number(1)));
        std::map<int, Operand> atFirst, atLast;
        std::vector<Operand> bad;
        auto addBad = [&](Inst c) {
            cc.push_back(c);
            bad.push_back(Operand::vreg(c.dst));
        };
        for (const Guard& gd : guards_) {
            const Inst& c = *code_[static_cast<std::size_t>(gd.cmpPos)];
            const Op exitOp = gd.exitWhen ? c.op : negateCmp(c.op);
            auto exitsAt = [&](std::map<int, Operand>& memo, const Operand& at) {
                const Operand a = evalAt(c.a, at, memo, cc);
                const Operand b = evalAt(c.b, at, memo, cc);
                addBad(cmpI(exitOp, fresh(), a, b, c.uns));
            };
            exitsAt(atFirst, i0);
            if (gd.affine < 0) continue;  // the same in every turn
            exitsAt(atLast, Operand::vreg(lastI));
            const Operand& x = gd.affine == 0 ? c.a : c.b;
            const Operand lo = evalAt(x, i0, atFirst, cc);
            const Operand hi = evalAt(x, Operand::vreg(lastI), atLast, cc);
            addBad(cmpI(Op::Cgt, fresh(), lo, hi, c.uns));  // the compared value wraps inside the range
        }
        // The overlap checks (Allen and Kennedy 2.4), over the bytes the vector turns touch: span from each stream's
        // first address. A stream only read, and read in each turn before the store stream is written, may start at or
        // after the store stream (each turn then reads what no earlier turn wrote, in either order) or end before it;
        // any other pair must be apart or be the very same elements (two names for one buffer: each turn reads and
        // writes only its own element). A range that wraps past the top of the address space is not memory: both
        // loops fault on it.
        int span = -1;
        for (int s : storeStreams_) {
            for (int x : streams_) {
                if (x == s || (storeStreams_.count(x) && x < s)) continue;
                if (span < 0) {
                    span = fresh();
                    const int shift = w_ == 1 ? 0 : w_ == 2 ? 1 : w_ == 4 ? 2 : 3;
                    cc.push_back(make(Op::Shl, span, Operand::vreg(vlen), Operand::number(shift)));
                }
                const Operand ss = evalAt(Operand::vreg(s), i0, atFirst, cc);
                const Operand xs = evalAt(Operand::vreg(x), i0, atFirst, cc);
                const int xe = fresh(), xEndsAfter = fresh(), clash = fresh();
                cc.push_back(make(Op::Add, xe, xs, Operand::vreg(span)));
                cc.push_back(cmpI(Op::Cgt, xEndsAfter, Operand::vreg(xe), ss, true));
                const bool forward = !storeStreams_.count(x) && lastLoad_.count(x) && lastLoad_[x] < firstStore_[s];
                if (forward) {
                    const int xBefore = fresh();
                    cc.push_back(cmpI(Op::Clt, xBefore, xs, ss, true));
                    cc.push_back(make(Op::And, clash, Operand::vreg(xBefore), Operand::vreg(xEndsAfter)));
                } else {
                    const int se = fresh(), sEndsAfter = fresh(), meet = fresh(), differ = fresh();
                    cc.push_back(make(Op::Add, se, ss, Operand::vreg(span)));
                    cc.push_back(cmpI(Op::Cgt, sEndsAfter, Operand::vreg(se), xs, true));
                    cc.push_back(make(Op::And, meet, Operand::vreg(xEndsAfter), Operand::vreg(sEndsAfter)));
                    cc.push_back(cmpI(Op::Cne, differ, xs, ss, false));
                    cc.push_back(make(Op::And, clash, Operand::vreg(meet), Operand::vreg(differ)));
                }
                bad.push_back(Operand::vreg(clash));
            }
        }
        for (std::size_t k = 1; k < bad.size(); ++k) {
            const int d = fresh();
            cc.push_back(make(Op::Or, d, bad[0], bad[k]));
            bad[0] = Operand::vreg(d);
        }
        if (!bad.empty()) badAny = bad[0];
    }
    // The vector loop: uf_ copies of the body per step, each reduction with an accumulator per copy.
    const int vi = fresh();
    std::vector<std::vector<int>> acc(reds_.size(), std::vector<int>(static_cast<std::size_t>(uf_), -1));
    for (auto& r : acc)
        for (int& a : r) a = fresh();
    std::vector<Inst> loop;
    for (int u = 0; u < uf_; ++u) {
        Operand viu = Operand::vreg(vi);
        if (u > 0) {
            const int d = fresh();
            loop.push_back(make(Op::Add, d, Operand::vreg(vi), Operand::number(static_cast<std::int64_t>(u) * vf_)));
            viu = Operand::vreg(d);
        }
        emitBody(loop, viu, acc, u);
    }
    // The splats, constants and accumulators are set at the end of the check block, which then goes straight into the
    // vector loop (or to the scalar loop when a check failed): the values made for the loop are set right in front of
    // it, with no block of their own between the check and the loop.
    {
        std::vector<Inst>& cc = added.back().code;  // the check block, the last one made
        cc.insert(cc.end(), pre_.begin(), pre_.end());
        for (std::size_t r = 0; r < reds_.size(); ++r)
            for (int a : acc[r]) {
                Inst z = reds_[r].op == Op::And ? vec(VO::Splat, a, Operand::number(-1)) : vec(VO::Zero, a, Operand::none());
                z.extra = 8;
                cc.push_back(z);
            }
        cc.push_back(make(Op::Mov, vi, i0));
        if (badAny.kind == Operand::Kind::None) {
            Inst j = make(Op::Jmp, -1, Operand::none());
            j.label = nBody;
            cc.push_back(j);
        } else {
            cc.push_back(br(badAny, hName, nBody));
        }
    }
    {
        Block& body = newBlock(nBody);
        body.code = std::move(loop);
        body.code.push_back(make(Op::Add, vi, Operand::vreg(vi), Operand::number(block)));
        const int c = fresh();
        body.code.push_back(cmpI(Op::Cne, c, Operand::vreg(vi), Operand::vreg(e), false));
        body.code.push_back(br(Operand::vreg(c), nBody, nDone));
    }
    // After the vector loop: the accumulators go into the scalar reductions, the index is set, and the original loop
    // does the turns that are left.
    {
        Block& done = newBlock(nDone);
        for (std::size_t r = 0; r < reds_.size(); ++r) {
            const Reduction& red = reds_[r];
            for (int a : acc[r])
                for (int l = 0; l < 2; ++l) {
                    const int t = fresh();
                    Inst x = vec(VO::Extract, t, Operand::vreg(a));
                    x.extra = 8;
                    x.lane = l;
                    done.code.push_back(x);
                    done.code.push_back(make(red.op, red.r, Operand::vreg(red.r), Operand::vreg(t)));
                }
            if (red.t >= 0) done.code.push_back(make(Op::Mov, red.t, Operand::vreg(red.r)));
        }
        done.code.push_back(make(Op::Mov, iv_, Operand::vreg(vi)));
        if (ivNext_ >= 0) done.code.push_back(make(Op::Mov, ivNext_, Operand::vreg(vi)));
        const int c = fresh();
        done.code.push_back(cmpI(contOp, c, Operand::vreg(vi), lim, contUns_));
        done.code.push_back(br(Operand::vreg(c), hName, exitName));
    }

    // Entries to h from outside the loop now enter the new code (a block that falls into h falls into it: it is
    // placed in front of h).
    for (int p : g_.pred[static_cast<std::size_t>(h_)]) {
        if (body_[static_cast<std::size_t>(p)]) continue;
        Block& pb = f_.blocks[static_cast<std::size_t>(p)];
        const int ti = termIndex(pb);
        if (ti < 0) continue;
        forEachSuccessor(pb.code[static_cast<std::size_t>(ti)], [&](std::string& l) {
            if (l == hName) l = nPre;
        });
    }
    f_.blocks.insert(f_.blocks.begin() + h_, std::make_move_iterator(added.begin()), std::make_move_iterator(added.end()));
}

// True when no path from instruction `from` to the loop's entry sets reg (the blocks on such paths: reachable from
// from's block without passing h, and reaching h's outside predecessors).
bool LoopVectorizer::unchangedSince(int reg, const Inst* from) const {
    int fb = -1, fi = -1;
    for (int b = 0; b < g_.n && fb < 0; ++b) {
        const Block& blk = f_.blocks[static_cast<std::size_t>(b)];
        for (std::size_t k = 0; k < blk.code.size(); ++k)
            if (&blk.code[k] == from) {
                fb = b;
                fi = static_cast<int>(k);
            }
    }
    if (fb < 0 || body_[static_cast<std::size_t>(fb)]) return false;
    std::vector<char> fwd(static_cast<std::size_t>(g_.n), 0), back(static_cast<std::size_t>(g_.n), 0);
    std::vector<int> work;
    bool fbAgain = false;  // from's block is reached again (a cycle): all of it counts
    for (int s : g_.succ[static_cast<std::size_t>(fb)]) work.push_back(s);
    while (!work.empty()) {
        const int x = work.back();
        work.pop_back();
        if (x == h_ || fwd[static_cast<std::size_t>(x)]) continue;
        fwd[static_cast<std::size_t>(x)] = 1;
        if (x == fb) fbAgain = true;
        for (int s : g_.succ[static_cast<std::size_t>(x)]) work.push_back(s);
    }
    for (int p : g_.pred[static_cast<std::size_t>(h_)])
        if (!body_[static_cast<std::size_t>(p)]) work.push_back(p);
    while (!work.empty()) {
        const int x = work.back();
        work.pop_back();
        if (back[static_cast<std::size_t>(x)]) continue;
        back[static_cast<std::size_t>(x)] = 1;
        if (x == fb) continue;
        for (int p : g_.pred[static_cast<std::size_t>(x)]) work.push_back(p);
    }
    auto sets = [&](const Inst& in) {
        bool yes = false;
        forDefs(in, [&](int d) { yes = yes || d == reg; });
        return yes;
    };
    for (int b = 0; b < g_.n; ++b) {
        if (!back[static_cast<std::size_t>(b)]) continue;
        if (b != fb && !fwd[static_cast<std::size_t>(b)]) continue;
        const Block& blk = f_.blocks[static_cast<std::size_t>(b)];
        const std::size_t first = (b == fb && !fbAgain) ? static_cast<std::size_t>(fi) + 1 : 0;
        for (std::size_t k = first; k < blk.code.size(); ++k)
            if (sets(blk.code[k])) return false;
    }
    return true;
}

// True when what sets the index and the limit just before the loop bounds the turns below one vector step, so the
// vector loop could never run (its check in front would only cost time): a constant start and limit, a limit masked to
// a small number (x & c, from 0), or the rest of a loop that went in steps of 2^k (start (L >> k) << k or L & -2^k,
// limit L): at most 2^k - 1 turns.
bool LoopVectorizer::tooFewTurns() const {
    const int block = vf_ * uf_;
    int outside = -1;
    for (int p : g_.pred[static_cast<std::size_t>(h_)]) {
        if (body_[static_cast<std::size_t>(p)]) continue;
        if (outside >= 0) return false;
        outside = p;
    }
    if (outside < 0) return false;
    // the instructions that run just before the loop, the nearest first (through blocks with one predecessor)
    std::vector<const Inst*> before;
    for (int b = outside, n = 0; b >= 0 && n < 4; ++n) {
        const Block& blk = f_.blocks[static_cast<std::size_t>(b)];
        const int ti = termIndex(blk);
        for (int k = (ti < 0 ? static_cast<int>(blk.code.size()) : ti) - 1; k >= 0; --k)
            before.push_back(&blk.code[static_cast<std::size_t>(k)]);
        b = g_.pred[static_cast<std::size_t>(b)].size() == 1 ? g_.pred[static_cast<std::size_t>(b)][0] : -1;
    }
    // the nearest definition of r at or after index `from`, and its index; else, when r is set only once in the
    // function, that definition (it runs before every read), at an index past the end
    auto defOf = [&](int r, std::size_t from, std::size_t& at) -> const Inst* {
        for (std::size_t k = from; k < before.size(); ++k) {
            bool sets = false;
            forDefs(*before[k], [&](int d) { sets = sets || d == r; });
            if (sets) {
                at = k;
                return before[k];
            }
        }
        const Inst* only = nullptr;
        int count = 0;
        for (const Block& b : f_.blocks)
            for (const Inst& in : b.code)
                forDefs(in, [&](int d) {
                    if (d == r) {
                        only = &in;
                        count += 1;
                    }
                });
        at = before.size();
        return count == 1 && !inLoop(r) ? only : nullptr;
    };
    auto constant = [&](const Operand& o, std::int64_t& v) {
        if (o.kind == Operand::Kind::Imm) {
            v = o.imm;
            return true;
        }
        std::size_t at = 0;
        const Inst* d = isReg(o) ? defOf(o.reg, 0, at) : nullptr;
        if (d && d->op == Op::Mov && d->a.kind == Operand::Kind::Imm && d->extra == 8) {
            v = d->a.imm;
            return true;
        }
        return false;
    };
    std::int64_t i0 = 0, lim = 0;
    const bool startKnown = constant(Operand::vreg(iv_), i0);
    if (startKnown && constant(limit_, lim)) {
        const std::uint64_t turns = static_cast<std::uint64_t>(lim) - static_cast<std::uint64_t>(i0);
        return cont_ != Op::Cne && turns < static_cast<std::uint64_t>(block) &&
               (contUns_ ? static_cast<std::uint64_t>(i0) < static_cast<std::uint64_t>(lim) : i0 < lim);
    }
    if (!isReg(limit_)) return false;
    std::size_t at = 0;
    if (startKnown && i0 >= 0) {  // a limit masked to a small number
        const Inst* d = defOf(limit_.reg, 0, at);
        if (d && d->op == Op::And && d->b.kind == Operand::Kind::Imm && d->b.imm >= 0 && d->b.imm < block) return true;
    }
    // the rest of a loop in steps of 2^k
    std::size_t atStart = 0;
    const Inst* s = defOf(iv_, 0, atStart);
    if (!s) return false;
    std::size_t atLimit = 0;
    const Inst* l = defOf(limit_.reg, 0, atLimit);
    if (l && atLimit <= atStart) return false;  // the limit changes after the start was set from it
    std::int64_t step = 0;
    if (s->op == Op::And && isReg(s->a) && s->a.reg == limit_.reg && s->b.kind == Operand::Kind::Imm && s->b.imm < 0) {
        step = -s->b.imm;
    } else if (s->op == Op::Shl && isReg(s->a) && s->b.kind == Operand::Kind::Imm && s->b.imm > 0 && s->b.imm < 16) {
        std::size_t atQ = 0;
        const Inst* q = defOf(s->a.reg, atStart + 1, atQ);
        if (!q || q->op != Op::Shr || q->arith || !isReg(q->a) || q->a.reg != limit_.reg ||
            q->b.kind != Operand::Kind::Imm || q->b.imm != s->b.imm)
            return false;
        if (atQ >= before.size() ? !unchangedSince(limit_.reg, q) : (l && atLimit <= atQ)) return false;
        step = std::int64_t{1} << s->b.imm;
    } else {
        return false;
    }
    return step > 0 && (step & (step - 1)) == 0 && step - 1 < block;
}

bool LoopVectorizer::run(int h, int latch) {
    h_ = h;
    latch_ = latch;
    if (h_ == 0) return false;
    if (!findChain() || !findLatch() || !collect() || !findReductions() || !classify()) return false;
    if (cont_ == Op::Cle && limit_.kind == Operand::Kind::Imm && limit_.imm == (contUns_ ? -1 : INT64_MAX)) return false;
    if (cont_ != Op::Cle && tooFewTurns()) return false;
    transform();
    return true;
}

}  // namespace

bool vectorizeLoops(Function& f) {
    if (!targetCpu().vectorize) return false;
    if (!understood(f) || !f.plainLoads) return false;
    std::set<std::string> tried;
    bool any = false;
    for (int round = 0; round < 32; ++round) {
        const Cfg g = buildCfg(f);
        const std::vector<int> idom = dominators(g);
        const std::vector<char> taken = addressTaken(f);
        Liveness live;
        if (!computeLiveness(f, g, taken, live)) return any;
        int next = registerCount(f);
        bool did = false;
        for (int t = 0; t < g.n && !did; ++t) {
            if (idom[static_cast<std::size_t>(t)] < 0) continue;
            for (int h : g.succ[static_cast<std::size_t>(t)]) {
                if (!dominates(idom, h, t)) continue;
                const std::string& name = f.blocks[static_cast<std::size_t>(h)].name;
                if (!tried.insert(name).second) continue;
                LoopVectorizer lv(f, g, live, taken, next);
                if (lv.run(h, t)) {
                    did = true;
                    break;
                }
            }
        }
        if (!did) break;
        any = true;
    }
    return any;
}

}  // namespace opt
}  // namespace okaycodegen
