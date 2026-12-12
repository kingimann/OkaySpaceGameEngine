// The addresses of okay.math's own compiled functions for the script VM's okay.math (L-46, design note 235). The
// functions are written in OkayScript (src/MathKernels.okay, each one calling okay.math) and compiled by the native
// compiler into an object that is linked beside this file (okayscript/native/build.sh; okayscript/CMakeLists.txt). The
// bootstrap build of the native compiler, which writes that object, is compiled with OKAYSCRIPT_NO_MATH_KERNELS: it
// has no table, and a script's math.Sin stops with a message there (never the C library's answer instead). Our own code.
#include "StdlibShared.hpp"

#ifndef OKAYSCRIPT_NO_MATH_KERNELS
#define OKAYSCRIPT_DECLARE_1(N) double okay_vm_math_##N##_d(double); float okay_vm_math_##N##_f(float);
#define OKAYSCRIPT_DECLARE_2(N) double okay_vm_math_##N##_d(double, double); float okay_vm_math_##N##_f(float, float);
extern "C" {
OKAYSCRIPT_MATH_KERNELS_1(OKAYSCRIPT_DECLARE_1)
OKAYSCRIPT_MATH_KERNELS_2(OKAYSCRIPT_DECLARE_2)
}
#endif

namespace okayscript {

const MathKernelTable* LinkedMathKernels() {
#ifdef OKAYSCRIPT_NO_MATH_KERNELS
    return nullptr;
#else
#define OKAYSCRIPT_D(N) okay_vm_math_##N##_d,
#define OKAYSCRIPT_F(N) okay_vm_math_##N##_f,
    static const MathKernelTable table = {
        {OKAYSCRIPT_MATH_KERNELS_1(OKAYSCRIPT_D)},
        {OKAYSCRIPT_MATH_KERNELS_1(OKAYSCRIPT_F)},
        {OKAYSCRIPT_MATH_KERNELS_2(OKAYSCRIPT_D)},
        {OKAYSCRIPT_MATH_KERNELS_2(OKAYSCRIPT_F)},
    };
    return &table;
#endif
}

} // namespace okayscript
