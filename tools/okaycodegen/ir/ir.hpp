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
        Switch,
        // A SIMD vector operation (design note 61): `vop` says which (VecOp below). A vector is 16 bytes in one register
        // of the float class; `extra` is the lane width in bytes (1, 2, 4 or 8), `fp` says the lanes are floats and `uns`
        // that integer lanes are unsigned.
        Vec,
        // A branch-free choice (the Faster-Than-Cpp plan, item S1): dst = (a != 0) ? b : args[0], all 8 bytes, integer
        // registers (a float value's bits move as they are). Made by opt/select.cpp from a small if or if-else; the
        // targets use a conditional move (x86-64 CMOVcc, Intel SDM vol. 2; AArch64 CSEL, Arm ARM C6.2). Pure: b and
        // args[0] are both computed first, so neither may fault.
        Select,
        // A bit operation or an overflow test on whole numbers (OkayScript design note 116): which one is bitOp(in)
        // (BitOp below), kept with the width in `extra` (makeBitExtra), so every pass that compares `extra` tells
        // them apart. All 8 bytes of a (and b), except the rotates of width 4. Pure: it only writes dst.
        Bit
    } op = Op::Mov;
    enum class BitOp {
        Popcnt,  // dst = how many bits of a are 1 (0 to 64)
        Clz,     // dst = how many 0 bits are above a's highest 1 bit; 64 for 0
        Ctz,     // dst = how many 0 bits are below a's lowest 1 bit; 64 for 0
        Bswap,   // dst = a's 8 bytes in the opposite order
        Rotl,    // dst = a turned left by b bits (b taken mod the width): width 8, or 4 (a's low 32 bits; dst's upper
        Rotr,    //       half is 0); Rotr the same to the right
        AddOv,   // dst = 1 when a + b does not fit 64 bits (signed, or unsigned with `uns`), else 0
        SubOv,   // dst = 1 when a - b does not fit
        MulOv    // dst = 1 when a * b does not fit
    };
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
    // An integer Add, Sub, And, Or, Xor or Mul whose result is kept as its low 32 bits, zero-extended (x64 selection
    // folds "op t, a, b; mov.u32 d, t" into one 32-bit instruction when nothing else reads t).
    bool low32 = false;
    // A LeaSym of a thread-local symbol (Global::tls): the address of the running thread's own copy of it. The ELF
    // writers reach it through the initial-exec model (System V AMD64 psABI and ELF for the Arm 64-bit Architecture, the
    // TLS relocations; Drepper, "ELF Handling For Thread-Local Storage"), the COFF writer through _tls_index and the
    // thread's TLS array (PE/COFF specification, "The .tls Section"). Only in objects a C library's loader starts.
    bool tls = false;
    // Set only inside x64 instruction selection (x64/select.cpp foldAddresses, on its own copy of the function): a Load
    // or Store whose address is a + disp, plus args[0] * scale when scale is above 0 (an x86-64 base + index * scale +
    // displacement operand). The optimizer and the other targets never see them.
    int scale = 0;
    int disp = 0;
    SrcPos pos;
    // Op::Vec (design note 61): the operation, a lane number (Extract, Insert) and the lanes a Shuffle picks.
    enum class VecOp {
        Load,      // dst = the 16 bytes at address a (any alignment)
        Store,     // the 16 bytes at address a = vector b
        Mov,       // dst = a
        Zero,      // dst = every bit 0
        Splat,     // dst = every lane the scalar a (a float value when fp, else an integer or a constant)
        Lanes,     // dst = lane i the scalar args[i]
        Extract,   // dst = lane `lane` of a: a scalar (an integer sign- or zero-extended to 64 bits as `uns` says)
        Insert,    // dst = a with lane `lane` set to the scalar b
        Add, Sub, Mul, Div,  // lane by lane; integer lanes wrap (two's complement); Div only for float lanes
        Min, Max,  // lane by lane: Min is (a < b ? a : b), Max is (a > b ? a : b), also for float lanes (NaN: b)
        And, Or, Xor,
        AndNot,    // dst = a & ~b
        Not, Neg, Abs, Sqrt,  // of a; Sqrt only for float lanes; Abs of the most negative integer is itself
        Eq, Ne, Lt, Le, Gt, Ge,  // dst = per lane all bits 1 where `a op b` holds, else 0 (an integer mask)
        Shl, Shr,  // dst = a's lanes shifted by the scalar b (0 to the lane's bits - 1); Shr is arithmetic unless uns
        Shuffle,   // dst lane i = pick[i] < n ? a[pick[i]] : b[pick[i] - n], n the lane count
        Sum,       // dst = the scalar sum of a's lanes: floats as (l0 + l1) + (l2 + l3), integers wrapping
        Any, All,  // dst = 1 when some lane of a (every lane) is not 0, else 0
        ToFloat,   // dst = a's integer lanes (signed, or unsigned with uns) as floats of the same width, rounded
        ToInt      // dst = a's float lanes truncated to signed integers of the same width; saturating, NaN gives 0
    };
    VecOp vop = VecOp::Mov;
    int lane = 0;
    std::vector<int> pick;
};

// Op::Bit helpers. foldBit: the value for constant operands (the same on every target), for the optimizer's folding.
inline int makeBitExtra(Inst::BitOp k, int width = 8) { return static_cast<int>(k) * 16 + width; }
inline Inst::BitOp bitOp(const Inst& in) { return static_cast<Inst::BitOp>(in.extra >> 4); }
inline int bitWidth(const Inst& in) { return in.extra & 15; }
inline bool bitUnary(Inst::BitOp k) {
    return k == Inst::BitOp::Popcnt || k == Inst::BitOp::Clz || k == Inst::BitOp::Ctz || k == Inst::BitOp::Bswap;
}
inline const char* bitOpName(Inst::BitOp k) {
    switch (k) {
    case Inst::BitOp::Popcnt: return "popcnt";
    case Inst::BitOp::Clz: return "clz";
    case Inst::BitOp::Ctz: return "ctz";
    case Inst::BitOp::Bswap: return "bswap";
    case Inst::BitOp::Rotl: return "rotl";
    case Inst::BitOp::Rotr: return "rotr";
    case Inst::BitOp::AddOv: return "addov";
    case Inst::BitOp::SubOv: return "subov";
    case Inst::BitOp::MulOv: return "mulov";
    }
    return "?";
}
inline std::uint64_t foldBit(const Inst& in, std::uint64_t a, std::uint64_t b) {
    const std::int64_t sa = static_cast<std::int64_t>(a), sb = static_cast<std::int64_t>(b);
    switch (bitOp(in)) {
    case Inst::BitOp::Popcnt: {
        std::uint64_t n = 0;
        for (; a != 0; a &= a - 1) ++n;
        return n;
    }
    case Inst::BitOp::Clz: {
        std::uint64_t n = 0;
        for (std::uint64_t top = std::uint64_t{1} << 63; n < 64 && !(a & top); a <<= 1) ++n;
        return n;
    }
    case Inst::BitOp::Ctz: {
        std::uint64_t n = 0;
        for (; n < 64 && !(a & 1); a >>= 1) ++n;
        return n;
    }
    case Inst::BitOp::Bswap: {
        std::uint64_t r = 0;
        for (int i = 0; i < 8; ++i) r = (r << 8) | ((a >> (8 * i)) & 0xff);
        return r;
    }
    case Inst::BitOp::Rotl:
    case Inst::BitOp::Rotr: {
        const bool left = bitOp(in) == Inst::BitOp::Rotl;
        if (bitWidth(in) == 4) {
            const std::uint32_t x = static_cast<std::uint32_t>(a);
            const unsigned n = static_cast<unsigned>(b & 31);
            if (n == 0) return x;
            return left ? static_cast<std::uint32_t>((x << n) | (x >> (32 - n))) : static_cast<std::uint32_t>((x >> n) | (x << (32 - n)));
        }
        const unsigned n = static_cast<unsigned>(b & 63);
        if (n == 0) return a;
        return left ? (a << n) | (a >> (64 - n)) : (a >> n) | (a << (64 - n));
    }
    case Inst::BitOp::AddOv:
        if (in.uns) return a + b < a;
        return ((sa >= 0) == (sb >= 0)) && ((static_cast<std::int64_t>(a + b) >= 0) != (sa >= 0));
    case Inst::BitOp::SubOv:
        if (in.uns) return a < b;
        return ((sa >= 0) != (sb >= 0)) && ((static_cast<std::int64_t>(a - b) >= 0) != (sa >= 0));
    case Inst::BitOp::MulOv:
        if (a == 0 || b == 0) return 0;
        if (in.uns) return (a * b) / a != b;
        if (sa == -1) return sb == INT64_MIN;
        if (sb == -1) return sa == INT64_MIN;
        return static_cast<std::int64_t>(a * b) / sb != sa;
    }
    return 0;
}

// Op::Vec helpers (design note 61). vecResult: the instruction's dst is a vector (not a scalar). forVecOperands: calls
// fn(Operand&) with each operand that is read as a vector (a scalar operand, such as an address, a lane value or a shift
// count, is not one). vectorRegs: the registers of f that hold vectors (1), from every instruction that writes or reads
// one as a vector; the allocator gives them float-class homes that keep all 16 bytes, and the selectors spill them
// whole.
inline bool vecResult(const Inst& in) {
    if (in.op != Inst::Op::Vec) return false;
    switch (in.vop) {
    case Inst::VecOp::Store: case Inst::VecOp::Extract: case Inst::VecOp::Sum: case Inst::VecOp::Any:
    case Inst::VecOp::All:
        return false;
    default:
        return true;
    }
}
template <class I, class F>
void forVecOperands(I& in, F&& fn) {
    if (in.op != Inst::Op::Vec) return;
    switch (in.vop) {
    case Inst::VecOp::Load: case Inst::VecOp::Zero: case Inst::VecOp::Splat: case Inst::VecOp::Lanes:
        return;
    case Inst::VecOp::Store:
        fn(in.b);
        return;
    case Inst::VecOp::Mov: case Inst::VecOp::Extract: case Inst::VecOp::Insert: case Inst::VecOp::Not:
    case Inst::VecOp::Neg: case Inst::VecOp::Abs: case Inst::VecOp::Sqrt: case Inst::VecOp::Shl: case Inst::VecOp::Shr:
    case Inst::VecOp::Sum: case Inst::VecOp::Any: case Inst::VecOp::All: case Inst::VecOp::ToFloat:
    case Inst::VecOp::ToInt:
        fn(in.a);
        return;
    case Inst::VecOp::Shuffle:
        fn(in.a);
        if (in.b.kind == Operand::Kind::Reg) fn(in.b);
        return;
    default:  // the two-operand lane operations and compares
        fn(in.a);
        fn(in.b);
        return;
    }
}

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

// Debug information for outside debuggers (DWARF .debug_info, obj/debug_info.hpp): the types of the source language and
// the named variables of each function, filled by a front end. Nothing here changes the code: a selector only reads it
// to say where each variable lives. Written from the DWARF 5 standard (sections 5.1 to 5.7: base, structure, union,
// enumeration, array and pointer types; 4.1: variables and parameters).
struct DebugType {
    enum class Kind { Base, Struct, Union, Enum, Array, Pointer } kind = Kind::Base;
    std::string name;
    int size = 0;
    int encoding = 0;  // Base: a DW_ATE_ value (DWARF 5 table 7.11)
    int elem = -1;     // Array, Pointer: the element's type (-1: void); Enum: the type of its values
    long long count = 0;  // Array: the number of elements
    struct Member {
        std::string name;
        int type = -1;
        int offset = 0;
    };
    std::vector<Member> members;  // Struct, Union
    std::vector<std::pair<std::string, std::int64_t>> enumerators;  // Enum
};
struct DebugVar {
    std::string name;
    int type = -1;          // index into Module::debugTypes
    int reg = -1;           // the value that holds it
    bool indirect = false;  // `reg` holds the variable's address (a struct, an array, a `ref` parameter ...)
    bool param = false;
    int line = 0;
};

struct Function {
    std::string name;
    int params = 0;      // integer-class parameters that arrive in registers (vregs 0..params-1)
    int varIntNamed = -1;  // named integer registers before "...", or -1 when the function is not variadic
    int varFpNamed = 0;    // named float registers before "..."
    bool localSym = false;
    bool weakSym = false;  // an inline function: every file may define it, the linker keeps one
    // A global symbol seen only inside the program or shared library it is linked into (ELF STV_HIDDEN, gABI "Symbol
    // Visibility"): other objects of the same link call it directly, and a shared library does not export it.
    bool hiddenSym = false;
    // The front end's promise that memory is plain: no load is volatile, and no other thread writes what this function
    // reads except across a call. opt/cse.cpp may then merge loads, and opt/licm.cpp move them out of loops.
    bool plainLoads = false;
    std::vector<int> fpParams;       // vreg that receives float parameter register 0, 1, ...
    std::vector<int> fpParamWidths;  // 4 or 8 for each of those
    std::vector<Block> blocks;
    // For debuggers only (DebugVar above): the source's name of the function and its variables.
    std::string debugName;
    int debugFile = -1;
    int debugLine = 0;
    std::vector<DebugVar> debugVars;
    int debugResult = -1;  // the result's type (index into Module::debugTypes), -1 for none or not known
    // A build for debugging (no optimization): every named variable's value stays in its home until the function's last
    // instruction (assignRegs), so a debugger can read a parameter or local after its last use instead of "optimized out".
    bool debugKeepVars = false;
};

struct Global {
    std::string name;
    int size = 0;
    bool rodata = false;
    bool localSym = false;  // internal linkage: a static global or a constexpr static member
    bool weakSym = false;   // a vtable of a class defined in a header: one copy kept by the linker
    bool hiddenSym = false;  // as Function::hiddenSym
    // Thread-local (an object's .tdata, or COFF .tls$): every thread has its own copy, starting as `bytes` (and relocs);
    // reached only through a LeaSym with Inst::tls. An executable OkayCodegen writes has none (it has no loader that
    // makes the copies).
    bool tls = false;
    std::vector<unsigned char> bytes;
    std::string reloc;  // if set, the 8-byte value is the address of this symbol
    std::vector<std::pair<int, std::string>> relocs;  // (byte offset, symbol) 8-byte addresses inside bytes
};

// The values that hold a vector (a Vec instruction's vector result or operand): 1 each, else 0. Indexed by value.
std::vector<char> vectorRegs(const Function& f);

struct Module {
    std::vector<Function> funcs;
    std::vector<Global> globals;
    std::vector<std::string> files;  // the source files SrcPos::file indexes
    // Names this module uses and does not define that another object of the same program or shared library defines
    // with hiddenSym (OkayScript's shared runtime, design note 78). An ELF object lists them as undefined STV_HIDDEN
    // symbols and reaches their data directly instead of through the GOT.
    std::vector<std::string> hiddenRefs;
    std::vector<DebugType> debugTypes;  // the types DebugVar::type indexes (for debuggers only)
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

// Compile-time report (design note 115): when the environment variable OKAYCODEGEN_TIME is set (to anything), each
// PhaseClock prints "time: NAME N.NNN s" to standard error when it ends, so a slow build shows where its time went.
// Off, a PhaseClock reads no clock. Our own counters, not another project's profiler (CLAUDE.md rule 19a).
bool phaseTimesOn();
class PhaseClock {
public:
    explicit PhaseClock(const char* name);
    ~PhaseClock();
    PhaseClock(const PhaseClock&) = delete;
    PhaseClock& operator=(const PhaseClock&) = delete;

private:
    const char* name_;
    long long start_ = 0;  // nanoseconds, steady clock
};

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
    // Whether a callee-saved float home keeps all 16 bytes across a call (Microsoft x64: xmm6-xmm15), so a vector value
    // (design note 61) may live there across calls; AAPCS64 keeps only the low 64 bits of v8-v15.
    bool calleeKeepsVectors = true;
};
struct RegHomes {
    std::vector<int> home;
    std::vector<int> saved;
    std::vector<std::vector<std::vector<int>>> spill;
    std::vector<std::vector<std::vector<int>>> reload;
    std::vector<int> fhome;   // -1, or an index into the target's float registers
    std::vector<int> fsaved;  // callee-saved float indexes the prologue must preserve
    std::vector<char> vec;    // 1 for a register that holds a 16-byte vector (vectorRegs): spilled and kept whole
    FloatPool pool;
    // Each value's live interval in the function's instructions counted from 0 in block order (-2: never used): its
    // home register holds it only there (debug information, obj/debug_info.hpp).
    std::vector<int> liveBegin, liveEnd;
    bool calleeSavedFloat(int index) const { return index >= 0 && index < pool.callee; }
};
RegHomes assignRegs(const Function& f, FloatPool pool = FloatPool());
// Tests turn this off to count stack traffic with every value in its slot (integer and float).
void setAllocateRegisters(bool on);

}  // namespace okaycodegen
