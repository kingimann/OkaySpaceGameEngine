// The AAPCS64 calling convention, written from "Procedure Call Standard for the Arm 64-bit
// Architecture" (AAPCS64): 6.4 parameter passing (stage C rules; NGRN and NSRN count the registers
// used, NSAA the stack), 8.1 the va_list type.
#include "arm64/abi_aapcs64.hpp"

namespace okaycodegen {
namespace arm64 {

const int kAapcsIntArgs[kAapcsIntArgRegs] = {X0, X1, X2, X3, X4, X5, X6, X7};

namespace {
// A stack argument takes whole eightbytes at the next 8-byte boundary (sizes round up to a
// multiple of 8; every type the IR has needs at most 8-byte alignment).
CallConv::Place onStack(CallConv::Count& c, int bytes) {
    CallConv::Place p;
    p.memory = true;
    c.mem = (c.mem + 7) & ~7;
    p.memOff = c.mem;
    c.mem += (bytes + 7) & ~7;
    return p;
}
}  // namespace

CallConv::Place Aapcs64CallConv::placeInt(Count& c, int pieces, int bytes) const {
    // It goes to x[NGRN] (and the next) if enough registers are left; otherwise NGRN is set to 8
    // and the value goes to the stack as a whole, so no later integer argument takes a register.
    if (c.ints + pieces > kAapcsIntArgRegs) {
        c.ints = kAapcsIntArgRegs;
        return onStack(c, bytes);
    }
    Place p;
    p.reg = c.ints;
    c.ints += pieces;
    return p;
}

CallConv::Place Aapcs64CallConv::placeFp(Count& c, int bytes) const {
    // v[NSRN] if NSRN < 8; otherwise NSRN is set to 8 and the value goes to the stack.
    if (c.fps >= kAapcsFpArgRegs) {
        c.fps = kAapcsFpArgRegs;
        return onStack(c, bytes);
    }
    Place p;
    p.reg = c.fps++;
    return p;
}

CallConv::Place Aapcs64CallConv::placeMem(Count& c, int bytes) const { return onStack(c, bytes); }

// A composite larger than 16 bytes is copied by the caller and replaced by its address.
bool Aapcs64CallConv::aggregateInMemory(int size) const { return size > 16; }
int Aapcs64CallConv::aggregatePieces(int size) const { return size > 8 ? 2 : 1; }

const CallConv::VarArgs& Aapcs64CallConv::varArgs() const {
    // va_list is { void *__stack; void *__gr_top; void *__vr_top; int __gr_offs; int __vr_offs; }
    // (32 bytes). Our save area holds x0-x7 (64 bytes) then q0-q7 (128): __gr_top is the end of
    // the first part, __vr_top the end of the second; __gr_offs starts at -(8 - named) * 8 and
    // __vr_offs at -(8 - named) * 16, and both count up to 0.
    static const VarArgs v = [] {
        VarArgs a;
        a.gpOffsetField = 24;
        a.fpOffsetField = 28;
        a.overflowField = 0;
        a.saveAreaField = 8;
        a.vrTopField = 16;
        a.negativeOffsets = true;
        a.saveSize = 8 * 8 + 8 * 16;
        a.gpLimit = 0;
        a.fpLimit = 0;
        a.intSlot = 8;
        a.fpSlot = 16;
        a.memSlot = 8;
        return a;
    }();
    return v;
}

const Aapcs64CallConv& aapcs64() {
    static const Aapcs64CallConv cc;
    return cc;
}

}  // namespace arm64
}  // namespace okaycodegen
