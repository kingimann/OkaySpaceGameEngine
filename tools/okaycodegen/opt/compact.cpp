// Register compaction (opt/opt.hpp compactRegisters). Our own code.
//
// The back ends keep register r's value, when it is not in a machine register, in a stack slot at a fixed place: 8 *
// (r + 1) bytes below the frame (x64/select.cpp slotDisp, the AArch64 back end the same way), so a frame is as big as the
// highest register number. Inlining copies a callee's registers to new numbers and the later passes (propagation, dead
// code, CSE) remove most of them, so a function can end with a few hundred registers spread over a couple of thousand
// numbers: okay.dynamic.JsonObject used 451 numbers up to 1770 (a 14 KB frame), and the recursive JSON reader then
// overflowed the 8 MB stack at 512 levels (tests/run/dynamic_json_big.okay with --release). Here the numbers in use
// become 0, 1, 2, ... in their old order (so every pass and the allocator see the same order as before, only with
// the gaps gone). Parameter registers (0 .. params - 1 and the float parameters' registers) keep their numbers: the
// calling convention puts them there.
#include "opt/opt.hpp"

#include <vector>

namespace okaycodegen {
namespace opt {

void compactRegisters(Function& f) {
    const int n = registerCount(f);
    if (n == 0) return;
    std::vector<char> used(static_cast<std::size_t>(n), 0);
    auto mark = [&](const Operand& o) {
        if (o.kind == Operand::Kind::Reg && o.reg >= 0) used[static_cast<std::size_t>(o.reg)] = 1;
    };
    for (int p = 0; p < f.params; ++p) used[static_cast<std::size_t>(p)] = 1;
    for (int s : f.fpParams)
        if (s >= 0) used[static_cast<std::size_t>(s)] = 1;
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code) {
            if (in.dst >= 0) used[static_cast<std::size_t>(in.dst)] = 1;
            mark(in.a);
            mark(in.b);
            for (const Operand& o : in.args) mark(o);
            for (const Operand& o : in.memArgs) mark(o);
            for (const Operand& o : in.fpArgs) mark(o);
        }
    // Parameters stay where they are; every other register takes the next free number above them, in order. A float
    // parameter's register may lie above an unused number, so the numbers below the highest fixed one are taken in
    // order too and only move down.
    std::vector<int> to(static_cast<std::size_t>(n), -1);
    std::vector<char> fixed(static_cast<std::size_t>(n), 0);
    for (int p = 0; p < f.params; ++p) fixed[static_cast<std::size_t>(p)] = 1;
    for (int s : f.fpParams)
        if (s >= 0) fixed[static_cast<std::size_t>(s)] = 1;
    int next = 0;
    bool moved = false;
    for (int r = 0; r < n; ++r) {
        if (!used[static_cast<std::size_t>(r)]) continue;
        if (fixed[static_cast<std::size_t>(r)]) {
            to[static_cast<std::size_t>(r)] = r;
            next = r + 1;
            continue;
        }
        while (next < n && fixed[static_cast<std::size_t>(next)]) ++next;
        to[static_cast<std::size_t>(r)] = next;
        if (next != r) moved = true;
        ++next;
    }
    if (!moved) return;
    auto rename = [&](Operand& o) {
        if (o.kind == Operand::Kind::Reg && o.reg >= 0) o.reg = to[static_cast<std::size_t>(o.reg)];
    };
    for (Block& b : f.blocks)
        for (Inst& in : b.code) {
            if (in.dst >= 0) in.dst = to[static_cast<std::size_t>(in.dst)];
            rename(in.a);
            rename(in.b);
            for (Operand& o : in.args) rename(o);
            for (Operand& o : in.memArgs) rename(o);
            for (Operand& o : in.fpArgs) rename(o);
        }
}

}  // namespace opt
}  // namespace okaycodegen
