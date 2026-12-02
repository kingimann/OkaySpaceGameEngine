// AArch64 instruction selection: each IR instruction becomes machine code through the encoder
// (arm64/encode.hpp). The plan is the one x64/select.cpp uses: every value has an 8-byte stack slot
// at [x29 - 8 * (v + 1)], assignRegs gives some values a register, and a handful of scratch
// registers do the work of one IR instruction. Calls follow AAPCS64 (arm64/abi_aapcs64.hpp). Written
// from the Arm Architecture Reference Manual for A-profile (instruction semantics), the AAPCS64
// document (calls) and the Linux arm64 system call ABI (x8 = number, svc #0, x0-x5 = arguments).
//
// Registers: x0, x1, x2 are the scratch of one instruction (as rax, rcx, rdx are on x86-64); x16
// and x17 are scratch for addresses and far frame offsets; values live in x19-x23 (callee-saved) or
// x9-x14 (caller-saved, written to their slots around a call); d0 and d1 are the float scratch.
#include "arm64/select.hpp"

#include "arm64/abi_aapcs64.hpp"
#include "arm64/encode.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace okaycodegen {
namespace arm64 {
namespace {

// The homes assignRegs hands out: indexes 0-4 survive calls (x19-x23), 5-10 do not (x9-x14).
const int kPhys[] = {X19, X20, X21, X22, X23, X9, X10, X11, X12, X13, X14};
const RegHomes* curHomes = nullptr;

int homeOf(int v) {
    if (!curHomes || v < 0 || v >= static_cast<int>(curHomes->home.size())) return -1;
    return curHomes->home[static_cast<std::size_t>(v)];
}

int slotDisp(int v) { return -8 * (v + 1); }

bool listed(int v, const std::vector<int>& xs) {
    for (int x : xs)
        if (x == v) return true;
    return false;
}

std::string blockLabel(const std::string& func, const std::string& block) { return func + "_" + block; }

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
        if (h >= 0 && !(spilled && listed(o.reg, *spilled))) movReg(im, rd, kPhys[h]);
        else frameMem(im, false, rd, slotDisp(o.reg), 8);
    }
}

void storeValue(Image& im, int v, int rs) {
    int h = homeOf(v);
    if (h >= 0) movReg(im, kPhys[h], rs);
    else frameMem(im, true, rs, slotDisp(v), 8);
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

void loadFp(Image& im, int fd, const Operand& o, int width) {
    if (o.kind == Operand::Kind::Imm) {
        movImm(im, X16, o.imm);
        fmovFromGp(im, fd, X16, true);
        return;
    }
    frameMemFp(im, false, fd, slotDisp(o.reg), width <= 4 ? 4 : 8);
}

void storeFp(Image& im, int fd, int dst, int width) { frameMemFp(im, true, fd, slotDisp(dst), width <= 4 ? 4 : 8); }

void emitBinary(Image& im, const Inst& in) {
    loadTo(im, X0, in.a);
    bool addSub = in.op == Inst::Op::Add || in.op == Inst::Op::Sub;
    if (in.b.kind == Operand::Kind::Imm && addSub && in.b.imm >= -4095 && in.b.imm <= 4095) {
        bool subtract = (in.op == Inst::Op::Sub) != (in.b.imm < 0);
        auto mag = static_cast<unsigned>(in.b.imm < 0 ? -in.b.imm : in.b.imm);
        if (subtract) subImm(im, X0, X0, mag);
        else addImm(im, X0, X0, mag);
    } else {
        loadTo(im, X1, in.b);
        switch (in.op) {
        case Inst::Op::Sub: subReg(im, X0, X0, X1); break;
        case Inst::Op::And: andReg(im, X0, X0, X1); break;
        case Inst::Op::Or: orrReg(im, X0, X0, X1); break;
        case Inst::Op::Xor: eorReg(im, X0, X0, X1); break;
        default: addReg(im, X0, X0, X1); break;
        }
    }
    storeValue(im, in.dst, X0);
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
    if (name.compare(0, kPrefix.size(), kPrefix) != 0) return false;
    std::string op = name.substr(kPrefix.size());
    if (op == "fence") {
        dmbIsh(im);
        return true;
    }
    if (op.size() != 5 && op.size() != 4) return false;
    int size = op.back() - '0';
    if (size != 1 && size != 2 && size != 4 && size != 8) return false;
    std::string kind = op.substr(0, op.size() - 1);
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
    for (int v : spilled) frameMem(im, true, kPhys[homeOf(v)], slotDisp(v), 8);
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
    for (int v : reload) frameMem(im, false, kPhys[homeOf(v)], slotDisp(v), 8);
}

void emitConvert(Image& im, const Inst& in) {
    int src = in.extra;
    int code = in.b.kind == Operand::Kind::Imm ? static_cast<int>(in.b.imm) : 8;
    int dstWidth = code < 0 ? -code : code;
    if (src == 0) {  // integer to float
        loadTo(im, X0, in.a);
        scvtf(im, 0, X0, code > 4);
        storeFp(im, 0, in.dst, dstWidth);
    } else if (code <= 0) {  // float to integer, toward zero
        loadFp(im, 0, in.a, src);
        fcvtzs(im, X0, 0, src > 4, dstWidth > 4);
        if (dstWidth <= 4) sxtw(im, X0, X0);
        storeValue(im, in.dst, X0);
    } else {  // float to float
        loadFp(im, 0, in.a, src);
        if (src <= 4 && dstWidth == 8) fcvt(im, 0, 0, true);
        else if (src == 8 && dstWidth <= 4) fcvt(im, 0, 0, false);
        storeFp(im, 0, in.dst, dstWidth);
    }
}

void emitFloat(Image& im, const Inst& in) {
    bool dbl = in.extra > 4;
    switch (in.op) {
    case Inst::Op::Sqrt:
        loadFp(im, 1, in.a, in.extra);
        fsqrt(im, 0, 1, dbl);
        storeFp(im, 0, in.dst, in.extra);
        break;
    case Inst::Op::Add:
    case Inst::Op::Sub:
    case Inst::Op::Mul:
    case Inst::Op::Div:
        loadFp(im, 0, in.a, in.extra);
        loadFp(im, 1, in.b, in.extra);
        if (in.op == Inst::Op::Add) fadd(im, 0, 0, 1, dbl);
        else if (in.op == Inst::Op::Sub) fsub(im, 0, 0, 1, dbl);
        else if (in.op == Inst::Op::Mul) fmul(im, 0, 0, 1, dbl);
        else fdiv(im, 0, 0, 1, dbl);
        storeFp(im, 0, in.dst, in.extra);
        break;
    default:  // a comparison
        loadFp(im, 0, in.a, in.extra);
        loadFp(im, 1, in.b, in.extra);
        fcmp(im, 0, 1, dbl);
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

void emitInst(Image& im, const Function& f, const Inst& in, const std::vector<int>& spilled,
              const std::vector<int>& reload) {
    if (in.fp && in.op == Inst::Op::Cvt) return emitConvert(im, in);
    if (isFloatOp(in)) return emitFloat(im, in);
    switch (in.op) {
    case Inst::Op::Mov:
        loadTo(im, X0, in.a);
        extend(im, X0, in.extra, in.uns);
        storeValue(im, in.dst, X0);
        break;
    case Inst::Op::Add:
    case Inst::Op::Sub:
    case Inst::Op::And:
    case Inst::Op::Or:
    case Inst::Op::Xor:
        emitBinary(im, in);
        break;
    case Inst::Op::Mul:
        loadTo(im, X0, in.a);
        loadTo(im, X1, in.b);
        mul(im, X0, X0, X1);
        storeValue(im, in.dst, X0);
        break;
    case Inst::Op::Shl:
    case Inst::Op::Shr:
        loadTo(im, X0, in.a);
        loadTo(im, X1, in.b);
        if (in.op == Inst::Op::Shl) lslv(im, X0, X0, X1);
        else if (in.arith) asrv(im, X0, X0, X1);
        else lsrv(im, X0, X0, X1);
        storeValue(im, in.dst, X0);
        break;
    case Inst::Op::Div:
    case Inst::Op::Mod:
        loadTo(im, X0, in.a);
        loadTo(im, X1, in.b);
        if (in.uns) udiv(im, X2, X0, X1);
        else sdiv(im, X2, X0, X1);
        if (in.op == Inst::Op::Mod) msub(im, X0, X2, X1, X0);  // a - (a / b) * b
        else movReg(im, X0, X2);
        storeValue(im, in.dst, X0);
        break;
    case Inst::Op::Neg:
        loadTo(im, X0, in.a);
        negReg(im, X0, X0);
        storeValue(im, in.dst, X0);
        break;
    case Inst::Op::Not:
        loadTo(im, X0, in.a);
        mvnReg(im, X0, X0);
        storeValue(im, in.dst, X0);
        break;
    case Inst::Op::Ceq:
    case Inst::Op::Cne:
    case Inst::Op::Clt:
    case Inst::Op::Cle:
    case Inst::Op::Cgt:
    case Inst::Op::Cge:
        loadTo(im, X0, in.a);
        loadTo(im, X1, in.b);
        cmpReg(im, X0, X1);
        cset(im, X0, condFor(in.op, in.uns));
        storeValue(im, in.dst, X0);
        break;
    case Inst::Op::Jmp:
        b(im, blockLabel(f.name, in.label));
        break;
    case Inst::Op::Br:
        // A conditional branch reaches only 1 MiB, a plain one 128 MiB: skip over one plain branch.
        loadTo(im, X0, in.a);
        cbzRel(im, X0, 2);
        b(im, blockLabel(f.name, in.label));
        b(im, blockLabel(f.name, in.label2));
        break;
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
        loadTo(im, X0, in.a);
        int size = in.extra == 0 ? 8 : in.extra;
        if (size == 8 || in.uns) ldr(im, X0, X0, 0, size);
        else ldrs(im, X0, X0, 0, size);
        storeValue(im, in.dst, X0);
        break;
    }
    case Inst::Op::Store:
        loadTo(im, X0, in.a);
        loadTo(im, X1, in.b);
        arm64::str(im, X1, X0, 0, in.extra == 0 ? 8 : in.extra);
        break;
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

bool isMemoryOp(Inst::Op op) {
    return op == Inst::Op::Local || op == Inst::Op::Lea || op == Inst::Op::LeaSym || op == Inst::Op::Load ||
           op == Inst::Op::Store || op == Inst::Op::GLoad || op == Inst::Op::GStore;
}

}  // namespace

void selectFunction(Image& im, const Function& f) {
    im.arch = Arch::Arm64;
    RegHomes homes = assignRegs(f);
    curHomes = &homes;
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
    int saveBase = cursor;
    cursor += static_cast<int>(homes.saved.size()) * 8;
    int used = alignStack(cursor);
    std::vector<int> saveDisp;
    for (std::size_t i = 0; i < homes.saved.size(); ++i)
        saveDisp.push_back(-(saveBase + 8 * (static_cast<int>(i) + 1)));
    // The frame record, then the frame.
    stp(im, X29, X30, Sp, -16, 1);
    movSp(im, X29, Sp);
    adjustSp(im, used, true);
    for (std::size_t i = 0; i < homes.saved.size(); ++i)
        frameMem(im, true, kPhys[homes.saved[i]], saveDisp[i], 8);
    int inRegs = f.params < kAapcsIntArgRegs ? f.params : kAapcsIntArgRegs;
    for (int i = 0; i < inRegs; ++i) frameMem(im, true, kAapcsIntArgs[i], slotDisp(i), 8);
    if (f.varIntNamed >= 0 && !localOff.empty()) {
        // The save area of a variadic function (CallConv::varArgs): x0-x7, then q0-q7, in the first local.
        int base = localOff[0];
        for (int i = 0; i < kAapcsIntArgRegs; ++i) frameMem(im, true, kAapcsIntArgs[i], base + 8 * i, 8);
        for (int i = 0; i < kAapcsFpArgRegs; ++i) frameMemFp(im, true, i, base + 64 + 16 * i, 16);
    }
    for (int i = 0; i < inRegs; ++i) {
        int h = homeOf(i);
        if (h >= 0) frameMem(im, false, kPhys[h], slotDisp(i), 8);
    }
    for (int i = kAapcsIntArgRegs; i < f.params; ++i) {
        frameMem(im, false, X0, 16 + 8 * (i - kAapcsIntArgRegs), 8);  // above the frame record
        storeValue(im, i, X0);
    }
    for (std::size_t i = 0; i < f.fpParams.size() && i < static_cast<std::size_t>(kAapcsFpArgRegs); ++i) {
        int w = i < f.fpParamWidths.size() ? f.fpParamWidths[i] : 8;
        storeFp(im, static_cast<int>(i), f.fpParams[i], w);
    }
    int localIndex = 0;
    for (int bi = 0; bi < static_cast<int>(f.blocks.size()); ++bi) {
        const Block& blk = f.blocks[static_cast<std::size_t>(bi)];
        im.labels[blockLabel(f.name, blk.name)] = im.bytes.size();
        for (int ii = 0; ii < static_cast<int>(blk.code.size()); ++ii) {
            const Inst& in = blk.code[static_cast<std::size_t>(ii)];
            if (isMemoryOp(in.op)) {
                int off = 0;
                if (in.op == Inst::Op::Local) off = localOff[static_cast<std::size_t>(localIndex++)];
                emitMemory(im, in, off);
            } else {
                emitInst(im, f, in, homes.spill[static_cast<std::size_t>(bi)][static_cast<std::size_t>(ii)],
                         homes.reload[static_cast<std::size_t>(bi)][static_cast<std::size_t>(ii)]);
            }
        }
    }
    im.labels[f.name + "_epilogue"] = im.bytes.size();
    for (std::size_t i = 0; i < homes.saved.size(); ++i)
        frameMem(im, false, kPhys[homes.saved[i]], saveDisp[i], 8);
    movSp(im, Sp, X29);
    ldp(im, X29, X30, Sp, 16, 2);
    ret(im);
    curHomes = nullptr;
    Image::Pub p;
    p.name = f.name;
    p.off = start;
    p.sec = 1;
    p.size = static_cast<int>(im.bytes.size() - start);
    p.func = true;
    p.global = !f.localSym;
    p.weak = f.weakSym;
    im.pubs.push_back(p);
}

}  // namespace arm64
}  // namespace okaycodegen
