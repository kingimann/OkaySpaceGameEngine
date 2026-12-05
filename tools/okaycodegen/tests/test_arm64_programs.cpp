// Whole programs through the AArch64 back end. The IR is built by hand (no front end targets AArch64
// yet), compiled by arm64::elfExecutable, written to a temp folder as real AArch64 Linux executables
// (OKAY_ARM64_OUT names the folder; default a fresh one under /tmp) so they can be copied to an
// ARM64 machine, and run here by the small interpreter in arm64_sim.hpp. Unverified on hardware:
// the interpreter was written from the same manual as the encoder, so it checks the selection logic
// and the encodings against an independent decode, not against a real CPU.
//
// The three programs of the stage 13 plan: exit code 42; a loop summing 1..100 and printing it with
// the write system call; the recursive fib(20). Then a self-checking program with one check per IR
// operation: its exit code is 0, or the number of the first check that failed.
#include "check.hpp"

#include "arm64_sim.hpp"
#include "float_programs.hpp"
#include "select_programs.hpp"
#include "switch_programs.hpp"

#include "arm64/linux_elf.hpp"

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>

using namespace okaycodegen;
using okaycodegen_test::check;

namespace {

typedef Inst::Op Op;

Operand R(int r) { return Operand::vreg(r); }
Operand N(std::int64_t v) { return Operand::number(v); }
Operand D(double d) {
    std::int64_t bits;
    std::memcpy(&bits, &d, 8);
    return Operand::number(bits);
}
Operand S(float f) {
    std::uint32_t bits;
    std::memcpy(&bits, &f, 4);
    return Operand::number(bits);
}

// A function being built: blocks of instructions, fresh virtual registers.
struct Fb {
    Function f;
    int next = 0;
    explicit Fb(const std::string& name, int params = 0) {
        f.name = name;
        f.params = params;
        next = params;
        block("entry");
    }
    int fresh() { return next++; }
    void block(const std::string& name) {
        Block blk;
        blk.name = name;
        f.blocks.push_back(blk);
    }
    Inst& push(Op op) {
        Inst in;
        in.op = op;
        f.blocks.back().code.push_back(in);
        return f.blocks.back().code.back();
    }
    int mov(Operand a, int width = 8, bool uns = false) {
        Inst& i = push(Op::Mov);
        i.dst = fresh();
        i.a = a;
        i.extra = width;
        i.uns = uns;
        return i.dst;
    }
    int bin(Op op, Operand a, Operand b, bool uns = false, bool arith = false) {
        Inst& i = push(op);
        i.dst = fresh();
        i.a = a;
        i.b = b;
        i.uns = uns;
        i.arith = arith;
        return i.dst;
    }
    int un(Op op, Operand a) {
        Inst& i = push(op);
        i.dst = fresh();
        i.a = a;
        return i.dst;
    }
    int fbin(Op op, Operand a, Operand b, int width) {
        Inst& i = push(op);
        i.dst = fresh();
        i.a = a;
        i.b = b;
        i.fp = true;
        i.extra = width;
        return i.dst;
    }
    int fsqrt(Operand a, int width) {
        Inst& i = push(Op::Sqrt);
        i.dst = fresh();
        i.a = a;
        i.fp = true;
        i.extra = width;
        return i.dst;
    }
    // Conversion: src is 0 for an integer, else the float width; code is the result width (4 or 8 for a
    // float, minus the width for an integer).
    int cvt(Operand a, int src, int code) {
        Inst& i = push(Op::Cvt);
        i.dst = fresh();
        i.a = a;
        i.fp = true;
        i.extra = src;
        i.b = N(code);
        return i.dst;
    }
    void jmp(const std::string& label) { push(Op::Jmp).label = label; }
    void br(Operand c, const std::string& yes, const std::string& no) {
        Inst& i = push(Op::Br);
        i.a = c;
        i.label = yes;
        i.label2 = no;
    }
    void ret(Operand a) { push(Op::Ret).a = a; }
    int load(Operand addr, int width, bool uns = true) {
        Inst& i = push(Op::Load);
        i.dst = fresh();
        i.a = addr;
        i.extra = width;
        i.uns = uns;
        return i.dst;
    }
    void store(Operand addr, Operand val, int width) {
        Inst& i = push(Op::Store);
        i.a = addr;
        i.b = val;
        i.extra = width;
    }
    int local(int bytes) {
        Inst& i = push(Op::Local);
        i.dst = fresh();
        i.a = N(bytes);
        return i.dst;
    }
    int call(const std::string& func, std::vector<Operand> args) {
        Inst& i = push(Op::Call);
        i.dst = fresh();
        i.func = func;
        i.args = args;
        return i.dst;
    }
    int gload(const std::string& g, int width, bool uns) {
        Inst& i = push(Op::GLoad);
        i.dst = fresh();
        i.func = g;
        i.extra = width;
        i.uns = uns;
        return i.dst;
    }
    void gstore(const std::string& g, Operand v, int width) {
        Inst& i = push(Op::GStore);
        i.func = g;
        i.a = v;
        i.extra = width;
    }
    int leasym(const std::string& g) {
        Inst& i = push(Op::LeaSym);
        i.dst = fresh();
        i.func = g;
        return i.dst;
    }
};

Module moduleOf(std::vector<Fb> fns) {
    Module m;
    for (Fb& f : fns) m.funcs.push_back(f.f);
    return m;
}


// Float registers on AArch64: main keeps 12 doubles alive across a call of press, which keeps 28 alive (more than the
// 24 float homes: some spill) across a call of heavy, which keeps 28 alive of its own. heavy and press use the
// caller-saved v16-v31 freely and must save the callee-saved d8-d15 they use; main's values crossing the call live in
// d8-d15. Exit code 0 when the result has the host's bits, 1 when not.
Module progFloatCalls(double& expected) {
    namespace fpp = float_programs;
    std::vector<Inst> code;
    const double x = 1.75;
    for (int j = 1; j <= 12; ++j) code.push_back(fpp::fop(Op::Mul, j, fpp::dbl(x), fpp::dbl(j + 0.5)));
    code.push_back(fpp::fcall("press", 0, 13, fpp::dbl(x)));
    code.push_back(fpp::fop(Op::Add, 14, fpp::v(13), fpp::v(1)));
    for (int j = 2; j <= 12; ++j) code.push_back(fpp::fop(Op::Add, 14, fpp::v(14), fpp::v(j)));
    double want = fpp::pressExpected(x, [](double a) { return fpp::pressExpected(a); });
    for (int j = 1; j <= 12; ++j) want += x * (j + 0.5);
    expected = want;
    code.push_back(fpp::fop(Op::Ceq, 15, fpp::v(14), fpp::dbl(want)));
    code.push_back(fpp::br(fpp::v(15), "good", "bad"));
    Module m;
    m.funcs.push_back(fpp::func("main", 0, {fpp::block("entry", code), fpp::block("good", {fpp::ret(fpp::n(0))}),
                                            fpp::block("bad", {fpp::ret(fpp::n(1))})}));
    m.funcs.push_back(fpp::pressFunction("press", "heavy"));
    m.funcs.push_back(fpp::pressFunction("heavy"));
    return m;
}

// Select (csel): main calls mix (tests/select_programs.hpp) with every test pair and compares the result with the
// host's. Exit code 0, or 1 + the number of the first pair that went wrong.
Module progSelect() {
    namespace sp = select_programs;
    int count = 0;
    const long long (*xs)[2] = sp::mixArgs(count);
    std::vector<Block> blocks;
    for (int i = 0; i < count; ++i) {
        const std::string next = i + 1 < count ? "t" + std::to_string(i + 1) : "good";
        blocks.push_back(sp::block("t" + std::to_string(i),
                                   {sp::call("mix", 2 * i, {sp::n(xs[i][0]), sp::n(xs[i][1])}),
                                    sp::op(Op::Cne, 2 * i + 1, sp::v(2 * i), sp::n(sp::mixExpected(xs[i][0], xs[i][1]))),
                                    sp::br(sp::v(2 * i + 1), "bad" + std::to_string(i), next)}));
        blocks.push_back(sp::block("bad" + std::to_string(i), {sp::ret(sp::n(i + 1))}));
    }
    blocks.push_back(sp::block("good", {sp::ret(sp::n(0))}));
    Module m;
    m.funcs.push_back(sp::func("main", 0, blocks));
    m.funcs.push_back(sp::mixFunction("mix"));
    return m;
}

// A switch through a jump table: main calls pick (tests/switch_programs.hpp) with every test argument and compares
// the result with the host's. Exit code 0, or 1 + the number of the first argument that went wrong.
Module progSwitch() {
    namespace sp = switch_programs;
    int count = 0;
    const long long* xs = sp::pickArgs(count);
    std::vector<Block> blocks;
    for (int i = 0; i < count; ++i) {
        const std::string next = i + 1 < count ? "t" + std::to_string(i + 1) : "good";
        blocks.push_back(sp::block("t" + std::to_string(i),
                                   {sp::call("pick", 2 * i, {sp::n(xs[i])}),
                                    sp::op(Op::Cne, 2 * i + 1, sp::v(2 * i), sp::n(sp::pickExpected(xs[i]))),
                                    sp::br(sp::v(2 * i + 1), "bad" + std::to_string(i), next)}));
        blocks.push_back(sp::block("bad" + std::to_string(i), {sp::ret(sp::n(i + 1))}));
    }
    blocks.push_back(sp::block("good", {sp::ret(sp::n(0))}));
    Module m;
    m.funcs.push_back(sp::func("main", 0, blocks));
    m.funcs.push_back(sp::pickFunction("pick"));
    return m;
}

// ---- the three programs

Module progExit42() {
    Fb m("main");
    m.ret(N(42));
    return moduleOf({m});
}

// sum = 1 + 2 + ... + 100; write "5050\n" with write(1, p, n); exit code 0.
Module progSumPrint() {
    Fb m("main");
    int i = m.mov(N(1));
    int sum = m.mov(N(0));
    m.jmp("loop");
    m.block("loop");
    int done = m.bin(Op::Cgt, R(i), N(100));
    m.br(R(done), "print", "body");
    m.block("body");
    // i and sum are reassigned: the IR allows a vreg to be written again.
    Inst& add = m.push(Op::Add);
    add.dst = sum;
    add.a = R(sum);
    add.b = R(i);
    Inst& inc = m.push(Op::Add);
    inc.dst = i;
    inc.a = R(i);
    inc.b = N(1);
    m.jmp("loop");
    m.block("print");
    int buf = m.local(32);
    int p = m.bin(Op::Add, R(buf), N(31));
    m.store(R(p), N(10), 1);  // '\n'
    int n = m.mov(R(sum));
    m.jmp("digit");
    m.block("digit");
    Inst& dec = m.push(Op::Sub);
    dec.dst = p;
    dec.a = R(p);
    dec.b = N(1);
    int d = m.bin(Op::Mod, R(n), N(10));
    int ch = m.bin(Op::Add, R(d), N(48));
    m.store(R(p), R(ch), 1);
    Inst& q = m.push(Op::Div);
    q.dst = n;
    q.a = R(n);
    q.b = N(10);
    int more = m.bin(Op::Cne, R(n), N(0));
    m.br(R(more), "digit", "out");
    m.block("out");
    int end = m.bin(Op::Add, R(buf), N(32));
    int len = m.bin(Op::Sub, R(end), R(p));
    m.call("syscall", {N(64), N(1), R(p), R(len)});  // write(1, p, len): the arm64 number is 64
    m.ret(N(0));
    return moduleOf({m});
}

// fib(n) = n < 2 ? n : fib(n - 1) + fib(n - 2); main returns fib(20) = 6765; the exit status keeps
// the low 8 bits, 6765 & 255 = 109.
Module progFib() {
    Fb fib("fib", 1);
    int small = fib.bin(Op::Clt, R(0), N(2));
    fib.br(R(small), "base", "rec");
    fib.block("base");
    fib.ret(R(0));
    fib.block("rec");
    int a = fib.bin(Op::Sub, R(0), N(1));
    int fa = fib.call("fib", {R(a)});
    int b = fib.bin(Op::Sub, R(0), N(2));
    int fb = fib.call("fib", {R(b)});
    int sum = fib.bin(Op::Add, R(fa), R(fb));
    fib.ret(R(sum));
    Fb m("main");
    int r = m.call("fib", {N(20)});
    m.ret(R(r));
    return moduleOf({fib, m});
}

// ---- the self-checking program

// One check: the value must equal `want`, else the program returns the check's number.
struct Chk {
    Fb& b;
    int k = 0;
    void eq(Operand v, std::int64_t want) {
        int t = b.bin(Op::Cne, v, N(want));
        std::string bad = "bad" + std::to_string(k), ok = "ok" + std::to_string(k);
        b.br(R(t), bad, ok);
        b.block(bad);
        b.ret(N(k + 1));
        b.block(ok);
        ++k;
    }
    void eq(int v, std::int64_t want) { eq(R(v), want); }
};

Module progChecks(int& checks) {
    // sum10(a0..a9) = 1*a0 + 2*a1 + ... + 10*a9: eight arguments in registers, two on the stack.
    Fb sum10("sum10", 10);
    int acc = sum10.mov(N(0));
    for (int i = 0; i < 10; ++i) {
        int term = sum10.bin(Op::Mul, R(i), N(i + 1));
        acc = sum10.bin(Op::Add, R(acc), R(term));
    }
    sum10.ret(R(acc));

    // memsum(a, b) with two memory-class words at the frame pointer + 16: a + b + w0 + w1.
    Fb memsum("memsum", 2);
    {
        Inst& lf = memsum.push(Op::LeaFrame);
        lf.dst = memsum.fresh();
        lf.a = N(16);
        int p = lf.dst;
        int w0 = memsum.load(R(p), 8);
        int p8 = memsum.bin(Op::Add, R(p), N(8));
        int w1 = memsum.load(R(p8), 8);
        int s = memsum.bin(Op::Add, R(0), R(1));
        s = memsum.bin(Op::Add, R(s), R(w0));
        s = memsum.bin(Op::Add, R(s), R(w1));
        memsum.ret(R(s));
    }

    Fb twice("twice", 1);
    twice.ret(R(twice.bin(Op::Mul, R(0), N(2))));
    Fb ident("ident", 1);
    ident.ret(R(0));

    // pair(x): two results, x + 1 and x + 2 (the second in the second result register).
    Fb pair("pair", 1);
    {
        int a = pair.bin(Op::Add, R(0), N(1));
        int b = pair.bin(Op::Add, R(0), N(2));
        Inst& r = pair.push(Op::Ret);
        r.a = R(a);
        r.b = R(b);
    }

    // hyp(double a, double b) = sqrt(a * a + b * b)
    Fb hyp("hyp");
    hyp.f.fpParams = {0, 1};
    hyp.f.fpParamWidths = {8, 8};
    hyp.next = 2;
    {
        int aa = hyp.fbin(Op::Mul, R(0), R(0), 8);
        int bb = hyp.fbin(Op::Mul, R(1), R(1), 8);
        int s = hyp.fbin(Op::Add, R(aa), R(bb), 8);
        int r = hyp.fsqrt(R(s), 8);
        Inst& ret = hyp.push(Op::Ret);
        ret.a = R(r);
        ret.fp = true;
        ret.extra = 8;
    }

    // bigframe(): a 20000-byte local and 600 values: the frame is too big for an immediate and the
    // slots too far for the short load and store offsets.
    Fb big("bigframe");
    {
        int buf = big.local(20000);
        int at = big.bin(Op::Add, R(buf), N(19992));
        big.store(R(at), N(12345), 8);
        std::vector<int> vals;
        for (int i = 0; i < 300; ++i) vals.push_back(big.mov(N(i)));
        int s = vals[0];
        for (int i = 1; i < 300; ++i) s = big.bin(Op::Add, R(s), R(vals[static_cast<std::size_t>(i)]));
        int back = big.load(R(at), 8);
        big.ret(R(big.bin(Op::Add, R(s), R(back))));
    }

    Fb m("main");
    Chk c{m};
    // integer arithmetic, immediates of every size
    c.eq(m.bin(Op::Add, N(40), N(2)), 42);
    c.eq(m.bin(Op::Add, N(1), N(5000)), 5001);
    c.eq(m.bin(Op::Add, N(100), N(-4000)), -3900);
    c.eq(m.bin(Op::Sub, N(100), N(-5)), 105);
    c.eq(m.bin(Op::Sub, N(7), N(5000)), -4993);
    c.eq(m.bin(Op::Add, N(1LL << 40), N(1)), (1LL << 40) + 1);
    c.eq(m.bin(Op::Xor, N(0x123456789ABCDEF0LL), N(0xFF)), 0x123456789ABCDEF0LL ^ 0xFF);
    c.eq(m.bin(Op::Mul, N(-7), N(6)), -42);
    c.eq(m.bin(Op::Div, N(-43), N(5)), -8);
    c.eq(m.bin(Op::Mod, N(-43), N(5)), -3);
    c.eq(m.bin(Op::Div, N(-16), N(16), true), static_cast<std::int64_t>(0xFFFFFFFFFFFFFFF0ULL / 16));
    c.eq(m.bin(Op::Mod, N(-16), N(7), true), static_cast<std::int64_t>(0xFFFFFFFFFFFFFFF0ULL % 7));
    c.eq(m.bin(Op::And, N(0xF0F0), N(0x0FF0)), 0x00F0);
    c.eq(m.bin(Op::Or, N(0xF0F0), N(0x0FF0)), 0xFFF0);
    c.eq(m.bin(Op::Shl, N(1), N(40)), 1LL << 40);
    c.eq(m.bin(Op::Shr, N(-1), N(60), true, false), 15);
    c.eq(m.bin(Op::Shr, N(-16), N(2), false, true), -4);
    c.eq(m.un(Op::Neg, N(42)), -42);
    c.eq(m.un(Op::Not, N(0)), -1);
    // comparisons, signed and unsigned
    c.eq(m.bin(Op::Clt, N(-1), N(1)), 1);
    c.eq(m.bin(Op::Clt, N(-1), N(1), true), 0);
    c.eq(m.bin(Op::Cge, N(5), N(5)), 1);
    c.eq(m.bin(Op::Cle, N(6), N(5)), 0);
    c.eq(m.bin(Op::Cgt, N(-1), N(1), true), 1);
    c.eq(m.bin(Op::Cgt, N(-1), N(1)), 0);
    c.eq(m.bin(Op::Ceq, N(3), N(3)), 1);
    c.eq(m.bin(Op::Cne, N(3), N(3)), 0);
    // narrowing and widening moves
    c.eq(m.mov(N(0x1FF), 1, false), -1);
    c.eq(m.mov(N(0x1FF), 1, true), 255);
    c.eq(m.mov(N(0x18000), 2, false), -32768);
    c.eq(m.mov(N(0x18000), 2, true), 32768);
    c.eq(m.mov(N(0x80000000LL), 4, false), -2147483648LL);
    c.eq(m.mov(N(0x180000000LL), 4, true), 0x80000000LL);
    // locals, loads and stores of every width
    {
        int buf = m.local(16);
        m.store(R(buf), N(0x1122334455667788LL), 8);
        int p1 = m.bin(Op::Add, R(buf), N(1));
        c.eq(m.load(R(p1), 1, true), 0x77);
        c.eq(m.load(R(buf), 8), 0x1122334455667788LL);
        int q = m.bin(Op::Add, R(buf), N(8));
        m.store(R(q), N(0xFF), 1);
        c.eq(m.load(R(q), 1, false), -1);
        c.eq(m.load(R(q), 1, true), 255);
        m.store(R(q), N(0x80000000LL), 4);
        c.eq(m.load(R(q), 4, false), -2147483648LL);
        c.eq(m.load(R(q), 4, true), 2147483648LL);
        m.store(R(q), N(0x8001), 2);
        c.eq(m.load(R(q), 2, false), -32767);
        c.eq(m.load(R(q), 2, true), 32769);
    }
    // globals: read-write data, read-only data, a byte store
    c.eq(m.gload("gval", 8, true), 5);
    m.gstore("gval", N(77), 8);
    c.eq(m.gload("gval", 8, true), 77);
    c.eq(m.gload("gbytes", 1, false), -128);
    c.eq(m.gload("gbytes", 1, true), 128);
    c.eq(m.gload("gbytes", 2, false), 0x0180);
    c.eq(m.gload("gbytes", 4, false), 0x7FFF0180);
    m.gstore("gbuf", N(0x1FF), 1);
    c.eq(m.gload("gbuf", 1, true), 255);
    c.eq(m.gload("gbuf", 2, true), 255);  // the byte after it is still 0
    {
        int addr = m.leasym("gbytes");
        int p2 = m.bin(Op::Add, R(addr), N(2));
        c.eq(m.load(R(p2), 1, true), 0xFF);
    }
    // calls: ten arguments, memory-class words, a second result, an indirect call
    {
        std::vector<Operand> args;
        for (int i = 1; i <= 10; ++i) args.push_back(N(i));
        c.eq(m.call("sum10", args), 385);
    }
    {
        Inst& call = m.push(Op::Call);
        call.dst = m.fresh();
        call.func = "memsum";
        call.args = {N(1), N(2)};
        call.memArgs = {N(100), N(200)};
        c.eq(call.dst, 303);
    }
    {
        Inst& call = m.push(Op::Call);
        call.dst = m.fresh();
        call.b = R(m.fresh());
        call.func = "pair";
        call.args = {N(10)};
        int d = call.dst, second = call.b.reg;
        c.eq(d, 11);
        c.eq(second, 12);
    }
    {
        int fn = m.leasym("twice");
        Inst& call = m.push(Op::Call);
        call.dst = m.fresh();
        call.a = R(fn);
        call.args = {N(21)};
        c.eq(call.dst, 42);
    }
    // twelve values alive across a call: some in callee-saved registers, some written to their slots
    {
        std::vector<int> v;
        for (int i = 0; i < 12; ++i) v.push_back(m.mov(N(3 * (i + 1))));
        int r = m.call("ident", {N(5)});
        int s = r;
        for (int x : v) s = m.bin(Op::Add, R(s), R(x));
        c.eq(s, 3 * 78 + 5);
    }
    c.eq(m.call("bigframe", {}), 44850 + 12345);
    // floating point
    c.eq(m.cvt(R(m.fbin(Op::Mul, R(m.fbin(Op::Add, D(1.5), D(2.25), 8)), D(4.0), 8)), 8, -8), 15);
    c.eq(m.cvt(R(m.fbin(Op::Mul, R(m.fbin(Op::Div, D(7.0), D(2.0), 8)), D(2.0), 8)), 8, -8), 7);
    c.eq(m.cvt(R(m.fbin(Op::Mul, R(m.fbin(Op::Sub, D(10.5), D(0.25), 8)), D(4.0), 8)), 8, -8), 41);
    c.eq(m.cvt(R(m.fsqrt(D(144.0), 8)), 8, -8), 12);
    c.eq(m.cvt(R(m.cvt(N(7), 0, 8)), 8, -8), 7);
    c.eq(m.cvt(D(-7.9), 8, -8), -7);
    {
        int three = m.cvt(N(3), 0, 4);  // 3.0f
        int sum = m.fbin(Op::Add, S(1.5f), R(three), 4);
        c.eq(m.cvt(R(sum), 4, -4), 4);                                  // 4.5f truncated
        c.eq(m.cvt(R(m.fbin(Op::Mul, R(m.cvt(R(sum), 4, 8)), D(2.0), 8)), 8, -8), 9);  // as a double, doubled
        c.eq(m.cvt(R(m.cvt(D(2.5), 8, 4)), 4, -4), 2);                  // double to float to int
    }
    {
        auto fcmp = [&](Op op, Operand a, Operand b) {
            Inst& i = m.push(op);
            i.dst = m.fresh();
            i.a = a;
            i.b = b;
            i.fp = true;
            i.extra = 8;
            return i.dst;
        };
        c.eq(fcmp(Op::Clt, D(1.0), D(2.0)), 1);
        c.eq(fcmp(Op::Cgt, D(1.0), D(2.0)), 0);
        c.eq(fcmp(Op::Cle, D(2.0), D(2.0)), 1);
        c.eq(fcmp(Op::Cge, D(1.0), D(2.0)), 0);
        c.eq(fcmp(Op::Ceq, D(2.0), D(2.0)), 1);
        int nan = m.fbin(Op::Div, D(0.0), D(0.0), 8);
        c.eq(fcmp(Op::Ceq, R(nan), R(nan)), 0);  // unordered: every comparison false, except !=
        c.eq(fcmp(Op::Cne, R(nan), R(nan)), 1);
        c.eq(fcmp(Op::Clt, R(nan), D(1.0)), 0);
        c.eq(fcmp(Op::Cle, R(nan), D(1.0)), 0);
        c.eq(fcmp(Op::Cgt, R(nan), D(1.0)), 0);
        c.eq(fcmp(Op::Cge, R(nan), D(1.0)), 0);
    }
    {
        Inst& call = m.push(Op::Call);
        call.dst = m.fresh();
        call.func = "hyp";
        call.fpArgs = {D(3.0), D(4.0)};
        call.fpWidths = {8, 8};
        call.fp = true;
        call.extra = 8;
        int h = call.dst;
        c.eq(m.cvt(R(h), 8, -8), 5);
    }
    // setjmp and longjmp
    {
        int buf = m.local(112);
        int r = m.call("__okay_setjmp", {R(buf)});
        int first = m.bin(Op::Ceq, R(r), N(0));
        m.br(R(first), "jump", "landed");
        m.block("jump");
        m.call("__okay_longjmp", {R(buf), N(7)});
        m.ret(N(99));
        m.block("landed");
        c.eq(r, 7);
    }
    // atomics
    {
        int cell = m.local(16);
        m.store(R(cell), N(10), 8);
        c.eq(m.call("__okay_atomic_xadd8", {R(cell), N(5)}), 10);
        c.eq(m.load(R(cell), 8), 15);
        c.eq(m.call("__okay_atomic_cas8", {R(cell), N(15), N(40)}), 15);
        c.eq(m.load(R(cell), 8), 40);
        c.eq(m.call("__okay_atomic_cas8", {R(cell), N(1), N(99)}), 40);  // no match: unchanged
        c.eq(m.load(R(cell), 8), 40);
        m.store(R(cell), N(250), 1);
        c.eq(m.call("__okay_atomic_xadd1", {R(cell), N(10)}), 250);
        c.eq(m.load(R(cell), 1, true), 4);  // wraps at a byte
        m.store(R(cell), N(0x80000001LL), 4);
        c.eq(m.call("__okay_atomic_xchg4", {R(cell), N(7)}), 0x80000001LL);
        c.eq(m.load(R(cell), 4, true), 7);
        m.call("__okay_atomic_fence", {});
    }
    // the write system call: "PASS\n"
    {
        int buf = m.local(8);
        m.store(R(buf), N(0x0A53534150LL), 8);  // "PASS\n" little-endian
        m.call("syscall", {N(64), N(1), R(buf), N(5)});
    }
    m.ret(N(0));
    checks = c.k;
    Module mod = moduleOf({sum10, memsum, twice, ident, pair, hyp, big, m});
    Global gval;
    gval.name = "gval";
    gval.size = 8;
    gval.bytes = {5, 0, 0, 0, 0, 0, 0, 0};
    mod.globals.push_back(gval);
    Global gbytes;
    gbytes.name = "gbytes";
    gbytes.size = 4;
    gbytes.rodata = true;
    gbytes.bytes = {0x80, 0x01, 0xFF, 0x7F};
    mod.globals.push_back(gbytes);
    Global gbuf;
    gbuf.name = "gbuf";
    gbuf.size = 8;
    mod.globals.push_back(gbuf);
    return mod;
}

std::string outDir() {
    const char* env = std::getenv("OKAY_ARM64_OUT");
    if (env && *env) {
        mkdir(env, 0755);
        return env;
    }
    char tmpl[] = "/tmp/okaycodegen_arm64_XXXXXX";
    const char* made = mkdtemp(tmpl);
    return made ? made : "/tmp";
}

arm64sim::Result buildAndRun(const std::string& dir, const std::string& name, const Module& m) {
    std::string err;
    std::vector<unsigned char> exe = arm64::elfExecutable(m, err);
    arm64sim::Result res;
    if (exe.empty()) {
        res.error = "build failed: " + err;
        return res;
    }
    std::string path = dir + "/" + name;
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(exe.data()), static_cast<std::streamsize>(exe.size()));
    out.close();
    chmod(path.c_str(), 0755);
    arm64sim::Machine machine;
    return machine.run(exe);
}

}  // namespace

int main() {
    std::string dir = outDir();
    std::printf("AArch64 executables are in %s (not run on ARM64 hardware)\n", dir.c_str());

    arm64sim::Result r1 = buildAndRun(dir, "arm64_exit42", progExit42());
    check("exit 42: runs to exit", r1.ok, r1.error);
    check("exit 42: exit code 42", r1.exitCode == 42);

    arm64sim::Result r2 = buildAndRun(dir, "arm64_sum_print", progSumPrint());
    check("sum 1..100: runs to exit", r2.ok, r2.error);
    check("sum 1..100: prints 5050", r2.out == "5050\n", "printed '" + r2.out + "'");
    check("sum 1..100: exit code 0", r2.exitCode == 0);

    arm64sim::Result r3 = buildAndRun(dir, "arm64_fib20", progFib());
    check("fib(20): runs to exit", r3.ok, r3.error);
    check("fib(20) = 6765, status 6765 & 255 = 109", r3.exitCode == 109, "exit code " + std::to_string(r3.exitCode));

    int checks = 0;
    Module mod = progChecks(checks);
    arm64sim::Result r4 = buildAndRun(dir, "arm64_checks", mod);
    check("checks: runs to exit", r4.ok, r4.error);
    check("checks: every one of the IR checks passed", r4.ok && r4.exitCode == 0,
          "the first failing check is number " + std::to_string(r4.exitCode) + " of " + std::to_string(checks));
    check("checks: wrote PASS", r4.out == "PASS\n", "printed '" + r4.out + "'");
    check("checks: there are many", checks >= 80, std::to_string(checks));
    double expected = 0;
    Module fm = progFloatCalls(expected);
    arm64sim::Result r5 = buildAndRun(dir, "arm64_float_calls", fm);
    check("float calls: runs to exit", r5.ok, r5.error);
    check("float calls: 12 values across a call, 28 in each callee, the bits of the result", r5.ok && r5.exitCode == 0,
          "exit code " + std::to_string(r5.exitCode));
    FloatPool pool;
    pool.callee = 8;
    pool.caller = 16;
    check("float calls: main keeps values in callee-saved d8-d15", [&] {
        RegHomes h = assignRegs(fm.funcs[0], pool);
        int callee = 0;
        for (int x : h.fhome) callee += x >= 0 && x < 8;
        return callee >= 8 && h.fsaved.size() == 8;
    }());
    check("float calls: press saves the callee-saved registers it uses", !assignRegs(fm.funcs[1], pool).fsaved.empty());
    for (int optimized = 0; optimized < 2; ++optimized) {
        Module sm = progSwitch();
        if (optimized) optimizeModule(sm, 2);
        const std::string what = optimized ? "switch, optimized (pick inlined, each switch decided)" : "switch";
        arm64sim::Result r6 = buildAndRun(dir, optimized ? "arm64_switch_opt" : "arm64_switch", sm);
        check(what + ": runs to exit", r6.ok, r6.error);
        check(what + ": the jump table goes to the right block for every argument", r6.ok && r6.exitCode == 0,
              "exit code " + std::to_string(r6.exitCode));
    }
    for (int variant = 0; variant < 2; ++variant) {
        Module sm = progSelect();
        setAllocateRegisters(variant == 0);
        const std::string what = variant == 0 ? "select" : "select, values in their slots";
        arm64sim::Result r7 = buildAndRun(dir, variant == 0 ? "arm64_select" : "arm64_select_slots", sm);
        setAllocateRegisters(true);
        check(what + ": runs to exit", r7.ok, r7.error);
        check(what + ": every csel picks the right value", r7.ok && r7.exitCode == 0,
              "exit code " + std::to_string(r7.exitCode));
    }
    return okaycodegen_test::finish("arm64 programs");
}
