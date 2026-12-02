// x86-64 instruction selection: each IR instruction becomes machine code through the encoder
// (x64/encode.hpp); integer values live in the registers assignRegs gave them or in stack slots,
// calls follow the System V AMD64 ABI (x64/abi_sysv.hpp). Moved here from okay-cc's elf.cpp,
// unchanged (OkayCodegen stage 1). Encodings from the Intel SDM vol. 2.
#include "x64/select.hpp"

#include "x64/abi_sysv.hpp"
#include "x64/abi_win64.hpp"
#include "x64/encode.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace okaycodegen {
namespace x64 {
namespace {

const int kPhys[] = {Rbx, R12, R13, R14, R15, Rsi, Rdi, R8, R9, R10, R11};
const RegHomes* curHomes = nullptr;
Target curTarget = Target::SysV;

bool onWin() { return curTarget == Target::Win64; }
int intArgRegCount() { return onWin() ? kWin64IntArgRegs : kSysvIntArgRegs; }
int intArgReg(int i) { return onWin() ? kWin64IntArgs[i] : kSysvIntArgs[i]; }

// Win64 cases that are not done yet are refused with a reason (the first one is kept).
void refuse(Image& im, const std::string& why) {
    if (im.bad) return;
    im.bad = true;
    im.why = why;
}

bool sysvOnlyBuiltin(const std::string& f) {
    return f == "__okay_setjmp" || f == "__okay_longjmp" || f == "syscall" || f == "__okay_sigreturn" ||
           (f.compare(0, 14, "__okay_atomic_") == 0) || f == "__okay_cpuid" || f == "__okay_xgetbv";
}

int homeOf(int v) {
    if (!curHomes || v < 0 || v >= static_cast<int>(curHomes->home.size())) return -1;
    return curHomes->home[static_cast<std::size_t>(v)];
}


// The atomic operations of okay-cc's <atomic> (atomicText below has them as text), encoded
// from the Intel SDM vol. 2: F0 is LOCK, 48 is REX.W, ModRM 37 is [rdi] with rsi, 17 is [rdi] with
// rdx, F0 (as ModRM) is rax with rsi, C6 is eax with sil, C0 is eax with al; 66 makes an operand 16
// bits; 0F B6 and 0F B7 zero-extend a byte and a word.
const std::vector<unsigned char>* atomicCode(const std::string& f) {
    static const std::map<std::string, std::vector<unsigned char>> table = {
        {"__okay_atomic_xadd8", {0xF0, 0x48, 0x0F, 0xC1, 0x37, 0x48, 0x89, 0xF0}},
        {"__okay_atomic_xadd4", {0xF0, 0x0F, 0xC1, 0x37, 0x89, 0xF0}},
        {"__okay_atomic_xchg8", {0x48, 0x87, 0x37, 0x48, 0x89, 0xF0}},
        {"__okay_atomic_xchg4", {0x87, 0x37, 0x89, 0xF0}},
        {"__okay_atomic_xadd2", {0x66, 0xF0, 0x0F, 0xC1, 0x37, 0x0F, 0xB7, 0xC6}},
        {"__okay_atomic_xadd1", {0xF0, 0x40, 0x0F, 0xC0, 0x37, 0x40, 0x0F, 0xB6, 0xC6}},
        {"__okay_atomic_xchg2", {0x66, 0x87, 0x37, 0x0F, 0xB7, 0xC6}},
        {"__okay_atomic_xchg1", {0x40, 0x86, 0x37, 0x40, 0x0F, 0xB6, 0xC6}},
        {"__okay_atomic_cas2", {0x89, 0xF0, 0x66, 0xF0, 0x0F, 0xB1, 0x17, 0x0F, 0xB7, 0xC0}},
        {"__okay_atomic_cas8", {0x48, 0x89, 0xF0, 0xF0, 0x48, 0x0F, 0xB1, 0x17}},
        {"__okay_atomic_cas4", {0x89, 0xF0, 0xF0, 0x0F, 0xB1, 0x17}},
        {"__okay_atomic_cas1", {0x89, 0xF0, 0xF0, 0x0F, 0xB0, 0x17, 0x0F, 0xB6, 0xC0}},
        {"__okay_atomic_fence", {0x0F, 0xAE, 0xF0}},
        // Inline assembly (parser.cpp parseAsmStmt), from the Intel SDM vol. 2 encodings: CPUID is
        // 0F A2 (eax, ecx in; eax, ebx, ecx, edx out), XGETBV is 0F 01 D0 (ecx in; edx:eax out).
        // __okay_cpuid(leaf in edi, sub in esi, out in rdx): push rbx (53, CPUID writes it and the
        // register allocator keeps values there across calls); mov r10, rdx (49 89 D2); mov eax, edi
        // (89 F8); mov ecx, esi (89 F1); cpuid; mov [r10], eax (41 89 02); mov [r10+4], ebx
        // (41 89 5A 04); mov [r10+8], ecx (41 89 4A 08); mov [r10+12], edx (41 89 52 0C); pop rbx (5B).
        {"__okay_cpuid", {0x53, 0x49, 0x89, 0xD2, 0x89, 0xF8, 0x89, 0xF1, 0x0F, 0xA2, 0x41, 0x89, 0x02, 0x41, 0x89,
                          0x5A, 0x04, 0x41, 0x89, 0x4A, 0x08, 0x41, 0x89, 0x52, 0x0C, 0x5B}},
        // __okay_xgetbv(ecx in edi, out in rsi): mov ecx, edi (89 F9); xgetbv; mov [rsi], eax
        // (89 06); mov [rsi+12], edx (89 56 0C).
        {"__okay_xgetbv", {0x89, 0xF9, 0x0F, 0x01, 0xD0, 0x89, 0x06, 0x89, 0x56, 0x0C}},
    };
    auto it = table.find(f);
    return it == table.end() ? nullptr : &it->second;
}

// The same sequences as text, for the listing.
std::string atomicText(const std::string& f) {
    static const std::map<std::string, std::string> table = {
        {"__okay_atomic_xadd8", "lock xadd [rdi], rsi; mov rax, rsi"},
        {"__okay_atomic_xadd4", "lock xadd [rdi], esi; mov eax, esi"},
        {"__okay_atomic_xchg8", "xchg [rdi], rsi; mov rax, rsi"},
        {"__okay_atomic_xchg4", "xchg [rdi], esi; mov eax, esi"},
        {"__okay_atomic_xadd2", "lock xadd [rdi], si; movzx eax, si"},
        {"__okay_atomic_xadd1", "lock xadd [rdi], sil; movzx eax, sil"},
        {"__okay_atomic_xchg2", "xchg [rdi], si; movzx eax, si"},
        {"__okay_atomic_xchg1", "xchg [rdi], sil; movzx eax, sil"},
        {"__okay_atomic_cas2", "mov eax, esi; lock cmpxchg [rdi], dx; movzx eax, ax"},
        {"__okay_atomic_cas8", "mov rax, rsi; lock cmpxchg [rdi], rdx"},
        {"__okay_atomic_cas4", "mov eax, esi; lock cmpxchg [rdi], edx"},
        {"__okay_atomic_cas1", "mov eax, esi; lock cmpxchg [rdi], dl; movzx eax, al"},
        {"__okay_atomic_fence", "mfence"},
        {"__okay_cpuid", "push rbx; mov r10, rdx; mov eax, edi; mov ecx, esi; cpuid; mov [r10], eax; "
                         "mov [r10+4], ebx; mov [r10+8], ecx; mov [r10+12], edx; pop rbx"},
        {"__okay_xgetbv", "mov ecx, edi; xgetbv; mov [rsi], eax; mov [rsi+12], edx"},
    };
    auto it = table.find(f);
    return it == table.end() ? f : it->second;
}

int slotDisp(int reg) { return -8 * (reg + 1); }

void movRaxSlot(Image& im, int slot) { movDisp(im, slotDisp(slot), Rax, false); }

void movRcxSlot(Image& im, int slot) { movDisp(im, slotDisp(slot), Rcx, false); }

void movSlotRax(Image& im, int slot) {
    int h = homeOf(slot);
    if (h >= 0) {
        movReg(im, kPhys[h], Rax);
        return;
    }
    movDisp(im, slotDisp(slot), Rax, true);
}

void loadRax(Image& im, const Operand& o) {
    if (o.kind == Operand::Kind::Imm) movImm(im, Rax, o.imm);
    else if (homeOf(o.reg) >= 0) movReg(im, Rax, kPhys[homeOf(o.reg)]);
    else movRaxSlot(im, o.reg);
}

void loadRcx(Image& im, const Operand& o) {
    if (o.kind == Operand::Kind::Imm) movImm(im, Rcx, o.imm);
    else if (homeOf(o.reg) >= 0) movReg(im, Rcx, kPhys[homeOf(o.reg)]);
    else movRcxSlot(im, o.reg);
}

std::string blockName(const std::string& func, const std::string& block) { return func + "_" + block; }

int slotCount(const Function& f) {
    int n = f.params;
    for (const Block& b : f.blocks) {
        for (const Inst& in : b.code) {
            if (in.dst >= n) n = in.dst + 1;
            if (in.a.kind == Operand::Kind::Reg && in.a.reg >= n) n = in.a.reg + 1;
            if (in.b.kind == Operand::Kind::Reg && in.b.reg >= n) n = in.b.reg + 1;
            for (const Operand& arg : in.args) {
                if (arg.kind == Operand::Kind::Reg && arg.reg >= n) n = arg.reg + 1;
            }
        }
    }
    return n;
}

int ccByte(Inst::Op op, bool uns) {
    if (uns) {
        switch (op) {
        case Inst::Op::Clt: return 0x92;
        case Inst::Op::Cge: return 0x93;
        case Inst::Op::Cle: return 0x96;
        case Inst::Op::Cgt: return 0x97;
        case Inst::Op::Ceq: return 0x94;
        case Inst::Op::Cne: return 0x95;
        default: return 0x94;
        }
    }
    switch (op) {
    case Inst::Op::Ceq: return 0x94;
    case Inst::Op::Cne: return 0x95;
    case Inst::Op::Clt: return 0x9C;
    case Inst::Op::Cle: return 0x9E;
    case Inst::Op::Cgt: return 0x9F;
    case Inst::Op::Cge: return 0x9D;
    default: return 0x94;
    }
}

void emitBin(Image& im, const Inst& in) {
    loadRax(im, in.a);
    if (in.b.kind == Operand::Kind::Imm && (in.op == Inst::Op::Add || in.op == Inst::Op::Sub) &&
        in.b.imm >= -2147483648LL && in.b.imm <= 2147483647LL) {
        aluImm(im, Rax, static_cast<std::int32_t>(in.b.imm), in.op == Inst::Op::Add ? 0 : 5);
    } else {
        loadRcx(im, in.b);
        int opcode = 0x01;
        if (in.op == Inst::Op::Sub) opcode = 0x29;
        else if (in.op == Inst::Op::And) opcode = 0x21;
        else if (in.op == Inst::Op::Or) opcode = 0x09;
        else if (in.op == Inst::Op::Xor) opcode = 0x31;
        aluReg(im, opcode, Rax, Rcx);
    }
    movSlotRax(im, in.dst);
}

void loadXmm(Image& im, const Operand& o, int xmm, int width) {
    if (o.kind == Operand::Kind::Imm) {
        movImm(im, Rax, o.imm);
        movqXmmRax(im, xmm, true);
        return;
    }
    xmmMem(im, xmm, slotDisp(o.reg), width, false);
}

void storeXmm(Image& im, int xmm, int dst, int width) { xmmMem(im, xmm, slotDisp(dst), width, true); }

bool listed(int v, const std::vector<int>& xs) {
    for (int x : xs)
        if (x == v) return true;
    return false;
}

void loadRaxCall(Image& im, const Operand& o, const std::vector<int>& spilled) {
    if (o.kind == Operand::Kind::Reg && listed(o.reg, spilled)) movRaxSlot(im, o.reg);
    else loadRax(im, o);
}

void emitInst(Image& im, const Function& f, const Inst& in, const std::vector<int>& spilled,
              const std::vector<int>& reload) {
    if (in.fp && in.op == Inst::Op::Cvt) {
        int src = in.extra;
        int code = in.b.kind == Operand::Kind::Imm ? static_cast<int>(in.b.imm) : 8;
        int dstW = code < 0 ? -code : code;
        if (src == 0) {
            loadRax(im, in.a);
            note(im, [&] { return std::string(code <= 4 ? "cvtsi2ss" : "cvtsi2sd") + " xmm0, rax"; });
            u8(im, code <= 4 ? 0xF3 : 0xF2);
            u8(im, 0x48);
            u8(im, 0x0F);
            u8(im, 0x2A);
            u8(im, modrm(3, 0, Rax));
            storeXmm(im, 0, in.dst, dstW);
        } else if (code <= 0) {
            loadXmm(im, in.a, 0, src);
            note(im, [&] {
                return std::string(src <= 4 ? "cvttss2si " : "cvttsd2si ") + (dstW > 4 ? "rax" : "eax") + ", xmm0" +
                       (dstW <= 4 ? "; movsxd rax, eax" : "");
            });
            u8(im, src <= 4 ? 0xF3 : 0xF2);
            if (dstW > 4) u8(im, 0x48);
            u8(im, 0x0F);
            u8(im, 0x2C);
            u8(im, modrm(3, Rax, 0));
            if (dstW <= 4) {
                u8(im, 0x48);
                u8(im, 0x63);
                u8(im, modrm(3, Rax, Rax));
            }
            movSlotRax(im, in.dst);
        } else {
            loadXmm(im, in.a, 0, src);
            if (src <= 4 && dstW == 8) {
                note(im, [] { return std::string("cvtss2sd xmm0, xmm0"); });
                u8(im, 0xF3);
                u8(im, 0x0F);
                u8(im, 0x5A);
                u8(im, modrm(3, 0, 0));
            } else if (src == 8 && dstW <= 4) {
                note(im, [] { return std::string("cvtsd2ss xmm0, xmm0"); });
                u8(im, 0xF2);
                u8(im, 0x0F);
                u8(im, 0x5A);
                u8(im, modrm(3, 0, 0));
            }
            storeXmm(im, 0, in.dst, dstW);
        }
        return;
    }
    if (in.fp && in.op == Inst::Op::Sqrt) {
        // SQRTSD xmm0, xmm1 (F2 0F 51 /r) or SQRTSS (F3 0F 51 /r), Intel SDM vol. 2.
        loadXmm(im, in.a, 1, in.extra);
        fpBin(im, in.extra, 0x51);
        storeXmm(im, 0, in.dst, in.extra);
        return;
    }
    if (in.fp && (in.op == Inst::Op::Add || in.op == Inst::Op::Sub || in.op == Inst::Op::Mul || in.op == Inst::Op::Div)) {
        loadXmm(im, in.a, 0, in.extra);
        loadXmm(im, in.b, 1, in.extra);
        int op = 0x58;
        if (in.op == Inst::Op::Sub) op = 0x5C;
        else if (in.op == Inst::Op::Mul) op = 0x59;
        else if (in.op == Inst::Op::Div) op = 0x5E;
        fpBin(im, in.extra, op);
        storeXmm(im, 0, in.dst, in.extra);
        return;
    }
    if (in.fp && (in.op == Inst::Op::Ceq || in.op == Inst::Op::Cne || in.op == Inst::Op::Clt || in.op == Inst::Op::Cle ||
                  in.op == Inst::Op::Cgt || in.op == Inst::Op::Cge)) {
        loadXmm(im, in.a, 0, in.extra);
        loadXmm(im, in.b, 1, in.extra);
        note(im, [&] { return std::string(in.extra <= 4 ? "ucomiss" : "ucomisd") + " xmm0, xmm1"; });
        if (in.extra <= 4) u8(im, 0x0F);
        else {
            u8(im, 0x66);
            u8(im, 0x0F);
        }
        u8(im, 0x2E);
        u8(im, modrm(3, 0, 1));
        auto setOne = [&](int cc) {
            note(im, [&] { return "set" + ccName(cc) + " al"; });
            u8(im, 0x0F);
            u8(im, cc);
            u8(im, modrm(3, 0, Rax));
        };
        if (in.op == Inst::Op::Ceq || in.op == Inst::Op::Cne || in.op == Inst::Op::Clt || in.op == Inst::Op::Cle) {
            int cc = in.op == Inst::Op::Ceq ? 0x94 : in.op == Inst::Op::Cne ? 0x95 : in.op == Inst::Op::Clt ? 0x92 : 0x96;
            setOne(cc);
            note(im, [&] { return in.op == Inst::Op::Cne ? std::string("setp cl; or al, cl") : std::string("setnp cl; and al, cl"); });
            u8(im, 0x0F);
            u8(im, in.op == Inst::Op::Cne ? 0x9A : 0x9B);
            u8(im, modrm(3, 0, Rcx));
            u8(im, in.op == Inst::Op::Cne ? 0x08 : 0x20);
            u8(im, modrm(3, Rcx, Rax));
        } else {
            setOne(in.op == Inst::Op::Cgt ? 0x97 : 0x93);
        }
        note(im, [] { return std::string("movzx rax, al"); });
        u8(im, 0x48);
        u8(im, 0x0F);
        u8(im, 0xB6);
        u8(im, modrm(3, Rax, Rax));
        movSlotRax(im, in.dst);
        return;
    }
    switch (in.op) {
    case Inst::Op::Mov:
        loadRax(im, in.a);
        sext(im, in.extra, in.uns);
        movSlotRax(im, in.dst);
        break;
    case Inst::Op::Add:
    case Inst::Op::Sub:
    case Inst::Op::And:
    case Inst::Op::Or:
    case Inst::Op::Xor:
        emitBin(im, in);
        break;
    case Inst::Op::Mul:
        loadRax(im, in.a);
        loadRcx(im, in.b);
        imulReg(im, Rax, Rcx);
        movSlotRax(im, in.dst);
        break;
    case Inst::Op::Shl:
    case Inst::Op::Shr:
        loadRax(im, in.a);
        loadRcx(im, in.b);
        shiftCl(im, Rax, in.op == Inst::Op::Shl ? 4 : (in.arith ? 7 : 5));  // SHL /4, SHR /5, SAR /7
        movSlotRax(im, in.dst);
        break;
    case Inst::Op::Div:
    case Inst::Op::Mod:
        loadRax(im, in.a);
        note(im, [&] { return std::string(in.uns ? "xor edx, edx" : "cqo"); });
        if (in.uns) {
            u8(im, 0x31);  // xor edx, edx: the high half of an unsigned dividend
            u8(im, modrm(3, 2, 2));
        } else {
            u8(im, 0x48);  // cqo
            u8(im, 0x99);
        }
        loadRcx(im, in.b);
        unaryF7(im, Rcx, in.uns ? 6 : 7);  // DIV /6, IDIV /7
        if (in.op == Inst::Op::Div) movSlotRax(im, in.dst);
        else {
            movReg(im, Rax, Rdx);
            movSlotRax(im, in.dst);
        }
        break;
    case Inst::Op::Neg:
        loadRax(im, in.a);
        unaryF7(im, Rax, 3);
        movSlotRax(im, in.dst);
        break;
    case Inst::Op::Not:
        loadRax(im, in.a);
        unaryF7(im, Rax, 2);
        movSlotRax(im, in.dst);
        break;
    case Inst::Op::Ceq:
    case Inst::Op::Cne:
    case Inst::Op::Clt:
    case Inst::Op::Cle:
    case Inst::Op::Cgt:
    case Inst::Op::Cge:
        loadRax(im, in.a);
        loadRcx(im, in.b);
        aluReg(im, 0x39, Rax, Rcx);
        setcc(im, ccByte(in.op, in.uns));
        movzxAl(im);
        movSlotRax(im, in.dst);
        break;
    case Inst::Op::Jmp:
        jmpRel(im, blockName(f.name, in.label));
        break;
    case Inst::Op::Br:
        loadRax(im, in.a);
        aluReg(im, 0x85, Rax, Rax);
        jneRel(im, blockName(f.name, in.label));
        jmpRel(im, blockName(f.name, in.label2));
        break;
    case Inst::Op::LeaFrame:
        leaRaxRbp(im, static_cast<std::int32_t>(in.a.imm));
        movSlotRax(im, in.dst);
        break;
    case Inst::Op::Call: {
        for (int v : spilled) movDisp(im, slotDisp(v), kPhys[homeOf(v)], true);
        const bool w = onWin();
        const int regLimit = intArgRegCount();
        if (w) {
            if (!in.fpArgs.empty() && !in.args.empty()) {
                refuse(im, "Windows x64: a call with integer and float arguments needs argument positions in the IR");
            } else if (in.fpArgs.size() > static_cast<std::size_t>(kWin64FpArgRegs)) {
                refuse(im, "Windows x64: more than four float arguments are not done yet");
            } else if (in.variadic && !in.fpArgs.empty()) {
                refuse(im, "Windows x64: a variadic call with a float argument is not done yet");
            } else if (sysvOnlyBuiltin(in.func)) {
                refuse(im, "Windows x64: " + in.func + " is a System V built-in");
            }
        }
        int nstack = 0;
        if (!in.memArgs.empty()) {
            nstack = static_cast<int>(in.memArgs.size());
            if (w && nstack % 2) aluImm(im, Rsp, 8, 5);  // keeps the stack 16-byte aligned at the call
            for (int i = nstack - 1; i >= 0; --i) {
                loadRaxCall(im, in.memArgs[static_cast<std::size_t>(i)], spilled);
                pushReg(im, Rax);
            }
        } else {
            nstack = static_cast<int>(in.args.size()) > regLimit ? static_cast<int>(in.args.size()) - regLimit : 0;
            if (nstack % 2) aluImm(im, Rsp, 8, 5);
            for (int i = nstack - 1; i >= 0; --i) {
                loadRaxCall(im, in.args[static_cast<std::size_t>(regLimit + i)], spilled);
                pushReg(im, Rax);
            }
        }
        int nreg = static_cast<int>(in.args.size()) < regLimit ? static_cast<int>(in.args.size()) : regLimit;
        if (!in.memArgs.empty()) nreg = static_cast<int>(in.args.size());
        for (int i = 0; i < nreg && i < regLimit; ++i) {
            loadRaxCall(im, in.args[static_cast<std::size_t>(i)], spilled);
            movReg(im, intArgReg(i), Rax);
        }
        // Windows x64: the 32 bytes of shadow space sit between the return address and the stack arguments.
        if (w) aluImm(im, Rsp, kWin64ShadowBytes, 5);
        if (in.func.empty()) {
            // a call through a pointer: the float and double arguments in xmm0-7 as well (System V
            // AMD64 ABI 3.2.3), al their count for a variadic one
            for (std::size_t i = 0; i < in.fpArgs.size() && i < 8; ++i)
                loadXmm(im, in.fpArgs[i], static_cast<int>(i), i < in.fpWidths.size() ? in.fpWidths[i] : 8);
            loadRaxCall(im, in.a, spilled);
            if (in.variadic && !w) {
                note(im, [&] {
                    return "mov r11, rax; mov eax, " + std::to_string(in.fpArgs.size() < 8 ? in.fpArgs.size() : 8) +
                           "; call r11";
                });
                u8(im, 0x49);  // mov r11, rax
                u8(im, 0x89);
                u8(im, 0xC3);
                u8(im, 0xB8);  // mov eax, n
                u32(im, static_cast<std::uint32_t>(in.fpArgs.size() < 8 ? in.fpArgs.size() : 8));
                u8(im, 0x41);
                u8(im, 0xFF);
                u8(im, 0xD3);
            } else {
                note(im, [] { return std::string("call rax"); });
                u8(im, 0xFF);
                u8(im, 0xD0);
            }
        } else if (in.func == "__okay_setjmp") {
            // The register state of a try frame goes to buf (rdi): rbx rbp r12 r13 r14 r15 rsp and the
            // address after this sequence. Entered again by __okay_longjmp with rax = 1.
            static const unsigned char save[] = {0x48, 0x89, 0x1F, 0x48, 0x89, 0x6F, 0x08, 0x4C, 0x89, 0x67, 0x10,
                                                 0x4C, 0x89, 0x6F, 0x18, 0x4C, 0x89, 0x77, 0x20, 0x4C, 0x89, 0x7F,
                                                 0x28, 0x48, 0x89, 0x67, 0x30};
            note(im, [] {
                return std::string("mov [rdi], rbx; mov [rdi+8], rbp; mov [rdi+16], r12; mov [rdi+24], r13; "
                                   "mov [rdi+32], r14; mov [rdi+40], r15; mov [rdi+48], rsp; lea rax, [rip+6]; "
                                   "mov [rdi+56], rax; xor eax, eax");
            });
            for (unsigned char c : save) u8(im, c);
            u8(im, 0x48);  // lea rax, [rip + 6]
            u8(im, 0x8D);
            u8(im, 0x05);
            u32(im, 6);
            u8(im, 0x48);  // mov [rdi + 56], rax
            u8(im, 0x89);
            u8(im, 0x47);
            u8(im, 0x38);
            u8(im, 0x31);  // xor eax, eax
            u8(im, 0xC0);
        } else if (in.func == "__okay_longjmp") {
            // buf in rdi, value in rsi: restore the registers and jump to the saved address.
            static const unsigned char restore[] = {0x48, 0x89, 0xF0, 0x48, 0x8B, 0x1F, 0x48, 0x8B, 0x6F, 0x08,
                                                    0x4C, 0x8B, 0x67, 0x10, 0x4C, 0x8B, 0x6F, 0x18, 0x4C, 0x8B,
                                                    0x77, 0x20, 0x4C, 0x8B, 0x7F, 0x28, 0x48, 0x8B, 0x67, 0x30,
                                                    0xFF, 0x67, 0x38};
            note(im, [] {
                return std::string("mov rax, rsi; mov rbx, [rdi]; mov rbp, [rdi+8]; mov r12, [rdi+16]; "
                                   "mov r13, [rdi+24]; mov r14, [rdi+32]; mov r15, [rdi+40]; mov rsp, [rdi+48]; "
                                   "jmp [rdi+56]");
            });
            for (unsigned char c : restore) u8(im, c);
        } else if (const std::vector<unsigned char>* seq = atomicCode(in.func)) {
            note(im, [&] { return atomicText(in.func); });
            for (unsigned char c : *seq) u8(im, c);
        } else if (in.func == "syscall") {
            // Linux syscall: C call syscall(number, a, b, c[, d[, e[, f]]]) is already in rdi, rsi, rdx,
            // rcx, r8, r9 and (f) on the stack; the kernel takes the fourth argument in r10, the fifth
            // in r8 and the sixth in r9 (mmap's offset).
            movReg(im, Rax, Rdi);
            movReg(im, Rdi, Rsi);
            movReg(im, Rsi, Rdx);
            movReg(im, Rdx, Rcx);
            note(im, [&] {
                return std::string("mov r10, r8; mov r8, r9") +
                       (in.args.size() >= 7 || !in.memArgs.empty() ? "; mov r9, [rsp]" : "") + "; syscall";
            });
            u8(im, 0x4D);  // mov r10, r8
            u8(im, 0x89);
            u8(im, 0xC2);
            u8(im, 0x4D);  // mov r8, r9
            u8(im, 0x89);
            u8(im, 0xC8);
            if (in.args.size() >= 7 || !in.memArgs.empty()) {
                u8(im, 0x4C);  // mov r9, [rsp]
                u8(im, 0x8B);
                u8(im, 0x0C);
                u8(im, 0x24);
            }
            u8(im, 0x0F);
            u8(im, 0x05);
        } else if (in.func == "__okay_sigreturn") {
            // The restorer of a signal handler (lib/signal.c): leave undoes this function's frame
            // (push rbp; mov rbp, rsp; ...), so rsp is where the kernel put the signal frame, then
            // rt_sigreturn (15). It does not come back.
            note(im, [] { return std::string("leave; mov eax, 15; syscall"); });
            u8(im, 0xC9);  // leave
            u8(im, 0xB8);  // mov eax, 15
            u32(im, 15);
            u8(im, 0x0F);  // syscall
            u8(im, 0x05);
        } else {
            for (std::size_t i = 0; i < in.fpArgs.size() && i < 8; ++i)
                loadXmm(im, in.fpArgs[i], static_cast<int>(i), i < in.fpWidths.size() ? in.fpWidths[i] : 8);
            if (in.variadic && !w) {
                int n = static_cast<int>(in.fpArgs.size() < 8 ? in.fpArgs.size() : 8);
                note(im, [&] { return "mov eax, " + std::to_string(n); });
                u8(im, 0xB8);
                u32(im, static_cast<std::uint32_t>(n));
            }
            callRel(im, in.func);
        }
        if (w) {
            // the pad, the stack arguments and the shadow space
            aluImm(im, Rsp, kWin64ShadowBytes + 8 * (nstack + (nstack % 2)), 0);
        } else if (nstack) {
            int bytes = in.memArgs.empty() ? 8 * (nstack + (nstack % 2)) : 8 * nstack;
            aluImm(im, Rsp, bytes, 0);
        }
        if (in.fp && in.dst >= 0) storeXmm(im, 0, in.dst, in.extra);
        else if (in.dst >= 0) movSlotRax(im, in.dst);
        if (in.b.kind == Operand::Kind::Reg) {
            int h = homeOf(in.b.reg);
            if (h >= 0) movReg(im, kPhys[h], Rdx);
            else movDisp(im, slotDisp(in.b.reg), Rdx, true);
        }
        for (int v : reload) movDisp(im, slotDisp(v), kPhys[homeOf(v)], false);
        break;
    }
    case Inst::Op::Ret:
        if (in.fp) {
            loadXmm(im, in.a, 0, in.extra);
            jmpRel(im, f.name + "_epilogue");
            break;
        }
        if (in.b.kind != Operand::Kind::None) {
            if (in.b.kind == Operand::Kind::Imm) movImm(im, Rdx, in.b.imm);
            else if (homeOf(in.b.reg) >= 0) movReg(im, Rdx, kPhys[homeOf(in.b.reg)]);
            else movDisp(im, slotDisp(in.b.reg), Rdx, false);
        }
        if (in.a.kind != Operand::Kind::None) {
            loadRax(im, in.a);
            sext(im, in.extra, in.uns);
        }
        jmpRel(im, f.name + "_epilogue");
        break;
    default:
        break;
    }
}

void emitMem(Image& im, const Inst& in, int localOff) {
    switch (in.op) {
    case Inst::Op::Local:
        leaRaxRbp(im, localOff);
        movSlotRax(im, in.dst);
        break;
    case Inst::Op::Lea:
        leaRaxRbp(im, slotDisp(in.a.reg));
        movSlotRax(im, in.dst);
        break;
    case Inst::Op::LeaSym:
        leaRaxRip(im, in.func);
        movSlotRax(im, in.dst);
        break;
    case Inst::Op::Load:
        loadRax(im, in.a);
        loadMemRax(im, in.extra, in.uns);
        movSlotRax(im, in.dst);
        break;
    case Inst::Op::Store:
        loadRax(im, in.a);
        loadRcx(im, in.b);
        storeMemRcx(im, in.extra);
        break;
    case Inst::Op::GLoad:
        loadRipRax(im, in.func, in.extra, in.uns);
        movSlotRax(im, in.dst);
        break;
    case Inst::Op::GStore:
        loadRax(im, in.a);
        storeRipRax(im, in.func, in.extra);
        break;
    default:
        break;
    }
}

}  // namespace

void selectFunction(Image& im, const Function& f, Target target) {
    curTarget = target;
    const bool win = onWin();
    RegHomes homes = assignRegs(f);
    if (win) {
        // rsi and rdi are caller-saved in System V (assignRegs treats them so) but the callee keeps them on
        // Windows x64: a function that uses one saves and restores it like rbx and r12-r15.
        for (int idx : {5, 6}) {
            bool used = false;
            for (int home : homes.home) used = used || home == idx;
            if (used) homes.saved.push_back(idx);
        }
        if (f.varIntNamed >= 0) refuse(im, "Windows x64: a variadic function is not done yet");
        if (!f.fpParams.empty() && (f.params > 0 || f.fpParams.size() > static_cast<std::size_t>(kWin64FpArgRegs)))
            refuse(im, "Windows x64: integer and float parameters together (positions) are not done yet");
    }
    curHomes = &homes;
    std::size_t start = im.bytes.size();
    im.labels[f.name] = start;
    int slots = slotCount(f);
    int cursor = slots * 8;
    std::vector<int> localOff;
    for (const Block& b : f.blocks) {
        for (const Inst& in : b.code) {
            if (in.op != Inst::Op::Local) continue;
            int n = static_cast<int>(in.a.imm);
            if (n < 0) n = 0;
            if (n % 8) n += 8 - (n % 8);
            cursor += n;
            localOff.push_back(-cursor);
        }
    }
    int saveBase = cursor;
    cursor += static_cast<int>(homes.saved.size()) * 8;
    int used = cursor;
    if (used % 16) used += 8;
    std::vector<int> saveDisp;
    for (std::size_t i = 0; i < homes.saved.size(); ++i)
        saveDisp.push_back(-(saveBase + 8 * (static_cast<int>(i) + 1)));
    pushReg(im, Rbp);
    movReg(im, Rbp, Rsp);
    if (win && used >= 4096) {
        // Windows grows the stack one guard page at a time: touch each page in turn (the job of __chkstk).
        int left = used;
        for (; left >= 4096; left -= 4096) {
            aluImm(im, Rsp, 4096, 5);
            note(im, [] { return std::string("test [rsp], rax"); });
            u8(im, 0x48);  // test [rsp], rax (Intel SDM: TEST r/m64, r64 is REX.W 85 /r, SIB 24)
            u8(im, 0x85);
            u8(im, 0x04);
            u8(im, 0x24);
        }
        if (left) aluImm(im, Rsp, left, 5);
    } else if (used) {
        aluImm(im, Rsp, used, 5);
    }
    for (std::size_t i = 0; i < homes.saved.size(); ++i)
        movDisp(im, saveDisp[i], kPhys[homes.saved[i]], true);
    const int regLimit = intArgRegCount();
    int nreg = f.params < regLimit ? f.params : regLimit;
    for (int i = 0; i < nreg; ++i) {
        movReg(im, Rax, intArgReg(i));
        movDisp(im, slotDisp(i), Rax, true);
    }
    if (f.varIntNamed >= 0 && !localOff.empty()) {
        int base = localOff[0];
        for (int i = 0; i < 8; ++i) {
            note(im, [&] { return "movdqu " + rbpAt(base + 48 + 16 * i) + ", xmm" + std::to_string(i); });
            u8(im, 0xF3);
            u8(im, 0x0F);
            u8(im, 0x7F);
            u8(im, modrm(2, i, Rbp));
            i32(im, base + 48 + 16 * i);
        }
        for (int i = 0; i < 6; ++i) movDisp(im, base + 8 * i, kSysvIntArgs[i], true);
    }
    for (int i = 0; i < nreg; ++i) {
        int h = homeOf(i);
        if (h < 0) continue;
        movDisp(im, slotDisp(i), Rax, false);
        movReg(im, kPhys[h], Rax);
    }
    for (int i = regLimit; i < f.params; ++i) {
        // above the saved rbp and the return address (and, on Windows, the caller's 32-byte shadow space)
        int disp = (win ? 16 + kWin64ShadowBytes : 16) + 8 * (i - regLimit);
        movDisp(im, disp, Rax, false);
        movSlotRax(im, i);
    }
    for (std::size_t i = 0; i < f.fpParams.size(); ++i) {
        int w = i < f.fpParamWidths.size() ? f.fpParamWidths[i] : 8;
        xmmMem(im, static_cast<int>(i), slotDisp(f.fpParams[i]), w, true);
    }
    int localIndex = 0;
    for (int bi = 0; bi < static_cast<int>(f.blocks.size()); ++bi) {
        const Block& b = f.blocks[static_cast<std::size_t>(bi)];
        im.labels[blockName(f.name, b.name)] = im.bytes.size();
        for (int ii = 0; ii < static_cast<int>(b.code.size()); ++ii) {
            const Inst& in = b.code[static_cast<std::size_t>(ii)];
            bool mem = in.op == Inst::Op::Local || in.op == Inst::Op::Lea || in.op == Inst::Op::LeaSym ||
                       in.op == Inst::Op::Load || in.op == Inst::Op::Store || in.op == Inst::Op::GLoad ||
                       in.op == Inst::Op::GStore;
            if (mem) {
                int off = 0;
                if (in.op == Inst::Op::Local) off = localOff[static_cast<std::size_t>(localIndex++)];
                emitMem(im, in, off);
            } else {
                emitInst(im, f, in, homes.spill[static_cast<std::size_t>(bi)][static_cast<std::size_t>(ii)],
                         homes.reload[static_cast<std::size_t>(bi)][static_cast<std::size_t>(ii)]);
            }
        }
    }
    im.labels[f.name + "_epilogue"] = im.bytes.size();
    for (std::size_t i = 0; i < homes.saved.size(); ++i)
        movDisp(im, saveDisp[i], kPhys[homes.saved[i]], false);
    movReg(im, Rsp, Rbp);
    popReg(im, Rbp);
    note(im, [] { return std::string("ret"); });
    u8(im, 0xC3);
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


}  // namespace x64
}  // namespace okaycodegen
