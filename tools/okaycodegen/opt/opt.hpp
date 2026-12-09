#pragma once

// OkayCodegen's optimizer (stage 11 of docs/scripting/okayscript_systems_design.md). ir/ir.hpp's optimizeModule calls
// run() below; the passes live in this folder, one file each:
//   cfg.cpp     the control-flow graph, dominators, and the clean-up of blocks and jumps
//   scalar.cpp  constant folding, constant and copy propagation (over the graph, following only the branches that can
//               be taken), simple algebra
//   dce.cpp     dead code removal from liveness
//   inline.cpp  inlining of small functions
//   licm.cpp    loop-invariant code motion
//   promote.cpp scalar replacement of stack slots (their parts in registers)
//   cse.cpp     redundancy elimination (common subexpressions, repeated loads, compares a branch decided)
//   version.cpp loop versioning: a loop whose bounds checks one test before it proves gets a copy without them
//   select.cpp  if-conversion: a small if or if-else that only computes values becomes Select (a conditional move)
//   devirt.cpp  constant tables, direct and guarded calls through function addresses (round I1, docs/wiki/okayscript/Performance-and-Benchmarks.md)
//   ctfe.cpp    calls with constant arguments worked out while compiling (round I1, docs/wiki/okayscript/Performance-and-Benchmarks.md)
//   escape.cpp  heap blocks that never escape a function moved to its stack (round I1, docs/wiki/okayscript/Performance-and-Benchmarks.md)
// The IR is not SSA (a register may be set twice), and the passes work on that form with explicit dataflow facts
// instead of renaming; docs/scripting/okayscript_systems_design.md says why.
// Written from: Aho, Lam, Sethi, Ullman, "Compilers" (dataflow analysis, loops, code motion); Cooper, Harvey,
// Kennedy, "A Simple, Fast Dominance Algorithm" (2001); Wegman and Zadeck, "Constant Propagation with Conditional
// Branches" (1991), whose idea (do not follow a branch that a known constant decides) scalar.cpp applies.
#include "ir/ir.hpp"

#include <map>
#include <string>
#include <vector>

namespace okaycodegen {
namespace opt {

// Optimization levels: 0 changes nothing, 1 is the scalar passes (fold, propagate, dead code, block clean-up),
// 2 adds inlining and loop-invariant code motion. okay-cc and OkayScript's native compiler use 2.
constexpr int kLevelDefault = 2;
void run(Module& m, int level);

// ---- shared helpers (used by the passes only) ----

// True when every opcode in the function is one this optimizer knows. A function with an opcode it does not know
// (added to the IR later) is left alone: never fold or delete what is not understood.
bool understood(const Function& f);
// An operation with no effect except writing dst, and that cannot fault. Div and Mod can (divide by zero), a Load
// can, a Call can do anything.
bool pureOp(const Inst& in);
// A switch on a constant, or whose every entry is its default, becomes a jump (opt/cfg.cpp).
void foldSwitch(Inst& in);

// Calls fn(Operand&) for every operand the instruction READS as a value. Lea's operand is not read as a value (its
// address is taken); a Call's b is a second result, not a read.
template <class Fn>
void forUses(Inst& in, Fn fn) {
    if (in.op != Inst::Op::Lea) fn(in.a);
    if (in.op != Inst::Op::Call) fn(in.b);
    for (Operand& o : in.args) fn(o);
    for (Operand& o : in.memArgs) fn(o);
    for (Operand& o : in.fpArgs) fn(o);
}
template <class Fn>
void forUses(const Inst& in, Fn fn) {
    if (in.op != Inst::Op::Lea) fn(in.a);
    if (in.op != Inst::Op::Call) fn(in.b);
    for (const Operand& o : in.args) fn(o);
    for (const Operand& o : in.memArgs) fn(o);
    for (const Operand& o : in.fpArgs) fn(o);
}
// Calls fn(int reg) for every register the instruction writes (dst, and a Call's second result).
template <class Fn>
void forDefs(const Inst& in, Fn fn) {
    if (in.dst >= 0) fn(in.dst);
    if (in.op == Inst::Op::Call && in.b.kind == Operand::Kind::Reg) fn(in.b.reg);
}
// A float result: the function's returns carry it in a float register (Ret with fp), and a call reads it so (Call with
// fp). False for a function that returns no value (opt/inline.cpp).
bool returnsFloat(const Function& f);
// One more than the highest register number the function mentions.
int registerCount(const Function& f);
// Registers whose address is taken (Lea): they live in memory and any store can change them, so no pass treats them
// as plain values.
std::vector<char> addressTaken(const Function& f);

// ---- the control-flow graph ----
struct Cfg {
    int n = 0;
    std::vector<std::vector<int>> succ;
    std::vector<std::vector<int>> pred;
    std::map<std::string, int> id;
};
// A block ends at its first Jmp, Br or Ret; a block with none falls into the next block.
Cfg buildCfg(const Function& f);
// Blocks reachable from the entry (block 0).
std::vector<char> reachable(const Cfg& g);
// Immediate dominators by Cooper, Harvey and Kennedy: idom[0] = 0, and -1 for an unreachable block.
std::vector<int> dominators(const Cfg& g);
bool dominates(const std::vector<int>& idom, int a, int b);

// Each pass changes the function in place and keeps its meaning. run() repeats them until a round changes nothing.
void simplifyCfg(Function& f);       // removes what cannot run, threads jumps, joins blocks that run in a row
void foldAndPropagate(Function& f);  // constant folding and propagation, copy propagation, simple algebra
// The constant result of a float instruction (fp: Add, Sub, Mul, Div, Sqrt, Xor, the compares, Cvt) whose operands are
// constants, when every target gives the same bits: no NaN in or out, no float-to-integer conversion out of range
// (opt/scalar.cpp). A compare gives 0 or 1, a float its bits (a float's zero-extended).
bool foldFloatConstant(const Inst& in, std::int64_t& out);
void eliminateDead(Function& f);     // removes instructions whose result nobody reads
void hoistInvariants(Function& f);   // loop-invariant code motion
// Innermost loops read copies of the registers they only read (made in the block in front), so the allocator can keep
// the loop's part of a long live range in a register. Run last: copy propagation would undo it.
void copyInvariantsIntoLoops(Function& f);
void promoteLocals(Function& f);     // stack slots whose parts are only loaded and stored become registers
void eliminateRedundancy(Function& f);  // common subexpressions, repeated loads, compares a branch decided
// Inlining's total growth for one optimization of a module (design note 115). Each pass of inlineCalls may add at
// most kMaxGrowthPerCaller instructions to one caller, and run() repeats the passes, so without a total a module of
// many small functions that call each other (a 2,000-function call chain) grew by that much in every function. The
// total is set from the module's size on the first pass: kModuleGrowthPercent of its instructions, at least
// kMinModuleGrowth (so a small program inlines as freely as before), and every pass of the same run draws on it.
struct InlineBudget {
    long long left = -1;  // instructions inlining may still add; -1 until the first pass sets it
    long long base = 0;   // the module's size when it was set
    long long total = 0;  // the budget it was given
};
void inlineCalls(Module& m, InlineBudget& budget);  // inlines small functions into their callers
void inlineCalls(Module& m);                        // the same with a budget of its own (one pass)
// The instructions of a module (those outside cold blocks: inlining's measure of size).
long long moduleSize(const Module& m);
// If-conversion (level 2): a small if or if-else whose sides only compute integer values becomes straight-line code
// with Select. Returns whether it changed f.
bool convertToSelects(Function& f);
// Loop versioning for bounds checks (level 2): an innermost loop counting i up by 1 to N, whose body checks base + i
// against a length, runs a copy without the checks when one test in front of it shows they all pass. Returns whether
// it changed f.
bool versionLoops(Function& f);
// Loads from read-only tables at fixed offsets become constants (or the symbol stored there), calls through a known
// function address become direct calls, and a call through a vtable-shaped load gets guarded direct calls of the few
// functions the module's tables hold at that offset (opt/devirt.cpp). inlineCalls runs it. True when it changed code.
bool devirtualize(Module& m);
// A call of a function of this module with constant integer arguments is run while compiling and replaced by its
// result when the run is pure (opt/ctfe.cpp). inlineCalls runs it. True when it changed code.
bool foldConstantCalls(Module& m);
// A constant-size block of okay.mem.Alloc that never escapes f and is freed on every path becomes a stack slot
// (opt/escape.cpp). One block per call; true when it moved one.
bool blocksToStack(Function& f);
// Moves the blocks that end the program (a call with noReturn: a panic) after the rest, so the hot code runs
// without jumping around them (the branch to one is then not taken). Run last: no pass after it.
void placeColdBlocks(Function& f);
// Loop rotation: a back edge that jumps to a small loop test (a few pure instructions or loads and a branch) gets a
// copy of the test, so each turn of the loop runs one conditional branch instead of a jump and a branch. Runs before
// loop-invariant code motion (level 2) and at the end.
void rotateLoops(Function& f);

// Liveness of registers at block boundaries (in[b][r] is 1 when r may be read before it is written, starting at the
// top of block b). Returns false, and fills nothing, when the function is too big to afford the tables.
struct Liveness {
    std::vector<std::vector<char>> in;
    std::vector<std::vector<char>> out;
    int regs = 0;
};
bool computeLiveness(const Function& f, const Cfg& g, const std::vector<char>& taken, Liveness& live);

}  // namespace opt
}  // namespace okaycodegen
