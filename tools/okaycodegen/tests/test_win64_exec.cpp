// The Windows x64 code OkayCodegen selects, RUN on the machine the test is built on. g++ on x86-64 Linux can
// call a function through a pointer with the Microsoft calling convention (the ms_abi attribute) and can
// be called by one, so the generated code is called with Microsoft's rules and checked: parameters in rcx,
// rdx, r8, r9 and on the stack above the shadow space, results in rax, rsi and rdi preserved, the stack
// aligned and the shadow space open at a call out. This runs the code of x64/select.cpp's Win64 target;
// it does not run a PE file (that needs Windows, see test_win64_pe.cpp for the file's structure).
#include "check.hpp"

#include "float_programs.hpp"
#include "select_programs.hpp"
#include "switch_programs.hpp"
#include "win64_programs.hpp"
#include "x64/select.hpp"
#include "x64/windows_pe.hpp"

#include "obj/elf.hpp"  // resolveAll: jumps and calls between the functions of one Image

#include <string>
#include <utility>

#if defined(__x86_64__) && defined(__linux__)
#include <cstdint>
#include <cstring>
#include <sys/mman.h>
#endif

using namespace okaycodegen;
using okaycodegen_test::check;
using namespace win64_programs;

#if defined(__x86_64__) && defined(__linux__)

#define MS __attribute__((ms_abi))

namespace {

long gAlignOk = 0;

// Called by generated code: records whether its own frame was 16-byte aligned (rbp is 16-aligned after
// "push rbp" when rsp was 8 mod 16 at the call), and returns a number that shows where each argument went.
MS long host(long a, long b, long c, long d, long e, long f) {
    gAlignOk = (reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0)) % 16) == 0;
    return a + 10 * b + 100 * c + 1000 * d + 10000 * e + 100000 * f;
}

std::string gOut;

// Stands in for WriteFile: the runtime's __okay_write calls this, and the text is kept.
MS long capture(const char* text, long length) {
    gOut.append(text, static_cast<std::size_t>(length));
    return 1;
}

// The runtime functions of the .exe (x64/windows_pe.cpp), with __okay_write (WriteFile) replaced by `capture`.
Module runtimeWithCapture() {
    Module m;
    for (const Function& f : x64::windowsRuntime().funcs) {
        if (f.name != "__okay_write") {
            m.funcs.push_back(f);
            continue;
        }
        Inst out = call("", -1, {v(0), v(1)});
        out.a = n(static_cast<long long>(reinterpret_cast<std::intptr_t>(&capture)));
        m.funcs.push_back(func("__okay_write", 2, {block("entry", {out, ret(n(0))})}));
    }
    return m;
}

// Called by generated code with a double: fills every xmm register with all-ones bits (a NaN) before it returns 3 * a, as
// a callee may (System V: all of them are caller-saved; for the Microsoft one the compiler keeps xmm6-xmm15 itself, as
// that convention says).
#define CLOBBER_XMM                                                                                                   \
    asm volatile("pcmpeqd %%xmm0, %%xmm0\n\tpcmpeqd %%xmm1, %%xmm1\n\tpcmpeqd %%xmm2, %%xmm2\n\tpcmpeqd %%xmm3, %%xmm3\n\t" \
                 "pcmpeqd %%xmm4, %%xmm4\n\tpcmpeqd %%xmm5, %%xmm5\n\tpcmpeqd %%xmm6, %%xmm6\n\tpcmpeqd %%xmm7, %%xmm7\n\t" \
                 "pcmpeqd %%xmm8, %%xmm8\n\tpcmpeqd %%xmm9, %%xmm9\n\tpcmpeqd %%xmm10, %%xmm10\n\t"                       \
                 "pcmpeqd %%xmm11, %%xmm11\n\tpcmpeqd %%xmm12, %%xmm12\n\tpcmpeqd %%xmm13, %%xmm13\n\t"                    \
                 "pcmpeqd %%xmm14, %%xmm14\n\tpcmpeqd %%xmm15, %%xmm15" ::                                                \
                     : "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7", "xmm8", "xmm9", "xmm10", "xmm11", \
                       "xmm12", "xmm13", "xmm14", "xmm15")
__attribute__((noinline)) double tripleSysv(double a) {
    CLOBBER_XMM;
    return 3 * a;
}
__attribute__((noinline)) MS double tripleMs(double a) {
    CLOBBER_XMM;
    return 3 * a;
}

bool sameBits(double a, double b) { return std::memcmp(&a, &b, 8) == 0; }

// Maps the code into executable memory; returns the address of `entry`, or null.
void* load(Image& im, const std::string& entry, std::size_t& size) {
    im.textEnd = im.bytes.size();
    if (!resolveAll(im)) return nullptr;
    size = (im.bytes.size() + 4095) & ~std::size_t{4095};
    void* mem = mmap(nullptr, size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mem == MAP_FAILED) return nullptr;
    std::memcpy(mem, im.bytes.data(), im.bytes.size());
    return static_cast<unsigned char*>(mem) + im.labels.at(entry);
}

// One of the three ways the hand-built programs are selected: variant 0 as written with registers, 1 with every value
// in its stack slot (no register allocation), 2 after the optimizer. `what` names the target and the variant.
Image selectVariant(Function f, x64::Target t, int variant, const char* slotsWord, std::string& what) {
    Module m;
    m.funcs.push_back(std::move(f));
    if (variant == 2) optimizeModule(m, 2);
    setAllocateRegisters(variant != 1);
    Image im;
    x64::selectFunction(im, m.funcs[0], t);
    setAllocateRegisters(true);
    what = std::string(t == x64::Target::Win64 ? "Windows x64" : "System V") +
           (variant == 0 ? "" : variant == 1 ? slotsWord : ", optimized");
    return im;
}

}  // namespace

int main() {
    {
        // fib(20) = 6765: recursion, a value kept in a callee-saved register across calls, the shadow space.
        Image im;
        Module m = fib20();
        x64::selectFunction(im, m.funcs[0], x64::Target::Win64);
        std::size_t size = 0;
        void* fn = load(im, "fib", size);
        check("fib loaded", fn != nullptr);
        if (fn) {
            auto fib = reinterpret_cast<MS long (*)(long)>(fn);
            check("fib(0), fib(1), fib(10)", fib(0) == 0 && fib(1) == 1 && fib(10) == 55);
            check("fib(20) = 6765", fib(20) == 6765);
            munmap(reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(fn) - im.labels.at("fib")), size);
        }
    }
    {
        // Five parameters: the fifth is on the stack above the return address and the shadow space.
        Function f = func("five", 5,
                          {block("entry", {op(Inst::Op::Mul, 5, v(1), n(10)), op(Inst::Op::Add, 5, v(0), v(5)),
                                           op(Inst::Op::Mul, 6, v(2), n(100)), op(Inst::Op::Add, 5, v(5), v(6)),
                                           op(Inst::Op::Mul, 6, v(3), n(1000)), op(Inst::Op::Add, 5, v(5), v(6)),
                                           op(Inst::Op::Mul, 6, v(4), n(10000)), op(Inst::Op::Add, 5, v(5), v(6)),
                                           ret(v(5))})});
        Image im;
        x64::selectFunction(im, f, x64::Target::Win64);
        std::size_t size = 0;
        void* fn = load(im, "five", size);
        check("five loaded", fn != nullptr);
        if (fn) {
            auto five = reinterpret_cast<MS long (*)(long, long, long, long, long)>(fn);
            check("five parameters 1..5 land in the right places", five(1, 2, 3, 4, 5) == 54321);
            check("negative and large values", five(-1, 0, 0, 0, 7) == 69999);
        }
    }
    {
        // A call out with six arguments (two on the stack): a host function with the Microsoft convention.
        Inst c = call("", 1, {n(1), n(2), n(3), n(4), v(0), n(6)});
        c.a = n(static_cast<long long>(reinterpret_cast<std::intptr_t>(&host)));
        Function f = func("out", 1, {block("entry", {c, ret(v(1))})});
        Image im;
        x64::selectFunction(im, f, x64::Target::Win64);
        std::size_t size = 0;
        void* fn = load(im, "out", size);
        check("out loaded", fn != nullptr);
        if (fn) {
            gAlignOk = 0;
            auto out = reinterpret_cast<MS long (*)(long)>(fn);
            check("six arguments arrive: a, b, c, d in registers, e and f on the stack", out(5) == 1 + 20 + 300 + 4000 + 50000 + 600000);
            check("the stack is 16-byte aligned at the call", gAlignOk == 1);
        }
    }
    {
        // rsi and rdi (and the rest of the callee-saved registers) come back as they were.
        Function f = keepsFunction();
        Image im;
        x64::selectFunction(im, f, x64::Target::Win64);
        std::size_t size = 0;
        void* fn = load(im, "keeps", size);
        check("keeps loaded", fn != nullptr);
        if (fn) {
            long gotSi = 0, gotDi = 0, result = 0;
            asm volatile(
                "pushq %%rbp\n\t"
                "movq %%rsp, %%rbp\n\t"
                "subq $256, %%rsp\n\t"
                "andq $-16, %%rsp\n\t"
                "movq $0x1111, %%rsi\n\t"
                "movq $0x2222, %%rdi\n\t"
                "movq $5, %%rcx\n\t"
                "call *%[fn]\n\t"
                "movq %%rbp, %%rsp\n\t"
                "popq %%rbp\n\t"
                "movq %%rsi, %[si]\n\t"
                "movq %%rdi, %[di]\n\t"
                "movq %%rax, %[res]"
                : [si] "=&r"(gotSi), [di] "=&r"(gotDi), [res] "=&r"(result)
                : [fn] "r"(fn)
                : "rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11", "memory", "cc");
            check("result is 6 + 5 + 11 = 17", result == 17);
            check("rsi and rdi preserved", gotSi == 0x1111 && gotDi == 0x2222);
        }
    }
    {
        // The three programs of the driver test, as machine code run here: their functions and the runtime's
        // __okay_print_i64 are the code that goes into the .exe; only __okay_write (WriteFile) is replaced.
        struct Case {
            const char* name;
            Module (*build)();
            long result;
            const char* output;
        };
        const Case cases[] = {{"exit42", exit42, 42, ""}, {"sum100", sum100, 0, "5050\n"}, {"fib20", fib20, 0, "6765\n"}};
        for (const Case& c : cases) {
            Module m = c.build();
            for (const Function& f : runtimeWithCapture().funcs) m.funcs.push_back(f);
            Image im;
            for (const Function& f : m.funcs) x64::selectFunction(im, f, x64::Target::Win64);
            std::size_t size = 0;
            void* fn = load(im, "main", size);
            check(std::string(c.name) + " loaded", fn != nullptr && !im.bad, im.why);
            if (!fn) continue;
            gOut.clear();
            long got = reinterpret_cast<MS long (*)()>(fn)();
            check(std::string(c.name) + " returns " + std::to_string(c.result), got == c.result);
            check(std::string(c.name) + " prints \"" + c.output + "\"", gOut == c.output, gOut);
        }
        // The number printer on its own: zero, negatives, the largest values.
        const std::pair<long long, const char*> numbers[] = {{0, "0\n"},
                                                            {7, "7\n"},
                                                            {-7, "-7\n"},
                                                            {1000000, "1000000\n"},
                                                            {9223372036854775807LL, "9223372036854775807\n"},
                                                            {-9223372036854775807LL, "-9223372036854775807\n"}};
        Image im;
        for (const Function& f : runtimeWithCapture().funcs) x64::selectFunction(im, f, x64::Target::Win64);
        std::size_t size = 0;
        void* fn = load(im, "__okay_print_i64", size);
        check("print loaded", fn != nullptr);
        if (fn) {
            auto print = reinterpret_cast<MS long (*)(long long)>(fn);
            bool all = true;
            for (const auto& nv : numbers) {
                gOut.clear();
                print(nv.first);
                if (gOut != nv.second) {
                    all = false;
                    std::fprintf(stderr, "  print(%lld) wrote \"%s\"\n", nv.first, gOut.c_str());
                }
            }
            check("the number printer: 0, 7, -7, 1000000 and the 64-bit limits", all);
        }
    }
    {
        // Float registers (RegHomes::fhome): more float values alive than either target has float homes, so some are
        // spilled; a call in the middle that destroys every caller-saved xmm register; the bits of the result must be
        // the host's, computed in the same order.
        using namespace float_programs;
        const double xs[] = {1.5, -0.375, 1e300, 3.0e-310};
        struct Case {
            const char* name;
            x64::Target target;
        };
        const Case cases[] = {{"System V", x64::Target::SysV}, {"Windows x64", x64::Target::Win64}};
        for (const Case& c : cases) {
            const bool win = c.target == x64::Target::Win64;
            Function plain = pressFunction("press");
            Function withCall = pressFunction("pressCall", "",
                                              win ? reinterpret_cast<std::intptr_t>(&tripleMs)
                                                  : reinterpret_cast<std::intptr_t>(&tripleSysv));
            Image im;
            x64::selectFunction(im, plain, c.target);
            x64::selectFunction(im, withCall, c.target);
            check(std::string(c.name) + ": float pressure selected", !im.bad, im.why);
            std::size_t size = 0;
            void* p = load(im, "press", size);
            void* q = p ? static_cast<unsigned char*>(p) - im.labels.at("press") + im.labels.at("pressCall") : nullptr;
            check(std::string(c.name) + ": float pressure loaded", p != nullptr);
            if (!p) continue;
            bool same = true, sameCall = true;
            for (double x : xs) {
                double got = win ? reinterpret_cast<MS double (*)(double)>(p)(x) : reinterpret_cast<double (*)(double)>(p)(x);
                double gotCall =
                    win ? reinterpret_cast<MS double (*)(double)>(q)(x) : reinterpret_cast<double (*)(double)>(q)(x);
                same = same && sameBits(got, pressExpected(x));
                sameCall = sameCall && sameBits(gotCall, pressExpected(x, [](double a) { return 3 * a; }));
            }
            check(std::string(c.name) + ": " + std::to_string(kLive) + " float values alive at once, the bits of the sum",
                  same);
            check(std::string(c.name) + ": the values survive a call that destroys the caller-saved xmm registers",
                  sameCall);
            RegHomes h = assignRegs(withCall, win ? FloatPool{10, 2} : FloatPool{0, 8});
            int homed = 0;
            for (int x : h.fhome) homed += x >= 0;
            check(std::string(c.name) + ": float values get registers, the rest stay in slots",
                  homed > 0 && homed < kLive, std::to_string(homed));
        }
        {
            // Windows x64: xmm6-xmm15 are callee-saved (all 128 bits). The caller below fills them with known bytes,
            // calls the generated pressCall (which keeps values in them), and reads them back.
            Function withCall = pressFunction("pressCall", "", reinterpret_cast<std::intptr_t>(&tripleMs));
            check("Windows x64: the function uses callee-saved xmm registers",
                  !assignRegs(withCall, FloatPool{10, 2}).fsaved.empty());
            Image im;
            x64::selectFunction(im, withCall, x64::Target::Win64);
            std::size_t size = 0;
            void* fn = load(im, "pressCall", size);
            check("Windows x64: pressCall loaded", fn != nullptr);
            if (fn) {
                unsigned char in[160], out[160];
                for (int i = 0; i < 160; ++i) in[i] = static_cast<unsigned char>(i * 7 + 3);
                std::memset(out, 0, sizeof out);
                double arg = 2.5, res = 0;
                asm volatile(
                    "pushq %%rbp\n\t"
                    "movq %%rsp, %%rbp\n\t"
                    "subq $256, %%rsp\n\t"
                    "andq $-16, %%rsp\n\t"
                    "movdqu 0(%[in]), %%xmm6\n\tmovdqu 16(%[in]), %%xmm7\n\tmovdqu 32(%[in]), %%xmm8\n\t"
                    "movdqu 48(%[in]), %%xmm9\n\tmovdqu 64(%[in]), %%xmm10\n\tmovdqu 80(%[in]), %%xmm11\n\t"
                    "movdqu 96(%[in]), %%xmm12\n\tmovdqu 112(%[in]), %%xmm13\n\tmovdqu 128(%[in]), %%xmm14\n\t"
                    "movdqu 144(%[in]), %%xmm15\n\t"
                    "movsd (%[arg]), %%xmm0\n\t"
                    "call *%[fn]\n\t"
                    "movdqu %%xmm6, 0(%[out])\n\tmovdqu %%xmm7, 16(%[out])\n\tmovdqu %%xmm8, 32(%[out])\n\t"
                    "movdqu %%xmm9, 48(%[out])\n\tmovdqu %%xmm10, 64(%[out])\n\tmovdqu %%xmm11, 80(%[out])\n\t"
                    "movdqu %%xmm12, 96(%[out])\n\tmovdqu %%xmm13, 112(%[out])\n\tmovdqu %%xmm14, 128(%[out])\n\t"
                    "movdqu %%xmm15, 144(%[out])\n\t"
                    "movsd %%xmm0, (%[res])\n\t"
                    "movq %%rbp, %%rsp\n\t"
                    "popq %%rbp"
                    :
                    : [in] "r"(in), [out] "r"(out), [arg] "r"(&arg), [res] "r"(&res), [fn] "r"(fn)
                    : "rax", "rcx", "rdx", "r8", "r9", "r10", "r11", "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5",
                      "xmm6", "xmm7", "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15", "memory", "cc");
                check("Windows x64: xmm6-xmm15 come back as they were, all 16 bytes", std::memcmp(in, out, 160) == 0);
                check("Windows x64: and the result is right",
                      sameBits(res, float_programs::pressExpected(2.5, [](double a) { return 3 * a; })));
            }
        }
        {
            // A small float function is inlined (opt/inline.cpp) and gives the same bits: lerp(a, b, t) = a + (b - a) * t.
            using namespace float_programs;
            Function lerp = func("lerp", 0, {block("entry", {fop(Inst::Op::Sub, 3, v(1), v(0)), fop(Inst::Op::Mul, 4, v(3), v(2)),
                                                             fop(Inst::Op::Add, 5, v(0), v(4)), op(Inst::Op::Ret, -1, v(5))})});
            lerp.blocks[0].code.back().fp = true;
            lerp.blocks[0].code.back().extra = 8;
            lerp.fpParams = {0, 1, 2};
            lerp.fpParamWidths = {8, 8, 8};
            Inst c = call("lerp", 1, {});
            c.fpArgs = {v(0), dbl(10.0), dbl(0.25)};
            c.fpWidths = {8, 8, 8};
            c.fp = true;
            c.extra = 8;
            Inst r = op(Inst::Op::Ret, -1, v(1));
            r.fp = true;
            r.extra = 8;
            Function user = func("user", 0, {block("entry", {c, r})});
            user.fpParams = {0};
            user.fpParamWidths = {8};
            Module m;
            m.funcs = {lerp, user};
            optimizeModule(m, 2);
            int calls = 0;
            for (const Block& b : m.funcs[1].blocks)
                for (const Inst& in : b.code) calls += in.op == Inst::Op::Call;
            check("a float function is inlined", calls == 0, printModule(m));
            Image im;
            for (const Function& f : m.funcs) x64::selectFunction(im, f, x64::Target::SysV);
            std::size_t size = 0;
            void* fn = load(im, "user", size);
            check("the inlined lerp loaded", fn != nullptr);
            if (fn) {
                double got = reinterpret_cast<double (*)(double)>(fn)(2.0);
                check("the inlined lerp gives 2 + (10 - 2) * 0.25 = 4", sameBits(got, 2.0 + (10.0 - 2.0) * 0.25));
            }
        }
    }
    {
        // A switch through a jump table (Inst::Op::Switch): in range, out of range at both ends, a block named twice, the
        // default named inside the table, and the argument read again after the jump. Each target, with the index in a
        // register and in its stack slot (no register allocation), and after the optimizer.
        using namespace switch_programs;
        int count = 0;
        const long long* xs = pickArgs(count);
        const x64::Target targets[] = {x64::Target::SysV, x64::Target::Win64};
        for (x64::Target t : targets) {
            const bool win = t == x64::Target::Win64;
            for (int variant = 0; variant < 3; ++variant) {
                std::string what;
                Image im = selectVariant(pickFunction("pick"), t, variant, ", index in its slot", what);
                std::size_t size = 0;
                void* fn = im.bad ? nullptr : load(im, "pick", size);
                check(what + ": the switch selected and loaded", fn != nullptr, im.why);
                if (!fn) continue;
                bool all = true;
                for (int i = 0; i < count; ++i) {
                    long long got = win ? reinterpret_cast<MS long long (*)(long long)>(fn)(xs[i])
                                        : reinterpret_cast<long long (*)(long long)>(fn)(xs[i]);
                    if (got != pickExpected(xs[i])) {
                        all = false;
                        std::fprintf(stderr, "  pick(%lld) = %lld, want %lld\n", xs[i], got, pickExpected(xs[i]));
                    }
                }
                check(what + ": the jump table goes to the right block for every argument", all);
                munmap(static_cast<unsigned char*>(fn) - im.labels.at("pick"), size);
            }
        }
    }
    {  // Select (cmovcc): fused compares, a condition read as a value, constants, both conventions
        using namespace select_programs;
        int count = 0;
        const long long (*xs)[2] = mixArgs(count);
        const x64::Target targets[] = {x64::Target::SysV, x64::Target::Win64};
        for (x64::Target t : targets) {
            const bool win = t == x64::Target::Win64;
            for (int variant = 0; variant < 3; ++variant) {
                std::string what;
                Image im = selectVariant(mixFunction("mix"), t, variant, ", values in their slots", what);
                std::size_t size = 0;
                void* fn = im.bad ? nullptr : load(im, "mix", size);
                check(what + ": the selects selected and loaded", fn != nullptr, im.why);
                if (!fn) continue;
                bool all = true;
                for (int i = 0; i < count; ++i) {
                    long long got = win ? reinterpret_cast<MS long long (*)(long long, long long)>(fn)(xs[i][0], xs[i][1])
                                        : reinterpret_cast<long long (*)(long long, long long)>(fn)(xs[i][0], xs[i][1]);
                    if (got != mixExpected(xs[i][0], xs[i][1])) {
                        all = false;
                        std::fprintf(stderr, "  mix(%lld, %lld) = %lld, want %lld\n", xs[i][0], xs[i][1], got,
                                     mixExpected(xs[i][0], xs[i][1]));
                    }
                }
                check(what + ": every select picks the right value", all);
                munmap(static_cast<unsigned char*>(fn) - im.labels.at("mix"), size);
            }
        }
    }
    {  // float loads read as the memory operand of the float operation after them (planFloatLoads), through every
       // shape: b from memory, a from memory (an add, swapped), an integer instruction and another load in between,
       // a divide and a subtract (not swapped)
        using float_programs::fop;
        auto ld = [](int dst, int addr) {
            Inst i = op(Inst::Op::Load, dst, v(addr));
            i.extra = 8;
            return i;
        };
        Function fn = func("memfp", 3,
                           {block("entry", {ld(3, 0), ld(4, 1), fop(Inst::Op::Mul, 7, v(3), v(4)),
                                            op(Inst::Op::Add, 10, v(0), n(8)), op(Inst::Op::Add, 11, v(1), n(8)),
                                            ld(5, 10), ld(6, 11), fop(Inst::Op::Sub, 8, v(5), v(6)),
                                            op(Inst::Op::Add, 12, v(1), n(16)), ld(13, 12), op(Inst::Op::Add, 14, v(0), n(16)),
                                            fop(Inst::Op::Div, 15, v(7), v(13)), fop(Inst::Op::Add, 16, v(15), v(8)),
                                            ld(17, 14), fop(Inst::Op::Add, 18, v(17), v(16)),
                                            store(v(2), v(18), 8), ret(n(0))})});
        const double pa[3] = {1.5, -2.25, 0.1}, qa[3] = {3.0, 0.5, 7.0};
        const double want = (pa[0] * qa[0]) / qa[2] + (pa[1] - qa[1]);
        const double want2 = pa[2] + want;
        const x64::Target targets[] = {x64::Target::SysV, x64::Target::Win64};
        for (x64::Target t : targets) {
            const bool win = t == x64::Target::Win64;
            for (int variant = 0; variant < 3; ++variant) {
                std::string what;
                Image im = selectVariant(fn, t, variant, ", values in their slots", what);
                std::size_t size = 0;
                void* f = im.bad ? nullptr : load(im, "memfp", size);
                check(what + ": float memory operands selected and loaded", f != nullptr, im.why);
                if (!f) continue;
                double out = 0;
                long long P = reinterpret_cast<long long>(pa), Q = reinterpret_cast<long long>(qa),
                          O = reinterpret_cast<long long>(&out);
                if (win) reinterpret_cast<MS long long (*)(long long, long long, long long)>(f)(P, Q, O);
                else reinterpret_cast<long long (*)(long long, long long, long long)>(f)(P, Q, O);
                check(what + ": float operations reading memory give the same bits", std::memcmp(&out, &want2, 8) == 0);
                munmap(static_cast<unsigned char*>(f) - im.labels.at("memfp"), size);
            }
        }
        (void)want;
    }
    return okaycodegen_test::finish("win64_exec");
}

#else

int main() {
    std::printf("win64_exec: skipped (needs x86-64 Linux)\n");
    return 0;
}

#endif
