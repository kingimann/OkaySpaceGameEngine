// The functions the script VM's okay.math calls for its transcendental functions (L-46, design note 235), chosen when
// okayscript is built:
// - normally okay.math's own compiled code: written in OkayScript (src/MathKernels.okay, each one calling okay.math)
//   and compiled by the native compiler into an object linked beside this file (okayscript/native/build.sh;
//   cmake/OkayScriptSystems.cmake), so a script gives a program's bits;
// - OKAYSCRIPT_MATH_KERNELS_UNAVAILABLE: a build that cannot make that object (MSVC, macOS, the web, or
//   OKAY_OKAYSCRIPT_SYSTEMS=OFF) uses the C library as before (worked out in long double and rounded once; it can be
//   1 ulp from okay.math), so the engine's and players' scripts run there;
// - OKAYSCRIPT_NO_MATH_KERNELS: the bootstrap build of the native compiler, which writes that object, has no table: a
//   script's math.Sin stops there with a message. Our own code.
#include "StdlibShared.hpp"
#include <cmath>

#if !defined(OKAYSCRIPT_NO_MATH_KERNELS) && !defined(OKAYSCRIPT_MATH_KERNELS_UNAVAILABLE)
#define OKAYSCRIPT_DECLARE_1(N, C) double okay_vm_math_##N##_d(double); float okay_vm_math_##N##_f(float);
#define OKAYSCRIPT_DECLARE_2(N, C) double okay_vm_math_##N##_d(double, double); float okay_vm_math_##N##_f(float, float);
extern "C" {
OKAYSCRIPT_MATH_KERNELS_1(OKAYSCRIPT_DECLARE_1)
OKAYSCRIPT_MATH_KERNELS_2(OKAYSCRIPT_DECLARE_2)
}
#endif

namespace okayscript {

#ifdef OKAYSCRIPT_MATH_KERNELS_UNAVAILABLE
namespace {
// The C library in long double, rounded once to double; a float worked out in double and rounded once (as before).
#define OKAYSCRIPT_LIBC_1(N, C) \
    double N##_d(double x) { return (double)std::C((long double)x); } \
    float N##_f(float x) { return (float)N##_d((double)x); }
#define OKAYSCRIPT_LIBC_2(N, C) \
    double N##_d(double x, double y) { return (double)std::C((long double)x, (long double)y); } \
    float N##_f(float x, float y) { return (float)N##_d((double)x, (double)y); }
OKAYSCRIPT_MATH_KERNELS_1(OKAYSCRIPT_LIBC_1)
OKAYSCRIPT_MATH_KERNELS_2(OKAYSCRIPT_LIBC_2)
} // namespace
#define OKAYSCRIPT_D(N, C) N##_d,
#define OKAYSCRIPT_F(N, C) N##_f,
#else
#define OKAYSCRIPT_D(N, C) okay_vm_math_##N##_d,
#define OKAYSCRIPT_F(N, C) okay_vm_math_##N##_f,
#endif

const MathKernelTable* LinkedMathKernels() {
#ifdef OKAYSCRIPT_NO_MATH_KERNELS
    return nullptr;
#else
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
