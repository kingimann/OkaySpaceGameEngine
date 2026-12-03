// The Microsoft x64 calling convention behind the CallConv interface (x64/abi_win64.hpp), against
// Microsoft's "x64 calling convention" documentation: four register arguments by position (rcx, rdx,
// r8, r9, or xmm0-3), a 32-byte shadow space, further arguments in 8-byte slots, structs of 1, 2, 4
// and 8 bytes in a register and every other size by a pointer to a copy, rbx rbp rdi rsi rsp r12-r15
// kept by the callee. And what instruction selection does with it: the call sequence, the stack
// alignment at a call, the parameters of a function, the registers a function must save.
#include "check.hpp"

#include "ir/abi.hpp"
#include "ir/ir.hpp"
#include "win64_programs.hpp"
#include "x64/abi_sysv.hpp"
#include "x64/abi_win64.hpp"
#include "x64/encode.hpp"
#include "x64/select.hpp"

#include <algorithm>

using namespace okaycodegen;
using okaycodegen_test::check;
using namespace win64_programs;

static std::vector<unsigned char> code(const Function& f, x64::Target t) {
    Image im;
    x64::selectFunction(im, f, t);
    return im.bytes;
}

static const std::size_t kNone = std::string::npos;

// Where `pat` first occurs in `b` at or after `from`, or kNone.
static std::size_t find(const std::vector<unsigned char>& b, const std::vector<unsigned char>& pat, std::size_t from = 0) {
    if (from > b.size()) return kNone;
    auto it = std::search(b.begin() + static_cast<std::ptrdiff_t>(from), b.end(), pat.begin(), pat.end());
    return it == b.end() ? kNone : static_cast<std::size_t>(it - b.begin());
}

int main() {
    const CallConv& cc = x64::win64();
    {
        // f(int a, double b, int c, double d): the position decides, not the class.
        CallConv::Count c;
        CallConv::Place a = cc.placeInt(c, 1, 8);
        CallConv::Place b = cc.placeFp(c, 8);
        CallConv::Place d = cc.placeInt(c, 1, 8);
        CallConv::Place e = cc.placeFp(c, 8);
        check("positions: rcx, xmm1, r8, xmm3", !a.memory && a.reg == 0 && !b.memory && b.reg == 1 && !d.memory &&
                                                    d.reg == 2 && !e.memory && e.reg == 3);
        CallConv::Place fifth = cc.placeInt(c, 1, 8);
        CallConv::Place sixth = cc.placeFp(c, 8);
        check("fifth and sixth in 8-byte slots", fifth.memory && fifth.memOff == 0 && sixth.memory && sixth.memOff == 8 &&
                                                     c.mem == 16);
    }
    {
        CallConv::Count c;
        bool regs = true;
        for (int i = 0; i < 4; ++i) {
            CallConv::Place p = cc.placeInt(c, 1, 8);
            regs = regs && !p.memory && p.reg == i;
        }
        check("four integer registers", regs);
        check("a 4-byte argument takes a whole slot", cc.placeInt(c, 1, 4).memory && c.mem == 8);
    }
    check("argument registers rcx rdx r8 r9", x64::kWin64IntArgs[0] == x64::Rcx && x64::kWin64IntArgs[1] == x64::Rdx &&
                                                  x64::kWin64IntArgs[2] == x64::R8 && x64::kWin64IntArgs[3] == x64::R9);
    check("32-byte shadow space, memory arguments at rbp+16+32", cc.shadowBytes() == 32 && cc.memArgBase() == 48);
    check("System V has no shadow space", x64::sysv().shadowBytes() == 0 && x64::sysv().memArgBase() == 16);
    {
        bool reg = true, ref = true;
        for (int s : {1, 2, 4, 8}) reg = reg && !cc.aggregateByReference(s) && !cc.aggregateResultInMemory(s);
        for (int s : {3, 5, 6, 7, 9, 12, 16, 24}) ref = ref && cc.aggregateByReference(s) && cc.aggregateResultInMemory(s);
        check("structs of 1, 2, 4, 8 bytes in a register", reg);
        check("other structs by pointer and by hidden result pointer", ref);
        check("never copied into the memory area, one piece", !cc.aggregateInMemory(16) && cc.aggregatePieces(16) == 1 &&
                                                                  cc.aggregatePieces(8) == 1);
        check("a hidden result pointer takes one register (rcx)", cc.hiddenResultRegs() == 1);
        CallConv::Count c;
        cc.placeInt(c, 1, 8);  // the hidden result pointer
        CallConv::Place first = cc.placeInt(c, 1, 8);
        check("the first real argument moves to rdx", first.reg == 1);
        CallConv::Place big = cc.placeMem(c, 20);
        check("a large struct is passed as a pointer in the next register", !big.memory && big.reg == 2);
        check("System V keeps copying structs", !x64::sysv().aggregateByReference(24));
    }
    check("callee-saved registers",
          x64::win64CalleeSaved(x64::Rbx) && x64::win64CalleeSaved(x64::Rbp) && x64::win64CalleeSaved(x64::Rdi) &&
              x64::win64CalleeSaved(x64::Rsi) && x64::win64CalleeSaved(x64::R12) && x64::win64CalleeSaved(x64::R15));
    check("caller-saved registers",
          !x64::win64CalleeSaved(x64::Rax) && !x64::win64CalleeSaved(x64::Rcx) && !x64::win64CalleeSaved(x64::Rdx) &&
              !x64::win64CalleeSaved(x64::R8) && !x64::win64CalleeSaved(x64::R9) && !x64::win64CalleeSaved(x64::R10) &&
              !x64::win64CalleeSaved(x64::R11));
    check("xmm6 to xmm15 are callee-saved", x64::kWin64FirstSavedXmm == 6);

    // ---- instruction selection ----
    const std::vector<unsigned char> subShadow = {0x48, 0x81, 0xEC, 0x20, 0x00, 0x00, 0x00};  // sub rsp, 32 (imm32 form)
    const std::vector<unsigned char> callOp = {0xE8};
    {
        // g(1, 2, 3, 4): rcx..r9 loaded from the arguments, the shadow space opened right before the call.
        Function f = func("f", 0, {block("entry", {call("g", -1, {n(1), n(2), n(3), n(4)}), ret(n(0))})});
        std::vector<unsigned char> b = code(f, x64::Target::Win64);
        std::size_t sh = find(b, subShadow);
        std::size_t cl = sh == kNone ? kNone : find(b, callOp, sh);
        check("sub rsp, 32 before the call", sh != kNone && cl != kNone && sh < cl);
        std::vector<unsigned char> addShadow = {0x48, 0x81, 0xC4, 0x20, 0x00, 0x00, 0x00};  // add rsp, 32
        check("add rsp, 32 after the call", cl != kNone && find(b, addShadow, cl) != kNone);
        // Each argument is loaded straight into its register.
        Image e4;
        x64::movImm(e4, x64::R9, 4);
        check("argument 4 goes to r9", find(b, e4.bytes) != kNone);
        Image e1;
        x64::movImm(e1, x64::Rcx, 1);
        check("argument 1 goes to rcx", find(b, e1.bytes) != kNone);
        std::vector<unsigned char> sysv = code(f, x64::Target::SysV);
        check("System V does not open a shadow space", find(sysv, subShadow) == kNone);
    }
    {
        // The stack is 16-byte aligned at every call: the space below the frame (stack arguments, an
        // alignment pad, the shadow space) is a multiple of 16 for 0 to 8 arguments.
        bool aligned = true;
        bool sized = true;
        for (int count = 0; count <= 8; ++count) {
            std::vector<Operand> args;
            for (int i = 0; i < count; ++i) args.push_back(n(i + 1));
            Function f = func("f", 0, {block("entry", {call("g", -1, args), ret(n(0))})});
            std::vector<unsigned char> b = code(f, x64::Target::Win64);
            std::size_t sh = find(b, subShadow);
            std::size_t cl = sh == kNone ? kNone : find(b, callOp, sh);
            // add rsp, imm32 (48 81 C4 id) right after the call (5 bytes); the amount is below 256.
            bool have = cl != kNone && cl + 12 <= b.size() && b[cl + 5] == 0x48 && b[cl + 6] == 0x81 && b[cl + 7] == 0xC4;
            int stackArgs = count > 4 ? count - 4 : 0;
            int want = 32 + 8 * (stackArgs + stackArgs % 2);
            if (!have || b[cl + 8] != want) sized = false;
            if (!have || b[cl + 8] % 16 != 0) aligned = false;
        }
        check("the space popped after a call is 32 + 8 * (stack args + pad)", sized);
        check("a multiple of 16: aligned at every call", aligned);
    }
    {
        // The fifth argument is pushed before the shadow space opens, so it sits at rsp+32 in the callee.
        Function f = func("f", 0, {block("entry", {call("g", -1, {n(1), n(2), n(3), n(4), n(55)}), ret(n(0))})});
        std::vector<unsigned char> b = code(f, x64::Target::Win64);
        std::size_t push = find(b, {0x50});  // push rax after loading 55
        std::size_t sh = find(b, subShadow);
        check("stack arguments are pushed before the shadow space", push != kNone && sh != kNone && push < sh);
    }
    {
        // A callee with five parameters: four from rcx, rdx, r8, r9, the fifth from [rbp+48].
        Function f = func("h", 5, {block("entry", {op(Inst::Op::Add, 5, v(0), v(4)), ret(v(5))})});
        std::vector<unsigned char> b = code(f, x64::Target::Win64);
        const int regs[4] = {x64::Rcx, x64::Rdx, x64::R8, x64::R9};
        bool all = true;
        for (int i = 0; i < 4; ++i) {
            // to its home (a mov from the register) or to its slot [rbp - 8 * (i + 1)]
            bool seen = false;
            for (int d = 0; d < 16 && !seen; ++d) {
                Image e;
                x64::movReg(e, d, regs[i]);
                seen = find(b, e.bytes) != kNone;
            }
            Image e;
            x64::movDisp(e, -8 * (i + 1), regs[i], true);
            seen = seen || find(b, e.bytes) != kNone;
            all = all && seen;
        }
        check("parameters 1 to 4 read from rcx, rdx, r8, r9", all);
        Image e;
        x64::movDisp(e, 48, x64::Rax, false);
        check("parameter 5 read from [rbp+48]", find(b, e.bytes) != kNone);
    }
    {
        // A value that stays in rsi (home 5) must be saved by the prologue on Windows: rsi is callee-saved there.
        Function f = keepsFunction();
        RegHomes h = assignRegs(f);
        bool usesRsi = false;
        for (int home : h.home)
            if (home == 5 || home == 6) usesRsi = true;
        check("the test function keeps a value in rsi or rdi", usesRsi);
        std::vector<unsigned char> w = code(f, x64::Target::Win64);
        std::vector<unsigned char> s = code(f, x64::Target::SysV);
        // mov [rbp+disp32], rsi is 48 89 B5 dd; with rdi 48 89 BD dd (Intel SDM vol. 2, MOV r/m64, r64).
        auto saves = [](const std::vector<unsigned char>& b) {
            return find(b, {0x48, 0x89, 0xB5}) != kNone || find(b, {0x48, 0x89, 0xBD}) != kNone;
        };
        check("Windows saves the rsi and rdi it uses", saves(w));
        check("System V does not", !saves(s));
    }
    {
        // Mixing integer and float arguments by position needs the IR to carry positions: refused, not miscompiled.
        Function f = func("m", 0, {block("entry", {ret(n(0))})});
        Inst c = call("g", -1, {n(1)});
        c.fpArgs = {n(2)};
        c.fpWidths = {8};
        f.blocks[0].code.insert(f.blocks[0].code.begin(), c);
        Image im;
        x64::selectFunction(im, f, x64::Target::Win64);
        check("mixed int and float arguments are refused", im.bad && !im.why.empty(), im.why);
    }
    {
        // A big frame touches every page of the new stack (Windows grows the stack one guard page at a time).
        Function f = func("big", 0, {block("entry", {op(Inst::Op::Local, 0, n(10000)), call("g", -1, {}), ret(n(0))})});
        std::vector<unsigned char> b = code(f, x64::Target::Win64);
        const std::vector<unsigned char> probe = {0x48, 0x81, 0xEC, 0x00, 0x10, 0x00, 0x00, 0x48, 0x85, 0x04, 0x24};
        check("a frame over 4 KiB probes each page (sub rsp, 4096; test [rsp], rax)", find(b, probe) != kNone);
    }
    return okaycodegen_test::finish("win64_abi");
}
