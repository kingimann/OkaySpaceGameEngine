#pragma once

// Select (a conditional move, Inst::Op::Select) built by hand as OkayCodegen IR: x86-64 System V and Windows x64 run it
// in test_win64_exec.cpp, AArch64 in the simulator in test_arm64_programs.cpp. It mixes the forms the selectors treat
// differently: a compare read only by the selects right after it (x86-64 keeps its flags), a condition read as a value
// too, constants on either side, a result that is also an operand, and signed and unsigned compares.
#include "ir/build.hpp"

#include <cstdint>
#include <string>

namespace select_programs {

using namespace okaycodegen::build;
using okaycodegen::Function;
using okaycodegen::Inst;

// mix(x, y), all arithmetic wrapping:
//   m = x < y ? x : y;  c = x > 100;  t = c ? 100 : x + 7;  u = c ? t : 0;  e = x == y;  w = e ? e : m;
//   s = (unsigned)x < (unsigned)y ? -1 : 1;  m2 = y > 3 ? y : m (the result is also the "no" operand)
//   result = m + 3t + 5u + 7w + 11s + 13m2
inline Function mixFunction(const std::string& name) {
    using Op = Inst::Op;
    Inst ult = op(Op::Clt, 10, v(0), v(1));
    ult.uns = true;
    return func(name, 2,
                {block("entry", {op(Op::Clt, 2, v(0), v(1)), select(3, v(2), v(0), v(1)),
                                 op(Op::Add, 5, v(0), n(7)), op(Op::Cgt, 4, v(0), n(100)),
                                 select(5, v(4), n(100), v(5)), select(6, v(4), v(5), n(0)),
                                 op(Op::Ceq, 7, v(0), v(1)), select(8, v(7), v(7), v(3)),
                                 ult, select(11, v(10), n(-1), n(1)),
                                 op(Op::Cgt, 12, v(1), n(3)), op(Op::Mov, 13, v(3)), select(13, v(12), v(1), v(13)),
                                 op(Op::Mul, 20, v(5), n(3)), op(Op::Add, 20, v(20), v(3)),
                                 op(Op::Mul, 21, v(6), n(5)), op(Op::Add, 20, v(20), v(21)),
                                 op(Op::Mul, 21, v(8), n(7)), op(Op::Add, 20, v(20), v(21)),
                                 op(Op::Mul, 21, v(11), n(11)), op(Op::Add, 20, v(20), v(21)),
                                 op(Op::Mul, 21, v(13), n(13)), op(Op::Add, 20, v(20), v(21)), ret(v(20))})});
}

inline long long mixExpected(long long x, long long y) {
    auto wrap = [](std::uint64_t u) { return static_cast<long long>(u); };
    const long long m = x < y ? x : y;
    const bool c = x > 100;
    const long long t = c ? 100 : wrap(static_cast<std::uint64_t>(x) + 7);
    const long long u = c ? t : 0;
    const long long e = x == y ? 1 : 0;
    const long long w = e ? e : m;
    const long long s = static_cast<std::uint64_t>(x) < static_cast<std::uint64_t>(y) ? -1 : 1;
    const long long m2 = y > 3 ? y : m;
    std::uint64_t r = static_cast<std::uint64_t>(m);
    r += 3 * static_cast<std::uint64_t>(t);
    r += 5 * static_cast<std::uint64_t>(u);
    r += 7 * static_cast<std::uint64_t>(w);
    r += 11 * static_cast<std::uint64_t>(s);
    r += 13 * static_cast<std::uint64_t>(m2);
    return wrap(r);
}

// The argument pairs every test tries: equal, either order, both sides of 100 and 3, negative (unsigned: large), and
// the ends of the 64-bit range.
inline const long long (*mixArgs(int& count))[2] {
    static const long long xs[][2] = {{0, 0},     {1, 2},      {2, 1},     {150, 3},      {150, 200}, {-5, 4},
                                      {4, -5},    {100, 100},  {101, 7},   {-1, -1},      {7, 7},     {3, 4},
                                      {INT64_MIN, INT64_MAX},  {INT64_MAX, INT64_MIN},    {-200, 5},  {99, 101}};
    count = static_cast<int>(sizeof(xs) / sizeof(xs[0]));
    return xs;
}

}  // namespace select_programs
