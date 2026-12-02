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
        Sqrt  // fp: dst = the square root of a, rounded as IEEE 754 requires (SQRTSD / SQRTSS)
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
    std::string func;
    // A call's arguments, by class, as the target's calling convention placed them while the
    // front end lowered the call (ir/abi.hpp; x64/abi_sysv for x86-64 System V):
    std::vector<Operand> args;      // integer class, in register order
    std::vector<Operand> memArgs;   // memory class: the outgoing argument area, low address first, 8-byte words
    std::vector<Operand> fpArgs;    // float class, in float register order
    std::vector<int> fpWidths;      // 4 or 8 for each float argument
    bool variadic = false;          // the callee takes "..." (System V: al holds the float register count)
    SrcPos pos;
};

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
// to the stack before a call and to read back after it. Address-taken values and
// floating-point values stay on the stack.
struct RegHomes {
    std::vector<int> home;
    std::vector<int> saved;
    std::vector<std::vector<std::vector<int>>> spill;
    std::vector<std::vector<std::vector<int>>> reload;
};
RegHomes assignRegs(const Function& f);

// Tests turn this off to count stack traffic with every value in its slot.
void setAllocateRegisters(bool on);

}  // namespace okaycodegen
