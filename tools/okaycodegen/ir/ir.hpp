#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace okaycodegen {

// OkayCodegen's IR: a three-address intermediate form shared by every front end
// (okay-cc today, OkayScript's native compiler later). The shape follows the
// textbook idea of a result, an operation, and operands (Aho, Lam, Sethi,
// Ullman). The operations are ours. Moved here from okay-cc's ir.hpp
// (docs/scripting/okayscript_systems_design.md 6.3, stage 1).

// Where an instruction came from in the source: an index into Module::files, the
// line and the column (1-based; line 0 when unknown). Front ends fill it; the
// code is the same with or without it (stack traces and debug lines later).
struct SrcPos {
    int file = -1;
    int line = 0;
    int col = 0;
};

struct Operand {
    enum class Kind { None, Reg, Imm } kind = Kind::None;
    int reg = -1;
    std::int64_t imm = 0;

    static Operand none() { return {}; }
    static Operand vreg(int r) {
        Operand o;
        o.kind = Kind::Reg;
        o.reg = r;
        return o;
    }
    static Operand number(std::int64_t v) {
        Operand o;
        o.kind = Kind::Imm;
        o.imm = v;
        return o;
    }
};

struct Inst {
    enum class Op {
        Mov, Add, Sub, Mul, Div, Mod, And, Or, Xor, Shl, Shr, Neg, Not,
        Ceq, Cne, Clt, Cle, Cgt, Cge, Jmp, Br, Call, Ret,
        Local, Lea, LeaSym, LeaFrame, Load, Store, GLoad, GStore, Cvt,
        Sqrt,  // fp: dst = the square root of a, rounded as IEEE 754 requires (SQRTSD / SQRTSS)
        // A jump through a table (ends a block): to labels[a] when a, read as an unsigned 64-bit number, is below
        // labels.size(), else to label (the default). The front end moves the index to start at 0 first.
        Switch
    } op = Op::Mov;
    int dst = -1;
    int extra = 8;  // byte width for a load, store, or narrowing move
    bool uns = false;  // zero-extend, or unsigned compare
    bool fp = false;   // floating-point op; extra is 4 (float) or 8 (double)
    bool arith = false;  // Shr of a signed value: an arithmetic shift (SAR)
    // Call and Ret with a second result in `b` (a struct of two eightbytes, System V AMD64 ABI 3.2.3): b is a float
    // class (SSE) eightbyte. The registers follow the ABI's order: the first integer eightbyte of a and b goes in rax,
    // the second in rdx; the first SSE one in xmm0, the second in xmm1. So with fp (a in xmm0) and fpB, b is xmm1;
    // with fp and not fpB, b is rax; without fp and with fpB, b is xmm0; with neither, b is rdx.
    bool fpB = false;
    Operand a;
    Operand b;
    std::string label;
    std::string label2;
    std::vector<std::string> labels;  // Switch: the block of each index 0, 1, ... (label is the default)
    std::string func;
    // A call's arguments, by class, as the target's calling convention placed them while the
    // front end lowered the call (ir/abi.hpp; x64/abi_sysv for x86-64 System V):
    std::vector<Operand> args;      // integer class, in register order
    std::vector<Operand> memArgs;   // memory class: the outgoing argument area, low address first, 8-byte words
    std::vector<Operand> fpArgs;    // float class, in float register order
    std::vector<int> fpWidths;      // 4 or 8 for each float argument
    bool variadic = false;          // the callee takes "..." (System V: al holds the float register count)
    // A Call that never returns (OkayScript's panic, C's abort): the block it is in only runs on the way out of the
    // program, so the optimizer does not count it against inlining and places it after the hot code (opt/cfg.cpp).
    bool noReturn = false;
    // A Local whose address, given to a call, is not kept by the callee after it returns (the front end's promise:
    // OkayScript's borrows end with the call). opt/promote.cpp may then keep the slot's parts in registers between
    // such calls. Without it, only a slot whose address never reaches a call is.
    bool noEscape = false;
    // Set only inside x64 instruction selection (x64/select.cpp foldAddresses, on its own copy of the function): a Load
    // or Store whose address is a + disp, plus args[0] * scale when scale is above 0 (an x86-64 base + index * scale +
    // displacement operand). The optimizer and the other targets never see them.
    int scale = 0;
    int disp = 0;
    SrcPos pos;
};

// The instructions that end a block: a jump, a branch, a switch or a return.
inline bool terminatesBlock(Inst::Op op) {
    return op == Inst::Op::Jmp || op == Inst::Op::Br || op == Inst::Op::Switch || op == Inst::Op::Ret;
}

// Calls f with each block name a jump, branch or switch can go to (a std::string&, const when in is), in order; a
// branch or a switch may name one block more than once. Every pass that follows the edges of the graph goes through
// this, so a new kind of block end is added here once.
template <class I, class F>
void forEachSuccessor(I& in, F&& f) {
    if (in.op == Inst::Op::Jmp) {
        f(in.label);
    } else if (in.op == Inst::Op::Br) {
        f(in.label);
        f(in.label2);
    } else if (in.op == Inst::Op::Switch) {
        f(in.label);
        for (auto& l : in.labels) f(l);
    }
}

struct Block {
    std::string name;
    std::vector<Inst> code;
};

struct Function {
    std::string name;
    int params = 0;      // integer-class parameters that arrive in registers (vregs 0..params-1)
    int varIntNamed = -1;  // named integer registers before "...", or -1 when the function is not variadic
    int varFpNamed = 0;    // named float registers before "..."
    bool localSym = false;
    bool weakSym = false;  // an inline function: every file may define it, the linker keeps one
    // The front end's promise that memory is plain: no load is volatile, and no other thread writes what this function
    // reads except across a call. opt/cse.cpp may then merge loads, and opt/licm.cpp move them out of loops.
    bool plainLoads = false;
    std::vector<int> fpParams;       // vreg that receives float parameter register 0, 1, ...
    std::vector<int> fpParamWidths;  // 4 or 8 for each of those
    std::vector<Block> blocks;
};

struct Global {
    std::string name;
    int size = 0;
    bool rodata = false;
    bool localSym = false;  // internal linkage: a static global or a constexpr static member
    bool weakSym = false;   // a vtable of a class defined in a header: one copy kept by the linker
    std::vector<unsigned char> bytes;
    std::string reloc;  // if set, the 8-byte value is the address of this symbol
    std::vector<std::pair<int, std::string>> relocs;  // (byte offset, symbol) 8-byte addresses inside bytes
};

struct Module {
    std::vector<Function> funcs;
    std::vector<Global> globals;
    std::vector<std::string> files;  // the source files SrcPos::file indexes
};

// The IR as text (okay-cc --ir). With positions, each instruction that has one ends
// with "  @file:line:col".
std::string printModule(const Module& m, bool positions = false);

// The optimizer (tools/okaycodegen/opt/): constant folding, constant and copy propagation across blocks (a branch
// that a known constant decides is not followed), simple algebra, dead code and unreachable block removal, jump
// threading, inlining of small functions and loop-invariant code motion. A value that is changed in a loop is not
// treated as a constant. From the integer rules in ISO/IEC 9899, two's-complement wrapping, and the textbook
// dataflow methods named in opt/opt.hpp. Every pass keeps the program's results (a division by a constant zero stays a
// run-time division).
void optimizeModule(Module& m);
// The same at an optimization level: 0 changes nothing, 1 the scalar passes, 2 adds inlining and loop-invariant code
// motion (opt/opt.hpp; the one-argument form is level 2).
void optimizeModule(Module& m, int level);

// Linear scan over rbx, r12–r15, rsi, rdi, and r8–r11. rax, rcx, and rdx stay
// scratch. home[v] is -1 when v stays in its stack slot, otherwise an index into
// that list (0..4 are callee-saved). saved lists the callee-saved indices the
// prologue must preserve. spill and reload name the caller-saved homes to write
// to the stack before a call and to read back after it (integer and float homes
// alike: a selector looks at fhome to tell them apart). Address-taken values stay
// on the stack.
//
// Float registers: a value that any instruction uses as a float (an `fp` operation's
// operand or result, a float argument, parameter or result) is a float value. With a
// FloatPool that is not empty, float values get homes of their own in fhome, from a
// second linear scan over the target's float registers: indexes 0..callee-1 survive a
// call (the ABI's callee-saved float registers; fsaved lists the ones used, for the
// prologue), the next `caller` do not (spilled and reloaded around calls). Each target
// maps the indexes to its registers (x64/select.cpp, arm64/select.cpp). An integer
// instruction that reads or writes a float value moves its bits between the float
// register and an integer one. A function that calls __okay_setjmp keeps its floats on
// the stack (setjmp saves only the integer registers). Linear scan after Poletto and
// Sarkar, "Linear Scan Register Allocation" (1999); the register classes from the
// System V AMD64 psABI 3.2.1, the Microsoft x64 conventions and AAPCS64 5.1.2.
struct FloatPool {
    int callee = 0;  // float homes that survive a call
    int caller = 0;  // float homes that a call destroys
};
struct RegHomes {
    std::vector<int> home;
    std::vector<int> saved;
    std::vector<std::vector<std::vector<int>>> spill;
    std::vector<std::vector<std::vector<int>>> reload;
    std::vector<int> fhome;   // -1, or an index into the target's float registers
    std::vector<int> fsaved;  // callee-saved float indexes the prologue must preserve
    FloatPool pool;
    bool calleeSavedFloat(int index) const { return index >= 0 && index < pool.callee; }
};
RegHomes assignRegs(const Function& f, FloatPool pool = FloatPool());
// Tests turn this off to count stack traffic with every value in its slot (integer and float).
void setAllocateRegisters(bool on);

}  // namespace okaycodegen
