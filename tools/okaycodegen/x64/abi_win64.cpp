// The Microsoft x64 calling convention, written from Microsoft's public documentation ("x64 calling
// convention", "x64 stack usage", "Parameter passing", "Return values", "Varargs", "Register
// volatility and preservation" on Microsoft Learn). No code or test from any other project.
#include "x64/abi_win64.hpp"

namespace okaycodegen {
namespace x64 {

namespace {
// The next argument by position: a register while one of the four is left, else an 8-byte slot of the
// memory area (every argument, whatever its size, takes one slot; larger ones travel by pointer).
CallConv::Place byPosition(CallConv::Count& c) {
    CallConv::Place p;
    int position = c.ints;
    if (position < kWin64IntArgRegs) {
        p.reg = position;
    } else {
        p.memory = true;
        p.memOff = c.mem;
        c.mem += 8;
    }
    c.ints = position + 1;
    c.fps = position + 1;
    return p;
}
}  // namespace

CallConv::Place Win64CallConv::placeInt(Count& c, int, int) const { return byPosition(c); }
CallConv::Place Win64CallConv::placeFp(Count& c, int) const { return byPosition(c); }
// A struct that does not fit a register travels as a pointer to a copy, which is an integer argument.
CallConv::Place Win64CallConv::placeMem(Count& c, int) const { return byPosition(c); }

// Nothing is copied into the argument area (a pointer to the copy is passed instead), and one register at most is used.
bool Win64CallConv::aggregateInMemory(int) const { return false; }
int Win64CallConv::aggregatePieces(int) const { return 1; }
bool Win64CallConv::aggregateByReference(int size) const { return !(size == 1 || size == 2 || size == 4 || size == 8); }
bool Win64CallConv::aggregateResultInMemory(int size) const { return aggregateByReference(size); }

const CallConv::VarArgs& Win64CallConv::varArgs() const {
    static const VarArgs v = [] {
        VarArgs a;  // no va_list fields: the list is one pointer
        a.saveSize = kWin64ShadowBytes;  // rcx, rdx, r8, r9 stored into the shadow space
        a.gpLimit = kWin64ShadowBytes;
        a.fpLimit = kWin64ShadowBytes;
        a.intSlot = 8;
        a.fpSlot = 8;  // a float in a variadic call is also passed in the integer register of its position
        a.memSlot = 8;
        return a;
    }();
    return v;
}

const Win64CallConv& win64() {
    static const Win64CallConv cc;
    return cc;
}

bool win64CalleeSaved(int reg) {
    switch (reg) {
    case Rbx:
    case Rbp:
    case Rdi:
    case Rsi:
    case Rsp:
    case R12:
    case R13:
    case R14:
    case R15:
        return true;
    default:
        return false;
    }
}

}  // namespace x64
}  // namespace okaycodegen
