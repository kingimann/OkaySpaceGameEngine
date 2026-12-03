#pragma once

// Float programs built by hand as OkayCodegen IR, for the float register tests (x86-64 System V and Windows x64 run in
// test_win64_exec.cpp, AArch64 in the simulator in test_arm64_programs.cpp). Each keeps more float values alive at once
// than any target has float homes, so the register allocator must spill some, and calls a function in the middle,
// so values in caller-saved float registers must survive the call and the callee must keep the callee-saved ones
// (Windows xmm6-xmm15, AAPCS64 d8-d15). The expected results are computed by the host in the same order (IEEE 754
// double arithmetic is exact to the bit, so they must be equal).
#include "ir/build.hpp"

#include <cstdint>
#include <cstring>
#include <string>

namespace float_programs {

using namespace okaycodegen::build;
using okaycodegen::Function;
using okaycodegen::Inst;
using okaycodegen::Operand;

inline Operand dbl(double d) {
    std::int64_t bits;
    std::memcpy(&bits, &d, 8);
    return Operand::number(bits);
}

inline Inst fop(Inst::Op o, int dst, Operand a, Operand b) {
    Inst i = op(o, dst, a, b);
    i.fp = true;
    i.extra = 8;
    return i;
}

// A call of a double function of one double: by name, or (name empty) through the address `target`.
inline Inst fcall(const std::string& name, long long target, int dst, Operand arg) {
    Inst i = call(name, dst, {});
    if (name.empty()) i.a = n(target);
    i.fpArgs = {arg};
    i.fpWidths = {8};
    i.fp = true;
    i.extra = 8;
    return i;
}

constexpr int kLive = 28;  // more float values than any target has float homes (System V 8, Windows 12, AArch64 24)

// press(x): v_i = x * (i + 0.25) for i = 1..kLive, all alive until the end; then, when `callee` or `target` names a
// function, r = callee(x * 0.5) while they are alive; returns v_1 + v_2 + ... + v_kLive (+ r).
inline Function pressFunction(const std::string& name, const std::string& callee = "", long long target = 0) {
    std::vector<Inst> code;
    for (int i = 1; i <= kLive; ++i) code.push_back(fop(Inst::Op::Mul, i, v(0), dbl(i + 0.25)));
    const int sum = kLive + 1, half = kLive + 2, r = kLive + 3;
    const bool calls = !callee.empty() || target != 0;
    if (calls) {
        code.push_back(fop(Inst::Op::Mul, half, v(0), dbl(0.5)));
        code.push_back(fcall(callee, target, r, v(half)));
    }
    code.push_back(fop(Inst::Op::Add, sum, v(1), v(2)));
    for (int i = 3; i <= kLive; ++i) code.push_back(fop(Inst::Op::Add, sum, v(sum), v(i)));
    if (calls) code.push_back(fop(Inst::Op::Add, sum, v(sum), v(r)));
    Inst ret = op(Inst::Op::Ret, -1, v(sum));
    ret.fp = true;
    ret.extra = 8;
    code.push_back(ret);
    Function f = func(name, 0, {block("entry", code)});
    f.fpParams = {0};
    f.fpParamWidths = {8};
    return f;
}

template <class Callee>
double pressExpected(double x, Callee callee) {
    double vals[kLive + 1];
    for (int i = 1; i <= kLive; ++i) vals[i] = x * (i + 0.25);
    double s = vals[1] + vals[2];
    for (int i = 3; i <= kLive; ++i) s += vals[i];
    return s + callee(x * 0.5);
}
inline double pressExpected(double x) {
    double vals[kLive + 1];
    for (int i = 1; i <= kLive; ++i) vals[i] = x * (i + 0.25);
    double s = vals[1] + vals[2];
    for (int i = 3; i <= kLive; ++i) s += vals[i];
    return s;
}

}  // namespace float_programs
