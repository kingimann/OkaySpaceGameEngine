#pragma once

// Three programs built by hand as OkayCodegen IR, for the Windows x64 tests: exit code 42; the sum of
// 1..100 printed to stdout; the recursive fib(20) printed. The printing goes through the runtime
// function __okay_print_i64 that x64/windows_pe.cpp supplies (GetStdHandle and WriteFile from kernel32).
#include "ir/build.hpp"
#include "ir/ir.hpp"

namespace win64_programs {

using namespace okaycodegen::build;
using okaycodegen::Function;
using okaycodegen::Inst;
using okaycodegen::Module;
using okaycodegen::Operand;

// keeps(a) { b = a + 1; c = b + a; return c + b; }: three values live at once, so the register allocator gives some
// of them rsi or rdi (callee-saved on Windows only). keeps(5) = 17.
inline Function keepsFunction() {
    return func("keeps", 1, {block("entry", {op(Inst::Op::Add, 1, v(0), n(1)), op(Inst::Op::Add, 2, v(1), v(0)),
                                             op(Inst::Op::Add, 3, v(2), v(1)), ret(v(3))})});
}

// main() { return 42; }
inline Module exit42() {
    Module m;
    m.funcs.push_back(func("main", 0, {block("entry", {ret(n(42))})}));
    return m;
}

// main() { s = 0; i = 1; do { s += i; i += 1; } while (i <= 100); print(s); return 0; }  prints 5050
inline Module sum100() {
    Module m;
    m.funcs.push_back(func("main", 0,
                           {block("entry", {op(Inst::Op::Mov, 0, n(0)), op(Inst::Op::Mov, 1, n(1))}),
                            block("loop", {op(Inst::Op::Add, 0, v(0), v(1)), op(Inst::Op::Add, 1, v(1), n(1)),
                                           op(Inst::Op::Cle, 2, v(1), n(100)), br(v(2), "loop", "done")}),
                            block("done", {call("__okay_print_i64", -1, {v(0)}), ret(n(0))})}));
    return m;
}

// fib(n) { if (n < 2) return n; return fib(n - 1) + fib(n - 2); }  main prints fib(20) = 6765
inline Module fib20() {
    Module m;
    m.funcs.push_back(func("fib", 1,
                           {block("entry", {op(Inst::Op::Clt, 1, v(0), n(2)), br(v(1), "base", "rec")}),
                            block("base", {ret(v(0))}),
                            block("rec", {op(Inst::Op::Sub, 2, v(0), n(1)), call("fib", 3, {v(2)}),
                                          op(Inst::Op::Sub, 4, v(0), n(2)), call("fib", 5, {v(4)}),
                                          op(Inst::Op::Add, 6, v(3), v(5)), ret(v(6))})}));
    m.funcs.push_back(func("main", 0,
                           {block("entry", {call("fib", 0, {n(20)}), call("__okay_print_i64", -1, {v(0)}),
                                            ret(n(0))})}));
    return m;
}

}  // namespace win64_programs
