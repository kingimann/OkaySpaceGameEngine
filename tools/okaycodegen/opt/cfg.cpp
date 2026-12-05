// The control-flow graph and the clean-up of blocks and jumps. Dominators follow Cooper, Harvey and Kennedy, "A Simple,
// Fast Dominance Algorithm" (2001).
#include "opt/opt.hpp"

#include <algorithm>
#include <cstdint>
#include <map>

namespace okaycodegen {
namespace opt {

Cfg buildCfg(const Function& f) {
    Cfg g;
    g.n = static_cast<int>(f.blocks.size());
    g.succ.assign(static_cast<std::size_t>(g.n), {});
    g.pred.assign(static_cast<std::size_t>(g.n), {});
    for (int i = 0; i < g.n; ++i) g.id.emplace(f.blocks[static_cast<std::size_t>(i)].name, i);
    for (int i = 0; i < g.n; ++i) {
        bool term = false;
        auto edge = [&](const std::string& name) {
            auto it = g.id.find(name);
            if (it == g.id.end()) return;
            std::vector<int>& s = g.succ[static_cast<std::size_t>(i)];
            if (std::find(s.begin(), s.end(), it->second) != s.end()) return;
            s.push_back(it->second);
            g.pred[static_cast<std::size_t>(it->second)].push_back(i);
        };
        for (const Inst& in : f.blocks[static_cast<std::size_t>(i)].code) {
            if (terminatesBlock(in.op)) {
                forEachSuccessor(in, edge);
                term = true;
                break;
            }
        }
        if (!term && i + 1 < g.n) {
            std::vector<int>& s = g.succ[static_cast<std::size_t>(i)];
            s.push_back(i + 1);
            g.pred[static_cast<std::size_t>(i + 1)].push_back(i);
        }
    }
    return g;
}

std::vector<char> reachable(const Cfg& g) {
    std::vector<char> seen(static_cast<std::size_t>(g.n), 0);
    if (g.n == 0) return seen;
    std::vector<int> stack = {0};
    seen[0] = 1;
    while (!stack.empty()) {
        int b = stack.back();
        stack.pop_back();
        for (int s : g.succ[static_cast<std::size_t>(b)]) {
            if (seen[static_cast<std::size_t>(s)]) continue;
            seen[static_cast<std::size_t>(s)] = 1;
            stack.push_back(s);
        }
    }
    return seen;
}

std::vector<int> dominators(const Cfg& g) {
    std::vector<int> idom(static_cast<std::size_t>(g.n), -1);
    if (g.n == 0) return idom;
    // Postorder numbers by an iterative depth-first search from the entry.
    std::vector<int> po(static_cast<std::size_t>(g.n), -1);
    std::vector<int> order;  // blocks in postorder
    {
        std::vector<char> seen(static_cast<std::size_t>(g.n), 0);
        std::vector<std::pair<int, std::size_t>> stack;
        stack.push_back({0, 0});
        seen[0] = 1;
        while (!stack.empty()) {
            int b = stack.back().first;
            std::size_t& at = stack.back().second;
            const std::vector<int>& s = g.succ[static_cast<std::size_t>(b)];
            if (at < s.size()) {
                int next = s[at++];
                if (!seen[static_cast<std::size_t>(next)]) {
                    seen[static_cast<std::size_t>(next)] = 1;
                    stack.push_back({next, 0});
                }
            } else {
                po[static_cast<std::size_t>(b)] = static_cast<int>(order.size());
                order.push_back(b);
                stack.pop_back();
            }
        }
    }
    idom[0] = 0;
    auto intersect = [&](int a, int b) {
        while (a != b) {
            while (po[static_cast<std::size_t>(a)] < po[static_cast<std::size_t>(b)]) a = idom[static_cast<std::size_t>(a)];
            while (po[static_cast<std::size_t>(b)] < po[static_cast<std::size_t>(a)]) b = idom[static_cast<std::size_t>(b)];
        }
        return a;
    };
    bool changed = true;
    while (changed) {
        changed = false;
        for (int k = static_cast<int>(order.size()) - 1; k >= 0; --k) {  // reverse postorder
            int b = order[static_cast<std::size_t>(k)];
            if (b == 0) continue;
            int pick = -1;
            for (int p : g.pred[static_cast<std::size_t>(b)]) {
                if (idom[static_cast<std::size_t>(p)] < 0) continue;
                pick = pick < 0 ? p : intersect(p, pick);
            }
            if (pick >= 0 && idom[static_cast<std::size_t>(b)] != pick) {
                idom[static_cast<std::size_t>(b)] = pick;
                changed = true;
            }
        }
    }
    return idom;
}

bool dominates(const std::vector<int>& idom, int a, int b) {
    if (idom[static_cast<std::size_t>(b)] < 0 || idom[static_cast<std::size_t>(a)] < 0) return false;
    for (;;) {
        if (a == b) return true;
        if (b == 0) return false;
        b = idom[static_cast<std::size_t>(b)];
    }
}

namespace {

int firstTerminator(const Block& b) {
    for (std::size_t i = 0; i < b.code.size(); ++i)
        if (terminatesBlock(b.code[i].op)) return static_cast<int>(i);
    return -1;
}

// Instructions after a block's first jump, branch or return can never run; nor can those after a call that does not
// return (a return without a value ends such a block, as a terminator is needed).
void dropDeadTail(Function& f) {
    for (Block& b : f.blocks) {
        for (std::size_t i = 0; i < b.code.size(); ++i) {
            if (terminatesBlock(b.code[i].op)) break;
            if (b.code[i].op != Inst::Op::Call || !b.code[i].noReturn) continue;
            if (i + 2 == b.code.size() && b.code[i + 1].op == Inst::Op::Ret) break;
            b.code.resize(i + 1);
            Inst r;
            r.op = Inst::Op::Ret;
            r.pos = b.code[i].pos;
            b.code.push_back(r);
            break;
        }
        int t = firstTerminator(b);
        if (t >= 0 && static_cast<std::size_t>(t) + 1 < b.code.size()) b.code.resize(static_cast<std::size_t>(t) + 1);
    }
}

}  // namespace

void foldSwitch(Inst& in) {
    std::string to;
    if (in.a.kind == Operand::Kind::Imm) {
        const auto i = static_cast<std::uint64_t>(in.a.imm);
        to = i < in.labels.size() ? in.labels[static_cast<std::size_t>(i)] : in.label;
    } else {
        for (const std::string& l : in.labels)
            if (l != in.label) return;
        to = in.label;
    }
    in.op = Inst::Op::Jmp;
    in.label = to;
    in.labels.clear();
    in.a = Operand::none();
}

namespace {

// A branch on a constant, or with the same block on both sides, is a jump.
void foldBranches(Function& f) {
    for (Block& b : f.blocks) {
        if (b.code.empty()) continue;
        Inst& in = b.code.back();
        if (in.op == Inst::Op::Switch) foldSwitch(in);
        if (in.op != Inst::Op::Br) continue;
        bool same = in.label == in.label2;
        if (!same && in.a.kind != Operand::Kind::Imm) continue;
        std::string to = same ? in.label : (in.a.imm != 0 ? in.label : in.label2);
        in.op = Inst::Op::Jmp;
        in.label = to;
        in.label2.clear();
        in.a = Operand::none();
        in.b = Operand::none();
    }
}

// A jump to a block that holds nothing but a jump (or nothing at all) goes straight to where that one goes.
void threadJumps(Function& f) {
    std::map<std::string, std::string> via;
    for (std::size_t i = 0; i < f.blocks.size(); ++i) {
        const Block& b = f.blocks[i];
        if (b.code.size() == 1 && b.code[0].op == Inst::Op::Jmp && b.code[0].label != b.name) via[b.name] = b.code[0].label;
        // an empty block falls into the next one: it is a jump to it
        if (b.code.empty() && i + 1 < f.blocks.size()) via[b.name] = f.blocks[i + 1].name;
    }
    if (via.empty()) return;
    auto resolve = [&](std::string name) {
        for (std::size_t hops = 0; hops <= via.size(); ++hops) {
            auto it = via.find(name);
            if (it == via.end()) return name;
            name = it->second;
        }
        return name;  // a cycle of empty jumps: leave it
    };
    for (Block& b : f.blocks) {
        for (Inst& in : b.code) forEachSuccessor(in, [&](std::string& l) { l = resolve(l); });
    }
}

// A branch on "c xor 1", c a compare's 0 or 1 (from earlier in the same block, not changed in between) and the xor read
// by nothing else, is a branch on c to the other side: the xor is then dead, and the compare can set the flags for the
// branch. OkayScript's `!` and C's `!` give this shape.
void branchOnNot(Function& f) {
    const int n = registerCount(f);
    std::vector<int> uses(static_cast<std::size_t>(n), 0);
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code)
            forUses(in, [&](const Operand& o) {
                if (o.kind == Operand::Kind::Reg && o.reg >= 0 && o.reg < n) ++uses[static_cast<std::size_t>(o.reg)];
            });
    auto isCompare = [](Inst::Op op) {
        return op == Inst::Op::Ceq || op == Inst::Op::Cne || op == Inst::Op::Clt || op == Inst::Op::Cle ||
               op == Inst::Op::Cgt || op == Inst::Op::Cge;
    };
    for (Block& b : f.blocks) {
        if (b.code.size() < 3 || b.code.back().op != Inst::Op::Br) continue;
        Inst& br = b.code.back();
        if (br.a.kind != Operand::Kind::Reg || br.a.reg < 0 || br.a.reg >= n || uses[static_cast<std::size_t>(br.a.reg)] != 1)
            continue;
        // the xor that sets the branch's register, the last write of it in the block
        int x = -1;
        for (int k = static_cast<int>(b.code.size()) - 2; k >= 0; --k) {
            bool writes = false;
            forDefs(b.code[static_cast<std::size_t>(k)], [&](int r) { writes = writes || r == br.a.reg; });
            if (writes) {
                x = k;
                break;
            }
        }
        if (x < 1) continue;
        const Inst& xi = b.code[static_cast<std::size_t>(x)];
        if (xi.op != Inst::Op::Xor || xi.fp || xi.dst != br.a.reg || xi.a.kind != Operand::Kind::Reg ||
            xi.b.kind != Operand::Kind::Imm || xi.b.imm != 1)
            continue;
        const int c = xi.a.reg;
        // c set by a compare earlier in the block and not written again up to the branch
        int def = -1;
        bool rewritten = false;
        for (int k = 0; k < static_cast<int>(b.code.size()) - 1; ++k) {
            bool writes = false;
            forDefs(b.code[static_cast<std::size_t>(k)], [&](int r) { writes = writes || r == c; });
            if (!writes) continue;
            if (k < x) {
                def = k;
            } else {
                rewritten = true;
            }
        }
        if (def < 0 || rewritten || !isCompare(b.code[static_cast<std::size_t>(def)].op)) continue;
        br.a = Operand::vreg(c);
        std::swap(br.label, br.label2);
    }
}

// A jump (or a fall) into a block that is nothing but one terminator `lone` accepts takes a copy of that terminator.
template <class Lone>
void copyLoneIntoJumps(Function& f, Lone lone) {
    std::map<std::string, const Inst*> only;
    for (const Block& b : f.blocks)
        if (b.code.size() == 1 && lone(b)) only[b.name] = &b.code[0];
    if (only.empty()) return;
    std::vector<std::pair<std::size_t, Inst>> add;  // (block, the copy to put at its end)
    for (std::size_t i = 0; i < f.blocks.size(); ++i) {
        Block& b = f.blocks[i];
        if (only.count(b.name)) continue;
        if (!b.code.empty() && b.code.back().op == Inst::Op::Jmp) {
            auto it = only.find(b.code.back().label);
            if (it == only.end()) continue;
            Inst copy = *it->second;
            copy.pos = b.code.back().pos;
            b.code.back() = copy;
        } else if (firstTerminator(b) < 0 && i + 1 < f.blocks.size()) {
            auto it = only.find(f.blocks[i + 1].name);
            if (it == only.end()) continue;
            Inst copy = *it->second;
            if (!b.code.empty()) copy.pos = b.code.back().pos;
            add.emplace_back(i, copy);
        }
    }
    for (auto& p : add) f.blocks[p.first].code.push_back(p.second);
}

// A jump (or a fall) into a block that is nothing but a branch takes a copy of that branch: on the way from a block
// that has just set the branch's register to a constant the branch is decided there (the constant propagation folds
// it), and a register copied from a compare becomes a compare and branch. This is what `a && b` and `a || b` used as
// a condition need (their 0 or 1 is set on each path and tested once after the join).
void copyBranchIntoJumps(Function& f) {
    copyLoneIntoJumps(f, [](const Block& b) {
        return b.code[0].op == Inst::Op::Br && b.code[0].label != b.name && b.code[0].label2 != b.name;
    });
}

// A jump (or a fall) into a block that is nothing but a return takes a copy of that return. An `if` value
// (`return if (c) a else b`) and every other join that only returns its result write the result into one register on
// each side and meet at a lone `ret`: with the return copied up, each side returns its own value (returnCopiedValue
// and copy propagation then drop the copy), the join block is no longer reached, and the function is the same as the
// one written with a return on each side (the inliner's size limits see the same count). A return copied is one
// instruction for one jump, so no path gets longer.
void copyReturnIntoJumps(Function& f) {
    copyLoneIntoJumps(f, [](const Block& b) { return b.code[0].op == Inst::Op::Ret; });
}

// `mov v, X` (all 8 bytes) then `ret v` is `ret X`, as a `return X` is lowered (see copyReturnIntoJumps): the constant
// propagation leaves float constants alone, so `return if (c) -INF else NAN` would otherwise keep copies the statement
// form does not have. A plain copy moves the bits, so a float return may take it (the inliner copies float results
// the same way).
void returnCopiedValue(Function& f) {
    for (Block& b : f.blocks) {
        if (b.code.size() < 2 || b.code.back().op != Inst::Op::Ret || b.code.back().a.kind != Operand::Kind::Reg) continue;
        Inst& r = b.code.back();
        const Inst& mv = b.code[b.code.size() - 2];
        if (mv.op == Inst::Op::Mov && mv.dst == r.a.reg && mv.extra >= 8 && (!mv.fp || r.fp) &&
            mv.a.kind != Operand::Kind::None)
            r.a = mv.a;  // the copy itself is left to eliminateDead (another block may still read its register)
    }
}

void removeUnreachable(Function& f) {
    Cfg g = buildCfg(f);
    std::vector<char> live = reachable(g);
    std::vector<Block> kept;
    kept.reserve(f.blocks.size());
    for (std::size_t i = 0; i < f.blocks.size(); ++i)
        if (live[i]) kept.push_back(std::move(f.blocks[i]));
    f.blocks = std::move(kept);
}

// A block that ends in a jump (or falls) into a block nothing else reaches takes that block's code.
void mergeBlocks(Function& f) {
    Cfg g = buildCfg(f);
    const int n = g.n;
    std::vector<int> rep(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) rep[static_cast<std::size_t>(i)] = i;
    auto find = [&](int x) {
        while (rep[static_cast<std::size_t>(x)] != x) x = rep[static_cast<std::size_t>(x)];
        return x;
    };
    std::vector<char> gone(static_cast<std::size_t>(n), 0);
    bool any = false;
    for (int i = 0; i < n; ++i) {
        if (gone[static_cast<std::size_t>(i)]) continue;
        for (;;) {
            Block& b = f.blocks[static_cast<std::size_t>(i)];
            int next = i + 1;  // the block after this one in the layout, skipping those already joined into others
            while (next < n && gone[static_cast<std::size_t>(next)]) ++next;
            int c = -1;
            bool viaJmp = false;
            if (!b.code.empty() && b.code.back().op == Inst::Op::Jmp) {
                auto it = g.id.find(b.code.back().label);
                if (it != g.id.end()) c = it->second;
                viaJmp = true;
            } else if (firstTerminator(b) < 0 && next < n) {
                c = next;
            }
            if (c <= 0 || c == i || gone[static_cast<std::size_t>(c)]) break;
            if (g.pred[static_cast<std::size_t>(c)].size() != 1 || find(g.pred[static_cast<std::size_t>(c)][0]) != i) break;
            Block& cb = f.blocks[static_cast<std::size_t>(c)];
            // C's own end must not rely on what follows it in the layout, unless it is the block right after this one.
            if (firstTerminator(cb) < 0 && c != next) break;
            if (viaJmp) b.code.pop_back();
            for (Inst& in : cb.code) b.code.push_back(std::move(in));
            cb.code.clear();
            gone[static_cast<std::size_t>(c)] = 1;
            rep[static_cast<std::size_t>(c)] = i;
            any = true;
        }
    }
    if (!any) return;
    std::vector<Block> kept;
    for (int i = 0; i < n; ++i)
        if (!gone[static_cast<std::size_t>(i)]) kept.push_back(std::move(f.blocks[static_cast<std::size_t>(i)]));
    f.blocks = std::move(kept);
}

}  // namespace

// A jump to the next block in the layout is not needed (opt.hpp; also used by opt/profile.cpp).
void dropJumpToNext(Function& f) {
    for (std::size_t i = 0; i + 1 < f.blocks.size(); ++i) {
        Block& b = f.blocks[i];
        if (!b.code.empty() && b.code.back().op == Inst::Op::Jmp && b.code.back().label == f.blocks[i + 1].name)
            b.code.pop_back();
    }
}

void rotateLoops(Function& f) {
    if (!understood(f)) return;
    Cfg g = buildCfg(f);
    std::vector<int> idom = dominators(g);
    int next = registerCount(f);
    // uses of each register in the whole function
    std::vector<int> uses(static_cast<std::size_t>(next), 0);
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code)
            forUses(in, [&](const Operand& o) {
                if (o.kind == Operand::Kind::Reg && o.reg >= 0 && o.reg < next) ++uses[static_cast<std::size_t>(o.reg)];
            });
    for (int p = 0; p < g.n; ++p) {
        Block& pb = f.blocks[static_cast<std::size_t>(p)];
        if (pb.code.empty() || pb.code.back().op != Inst::Op::Jmp) continue;
        auto it = g.id.find(pb.code.back().label);
        if (it == g.id.end()) continue;
        const int h = it->second;
        if (h == p || idom[static_cast<std::size_t>(p)] < 0 || !dominates(idom, h, p)) continue;  // not a back edge
        const Block& hb = f.blocks[static_cast<std::size_t>(h)];
        if (hb.code.empty() || hb.code.back().op != Inst::Op::Br || hb.code.size() > 4) continue;
        // pure instructions and loads: a load in the copy runs when the test's load would have run next
        bool small = true;
        for (std::size_t k = 0; k + 1 < hb.code.size(); ++k)
            small = small && (pureOp(hb.code[k]) || hb.code[k].op == Inst::Op::Load) && !hb.code[k].fp &&
                    hb.code[k].op != Inst::Op::Local;
        if (!small) continue;
        // registers set in the test and read only there get a register of their own in the copy (a compare stays
        // fused with its branch: x64/select.cpp fuses a compare read once)
        std::map<int, int> rename;
        for (std::size_t k = 0; k + 1 < hb.code.size(); ++k) {
            const int d = hb.code[k].dst;
            if (d < 0 || d >= static_cast<int>(uses.size())) continue;
            int inside = 0;
            for (const Inst& in : hb.code)
                forUses(in, [&](const Operand& o) {
                    if (o.kind == Operand::Kind::Reg && o.reg == d) ++inside;
                });
            if (inside == uses[static_cast<std::size_t>(d)]) rename[d] = next++;
        }
        std::vector<Inst> copy = hb.code;
        for (Inst& in : copy) {
            forUses(in, [&](Operand& o) {
                if (o.kind != Operand::Kind::Reg) return;
                auto r = rename.find(o.reg);
                if (r != rename.end()) o.reg = r->second;
            });
            if (in.dst >= 0 && rename.count(in.dst)) in.dst = rename[in.dst];
            in.pos = pb.code.back().pos;
        }
        pb.code.pop_back();
        for (Inst& in : copy) pb.code.push_back(std::move(in));
    }
}

void placeColdBlocks(Function& f) {
    if (!understood(f) || f.blocks.size() < 3) return;
    std::vector<Block> hot, cold;
    for (std::size_t i = 0; i < f.blocks.size(); ++i) {
        Block& b = f.blocks[i];
        bool isCold = i > 0 && firstTerminator(b) >= 0;  // it does not fall into the next block
        if (isCold) {
            isCold = false;
            for (const Inst& in : b.code) isCold = isCold || (in.op == Inst::Op::Call && in.noReturn);
        }
        // the block before must not fall into it (dropJumpToNext may have left a fall-through)
        if (isCold && hot.empty()) isCold = false;
        if (isCold && firstTerminator(hot.back()) < 0) isCold = false;
        (isCold ? cold : hot).push_back(std::move(b));
    }
    if (cold.empty()) {
        f.blocks = std::move(hot);
        return;
    }
    for (Block& b : cold) hot.push_back(std::move(b));
    f.blocks = std::move(hot);
}

void simplifyCfg(Function& f) {
    if (!understood(f)) return;
    for (int round = 0; round < 6; ++round) {
        std::size_t blocks = f.blocks.size();
        std::size_t insts = 0;
        for (const Block& b : f.blocks) insts += b.code.size();
        dropDeadTail(f);
        foldBranches(f);
        branchOnNot(f);
        threadJumps(f);
        copyBranchIntoJumps(f);
        copyReturnIntoJumps(f);
        returnCopiedValue(f);
        removeUnreachable(f);
        foldBranches(f);
        mergeBlocks(f);
        std::size_t insts2 = 0;
        for (const Block& b : f.blocks) insts2 += b.code.size();
        if (f.blocks.size() == blocks && insts2 == insts) break;
    }
    dropJumpToNext(f);
}

}  // namespace opt
}  // namespace okaycodegen
