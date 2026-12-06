// Escape analysis for heap blocks (round I1, docs/wiki/okayscript/Performance-and-Benchmarks.md): a block from the OkayScript run time's allocator
// (okay.mem.Alloc(n), n a constant) that never escapes the function that made it, and that this function frees on every
// path, goes on the stack instead (a Local of n bytes) and its Free calls go away. "Never escapes" is decided as in
// Choi, Gupta, Serrano, Sreedhar and Midkiff, "Escape Analysis for Java" (OOPSLA 1999), restricted to one function and
// to one block at a time: every use of the block's address, or of an address a constant number of bytes into it, is a
// load or a store of a value inside the block, or the one argument of Free(address, n) that gives the block back.
// The address stored as a value, compared, returned, given to any other call, or read past the block's end makes it
// escape, and it stays on the heap. Two more conditions keep the program the same:
//   - every path from the allocation to a return passes a Free (a block the program keeps or leaks is not moved; the
//     run time's count of live blocks, which the leak report reads, goes up and down as before: Alloc and Free were a
//     pair on every path);
//   - no path from the allocation comes back to it before a Free (one stack slot then holds one block at a time).
// The allocator's names are the OkayScript run time's (okayscript/okay/mem.okay); another front end's calls are left
// alone. Our own code.
#include "opt/opt.hpp"

#include <map>
#include <set>

namespace okaycodegen {
namespace opt {
namespace {

constexpr const char* kAlloc = "okay.mem.Alloc";
constexpr const char* kFree = "okay.mem.Free";
constexpr long long kMaxStackBlock = 256;  // bytes: bigger blocks stay on the heap (the stack is not grown for them)

}  // namespace

bool blocksToStack(Function& f) {
    if (!understood(f)) return false;
    const int regs = registerCount(f);
    std::vector<int> defs(static_cast<std::size_t>(regs), 0);
    for (int p = 0; p < f.params; ++p) defs[static_cast<std::size_t>(p)] = 2;
    for (int p : f.fpParams) defs[static_cast<std::size_t>(p)] = 2;
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code) forDefs(in, [&](int r) { defs[static_cast<std::size_t>(r)] += 1; });
    const std::vector<char> taken = addressTaken(f);
    const Cfg g = buildCfg(f);
    bool changed = false;
    for (std::size_t ab = 0; ab < f.blocks.size(); ++ab)
        for (std::size_t ak = 0; ak < f.blocks[ab].code.size(); ++ak) {
            const Inst& alloc = f.blocks[ab].code[ak];
            if (alloc.op != Inst::Op::Call || alloc.func != kAlloc || alloc.dst < 0 || alloc.args.size() != 1 ||
                alloc.args[0].kind != Operand::Kind::Imm || alloc.args[0].imm <= 0 || alloc.args[0].imm > kMaxStackBlock ||
                defs[static_cast<std::size_t>(alloc.dst)] != 1 || taken[static_cast<std::size_t>(alloc.dst)])
                continue;
            const long long size = alloc.args[0].imm;
            // the addresses made from the block's: register -> offset
            std::map<int, long long> at{{alloc.dst, 0}};
            bool escapes = false;
            for (bool again = true; again && !escapes;) {
                again = false;
                for (const Block& b : f.blocks)
                    for (const Inst& in : b.code) {
                        if (in.dst < 0 || at.count(in.dst) || in.fp) continue;
                        long long off = 0;
                        int from = -1;
                        if (in.op == Inst::Op::Mov && in.extra == 8 && in.a.kind == Operand::Kind::Reg) {
                            from = in.a.reg;
                        } else if (in.op == Inst::Op::Add && in.a.kind == Operand::Kind::Reg && in.b.kind == Operand::Kind::Imm) {
                            from = in.a.reg;
                            off = in.b.imm;
                        }
                        auto it = at.find(from);
                        if (from < 0 || it == at.end()) continue;
                        if (defs[static_cast<std::size_t>(in.dst)] != 1 || taken[static_cast<std::size_t>(in.dst)]) {
                            escapes = true;
                            break;
                        }
                        at[in.dst] = it->second + off;
                        again = true;
                    }
            }
            auto offsetOf = [&](const Operand& o) -> const long long* {
                if (o.kind != Operand::Kind::Reg) return nullptr;
                auto it = at.find(o.reg);
                return it == at.end() ? nullptr : &it->second;
            };
            std::set<std::size_t> freeBlocks;
            for (std::size_t bi = 0; bi < f.blocks.size() && !escapes; ++bi)
                for (std::size_t k = 0; k < f.blocks[bi].code.size() && !escapes; ++k) {
                    const Inst& in = f.blocks[bi].code[k];
                    if (bi == ab && k == ak) continue;
                    if (in.dst >= 0 && at.count(in.dst) && (in.op == Inst::Op::Mov || in.op == Inst::Op::Add)) continue;
                    if ((in.op == Inst::Op::Load || in.op == Inst::Op::Store) && !in.fp) {
                        const int width = in.extra == 0 ? 8 : in.extra;
                        if (const long long* o = offsetOf(in.a))
                            if (*o < 0 || *o + width > size) escapes = true;
                        if (in.op == Inst::Op::Store && offsetOf(in.b)) escapes = true;  // the address kept as a value
                        continue;
                    }
                    if (in.op == Inst::Op::Call && in.func == kFree && in.args.size() == 2 && offsetOf(in.args[0])) {
                        if (*offsetOf(in.args[0]) != 0 || in.args[1].kind != Operand::Kind::Imm || in.args[1].imm != size ||
                            offsetOf(in.args[1]))
                            escapes = true;
                        freeBlocks.insert(bi);
                        continue;
                    }
                    bool uses = false;
                    forUses(const_cast<Inst&>(in), [&](Operand& o) { uses = uses || offsetOf(o) != nullptr; });
                    if (in.op == Inst::Op::Call && offsetOf(in.a)) uses = true;
                    if (uses) escapes = true;
                }
            if (escapes || freeBlocks.empty()) continue;
            // every path from the allocation reaches a Free before a return, and none comes back to the allocation first
            // (a block with the Free ends the walk only if the Free comes after the allocation in it, or it is another
            // block)
            auto freesAfter = [&](std::size_t bi, std::size_t from) {
                for (std::size_t k = from; k < f.blocks[bi].code.size(); ++k) {
                    const Inst& in = f.blocks[bi].code[k];
                    if (in.op == Inst::Op::Call && in.func == kFree && in.args.size() == 2 && offsetOf(in.args[0])) return true;
                    if (terminatesBlock(in.op)) break;
                }
                return false;
            };
            bool safe = true;
            if (!freesAfter(ab, ak + 1)) {
                std::vector<char> seen(static_cast<std::size_t>(g.n), 0);
                std::vector<int> work;
                auto visitFrom = [&](std::size_t bi) {
                    // a block whose own code returns (or ends the function) before any Free fails the walk
                    for (int s : g.succ[bi])
                        if (!seen[static_cast<std::size_t>(s)]) {
                            seen[static_cast<std::size_t>(s)] = 1;
                            work.push_back(s);
                        }
                };
                bool endsHere = false;
                for (const Inst& in : f.blocks[ab].code)
                    if (in.op == Inst::Op::Ret) endsHere = true;
                if (endsHere || g.succ[ab].empty()) safe = false;
                visitFrom(ab);
                while (safe && !work.empty()) {
                    const std::size_t bi = static_cast<std::size_t>(work.back());
                    work.pop_back();
                    if (bi == ab) {  // back at the allocation without a Free
                        safe = false;
                        break;
                    }
                    if (freesAfter(bi, 0)) continue;
                    bool returns = false, exits = false;
                    for (const Inst& in : f.blocks[bi].code) {
                        if (in.op == Inst::Op::Call && in.noReturn) exits = true;  // a panic: the program ends here
                        if (in.op == Inst::Op::Ret) returns = true;
                        if (terminatesBlock(in.op)) break;
                    }
                    if (exits) continue;
                    if (returns || g.succ[bi].empty()) {
                        safe = false;
                        break;
                    }
                    visitFrom(bi);
                }
            }
            if (!safe) continue;
            // the rewrite: the block is a stack slot, the Free calls go
            const int dst = alloc.dst;
            Inst local;
            local.op = Inst::Op::Local;
            local.dst = dst;
            local.a = Operand::number(size);
            local.pos = alloc.pos;
            f.blocks[ab].code[ak] = local;
            for (Block& b : f.blocks) {
                std::vector<Inst> keep;
                keep.reserve(b.code.size());
                for (Inst& in : b.code) {
                    if (in.op == Inst::Op::Call && in.func == kFree && in.args.size() == 2 && offsetOf(in.args[0])) continue;
                    keep.push_back(std::move(in));
                }
                b.code = std::move(keep);
            }
            changed = true;
            return changed;  // the tables above are stale now; the caller runs this again
        }
    return changed;
}

}  // namespace opt
}  // namespace okaycodegen
