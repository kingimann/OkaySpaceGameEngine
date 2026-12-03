#pragma once

#include "arm64/encode.hpp"
#include "ir/abi.hpp"

namespace okaycodegen {
namespace arm64 {

// The AAPCS64 calling convention (Procedure Call Standard for the Arm 64-bit Architecture,
// section 6 parameter passing, section 8.1 variable argument lists) behind the CallConv
// interface: eight integer registers x0-x7, eight float registers v0-v7, a value that does not
// fit goes to the stack and then no later argument of its class uses a register, a struct of up
// to 16 bytes travels in one or two integer registers and a larger one is copied by the caller
// and passed by address, a struct result in memory is addressed through x8. Not handled: a
// homogeneous floating-point aggregate (up to four floats or doubles, passed in float registers)
// and a 16-byte-aligned argument (the IR has neither).
class Aapcs64CallConv final : public CallConv {
public:
    Place placeInt(Count& c, int pieces, int bytes) const override;
    Place placeFp(Count& c, int bytes) const override;
    Place placeMem(Count& c, int bytes) const override;
    bool aggregateInMemory(int size) const override;
    int aggregatePieces(int size) const override;
    bool aggregateByReference(int size) const override { return aggregateInMemory(size); }
    int hiddenResultRegs() const override { return 0; }
    int hiddenResultReg() const override { return X8; }
    int memArgBase() const override { return 16; }  // past the saved x29 and x30
    const VarArgs& varArgs() const override;
};

const Aapcs64CallConv& aapcs64();

constexpr int kAapcsIntArgRegs = 8;
constexpr int kAapcsFpArgRegs = 8;  // v0-v7
extern const int kAapcsIntArgs[kAapcsIntArgRegs];

// x19-x28 are callee-saved (x29, x30 are saved by the prologue; x16, x17 are scratch).
constexpr bool calleeSaved(int reg) { return reg >= 19 && reg <= 28; }
// The stack pointer stays 16-byte aligned at every call and return.
constexpr int alignStack(int bytes) { return (bytes + 15) & ~15; }

}  // namespace arm64
}  // namespace okaycodegen
