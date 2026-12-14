// Inlining of small functions (Aho, Lam, Sethi, Ullman, "Compilers", procedure calls; the usual size-limited
// substitution). A call is replaced by a copy of the callee's blocks with fresh registers and block names: the
// arguments are copied into the copy's parameter registers, and each return becomes a copy of the result into the
// call's register and a jump to the code after the call.
//
// Only calls that are safe to replace are: a direct call of a function in this module, arguments in registers only
// (integer and float), one result at most, and a callee that
//   - is small and does not call itself,
//   - takes no address of a register or of the frame (Lea, LeaFrame), so no address can escape or be compared
//     across the call (a stack local, Local, is copied: it becomes a slot of the caller's frame; one call's slot is
//     dead once the call returns, so a copy in a loop may reuse it),
//   - is not variadic, and does not call setjmp or longjmp, alloca or the frame builtins.
// Float code is inlined like the rest: a float argument is copied (all 8 bytes, a plain Mov) into the copy's float
// parameter register, a float result back into the call's register the same way; the float operations themselves are
// copied unchanged, so the results are the same bits.
// The callee itself is never removed: other files may still call it.
#include "opt/opt.hpp"

#include <algorithm>
#include <set>

namespace okaycodegen {
namespace opt {
namespace {

constexpr int kMaxCalleeInsts = 160;  // instructions outside panic blocks
// The cost of a callee is its instruction count, with each call inside it counted as kCallCost (a call is several
// instructions once its arguments are placed, and a copy of one in every caller is what makes code grow).
constexpr int kCallCost = 8;
constexpr int kAlwaysInline = 14;     // a callee this cheap costs about what the call does
constexpr int kInlineConstArg = 26;   // a dearer one only where an argument is a constant, so the copy shrinks
// A leaf (a callee that calls nothing) up to this size: its call costs the caller the most (every caller-saved value,
// all floats on System V, is written to the stack and read back around it), and it cannot grow the code further.
constexpr int kInlineLeaf = 40;
// A callee given the address of one of the caller's stack slots (a value passed or returned through memory) up to this
// size: once inlined, opt/promote.cpp can keep that value in registers instead of storing and loading it around the
// call (design note 32).
constexpr int kInlineSlotArg = 120;
// A leaf called inside a loop up to this size: the call runs every turn, and inlined, the loop's values stay in
// registers across it and the callee's loads and stores can be merged with the loop's (opt/cse.cpp).
constexpr int kInlineLoopLeaf = 80;
// Round I1 (docs/wiki/okayscript/Performance-and-Benchmarks.md): the call site's own context.
// A callee called inside a loop up to this size even when it calls something itself (List.Push: a test, a store and a
// call that runs only when the list must grow): the call and its argument moves run every turn, the inner call rarely.
constexpr int kInlineLoopCall = 30;
// Each instruction of the callee that a constant argument decides (a compare or branch on the parameter, an operation
// with it that then folds) lets a dearer callee in by this much, up to kInlineConstMax.
constexpr int kFoldBonus = 4;
constexpr int kInlineConstMax = 64;
// A callee given the address of a function that it calls (a function value passed in): once inlined, that call is a
// direct call, which can be inlined in turn (opt/devirt.cpp step 2), so it pays for a larger copy.
constexpr int kInlineFuncArg = 120;
constexpr int kMaxCalleeBlocks = 24;
constexpr int kMaxRegsPassed = 4;       // the Windows x64 limit; System V has six
constexpr int kMaxGrowthPerCaller = 1200;  // instructions added to one caller in one pass
// The total for the module (InlineBudget, opt.hpp; design note 115): what every pass of one optimization may add.
constexpr long long kModuleGrowthPercent = 300;
constexpr long long kMinModuleGrowth = 40000;

// The blocks inside a loop, by block order: a jump from block t back to block h <= t puts h..t in a loop.
std::set<std::string> loopBlocks(const Function& f) {
    std::map<std::string, std::size_t> at;
    for (std::size_t i = 0; i < f.blocks.size(); ++i) at[f.blocks[i].name] = i;
    std::vector<char> in(f.blocks.size(), 0);
    for (std::size_t t = 0; t < f.blocks.size(); ++t)
        for (const Inst& x : f.blocks[t].code)
            forEachSuccessor(x, [&](const std::string& l) {
                auto it = at.find(l);
                if (it != at.end() && it->second <= t)
                    for (std::size_t h = it->second; h <= t; ++h) in[h] = 1;
            });
    std::set<std::string> names;
    for (std::size_t i = 0; i < f.blocks.size(); ++i)
        if (in[i]) names.insert(f.blocks[i].name);
    return names;
}

bool refusedName(const std::string& n) {
    static const char* const names[] = {"setjmp", "_setjmp", "sigsetjmp", "__okay_setjmp", "__okay_longjmp", "longjmp",
                                        "_longjmp", "siglongjmp", "alloca", "__builtin_alloca", "__okay_sigreturn",
                                        "__builtin_frame_address", "__builtin_return_address", "__builtin_va_start"};
    for (const char* s : names)
        if (n == s) return true;
    return n.find("frame_address") != std::string::npos || n.find("return_address") != std::string::npos;
}

// A function that every file may define (weakSym: an inline function, a template) is kept once by the linker, so its
// copy here may be the one that runs for the whole program. Its static locals and other file-local writable data are
// then one object only because they are reached through that one copy; inlining it elsewhere would make a second.
bool reachesLocalData(const Function& f, const std::set<std::string>& localData) {
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code)
            if ((in.op == Inst::Op::LeaSym || in.op == Inst::Op::GLoad || in.op == Inst::Op::GStore) &&
                localData.count(in.func))
                return true;
    return false;
}

// A block that calls a function that never returns (a panic) only runs on the way out: it is not counted.
bool coldBlock(const Block& b) {
    for (const Inst& in : b.code)
        if (in.op == Inst::Op::Call && in.noReturn) return true;
    return false;
}

bool candidate(const Function& f, const std::set<std::string>& localData) {
    if (f.weakSym && reachesLocalData(f, localData)) return false;
    if (!understood(f) || f.varIntNamed >= 0 || f.params > kMaxRegsPassed) return false;
    if (f.fpParams.size() > static_cast<std::size_t>(kMaxRegsPassed)) return false;
    if (f.blocks.size() > static_cast<std::size_t>(kMaxCalleeBlocks)) return false;
    int size = 0;
    std::set<std::string> blockNames;
    for (const Block& b : f.blocks) blockNames.insert(b.name);
    for (const Block& b : f.blocks) {
        const bool cold = coldBlock(b);
        for (const Inst& in : b.code) {
            if (!cold) ++size;
            bool known = true;
            forEachSuccessor(in, [&](const std::string& l) { known = known && blockNames.count(l) != 0; });
            if (!known) return false;
            switch (in.op) {
            case Inst::Op::Lea:
            case Inst::Op::LeaFrame:
                return false;
            case Inst::Op::Call:
                if (in.func == f.name || refusedName(in.func) || in.variadic || in.b.kind != Operand::Kind::None)
                    return false;
                break;
            case Inst::Op::Ret:
                if (in.b.kind != Operand::Kind::None || in.fpB) return false;
                break;
            default:
                break;
            }
        }
    }
    return size <= kMaxCalleeInsts;
}


bool callable(const Inst& c, const Function& callee, const Function& caller) {
    if (!(c.op == Inst::Op::Call && !c.func.empty() && c.func == callee.name && callee.name != caller.name &&
          !c.variadic && c.memArgs.empty() && c.b.kind == Operand::Kind::None && !c.fpB &&
          static_cast<int>(c.args.size()) == callee.params && c.fpArgs.size() == callee.fpParams.size()))
        return false;
    return c.dst < 0 || c.fp == returnsFloat(callee);
}

// Whether the callee can return without calling anything: a path from its entry to a Ret through blocks with no call.
// Such a callee (List.Push: the call only when the list grows) inlined in a loop keeps the loop free of calls on that
// path; one whose every path calls would only move the call into the loop with more values live across it.
bool callFreePath(const Function& f) {
    std::map<std::string, std::size_t> at;
    for (std::size_t i = 0; i < f.blocks.size(); ++i) at[f.blocks[i].name] = i;
    std::vector<char> seen(f.blocks.size(), 0);
    std::vector<std::size_t> work{0};
    seen[0] = 1;
    while (!work.empty()) {
        const std::size_t b = work.back();
        work.pop_back();
        bool ends = false, calls = false;
        for (const Inst& in : f.blocks[b].code) {
            if (in.op == Inst::Op::Call) {
                calls = true;
                break;
            }
            if (in.op == Inst::Op::Ret) return true;
            if (terminatesBlock(in.op)) {
                ends = true;
                forEachSuccessor(in, [&](const std::string& l) {
                    auto it = at.find(l);
                    if (it != at.end() && !seen[it->second]) {
                        seen[it->second] = 1;
                        work.push_back(it->second);
                    }
                });
                break;
            }
        }
        if (!calls && !ends && b + 1 < f.blocks.size() && !seen[b + 1]) {
            seen[b + 1] = 1;
            work.push_back(b + 1);
        }
    }
    return false;
}

// What a call site's arguments let the copy of the callee do: instructions that a constant argument decides (folds),
// and calls through a parameter that receives a function's address here (knownCalls).
struct Benefit {
    int folds = 0;
    int knownCalls = 0;
};
Benefit benefitAt(const Inst& call, const Function& callee, const std::vector<char>& funcAddr) {
    Benefit g;
    std::vector<char> constant(static_cast<std::size_t>(std::max(callee.params, 0)), 0), fn = constant;
    bool any = false;
    for (int i = 0; i < callee.params && i < static_cast<int>(call.args.size()); ++i) {
        const Operand& o = call.args[static_cast<std::size_t>(i)];
        constant[static_cast<std::size_t>(i)] = o.kind == Operand::Kind::Imm;
        fn[static_cast<std::size_t>(i)] = o.kind == Operand::Kind::Reg && o.reg >= 0 &&
                                          o.reg < static_cast<int>(funcAddr.size()) && funcAddr[static_cast<std::size_t>(o.reg)];
        any = any || constant[static_cast<std::size_t>(i)] || fn[static_cast<std::size_t>(i)];
    }
    if (!any) return g;
    // a parameter register written in the callee is not the argument everywhere: only those never written count
    std::vector<char> written(constant.size(), 0);
    for (const Block& b : callee.blocks)
        for (const Inst& in : b.code)
            forDefs(in, [&](int r) {
                if (r >= 0 && r < static_cast<int>(written.size())) written[static_cast<std::size_t>(r)] = 1;
            });
    auto param = [&](const Operand& o, const std::vector<char>& which) {
        return o.kind == Operand::Kind::Reg && o.reg >= 0 && o.reg < static_cast<int>(which.size()) &&
               which[static_cast<std::size_t>(o.reg)] && !written[static_cast<std::size_t>(o.reg)];
    };
    for (const Block& b : callee.blocks)
        for (const Inst& in : b.code) {
            if (in.op == Inst::Op::Call && in.func.empty() && param(in.a, fn)) ++g.knownCalls;
            if (in.op == Inst::Op::Call || in.op == Inst::Op::Load || in.op == Inst::Op::Store) continue;
            if (param(in.a, constant) || param(in.b, constant)) ++g.folds;
        }
    g.folds = std::min(g.folds, (kInlineConstMax - kInlineConstArg) / kFoldBonus);
    return g;
}

void shiftOperand(Operand& o, int base) {
    if (o.kind == Operand::Kind::Reg) o.reg += base;
}

// Replaces the call at caller.blocks[bi].code[k] by a copy of callee. The block bi keeps the code before the call and
// goes on into the copy; the code after the call moves to a new block that follows the copy.
void splice(Function& caller, std::size_t bi, std::size_t k, const Function& callee, int& nextReg, int& serial,
            std::set<std::string>& names) {
    const Inst call = caller.blocks[bi].code[k];
    caller.plainLoads = caller.plainLoads && callee.plainLoads;  // the copy's loads keep their callee's promise
    const int base = nextReg;
    nextReg += registerCount(callee);

    auto unique = [&](const std::string& want) {
        std::string name = want;
        while (!names.insert(name).second) name += "'";
        return name;
    };
    const std::string tag = "inl" + std::to_string(serial++) + ".";
    std::map<std::string, std::string> rename;
    for (const Block& cb : callee.blocks) rename[cb.name] = unique(tag + cb.name);
    const std::string cont = unique(tag + "after");

    std::vector<Inst> tail(caller.blocks[bi].code.begin() + static_cast<std::ptrdiff_t>(k) + 1, caller.blocks[bi].code.end());
    caller.blocks[bi].code.resize(k);
    // the tail moved out: give its room back, or a block cut at each of its many calls keeps every earlier tail's
    // capacity (quadratic memory: 46 MB per caller of 300 inlined calls, design note 115)
    caller.blocks[bi].code.shrink_to_fit();
    for (int i = 0; i < callee.params; ++i) {
        Inst mv;
        mv.op = Inst::Op::Mov;
        mv.dst = base + i;
        mv.a = call.args[static_cast<std::size_t>(i)];
        mv.pos = call.pos;
        caller.blocks[bi].code.push_back(mv);
    }
    for (std::size_t i = 0; i < callee.fpParams.size(); ++i) {
        Inst mv;
        mv.op = Inst::Op::Mov;
        mv.dst = base + callee.fpParams[i];
        mv.a = call.fpArgs[i];
        mv.pos = call.pos;
        caller.blocks[bi].code.push_back(mv);
    }

    std::vector<Block> copies;
    for (const Block& cb : callee.blocks) {
        Block nb;
        nb.name = rename[cb.name];
        for (const Inst& src : cb.code) {
            Inst in = src;
            if (in.dst >= 0) in.dst += base;
            shiftOperand(in.a, base);
            shiftOperand(in.b, base);
            for (Operand& o : in.args) shiftOperand(o, base);
            for (Operand& o : in.memArgs) shiftOperand(o, base);
            for (Operand& o : in.fpArgs) shiftOperand(o, base);
            forEachSuccessor(in, [&](std::string& l) { l = rename.at(l); });
            if (in.op == Inst::Op::Ret) {
                if (call.dst >= 0 && in.a.kind != Operand::Kind::None) {
                    Inst mv;
                    mv.op = Inst::Op::Mov;
                    mv.dst = call.dst;
                    mv.a = in.a;
                    mv.extra = in.fp ? 8 : in.extra;  // a narrow integer is narrowed, as the return did; a float is copied
                    mv.uns = in.uns;
                    mv.pos = in.pos;
                    nb.code.push_back(mv);
                }
                Inst j;
                j.op = Inst::Op::Jmp;
                j.label = cont;
                j.pos = in.pos;
                nb.code.push_back(j);
                break;
            }
            nb.code.push_back(std::move(in));
        }
        copies.push_back(std::move(nb));
    }
    Block after;
    after.name = cont;
    after.code = std::move(tail);
    caller.blocks.insert(caller.blocks.begin() + static_cast<std::ptrdiff_t>(bi) + 1, std::make_move_iterator(copies.begin()),
                         std::make_move_iterator(copies.end()));
    caller.blocks.insert(caller.blocks.begin() + static_cast<std::ptrdiff_t>(bi + 1 + callee.blocks.size()), std::move(after));
}

void inlineOnce(Module& m, InlineBudget& budget) {
    std::set<std::string> localData;  // writable data with a name only this file sees (the object-file writer's rule)
    for (const Global& g : m.globals)
        if (!g.rodata && (g.localSym || (!g.name.empty() && g.name[0] == '.'))) localData.insert(g.name);
    std::set<std::string> functions;
    for (const Function& f : m.funcs) functions.insert(f.name);
    std::map<std::string, Function> body;  // the callees as they are when the pass starts
    for (const Function& f : m.funcs)
        if (candidate(f, localData)) body.emplace(f.name, f);
    if (body.empty()) return;
    for (Function& caller : m.funcs) {
        if (!understood(caller)) continue;
        // registers that hold the address of one of the caller's stack slots, or a fixed distance into one
        std::vector<char> slotAddr(static_cast<std::size_t>(registerCount(caller)), 0);
        auto isSlot = [&](const Operand& o) {
            return o.kind == Operand::Kind::Reg && o.reg >= 0 && o.reg < static_cast<int>(slotAddr.size()) &&
                   slotAddr[static_cast<std::size_t>(o.reg)];
        };
        for (int pass = 0; pass < 2; ++pass)
            for (const Block& b : caller.blocks)
                for (const Inst& in : b.code) {
                    if (in.dst < 0 || in.fp) continue;
                    if (in.op == Inst::Op::Local || (in.op == Inst::Op::Mov && in.extra == 8 && isSlot(in.a)) ||
                        (in.op == Inst::Op::Add && isSlot(in.a) && in.b.kind == Operand::Kind::Imm))
                        slotAddr[static_cast<std::size_t>(in.dst)] = 1;
                }
        // registers that hold the address of a function of this module (a function value passed on)
        std::vector<char> funcAddr(static_cast<std::size_t>(registerCount(caller)), 0);
        for (const Block& b : caller.blocks)
            for (const Inst& in : b.code)
                if (in.op == Inst::Op::LeaSym && in.dst >= 0 && functions.count(in.func))
                    funcAddr[static_cast<std::size_t>(in.dst)] = 1;
        int nextReg = registerCount(caller);
        int serial = 0;
        int growth = 0;
        std::set<std::string> names;
        for (const Block& b : caller.blocks) names.insert(b.name);
        std::set<std::string> loops = loopBlocks(caller);
        for (std::size_t bi = 0; bi < caller.blocks.size(); ++bi) {
            for (std::size_t k = 0; k < caller.blocks[bi].code.size(); ++k) {
                const Inst& in = caller.blocks[bi].code[k];
                if (in.op != Inst::Op::Call || in.func.empty()) continue;
                auto it = body.find(in.func);
                if (it == body.end() || !callable(in, it->second, caller)) continue;
                int size = 0;
                bool leaf = true;
                for (const Block& cb : it->second.blocks) {
                    if (coldBlock(cb)) continue;
                    for (const Inst& ci : cb.code) {
                        size += ci.op == Inst::Op::Call ? kCallCost : 1;
                        leaf = leaf && ci.op != Inst::Op::Call;
                    }
                }
                bool constArg = false, slotArg = false;
                for (const Operand& o : in.args) {
                    constArg = constArg || o.kind == Operand::Kind::Imm;
                    slotArg = slotArg || isSlot(o);
                }
                const bool hot = loops.count(caller.blocks[bi].name) > 0;
                const Benefit gain = benefitAt(in, it->second, funcAddr);
                if (size > kAlwaysInline && !(constArg && size <= kInlineConstArg + kFoldBonus * gain.folds) &&
                    !(leaf && size <= kInlineLeaf) && !(slotArg && size <= kInlineSlotArg) &&
                    !(hot && leaf && size <= kInlineLoopLeaf) && !(hot && size <= kInlineLoopCall && callFreePath(it->second)) &&
                    !(gain.knownCalls > 0 && size <= kInlineFuncArg))
                    continue;
                if (growth + size > kMaxGrowthPerCaller || size > budget.left) continue;
                growth += size;
                budget.left -= size;
                splice(caller, bi, k, it->second, nextReg, serial, names);
                loops = loopBlocks(caller);
                break;  // the rest of this block is now in a new block, which the loop reaches later
            }
        }
    }
}

}  // namespace

bool returnsFloat(const Function& f) {
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code)
            if (in.op == Inst::Op::Ret && in.a.kind != Operand::Kind::None) return in.fp;
    return false;
}

long long moduleSize(const Module& m) {
    long long n = 0;
    for (const Function& f : m.funcs)
        for (const Block& b : f.blocks)
            if (!coldBlock(b)) n += static_cast<long long>(b.code.size());
    return n;
}

void inlineCalls(Module& m) {
    InlineBudget budget;
    inlineCalls(m, budget);
}

void inlineCalls(Module& m, InlineBudget& budget) {
    if (budget.left < 0) {
        budget.base = moduleSize(m);
        budget.left = budget.total = std::max(kMinModuleGrowth, budget.base * kModuleGrowthPercent / 100);
    }
    // Calls whose arguments are constants are worked out now when that is pure (opt/ctfe.cpp). Calls through a known or guessed function address become direct calls first (opt/devirt.cpp), so they can be
    // inlined; the copies inlining makes can expose more of them (a vtable call inside an inlined accessor).
    foldConstantCalls(m);
    devirtualize(m);
    inlineOnce(m, budget);
    if (devirtualize(m)) inlineOnce(m, budget);
    // blocks that inlining brought together with their Free go on the stack (opt/escape.cpp)
    for (Function& f : m.funcs)
        for (int k = 0; k < 16 && blocksToStack(f); ++k) {
        }
}

}  // namespace opt
}  // namespace okaycodegen
