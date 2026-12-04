#pragma once
// AArch64 selection of OkayCodegen's vector instructions (Inst::Op::Vec, docs/scripting/okayscript_systems_design.md
// section 61) with Advanced SIMD (NEON), which every ARM64 CPU has. arm64/select.cpp calls emitVector for each one and
// describes the function's registers and frame through VecEnv. Encodings from the Arm Architecture Reference Manual for
// A-profile, the A64 Advanced SIMD encoding tables (three same, two-register miscellaneous, across lanes, copy, shift by
// immediate, table lookup) and the instruction pages; our own code.
#include "ir/ir.hpp"
#include "ir/vec_env.hpp"
#include "obj/image.hpp"

#include <functional>

namespace okaycodegen {
namespace arm64 {

// v0-v7 are free inside one vector instruction (they carry arguments only at a call); x0-x2 and x16 are the integer
// scratch, as for every instruction.
// vecSlot is [x29 + vecSlot(v)].
struct VecEnv : VecEnvBase {
    std::function<int(int)> vHome;               // the V register that holds value v (a vector or a float), or -1
    std::function<void(int, int)> frameAddress;  // general register = x29 + disp
};

void emitVector(Image& im, const Inst& in, const VecEnv& env);

}  // namespace arm64
}  // namespace okaycodegen
