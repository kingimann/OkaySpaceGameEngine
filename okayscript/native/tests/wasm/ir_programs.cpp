// The wasm32 back end on IR written by hand (OkayCodegen tools/okaycodegen/wasm/module.hpp), for what no OkayScript
// program of the tests reaches: a control-flow graph that is not reducible (the dispatch loop), a switch whose index
// wraps, the branch-free select, and every bit operation and overflow test against the IR's own constant folding
// (foldBit, ir/ir.hpp). Writes one module with each function exported for JavaScript, and the calls to make with their
// answers; ir_run.js runs them in headless Chromium.
//   ir_programs <out.wasm> <out.calls>     (each line of out.calls: export name, arguments, answer; decimal)
// Our own code.
#include "ir/build.hpp"
#include "wasm/module.hpp"
#include "wasm/validate.hpp"

#include "select_programs.hpp"
#include "switch_programs.hpp"

#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace okaycodegen;
using namespace okaycodegen::build;
using Op = Inst::Op;

namespace {

// spin(x): a loop with two ways in (A and B), so neither dominates the other: entry goes to A when x is odd, else to
// B; A subtracts 3 and B subtracts 5 while x stays above 10, each going to the other; the answer counts the steps.
Function spinFunction() {
    return func("spin", 1,
                {block("entry", {op(Op::Mov, 1, n(0)), op(Op::And, 2, v(0), n(1)), br(v(2), "A", "B")}),
                 block("A", {op(Op::Sub, 0, v(0), n(3)), op(Op::Add, 1, v(1), n(1)), op(Op::Cgt, 3, v(0), n(10)),
                             br(v(3), "B", "done")}),
                 block("B", {op(Op::Sub, 0, v(0), n(5)), op(Op::Add, 1, v(1), n(100)), op(Op::Cgt, 4, v(0), n(10)),
                             br(v(4), "A", "done")}),
                 block("done", {op(Op::Mul, 5, v(0), n(1000000)), op(Op::Add, 5, v(5), v(1)), ret(v(5))})});
}
long long spinExpected(long long x) {
    long long steps = 0;
    bool inA = (x & 1) != 0;
    while (true) {
        if (inA) {
            x -= 3;
            steps += 1;
        } else {
            x -= 5;
            steps += 100;
        }
        if (!(x > 10)) break;
        inA = !inA;
    }
    return x * 1000000 + steps;
}

const Inst::BitOp kBitOps[] = {Inst::BitOp::Popcnt, Inst::BitOp::Clz,   Inst::BitOp::Ctz,   Inst::BitOp::Bswap,
                               Inst::BitOp::Rotl,   Inst::BitOp::Rotr,  Inst::BitOp::AddOv, Inst::BitOp::SubOv,
                               Inst::BitOp::MulOv};

std::string dec(long long x) { return std::to_string(x); }

}  // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "usage: ir_programs <out.wasm> <out.calls>\n";
        return 2;
    }
    Module m;
    std::vector<std::string> calls;
    wasm::WasmOptions wo;
    wo.entry.clear();  // a library module: no _start
    auto exportIt = [&](const std::string& name, int params) {
        wasm::WasmOptions::Boundary b;
        b.symbol = b.name = name;
        b.params = std::string(static_cast<std::size_t>(params), 'I');
        b.result = 'I';
        wo.exports.push_back(b);
    };
    m.funcs.push_back(switch_programs::pickFunction("pick"));
    exportIt("pick", 1);
    int count = 0;
    const long long* xs = switch_programs::pickArgs(count);
    for (int i = 0; i < count; ++i) calls.push_back("pick " + dec(xs[i]) + " " + dec(switch_programs::pickExpected(xs[i])));
    m.funcs.push_back(select_programs::mixFunction("mix"));
    exportIt("mix", 2);
    const long long (*pairs)[2] = select_programs::mixArgs(count);
    for (int i = 0; i < count; ++i)
        calls.push_back("mix " + dec(pairs[i][0]) + " " + dec(pairs[i][1]) + " " +
                        dec(select_programs::mixExpected(pairs[i][0], pairs[i][1])));
    m.funcs.push_back(spinFunction());
    exportIt("spin", 1);
    for (long long x : {0LL, 1LL, 11LL, 12LL, 13LL, 50LL, 51LL, 1000LL, 1001LL, -7LL})
        calls.push_back("spin " + dec(x) + " " + dec(spinExpected(x)));
    // every bit operation, signed and unsigned, width 8 (and 4 for the rotates), on numbers with edges
    const long long vals[] = {0, 1, -1, 2, 3, 7, 63, 64, 65, 255, 0x12345678LL, -0x7FFFFFFFLL, INT64_MAX, INT64_MIN,
                              INT64_MIN + 1, 0x00F0F0F0F0F0F0F0LL, 3037000499LL, 3037000500LL, -3037000500LL, 4294967296LL};
    int k = 0;
    for (Inst::BitOp b : kBitOps)
        for (bool uns : {false, true})
            for (int width : {8, 4}) {
                if (width == 4 && b != Inst::BitOp::Rotl && b != Inst::BitOp::Rotr) continue;
                const std::string name = "bit" + std::to_string(k++);
                Inst in = bit(b, 2, v(0), v(1), uns, width);
                m.funcs.push_back(func(name, 2, {block("entry", {in, ret(v(2))})}));
                exportIt(name, 2);
                for (long long a : vals)
                    for (long long c : vals) {
                        if (bitUnary(b) && c != 0) continue;
                        const std::uint64_t want = foldBit(in, static_cast<std::uint64_t>(a), static_cast<std::uint64_t>(c));
                        calls.push_back(name + " " + dec(a) + " " + dec(c) + " " + dec(static_cast<long long>(want)));
                    }
            }
    std::string error;
    std::vector<unsigned char> bytes = wasm::wasmModule(m, error, wo);
    if (bytes.empty()) {
        std::cerr << "ir_programs: " << error << "\n";
        return 1;
    }
    if (!wasm::validateModule(bytes, error)) {
        std::cerr << "ir_programs: our validator refuses the module: " << error << "\n";
        return 1;
    }
    std::ofstream(argv[1], std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),
                                                   static_cast<std::streamsize>(bytes.size()));
    std::ofstream out(argv[2]);
    for (const std::string& c : calls) out << c << "\n";
    std::cout << "ir_programs: " << calls.size() << " calls, " << bytes.size() << " bytes\n";
    return 0;
}
