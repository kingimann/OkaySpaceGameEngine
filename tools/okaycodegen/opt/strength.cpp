// Strength reduction of addresses in innermost loops (the Faster-Than-Cpp plan, item M3).
//
// The address of a list item in a loop is often base + ((x + i) << s): base (the list's items), x (a row's start, such
// as k * n) and s (the item's size as a shift) do not change in the loop; i does. Computed as written that is an add, a
// shift and an add per access. Since shifting and adding are exact in wrapping 64-bit arithmetic,
//     base + ((x + i) << s)  ==  (base + (x << s)) + (i << s),
// so p = base + (x << s) is made once in front of the loop and each access is p + (i << s), which x86-64 and AArch64
// fold into the load or store itself ([p + i*8]). Without the shift (bytes) it is (base + x) + i. Written from the
// strength reduction and reassociation of loop-invariant terms in Aho, Lam, Sethi and Ullman, "Compilers" (2nd ed.,
// 9.8 and 9.1.7) and Cocke and Kennedy, "An Algorithm for Reduction of Operator Strength" (CACM 1977), in our own
// structure: only this one shape, only where the intermediate values have no other reader.
//
// Conditions, for t1 = x + i, t2 = t1 << s, t3 = base + t2 in the loop (in any operand order of the adds):
//   - t1 and t2 are each set once and read once in the loop (t1 by the shift, t2 by the add), and neither is live at
//     the top of the loop or where it leaves (liveness): nothing else sees them, so changing them changes nothing else;
//   - base and x are registers set nowhere in the loop (or x a constant), with no address taken;
//   - integer, 64-bit (no low32) operations; s a constant from 0 to 63;
//   - the loop has one block in front of it from outside (it may also branch elsewhere: a loop version's test, where p
//     is made on both ways, which is harmless: it is pure).
// Then t1 becomes i << s in place, in a new register (it reads i where it did), the shift is removed, t3 = p + t1.
// Without a shift (t3 = base + t1, t1 = x + i) t1 becomes a copy of i in place and t3 = p + t1.
#include "opt/opt.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <tuple>

namespace okaycodegen {
namespace opt {
namespace {

bool plainAdd(const Inst& in) { return in.op == Inst::Op::Add && !in.fp && !in.low32 && in.dst >= 0; }

// One rewrite: where t1, the shift (or -1 without one) and t3 are, and what goes in front of the loop.
struct Site {
    int b1 = -1, b2 = -1, b3 = -1;
    std::size_t k1 = 0, k2 = 0, k3 = 0;
    Operand base, x, i;
    int shift = 0;
};

}  // namespace

bool reduceAddresses(Function& f) {
    if (!understood(f)) return false;
    Cfg g = buildCfg(f);
    std::vector<int> idom = dominators(g);
    std::vector<char> taken = addressTaken(f);
    int next = registerCount(f);
    taken.resize(static_cast<std::size_t>(next), 0);
    Liveness live;
    if (!computeLiveness(f, g, taken, live)) return false;
    std::map<int, std::vector<char>> loops = naturalLoops(g, idom);
    for (const auto& l : loops) {
        const std::vector<char>& body = l.second;
        bool inner = true;
        for (const auto& other : loops)
            if (other.first != l.first && body[static_cast<std::size_t>(other.first)]) inner = false;
        if (!inner) continue;
        int host = -1;
        for (int p : g.pred[static_cast<std::size_t>(l.first)]) {
            if (body[static_cast<std::size_t>(p)]) continue;
            host = host == -1 ? p : -2;
        }
        if (host < 0) continue;
        Block& hb = f.blocks[static_cast<std::size_t>(host)];
        if (hb.code.empty()) continue;
        const Inst::Op last = hb.code.back().op;
        if (last != Inst::Op::Jmp && last != Inst::Op::Br) continue;
        // where each register is set in the loop (block, index), for the ones set once in the function
        std::set<int> setInLoop;
        std::map<int, std::pair<int, std::size_t>> defAt;
        std::map<int, int> defs, uses;  // in the loop
        std::vector<int> exits;          // blocks outside the loop that it goes to
        for (int b = 0; b < g.n; ++b) {
            if (!body[static_cast<std::size_t>(b)]) continue;
            const Block& blk = f.blocks[static_cast<std::size_t>(b)];
            for (std::size_t k = 0; k < blk.code.size(); ++k) {
                forDefs(blk.code[k], [&](int d) {
                    setInLoop.insert(d);
                    defAt[d] = {b, k};
                    defs[d] += 1;
                });
                forUses(blk.code[k], [&](const Operand& o) {
                    if (o.kind == Operand::Kind::Reg) uses[o.reg] += 1;
                });
            }
            for (int sc : g.succ[static_cast<std::size_t>(b)])
                if (!body[static_cast<std::size_t>(sc)]) exits.push_back(sc);
        }
        auto invariant = [&](const Operand& o) {
            if (o.kind == Operand::Kind::Imm) return o.imm == static_cast<std::int32_t>(o.imm);
            return o.kind == Operand::Kind::Reg && o.reg >= 0 && !setInLoop.count(o.reg) &&
                   !taken[static_cast<std::size_t>(o.reg)];
        };
        // set once and read once in the loop, and its value neither carried to the next turn nor read after the loop:
        // nothing but that one reader sees it
        auto once = [&](int r) {
            if (r < 0 || r >= live.regs || taken[static_cast<std::size_t>(r)] || defs[r] != 1 || uses[r] != 1) return false;
            if (live.in[static_cast<std::size_t>(l.first)][static_cast<std::size_t>(r)]) return false;
            for (int e : exits)
                if (live.in[static_cast<std::size_t>(e)][static_cast<std::size_t>(r)]) return false;
            return true;
        };
        auto inst = [&](std::pair<int, std::size_t> at) -> Inst& {
            return f.blocks[static_cast<std::size_t>(at.first)].code[at.second];
        };
        std::vector<Site> sites;
        for (int b = 0; b < g.n; ++b) {
            if (!body[static_cast<std::size_t>(b)]) continue;
            const Block& blk = f.blocks[static_cast<std::size_t>(b)];
            for (std::size_t k = 0; k < blk.code.size(); ++k) {
                const Inst& t3 = blk.code[k];
                if (!plainAdd(t3)) continue;
                for (int side = 0; side < 2; ++side) {
                    const Operand base = side ? t3.b : t3.a, other = side ? t3.a : t3.b;
                    if (base.kind != Operand::Kind::Reg || !invariant(base) || other.kind != Operand::Kind::Reg ||
                        !once(other.reg))
                        continue;
                    Site s;
                    s.b3 = b;
                    s.k3 = k;
                    s.base = base;
                    std::pair<int, std::size_t> at = defAt[other.reg];
                    const Inst& d = inst(at);
                    int t1 = other.reg;
                    if (d.op == Inst::Op::Shl && !d.fp && !d.low32 && d.b.kind == Operand::Kind::Imm && d.b.imm >= 0 &&
                        d.b.imm < 64 && d.a.kind == Operand::Kind::Reg && once(d.a.reg)) {
                        s.shift = static_cast<int>(d.b.imm);
                        s.b2 = at.first;
                        s.k2 = at.second;
                        t1 = d.a.reg;
                        at = defAt[t1];
                    } else if (!plainAdd(d)) {
                        continue;
                    }
                    const Inst& a1 = inst(at);
                    if (!plainAdd(a1)) continue;
                    // x + i: x invariant, i anything else
                    for (int xs = 0; xs < 2; ++xs) {
                        const Operand x = xs ? a1.b : a1.a, i = xs ? a1.a : a1.b;
                        if (!invariant(x) || invariant(i) || i.kind != Operand::Kind::Reg) continue;
                        if (x.kind == Operand::Kind::Imm && s.shift > 0 &&
                            (x.imm << s.shift) != static_cast<std::int32_t>(x.imm << s.shift))
                            continue;
                        s.b1 = at.first;
                        s.k1 = at.second;
                        s.x = x;
                        s.i = i;
                        break;
                    }
                    if (s.b1 < 0) continue;
                    sites.push_back(s);
                    break;
                }
            }
        }
        if (sites.empty()) continue;
        // p = base + (x << s), one per (base, x, s), made in front of the loop
        std::map<std::tuple<int, int, std::int64_t, int>, int> made;
        std::vector<Inst> front;
        std::vector<std::pair<int, std::size_t>> erase;
        const SrcPos pos = hb.code.back().pos;
        for (const Site& s : sites) {
            const auto key = std::make_tuple(s.base.reg, s.x.kind == Operand::Kind::Reg ? s.x.reg : -1,
                                             s.x.kind == Operand::Kind::Imm ? s.x.imm : 0, s.shift);
            int p;
            auto it = made.find(key);
            if (it != made.end()) {
                p = it->second;
            } else {
                Operand off = s.x;
                if (s.shift > 0 && s.x.kind == Operand::Kind::Imm) {
                    off = Operand::number(s.x.imm << s.shift);
                } else if (s.shift > 0) {
                    Inst sh;
                    sh.op = Inst::Op::Shl;
                    sh.dst = next++;
                    sh.a = s.x;
                    sh.b = Operand::number(s.shift);
                    sh.pos = pos;
                    front.push_back(sh);
                    off = Operand::vreg(sh.dst);
                }
                Inst add;
                add.op = Inst::Op::Add;
                add.dst = next++;
                add.a = s.base;
                add.b = off;
                add.pos = pos;
                front.push_back(add);
                p = add.dst;
                made[key] = p;
            }
            Inst& a1 = inst({s.b1, s.k1});
            // a register of its own (t1 may be a name used elsewhere in the function too: a loop version's copy, inlined
            // code), set once in the function, so selection can fold the shift into the address
            const int t1 = next++;
            a1.dst = t1;
            if (s.b2 >= 0) {
                a1.op = Inst::Op::Shl;
                a1.a = s.i;
                a1.b = Operand::number(s.shift);
                erase.push_back({s.b2, s.k2});
            } else {
                a1.op = Inst::Op::Mov;
                a1.a = s.i;
                a1.b = Operand::none();
            }
            Inst& t3 = inst({s.b3, s.k3});
            t3.a = Operand::vreg(p);
            t3.b = Operand::vreg(t1);
        }
        std::sort(erase.begin(), erase.end());
        for (auto e = erase.rbegin(); e != erase.rend(); ++e) {
            std::vector<Inst>& code = f.blocks[static_cast<std::size_t>(e->first)].code;
            code.erase(code.begin() + static_cast<std::ptrdiff_t>(e->second));
        }
        const std::size_t at = exitInsertPoint(hb);
        hb.code.insert(hb.code.begin() + static_cast<std::ptrdiff_t>(at), front.begin(), front.end());
        return true;  // block indexes of other loops may have moved: one loop per call, run() calls it again
    }
    return false;
}

}  // namespace opt
}  // namespace okaycodegen
