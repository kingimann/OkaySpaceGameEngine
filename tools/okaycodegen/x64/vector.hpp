#pragma once
// x86-64 selection of OkayCodegen's vector instructions (Inst::Op::Vec, docs/scripting/okayscript_systems_design.md
// section 56) with SSE2 only, the baseline every x86-64 CPU has (Linux and Windows alike). x64/select.cpp calls
// emitVector for each one and describes the function's registers and frame through VecEnv. Encodings from the Intel 64
// and IA-32 Architectures Software Developer's Manual, vol. 2 (the instruction pages of MOVUPS, PADDx, PCMPxx, PSHUFD,
// SHUFPS, CVTDQ2PS and the rest); the instruction sequences for what SSE2 has no single instruction for (32-bit
// multiplies, unsigned compares, horizontal sums, saturating conversions) are worked out from those pages. Our own code.
#include "ir/ir.hpp"
#include "obj/image.hpp"

#include <functional>

namespace okaycodegen {
namespace x64 {

// What emitVector needs to know about the function being selected. xmm0-xmm3 are free inside one vector instruction
// (x64/select.cpp keeps them out of the float homes of a function that has vector instructions); rax, rcx and rdx are
// the integer scratch, as for every instruction.
struct VecEnv {
    std::function<int(int)> xmmHome;  // the xmm register that holds value v (a vector or a float), or -1
    std::function<int(int)> gpHome;   // the general register that holds integer value v, or -1
    std::function<int(int)> vecSlot;  // [rbp + vecSlot(v)]: the 16 bytes of vector v when it has no register
    int scratch = 0;                  // [rbp + scratch] ... + 63: memory one instruction may use
    std::function<void(const Operand&, int, int)> loadFloat;  // xmm = a float operand of width 4 or 8 (a constant too)
    std::function<void(int, int, int)> storeFloat;            // float value dst (width 4 or 8) = xmm
    std::function<void(int, const Operand&)> loadInt;         // general register = an integer operand
    std::function<void(int, int)> storeInt;                   // integer value dst = general register
};

void emitVector(Image& im, const Inst& in, const VecEnv& env);

}  // namespace x64
}  // namespace okaycodegen
