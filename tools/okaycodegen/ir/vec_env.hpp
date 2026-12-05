#pragma once
// What a target's vector selection (x64/vector.hpp, arm64/vector.hpp; design note 61) needs from the function being
// selected, the part both targets share: where a vector lives when it has no register, and moving float and integer
// operands in and out of registers. Each target's VecEnv adds its own register lookups. Our own code.
#include "ir/ir.hpp"

#include <functional>

namespace okaycodegen {

struct VecEnvBase {
    std::function<int(int)> vecSlot;                          // frame offset of vector v's 16 bytes when it has no register
    std::function<void(const Operand&, int, int)> loadFloat;  // vector register = a float operand of width 4 or 8
    std::function<void(int, int, int)> storeFloat;            // float value dst (width 4 or 8) = vector register
    std::function<void(int, const Operand&)> loadInt;         // general register = an integer operand
    std::function<void(int, int)> storeInt;                   // integer value dst = general register
};

}  // namespace okaycodegen
