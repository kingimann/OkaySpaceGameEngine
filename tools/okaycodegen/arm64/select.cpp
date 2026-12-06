// AArch64 instruction selection: each IR instruction becomes machine code through the encoder
// (arm64/encode.hpp). The plan is the one x64/select.cpp uses: every value has an 8-byte stack slot
// at [x29 - 8 * (v + 1)], assignRegs gives some values a register, and a handful of scratch
// registers do the work of one IR instruction. Calls follow AAPCS64 (arm64/abi_aapcs64.hpp). Written
// from the Arm Architecture Reference Manual for A-profile (instruction semantics), the AAPCS64
// document (calls) and the Linux arm64 system call ABI (x8 = number, svc #0, x0-x5 = arguments).
//
// Registers: x0, x1, x2 are the scratch of one instruction (as rax, rcx, rdx are on x86-64); x16
// and x17 are scratch for addresses and far frame offsets; values live in x19-x23 (callee-saved) or
// x9-x14 (caller-saved, written to their slots around a call); d0 and d1 are the float scratch. Float
// values live in v8-v15 (AAPCS64 5.1.2: the low 64 bits are callee-saved, the prologue saves the ones used)
// or v16-v31 (caller-saved, written to their slots around a call); v0-v7 carry float arguments.
#include "arm64/select.hpp"

#include "arm64/abi_aapcs64.hpp"
#include "arm64/encode.hpp"
#include "arm64/vector.hpp"

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace okaycodegen {
namespace arm64 {
namespace {

// The homes assignRegs hands out: indexes 0-4 survive calls (x19-x23), 5-10 do not (x9-x14).
const int kPhys[] = {X19, X20, X21, X22, X23, X9, X10, X11, X12, X13, X14};
const RegHomes* curHomes = nullptr;
std::vector<JumpTable> curTables;
// Vector values (design note 61): the 16-byte slot of each one ([x29 + curVecSlot[v]], 0 for a value that is not a vector).
std::vector<int> curVecSlot;  // the jump tables of the function being selected (obj/image.hpp)

// Compares whose result only the Selects right after them read: the compare leaves its flags and each select uses them
// (csel with the compare's condition), as x64/select.cpp does with cmovcc. selCond: each such select's condition.
std::set<const Inst*> curFusedCmp;
std::map<const Inst*, int> curSelCond;
// Round F2 (AArch64 parity): a Br right after the integer compare it reads (and nothing else reads): the compare leaves
// its flags and the branch is b.cond (Arm ARM C6.2 B.cond). curBrCond: each such branch's condition. curNext: the
// block that follows a block's last instruction in the layout, so a jump to it is left out (it falls through).
std::map<const Inst*, int> curBrCond;
std::map<const Inst*, std::string> curNext;

int homeOf(int v) {
    if (!curHomes || v < 0 || v >= static_cast<int>(curHomes->home.size())) return -1;
    return curHomes->home[static_cast<std::size_t>(v)];
}

// Float homes (RegHomes::fhome): indexes 0-7 are v8-v15, 8-23 are v16-v31.
constexpr int kFpCallee = 8;
constexpr int kFpCaller = 16;
int fpPhys(int index) { return index < kFpCallee ? 8 + index : 16 + (index - kFpCallee); }

// The V register that holds float value v, or -1 when it lives in its stack slot.
int fpHome(int v) {
    if (!curHomes || v < 0 || v >= static_cast<int>(curHomes->fhome.size())) return -1;
    int i = curHomes->fhome[static_cast<std::size_t>(v)];
    return i < 0 ? -1 : fpPhys(i);
}
int fpHome(const Operand& o) { return o.kind == Operand::Kind::Reg ? fpHome(o.reg) : -1; }

int slotDisp(int v) { return -8 * (v + 1); }

bool listed(int v, const std::vector<int>& xs) {
    for (int x : xs)
        if (x == v) return true;
    return false;
}


// A load or store of rt at [x29 + disp]: the instruction's own offset when it fits, else the
// offset goes through x17.
bool nearFrame(int disp, int size) {
    return (disp >= 0 && disp % size == 0 && disp / size <= 4095) || (disp >= -256 && disp <= 255);
}

void frameMem(Image& im, bool store, int rt, int disp, int size) {
    if (nearFrame(disp, size)) {
        if (store) arm64::str(im, rt, X29, disp, size);
        else ldr(im, rt, X29, disp, size);
        return;
    }
    movImm(im, X17, disp);
    if (store) strR(im, rt, X29, X17, size);
    else ldrR(im, rt, X29, X17, size);
}

void frameMemFp(Image& im, bool store, int ft, int disp, int size) {
    if (nearFrame(disp, size)) {
        if (store) strF(im, ft, X29, disp, size);
        else ldrF(im, ft, X29, disp, size);
        return;
    }
    movImm(im, X17, disp);
    if (store) strFR(im, ft, X29, X17, size);
    else ldrFR(im, ft, X29, X17, size);
}

// rd = x29 + disp.
void frameAddress(Image& im, int rd, int disp) {
    if (disp >= 0 && disp <= 4095) {
        addImm(im, rd, X29, static_cast<unsigned>(disp));
    } else if (disp < 0 && disp >= -4095) {
        subImm(im, rd, X29, static_cast<unsigned>(-disp));
    } else {
        movImm(im, X17, disp);
        addReg(im, rd, X29, X17);
    }
}

// sp = sp - bytes (or + bytes); a large amount goes through x16 and the extended-register form,
// the one that may name sp.
void adjustSp(Image& im, int bytes, bool down) {
    if (bytes <= 0) return;
    if (bytes <= 4095) {
        if (down) subImm(im, Sp, Sp, static_cast<unsigned>(bytes));
        else addImm(im, Sp, Sp, static_cast<unsigned>(bytes));
        return;
    }
    movImm(im, X16, bytes);
    if (down) subExt(im, Sp, Sp, X16);
    else addExt(im, Sp, Sp, X16);
}

// rd = the operand. `spilled` lists values whose register was written to its slot for a call: they
// are read from the slot.
void loadTo(Image& im, int rd, const Operand& o, const std::vector<int>* spilled = nullptr) {
    if (o.kind == Operand::Kind::Imm) {
        movImm(im, rd, o.imm);
    } else if (o.kind == Operand::Kind::Reg) {
        int h = homeOf(o.reg);
        bool inSlot = spilled && listed(o.reg, *spilled);
        if (h >= 0 && !inSlot) movReg(im, rd, kPhys[h]);
        else if (fpHome(o.reg) >= 0 && !inSlot) fmovToGp(im, rd, fpHome(o.reg), true);  // a float value's bits
        else frameMem(im, false, rd, slotDisp(o.reg), 8);
    }
}

void storeValue(Image& im, int v, int rs) {
    int h = homeOf(v);
    if (h >= 0) movReg(im, kPhys[h], rs);
    else if (fpHome(v) >= 0) fmovFromGp(im, fpHome(v), rs, true);
    else frameMem(im, true, rs, slotDisp(v), 8);
}

// Round F2: the register an integer operand is read from: its home when it has one (no copy), else scratch, loaded.
int srcReg(Image& im, const Operand& o, int scratch) {
    if (o.kind == Operand::Kind::Reg && homeOf(o.reg) >= 0) return kPhys[homeOf(o.reg)];
    loadTo(im, scratch, o);
    return scratch;
}
// The register an integer result is computed into: its home, else x0 (then finish writes it where the value lives).
int dstReg(int v) { return homeOf(v) >= 0 ? kPhys[homeOf(v)] : X0; }
void finish(Image& im, int v, int rd) {
    if (homeOf(v) < 0) storeValue(im, v, rd);
}

// Narrow or widen the value in rd to `width` bytes, signed or unsigned (the IR's Mov with extra).
void extend(Image& im, int rd, int width, bool uns) {
    switch (width) {
    case 1: if (uns) uxtb(im, rd, rd); else sxtb(im, rd, rd); break;
    case 2: if (uns) uxth(im, rd, rd); else sxth(im, rd, rd); break;
    case 4: if (uns) movReg(im, rd, rd, false); else sxtw(im, rd, rd); break;
    default: break;
    }
}

int condFor(Inst::Op op, bool uns) {
    switch (op) {
    case Inst::Op::Ceq: return EQ;
    case Inst::Op::Cne: return NE;
    case Inst::Op::Clt: return uns ? CC : LT;
    case Inst::Op::Cle: return uns ? LS : LE;
    case Inst::Op::Cgt: return uns ? HI : GT;
    case Inst::Op::Cge: return uns ? CS : GE;
    default: return EQ;
    }
}

// FCMP sets N Z C V as: equal 0110, less 1000, greater 0010, unordered 0011. These conditions
// are false for an unordered pair, except NE (the C rule for != with a NaN).
int condForFp(Inst::Op op) {
    switch (op) {
    case Inst::Op::Ceq: return EQ;
    case Inst::Op::Cne: return NE;
    case Inst::Op::Clt: return MI;
    case Inst::Op::Cle: return LS;
    case Inst::Op::Cgt: return GT;
    default: return GE;  // Cge
    }
}

// fd = the operand: a constant (through x16), the value's V home (all 64 bits), or its stack slot.
void loadFp(Image& im, int fd, const Operand& o, int width) {
    if (o.kind == Operand::Kind::Imm) {
        movImm(im, X16, o.imm);
        fmovFromGp(im, fd, X16, true);
        return;
    }
    int h = fpHome(o.reg);
    if (h >= 0) {
        if (h != fd) fmovFp(im, fd, h, true);
        return;
    }
    if (homeOf(o.reg) >= 0) {
        fmovFromGp(im, fd, kPhys[homeOf(o.reg)], true);
        return;
    }
    frameMemFp(im, false, fd, slotDisp(o.reg), width <= 4 ? 4 : 8);
}

void storeFp(Image& im, int fd, int dst, int width) {
    int h = fpHome(dst);
    if (h >= 0) {
        if (h != fd) fmovFp(im, h, fd, true);
        return;
    }
    if (homeOf(dst) >= 0) {
        fmovToGp(im, kPhys[homeOf(dst)], fd, true);
        return;
    }
    frameMemFp(im, true, fd, slotDisp(dst), width <= 4 ? 4 : 8);
}

// The register holding a float operand: its home, or `scratch` after loading it there.
int fpOperand(Image& im, const Operand& o, int scratch, int width) {
    int h = fpHome(o);
    if (h >= 0) return h;
    loadFp(im, scratch, o, width);
    return scratch;
}

// Where a float result is computed: its home, or d0.
int fpResult(int dst) { return fpHome(dst) >= 0 ? fpHome(dst) : 0; }

// A caller-saved home written to its slot before a call, or read back after it.
bool isVector(int v) {
    return v >= 0 && v < static_cast<int>(curVecSlot.size()) && curVecSlot[static_cast<std::size_t>(v)] != 0;
}

void spillSlot(Image& im, int v, bool store) {
    if (isVector(v) && fpHome(v) >= 0) {  // all 16 bytes, through x16
        frameAddress(im, X16, curVecSlot[static_cast<std::size_t>(v)]);
        if (store) strF(im, fpHome(v), X16, 0, 16);
        else ldrF(im, fpHome(v), X16, 0, 16);
    } else if (fpHome(v) >= 0) frameMemFp(im, store, fpHome(v), slotDisp(v), 8);
    else frameMem(im, store, kPhys[homeOf(v)], slotDisp(v), 8);
}

void emitBinary(Image& im, const Inst& in) {
    const int ra = srcReg(im, in.a, X0), rd = dstReg(in.dst);
    bool addSub = in.op == Inst::Op::Add || in.op == Inst::Op::Sub;
    if (in.b.kind == Operand::Kind::Imm && addSub && in.b.imm >= -4095 && in.b.imm <= 4095) {
        bool subtract = (in.op == Inst::Op::Sub) != (in.b.imm < 0);
        auto mag = static_cast<unsigned>(in.b.imm < 0 ? -in.b.imm : in.b.imm);
        if (subtract) subImm(im, rd, ra, mag);
        else addImm(im, rd, ra, mag);
    } else {
        const int rb = srcReg(im, in.b, X1);
        switch (in.op) {
        case Inst::Op::Sub: subReg(im, rd, ra, rb); break;
        case Inst::Op::And: andReg(im, rd, ra, rb); break;
        case Inst::Op::Or: orrReg(im, rd, ra, rb); break;
        case Inst::Op::Xor: eorReg(im, rd, ra, rb); break;
        default: addReg(im, rd, ra, rb); break;
        }
    }
    finish(im, in.dst, rd);
}

// The Linux arm64 system call: syscall(number, a, b, c, d, e, f) arrives in x0-x6; the kernel
// wants the number in x8 and the arguments in x0-x5.
void emitSyscall(Image& im) {
    movReg(im, X8, X0);
    for (int i = 0; i < 6; ++i) movReg(im, i, i + 1);
    svc(im, 0);
}

// setjmp(buf in x0): x19-x28, x29, sp and the address to continue at go to buf (112 bytes); the
// result is 0. longjmp(buf, value) restores them and continues there with x0 = value.
void emitSetjmp(Image& im) {
    for (int i = 0; i < 5; ++i) stp(im, X19 + 2 * i, X20 + 2 * i, X0, 16 * i);
    arm64::str(im, X29, X0, 80, 8);
    movSp(im, X1, Sp);
    arm64::str(im, X1, X0, 96, 8);
    adrRel(im, X1, 12);  // the instruction after the movz below
    arm64::str(im, X1, X0, 104, 8);
    movz(im, X0, 0);
}

void emitLongjmp(Image& im) {
    for (int i = 0; i < 5; ++i) ldp(im, X19 + 2 * i, X20 + 2 * i, X0, 16 * i);
    ldr(im, X29, X0, 80, 8);
    ldr(im, X2, X0, 96, 8);
    movSp(im, Sp, X2);
    ldr(im, X3, X0, 104, 8);
    movReg(im, X0, X1);
    br(im, X3);
}

// okay-cc's <atomic> helpers (the names x64/select.cpp expands to lock-prefixed instructions):
// __okay_atomic_{xadd,xchg,cas}{1,2,4,8} and __okay_atomic_fence, as exclusive load/store loops.
// xadd(ptr x0, value x1) and xchg return the old value; cas(ptr x0, expected x1, desired x2)
// returns the old value. Scratch: x2 to x4.
bool emitAtomic(Image& im, const std::string& name) {
    static const std::string kPrefix = "__okay_atomic_";
    // Threads (OkayScript's okay.sync and okay.thread, design note 30), from the Arm ARM: MRS and MSR of TPIDR_EL0 (op0 3,
    // op1 3, CRn 13, CRm 0, op2 2; the thread pointer the program may set itself), YIELD (a hint), and clone (220).
    if (name == "__okay_tp_get") {
        emit32(im, 0xD53BD040u);  // mrs x0, tpidr_el0
        return true;
    }
    if (name == "__okay_tp_set") {
        emit32(im, 0xD51BD040u);  // msr tpidr_el0, x0
        return true;
    }
    if (name == "__okay_spin_hint") {
        emit32(im, 0xD503203Fu);  // yield
        return true;
    }
    if (name == "__okay_thread_start") {
        // (flags x0, stack top x1, tid word x2, entry x3, argument x4): entry and argument go on the new stack, then
        // clone(flags, stack, ...) with the tid word's address in x2, x3 and x4 (the kernel reads the child's tid
        // address from one of them; with neither CLONE_PARENT_SETTID nor CLONE_SETTLS the others are not read). The
        // parent gets the child's id or -errno in x0. The child (x0 0, sp the new stack) takes entry and argument back
        // (the argument into x3: the fourth argument, as on x86-64), ends the frame chain (x29 = x30 = 0) and calls
        // the entry, which ends the thread (brk if it comes back).
        stp(im, X3, X4, X1, -16, 1);
        movReg(im, X3, X2);
        movReg(im, X4, X2);
        movz(im, X8, 220);
        svc(im, 0);
        cbnzRel(im, X0, 6);
        ldp(im, X9, X3, Sp, 16, 2);
        movReg(im, X29, Zr);
        movReg(im, X30, Zr);
        blr(im, X9);
        brk(im, 0);
        return true;
    }
    if (name.compare(0, kPrefix.size(), kPrefix) != 0) return false;
    std::string op = name.substr(kPrefix.size());
    if (op == "fence") {
        dmbIsh(im);
        return true;
    }
    if (op.size() < 4 || op.size() > 6) return false;
    int size = op.back() - '0';
    if (size != 1 && size != 2 && size != 4 && size != 8) return false;
    std::string kind = op.substr(0, op.size() - 1);
    if (kind == "load") {
        ldar(im, X0, X0, size);
        return true;
    }
    if (kind == "store") {
        stlr(im, X1, X0, size);
        return true;
    }
    if (kind == "xadd") {
        ldaxr(im, X2, X0, size);
        addReg(im, X3, X2, X1);
        stlxr(im, X4, X3, X0, size);
        cbnzRel(im, X4, -3, false);
        movReg(im, X0, X2);
    } else if (kind == "xchg") {
        ldaxr(im, X2, X0, size);
        stlxr(im, X4, X1, X0, size);
        cbnzRel(im, X4, -2, false);
        movReg(im, X0, X2);
    } else if (kind == "cas") {
        if (size == 1) uxtb(im, X1, X1);
        else if (size == 2) uxth(im, X1, X1);
        else if (size == 4) movReg(im, X1, X1, false);
        ldaxr(im, X3, X0, size);
        cmpReg(im, X3, X1);
        bCondRel(im, NE, 3);
        stlxr(im, X4, X2, X0, size);
        cbnzRel(im, X4, -4, false);
        movReg(im, X0, X3);
    } else {
        return false;
    }
    return true;
}

void emitCall(Image& im, const Inst& in, const std::vector<int>& spilled, const std::vector<int>& reload) {
    for (int v : spilled) spillSlot(im, v, true);
    // Stack arguments: the memory-class words, or, for a call lowered without them, the integer
    // arguments past the eighth. They are written at sp, low address first.
    std::vector<const Operand*> stackArgs;
    if (!in.memArgs.empty()) {
        for (const Operand& w : in.memArgs) stackArgs.push_back(&w);
    } else {
        for (std::size_t i = kAapcsIntArgRegs; i < in.args.size(); ++i) stackArgs.push_back(&in.args[i]);
    }
    int stackBytes = alignStack(8 * static_cast<int>(stackArgs.size()));
    adjustSp(im, stackBytes, true);
    for (std::size_t i = 0; i < stackArgs.size(); ++i) {
        loadTo(im, X0, *stackArgs[i], &spilled);
        arm64::str(im, X0, Sp, static_cast<int>(8 * i), 8);
    }
    for (std::size_t i = 0; i < in.args.size() && i < static_cast<std::size_t>(kAapcsIntArgRegs); ++i)
        loadTo(im, kAapcsIntArgs[i], in.args[i], &spilled);
    for (std::size_t i = 0; i < in.fpArgs.size() && i < static_cast<std::size_t>(kAapcsFpArgRegs); ++i)
        loadFp(im, static_cast<int>(i), in.fpArgs[i], i < in.fpWidths.size() ? in.fpWidths[i] : 8);
    if (in.func.empty()) {
        loadTo(im, X16, in.a, &spilled);
        blr(im, X16);
    } else if (in.func == "__okay_setjmp") {
        emitSetjmp(im);
    } else if (in.func == "__okay_longjmp") {
        emitLongjmp(im);
    } else if (in.func == "syscall") {
        emitSyscall(im);
    } else if (in.func == "__okay_sigreturn") {
        // The restorer of a signal handler: undo this function's frame (sp is then where the kernel
        // put the signal frame), then rt_sigreturn (139). It does not come back.
        movSp(im, Sp, X29);
        ldp(im, X29, X30, Sp, 16, 2);
        movz(im, X8, 139);
        svc(im, 0);
    } else if (in.func == "__okay_cpuid" || in.func == "__okay_xgetbv") {
        im.bad = true;
        im.why = in.func + " is an x86 instruction; it has no AArch64 form";
    } else if (!emitAtomic(im, in.func)) {
        bl(im, in.func);
    }
    adjustSp(im, stackBytes, false);
    if (in.fp && in.dst >= 0) storeFp(im, 0, in.dst, in.extra);
    else if (in.dst >= 0) storeValue(im, in.dst, X0);
    if (in.b.kind == Operand::Kind::Reg) storeValue(im, in.b.reg, X1);  // the second result register
    for (int v : reload) spillSlot(im, v, false);
}

void emitConvert(Image& im, const Inst& in) {
    int src = in.extra;
    int code = in.b.kind == Operand::Kind::Imm ? static_cast<int>(in.b.imm) : 8;
    int dstWidth = code < 0 ? -code : code;
    const int d = fpResult(in.dst);
    if (src == 0) {  // integer to float
        loadTo(im, X0, in.a);
        scvtf(im, d, X0, code > 4);
        storeFp(im, d, in.dst, dstWidth);
    } else if (code <= 0) {  // float to integer, toward zero
        int a = fpOperand(im, in.a, 0, src);
        fcvtzs(im, X0, a, src > 4, dstWidth > 4);
        if (dstWidth <= 4) sxtw(im, X0, X0);
        storeValue(im, in.dst, X0);
    } else {  // float to float
        int a = fpOperand(im, in.a, 0, src);
        if (src <= 4 && dstWidth == 8) fcvt(im, d, a, true);
        else if (src == 8 && dstWidth <= 4) fcvt(im, d, a, false);
        else if (a != d) fmovFp(im, d, a, true);
        storeFp(im, d, in.dst, dstWidth);
    }
}

void emitFloat(Image& im, const Inst& in) {
    bool dbl = in.extra > 4;
    switch (in.op) {
    case Inst::Op::Sqrt: {
        int a = fpOperand(im, in.a, 1, in.extra);
        int d = fpResult(in.dst);
        fsqrt(im, d, a, dbl);
        storeFp(im, d, in.dst, in.extra);
        break;
    }
    case Inst::Op::Add:
    case Inst::Op::Sub:
    case Inst::Op::Mul:
    case Inst::Op::Div: {
        // Three-register forms: the operands from their homes (or d0, d1), the result into its home (or d0).
        int a = fpOperand(im, in.a, 0, in.extra);
        int bReg = fpOperand(im, in.b, 1, in.extra);
        int d = fpResult(in.dst);
        if (in.op == Inst::Op::Add) fadd(im, d, a, bReg, dbl);
        else if (in.op == Inst::Op::Sub) fsub(im, d, a, bReg, dbl);
        else if (in.op == Inst::Op::Mul) fmul(im, d, a, bReg, dbl);
        else fdiv(im, d, a, bReg, dbl);
        storeFp(im, d, in.dst, in.extra);
        break;
    }
    default:  // a comparison
        fcmp(im, fpOperand(im, in.a, 0, in.extra), fpOperand(im, in.b, 1, in.extra), dbl);
        cset(im, X0, condForFp(in.op));
        storeValue(im, in.dst, X0);
        break;
    }
}

bool isFloatOp(const Inst& in) {
    if (!in.fp) return false;
    switch (in.op) {
    case Inst::Op::Add: case Inst::Op::Sub: case Inst::Op::Mul: case Inst::Op::Div: case Inst::Op::Sqrt:
    case Inst::Op::Ceq: case Inst::Op::Cne: case Inst::Op::Clt: case Inst::Op::Cle: case Inst::Op::Cgt:
    case Inst::Op::Cge:
        return true;
    default:
        return false;
    }
}

// A vector instruction (design note 61): arm64/vector.cpp, told where this function keeps its values.
void emitVec(Image& im, const Inst& in) {
    VecEnv env;
    env.vHome = [](int v) { return fpHome(v); };
    env.vecSlot = [](int v) { return isVector(v) ? curVecSlot[static_cast<std::size_t>(v)] : slotDisp(v); };
    env.frameAddress = [&im](int rd, int disp) { frameAddress(im, rd, disp); };
    env.loadFloat = [&im](const Operand& o, int fd, int width) { loadFp(im, fd, o, width); };
    env.storeFloat = [&im](int fd, int dst, int width) { storeFp(im, fd, dst, width); };
    env.loadInt = [&im](int rd, const Operand& o) { loadTo(im, rd, o); };
    env.storeInt = [&im](int dst, int rs) { storeValue(im, dst, rs); };
    emitVector(im, in, env);
}

void emitInst(Image& im, const Function& f, const Inst& in, const std::vector<int>& spilled,
              const std::vector<int>& reload) {
    if (in.op == Inst::Op::Vec) return emitVec(im, in);
    if (in.fp && in.op == Inst::Op::Cvt) return emitConvert(im, in);
    if (isFloatOp(in)) return emitFloat(im, in);
    switch (in.op) {
    case Inst::Op::Mov:
        if (in.extra == 8 && (fpHome(in.dst) >= 0 || fpHome(in.a) >= 0)) {
            // a copy of a float value (all 8 bytes): register to register when it can
            int acc = fpHome(in.dst) >= 0 ? fpHome(in.dst) : fpHome(in.a);
            loadFp(im, acc, in.a, 8);
            storeFp(im, acc, in.dst, 8);
            break;
        }
        {
            const int rd = dstReg(in.dst);
            if (in.a.kind == Operand::Kind::Imm) {
                movImm(im, rd, in.a.imm);
                extend(im, rd, in.extra, in.uns);
            } else {
                const int ra = srcReg(im, in.a, X0);
                switch (in.extra) {
                case 1: if (in.uns) uxtb(im, rd, ra); else sxtb(im, rd, ra); break;
                case 2: if (in.uns) uxth(im, rd, ra); else sxth(im, rd, ra); break;
                case 4: if (in.uns) movReg(im, rd, ra, false); else sxtw(im, rd, ra); break;
                default: if (rd != ra) movReg(im, rd, ra); break;
                }
            }
            finish(im, in.dst, rd);
        }
        break;
    case Inst::Op::Add:
    case Inst::Op::Sub:
    case Inst::Op::And:
    case Inst::Op::Or:
    case Inst::Op::Xor:
        emitBinary(im, in);
        break;
    case Inst::Op::Mul: {
        const int ra = srcReg(im, in.a, X0), rb = srcReg(im, in.b, X1), rd = dstReg(in.dst);
        mul(im, rd, ra, rb);
        finish(im, in.dst, rd);
        break;
    }
    case Inst::Op::Shl:
    case Inst::Op::Shr: {
        const int ra = srcReg(im, in.a, X0), rd = dstReg(in.dst);
        if (in.b.kind == Operand::Kind::Imm) {  // the count taken mod 64, as LSLV/LSRV/ASRV take it
            const auto sh = static_cast<unsigned>(in.b.imm & 63);
            if (in.op == Inst::Op::Shl) lslImm(im, rd, ra, sh);
            else if (in.arith) asrImm(im, rd, ra, sh);
            else lsrImm(im, rd, ra, sh);
        } else {
            const int rb = srcReg(im, in.b, X1);
            if (in.op == Inst::Op::Shl) lslv(im, rd, ra, rb);
            else if (in.arith) asrv(im, rd, ra, rb);
            else lsrv(im, rd, ra, rb);
        }
        finish(im, in.dst, rd);
        break;
    }
    case Inst::Op::Div:
    case Inst::Op::Mod: {
        const int ra = srcReg(im, in.a, X0), rb = srcReg(im, in.b, X1), rd = dstReg(in.dst);
        const int q = in.op == Inst::Op::Div ? rd : X2;
        if (in.uns) udiv(im, q, ra, rb);
        else sdiv(im, q, ra, rb);
        if (in.op == Inst::Op::Mod) msub(im, rd, X2, rb, ra);  // a - (a / b) * b
        finish(im, in.dst, rd);
        break;
    }
    case Inst::Op::Neg:
    case Inst::Op::Not: {
        const int ra = srcReg(im, in.a, X0), rd = dstReg(in.dst);
        if (in.op == Inst::Op::Neg) negReg(im, rd, ra);
        else mvnReg(im, rd, ra);
        finish(im, in.dst, rd);
        break;
    }
    case Inst::Op::Ceq:
    case Inst::Op::Cne:
    case Inst::Op::Clt:
    case Inst::Op::Cle:
    case Inst::Op::Cgt:
    case Inst::Op::Cge:
        if (curFusedCmp.count(&in)) {  // flags only, for the selects after it
            const int ra = in.a.kind == Operand::Kind::Reg && homeOf(in.a.reg) >= 0 ? kPhys[homeOf(in.a.reg)] : X0;
            if (ra == X0) loadTo(im, X0, in.a);
            if (in.b.kind == Operand::Kind::Imm && in.b.imm >= 0 && in.b.imm <= 4095) {
                cmpImm(im, ra, static_cast<unsigned>(in.b.imm));
            } else {
                const int rb = in.b.kind == Operand::Kind::Reg && homeOf(in.b.reg) >= 0 ? kPhys[homeOf(in.b.reg)] : X1;
                if (rb == X1) loadTo(im, X1, in.b);
                cmpReg(im, ra, rb);
            }
            break;
        }
        {
            const int ra = srcReg(im, in.a, X0);
            if (in.b.kind == Operand::Kind::Imm && in.b.imm >= 0 && in.b.imm <= 4095) {
                cmpImm(im, ra, static_cast<unsigned>(in.b.imm));
            } else {
                cmpReg(im, ra, srcReg(im, in.b, X1));
            }
            const int rd = dstReg(in.dst);
            cset(im, rd, condFor(in.op, in.uns));
            finish(im, in.dst, rd);
        }
        break;
    case Inst::Op::Select: {
        // dst = a != 0 ? b : args[0]: cmp a, #0; csel (Arm ARM C6.2 CSEL). A value with an integer home is read there.
        // (xzr for a constant 0 in csel's operands only: as cmp's operand register 31 would be sp)
        auto reg = [&](const Operand& o, int scratch, bool zr) {
            if (o.kind == Operand::Kind::Reg && homeOf(o.reg) >= 0) return kPhys[homeOf(o.reg)];
            if (zr && o.kind == Operand::Kind::Imm && o.imm == 0) return static_cast<int>(Zr);
            loadTo(im, scratch, o);
            return scratch;
        };
        const Operand no = in.args.empty() ? Operand::none() : in.args[0];
        int cond = NE;
        auto fusedAt = curSelCond.find(&in);
        if (fusedAt != curSelCond.end()) {
            cond = fusedAt->second;  // the flags of the compare right before (no instruction between changes them)
        } else {
            const int rc = reg(in.a, X0, false);
            cmpImm(im, rc, 0);
        }
        const int ry = reg(in.b, X1, true);
        const int rn = reg(no, X2, true);
        const int h = homeOf(in.dst);
        if (h >= 0) {
            csel(im, kPhys[h], ry, rn, cond);
        } else {
            csel(im, X0, ry, rn, cond);
            storeValue(im, in.dst, X0);
        }
        break;
    }
    case Inst::Op::Jmp: {
        auto nx = curNext.find(&in);
        if (nx == curNext.end() || nx->second != in.label) b(im, blockLabel(f.name, in.label));  // else it falls through
        break;
    }
    case Inst::Op::Br: {
        // A conditional branch reaches only 1 MiB, a plain one 128 MiB: a conditional one only skips over one plain
        // branch. The branch to the block that comes next is left out (it falls through).
        auto nx = curNext.find(&in);
        const std::string next = nx == curNext.end() ? std::string() : nx->second;
        auto fused = curBrCond.find(&in);
        if (fused != curBrCond.end()) {
            const int cond = fused->second;  // the flags of the compare right before
            if (next == in.label2) {
                bCondRel(im, cond ^ 1, 2);  // the opposite condition (Arm ARM C1.2.4: the low bit flips it)
                b(im, blockLabel(f.name, in.label));
            } else {
                bCondRel(im, cond, 2);
                b(im, blockLabel(f.name, in.label2));
                if (next != in.label) b(im, blockLabel(f.name, in.label));
            }
            break;
        }
        const int rc = srcReg(im, in.a, X0);
        if (next == in.label2) {
            cbzRel(im, rc, 2);
            b(im, blockLabel(f.name, in.label));
        } else {
            cbnzRel(im, rc, 2);
            b(im, blockLabel(f.name, in.label2));
            if (next != in.label) b(im, blockLabel(f.name, in.label));
        }
        break;
    }
    case Inst::Op::Switch: {
        // cmp idx, n; b.lo over; b default; adr x16, table; ldrsw x17, [x16, idx, lsl #2]; add x16, x16, x17; br x16;
        // table: the blocks' offsets from the table (no relocation, as on x86-64).
        loadTo(im, X0, in.a);
        movImm(im, X1, static_cast<std::int64_t>(in.labels.size()));
        cmpReg(im, X0, X1);
        bCondRel(im, CC, 2);  // unsigned lower: in range (a negative index is a large unsigned one)
        b(im, blockLabel(f.name, in.label));
        adrRel(im, X16, 16);  // the table is four instructions on
        ldrswIndex(im, X17, X16, X0);
        addReg(im, X16, X16, X17);
        br(im, X16);
        JumpTable t;
        t.at = im.bytes.size();
        for (const std::string& l : in.labels) {
            t.blocks.push_back(blockLabel(f.name, l));
            emit32(im, 0);
        }
        curTables.push_back(std::move(t));
        break;
    }
    case Inst::Op::LeaFrame:
        frameAddress(im, X0, static_cast<int>(in.a.imm));
        storeValue(im, in.dst, X0);
        break;
    case Inst::Op::Call:
        emitCall(im, in, spilled, reload);
        break;
    case Inst::Op::Ret:
        if (in.fp) {
            loadFp(im, 0, in.a, in.extra);
        } else {
            if (in.b.kind != Operand::Kind::None) loadTo(im, X1, in.b);
            if (in.a.kind != Operand::Kind::None) {
                loadTo(im, X0, in.a);
                extend(im, X0, in.extra, in.uns);
            }
        }
        b(im, f.name + "_epilogue");
        break;
    default:
        break;
    }
}

// Loads and stores, and addresses: an address is computed in x0, a value in x1 or x0.
void emitMemory(Image& im, const Inst& in, int localOff) {
    switch (in.op) {
    case Inst::Op::Local:
        frameAddress(im, X0, localOff);
        storeValue(im, in.dst, X0);
        break;
    case Inst::Op::Lea:
        frameAddress(im, X0, slotDisp(in.a.reg));
        storeValue(im, in.dst, X0);
        break;
    case Inst::Op::LeaSym:
        adrp(im, X0, in.func);
        addLo12(im, X0, X0, in.func);
        storeValue(im, in.dst, X0);
        break;
    case Inst::Op::Load: {
        int size = in.extra == 0 ? 8 : in.extra;
        if (in.scale > 0 && !in.args.empty()) {  // [base, index] or [base, index, lsl #s] (foldAddressesArm)
            const int rb = srcReg(im, in.a, X16), ri = srcReg(im, in.args[0], X17);
            if (fpHome(in.dst) >= 0 && (size == 4 || size == 8)) {
                ldrFR(im, fpHome(in.dst), rb, ri, size, in.scale > 1);
                break;
            }
            const int rd = dstReg(in.dst);
            ldrR(im, rd, rb, ri, size, in.scale > 1);  // 8 bytes or zero-extending (only those are folded)
            finish(im, in.dst, rd);
            break;
        }
        const int ra = srcReg(im, in.a, X0);
        if (fpHome(in.dst) >= 0 && (size == 4 || size == 8)) {
            ldrF(im, fpHome(in.dst), ra, 0, size);  // a float value straight into its V home
            break;
        }
        const int rd = dstReg(in.dst);
        if (size == 8 || in.uns) ldr(im, rd, ra, 0, size);
        else ldrs(im, rd, ra, 0, size);
        finish(im, in.dst, rd);
        break;
    }
    case Inst::Op::Store: {
        if (in.scale > 0 && !in.args.empty()) {  // [base, index] or [base, index, lsl #s] (foldAddressesArm)
            const int size = in.extra == 0 ? 8 : in.extra;
            const bool fpValue = fpHome(in.b) >= 0 && (size == 4 || size == 8);
            // the value first: a far stack slot is read through x17, which then holds the index
            const int rv = fpValue ? fpHome(in.b)
                           : in.b.kind == Operand::Kind::Imm && in.b.imm == 0 ? static_cast<int>(Zr) : srcReg(im, in.b, X1);
            const int rb = srcReg(im, in.a, X16), ri = srcReg(im, in.args[0], X17);
            if (fpValue) strFR(im, rv, rb, ri, size, in.scale > 1);
            else strR(im, rv, rb, ri, size, in.scale > 1);
            break;
        }
        const int ra = srcReg(im, in.a, X0);
        if (fpHome(in.b) >= 0 && (in.extra == 4 || in.extra == 8)) {
            strF(im, fpHome(in.b), ra, 0, in.extra);
            break;
        }
        const int rv = in.b.kind == Operand::Kind::Imm && in.b.imm == 0 ? static_cast<int>(Zr) : srcReg(im, in.b, X1);
        arm64::str(im, rv, ra, 0, in.extra == 0 ? 8 : in.extra);
        break;
    }
    case Inst::Op::GLoad: {
        int size = in.extra == 0 ? 8 : in.extra;
        adrp(im, X16, in.func);
        ldrLo12(im, X0, X16, in.func, size, size != 8 && !in.uns);
        storeValue(im, in.dst, X0);
        break;
    }
    case Inst::Op::GStore:
        loadTo(im, X0, in.a);
        adrp(im, X16, in.func);
        strLo12(im, X0, X16, in.func, in.extra == 0 ? 8 : in.extra);
        break;
    default:
        break;
    }
}

// Round F2 (AArch64 parity): address folding. A Load or Store whose address register was set once, just before it in
// the same block, by "a = b + i" or "a = b + (i << log2(size))", and read nowhere else, reads b and i itself: the
// register-offset form [b, i] or [b, i, lsl #s] (Arm ARM C6.2 LDR (register), STR (register)). The add and the shift
// go. As on x86-64 (x64/select.cpp foldAddresses) this rewrites selection's own copy of the function before registers
// are assigned, so b and i stay live up to the access: the access gets a = b, args[0] = i and scale = 1 or the size.
// Nothing between the add and the access may set b or i, call (a call writes caller-saved homes to their slots), or be a
// vector operation. Sign-extending narrow loads keep their own form.
void foldAddressesArm(Function& f) {
    std::map<int, int> defs, uses;
    for (const Block& blk : f.blocks)
        for (const Inst& in : blk.code) {
            if (in.dst >= 0) ++defs[in.dst];
            auto use = [&](const Operand& o) {
                if (o.kind == Operand::Kind::Reg) ++uses[o.reg];
            };
            use(in.a);
            use(in.b);
            for (const Operand& o : in.args) use(o);
            for (const Operand& o : in.memArgs) use(o);
            for (const Operand& o : in.fpArgs) use(o);
        }
    auto single = [&](int r) { return r >= f.params && defs[r] == 1 && uses[r] == 1; };
    for (Block& blk : f.blocks) {
        std::set<std::size_t> gone;
        for (std::size_t k = 0; k < blk.code.size(); ++k) {
            Inst& m = blk.code[k];
            if ((m.op != Inst::Op::Load && m.op != Inst::Op::Store) || m.a.kind != Operand::Kind::Reg || m.scale > 0 ||
                !m.args.empty() || !single(m.a.reg))
                continue;
            const int size = m.extra == 0 ? 8 : m.extra;
            if (size != 1 && size != 2 && size != 4 && size != 8) continue;
            if (m.op == Inst::Op::Load && size != 8 && !m.uns) continue;  // a sign-extending load: not folded
            std::size_t j = k;
            while (j > 0 && blk.code[j - 1].dst != m.a.reg) --j;
            if (j == 0 || gone.count(j - 1)) continue;
            const Inst& add = blk.code[j - 1];
            if (add.op != Inst::Op::Add || add.fp || add.low32 || add.a.kind != Operand::Kind::Reg ||
                add.b.kind != Operand::Kind::Reg)
                continue;
            int lg = 0;
            while ((1 << lg) < size) ++lg;
            Operand base = add.a, index = add.b;
            bool scaled = false;
            std::size_t from = j - 1, shlAt = 0;
            for (int side = 0; side < 2 && !scaled && lg > 0; ++side) {
                const Operand x = side ? add.a : add.b;  // the shifted one, if any
                if (!single(x.reg)) continue;
                std::size_t i = j - 1;
                while (i > 0 && blk.code[i - 1].dst != x.reg) --i;
                if (i == 0 || gone.count(i - 1)) continue;
                const Inst& sh = blk.code[i - 1];
                if (sh.op != Inst::Op::Shl || sh.fp || sh.low32 || sh.a.kind != Operand::Kind::Reg ||
                    sh.b.kind != Operand::Kind::Imm || sh.b.imm != lg)
                    continue;
                base = side ? add.b : add.a;
                index = sh.a;
                scaled = true;
                from = i - 1;
                shlAt = i - 1;
            }
            bool clean = base.reg != m.a.reg && index.reg != m.a.reg;
            for (std::size_t t = from + 1; t < k && clean; ++t) {
                const Inst& x = blk.code[t];
                if (t == j - 1) continue;
                if (x.op == Inst::Op::Call || x.op == Inst::Op::Vec || x.dst == base.reg || x.dst == index.reg) clean = false;
            }
            if (!clean) continue;
            gone.insert(j - 1);
            if (scaled) gone.insert(shlAt);
            m.a = base;
            m.args = {index};
            m.scale = scaled ? size : 1;
        }
        if (gone.empty()) continue;
        std::vector<Inst> kept;
        for (std::size_t k = 0; k < blk.code.size(); ++k)
            if (!gone.count(k)) kept.push_back(blk.code[k]);
        blk.code = std::move(kept);
    }
}

}  // namespace

void selectFunction(Image& im, const Function& original) {
    Function f = original;
    foldAddressesArm(f);
    im.arch = Arch::Arm64;
    FloatPool pool;
    pool.callee = kFpCallee;
    pool.caller = kFpCaller;
    pool.calleeKeepsVectors = false;  // AAPCS64 5.1.2: a callee keeps only the low 64 bits of v8-v15
    RegHomes homes = assignRegs(f, pool);
    curHomes = &homes;
    curFusedCmp.clear();
    curSelCond.clear();
    curBrCond.clear();
    curNext.clear();
    for (std::size_t bi = 0; bi + 1 < f.blocks.size(); ++bi)
        if (!f.blocks[bi].code.empty()) curNext[&f.blocks[bi].code.back()] = f.blocks[bi + 1].name;
    {
        std::map<int, int> uses;
        for (const Block& blk : f.blocks)
            for (const Inst& in : blk.code) {
                auto use = [&](const Operand& o) {
                    if (o.kind == Operand::Kind::Reg) ++uses[o.reg];
                };
                use(in.a);
                use(in.b);
                for (const Operand& o : in.args) use(o);
                for (const Operand& o : in.memArgs) use(o);
                for (const Operand& o : in.fpArgs) use(o);
            }
        for (const Block& blk : f.blocks)
            for (std::size_t i = 0; i + 1 < blk.code.size(); ++i) {
                const Inst& c = blk.code[i];
                const bool cmp = c.op == Inst::Op::Ceq || c.op == Inst::Op::Cne || c.op == Inst::Op::Clt ||
                                 c.op == Inst::Op::Cle || c.op == Inst::Op::Cgt || c.op == Inst::Op::Cge;
                if (!cmp || c.fp || c.dst < 0) continue;
                std::size_t k = i + 1;
                while (k < blk.code.size() && blk.code[k].op == Inst::Op::Select &&
                       blk.code[k].a.kind == Operand::Kind::Reg && blk.code[k].a.reg == c.dst)
                    ++k;
                const int n = static_cast<int>(k - i - 1);
                if (n == 0 && blk.code[i + 1].op == Inst::Op::Br && blk.code[i + 1].a.kind == Operand::Kind::Reg &&
                    blk.code[i + 1].a.reg == c.dst && uses[c.dst] == 1) {
                    curFusedCmp.insert(&c);  // cmp; b.cond
                    curBrCond[&blk.code[i + 1]] = condFor(c.op, c.uns);
                    continue;
                }
                if (n == 0 || uses[c.dst] != n) continue;
                curFusedCmp.insert(&c);
                for (std::size_t j = i + 1; j < k; ++j) curSelCond[&blk.code[j]] = condFor(c.op, c.uns);
            }
    }
    std::size_t start = im.bytes.size();
    im.labels[f.name] = start;
    // Frame, from x29 down: one 8-byte slot per value, the locals, the saved registers.
    int slots = static_cast<int>(homes.home.size());
    if (f.params > slots) slots = f.params;
    for (int v : f.fpParams)
        if (v + 1 > slots) slots = v + 1;
    int cursor = slots * 8;
    std::vector<int> localOff;
    for (const Block& blk : f.blocks) {
        for (const Inst& in : blk.code) {
            if (in.op != Inst::Op::Local) continue;
            int n = static_cast<int>(in.a.imm);
            if (n < 0) n = 0;
            cursor += (n + 7) & ~7;
            localOff.push_back(-cursor);
        }
    }
    const std::vector<char> vecRegs = vectorRegs(f);
    curVecSlot.assign(static_cast<std::size_t>(slots), 0);
    for (std::size_t v = 0; v < vecRegs.size() && v < curVecSlot.size(); ++v) {
        if (!vecRegs[v]) continue;
        cursor += 16;
        curVecSlot[v] = -cursor;
    }
    int saveBase = cursor;
    cursor += static_cast<int>(homes.saved.size()) * 8;
    std::vector<int> fpSaveDisp;  // the low 64 bits of each callee-saved V register used (AAPCS64 5.1.2)
    for (std::size_t i = 0; i < homes.fsaved.size(); ++i) {
        cursor += 8;
        fpSaveDisp.push_back(-cursor);
    }
    int used = alignStack(cursor);
    std::vector<int> saveDisp;
    for (std::size_t i = 0; i < homes.saved.size(); ++i)
        saveDisp.push_back(-(saveBase + 8 * (static_cast<int>(i) + 1)));
    // The frame record, then the frame. Each step is recorded for the unwind tables (Image::frames, obj/eh_frame.hpp),
    // places counted from the stack pointer the prologue ends with (x29 - used).
    Image::Frame frame;
    frame.start = start;
    using Step = Image::FrameStep;
    stp(im, X29, X30, Sp, -16, 1);
    frame.prolog.push_back({Step::Alloc, im.bytes.size(), 0, 16});
    frame.prolog.push_back({Step::SaveGp, im.bytes.size(), X29, used});
    frame.prolog.push_back({Step::SaveGp, im.bytes.size(), X30, used + 8});
    movSp(im, X29, Sp);
    frame.frameReg = X29;
    frame.frameRegAt = im.bytes.size();
    adjustSp(im, used, true);
    if (used) frame.prolog.push_back({Step::Alloc, im.bytes.size(), 0, used});
    for (std::size_t i = 0; i < homes.saved.size(); ++i) {
        frameMem(im, true, kPhys[homes.saved[i]], saveDisp[i], 8);
        frame.prolog.push_back({Step::SaveGp, im.bytes.size(), kPhys[homes.saved[i]], used + saveDisp[i]});
    }
    for (std::size_t i = 0; i < homes.fsaved.size(); ++i) {
        frameMemFp(im, true, fpPhys(homes.fsaved[i]), fpSaveDisp[i], 8);
        frame.prolog.push_back({Step::SaveXmm, im.bytes.size(), fpPhys(homes.fsaved[i]), used + fpSaveDisp[i]});
    }
    frame.prologEnd = im.bytes.size();
    im.frames.push_back(frame);
    int inRegs = f.params < kAapcsIntArgRegs ? f.params : kAapcsIntArgRegs;
    // Each parameter register straight to its home (no home is an argument register: x19-x23, x9-x14, v8-v31), else
    // to its slot; a variadic function keeps every one in its slot as well (its save area is read through them).
    for (int i = 0; i < inRegs; ++i) {
        if (f.varIntNamed < 0 && homeOf(i) >= 0) movReg(im, kPhys[homeOf(i)], kAapcsIntArgs[i]);
        else if (f.varIntNamed < 0 && fpHome(i) >= 0) fmovFromGp(im, fpHome(i), kAapcsIntArgs[i], true);
        else frameMem(im, true, kAapcsIntArgs[i], slotDisp(i), 8);
    }
    if (f.varIntNamed >= 0 && !localOff.empty()) {
        // The save area of a variadic function (CallConv::varArgs): x0-x7, then q0-q7, in the first local.
        int base = localOff[0];
        for (int i = 0; i < kAapcsIntArgRegs; ++i) frameMem(im, true, kAapcsIntArgs[i], base + 8 * i, 8);
        for (int i = 0; i < kAapcsFpArgRegs; ++i) frameMemFp(im, true, i, base + 64 + 16 * i, 16);
    }
    for (int i = 0; i < inRegs && f.varIntNamed >= 0; ++i) {
        int h = homeOf(i);
        if (h >= 0) frameMem(im, false, kPhys[h], slotDisp(i), 8);
        else if (fpHome(i) >= 0) frameMemFp(im, false, fpHome(i), slotDisp(i), 8);  // an integer parameter used as a float
    }
    for (int i = kAapcsIntArgRegs; i < f.params; ++i) {
        frameMem(im, false, X0, 16 + 8 * (i - kAapcsIntArgRegs), 8);  // above the frame record
        storeValue(im, i, X0);
    }
    for (std::size_t i = 0; i < f.fpParams.size() && i < static_cast<std::size_t>(kAapcsFpArgRegs); ++i) {
        int w = i < f.fpParamWidths.size() ? f.fpParamWidths[i] : 8;
        storeFp(im, static_cast<int>(i), f.fpParams[i], w);
    }
    // the code, block by block; then the return sequence at "<function>_epilogue"
    selectBlocks(im, f, start, localOff, homes, [&](const Inst& in, int off) { emitMemory(im, in, off); },
                 [&](const Inst& in, const auto& spill, const auto& reload) { emitInst(im, f, in, spill, reload); });
    fillJumpTables(im, curTables);
    for (std::size_t i = 0; i < homes.saved.size(); ++i)
        frameMem(im, false, kPhys[homes.saved[i]], saveDisp[i], 8);
    for (std::size_t i = 0; i < homes.fsaved.size(); ++i)
        frameMemFp(im, false, fpPhys(homes.fsaved[i]), fpSaveDisp[i], 8);
    movSp(im, Sp, X29);
    ldp(im, X29, X30, Sp, 16, 2);
    im.frames.back().epilog = im.bytes.size();
    ret(im);
    im.frames.back().end = im.bytes.size();
    curHomes = nullptr;
    addFunctionSymbol(im, f, start);
}

}  // namespace arm64
}  // namespace okaycodegen
