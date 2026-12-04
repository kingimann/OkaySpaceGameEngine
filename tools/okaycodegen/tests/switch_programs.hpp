#pragma once

// A switch (a jump through a table, Inst::Op::Switch) built by hand as OkayCodegen IR, for the jump table tests:
// x86-64 System V and Windows x64 run it in test_win64_exec.cpp, AArch64 in the simulator in test_arm64_programs.cpp,
// and test_opt.cpp checks what the optimizer does with it. The table names one block twice and the default once, the
// index is moved to start at 0 (so a small or negative argument is out of range), and the default block reads the
// argument again (it must stay alive across the jump).
#include "ir/build.hpp"

#include <cstdint>
#include <string>

namespace switch_programs {

using namespace okaycodegen::build;
using okaycodegen::Function;
using okaycodegen::Inst;

// pick(x): by x - 2 (0 to 6) 100, 101, 102, 101, 104, x + 1000, 3 * x; any other x: x + 1000.
inline Function pickFunction(const std::string& name) {
    return func(name, 1,
                {block("entry", {op(Inst::Op::Sub, 1, v(0), n(2)),
                                 sw(v(1), "other", {"c0", "c1", "c2", "c1", "c4", "other", "c6"})}),
                 block("c0", {ret(n(100))}), block("c1", {ret(n(101))}), block("c2", {ret(n(102))}),
                 block("c4", {ret(n(104))}), block("c6", {op(Inst::Op::Mul, 2, v(0), n(3)), ret(v(2))}),
                 block("other", {op(Inst::Op::Add, 3, v(0), n(1000)), ret(v(3))})});
}

inline long long pickExpected(long long x) {
    const std::uint64_t ux = static_cast<std::uint64_t>(x);
    const std::uint64_t t = ux - 2;
    const long long table[] = {100, 101, 102, 101, 104, -1, -2};
    const long long r = t < 7 ? table[t] : -1;
    if (r == -2) return static_cast<long long>(ux * 3);
    if (r == -1) return static_cast<long long>(ux + 1000);
    return r;
}

// The arguments every test tries: below, inside and above the table, and the ends of the 64-bit range (x - 2 wraps).
inline const long long* pickArgs(int& count) {
    static const long long xs[] = {-5, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 100, INT64_MIN, INT64_MAX, INT64_MIN + 1};
    count = static_cast<int>(sizeof xs / sizeof xs[0]);
    return xs;
}

}  // namespace switch_programs
