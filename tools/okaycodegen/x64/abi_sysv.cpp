// The System V AMD64 calling convention, written from the System V ABI AMD64 supplement
// (3.2.3 parameter passing, 3.5.7 variable argument lists). These rules were in okay-cc's
// lower.cpp; they moved here unchanged (OkayCodegen stage 1).
#include "x64/abi_sysv.hpp"

namespace okaycodegen {
namespace x64 {

const int kSysvIntArgs[kSysvIntArgRegs] = {Rdi, Rsi, Rdx, Rcx, R8, R9};

namespace {
int memWords(int bytes) { return (bytes + 7) & ~7; }  // memory arguments take whole eightbytes
CallConv::Place inMemory(CallConv::Count& c, int bytes) {
    CallConv::Place p;
    p.memory = true;
    c.mem = (c.mem + 7) & ~7;
    p.memOff = c.mem;
    c.mem += memWords(bytes);
    return p;
}
}  // namespace

CallConv::Place SysvCallConv::placeInt(Count& c, int pieces, int bytes) const {
    // A value that needs more integer registers than are left goes to memory as a whole; later
    // arguments may still take the registers left (3.2.3).
    if (c.ints + pieces > kSysvIntArgRegs) return inMemory(c, bytes);
    Place p;
    p.reg = c.ints;
    c.ints += pieces;
    return p;
}

CallConv::Place SysvCallConv::placeFp(Count& c, int bytes) const {
    if (c.fps >= kSysvFpArgRegs) return inMemory(c, bytes);
    Place p;
    p.reg = c.fps++;
    return p;
}

CallConv::Place SysvCallConv::placeMem(Count& c, int bytes) const { return inMemory(c, bytes); }

// An aggregate larger than two eightbytes has class MEMORY (3.2.3, classification rule 1).
bool SysvCallConv::aggregateInMemory(int size) const { return size > 16; }
int SysvCallConv::aggregatePieces(int size) const { return size > 8 ? 2 : 1; }

const CallConv::VarArgs& SysvCallConv::varArgs() const {
    // va_list is { unsigned gp_offset; unsigned fp_offset; void *overflow_arg_area;
    // void *reg_save_area; }; the save area holds rdi..r9 (48 bytes), then xmm0..xmm7 (16 each).
    static const VarArgs v = [] {
        VarArgs a;
        a.gpOffsetField = 0;
        a.fpOffsetField = 4;
        a.overflowField = 8;
        a.saveAreaField = 16;
        a.saveSize = 176;
        a.gpLimit = 48;
        a.fpLimit = 176;
        a.intSlot = 8;
        a.fpSlot = 16;
        a.memSlot = 8;
        return a;
    }();
    return v;
}

const SysvCallConv& sysv() {
    static const SysvCallConv cc;
    return cc;
}

}  // namespace x64
}  // namespace okaycodegen
