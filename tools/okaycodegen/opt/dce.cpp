// Dead code removal from liveness (Aho, Lam, Sethi, Ullman, "Compilers", live-variable analysis). An instruction
// that only writes a register, cannot fault, and writes something nobody reads before the next write is removed.
// Registers whose address is taken are always treated as read, and so is anything the pass does not understand.
#include "opt/opt.hpp"

#include <algorithm>

namespace okaycodegen {
namespace opt {

namespace {

constexpr long long kMaxTable = 8000000;

bool inRange(int r, int regs) { return r >= 0 && r < regs; }

// The effective end of a block's code: through its first terminator.
std::size_t effectiveSize(const Block& b) {
    for (std::size_t i = 0; i < b.code.size(); ++i)
        if (terminatesBlock(b.code[i].op)) return i + 1;
    return b.code.size();
}

// Applies one instruction to a live set, going backwards: its writes end a register's life, its reads start one.
void stepBack(const Inst& in, std::vector<char>& live, int regs, const std::vector<char>& taken) {
    forDefs(in, [&](int d) {
        if (inRange(d, regs) && !taken[static_cast<std::size_t>(d)]) live[static_cast<std::size_t>(d)] = 0;
    });
    forUses(in, [&](const Operand& o) {
        if (o.kind == Operand::Kind::Reg && inRange(o.reg, regs)) live[static_cast<std::size_t>(o.reg)] = 1;
    });
}

// The old way, without tables: an instruction whose register is read nowhere at all.
void removeUnread(Function& f) {
    std::vector<int> uses(static_cast<std::size_t>(registerCount(f)), 0);
    auto add = [&](const Operand& o) {
        if (o.kind == Operand::Kind::Reg) uses[static_cast<std::size_t>(o.reg)] += 1;
    };
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code) forUses(in, add);
    std::vector<char> taken = addressTaken(f);
    bool again = true;
    while (again) {
        again = false;
        for (Block& b : f.blocks) {
            for (int i = static_cast<int>(b.code.size()) - 1; i >= 0; --i) {
                Inst& in = b.code[static_cast<std::size_t>(i)];
                if (!pureOp(in) || in.dst < 0 || uses[static_cast<std::size_t>(in.dst)] != 0 ||
                    taken[static_cast<std::size_t>(in.dst)])
                    continue;
                forUses(in, [&](const Operand& o) {
                    if (o.kind == Operand::Kind::Reg && uses[static_cast<std::size_t>(o.reg)] > 0)
                        uses[static_cast<std::size_t>(o.reg)] -= 1;
                });
                b.code.erase(b.code.begin() + i);
                again = true;
            }
        }
    }
}

}  // namespace

bool computeLiveness(const Function& f, const Cfg& g, const std::vector<char>& taken, Liveness& live) {
    const int n = g.n;
    const int regs = registerCount(f);
    if (static_cast<long long>(n) * regs > kMaxTable) return false;
    live.regs = regs;
    live.in.assign(static_cast<std::size_t>(n), std::vector<char>(static_cast<std::size_t>(regs), 0));
    live.out.assign(static_cast<std::size_t>(n), std::vector<char>(static_cast<std::size_t>(regs), 0));
    bool changed = true;
    while (changed) {
        changed = false;
        for (int bi = n - 1; bi >= 0; --bi) {
            std::vector<char> out(static_cast<std::size_t>(regs), 0);
            for (int s : g.succ[static_cast<std::size_t>(bi)])
                for (int r = 0; r < regs; ++r)
                    if (live.in[static_cast<std::size_t>(s)][static_cast<std::size_t>(r)]) out[static_cast<std::size_t>(r)] = 1;
            for (int r = 0; r < regs; ++r)
                if (taken[static_cast<std::size_t>(r)]) out[static_cast<std::size_t>(r)] = 1;
            const Block& b = f.blocks[static_cast<std::size_t>(bi)];
            std::vector<char> cur = out;
            for (std::size_t k = effectiveSize(b); k-- > 0;) stepBack(b.code[k], cur, regs, taken);
            if (cur != live.in[static_cast<std::size_t>(bi)] || out != live.out[static_cast<std::size_t>(bi)]) {
                live.in[static_cast<std::size_t>(bi)] = std::move(cur);
                live.out[static_cast<std::size_t>(bi)] = std::move(out);
                changed = true;
            }
        }
    }
    return true;
}

void eliminateDead(Function& f) {
    if (!understood(f)) return;
    // The frame base of a variadic function is its first Local: leave that function's Locals alone.
    const bool variadic = f.varIntNamed >= 0;
    Cfg g = buildCfg(f);
    std::vector<char> taken = addressTaken(f);
    Liveness live;
    if (!computeLiveness(f, g, taken, live)) {
        removeUnread(f);
        return;
    }
    const int regs = live.regs;
    for (int bi = 0; bi < g.n; ++bi) {
        Block& b = f.blocks[static_cast<std::size_t>(bi)];
        std::vector<char> cur = live.out[static_cast<std::size_t>(bi)];
        std::size_t end = effectiveSize(b);
        std::vector<char> drop(b.code.size(), 0);
        for (std::size_t k = end; k-- > 0;) {
            const Inst& in = b.code[k];
            bool dead = pureOp(in) && in.dst >= 0 && inRange(in.dst, regs) && !cur[static_cast<std::size_t>(in.dst)] &&
                        !(variadic && in.op == Inst::Op::Local);
            if (dead) {
                drop[k] = 1;
                continue;  // it neither writes nor reads, as far as the rest of the block is concerned
            }
            stepBack(in, cur, regs, taken);
        }
        std::size_t w = 0;
        for (std::size_t k = 0; k < b.code.size(); ++k)
            if (!drop[k]) {
                if (w != k) b.code[w] = std::move(b.code[k]);
                ++w;
            }
        b.code.resize(w);
    }
}

}  // namespace opt
}  // namespace okaycodegen
