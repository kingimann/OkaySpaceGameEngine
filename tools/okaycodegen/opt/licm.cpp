// Loop-invariant code motion (Aho, Lam, Sethi, Ullman, "Compilers": natural loops from back edges, code motion).
//
// A loop is found from a back edge t -> h where h dominates t (dominators from cfg.cpp); its blocks are those that reach t
// without passing h. An instruction in it moves to the block before h (the preheader) when
//   - it only writes its register, and cannot fault (opt::pureOp: no Load, no Div or Mod but by a constant other than 0
//     and -1, no Call; of float code only + - * / and copies and sign flips, which never trap with exceptions masked),
//   - every register it reads is set nowhere in the loop, or only by an instruction that moves too,
//   - its register is set by this instruction alone in the loop, and is not live at the top of h (so no path reads
//     the register's old value, and no path can leave the loop without having run the instruction first, so running it
//     earlier changes nothing that is read),
//   - no register involved has its address taken.
// Because it cannot fault and writes only a register nobody reads before the loop has set it, running it once before the
// loop (even if the loop would run zero times) is not visible.
// A Load moves too, under the same register rules, when the function's memory is plain (Function::plainLoads), nothing
// in the loop writes memory (no Store, no GStore, no Call but one that never returns), and the load cannot fault where
// it did not before: it is in h ahead of any call (h runs whenever the loop is entered, and the moved load goes to the
// block in front of h), or a block outside the loop that dominates h already loads the same width from the same
// address register (one set at most once in the function). The second case is a loop test copied by loop rotation
// (cfg.cpp): the copy at the bottom of the loop reads what the test in front of the loop read.
#include "opt/opt.hpp"

#include <algorithm>
#include <set>

namespace okaycodegen {
namespace opt {
namespace {

std::size_t effectiveSize(const Block& b) {
    for (std::size_t i = 0; i < b.code.size(); ++i)
        if (terminatesBlock(b.code[i].op)) return i + 1;
    return b.code.size();
}

// Calls fn(block, index, instruction) for each instruction of the loop's blocks, up to each block's terminator, in
// block order; stops and returns false as soon as fn returns false.
template <class Fn>
bool forBodyInsts(const Function& f, const Cfg& g, const std::vector<char>& body, Fn&& fn) {
    for (int b = 0; b < g.n; ++b) {
        if (!body[static_cast<std::size_t>(b)]) continue;
        const Block& blk = f.blocks[static_cast<std::size_t>(b)];
        for (std::size_t k = 0; k < effectiveSize(blk); ++k)
            if (!fn(b, k, blk.code[k])) return false;
    }
    return true;
}

bool movable(const Inst& in) {
    if (in.dst < 0 || in.op == Inst::Op::Vec) return false;
    if (in.fp) {
        // Float arithmetic (the Faster-Than-Cpp plan, M4): IEEE 754 gives the same bits for the same operands under the
        // one rounding mode programs run with, and with exceptions masked (the default) no operation traps, a divide
        // by zero included; so computing it once in front of the loop is the same as computing it every turn
        // (`vy - 9.81 * dt` with dt unchanged).
        switch (in.op) {
        case Inst::Op::Mov: case Inst::Op::Add: case Inst::Op::Sub: case Inst::Op::Mul: case Inst::Op::Div:
        case Inst::Op::Xor:
            return true;
        default:
            return false;
        }
    }
    if (!pureOp(in)) return false;
    switch (in.op) {
    case Inst::Op::Local:     // each Local is its own frame slot: leave the slot where the code put it
    case Inst::Op::LeaFrame:
    case Inst::Op::Lea:
    case Inst::Op::Cvt:
    case Inst::Op::Sqrt:
    case Inst::Op::Select:  // left where opt/select.cpp made it (a choice in a loop is usually not invariant)
        return false;
    default:
        return true;
    }
}

// Loads that may run in front of the loop headed by h without faulting where they did not before (see the top).
struct SafeLoads {
    bool any = false;                          // the loop writes no memory and the memory is plain
    std::set<std::pair<int, int>> dominating;  // (address register, width) loaded before the loop
    std::size_t headerCalls = 0;               // loads in h before this index are safe
};

SafeLoads safeLoads(const Function& f, const Cfg& g, const std::vector<int>& idom, const std::vector<char>& body, int h,
                    const std::vector<int>& fnDefs) {
    SafeLoads s;
    if (!f.plainLoads) return s;
    const bool noWrites = forBodyInsts(f, g, body, [](int, std::size_t, const Inst& in) {
        if (in.op == Inst::Op::Store || in.op == Inst::Op::GStore) return false;
        if (in.op == Inst::Op::Vec && in.vop == Inst::VecOp::Store) return false;
        return !(in.op == Inst::Op::Call && !in.noReturn);
    });
    if (!noWrites) return s;
    s.any = true;
    const Block& hb = f.blocks[static_cast<std::size_t>(h)];
    s.headerCalls = effectiveSize(hb);
    for (std::size_t k = 0; k < effectiveSize(hb); ++k)
        if (hb.code[k].op == Inst::Op::Call) {
            s.headerCalls = k;
            break;
        }
    for (int d = idom[static_cast<std::size_t>(h)]; d >= 0; d = idom[static_cast<std::size_t>(d)]) {
        if (!body[static_cast<std::size_t>(d)]) {
            const Block& db = f.blocks[static_cast<std::size_t>(d)];
            for (std::size_t k = 0; k < effectiveSize(db); ++k) {
                const Inst& in = db.code[k];
                if (in.op == Inst::Op::Call && in.noReturn) break;
                if (in.op != Inst::Op::Load || in.a.kind != Operand::Kind::Reg) continue;
                const int r = in.a.reg;
                if (r >= 0 && r < static_cast<int>(fnDefs.size()) && fnDefs[static_cast<std::size_t>(r)] <= 1)
                    s.dominating.insert({r, in.extra});
            }
        }
        if (d == 0) break;
    }
    return s;
}

bool tryLoop(Function& f, const Cfg& g, const std::vector<char>& body, int h, const Liveness& live,
             const std::vector<char>& taken, const SafeLoads& safe) {
    if (h == 0) return false;  // the entry has no block before it to hold the moved code
    const int regs = live.regs;
    std::vector<int> defs(static_cast<std::size_t>(regs), 0);
    for (int b = 0; b < g.n; ++b) {
        if (!body[static_cast<std::size_t>(b)]) continue;
        const Block& blk = f.blocks[static_cast<std::size_t>(b)];
        for (std::size_t k = 0; k < effectiveSize(blk); ++k) forDefs(blk.code[k], [&](int d) { defs[static_cast<std::size_t>(d)] += 1; });
    }
    auto loadMoves = [&](const Inst& in, int b, std::size_t k) {
        if (!safe.any || in.op != Inst::Op::Load || in.dst < 0 || in.a.kind != Operand::Kind::Reg) return false;
        if (b == h && k < safe.headerCalls) return true;
        return safe.dominating.count({in.a.reg, in.extra}) > 0;
    };
    std::vector<char> moving(static_cast<std::size_t>(regs), 0);  // registers whose only definition has been chosen
    std::vector<std::pair<int, int>> chosen;
    std::set<std::pair<int, int>> have;
    bool grew = true;
    while (grew) {
        grew = false;
        forBodyInsts(f, g, body, [&](int b, std::size_t k, const Inst& in) {
            if (have.count({b, static_cast<int>(k)}) || !(movable(in) || loadMoves(in, b, k))) return true;
            const std::size_t d = static_cast<std::size_t>(in.dst);
            if (taken[d] || defs[d] != 1 || live.in[static_cast<std::size_t>(h)][d]) return true;
            bool ok = true;
            forUses(in, [&](const Operand& o) {
                if (o.kind != Operand::Kind::Reg) return;
                const std::size_t r = static_cast<std::size_t>(o.reg);
                if (taken[r] || (defs[r] != 0 && !moving[r])) ok = false;
            });
            if (!ok) return true;
            chosen.push_back({b, static_cast<int>(k)});
            have.insert({b, static_cast<int>(k)});
            moving[d] = 1;
            grew = true;
            return true;
        });
    }
    if (chosen.empty()) return false;

    // Where the moved code goes: the one outside block that only enters h, or a new block in front of h.
    std::vector<int> outside;
    for (int p : g.pred[static_cast<std::size_t>(h)])
        if (!body[static_cast<std::size_t>(p)]) outside.push_back(p);
    if (outside.empty()) return false;
    std::vector<Inst> moved;
    for (const auto& c : chosen) moved.push_back(f.blocks[static_cast<std::size_t>(c.first)].code[static_cast<std::size_t>(c.second)]);
    std::set<std::pair<int, int>> drop(chosen.begin(), chosen.end());
    int host = -1;
    if (outside.size() == 1) {
        int p = outside[0];
        const Block& pb = f.blocks[static_cast<std::size_t>(p)];
        bool single = g.succ[static_cast<std::size_t>(p)].size() == 1;
        bool endsInJmp = !pb.code.empty() && pb.code.back().op == Inst::Op::Jmp;
        bool noTerm = effectiveSize(pb) == pb.code.size() && (pb.code.empty() || !terminatesBlock(pb.code.back().op));
        if (single && (endsInJmp || noTerm)) host = p;
    }
    // Take the moved instructions out of the loop first (the block indexes change when a block is inserted).
    for (int b = 0; b < g.n; ++b) {
        if (!body[static_cast<std::size_t>(b)]) continue;
        Block& blk = f.blocks[static_cast<std::size_t>(b)];
        std::vector<Inst> kept;
        for (std::size_t k = 0; k < blk.code.size(); ++k)
            if (!drop.count({b, static_cast<int>(k)})) kept.push_back(std::move(blk.code[k]));
        blk.code = std::move(kept);
    }
    if (host >= 0) {
        Block& pb = f.blocks[static_cast<std::size_t>(host)];
        std::size_t at = pb.code.size();
        if (!pb.code.empty() && pb.code.back().op == Inst::Op::Jmp) at -= 1;
        pb.code.insert(pb.code.begin() + static_cast<std::ptrdiff_t>(at), moved.begin(), moved.end());
        return true;
    }
    const std::string header = f.blocks[static_cast<std::size_t>(h)].name;
    std::string name = header + ".pre";
    std::set<std::string> names;
    for (const Block& b : f.blocks) names.insert(b.name);
    while (names.count(name)) name += "'";
    for (int p : outside) {
        for (Inst& in : f.blocks[static_cast<std::size_t>(p)].code)
            forEachSuccessor(in, [&](std::string& l) {
                if (l == header) l = name;
            });
    }
    // A block of the loop that fell into h must keep going to h, now that a block sits between them.
    if (h > 0 && body[static_cast<std::size_t>(h - 1)]) {
        Block& prev = f.blocks[static_cast<std::size_t>(h - 1)];
        if (effectiveSize(prev) == prev.code.size() && (prev.code.empty() || !terminatesBlock(prev.code.back().op))) {
            Inst j;
            j.op = Inst::Op::Jmp;
            j.label = header;
            prev.code.push_back(j);
        }
    }
    Block pre;
    pre.name = name;
    pre.code = std::move(moved);
    f.blocks.insert(f.blocks.begin() + h, std::move(pre));
    return true;
}

}  // namespace

// The natural loop of each header (the blocks that reach a back edge's tail without passing the header), the loops
// that share a header merged.
std::map<int, std::vector<char>> naturalLoops(const Cfg& g, const std::vector<int>& idom) {
    std::map<int, std::vector<char>> loops;
    for (int t = 0; t < g.n; ++t) {
        if (idom[static_cast<std::size_t>(t)] < 0) continue;
        for (int h : g.succ[static_cast<std::size_t>(t)]) {
            if (!dominates(idom, h, t)) continue;
            std::vector<char>& body = loops[h];
            if (body.empty()) body.assign(static_cast<std::size_t>(g.n), 0);
            body[static_cast<std::size_t>(h)] = 1;
            std::vector<int> work;
            if (!body[static_cast<std::size_t>(t)]) {
                body[static_cast<std::size_t>(t)] = 1;
                work.push_back(t);
            }
            while (!work.empty()) {
                int x = work.back();
                work.pop_back();
                for (int p : g.pred[static_cast<std::size_t>(x)]) {
                    if (body[static_cast<std::size_t>(p)] || idom[static_cast<std::size_t>(p)] < 0) continue;
                    body[static_cast<std::size_t>(p)] = 1;
                    work.push_back(p);
                }
            }
        }
    }
    return loops;
}

std::size_t exitInsertPoint(const Block& hb) {
    std::size_t at = hb.code.size();
    if (!hb.code.empty() && (hb.code.back().op == Inst::Op::Jmp || hb.code.back().op == Inst::Op::Br)) at -= 1;
    // in front of the compare a branch reads, so the two stay together (x64/select.cpp fuses them)
    if (!hb.code.empty() && hb.code.back().op == Inst::Op::Br && at > 0 && hb.code.back().a.kind == Operand::Kind::Reg &&
        hb.code[at - 1].dst == hb.code.back().a.reg)
        at -= 1;
    return at;
}

void hoistInvariants(Function& f) {
    if (!understood(f)) return;
    for (int pass = 0; pass < 64; ++pass) {
        Cfg g = buildCfg(f);
        std::vector<int> idom = dominators(g);
        std::vector<char> taken = addressTaken(f);
        Liveness live;
        if (!computeLiveness(f, g, taken, live)) return;
        std::map<int, std::vector<char>> loops = naturalLoops(g, idom);
        std::vector<std::pair<int, int>> order;  // (size, header), the smallest loop first
        for (const auto& l : loops) {
            int size = 0;
            for (char c : l.second) size += c ? 1 : 0;
            order.push_back({size, l.first});
        }
        std::sort(order.begin(), order.end());
        std::vector<int> fnDefs(static_cast<std::size_t>(live.regs), 0);
        for (const Block& b : f.blocks)
            for (const Inst& in : b.code) forDefs(in, [&](int d) {
                    if (d >= 0 && d < live.regs) fnDefs[static_cast<std::size_t>(d)] += 1;
                });
        bool did = false;
        for (const auto& o : order) {
            SafeLoads safe = safeLoads(f, g, idom, loops[o.second], o.second, fnDefs);
            if (tryLoop(f, g, loops[o.second], o.second, live, taken, safe)) {
                did = true;
                break;  // the graph changed: look again
            }
        }
        if (!did) return;
    }
}

// Live-range splitting at innermost loops (the idea of splitting a live range at loop boundaries so the part inside
// the loop can have a register of its own: Cooper and Simpson, "Live Range Splitting in a Graph Coloring Register
// Allocator", 1998; Muchnick 16.3.11). The register allocator (ir/ir.cpp) spills a whole live range; a value set before
// the function's busiest stretch and read in a hot loop far below is then read from the stack every turn. Here a
// register read in an innermost loop (one with no loop inside and no call) and set nowhere in it is copied into a new
// register in the block in front of the loop, and the loop reads the copy: a short, dense range that the allocator keeps
// in a register while the long one may sit on the stack. At most kSplitPerLoop registers per loop, the most read first.
// Runs last (no pass after it would copy-propagate the copy away).
void copyInvariantsIntoLoops(Function& f) {
    constexpr int kSplitPerLoop = 8;
    if (!understood(f)) return;
    Cfg g = buildCfg(f);
    std::vector<int> idom = dominators(g);
    std::vector<char> taken = addressTaken(f);
    std::map<int, std::vector<char>> loops = naturalLoops(g, idom);
    int next = registerCount(f);
    const std::vector<char> vec = vectorRegs(f);
    std::vector<std::pair<int, std::vector<char>>> innermost;
    for (const auto& l : loops) {
        bool inner = true;
        for (const auto& other : loops)
            if (other.first != l.first && l.second[static_cast<std::size_t>(other.first)]) inner = false;
        if (inner) innermost.push_back(l);
    }
    std::map<int, std::map<std::int64_t, int>> hostConstants;  // the wide constants already made in each block in front
    for (const auto& l : innermost) {
        const int h = l.first;
        const std::vector<char>& body = l.second;
        // the block in front: the one outside predecessor of h, which goes only to h and has no other exit
        int host = -1;
        for (int p : g.pred[static_cast<std::size_t>(h)]) {
            if (body[static_cast<std::size_t>(p)]) continue;
            if (host >= 0) {
                host = -2;
                break;
            }
            host = p;
        }
        if (host < 0) continue;
        // a block in front that also goes elsewhere (a loop version's test, opt/version.cpp) gets the constants only
        const bool onlyConstants = g.succ[static_cast<std::size_t>(host)].size() != 1;
        Block& hb = f.blocks[static_cast<std::size_t>(host)];
        const std::size_t hostSize = effectiveSize(hb);
        if (hostSize != hb.code.size()) continue;  // dead code after a terminator: leave it alone
        if (!hb.code.empty() && hb.code.back().op != Inst::Op::Jmp && hb.code.back().op != Inst::Op::Br &&
            terminatesBlock(hb.code.back().op))
            continue;
        if (onlyConstants && (hb.code.empty() || hb.code.back().op != Inst::Op::Br)) continue;
        std::map<int, int> reads;
        std::set<int> setInLoop;
        bool calls = false;
        forBodyInsts(f, g, body, [&](int, std::size_t, const Inst& in) {
            if (in.op == Inst::Op::Call && !in.noReturn) calls = true;
            forDefs(in, [&](int d) { setInLoop.insert(d); });
            if (in.op == Inst::Op::Lea) return true;  // an address is not a read
            forUses(in, [&](const Operand& o) {
                if (o.kind == Operand::Kind::Reg && o.reg >= 0) reads[o.reg] += 1;
            });
            return true;
        });
        if (calls) continue;
        std::vector<std::pair<int, int>> pick;  // (-reads, register)
        for (const auto& r : reads)
            if (!setInLoop.count(r.first) && !taken[static_cast<std::size_t>(r.first)]) pick.push_back({-r.second, r.first});
        std::sort(pick.begin(), pick.end());
        if (pick.size() > static_cast<std::size_t>(kSplitPerLoop)) pick.resize(static_cast<std::size_t>(kSplitPerLoop));
        if (onlyConstants) pick.clear();
        // Constants that do not fit an instruction's 32-bit immediate (a hash's multiplier, FNV-1a's prime) are made once
        // in front of the loop, in a register, instead of with a 10-byte move on every turn (the Faster-Than-Cpp plan,
        // item S3). Integer operations only (a float constant is a memory operand already); at most kWidePerLoop.
        constexpr int kWidePerLoop = 4;
        auto wide = [](const Inst& in, const Operand& o) {
            if (o.kind != Operand::Kind::Imm || in.fp || o.imm == static_cast<std::int32_t>(o.imm)) return false;
            switch (in.op) {
            case Inst::Op::Add: case Inst::Op::Sub: case Inst::Op::Mul: case Inst::Op::And: case Inst::Op::Or:
            case Inst::Op::Xor: case Inst::Op::Ceq: case Inst::Op::Cne: case Inst::Op::Clt: case Inst::Op::Cle:
            case Inst::Op::Cgt: case Inst::Op::Cge:
                return !in.low32;
            default:
                return false;
            }
        };
        std::map<std::int64_t, int>& constReg = hostConstants[host];  // two loops behind one test share them
        std::vector<Inst> moves;
        int made = 0;
        forBodyInsts(f, g, body, [&](int, std::size_t, const Inst& in) {
            for (const Operand* o : {&in.a, &in.b})
                if (wide(in, *o) && !constReg.count(o->imm) && made < kWidePerLoop) {
                    ++made;
                    Inst mv;
                    mv.op = Inst::Op::Mov;
                    mv.dst = next;
                    mv.a = *o;
                    mv.extra = 8;
                    mv.pos = hb.code.empty() ? SrcPos{} : hb.code.back().pos;
                    constReg[o->imm] = next++;
                    moves.push_back(mv);
                }
            return true;
        });
        if (!constReg.empty())
            for (int b = 0; b < g.n; ++b) {
                if (!body[static_cast<std::size_t>(b)]) continue;
                Block& blk = f.blocks[static_cast<std::size_t>(b)];
                for (std::size_t k = 0; k < effectiveSize(blk); ++k) {
                    Inst& in = blk.code[k];
                    for (Operand* o : {&in.a, &in.b})
                        if (wide(in, *o) && constReg.count(o->imm)) *o = Operand::vreg(constReg[o->imm]);
                }
            }
        if (pick.empty() && moves.empty()) continue;
        std::map<int, int> copyOf;
        for (const auto& pr : pick) {
            Inst mv;
            mv.op = Inst::Op::Mov;
            mv.dst = next;
            mv.a = Operand::vreg(pr.second);
            mv.extra = 8;
            if (pr.second < static_cast<int>(vec.size()) && vec[static_cast<std::size_t>(pr.second)]) {
                mv.op = Inst::Op::Vec;  // a vector (design note 61): copied whole
                mv.vop = Inst::VecOp::Mov;
                mv.extra = 4;
            }
            mv.pos = hb.code.empty() ? SrcPos{} : hb.code.back().pos;
            copyOf[pr.second] = next++;
            moves.push_back(mv);
        }
        const std::size_t at = exitInsertPoint(hb);
        hb.code.insert(hb.code.begin() + static_cast<std::ptrdiff_t>(at), moves.begin(), moves.end());
        for (int b = 0; b < g.n; ++b) {
            if (!body[static_cast<std::size_t>(b)]) continue;
            for (Inst& in : f.blocks[static_cast<std::size_t>(b)].code) {
                if (in.op == Inst::Op::Lea) continue;
                forUses(in, [&](Operand& o) {
                    if (o.kind != Operand::Kind::Reg) return;
                    auto it = copyOf.find(o.reg);
                    if (it != copyOf.end()) o.reg = it->second;
                });
            }
        }
    }
}

}  // namespace opt
}  // namespace okaycodegen
