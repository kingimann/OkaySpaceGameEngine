// The System V AMD64 calling convention behind the CallConv interface, against the rules of the
// psABI's 3.2.3 (six integer registers, eight SSE registers, aggregates over 16 bytes in memory,
// a value that does not fit in the registers left goes to memory whole) and 3.5.7 (va_list).
#include "check.hpp"

#include "x64/abi_sysv.hpp"

using namespace okaycodegen;
using okaycodegen_test::check;

int main() {
    const CallConv& cc = x64::sysv();
    {
        CallConv::Count c;
        bool regs = true;
        for (int i = 0; i < 6; ++i) {
            CallConv::Place p = cc.placeInt(c, 1, 8);
            regs = regs && !p.memory && p.reg == i;
        }
        check("six integer registers", regs && c.ints == 6);
        CallConv::Place seventh = cc.placeInt(c, 1, 8);
        check("seventh integer in memory at 0", seventh.memory && seventh.memOff == 0 && c.mem == 8);
        CallConv::Place eighth = cc.placeInt(c, 1, 4);
        check("eighth integer in the next eightbyte", eighth.memory && eighth.memOff == 8 && c.mem == 16);
    }
    {
        // Five integers, then a 16-byte struct (two pieces): it does not fit in the one register left,
        // so it goes to memory whole and the next integer still takes r9.
        CallConv::Count c;
        for (int i = 0; i < 5; ++i) cc.placeInt(c, 1, 8);
        CallConv::Place pair = cc.placeInt(c, 2, 16);
        CallConv::Place next = cc.placeInt(c, 1, 8);
        check("pair to memory, next to a register", pair.memory && pair.memOff == 0 && c.mem == 16 &&
                                                         !next.memory && next.reg == 5);
    }
    {
        CallConv::Count c;
        bool regs = true;
        for (int i = 0; i < 8; ++i) regs = regs && cc.placeFp(c, 8).reg == i;
        CallConv::Place ninth = cc.placeFp(c, 8);
        check("eight float registers, the ninth in memory", regs && ninth.memory && ninth.memOff == 0 && c.ints == 0);
        CallConv::Place big = cc.placeMem(c, 20);
        check("a 20-byte struct takes 24 bytes of memory", big.memory && big.memOff == 8 && c.mem == 32);
    }
    check("aggregates up to 16 bytes in registers", !cc.aggregateInMemory(16) && cc.aggregateInMemory(17));
    check("one or two pieces", cc.aggregatePieces(8) == 1 && cc.aggregatePieces(9) == 2 && cc.aggregatePieces(16) == 2);
    check("hidden result pointer, memory arguments at rbp+16", cc.hiddenResultRegs() == 1 && cc.memArgBase() == 16);
    const CallConv::VarArgs& va = cc.varArgs();
    check("va_list fields 0, 4, 8, 16", va.gpOffsetField == 0 && va.fpOffsetField == 4 && va.overflowField == 8 &&
                                           va.saveAreaField == 16);
    check("register save area 6*8 + 8*16 = 176", va.gpLimit == 6 * va.intSlot && va.fpLimit == va.gpLimit + 8 * va.fpSlot &&
                                                      va.saveSize == 176);
    check("argument registers rdi rsi rdx rcx r8 r9",
          x64::kSysvIntArgs[0] == x64::Rdi && x64::kSysvIntArgs[1] == x64::Rsi && x64::kSysvIntArgs[2] == x64::Rdx &&
              x64::kSysvIntArgs[3] == x64::Rcx && x64::kSysvIntArgs[4] == x64::R8 && x64::kSysvIntArgs[5] == x64::R9);
    return okaycodegen_test::finish("abi");
}
