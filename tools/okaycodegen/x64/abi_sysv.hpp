#pragma once

#include "ir/abi.hpp"
#include "x64/encode.hpp"

namespace okaycodegen {
namespace x64 {

// The System V AMD64 calling convention (System V Application Binary Interface, AMD64
// Architecture Processor Supplement, 3.2.3 parameter passing and 3.5.7 variable argument
// lists), as okay-cc has used it: six integer registers, eight SSE registers, a struct of up
// to 16 bytes in one or two integer registers, a larger one in memory.
class SysvCallConv final : public CallConv {
public:
    Place placeInt(Count& c, int pieces, int bytes) const override;
    Place placeFp(Count& c, int bytes) const override;
    Place placeMem(Count& c, int bytes) const override;
    bool aggregateInMemory(int size) const override;
    int aggregatePieces(int size) const override;
    int hiddenResultRegs() const override { return 1; }
    int memArgBase() const override { return 16; }  // past the saved rbp and the return address
    const VarArgs& varArgs() const override;
};

const SysvCallConv& sysv();

// The integer argument registers in order (rdi, rsi, rdx, rcx, r8, r9) and their count.
constexpr int kSysvIntArgRegs = 6;
constexpr int kSysvFpArgRegs = 8;  // xmm0-xmm7
extern const int kSysvIntArgs[kSysvIntArgRegs];

}  // namespace x64
}  // namespace okaycodegen
