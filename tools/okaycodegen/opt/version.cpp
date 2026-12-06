// Loop versioning for bounds checks (the Faster-Than-Cpp plan, item S2: docs/wiki/okayscript/Faster-Than-Cpp.md).
//
// A loop counts a register i up by a constant step c (1 to 2^20) and leaves when i + c < N (or <= N) fails, and its body checks an index i or base + i
// against a length (OkayScript's bounds check: "bad = idx >=u len; br bad, <panic>, <go on>"), where N, base and len do
// not change in the loop. Before the loop one test decides whether every check of every turn would pass: then a copy of
// the loop without those checks runs; otherwise the loop as written, whose checks panic at the same turn with the same
// message as before. The program's output is the same either way, and the copy has no compare and branch per check.
//
// Written from: the induction-variable and range ideas of Aho, Lam, Sethi, Ullman, "Compilers" (2nd ed., 9.8, region
// analysis and induction variables); Bodik, Gupta and Sarkar, "ABCD: Eliminating Array Bounds Checks on Demand" (PLDI
// 2000), which shows why a check whose index stays in [lo, hi] can go; and the loop versioning of Allen and Kennedy,
// "Optimizing Compilers for Modern Architectures" (2001), which runs a checked and an unchecked copy behind one
// test. The code is ours.
//
// What the test proves, for the turns that run (wrapping 64-bit arithmetic, as the IR's):
//   i0 < N (signed or unsigned as the loop test is), and for a signed loop i0 >= 0. The loop is entered at its first
//   block with i = i0 and goes round only from its latch, after "i = i + 1", when the new i < N; so i takes the values
//   i0, i0 + 1, ..., at most N - 1 before the increment and at most N after it, and never wraps.
//   For each check of base + i (read before the increment; after it, one more): top = base + (N - 1) (or + N) does not
//   wrap (top >=u base) and top <u len. Then every index lies in [base + i0, top] and is below len.
//   Round F2: with a step c > 1, or a test i <= N, the last i before the step is at most last = N - 1 (or N), and after
//   it at most last + c; the test also asks N <= max - c (+ 1 for <), so last + c does not wrap, and i0 <= N for <=.
#include "opt/opt.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace okaycodegen {
namespace opt {
namespace {

constexpr int kMaxBodyInsts = 160;  // the copy doubles the loop's code: small loops only
constexpr int kMaxBodyBlocks = 12;
constexpr std::int64_t kMaxStep = 1 << 20;  // a counter's step: i = i + c with 1 <= c <= this

bool coldCallBlock(const Block& b) {
    for (const Inst& in : b.code)
        if (in.op == Inst::Op::Call && in.noReturn) return true;
    return false;
}

// A block that falls into the next one gets an explicit jump (the same meaning), so blocks can be moved and copied.
void explicitJumps(Function& f) {
    for (std::size_t i = 0; i + 1 < f.blocks.size(); ++i) {
        Block& b = f.blocks[i];
        bool term = false;
        for (const Inst& in : b.code) term = term || terminatesBlock(in.op);
        if (term) continue;
        Inst j;
        j.op = Inst::Op::Jmp;
        j.label = f.blocks[i + 1].name;
        if (!b.code.empty()) j.pos = b.code.back().pos;
        b.code.push_back(j);
    }
}

struct Check {
    int block = -1;       // the block whose last instruction is the check's branch
    Operand base;         // index = base + i (base the constant 0 when the index is i itself)
    int after = 0;        // 1 when the index reads i after the increment
    Operand len;
    std::int64_t constHi = -1;  // >= 0: the index is at most this on every turn, whatever i is (its range is known)
};

// The largest value register r can hold just before instruction `at` of block b, from the instruction that set it
// earlier in b (r set only there in the loop): x & m is at most m, a logical x >> s at most 2^(64-s) - 1, a narrowing
// unsigned move of w bytes at most 2^(8w) - 1, x + c at most x's bound + c (when that does not wrap), a constant itself.
// The interval domain of Cousot and Cousot (1977), on the operations a table index is usually made with.
bool rangeIn(const Block& b, int at, int r, const std::vector<int>& defs, const std::vector<char>& taken,
             std::uint64_t& hi, int depth) {
    if (depth > 4 || r < 0 || taken[static_cast<std::size_t>(r)] || defs[static_cast<std::size_t>(r)] != 1) return false;
    int k = at - 1;
    while (k >= 0 && b.code[static_cast<std::size_t>(k)].dst != r) --k;
    if (k < 0) return false;
    const Inst& d = b.code[static_cast<std::size_t>(k)];
    if (d.fp || d.op == Inst::Op::Vec) return false;
    const std::uint64_t cap = 1ull << 62;
    if (d.op == Inst::Op::And && d.b.kind == Operand::Kind::Imm && d.b.imm >= 0) {
        hi = static_cast<std::uint64_t>(d.b.imm);
        return hi < cap;
    }
    if (d.op == Inst::Op::Shr && !d.arith && d.b.kind == Operand::Kind::Imm && d.b.imm >= 2 && d.b.imm <= 63) {
        hi = (1ull << (64 - d.b.imm)) - 1;
        return true;
    }
    if (d.op == Inst::Op::Mov && d.uns && (d.extra == 1 || d.extra == 2 || d.extra == 4)) {
        hi = (1ull << (8 * d.extra)) - 1;
        return true;
    }
    if (d.op == Inst::Op::Mov && d.extra >= 8 && d.a.kind == Operand::Kind::Imm && d.a.imm >= 0) {
        hi = static_cast<std::uint64_t>(d.a.imm);
        return hi < cap;
    }
    if (d.op == Inst::Op::Mov && d.extra >= 8 && d.a.kind == Operand::Kind::Reg)
        return rangeIn(b, k, d.a.reg, defs, taken, hi, depth + 1);
    if (d.op == Inst::Op::Add && !d.low32) {
        const Operand* reg = d.a.kind == Operand::Kind::Reg ? &d.a : &d.b;
        const Operand* imm = d.a.kind == Operand::Kind::Imm ? &d.a : &d.b;
        if (reg->kind != Operand::Kind::Reg || imm->kind != Operand::Kind::Imm || imm->imm < 0 ||
            static_cast<std::uint64_t>(imm->imm) >= cap)
            return false;
        std::uint64_t x = 0;
        if (!rangeIn(b, k, reg->reg, defs, taken, x, depth + 1)) return false;
        hi = x + static_cast<std::uint64_t>(imm->imm);
        return hi < cap;
    }
    return false;
}

bool versionOne(Function& f, std::set<std::string>& done) {
    Cfg g = buildCfg(f);
    std::vector<int> idom = dominators(g);
    const int regs = registerCount(f);
    std::vector<char> taken = addressTaken(f);
    taken.resize(static_cast<std::size_t>(regs), 0);
    for (int latch = 0; latch < g.n; ++latch) {
        for (int h : g.succ[static_cast<std::size_t>(latch)]) {
            if (idom[static_cast<std::size_t>(latch)] < 0 || !dominates(idom, h, latch)) continue;  // not a back edge
            if (h == 0 || done.count(f.blocks[static_cast<std::size_t>(h)].name)) continue;
            // the natural loop of latch -> h
            std::vector<char> in(static_cast<std::size_t>(g.n), 0);
            in[static_cast<std::size_t>(h)] = 1;
            std::vector<int> stack;
            if (!in[static_cast<std::size_t>(latch)]) {
                in[static_cast<std::size_t>(latch)] = 1;
                stack.push_back(latch);
            }
            while (!stack.empty()) {
                int b = stack.back();
                stack.pop_back();
                for (int p : g.pred[static_cast<std::size_t>(b)])
                    if (!in[static_cast<std::size_t>(p)]) {
                        in[static_cast<std::size_t>(p)] = 1;
                        stack.push_back(p);
                    }
            }
            std::vector<int> body;
            int insts = 0;
            for (int b = 0; b < g.n; ++b)
                if (in[static_cast<std::size_t>(b)]) {
                    body.push_back(b);
                    insts += static_cast<int>(f.blocks[static_cast<std::size_t>(b)].code.size());
                }
            if (static_cast<int>(body.size()) > kMaxBodyBlocks || insts > kMaxBodyInsts) continue;
            // innermost, one back edge: no other edge in the body goes to h, and none goes back to another body block
            bool simple = true;
            for (int b : body)
                for (int s : g.succ[static_cast<std::size_t>(b)])
                    if (in[static_cast<std::size_t>(s)] && dominates(idom, s, b) && !(b == latch && s == h)) simple = false;
            // one way in from outside: the preheader
            int pre = -1;
            for (int p : g.pred[static_cast<std::size_t>(h)])
                if (!in[static_cast<std::size_t>(p)]) {
                    if (pre >= 0) simple = false;
                    pre = p;
                }
            if (!simple || pre < 0) continue;
            for (int b : body)
                for (const Inst& x : f.blocks[static_cast<std::size_t>(b)].code)
                    if (x.op == Inst::Op::Switch || (x.op == Inst::Op::Call && x.func.empty())) simple = false;
            if (!simple) continue;
            // registers set in the loop, and how often
            std::vector<int> defs(static_cast<std::size_t>(regs), 0);
            for (int b : body)
                for (const Inst& x : f.blocks[static_cast<std::size_t>(b)].code)
                    forDefs(x, [&](int d) { defs[static_cast<std::size_t>(d)] += 1; });
            auto invariant = [&](const Operand& o) {
                if (o.kind == Operand::Kind::Imm) return true;
                return o.kind == Operand::Kind::Reg && !taken[static_cast<std::size_t>(o.reg)] &&
                       defs[static_cast<std::size_t>(o.reg)] == 0;
            };
            // the latch: ... i = i + 1 ... t = i < N; br t, h, exit
            // (iv stays -1 when the loop has no such counter: then only checks of an index with a known range go)
            const Block& lb = f.blocks[static_cast<std::size_t>(latch)];
            int iv = -1, incAt = -1;
            std::int64_t step = 1;
            Inst lcmp;
            if (lb.code.size() >= 3) {
                const Inst& lbr = lb.code.back();
                lcmp = lb.code[lb.code.size() - 2];
                if (lbr.op == Inst::Op::Br && lbr.label == f.blocks[static_cast<std::size_t>(h)].name &&
                    lbr.label2 != lbr.label && lbr.a.kind == Operand::Kind::Reg && (lcmp.op == Inst::Op::Clt || lcmp.op == Inst::Op::Cle) && !lcmp.fp && !lcmp.low32 &&
                    lcmp.dst == lbr.a.reg && lcmp.a.kind == Operand::Kind::Reg && invariant(lcmp.b) &&
                    !taken[static_cast<std::size_t>(lcmp.a.reg)] && defs[static_cast<std::size_t>(lcmp.a.reg)] == 1) {
                    for (std::size_t k = 0; k + 2 < lb.code.size(); ++k) {
                        const Inst& x = lb.code[k];
                        if (x.dst == lcmp.a.reg && x.op == Inst::Op::Add && !x.fp && !x.low32 &&
                            x.a.kind == Operand::Kind::Reg && x.a.reg == lcmp.a.reg && x.b.kind == Operand::Kind::Imm &&
                            x.b.imm >= 1 && x.b.imm <= kMaxStep) {
                            incAt = static_cast<int>(k);
                            step = x.b.imm;
                        }
                    }
                    if (incAt >= 0) iv = lcmp.a.reg;
                }
            }
            const bool uns = lcmp.uns;
            const bool inclusive = lcmp.op == Inst::Op::Cle;  // i <= N: the last i before the step is N, not N - 1
            const Operand bound = lcmp.b;
            // the checks
            std::vector<Check> checks;
            for (int b : body) {
                const Block& cb = f.blocks[static_cast<std::size_t>(b)];
                if (cb.code.size() < 2) continue;
                const Inst& br = cb.code.back();
                const Inst& cmp = cb.code[cb.code.size() - 2];
                if (br.op != Inst::Op::Br || br.a.kind != Operand::Kind::Reg || cmp.dst != br.a.reg ||
                    cmp.op != Inst::Op::Cge || !cmp.uns || cmp.fp || cmp.a.kind != Operand::Kind::Reg || !invariant(cmp.b))
                    continue;
                auto cold = g.id.find(br.label);
                if (cold == g.id.end() || in[static_cast<std::size_t>(cold->second)] ||
                    !coldCallBlock(f.blocks[static_cast<std::size_t>(cold->second)]))
                    continue;
                const int checkAt = static_cast<int>(cb.code.size()) - 2;
                // where i is read: before or after the increment (the increment is in the latch, at incAt)
                auto afterInc = [&](int at) { return b == latch && at > incAt ? 1 : 0; };
                Check c;
                c.block = b;
                c.len = cmp.b;
                const int idx = cmp.a.reg;
                std::uint64_t hiConst = 0;
                if (rangeIn(cb, checkAt, idx, defs, taken, hiConst, 0)) {
                    c.constHi = static_cast<std::int64_t>(hiConst);  // idx <= hiConst on every turn
                } else if (iv < 0) {
                    continue;
                } else if (idx == iv) {
                    c.base = Operand::number(0);
                    c.after = afterInc(checkAt);
                } else {
                    // idx = i + base (or base + i), set once in the loop, earlier in this block
                    if (taken[static_cast<std::size_t>(idx)] || defs[static_cast<std::size_t>(idx)] != 1) continue;
                    int at = -1;
                    for (int k = 0; k < checkAt; ++k)
                        if (cb.code[static_cast<std::size_t>(k)].dst == idx) at = k;
                    if (at < 0) continue;
                    const Inst& d = cb.code[static_cast<std::size_t>(at)];
                    if (d.op != Inst::Op::Add || d.fp || d.low32) continue;
                    const bool aIv = d.a.kind == Operand::Kind::Reg && d.a.reg == iv;
                    const bool bIv = d.b.kind == Operand::Kind::Reg && d.b.reg == iv;
                    if (aIv == bIv) continue;
                    c.base = aIv ? d.b : d.a;
                    if (!invariant(c.base)) continue;
                    // i must not change between the add and the check (it changes only at the increment)
                    if (b == latch && at < incAt && incAt < checkAt) continue;
                    c.after = afterInc(at);
                }
                checks.push_back(c);
            }
            if (checks.empty()) continue;

            // ---- the change: explicit jumps first, so blocks can be copied and placed anywhere
            const std::string hname = f.blocks[static_cast<std::size_t>(h)].name;
            done.insert(hname);
            explicitJumps(f);
            int next = regs;
            auto fresh = [&]() { return next++; };
            std::vector<Inst> guard;
            auto emit = [&](Inst::Op op, Operand a, Operand b, bool u) {
                Inst x;
                x.op = op;
                x.dst = fresh();
                x.a = a;
                x.b = b;
                x.uns = u;
                x.pos = lcmp.pos;
                guard.push_back(x);
                return x.dst;
            };
            bool counted = false;
            for (const Check& c : checks) counted = counted || c.constHi < 0;
            int ok = -1, last = -1, lastAfter = -1;
            if (counted) {
                const Operand i0 = Operand::vreg(iv);
                ok = emit(inclusive ? Inst::Op::Cle : Inst::Op::Clt, i0, bound, uns);
                if (!uns) ok = emit(Inst::Op::And, Operand::vreg(ok), Operand::vreg(emit(Inst::Op::Cge, i0, Operand::number(0), false)), false);
                last = inclusive ? emit(Inst::Op::Mov, bound, Operand::none(), false)          // N
                                 : emit(Inst::Op::Sub, bound, Operand::number(1), false);     // N - 1
                if (inclusive || step != 1) {
                    // i after its step is at most last + step: that must not pass the largest value (no wrap), so
                    // N <= max - step (+ 1 for i < N); then every i of the loop lies in [i0, last + step]
                    const std::uint64_t top = uns ? UINT64_MAX : static_cast<std::uint64_t>(INT64_MAX);
                    const std::uint64_t lim = top - static_cast<std::uint64_t>(step) + (inclusive ? 0 : 1);
                    const int room = emit(Inst::Op::Cle, bound, Operand::number(static_cast<std::int64_t>(lim)), uns);
                    ok = emit(Inst::Op::And, Operand::vreg(ok), Operand::vreg(room), false);
                    lastAfter = emit(Inst::Op::Add, Operand::vreg(last), Operand::number(step), false);
                }
            }
            for (const Check& c : checks) {
                if (c.constHi >= 0) {  // every index is at most constHi: one compare with the length
                    const int below = emit(Inst::Op::Clt, Operand::number(c.constHi), c.len, true);
                    ok = ok < 0 ? below : emit(Inst::Op::And, Operand::vreg(ok), Operand::vreg(below), false);
                    continue;
                }
                const Operand hi = c.after ? (lastAfter >= 0 ? Operand::vreg(lastAfter) : bound) : Operand::vreg(last);
                const int top = emit(Inst::Op::Add, c.base, hi, false);
                const int noWrap = emit(Inst::Op::Cge, Operand::vreg(top), c.base, true);
                const int below = emit(Inst::Op::Clt, Operand::vreg(top), c.len, true);
                ok = emit(Inst::Op::And, Operand::vreg(ok), Operand::vreg(noWrap), false);
                ok = emit(Inst::Op::And, Operand::vreg(ok), Operand::vreg(below), false);
            }
            // the copy: each body block renamed, its edges inside the body following the copy
            std::map<std::string, std::string> copyName;
            for (int b : body) copyName[f.blocks[static_cast<std::size_t>(b)].name] = f.blocks[static_cast<std::size_t>(b)].name + ".fast";
            // Registers that live inside one turn of the loop (mentioned only in the body, and not live where the loop
            // starts, so every read follows a write of the same turn) get new registers in the copy: each then has one
            // definition, so a compare stays fused with its branch and an address add folds into the access
            // (x64/select.cpp).
            std::map<int, int> local;
            Liveness live;
            if (computeLiveness(f, g, taken, live)) {
                std::vector<char> bad(static_cast<std::size_t>(regs), 0), seen(static_cast<std::size_t>(regs), 0);
                for (int b = 0; b < g.n; ++b)
                    for (const Inst& x : f.blocks[static_cast<std::size_t>(b)].code) {
                        auto mark = [&](int r) {
                            if (r < 0 || r >= regs) return;
                            seen[static_cast<std::size_t>(r)] = 1;
                            if (!in[static_cast<std::size_t>(b)]) bad[static_cast<std::size_t>(r)] = 1;
                        };
                        forUses(x, [&](const Operand& o) {
                            if (o.kind == Operand::Kind::Reg) mark(o.reg);
                        });
                        if (x.op == Inst::Op::Lea && x.a.kind == Operand::Kind::Reg) mark(x.a.reg);
                        forDefs(x, mark);
                    }
                for (int r = 0; r < regs; ++r)
                    if (seen[static_cast<std::size_t>(r)] && !bad[static_cast<std::size_t>(r)] &&
                        !taken[static_cast<std::size_t>(r)] && r >= f.params &&
                        !live.in[static_cast<std::size_t>(h)][static_cast<std::size_t>(r)])
                        local[r] = fresh();
                for (int r : f.fpParams) local.erase(r);
            }
            std::set<int> checkBlocks;
            for (const Check& c : checks) checkBlocks.insert(c.block);
            std::vector<Block> copies;
            for (int b : body) {
                Block cp = f.blocks[static_cast<std::size_t>(b)];
                cp.name = copyName[cp.name];
                for (Inst& x : cp.code)
                    forEachSuccessor(x, [&](std::string& l) {
                        auto it = copyName.find(l);
                        if (it != copyName.end()) l = it->second;
                    });
                for (Inst& x : cp.code) {
                    forUses(x, [&](Operand& o) {
                        if (o.kind != Operand::Kind::Reg) return;
                        auto it = local.find(o.reg);
                        if (it != local.end()) o.reg = it->second;
                    });
                    auto it = local.find(x.dst);
                    if (x.dst >= 0 && it != local.end()) x.dst = it->second;
                    if (x.op == Inst::Op::Call && x.b.kind == Operand::Kind::Reg) {
                        auto jt = local.find(x.b.reg);
                        if (jt != local.end()) x.b.reg = jt->second;
                    }
                }
                if (checkBlocks.count(b)) {  // the check's branch goes on; the compare is dead
                    Inst& br = cp.code.back();
                    br.op = Inst::Op::Jmp;
                    br.label = br.label2;
                    br.label2.clear();
                    br.a = Operand::none();
                }
                copies.push_back(std::move(cp));
            }
            Block gb;
            gb.name = hname + ".guard";
            gb.code = guard;
            Inst gbr;
            gbr.op = Inst::Op::Br;
            gbr.a = Operand::vreg(ok);
            gbr.label = copyName[hname];
            gbr.label2 = hname;
            gbr.pos = lcmp.pos;
            gb.code.push_back(gbr);
            // the preheader's way into the loop now goes to the guard
            Block& pb = f.blocks[static_cast<std::size_t>(pre)];
            for (Inst& x : pb.code)
                forEachSuccessor(x, [&](std::string& l) {
                    if (l == hname) l = gb.name;
                });
            // layout: guard, the copy (the guard falls into it), then the loop as written
            std::vector<Block> placed;
            placed.push_back(std::move(gb));
            for (Block& cp : copies) placed.push_back(std::move(cp));
            f.blocks.insert(f.blocks.begin() + h, std::make_move_iterator(placed.begin()), std::make_move_iterator(placed.end()));
            return true;
        }
    }
    return false;
}

}  // namespace

bool versionLoops(Function& f) {
    if (!understood(f)) return false;
    std::set<std::string> done;
    bool any = false;
    for (int round = 0; round < 16 && versionOne(f, done); ++round) any = true;
    return any;
}

}  // namespace opt
}  // namespace okaycodegen
