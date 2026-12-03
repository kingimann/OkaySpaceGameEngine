// Loop-invariant code motion (Aho, Lam, Sethi, Ullman, "Compilers": natural loops from back edges, code motion).
//
// A loop is found from a back edge t -> h where h dominates t (dominators from cfg.cpp); its blocks are those that reach t
// without passing h. An instruction in it moves to the block before h (the preheader) when
//   - it only writes its register, and cannot fault (opt::pureOp: no Load, no Div or Mod, no Call; no float code),
//   - every register it reads is set nowhere in the loop, or only by an instruction that moves too,
//   - its register is set by this instruction alone in the loop, and is not live at the top of h (so no path reads
//     the register's old value, and no path can leave the loop without having run the instruction first, so running it
//     earlier changes nothing that is read),
//   - no register involved has its address taken.
// Because it cannot fault and writes only a register nobody reads before the loop has set it, running it once before the
// loop (even if the loop would run zero times) is not visible.
#include "opt/opt.hpp"

#include <algorithm>
#include <set>

namespace okaycodegen {
namespace opt {
namespace {

std::size_t effectiveSize(const Block& b) {
    for (std::size_t i = 0; i < b.code.size(); ++i)
        if (isTerminator(b.code[i].op)) return i + 1;
    return b.code.size();
}

bool movable(const Inst& in) {
    if (in.fp || !pureOp(in) || in.dst < 0) return false;
    switch (in.op) {
    case Inst::Op::Local:     // each Local is its own frame slot: leave the slot where the code put it
    case Inst::Op::LeaFrame:
    case Inst::Op::Lea:
    case Inst::Op::Cvt:
    case Inst::Op::Sqrt:
        return false;
    default:
        return true;
    }
}

bool tryLoop(Function& f, const Cfg& g, const std::vector<char>& body, int h, const Liveness& live,
             const std::vector<char>& taken) {
    if (h == 0) return false;  // the entry has no block before it to hold the moved code
    const int regs = live.regs;
    std::vector<int> defs(static_cast<std::size_t>(regs), 0);
    for (int b = 0; b < g.n; ++b) {
        if (!body[static_cast<std::size_t>(b)]) continue;
        const Block& blk = f.blocks[static_cast<std::size_t>(b)];
        for (std::size_t k = 0; k < effectiveSize(blk); ++k) forDefs(blk.code[k], [&](int d) { defs[static_cast<std::size_t>(d)] += 1; });
    }
    std::vector<char> moving(static_cast<std::size_t>(regs), 0);  // registers whose only definition has been chosen
    std::vector<std::pair<int, int>> chosen;
    std::set<std::pair<int, int>> have;
    bool grew = true;
    while (grew) {
        grew = false;
        for (int b = 0; b < g.n; ++b) {
            if (!body[static_cast<std::size_t>(b)]) continue;
            const Block& blk = f.blocks[static_cast<std::size_t>(b)];
            for (std::size_t k = 0; k < effectiveSize(blk); ++k) {
                const Inst& in = blk.code[k];
                if (have.count({b, static_cast<int>(k)}) || !movable(in)) continue;
                const std::size_t d = static_cast<std::size_t>(in.dst);
                if (taken[d] || defs[d] != 1 || live.in[static_cast<std::size_t>(h)][d]) continue;
                bool ok = true;
                forUses(in, [&](const Operand& o) {
                    if (o.kind != Operand::Kind::Reg) return;
                    const std::size_t r = static_cast<std::size_t>(o.reg);
                    if (taken[r] || (defs[r] != 0 && !moving[r])) ok = false;
                });
                if (!ok) continue;
                chosen.push_back({b, static_cast<int>(k)});
                have.insert({b, static_cast<int>(k)});
                moving[d] = 1;
                grew = true;
            }
        }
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
        bool noTerm = effectiveSize(pb) == pb.code.size() && (pb.code.empty() || !isTerminator(pb.code.back().op));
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
        for (Inst& in : f.blocks[static_cast<std::size_t>(p)].code) {
            if (in.op == Inst::Op::Jmp && in.label == header) in.label = name;
            if (in.op == Inst::Op::Br) {
                if (in.label == header) in.label = name;
                if (in.label2 == header) in.label2 = name;
            }
        }
    }
    // A block of the loop that fell into h must keep going to h, now that a block sits between them.
    if (h > 0 && body[static_cast<std::size_t>(h - 1)]) {
        Block& prev = f.blocks[static_cast<std::size_t>(h - 1)];
        if (effectiveSize(prev) == prev.code.size() && (prev.code.empty() || !isTerminator(prev.code.back().op))) {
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

void hoistInvariants(Function& f) {
    if (!understood(f)) return;
    for (int pass = 0; pass < 64; ++pass) {
        Cfg g = buildCfg(f);
        std::vector<int> idom = dominators(g);
        std::vector<char> taken = addressTaken(f);
        Liveness live;
        if (!computeLiveness(f, g, taken, live)) return;
        // The natural loop of each header, with the loops that share a header merged.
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
        std::vector<std::pair<int, int>> order;  // (size, header), the smallest loop first
        for (const auto& l : loops) {
            int size = 0;
            for (char c : l.second) size += c ? 1 : 0;
            order.push_back({size, l.first});
        }
        std::sort(order.begin(), order.end());
        bool did = false;
        for (const auto& o : order) {
            if (tryLoop(f, g, loops[o.second], o.second, live, taken)) {
                did = true;
                break;  // the graph changed: look again
            }
        }
        if (!did) return;
    }
}

}  // namespace opt
}  // namespace okaycodegen
