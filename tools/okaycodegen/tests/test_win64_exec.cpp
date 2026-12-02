// The Windows x64 code OkayCodegen selects, RUN on the machine the test is built on. g++ on x86-64 Linux can
// call a function through a pointer with the Microsoft calling convention (the ms_abi attribute) and can
// be called by one, so the generated code is called with Microsoft's rules and checked: parameters in rcx,
// rdx, r8, r9 and on the stack above the shadow space, results in rax, rsi and rdi preserved, the stack
// aligned and the shadow space open at a call out. This runs the code of x64/select.cpp's Win64 target;
// it does not run a PE file (that needs Windows, see test_win64_pe.cpp for the file's structure).
#include "check.hpp"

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
        Function f = func("keeps", 1, {block("entry", {op(Inst::Op::Add, 1, v(0), n(1)), op(Inst::Op::Add, 2, v(1), v(0)),
                                                        op(Inst::Op::Add, 3, v(2), v(1)), ret(v(3))})});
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
    return okaycodegen_test::finish("win64_exec");
}

#else

int main() {
    std::printf("win64_exec: skipped (needs x86-64 Linux)\n");
    return 0;
}

#endif
