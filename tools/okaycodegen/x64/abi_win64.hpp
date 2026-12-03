#pragma once

#include "ir/abi.hpp"
#include "x64/encode.hpp"

namespace okaycodegen {
namespace x64 {

// The Microsoft x64 calling convention (Microsoft Learn, "x64 calling convention" and "x64 stack
// usage"), as OkayCodegen implements it: the first four arguments by position in rcx, rdx, r8, r9
// (xmm0-xmm3 for a float or double in that position), every further argument in an 8-byte stack slot,
// 32 bytes of "shadow space" the caller leaves below the stack arguments, a result in rax (xmm0 for a
// float), the stack 16-byte aligned at a call, a struct of 1, 2, 4 or 8 bytes in one register and any
// other struct passed as a pointer to a copy (a result of such a size through a hidden pointer in rcx).
// Callee-saved: rbx, rbp, rdi, rsi, rsp, r12-r15 and xmm6-xmm15.
//
// The position counter: Count::ints and Count::fps both hold the number of arguments placed so far,
// because the class of an argument does not move the next one to a new register.
class Win64CallConv final : public CallConv {
public:
    Place placeInt(Count& c, int pieces, int bytes) const override;
    Place placeFp(Count& c, int bytes) const override;
    Place placeMem(Count& c, int bytes) const override;
    bool aggregateInMemory(int size) const override;
    int aggregatePieces(int size) const override;
    bool aggregateByReference(int size) const override;
    bool aggregateResultInMemory(int size) const override;
    int shadowBytes() const override { return 32; }
    int hiddenResultRegs() const override { return 1; }
    int memArgBase() const override { return 16 + 32; }  // past the saved rbp, the return address and the shadow space
    // va_list is a plain pointer to the next argument slot; the four register arguments of a variadic
    // function are stored in its shadow space, so its arguments are one array.
    const VarArgs& varArgs() const override;
};

const Win64CallConv& win64();

constexpr int kWin64IntArgRegs = 4;
constexpr int kWin64FpArgRegs = 4;  // xmm0-xmm3
constexpr int kWin64ShadowBytes = 32;
constexpr int kWin64FirstSavedXmm = 6;  // xmm6 to xmm15 are callee-saved
// rcx, rdx, r8, r9. A constant in the header: instruction selection (x64/select.cpp) needs no object file from abi_win64.cpp.
inline constexpr int kWin64IntArgs[kWin64IntArgRegs] = {Rcx, Rdx, R8, R9};

// Whether a function must give the general register back as it found it.
bool win64CalleeSaved(int reg);

}  // namespace x64
}  // namespace okaycodegen
