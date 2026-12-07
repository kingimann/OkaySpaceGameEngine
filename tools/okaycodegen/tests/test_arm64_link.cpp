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

Global tlsGlobal(const std::string& name, std::vector<unsigned char> bytes, bool local, const std::string& reloc = "") {
    Global g = global(name, std::move(bytes), false, reloc);
    g.tls = true;
    g.localSym = local;
    return g;
}

Inst leaTls(int dst, const std::string& g) {
    Inst i = mk(Op::LeaSym, dst, Operand(), Operand(), g);
    i.tls = true;
    return i;
}

Inst load(int dst, int addr) {
    Inst i = mk(Op::Load, dst, R(addr));
    i.extra = 8;
    return i;
}

// Thread-local data (initial-exec: R_AARCH64_TLSIE_ADR_GOTTPREL_PAGE21 541 and TLSIE_LD64_GOTTPREL_LO12_NC 542 on
// MRS TPIDR_EL0 + ADRP + LDR + ADD). Module T: `tcount` (global, 40) and `tmsg` (local, the address of A's `msg`: an
// ABS64 relocation inside .tdata); main adds 2 to its thread's `tcount`, writes `msg` through `tmsg`, and returns
// tget(). Module U: its own thread-local `u7` (7), and tget(), which returns `tcount` (defined in T) + `u7`.
Module moduleT() {
    Module m;
    m.globals.push_back(tlsGlobal("tcount", word(40), false));
    m.globals.push_back(tlsGlobal("tmsg", word(0), true, "msg"));
    Inst st = mk(Op::Store, -1, R(0), R(2));
    st.extra = 8;
    m.funcs.push_back(fn("main", 0,
                         {leaTls(0, "tcount"), load(1, 0), mk(Op::Add, 2, R(1), N(2)), st, leaTls(3, "tmsg"), load(4, 3),
                          syscall(5, {N(64), N(1), R(4), N(3)}), mk(Op::Call, 6, Operand(), Operand(), "tget"),
                          mk(Op::Ret, -1, R(6))}));
    return m;
}

Module moduleU() {
    Module m;
    m.globals.push_back(tlsGlobal("u7", word(7), true));
    m.funcs.push_back(fn("tget", 0,
                         {leaTls(0, "tcount"), load(1, 0), leaTls(2, "u7"), load(3, 2), mk(Op::Add, 4, R(1), R(3)),
                          mk(Op::Ret, -1, R(4))}));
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

    // Thread-local data: the linker lays out the main thread's block (16-byte TCB, then each .tdata), the start code
    // points TPIDR_EL0 at it, and 541 + 542 load each variable's TP offset from a GOT entry the linker fills in.
    std::vector<unsigned char> t = object(moduleT());
    std::vector<unsigned char> u = object(moduleU());
    check("T has initial-exec ADRP relocations (541)", retype(t, 541, 541) == 2);
    check("T has initial-exec LDR relocations (542)", retype(t, 542, 542) == 2);
    check("U has initial-exec relocations", retype(u, 541, 541) == 2 && retype(u, 542, 542) == 2);
    for (int order = 0; order < 2; ++order) {
        std::vector<unsigned char> tex = order == 0 ? linkObjects({t, u, a}, err) : linkObjects({a, u, t}, err);
        check("link objects with thread-local data", !tex.empty(), err);
        arm64sim::Machine mt;
        arm64sim::Result rt = mt.run(tex);
        check("the thread-local program runs", rt.ok, rt.error);
        check("tcount 40 + 2, seen from the other object, plus u7: exit 49", rt.exitCode == 49,
              "exit " + std::to_string(rt.exitCode));
        check("the address in .tdata (ABS64 to msg) was relocated", rt.out == "ok\n", "[" + rt.out + "]");
    }
    // A program without thread-local data keeps its start code byte for byte (no MSR TPIDR_EL0).
    bool msr = false;
    for (std::size_t i = 0; i + 4 <= exe.size(); i += 4)
        if (rd(exe, i, 4) == 0xD51BD040u) msr = true;
    check("no thread-local data: the start code does not set TPIDR_EL0", !msr);
    std::vector<unsigned char> tPlain = t;
    check("T's TLS ADRP retyped to a plain ADRP", retype(tPlain, 541, 275) == 2);
    check("a plain relocation against a thread-local symbol is refused",
          linkObjects({tPlain, u, a}, why).empty() && has(why, "not for TLS"), why);
    std::vector<unsigned char> bTls = b;
    check("B's GOT ADRP retyped to a TLS one", retype(bTls, 311, 541) > 0);
    check("a TLS relocation against an ordinary symbol is refused",
          linkObjects({bTls, a}, why).empty() && has(why, "not thread-local"), why);
    std::vector<unsigned char> tBadLdr = t;
    check("T's TLS LDR relocation moved onto the ADRP", retype(tBadLdr, 541, 542) == 2);
    check("542 on an instruction that is not a 64-bit LDR is refused",
          linkObjects({tBadLdr, u, a}, why).empty() && has(why, "not on a 64-bit LDR"), why);
    Module tlsX64;
    tlsX64.globals.push_back(tlsGlobal("tx", word(1), false));
    Inst lx = leaTls(0, "tx");
    tlsX64.funcs.push_back(fn("main", 0, {lx, load(1, 0), mk(Op::Ret, -1, R(1))}));
    std::vector<unsigned char> x64Tls = x64::elfObject(tlsX64, err);
    check("an x86-64 object with thread-local data builds", !x64Tls.empty(), err);
    check("x86-64 thread-local data is refused, not dropped", linkObjects({x64Tls}, why).empty() && has(why, "only into AArch64"), why);
    return okaycodegen_test::finish("arm64 link");
}
