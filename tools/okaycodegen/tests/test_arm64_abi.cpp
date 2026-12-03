// The AAPCS64 calling convention behind the CallConv interface, against the rules of "Procedure Call
// Standard for the Arm 64-bit Architecture" (AAPCS64), section 6 parameter passing: eight integer
// registers x0-x7 (NGRN) and eight float registers v0-v7 (NSRN); an argument that does not fit in the
// registers left goes to the stack and sets the counter to 8, so later arguments of that class go
// to the stack too (rules C.8 to C.12 and the NSRN rule C.2); a composite over 16 bytes is copied by
// the caller and its address passed; a struct result in memory is addressed through x8.
#include "check.hpp"

#include "arm64/abi_aapcs64.hpp"
#include "x64/abi_sysv.hpp"

using namespace okaycodegen;
using okaycodegen_test::check;

int main() {
    const CallConv& cc = arm64::aapcs64();
    {
        CallConv::Count c;
        bool regs = true;
        for (int i = 0; i < 8; ++i) {
            CallConv::Place p = cc.placeInt(c, 1, 8);
            regs = regs && !p.memory && p.reg == i;
        }
        check("eight integer registers", regs && c.ints == 8);
        CallConv::Place ninth = cc.placeInt(c, 1, 8);
        check("ninth integer on the stack at 0", ninth.memory && ninth.memOff == 0 && c.mem == 8);
        CallConv::Place tenth = cc.placeInt(c, 1, 4);
        check("tenth integer in the next eightbyte", tenth.memory && tenth.memOff == 8 && c.mem == 16);
    }
    {
        // Seven integers, then a two-register struct: only one register is left, so the struct goes
        // to the stack AND the counter becomes 8 (unlike System V): the next integer is on the stack.
        CallConv::Count c;
        for (int i = 0; i < 7; ++i) cc.placeInt(c, 1, 8);
        CallConv::Place pair = cc.placeInt(c, 2, 16);
        CallConv::Place next = cc.placeInt(c, 1, 8);
        check("pair to the stack", pair.memory && pair.memOff == 0 && c.mem == 24);
        check("later integer also on the stack", next.memory && next.memOff == 16 && c.ints == 8);
    }
    {
        // Two-register struct that does fit: x2 and x3.
        CallConv::Count c;
        cc.placeInt(c, 1, 8);
        cc.placeInt(c, 1, 8);
        CallConv::Place pair = cc.placeInt(c, 2, 16);
        check("pair in x2 and x3", !pair.memory && pair.reg == 2 && c.ints == 4);
    }
    {
        CallConv::Count c;
        bool regs = true;
        for (int i = 0; i < 8; ++i) regs = regs && cc.placeFp(c, 8).reg == i;
        CallConv::Place ninth = cc.placeFp(c, 8);
        CallConv::Place tenth = cc.placeFp(c, 4);
        check("eight float registers, then the stack", regs && ninth.memory && ninth.memOff == 0 && tenth.memory &&
                                                              tenth.memOff == 8 && c.fps == 8);
        CallConv::Place integer = cc.placeInt(c, 1, 8);
        check("float arguments do not use up integer registers", !integer.memory && integer.reg == 0);
        CallConv::Place big = cc.placeMem(c, 20);
        check("a 20-byte memory argument takes 24 bytes", big.memory && big.memOff == 16 && c.mem == 40);
    }
    check("aggregates up to 16 bytes in registers", !cc.aggregateInMemory(16) && cc.aggregateInMemory(17));
    check("larger ones are copied and passed by address", cc.aggregateByReference(24) && !cc.aggregateByReference(16) && !x64::sysv().aggregateByReference(24) && x64::sysv().hiddenResultReg() < 0);
    check("one or two pieces", cc.aggregatePieces(8) == 1 && cc.aggregatePieces(9) == 2 && cc.aggregatePieces(16) == 2);
    check("result pointer in x8, no argument register used", cc.hiddenResultRegs() == 0 && cc.hiddenResultReg() == arm64::X8);
    check("stack arguments at x29+16", cc.memArgBase() == 16);
    const CallConv::VarArgs& va = cc.varArgs();
    // va_list: void *__stack (0); void *__gr_top (8); void *__vr_top (16); int __gr_offs (24); int __vr_offs (28).
    check("va_list fields 0, 8, 16, 24, 28", va.overflowField == 0 && va.saveAreaField == 8 && va.vrTopField == 16 &&
                                                va.gpOffsetField == 24 && va.fpOffsetField == 28);
    check("offsets count up to 0", va.negativeOffsets && va.gpLimit == 0 && va.fpLimit == 0);
    check("save area 8*8 + 8*16 = 192", va.intSlot == 8 && va.fpSlot == 16 && va.saveSize == 8 * 8 + 8 * 16);
    check("argument registers x0 to x7", arm64::kAapcsIntArgs[0] == arm64::X0 && arm64::kAapcsIntArgs[7] == arm64::X7);
    check("callee-saved x19 to x28 only", !arm64::calleeSaved(18) && arm64::calleeSaved(19) && arm64::calleeSaved(28) &&
                                              !arm64::calleeSaved(29) && !arm64::calleeSaved(9));
    check("16-byte stack alignment", arm64::alignStack(0) == 0 && arm64::alignStack(1) == 16 && arm64::alignStack(16) == 16 &&
                                         arm64::alignStack(24) == 32);
    return okaycodegen_test::finish("arm64 abi");
}
