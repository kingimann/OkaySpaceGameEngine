// The AArch64 side of OkayCodegen's static linker (link/link.cpp): objects made by arm64::elfObject are linked into
// one executable (calls between objects, data and read-only data reached through ADRP + ADD / LDR relocations, a
// function address stored in data, the start code and the constructor and destructor hooks), the executable is run in
// the interpreter (arm64_sim.hpp), and the linker's refusals are checked. Written from "ELF for the Arm 64-bit
// Architecture (AArch64)" (relocation operations) and the A64 instruction descriptions.
#include "check.hpp"

#include "arm64_sim.hpp"

#include "arm64/linux_elf.hpp"
#include "link/link.hpp"
#include "x64/linux_elf.hpp"

#include <cstring>

using namespace okaycodegen;
using okaycodegen_test::check;

namespace {

typedef Inst::Op Op;

Operand R(int r) { return Operand::vreg(r); }
Operand N(std::int64_t v) { return Operand::number(v); }

Inst mk(Op op, int dst = -1, Operand a = Operand(), Operand b = Operand(), const std::string& func = "") {
    Inst i;
    i.op = op;
    i.dst = dst;
    i.a = a;
    i.b = b;
    i.func = func;
    return i;
}

// A function of one block holding `code`.
Function fn(const std::string& name, int params, std::vector<Inst> code) {
    Function f;
    f.name = name;
    f.params = params;
    Block b;
    b.name = "entry";
    b.code = std::move(code);
    f.blocks.push_back(b);
    return f;
}

Global global(const std::string& name, std::vector<unsigned char> bytes, bool rodata, const std::string& reloc = "") {
    Global g;
    g.name = name;
    g.size = static_cast<int>(bytes.size());
    g.bytes = std::move(bytes);
    g.rodata = rodata;
    g.reloc = reloc;
    return g;
}

std::vector<unsigned char> word(std::uint64_t v) {
    std::vector<unsigned char> b(8);
    for (int i = 0; i < 8; ++i) b[static_cast<std::size_t>(i)] = static_cast<unsigned char>(v >> (8 * i));
    return b;
}

Inst gload(int dst, const std::string& g) {
    Inst i = mk(Op::GLoad, dst, Operand(), Operand(), g);
    i.extra = 8;
    return i;
}

Inst syscall(int dst, std::vector<Operand> args) {
    Inst i = mk(Op::Call, dst, Operand(), Operand(), "syscall");
    i.args = std::move(args);
    return i;
}

// Module A: a function pointer (first in the data, so 16-byte aligned), a counter, a read-only message, and bump(),
// which adds one to the counter and returns it.
Module moduleA() {
    Module m;
    m.globals.push_back(global("fp", word(0), false, "bump"));
    m.globals.push_back(global("counter", word(41), false));
    m.globals.push_back(global("msg", {'o', 'k', '\n', 0}, true));
    Inst st = mk(Op::GStore, -1, R(1), Operand(), "counter");
    st.extra = 8;
    m.funcs.push_back(fn("bump", 0, {gload(0, "counter"), mk(Op::Add, 1, R(0), N(1)), st, mk(Op::Ret, -1, R(1))}));
    return m;
}

// Module B: main calls bump() directly, then through the pointer in `fp`, writes `msg` and returns the second result.
Module moduleB() {
    Module m;
    Inst indirect = mk(Op::Call, 3, R(2));
    m.funcs.push_back(fn("main", 0,
                         {mk(Op::Call, 0, Operand(), Operand(), "bump"), gload(2, "fp"), indirect,
                          mk(Op::LeaSym, 4, Operand(), Operand(), "msg"), syscall(5, {N(64), N(1), R(4), N(3)}),
                          mk(Op::Ret, -1, R(3))}));
    return m;
}

// Module C: constructor and destructor hooks, and a main that returns the counter.
Module moduleC() {
    Module m;
    Inst st = mk(Op::GStore, -1, N(10), Operand(), "counter");
    st.extra = 8;
    m.funcs.push_back(fn("__okay_init_a", 0, {st, mk(Op::Ret, -1, N(0))}));
    m.funcs.push_back(fn("__okay_fini_a", 0,
                         {mk(Op::LeaSym, 0, Operand(), Operand(), "msg"), syscall(1, {N(64), N(1), R(0), N(3)}),
                          mk(Op::Ret, -1, N(0))}));
    m.funcs.push_back(fn("main", 0, {gload(0, "counter"), mk(Op::Ret, -1, R(0))}));
    return m;
}

std::vector<unsigned char> object(const Module& m) {
    std::string err;
    std::vector<unsigned char> o = arm64::elfObject(m, err);
    check("object builds", !o.empty(), err);
    return o;
}

std::uint64_t rd(const std::vector<unsigned char>& b, std::size_t at, int n) {
    std::uint64_t v = 0;
    for (int i = n - 1; i >= 0; --i) v = (v << 8) | b[at + static_cast<std::size_t>(i)];
    return v;
}

// Change the type of every relocation of type `from` in the object to `to`; the count changed.
int retype(std::vector<unsigned char>& o, std::uint32_t from, std::uint32_t to) {
    int n = 0;
    std::uint64_t shoff = rd(o, 40, 8);
    int shnum = static_cast<int>(rd(o, 60, 2));
    for (int s = 0; s < shnum; ++s) {
        std::size_t h = static_cast<std::size_t>(shoff) + 64 * static_cast<std::size_t>(s);
        if (rd(o, h + 4, 4) != 4) continue;  // SHT_RELA
        std::size_t off = static_cast<std::size_t>(rd(o, h + 24, 8)), size = static_cast<std::size_t>(rd(o, h + 32, 8));
        for (std::size_t e = off; e + 24 <= off + size; e += 24)
            if (rd(o, e + 8, 4) == from) {
                for (int i = 0; i < 4; ++i) o[e + 8 + static_cast<std::size_t>(i)] = static_cast<unsigned char>(to >> (8 * i));
                ++n;
            }
    }
    return n;
}

bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

}  // namespace

int main() {
    std::string err;
    std::vector<unsigned char> a = object(moduleA());
    std::vector<unsigned char> b = object(moduleB());
    std::vector<unsigned char> c = object(moduleC());

    // main -> bump (CALL26 to another object), counter 41 -> 42, then the pointer in data (ABS64 to bump,
    // ADRP + LDR of `fp`) -> 43; `msg` is written through ADRP + ADD; main returns 43.
    std::vector<unsigned char> exe = linkObjects({b, a}, err);
    check("link two objects", !exe.empty(), err);
    check("the executable is an AArch64 file", exe.size() > 20 && exe[18] == 183 && exe[19] == 0);
    arm64sim::Machine m1;
    arm64sim::Result r1 = m1.run(exe);
    check("the linked program runs", r1.ok, r1.error);
    check("it returned the counter after two bumps", r1.exitCode == 43, "exit " + std::to_string(r1.exitCode));
    check("it wrote the read-only message", r1.out == "ok\n", "[" + r1.out + "]");
    // The order of the objects does not matter.
    std::vector<unsigned char> exe2 = linkObjects({a, b}, err);
    arm64sim::Machine m1b;
    arm64sim::Result r1b = m1b.run(exe2);
    check("other order: the same result", r1b.ok && r1b.exitCode == 43 && r1b.out == "ok\n", r1b.error);

    // __okay_init_* before main, __okay_fini_* after it.
    std::vector<unsigned char> exe3 = linkObjects({c, a}, err);
    check("link with constructor and destructor hooks", !exe3.empty(), err);
    arm64sim::Machine m3;
    arm64sim::Result r3 = m3.run(exe3);
    check("init ran before main (counter 10), fini after (wrote ok)", r3.ok && r3.exitCode == 10 && r3.out == "ok\n",
          r3.error + " exit " + std::to_string(r3.exitCode) + " [" + r3.out + "]");

    // Refusals.
    Module exit0;
    exit0.funcs.push_back(fn("main", 0, {mk(Op::Ret, -1, N(0))}));
    std::vector<unsigned char> x64Obj = x64::elfObject(exit0, err);
    check("an x86-64 object builds", !x64Obj.empty(), err);
    std::string why;
    check("x86-64 and AArch64 objects are not mixed", linkObjects({x64Obj, a}, why).empty() && has(why, "different machines"), why);
    check("no main: refused", linkObjects({a}, why).empty() && has(why, "missing main"), why);
    Module lost;
    lost.funcs.push_back(fn("main", 0, {mk(Op::Call, 0, Operand(), Operand(), "nowhere"), mk(Op::Ret, -1, R(0))}));
    check("an undefined name is refused", linkObjects({object(lost)}, why).empty() && has(why, "undefined symbol nowhere"), why);
    check("a name defined twice is refused", linkObjects({a, a, b}, why).empty() && has(why, "duplicate symbol"), why);
    std::vector<unsigned char> odd = b;
    check("the file has relocations to change", retype(odd, 283, 9999) > 0);
    check("an unknown relocation type is refused", linkObjects({odd, a}, why).empty() && has(why, "unsupported AArch64 relocation 9999"), why);

    // LDST128_ABS_LO12_NC (299) scales the low 12 bits by 16: `fp` is at a 16-byte aligned address, `counter` (8 bytes
    // later) is not.
    std::vector<unsigned char> b128 = b;
    check("main has loads to retype", retype(b128, 286, 299) > 0);
    check("a 16-byte load of an aligned symbol links", !linkObjects({b128, a}, why).empty(), why);
    std::vector<unsigned char> a128 = a;
    check("the counter has loads to retype", retype(a128, 286, 299) > 0);
    check("a 16-byte load of an unaligned symbol is refused", linkObjects({b, a128}, why).empty() && has(why, "not aligned"), why);
    return okaycodegen_test::finish("arm64 link");
}
