#pragma once

namespace okaycodegen {

// A target's calling convention, as a front end needs it while it lowers a call or a
// function's entry to the IR. The front end asks it where each argument goes; the IR
// then holds the answer by class (Inst::args, memArgs, fpArgs; Function::params,
// fpParams), and the target's instruction selection puts those in its registers.
// One implementation per target ABI: x64/abi_sysv.hpp (System V AMD64, Linux),
// x64/abi_win64.hpp (Microsoft x64, Windows); AAPCS64 later
// (docs/scripting/okayscript_systems_design.md 6.2).
class CallConv {
public:
    virtual ~CallConv() = default;

    // How many of one call's arguments, or one function's parameters, are placed so far.
    struct Count {
        int ints = 0;  // integer registers used
        int fps = 0;   // float registers used
        int mem = 0;   // bytes of the memory argument area used
    };
    // Where one argument goes. memory: in the argument area at memOff (from its start);
    // otherwise in integer or float register `reg` (and the next ones for a piece more).
    struct Place {
        bool memory = false;
        int reg = -1;
        int memOff = 0;
    };

    // An integer-class argument of `pieces` registers (1 or 2), or `bytes` of the memory area
    // when they do not all fit.
    virtual Place placeInt(Count& c, int pieces, int bytes) const = 0;
    // A float or double.
    virtual Place placeFp(Count& c, int bytes) const = 0;
    // An argument that always travels in memory (a large struct).
    virtual Place placeMem(Count& c, int bytes) const = 0;

    // A struct or union of `size` bytes: passed (and returned) in memory, or in
    // aggregatePieces registers.
    virtual bool aggregateInMemory(int size) const = 0;
    virtual int aggregatePieces(int size) const = 0;
    // A struct or union of `size` bytes that is passed as a pointer to a copy the caller makes (an
    // integer-class argument), not in registers or in the memory area. System V: never (it copies
    // the struct into the memory area instead); Windows x64: every size but 1, 2, 4 and 8.
    virtual bool aggregateByReference(int /*size*/) const { return false; }
    // A struct result of `size` bytes returned through the hidden pointer (not in rax / rax:rdx).
    virtual bool aggregateResultInMemory(int size) const { return aggregateInMemory(size); }
    // Bytes the caller reserves just below its memory arguments for the callee's use (the Windows x64
    // "shadow space" of the four register arguments); 0 where the ABI has none.
    virtual int shadowBytes() const { return 0; }
    // A struct result returned in memory: the caller passes its address as a hidden first
    // integer argument; this many integer registers are taken by it.
    virtual int hiddenResultRegs() const = 0;
    // In the callee: where the memory arguments start, from the frame pointer.
    virtual int memArgBase() const = 0;

    // The layout of va_list and of the register save area of a variadic function.
    struct VarArgs {
        int gpOffsetField = 0;    // va_list field: next integer register's offset into the save area
        int fpOffsetField = 0;    // va_list field: next float register's offset into the save area
        int overflowField = 0;    // va_list field: next memory argument
        int saveAreaField = 0;    // va_list field: the save area
        int saveSize = 0;         // bytes of the save area
        int gpLimit = 0;          // gp offset at which the integer registers are used up
        int fpLimit = 0;          // fp offset at which the float registers are used up
        int intSlot = 0;          // bytes per integer register in the save area
        int fpSlot = 0;           // bytes per float register in the save area
        int memSlot = 0;          // bytes per memory argument word
    };
    virtual const VarArgs& varArgs() const = 0;
};

}  // namespace okaycodegen
