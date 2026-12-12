// x86-64 instruction selection: each IR instruction becomes machine code through the encoder
// (x64/encode.hpp); integer values live in the registers assignRegs gave them or in stack slots,
// calls follow the System V AMD64 ABI (x64/abi_sysv.hpp). Moved here from okay-cc's elf.cpp,
// unchanged (OkayCodegen stage 1). Encodings from the Intel SDM vol. 2.
#include "x64/select.hpp"

#include "obj/debug_info.hpp"
#include "x64/abi_sysv.hpp"
#include "x64/abi_win64.hpp"
#include "x64/encode.hpp"
#include "x64/vector.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace okaycodegen {
namespace x64 {
namespace {

const int kPhys[] = {Rbx, R12, R13, R14, R15, Rsi, Rdi, R8, R9, R10, R11};
const RegHomes* curHomes = nullptr;
Target curTarget = Target::SysV;
// Vector values (design note 61): the 16-byte slot of each one ([rbp + curVecSlot[v]], 0 for a value that is not a
// vector), and the 64 bytes of scratch memory one vector instruction may use.
std::vector<int> curVecSlot;
int curVecScratch = 0;
bool curHasVec = false;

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
           (f.compare(0, 14, "__okay_atomic_") == 0) || f == "__okay_cpuid" || f == "__okay_xgetbv" ||
           f == "__okay_tp_get" || f == "__okay_tp_get_gs" || f == "__okay_thread_start" || f == "__okay_spin_hint";
}

int homeOf(int v) {
    if (!curHomes || v < 0 || v >= static_cast<int>(curHomes->home.size())) return -1;
    return curHomes->home[static_cast<std::size_t>(v)];
}

// Float homes (RegHomes::fhome) as xmm registers. System V AMD64 psABI 3.2.1: every xmm register is caller-saved, and
// xmm0-xmm7 carry arguments; the homes are xmm8-xmm15 first, then xmm2-xmm7 (a value there that a call reads is read
// from its slot, where the call's spill put it, and the parameters that arrive in a register another parameter's home
// takes go through their slots; see emitInst's Call and selectFunction). Microsoft x64: xmm6-xmm15 are callee-saved (all 128 bits),
// xmm0-xmm3 carry arguments and xmm4, xmm5 are free scratch: homes 0-9 are xmm6-xmm15, 10 and 11 are xmm4, xmm5.
// xmm0 and xmm1 stay the scratch of one instruction on both.
const int kFpSysV[] = {8, 9, 10, 11, 12, 13, 14, 15, 2, 3, 4, 5, 6, 7};
const int kFpWin[] = {6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 4, 5};
// System V in a function with vector instructions: xmm2 and xmm3 stay free too, the scratch of x64/vector.cpp (Microsoft
// x64's homes already leave xmm0-xmm3 free).
const int kFpSysVVec[] = {8, 9, 10, 11, 12, 13, 14, 15, 4, 5, 6, 7};

FloatPool floatPool(Target t, bool vectors) {
    FloatPool p;
    if (t == Target::Win64) {
        p.callee = 10;
        p.caller = 2;
    } else {
        p.caller = vectors ? 12 : 14;
    }
    return p;
}

// The xmm register that holds float value v, or -1 when it lives in its stack slot.
int fpHome(int v) {
    if (!curHomes || v < 0 || v >= static_cast<int>(curHomes->fhome.size())) return -1;
    int i = curHomes->fhome[static_cast<std::size_t>(v)];
    if (i < 0) return -1;
    if (curTarget == Target::Win64) return kFpWin[i];
    return curHasVec ? kFpSysVVec[i] : kFpSysV[i];
}
int fpHome(const Operand& o) { return o.kind == Operand::Kind::Reg ? fpHome(o.reg) : -1; }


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
        // Threads (OkayScript's okay.sync and okay.thread, design note 30). An aligned load or store of 1 to 8 bytes is
        // atomic on x86-64, and the memory model (Intel SDM vol. 3, 9.2) gives a load acquire and a store release
        // order without a fence: load{1,2,4,8}(ptr rdi) zero-extends into rax; store{N}(ptr rdi, value rsi) is the
        // release store (a sequentially consistent store is xchg{N} above).
        {"__okay_atomic_load1", {0x0F, 0xB6, 0x07}},
        {"__okay_atomic_load2", {0x0F, 0xB7, 0x07}},
        {"__okay_atomic_load4", {0x8B, 0x07}},
        {"__okay_atomic_load8", {0x48, 0x8B, 0x07}},
        {"__okay_atomic_store1", {0x40, 0x88, 0x37}},
        {"__okay_atomic_store2", {0x66, 0x89, 0x37}},
        {"__okay_atomic_store4", {0x89, 0x37}},
        {"__okay_atomic_store8", {0x48, 0x89, 0x37}},
        // __okay_tp_get(): the thread pointer, the first word of the thread's block at fs:0 (64 is the FS segment
        // prefix, ModRM 04 with SIB 25 an absolute disp32 of 0). The block's first word is its own address.
        {"__okay_tp_get", {0x64, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00}},
        // __okay_tp_get_gs(): the same through GS (65), for a program whose C library owns FS (OkayScript's hosted
        // programs set GS's base with arch_prctl(ARCH_SET_GS)).
        {"__okay_tp_get_gs", {0x65, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00}},
        // __okay_spin_hint(): PAUSE (F3 90), for a loop that waits on a value another thread changes.
        {"__okay_spin_hint", {0xF3, 0x90}},
        // __okay_thread_start(flags rdi, stack top rsi, tid word rdx, entry rcx, argument r8): Linux clone (56) with
        // the new thread's stack holding entry and argument; the kernel takes the child's tid address in r10. The
        // parent gets the child's id or -errno in rax. The child (rax 0, rsp the new stack) clears rbp (the end of the
        // frame chain), pops the entry and the argument (into rcx: the fourth System V argument and the first
        // Microsoft x64 one) and calls the entry, which ends the thread and does not come back (ud2 if it does).
        // From the clone(2) and syscall(2) manual pages and the Intel SDM vol. 2 encodings.
        {"__okay_thread_start", {0x48, 0x89, 0x4E, 0xF0, 0x4C, 0x89, 0x46, 0xF8, 0x48, 0x83, 0xEE, 0x10, 0x49, 0x89,
                                 0xD2, 0xB8, 0x38, 0x00, 0x00, 0x00, 0x0F, 0x05, 0x48, 0x85, 0xC0, 0x75, 0x08, 0x31,
                                 0xED, 0x58, 0x59, 0xFF, 0xD0, 0x0F, 0x0B}},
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
        {"__okay_atomic_load1", "movzx eax, byte [rdi]"},
        {"__okay_atomic_load2", "movzx eax, word [rdi]"},
        {"__okay_atomic_load4", "mov eax, [rdi]"},
        {"__okay_atomic_load8", "mov rax, [rdi]"},
        {"__okay_atomic_store1", "mov [rdi], sil"},
        {"__okay_atomic_store2", "mov [rdi], si"},
        {"__okay_atomic_store4", "mov [rdi], esi"},
        {"__okay_atomic_store8", "mov [rdi], rsi"},
        {"__okay_tp_get", "mov rax, fs:[0]"},
        {"__okay_tp_get_gs", "mov rax, gs:[0]"},
        {"__okay_spin_hint", "pause"},
        {"__okay_thread_start", "mov [rsi-16], rcx; mov [rsi-8], r8; sub rsi, 16; mov r10, rdx; mov eax, 56; syscall; "
                                "test rax, rax; jnz 1f; xor ebp, ebp; pop rax; pop rcx; call rax; ud2; 1:"},
        {"__okay_cpuid", "push rbx; mov r10, rdx; mov eax, edi; mov ecx, esi; cpuid; mov [r10], eax; "
                         "mov [r10+4], ebx; mov [r10+8], ecx; mov [r10+12], edx; pop rbx"},
        {"__okay_xgetbv", "mov ecx, edi; xgetbv; mov [rsi], eax; mov [rsi+12], edx"},
    };
    auto it = table.find(f);
    return it == table.end() ? f : it->second;
}

int slotDisp(int reg) { return -8 * (reg + 1); }


// The constant pool of the function being selected: the 8-byte float constants its instructions read, placed after its
// return instruction (8-aligned, in .text, which is readable) and read rip-relative (sseRip). Each value once. The
// scalar SSE forms that read them (movss, movsd, addsd, ucomisd, ...) need no alignment; XORPS and the other 16-byte
// forms are never given a pool operand (they load it into a register first).
std::vector<std::uint64_t> curPool;
std::string curPoolOwner;

std::string poolName(std::size_t i) { return curPoolOwner + "#fc" + std::to_string(i); }

std::string poolLabel(std::int64_t bits) {
    const auto v = static_cast<std::uint64_t>(bits);
    for (std::size_t i = 0; i < curPool.size(); ++i)
        if (curPool[i] == v) return poolName(i);
    curPool.push_back(v);
    return poolName(curPool.size() - 1);
}

// The pool after the function's code: int3 padding to 8, then each constant (little-endian), labelled for the fixes.
void emitPool(Image& im) {
    if (curPool.empty()) return;
    while (im.bytes.size() % 8) u8(im, 0xCC);
    for (std::size_t i = 0; i < curPool.size(); ++i) {
        im.labels[poolName(i)] = im.bytes.size();
        const std::uint64_t v = curPool[i];
        note(im, [&] { return ".quad " + std::to_string(static_cast<std::int64_t>(v)); });
        for (int k = 0; k < 8; ++k) u8(im, static_cast<unsigned>((v >> (8 * k)) & 0xff));
    }
    curPool.clear();
}

void movRaxSlot(Image& im, int slot) { movDisp(im, slotDisp(slot), Rax, false); }

void movRcxSlot(Image& im, int slot) { movDisp(im, slotDisp(slot), Rcx, false); }

// An integer instruction that writes or reads a float value moves its bits from or to the value's xmm home (movq).
void movSlotRax(Image& im, int slot) {
    int h = homeOf(slot);
    if (h >= 0) {
        movReg(im, kPhys[h], Rax);
        return;
    }
    if (fpHome(slot) >= 0) {
        movqXmmGp(im, fpHome(slot), Rax, true);
        return;
    }
    movDisp(im, slotDisp(slot), Rax, true);
}

void loadRax(Image& im, const Operand& o) {
    if (o.kind == Operand::Kind::Imm) movImm(im, Rax, o.imm);
    else if (homeOf(o.reg) >= 0) movReg(im, Rax, kPhys[homeOf(o.reg)]);
    else if (fpHome(o.reg) >= 0) movqXmmGp(im, fpHome(o.reg), Rax, false);
    else movRaxSlot(im, o.reg);
}

void loadRcx(Image& im, const Operand& o) {
    if (o.kind == Operand::Kind::Imm) movImm(im, Rcx, o.imm);
    else if (homeOf(o.reg) >= 0) movReg(im, Rcx, kPhys[homeOf(o.reg)]);
    else if (fpHome(o.reg) >= 0) movqXmmGp(im, fpHome(o.reg), Rcx, false);
    else movRcxSlot(im, o.reg);
}


// One 8-byte slot per vreg (slotDisp), for every vreg the function names: the register homes' count (assignRegs counts
// every operand, the float arguments and float parameters too), and never fewer than the parameters. A vreg seen only
// as a float argument or float parameter once had no slot here, so its spill wrote over the first saved register's
// place (a float parameter passed on to a call in a function with few other vregs; the Game UI's RingStep).
int slotCount(const Function& f, const RegHomes& homes) {
    int n = static_cast<int>(homes.home.size());
    if (f.params > n) n = f.params;
    for (int v : f.fpParams)
        if (v + 1 > n) n = v + 1;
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

// xmm = the operand: a constant (through rax), the value's xmm home, or its stack slot (width bytes).
void loadXmm(Image& im, const Operand& o, int xmm, int width) {
    if (o.kind == Operand::Kind::Imm) {
        if (o.imm == 0) {
            sse(im, "xorps", 0, 0x57, xmm, xmm);
            return;
        }
        // movss / movsd from the function's constant pool: one instruction instead of mov rax, imm64 and movq
        sseRip(im, width <= 4 ? "movss" : "movsd", width <= 4 ? 0xF3 : 0xF2, 0x10, xmm, poolLabel(o.imm));
        return;
    }
    int h = fpHome(o.reg);
    if (h >= 0) {
        if (h != xmm) movaps(im, xmm, h);
        return;
    }
    if (homeOf(o.reg) >= 0) {
        movqXmmGp(im, xmm, kPhys[homeOf(o.reg)], true);
        return;
    }
    xmmMem(im, xmm, slotDisp(o.reg), width, false);
}

void storeXmm(Image& im, int xmm, int dst, int width) {
    int h = fpHome(dst);
    if (h >= 0) {
        if (h != xmm) movaps(im, h, xmm);
        return;
    }
    if (homeOf(dst) >= 0) {
        movqXmmGp(im, xmm, kPhys[homeOf(dst)], false);
        return;
    }
    xmmMem(im, xmm, slotDisp(dst), width, true);
}

// reg = reg <op> the operand: its xmm home, its stack slot as the memory operand, or (a constant) through xmm1.
// Only for the scalar forms, which read 4 or 8 bytes of memory; reg is never xmm1.
void fpWith(Image& im, const char* name, int prefix, int opcode, int reg, const Operand& o, int width) {
    if (o.kind == Operand::Kind::Reg && fpHome(o.reg) >= 0) {
        sse(im, name, prefix, opcode, reg, fpHome(o.reg));
    } else if (o.kind == Operand::Kind::Reg && homeOf(o.reg) < 0) {
        sseFrame(im, name, prefix, opcode, reg, slotDisp(o.reg));
    } else if (o.kind == Operand::Kind::Imm) {
        sseRip(im, name, prefix, opcode, reg, poolLabel(o.imm));  // the constant as a memory operand
    } else {
        loadXmm(im, o, 1, width);
        sse(im, name, prefix, opcode, reg, 1);
    }
}

// The scalar SSE forms that write only the low lanes of their destination (CVTSI2SS/SD, CVTSS2SD, CVTSD2SS,
// SQRTSS/SD) keep the rest of the register, so the CPU makes the result wait on the register's previous value; in a
// loop that chains each step onto the last (Intel's and AMD's optimisation manuals on partial register writes). XORPS
// of a register with itself is the zeroing idiom both recognise as having no input. Done for a home only (as for
// CVTSI2SS/SD), and never when the operand is already in that register, whose value the instruction reads. Only the
// upper lanes change, which no scalar float operation reads, so results stay bit for bit the same.
void breakFpDep(Image& im, int acc, const Operand& o) {
    if (acc == 0) return;
    if (o.kind == Operand::Kind::Reg && fpHome(o.reg) == acc) return;
    sse(im, "xorps", 0, 0x57, acc, acc);
}

// The register a float result is computed in: the result's home, or xmm0 when it has none or when the home is also
// the register of operand b (dst = a - dst), which the first move would overwrite.
int fpAcc(const Inst& in) {
    int d = fpHome(in.dst);
    if (d < 0) return 0;
    if (in.b.kind == Operand::Kind::Reg && fpHome(in.b.reg) == d && !(in.a.kind == Operand::Kind::Reg && in.a.reg == in.b.reg))
        return 0;
    return d;
}

bool isVector(int v) {
    return v >= 0 && v < static_cast<int>(curVecSlot.size()) && curVecSlot[static_cast<std::size_t>(v)] != 0;
}

void spillSlot(Image& im, int v, bool store) {
    if (isVector(v) && fpHome(v) >= 0) movupsFrame(im, fpHome(v), curVecSlot[static_cast<std::size_t>(v)], store);
    else if (fpHome(v) >= 0) xmmMem(im, fpHome(v), slotDisp(v), 8, store);
    else movDisp(im, slotDisp(v), kPhys[homeOf(v)], store);
}

bool listed(int v, const std::vector<int>& xs) {
    for (int x : xs)
        if (x == v) return true;
    return false;
}

void loadRaxCall(Image& im, const Operand& o, const std::vector<int>& spilled) {
    if (o.kind == Operand::Kind::Reg && listed(o.reg, spilled)) movRaxSlot(im, o.reg);
    else loadRax(im, o);
}


// ---- Integer operands where they live (homes, slots, constants), so an instruction works on its registers directly
// instead of going through rax and rcx each time.

// The integer register that holds o, or -1 (a constant, a slot, a float home).
int intReg(const Operand& o) { return o.kind == Operand::Kind::Reg && homeOf(o.reg) >= 0 ? kPhys[homeOf(o.reg)] : -1; }
int intRegOf(int v) { return homeOf(v) >= 0 ? kPhys[homeOf(v)] : -1; }
// o lives only in its stack slot.
bool slotOnly(const Operand& o) { return o.kind == Operand::Kind::Reg && homeOf(o.reg) < 0 && fpHome(o.reg) < 0; }
bool isImm32(const Operand& o) {
    return o.kind == Operand::Kind::Imm && o.imm >= -2147483648LL && o.imm <= 2147483647LL;
}

// r = o.
void loadReg(Image& im, int r, const Operand& o) {
    if (o.kind == Operand::Kind::Imm) movImm(im, r, o.imm);
    else if (intReg(o) >= 0) {
        if (intReg(o) != r) movReg(im, r, intReg(o));
    } else if (fpHome(o.reg) >= 0) movqXmmGp(im, fpHome(o.reg), r, false);
    else movDisp(im, slotDisp(o.reg), r, false);
}

// dst = r.
void storeReg(Image& im, int dst, int r) {
    int h = intRegOf(dst);
    if (h >= 0) {
        if (h != r) movReg(im, h, r);
    } else if (fpHome(dst) >= 0) {
        movqXmmGp(im, fpHome(dst), r, true);
    } else {
        movDisp(im, slotDisp(dst), r, true);
    }
}

// The register an integer result is computed in: the result's home, or rax when it has none or when the home is also
// operand b's register (dst = a - dst), which loading a would overwrite.
int intAcc(const Inst& in) {
    int d = intRegOf(in.dst);
    if (d < 0) return Rax;
    if (intReg(in.b) == d && !(in.a.kind == Operand::Kind::Reg && in.a.reg == in.b.reg)) return Rax;
    return d;
}

// acc = acc <op> b for Add, Sub, And, Or, Xor and Mul: b as a 32-bit constant, a register, the slot (memory operand),
// or through rcx.
void aluWith(Image& im, Inst::Op op, int acc, const Operand& b) {
    int rmOp = 0x01, regOp = 0x03, ext = 0;  // add r/m, r; add r, r/m; 81 /0
    if (op == Inst::Op::Sub) rmOp = 0x29, regOp = 0x2B, ext = 5;
    else if (op == Inst::Op::And) rmOp = 0x21, regOp = 0x23, ext = 4;
    else if (op == Inst::Op::Or) rmOp = 0x09, regOp = 0x0B, ext = 1;
    else if (op == Inst::Op::Xor) rmOp = 0x31, regOp = 0x33, ext = 6;
    const bool mul = op == Inst::Op::Mul;
    if (isImm32(b)) {
        if (mul) imulImm(im, acc, acc, static_cast<std::int32_t>(b.imm));
        else aluImm(im, acc, static_cast<std::int32_t>(b.imm), ext);
        return;
    }
    if (slotOnly(b)) {
        aluFrame(im, mul ? 0xAF : regOp, acc, slotDisp(b.reg));
        return;
    }
    int r = intReg(b);
    if (r < 0) {
        loadReg(im, Rcx, b);
        r = Rcx;
    }
    if (mul) imulReg(im, acc, r);
    else aluReg(im, rmOp, acc, r);
}

// Op::Bit (ir/ir.hpp; OkayScript design note 116): bit counts, byte order, rotates and the overflow tests. Worked out
// in rax with rcx and rdx as scratch (no value lives in them), then stored. Only instructions every x86-64 processor
// has (Intel SDM vol. 2: BSF, BSR, BSWAP, ROL, ROR, SETcc, CMOVcc, MUL, IMUL, and the flags ADD, SUB and the multiplies
// leave). POPCNT, LZCNT and TZCNT came later than the first x86-64 processors (they are CPUID feature bits, SDM vol. 2
// "CPUID"), and the executables run everywhere, so the count of 1 bits is summed in parallel inside the word instead:
// pairs, then fours, then bytes, then the byte sums added by one multiply (the "counting bits set, in parallel"
// method; Warren, Hacker's Delight, chapter 5).
void emitBit(Image& im, const Inst& in) {
    const Inst::BitOp k = bitOp(in);
    auto raw = [&](const char* text, std::initializer_list<int> bytes) {
        note(im, [&] { return std::string(text); });
        for (int b : bytes) u8(im, b);
    };
    switch (k) {
    case Inst::BitOp::Popcnt:
        loadReg(im, Rax, in.a);
        movReg(im, Rcx, Rax);  // x -= (x >> 1) & 0x55..: each pair of bits holds its count
        shiftImm(im, Rcx, 5, 1);
        movImm(im, Rdx, 0x5555555555555555LL);
        aluReg(im, 0x21, Rcx, Rdx);
        aluReg(im, 0x29, Rax, Rcx);
        movReg(im, Rcx, Rax);  // x = (x & 0x33..) + ((x >> 2) & 0x33..): each four bits
        shiftImm(im, Rcx, 5, 2);
        movImm(im, Rdx, 0x3333333333333333LL);
        aluReg(im, 0x21, Rcx, Rdx);
        aluReg(im, 0x21, Rax, Rdx);
        aluReg(im, 0x01, Rax, Rcx);
        movReg(im, Rcx, Rax);  // x = (x + (x >> 4)) & 0x0f..: each byte
        shiftImm(im, Rcx, 5, 4);
        aluReg(im, 0x01, Rax, Rcx);
        movImm(im, Rdx, 0x0f0f0f0f0f0f0f0fLL);
        aluReg(im, 0x21, Rax, Rdx);
        movImm(im, Rdx, 0x0101010101010101LL);  // the eight byte counts summed into the top byte
        imulReg(im, Rax, Rdx);
        shiftImm(im, Rax, 5, 56);
        storeReg(im, in.dst, Rax);
        return;
    case Inst::BitOp::Clz:
    case Inst::BitOp::Ctz:
        // BSR / BSF give the index of the highest / lowest 1 bit and set ZF for 0 (the result is then undefined):
        // CMOVZ puts in the value that makes the answer 64. 63 - index is index ^ 63 for 0..63, and 127 ^ 63 is 64.
        loadReg(im, Rax, in.a);
        movImm(im, Rdx, k == Inst::BitOp::Clz ? 127 : 64);
        if (k == Inst::BitOp::Clz) raw("bsr rcx, rax", {0x48, 0x0F, 0xBD, modrm(3, Rcx, Rax)});
        else raw("bsf rcx, rax", {0x48, 0x0F, 0xBC, modrm(3, Rcx, Rax)});
        cmovReg(im, 0x4, Rcx, Rdx);
        if (k == Inst::BitOp::Clz) aluImm(im, Rcx, 63, 6);
        storeReg(im, in.dst, Rcx);
        return;
    case Inst::BitOp::Bswap:
        loadReg(im, Rax, in.a);
        raw("bswap rax", {0x48, 0x0F, 0xC8});
        storeReg(im, in.dst, Rax);
        return;
    case Inst::BitOp::Rotl:
    case Inst::BitOp::Rotr: {
        const int ext = k == Inst::BitOp::Rotl ? 0 : 1;  // ROL /0, ROR /1 (the count is taken mod the width)
        const bool wide = bitWidth(in) == 8;
        loadReg(im, Rax, in.a);
        if (in.b.kind == Operand::Kind::Imm) {
            if (wide) shiftImm(im, Rax, ext, static_cast<int>(in.b.imm & 63));
            else raw(ext ? "ror eax, imm" : "rol eax, imm", {0xC1, modrm(3, ext, Rax), static_cast<int>(in.b.imm & 31)});
        } else {
            loadRcx(im, in.b);
            if (wide) shiftCl(im, Rax, ext);
            else raw(ext ? "ror eax, cl" : "rol eax, cl", {0xD3, modrm(3, ext, Rax)});
        }
        if (!wide) raw("mov eax, eax", {0x89, modrm(3, Rax, Rax)});  // the upper half 0, whatever the count was
        storeReg(im, in.dst, Rax);
        return;
    }
    case Inst::BitOp::AddOv:
    case Inst::BitOp::SubOv:
        // the flags of the ADD or SUB itself: OF for signed, CF (a carry out, or a borrow) for unsigned
        loadReg(im, Rax, in.a);
        aluWith(im, k == Inst::BitOp::AddOv ? Inst::Op::Add : Inst::Op::Sub, Rax, in.b);
        setccReg(im, in.uns ? 0x2 : 0x0, Rcx);
        storeReg(im, in.dst, Rcx);
        return;
    case Inst::BitOp::MulOv:
        // IMUL sets OF when the signed product does not fit 64 bits; MUL (rdx:rax = rax * rcx) when the high half is
        // not 0
        loadReg(im, Rax, in.a);
        if (in.uns) {
            loadRcx(im, in.b);
            unaryF7(im, Rcx, 4);
        } else {
            aluWith(im, Inst::Op::Mul, Rax, in.b);
        }
        setccReg(im, 0x0, Rcx);
        storeReg(im, in.dst, Rcx);
        return;
    }
}

// The same on the low 32 bits, the upper half of acc zero (fuseLow32).
void aluWith32(Image& im, Inst::Op op, int acc, const Operand& b) {
    int rmOp = 0x01, ext = 0;
    if (op == Inst::Op::Sub) rmOp = 0x29, ext = 5;
    else if (op == Inst::Op::And) rmOp = 0x21, ext = 4;
    else if (op == Inst::Op::Or) rmOp = 0x09, ext = 1;
    else if (op == Inst::Op::Xor) rmOp = 0x31, ext = 6;
    const bool mul = op == Inst::Op::Mul;
    if (isImm32(b)) {
        if (mul) imulImm32(im, acc, acc, static_cast<std::int32_t>(b.imm));
        else aluImm32(im, acc, static_cast<std::int32_t>(b.imm), ext);
        return;
    }
    int r = intReg(b);
    if (r < 0) {
        loadReg(im, Rcx, b);
        r = Rcx;
    }
    if (mul) imulReg32(im, acc, r);
    else aluReg32(im, rmOp, acc, r);
}

// cmp a, b with a in a register (its home or rax).
void cmpWith(Image& im, const Operand& a, const Operand& b) {
    int ra = intReg(a);
    if (ra < 0) {
        loadReg(im, Rax, a);
        ra = Rax;
    }
    if (isImm32(b)) {
        aluImm(im, ra, static_cast<std::int32_t>(b.imm), 7);
    } else if (slotOnly(b)) {
        aluFrame(im, 0x3B, ra, slotDisp(b.reg));
    } else {
        int rb = intReg(b);
        if (rb < 0) {
            loadReg(im, Rcx, b);
            rb = Rcx;
        }
        aluReg(im, 0x39, ra, rb);
    }
}

// ---- Branches. A compare whose only use is the branch right after it sets the flags for that branch (no 0/1 value),
// and a jump to the block placed next is left out.
struct BranchPlan {
    std::set<const Inst*> fused;               // compares fused with the next instruction (a Br on their result)
    // Selects right after a fused compare that read its flags (cmovcc); true for the last of them, which ends the
    // pending condition.
    std::map<const Inst*, bool> selects;
    std::map<const Inst*, std::string> next;   // each block's last instruction: the name of the block after it
    const Inst* last = nullptr;                // the function's last instruction (a Ret there falls into the epilogue)
};
BranchPlan curPlan;
std::vector<JumpTable> curTables;  // the jump tables of the function being selected (obj/image.hpp)
// The condition a fused compare left in the flags: kind 1 a condition nibble, 2 float equal (ZF and not PF),
// 3 float not equal (not ZF, or PF).
struct Pending {
    int kind = 0;
    int cc = 0;
};
Pending pending;

BranchPlan planBranches(const Function& f) {
    BranchPlan p;
    std::map<int, int> uses;
    auto use = [&](const Operand& o) {
        if (o.kind == Operand::Kind::Reg) ++uses[o.reg];
    };
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code) {
            use(in.a);
            use(in.b);
            for (const Operand& x : in.args) use(x);
            for (const Operand& x : in.memArgs) use(x);
            for (const Operand& x : in.fpArgs) use(x);
        }
    for (std::size_t bi = 0; bi < f.blocks.size(); ++bi) {
        const Block& b = f.blocks[bi];
        if (b.code.empty()) continue;
        p.next[&b.code.back()] = bi + 1 < f.blocks.size() ? f.blocks[bi + 1].name : std::string();
        for (std::size_t i = 0; i + 1 < b.code.size(); ++i) {
            const Inst& c = b.code[i];
            const Inst& br = b.code[i + 1];
            bool cmp = c.op == Inst::Op::Ceq || c.op == Inst::Op::Cne || c.op == Inst::Op::Clt || c.op == Inst::Op::Cle ||
                       c.op == Inst::Op::Cgt || c.op == Inst::Op::Cge;
            if (cmp && c.dst >= 0 && br.op == Inst::Op::Br && br.a.kind == Operand::Kind::Reg && br.a.reg == c.dst &&
                uses[c.dst] == 1)
                p.fused.insert(&c);
            // an integer compare read only by the Selects right after it: they use its flags (cmovcc), and nothing
            // between them changes the flags (loads into registers are MOVs)
            if (cmp && !c.fp && c.dst >= 0) {
                std::size_t k = i + 1;
                while (k < b.code.size() && b.code[k].op == Inst::Op::Select && b.code[k].a.kind == Operand::Kind::Reg &&
                       b.code[k].a.reg == c.dst)
                    ++k;
                const int n = static_cast<int>(k - i - 1);
                if (n > 0 && uses[c.dst] == n) {
                    p.fused.insert(&c);
                    for (std::size_t j = i + 1; j < k; ++j) p.selects[&b.code[j]] = j + 1 == k;
                }
            }
        }
    }
    for (auto it = f.blocks.rbegin(); it != f.blocks.rend(); ++it)
        if (!it->code.empty()) {
            p.last = &it->code.back();
            break;
        }
    return p;
}

std::string nextBlock(const Inst& in) {
    auto it = curPlan.next.find(&in);
    return it == curPlan.next.end() ? std::string("\x01") : it->second;  // "\x01": not a block's last instruction
}

// Branch to `yes` when the pending condition holds, else to `no`, leaving out a jump to the next block.
void branchOn(Image& im, const Function& f, const Inst& in, Pending c) {
    const std::string yes = blockLabel(f.name, in.label), no = blockLabel(f.name, in.label2);
    const std::string nb = nextBlock(in);
    const bool yesNext = nb == in.label, noNext = nb == in.label2;
    const int P = 0xA, E = 0x4, NE = 0x5;
    if (c.kind == 2) {  // equal: ZF = 1 and PF = 0
        jccRel(im, P, no);
        if (yesNext) jccRel(im, NE, no);
        else {
            jccRel(im, E, yes);
            if (!noNext) jmpRel(im, no);
        }
    } else if (c.kind == 3) {  // not equal: ZF = 0 or PF = 1
        jccRel(im, P, yes);
        if (yesNext) jccRel(im, E, no);
        else {
            jccRel(im, NE, yes);
            if (!noNext) jmpRel(im, no);
        }
    } else if (yesNext) {
        jccRel(im, c.cc ^ 1, no);
    } else {
        jccRel(im, c.cc, yes);
        if (!noNext) jmpRel(im, no);
    }
}

void loadRegCall(Image& im, int r, const Operand& o, const std::vector<int>& spilled) {
    if (o.kind == Operand::Kind::Reg && listed(o.reg, spilled)) movDisp(im, slotDisp(o.reg), r, false);
    else loadReg(im, r, o);
}

// A float argument into xmm register `xmm`: a value whose home is an argument register (xmm2-xmm7) may already have been
// overwritten by an earlier argument, so it is read from its slot (the call's spill wrote it there).
void loadXmmCall(Image& im, const Operand& o, int xmm, int width, const std::vector<int>& spilled) {
    const int h = fpHome(o);
    if (h >= 0 && h < 8 && listed(o.reg, spilled)) xmmMem(im, xmm, slotDisp(o.reg), width, false);
    else loadXmm(im, o, xmm, width);
}

// The index register of a folded address (foldAddresses), in rdx when it has no register of its own; -1 for none.
int memIndex(Image& im, const Inst& in) {
    if (in.scale <= 0 || in.args.empty()) return -1;
    int r = intReg(in.args[0]);
    if (r < 0) {
        loadReg(im, Rdx, in.args[0]);
        r = Rdx;
    }
    return r;
}

// Address folding (x86-64 addressing modes, Intel SDM vol. 2, 2.1.5: base + index * scale + disp32). In straight-line
// code (a run of blocks, each entered only from the one before), a Load or Store whose address register was set once,
// earlier in the run, by "a = b + c" (c a constant: a
// displacement) or "a = b + i" / "a = b + (i << k)" (k up to 3: an index scaled by 1, 2, 4 or 8) / "a = b + j" with
// "j = i + c" (an index plus a constant, as in text[i + 1]: i and c as index and displacement) reads b and i
// itself, when neither changes in between; then the add and shift, read by nothing else, go. Runs on selection's own
// copy of the function, before registers are assigned (the folded registers are then read at the memory access).
void foldAddresses(Function& f) {
    int regs = f.params;
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code) {
            regs = std::max(regs, in.dst + 1);
            for (const Operand* o : {&in.a, &in.b})
                if (o->kind == Operand::Kind::Reg) regs = std::max(regs, o->reg + 1);
            for (const Operand& o : in.args)
                if (o.kind == Operand::Kind::Reg) regs = std::max(regs, o.reg + 1);
            for (const Operand& o : in.memArgs)
                if (o.kind == Operand::Kind::Reg) regs = std::max(regs, o.reg + 1);
            for (const Operand& o : in.fpArgs)
                if (o.kind == Operand::Kind::Reg) regs = std::max(regs, o.reg + 1);
        }
    for (int r : f.fpParams) regs = std::max(regs, r + 1);
    std::vector<int> defs(static_cast<std::size_t>(regs), 0);
    std::vector<char> taken(static_cast<std::size_t>(regs), 0);
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code) {
            if (in.dst >= 0) defs[static_cast<std::size_t>(in.dst)] += 1;
            if (in.op == Inst::Op::Call && in.b.kind == Operand::Kind::Reg) defs[static_cast<std::size_t>(in.b.reg)] += 2;
            if (in.op == Inst::Op::Lea && in.a.kind == Operand::Kind::Reg) taken[static_cast<std::size_t>(in.a.reg)] = 1;
        }
    for (int r = 0; r < f.params && r < regs; ++r) defs[static_cast<std::size_t>(r)] += 1;
    for (int r : f.fpParams) defs[static_cast<std::size_t>(r)] += 1;
    auto plain = [&](const Operand& o) {
        return o.kind == Operand::Kind::Reg && o.reg >= 0 && !taken[static_cast<std::size_t>(o.reg)];
    };
    std::set<int> folded;  // the registers of the adds and shifts read by a folded address
    // Runs of blocks where each one after the first is entered only from the one before it (by falling in or a
    // branch): straight-line code, whatever the branches out to other blocks (a bounds check's panic) do.
    std::map<std::string, int> preds;
    for (std::size_t bi = 0; bi < f.blocks.size(); ++bi) {
        const Block& b = f.blocks[bi];
        bool falls = true;
        for (const Inst& in : b.code) {
            if (terminatesBlock(in.op)) {
                std::set<std::string> to;  // each block once, however many entries of a branch or switch name it
                forEachSuccessor(in, [&](const std::string& l) {
                    if (to.insert(l).second) preds[l] += 1;
                });
                falls = false;
                break;
            }
        }
        if (falls && bi + 1 < f.blocks.size()) preds[f.blocks[bi + 1].name] += 1;
    }
    std::vector<std::vector<Inst*>> runs;
    for (std::size_t bi = 0; bi < f.blocks.size(); ++bi) {
        Block& b = f.blocks[bi];
        bool joins = bi > 0 && !runs.empty() && preds[b.name] == 1;
        if (joins) {  // the one predecessor must be the block before
            joins = false;
            const Block& prev = f.blocks[bi - 1];
            bool falls = true;
            for (const Inst& in : prev.code) {
                if (terminatesBlock(in.op)) {
                    forEachSuccessor(in, [&](const std::string& l) { joins = joins || l == b.name; });
                    falls = false;
                    break;
                }
            }
            joins = joins || falls;
        }
        if (!joins) runs.emplace_back();
        for (Inst& in : b.code) runs.back().push_back(&in);
    }
    for (std::vector<Inst*>& code : runs) {
        auto defAt = [&](int r, std::size_t before) -> int {  // the instruction before `before` that sets r, or -1
            for (std::size_t k = before; k-- > 0;)
                if (code[k]->dst == r) return static_cast<int>(k);
            return -1;
        };
        auto unchanged = [&](int r, std::size_t from, std::size_t to) {  // r not set in (from, to)
            for (std::size_t k = from + 1; k < to; ++k) {
                const Inst& in = *code[k];
                if (in.dst == r || (in.op == Inst::Op::Call && in.b.kind == Operand::Kind::Reg && in.b.reg == r)) return false;
            }
            return true;
        };
        for (std::size_t p = 0; p < code.size(); ++p) {
            Inst& m = *code[p];
            if ((m.op != Inst::Op::Load && m.op != Inst::Op::Store) || m.scale != 0 || m.disp != 0 || !plain(m.a)) continue;
            const int t = m.a.reg;
            if (defs[static_cast<std::size_t>(t)] != 1) continue;
            int k = defAt(t, p);
            if (k < 0) continue;
            const Inst& add = *code[static_cast<std::size_t>(k)];
            if (add.op != Inst::Op::Add || add.fp || !plain(add.a)) continue;
            Operand base = add.a, index = Operand::none();
            int scale = 0;
            std::int64_t disp = 0;
            if (add.b.kind == Operand::Kind::Imm) {
                disp = add.b.imm;
            } else if (plain(add.b)) {
                index = add.b;
                scale = 1;
                // a shifted index: "i << k" set once, earlier in the run
                int s = defAt(add.b.reg, static_cast<std::size_t>(k));
                if (s >= 0 && defs[static_cast<std::size_t>(add.b.reg)] == 1) {
                    const Inst& sh = *code[static_cast<std::size_t>(s)];
                    if (sh.op == Inst::Op::Shl && !sh.fp && plain(sh.a) && sh.b.kind == Operand::Kind::Imm && sh.b.imm >= 0 &&
                        sh.b.imm <= 3 && unchanged(sh.a.reg, static_cast<std::size_t>(s), p)) {
                        index = sh.a;
                        scale = 1 << sh.b.imm;
                    } else if (sh.op == Inst::Op::Add && !sh.fp && !sh.low32 && plain(sh.a) && sh.a.reg != add.b.reg &&
                               sh.b.kind == Operand::Kind::Imm && sh.b.imm >= -(1 << 20) && sh.b.imm <= (1 << 20) &&
                               unchanged(sh.a.reg, static_cast<std::size_t>(s), p)) {
                        // an index "i + c" set once, earlier in the run (text[i + 1], out[w + 2]): base + i + c, the
                        // constant in the displacement
                        index = sh.a;
                        disp = sh.b.imm;
                    }
                }
            } else {
                continue;
            }
            if (disp < INT32_MIN / 2 || disp > INT32_MAX / 2) continue;
            if (!unchanged(base.reg, static_cast<std::size_t>(k), p)) continue;
            if (scale > 0 && index.reg == add.b.reg && !unchanged(index.reg, static_cast<std::size_t>(k), p)) continue;
            folded.insert(t);
            if (scale > 0 && add.b.kind == Operand::Kind::Reg) folded.insert(add.b.reg);
            m.a = base;
            m.disp = static_cast<int>(disp);
            m.scale = scale;
            if (scale > 0) m.args = {index};
        }
    }
    // the folded adds and shifts now read by nothing: gone
    for (bool again = true; again;) {
        again = false;
        std::vector<int> uses(static_cast<std::size_t>(regs), 0);
        for (const Block& b : f.blocks)
            for (const Inst& in : b.code) {
                auto use = [&](const Operand& o) {
                    if (o.kind == Operand::Kind::Reg && o.reg >= 0) uses[static_cast<std::size_t>(o.reg)] += 1;
                };
                use(in.a);
                if (in.op != Inst::Op::Call) use(in.b);
                for (const Operand& o : in.args) use(o);
                for (const Operand& o : in.memArgs) use(o);
                for (const Operand& o : in.fpArgs) use(o);
            }
        for (Block& b : f.blocks) {
            std::vector<Inst> kept;
            for (Inst& in : b.code) {
                bool dead = (in.op == Inst::Op::Add || in.op == Inst::Op::Shl) && !in.fp && in.dst >= 0 &&
                            folded.count(in.dst) &&
                            defs[static_cast<std::size_t>(in.dst)] == 1 && !taken[static_cast<std::size_t>(in.dst)] &&
                            uses[static_cast<std::size_t>(in.dst)] == 0;
                if (dead) again = true;
                else kept.push_back(std::move(in));
            }
            b.code = std::move(kept);
        }
    }
}

// "op t, a, b; mov.u32 d, t" (Add, Sub, And, Or, Xor or Mul whose result is only narrowed to 32 bits, unsigned) as one
// 32-bit instruction into d: x64's 32-bit operations give the low 32 bits of the 64-bit result, zero-extended (Intel
// SDM vol. 1, 3.4.1.1), which is what the move kept. A sum kept in an `unsigned int` (Adler-32's two sums) then takes
// one add instead of an add and two moves. Only when the move follows at once and nothing else reads or sets t.
void fuseLow32(Function& f) {
    int regs = f.params;
    auto see = [&](const Operand& o) {
        if (o.kind == Operand::Kind::Reg) regs = std::max(regs, o.reg + 1);
    };
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code) {
            regs = std::max(regs, in.dst + 1);
            see(in.a);
            see(in.b);
            for (const Operand& o : in.args) see(o);
            for (const Operand& o : in.memArgs) see(o);
            for (const Operand& o : in.fpArgs) see(o);
        }
    for (int r : f.fpParams) regs = std::max(regs, r + 1);
    std::vector<int> defs(static_cast<std::size_t>(regs), 0), uses(static_cast<std::size_t>(regs), 0);
    std::vector<char> odd(static_cast<std::size_t>(regs), 0);  // set by a call's second result, address taken, a float
    auto use = [&](const Operand& o) {
        if (o.kind == Operand::Kind::Reg && o.reg >= 0) uses[static_cast<std::size_t>(o.reg)] += 1;
    };
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code) {
            if (in.dst >= 0) defs[static_cast<std::size_t>(in.dst)] += 1;
            if (in.op == Inst::Op::Call && in.b.kind == Operand::Kind::Reg) odd[static_cast<std::size_t>(in.b.reg)] = 1;
            if (in.op == Inst::Op::Lea && in.a.kind == Operand::Kind::Reg) odd[static_cast<std::size_t>(in.a.reg)] = 1;
            use(in.a);
            if (in.op != Inst::Op::Call) use(in.b);
            for (const Operand& o : in.args) use(o);
            for (const Operand& o : in.memArgs) use(o);
            for (const Operand& o : in.fpArgs) use(o);
        }
    for (int r = 0; r < f.params && r < regs; ++r) odd[static_cast<std::size_t>(r)] = 1;
    for (int r : f.fpParams) odd[static_cast<std::size_t>(r)] = 1;
    const std::vector<char> vec = vectorRegs(f);
    auto isVec = [&](int r) { return r >= 0 && static_cast<std::size_t>(r) < vec.size() && vec[static_cast<std::size_t>(r)]; };
    for (Block& b : f.blocks) {
        std::vector<Inst> kept;
        kept.reserve(b.code.size());
        for (std::size_t i = 0; i < b.code.size(); ++i) {
            Inst& op = b.code[i];
            const bool alu = op.op == Inst::Op::Add || op.op == Inst::Op::Sub || op.op == Inst::Op::And ||
                             op.op == Inst::Op::Or || op.op == Inst::Op::Xor || op.op == Inst::Op::Mul;
            if (alu && !op.fp && !op.low32 && op.dst >= 0 && i + 1 < b.code.size()) {
                const Inst& mv = b.code[i + 1];
                const int t = op.dst;
                const auto ti = static_cast<std::size_t>(t);
                if (mv.op == Inst::Op::Mov && mv.extra == 4 && mv.uns && !mv.fp && mv.a.kind == Operand::Kind::Reg &&
                    mv.a.reg == t && mv.dst >= 0 && mv.dst != t && defs[ti] == 1 && uses[ti] == 1 && !odd[ti] &&
                    !odd[static_cast<std::size_t>(mv.dst)] && !isVec(t) && !isVec(mv.dst)) {
                    Inst fused = op;
                    fused.dst = mv.dst;
                    fused.low32 = true;
                    kept.push_back(fused);
                    ++i;  // the move is now part of it
                    continue;
                }
            }
            kept.push_back(std::move(op));
        }
        b.code = std::move(kept);
    }
}

// Unsigned division by a constant d as a multiply by a "magic" number (Granlund and Montgomery, "Division by Invariant
// Integers using Multiplication", PLDI 1994, sections 4 and 5; Warren, "Hacker's Delight", 10-8 and 10-9), worked out
// here by long division. With m = ceil(2^(64+s) / d), q = floor(n * m / 2^(64+s)) for every 64-bit n when
// m * d - 2^(64+s) <= 2^s (their theorem 4.2): q is the high half of n * m shifted right by s. When no such m fits in
// 64 bits, the 65-bit one is used through its low 64 bits m' (with l = ceil(log2 d)): t = high(n * m'),
// q = (t + (n - t) / 2) >> (l - 1) (their figure 4.1). d is kept below 2^31 so n - q * d needs one imul; powers of two
// are shifts already (opt/scalar.cpp).
struct DivMagic {
    std::uint64_t m = 0;
    int s = 0;
    bool add = false;  // the 65-bit form
};
// floor(2^k / d) mod 2^64 and whether it is 2^64 or more, by binary long division.
std::uint64_t powDiv(int k, std::uint64_t d, bool& big) {
    std::uint64_t q = 0, r = 1;
    big = false;
    for (int i = 0; i < k; ++i) {
        if (q >> 63) big = true;
        q <<= 1;
        r <<= 1;
        if (r >= d) {
            r -= d;
            q |= 1;
        }
    }
    return q;
}
std::uint64_t powRem(int k, std::uint64_t d) {
    std::uint64_t r = 1;
    for (int i = 0; i < k; ++i) {
        r <<= 1;
        if (r >= d) r -= d;
    }
    return r;
}
bool unsignedMagic(std::uint64_t d, DivMagic& out) {
    if (d < 3 || d >= (1ull << 31) || (d & (d - 1)) == 0) return false;
    int l = 0;
    while ((1ull << l) < d) ++l;  // ceil(log2 d); d is not a power of two
    for (int s = 0; s <= l; ++s) {
        bool big = false;
        std::uint64_t q = powDiv(64 + s, d, big);
        std::uint64_t r = powRem(64 + s, d);  // never 0: d is odd or not a power of two times one
        if (big || q == ~0ull || r == 0) continue;
        // m = q + 1, and m * d - 2^(64+s) = d - r
        if (d - r <= (1ull << s)) {
            out.m = q + 1;
            out.s = s;
            out.add = false;
            return true;
        }
    }
    bool big = false;
    std::uint64_t q = powDiv(64 + l, d, big);  // between 2^64 and 2^65: q mod 2^64 is m' - 1
    out.m = q + 1;
    out.s = l - 1;
    out.add = true;
    return true;
}

// Signed division by a constant d (3 <= d < 2^31, not a power of two) as a multiply (Granlund and Montgomery 1994,
// section 5): with p the smallest number from 64 up for which 2^p > nc * (d - 2^p mod d), where nc is the largest
// n below 2^63 with n mod d == d - 1, m = (2^p + d - 2^p mod d) / d (below 2^64) and s = p - 64; then
// q = (high(n * m), plus n when m read as signed is negative) >> s, plus 1 when that is negative (rounding toward 0).
// Worked out with 128-bit arithmetic; checked against plain division for every d below 5000 and many n (round E6).
bool signedMagic(std::int64_t d, DivMagic& out) {
    if (d < 3 || d >= (1ll << 31) || (d & (d - 1)) == 0) return false;
    typedef unsigned __int128 U128;
    const U128 two63 = static_cast<U128>(1) << 63;
    const U128 ud = static_cast<U128>(d);
    const U128 nc = two63 - 1 - two63 % ud;
    for (int p = 64; p < 128; ++p) {
        const U128 tp = static_cast<U128>(1) << p;
        const U128 r = tp % ud;
        if (tp > nc * (ud - r)) {
            const U128 m = (tp + ud - r) / ud;
            if (m >> 64) return false;
            out.m = static_cast<std::uint64_t>(m);
            out.s = p - 64;
            out.add = static_cast<std::int64_t>(out.m) < 0;
            return true;
        }
    }
    return false;
}

// A vector instruction (design note 61): x64/vector.cpp, told where this function keeps its values.
void emitVec(Image& im, const Inst& in) {
    VecEnv env;
    env.xmmHome = [](int v) { return fpHome(v); };
    env.gpHome = [](int v) { return intRegOf(v); };
    env.vecSlot = [](int v) { return isVector(v) ? curVecSlot[static_cast<std::size_t>(v)] : slotDisp(v); };
    env.scratch = curVecScratch;
    env.loadFloat = [&im](const Operand& o, int x, int width) { loadXmm(im, o, x, width); };
    env.storeFloat = [&im](int x, int dst, int width) { storeXmm(im, x, dst, width); };
    env.loadInt = [&im](int r, const Operand& o) { loadReg(im, r, o); };
    env.storeInt = [&im](int dst, int r) { storeReg(im, dst, r); };
    emitVector(im, in, env);
}

void emitInst(Image& im, const Function& f, const Inst& in, const std::vector<int>& spilled,
              const std::vector<int>& reload) {
    if (in.op == Inst::Op::Vec) {
        emitVec(im, in);
        return;
    }
    if (in.fp && in.op == Inst::Op::Cvt) {
        int src = in.extra;
        int code = in.b.kind == Operand::Kind::Imm ? static_cast<int>(in.b.imm) : 8;
        int dstW = code < 0 ? -code : code;
        const int acc = fpHome(in.dst) >= 0 ? fpHome(in.dst) : 0;
        if (src == 0) {
            loadRax(im, in.a);
            // CVTSI2SS/SD keep the rest of the register: clear a home first so the result does not wait on its old value.
            if (acc != 0) sse(im, "xorps", 0, 0x57, acc, acc);
            sse(im, code <= 4 ? "cvtsi2ss" : "cvtsi2sd", code <= 4 ? 0xF3 : 0xF2, 0x2A, acc, Rax, false, true, true);
            storeXmm(im, acc, in.dst, dstW);
        } else if (code <= 0) {
            int from = fpHome(in.a);
            if (from < 0) {
                loadXmm(im, in.a, 0, src);
                from = 0;
            }
            sse(im, src <= 4 ? "cvttss2si" : "cvttsd2si", src <= 4 ? 0xF3 : 0xF2, 0x2C, Rax, from, true, false, dstW > 4);
            if (dstW <= 4) {
                note(im, [] { return std::string("movsxd rax, eax"); });
                u8(im, 0x48);
                u8(im, 0x63);
                u8(im, modrm(3, Rax, Rax));
            }
            movSlotRax(im, in.dst);
        } else {
            // CVTSS2SD and CVTSD2SS write only the low lanes too: clear a home the source is not in, as above.
            if (src != dstW) breakFpDep(im, acc, in.a);
            if (src <= 4 && dstW == 8) fpWith(im, "cvtss2sd", 0xF3, 0x5A, acc, in.a, src);
            else if (src == 8 && dstW <= 4) fpWith(im, "cvtsd2ss", 0xF2, 0x5A, acc, in.a, src);
            else loadXmm(im, in.a, acc, src);
            storeXmm(im, acc, in.dst, dstW);
        }
        return;
    }
    const bool single = in.extra <= 4;
    const int scalarPrefix = single ? 0xF3 : 0xF2;
    if (in.fp && in.op == Inst::Op::Sqrt) {
        // SQRTSS (F3 0F 51 /r) or SQRTSD (F2 0F 51 /r), Intel SDM vol. 2.
        const int acc = fpHome(in.dst) >= 0 ? fpHome(in.dst) : 0;
        breakFpDep(im, acc, in.a);  // SQRTSS/SD keep the upper lanes as well
        fpWith(im, single ? "sqrtss" : "sqrtsd", scalarPrefix, 0x51, acc, in.a, in.extra);
        storeXmm(im, acc, in.dst, in.extra);
        return;
    }
    if (in.fp && (in.op == Inst::Op::Add || in.op == Inst::Op::Sub || in.op == Inst::Op::Mul || in.op == Inst::Op::Div)) {
        // acc = a, then acc = acc <op> b (ADDSS 58, MULSS 59, SUBSS 5C, DIVSS 5E; SD with F2).
        const int acc = fpAcc(in);
        loadXmm(im, in.a, acc, in.extra);
        int op = 0x58;
        const char* name = single ? "addss" : "addsd";
        if (in.op == Inst::Op::Sub) op = 0x5C, name = single ? "subss" : "subsd";
        else if (in.op == Inst::Op::Mul) op = 0x59, name = single ? "mulss" : "mulsd";
        else if (in.op == Inst::Op::Div) op = 0x5E, name = single ? "divss" : "divsd";
        fpWith(im, name, scalarPrefix, op, acc, in.b, in.extra);
        storeXmm(im, acc, in.dst, in.extra);
        return;
    }
    if (in.fp && in.op == Inst::Op::Xor && (fpHome(in.dst) >= 0 || fpHome(in.a) >= 0)) {
        // A float's sign flip (xor with the sign bit): XORPS (0F 57) reads 16 bytes, so b goes through xmm1.
        const int acc = fpAcc(in);
        loadXmm(im, in.a, acc, 8);
        int bReg = fpHome(in.b);
        if (bReg < 0 || bReg == acc) {
            loadXmm(im, in.b, 1, 8);
            bReg = 1;
        }
        sse(im, "xorps", 0, 0x57, acc, bReg);
        storeXmm(im, acc, in.dst, 8);
        return;
    }
    if (in.fp && (in.op == Inst::Op::Ceq || in.op == Inst::Op::Cne || in.op == Inst::Op::Clt || in.op == Inst::Op::Cle ||
                  in.op == Inst::Op::Cgt || in.op == Inst::Op::Cge)) {
        // UCOMISS (0F 2E) or UCOMISD (66 0F 2E): a in a register, b a register or the slot.
        if (curPlan.fused.count(&in)) {
            // Flags for the branch after it. a < b is b > a (and a <= b is b >= a): "above" is false when unordered.
            const bool swap = in.op == Inst::Op::Clt || in.op == Inst::Op::Cle;
            const Operand& first = swap ? in.b : in.a;
            const Operand& second = swap ? in.a : in.b;
            int r = fpHome(first);
            if (r < 0) {
                loadXmm(im, first, 0, in.extra);
                r = 0;
            }
            fpWith(im, single ? "ucomiss" : "ucomisd", single ? 0 : 0x66, 0x2E, r, second, in.extra);
            if (in.op == Inst::Op::Ceq) pending = Pending{2, 0};
            else if (in.op == Inst::Op::Cne) pending = Pending{3, 0};
            else pending = Pending{1, (in.op == Inst::Op::Cgt || in.op == Inst::Op::Clt) ? 0x7 : 0x3};  // ja, jae
            return;
        }
        int aReg = fpHome(in.a);
        if (aReg < 0) {
            loadXmm(im, in.a, 0, in.extra);
            aReg = 0;
        }
        fpWith(im, single ? "ucomiss" : "ucomisd", single ? 0 : 0x66, 0x2E, aReg, in.b, in.extra);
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
    case Inst::Op::Mov: {
        if (in.extra == 8 && (fpHome(in.dst) >= 0 || fpHome(in.a) >= 0)) {
            // a copy of a float value (all 8 bytes): register to register when it can
            int acc = fpHome(in.dst) >= 0 ? fpHome(in.dst) : fpHome(in.a);
            loadXmm(im, in.a, acc, 8);
            storeXmm(im, acc, in.dst, 8);
            break;
        }
        int d = intRegOf(in.dst);
        const bool narrows = in.extra == 1 || in.extra == 2 || in.extra == 4;
        if (!narrows && d < 0 && isImm32(in.a) && fpHome(in.dst) < 0) {
            storeMemImm(im, Rbp, slotDisp(in.dst), static_cast<std::int32_t>(in.a.imm), 8);
            break;
        }
        int acc = d >= 0 ? d : Rax;
        if (narrows && intReg(in.a) >= 0) {
            sextFrom(im, acc, intReg(in.a), in.extra, in.uns);  // one instruction from the source register
        } else {
            loadReg(im, acc, in.a);
            if (narrows) sextReg(im, acc, in.extra, in.uns);
        }
        storeReg(im, in.dst, acc);
        break;
    }
    case Inst::Op::Add:
    case Inst::Op::Sub:
    case Inst::Op::And:
    case Inst::Op::Or:
    case Inst::Op::Xor:
    case Inst::Op::Mul: {
        // dst = a + b (or a - constant) into a register that holds neither: one LEA instead of a copy and an add
        // (Intel SDM vol. 2 "LEA"; the 64-bit address arithmetic wraps as the add does)
        if ((in.op == Inst::Op::Add || in.op == Inst::Op::Sub) && !in.low32 && intRegOf(in.dst) >= 0 && intReg(in.a) >= 0 &&
            intReg(in.a) != intRegOf(in.dst)) {
            const int d = intRegOf(in.dst), ra = intReg(in.a);
            const bool smallImm = in.b.kind == Operand::Kind::Imm && in.b.imm > -2147483647LL && in.b.imm <= 2147483647LL;
            if (smallImm) {
                const auto disp = static_cast<int>(in.op == Inst::Op::Sub ? -in.b.imm : in.b.imm);
                leaMem(im, d, ra, disp);
                break;
            }
            if (in.op == Inst::Op::Add && intReg(in.b) >= 0 && intReg(in.b) != d) {
                leaMem(im, d, ra, 0, intReg(in.b), 1);
                break;
            }
        }
        // x & 0xFF, 0xFFFF or 0xFFFFFFFF: one zero-extending move (MOVZX, or a 32-bit MOV) into the result's register
        if (in.op == Inst::Op::And && !in.fp && !in.low32 && in.b.kind == Operand::Kind::Imm &&
            (in.b.imm == 0xFF || in.b.imm == 0xFFFF || in.b.imm == 0xFFFFFFFFLL)) {
            const int w = in.b.imm == 0xFF ? 1 : in.b.imm == 0xFFFF ? 2 : 4;
            const int acc = intRegOf(in.dst) >= 0 ? intRegOf(in.dst) : Rax;
            if (intReg(in.a) >= 0) {
                sextFrom(im, acc, intReg(in.a), w, true);
            } else {
                loadReg(im, acc, in.a);
                sextReg(im, acc, w, true);
            }
            storeReg(im, in.dst, acc);
            break;
        }
        // a commutative operation whose result shares b's register (ir/ir.cpp's register hint): b op a in place
        Inst x = in;
        if (x.op != Inst::Op::Sub && intRegOf(x.dst) >= 0 && intReg(x.b) == intRegOf(x.dst) &&
            !(x.a.kind == Operand::Kind::Reg && x.a.reg == x.b.reg))
            std::swap(x.a, x.b);
        int acc = intAcc(x);
        loadReg(im, acc, x.a);
        if (x.low32) aluWith32(im, x.op, acc, x.b);
        else aluWith(im, x.op, acc, x.b);
        storeReg(im, x.dst, acc);
        break;
    }
    case Inst::Op::Shl:
    case Inst::Op::Shr: {
        const int ext = in.op == Inst::Op::Shl ? 4 : (in.arith ? 7 : 5);  // SHL /4, SHR /5, SAR /7
        int acc = intAcc(in);
        loadReg(im, acc, in.a);
        if (in.b.kind == Operand::Kind::Imm) {
            shiftImm(im, acc, ext, static_cast<int>(in.b.imm & 63));  // the count is taken mod 64, as by cl
        } else {
            loadReg(im, Rcx, in.b);
            shiftCl(im, acc, ext);
        }
        storeReg(im, in.dst, acc);
        break;
    }
    case Inst::Op::Div:
    case Inst::Op::Mod: {
        DivMagic mg;
        if (in.uns && in.b.kind == Operand::Kind::Imm && unsignedMagic(static_cast<std::uint64_t>(in.b.imm), mg)) {
            // n / d by a multiply (rcx = n, rdx = the high half of n * m), then n % d = n - q * d
            loadRcx(im, in.a);
            movImm(im, Rax, static_cast<std::int64_t>(mg.m));
            unaryF7(im, Rcx, 4);  // MUL /4: rdx:rax = rax * rcx
            if (!mg.add) {
                if (mg.s > 0) shiftImm(im, Rdx, 5, mg.s);
            } else {
                movReg(im, Rax, Rcx);
                aluReg(im, 0x29, Rax, Rdx);  // sub rax, rdx
                shiftImm(im, Rax, 5, 1);
                aluReg(im, 0x01, Rax, Rdx);  // add rax, rdx
                if (mg.s > 0) shiftImm(im, Rax, 5, mg.s);
                movReg(im, Rdx, Rax);
            }
            if (in.op == Inst::Op::Div) {
                storeReg(im, in.dst, Rdx);
            } else {
                imulImm(im, Rdx, Rdx, static_cast<std::int32_t>(in.b.imm));
                aluReg(im, 0x29, Rcx, Rdx);  // sub rcx, rdx
                storeReg(im, in.dst, Rcx);
            }
            break;
        }
        // round E6: a signed n / d by a constant d: the quotient in rdx (n stays in rcx); then n % d = n - q * d
        auto signedResult = [&]() {
            if (in.op == Inst::Op::Div) {
                storeReg(im, in.dst, Rdx);
                return;
            }
            imulImm(im, Rdx, Rdx, static_cast<std::int32_t>(in.b.imm));
            aluReg(im, 0x29, Rcx, Rdx);  // sub rcx, rdx
            storeReg(im, in.dst, Rcx);
        };
        if (!in.uns && in.b.kind == Operand::Kind::Imm && signedMagic(in.b.imm, mg)) {
            // by a multiply: rdx = the high half of n * m
            loadRcx(im, in.a);
            movImm(im, Rax, static_cast<std::int64_t>(mg.m));
            unaryF7(im, Rcx, 5);  // IMUL /5: rdx:rax = rax * rcx, signed
            if (mg.add) aluReg(im, 0x01, Rdx, Rcx);  // add rdx, rcx
            if (mg.s > 0) shiftImm(im, Rdx, 7, mg.s);  // sar rdx, s
            movReg(im, Rax, Rdx);
            shiftImm(im, Rax, 5, 63);  // shr rax, 63: 1 when the quotient so far is negative
            aluReg(im, 0x01, Rdx, Rax);  // add rdx, rax
            signedResult();
            break;
        }
        if (!in.uns && in.b.kind == Operand::Kind::Imm && in.b.imm >= 2 && in.b.imm < (1ll << 31) &&
            (in.b.imm & (in.b.imm - 1)) == 0) {
            // by 2^k: add 2^k - 1 to a negative n (rounding toward 0), then shift (q * d is the same as q << k)
            int k = 0;
            while ((1ll << k) < in.b.imm) ++k;
            loadRcx(im, in.a);
            movReg(im, Rdx, Rcx);
            shiftImm(im, Rdx, 7, 63);      // sar rdx, 63: all ones when n < 0
            shiftImm(im, Rdx, 5, 64 - k);  // shr rdx, 64 - k: 2^k - 1 when n < 0
            aluReg(im, 0x01, Rdx, Rcx);    // add rdx, rcx
            shiftImm(im, Rdx, 7, k);       // sar rdx, k: the quotient
            signedResult();
            break;
        }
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
        storeReg(im, in.dst, in.op == Inst::Op::Div ? Rax : Rdx);
        break;
    }
    case Inst::Op::Bit:
        emitBit(im, in);
        break;
    case Inst::Op::Neg:
    case Inst::Op::Not: {
        int acc = intRegOf(in.dst) >= 0 ? intRegOf(in.dst) : Rax;
        loadReg(im, acc, in.a);
        unaryF7(im, acc, in.op == Inst::Op::Neg ? 3 : 2);
        storeReg(im, in.dst, acc);
        break;
    }
    case Inst::Op::Ceq:
    case Inst::Op::Cne:
    case Inst::Op::Clt:
    case Inst::Op::Cle:
    case Inst::Op::Cgt:
    case Inst::Op::Cge: {
        cmpWith(im, in.a, in.b);
        const int cc = ccByte(in.op, in.uns) & 15;
        if (curPlan.fused.count(&in)) {
            pending = Pending{1, cc};
            break;
        }
        int d = intRegOf(in.dst) >= 0 ? intRegOf(in.dst) : Rax;
        setccReg(im, cc, d);
        storeReg(im, in.dst, d);
        break;
    }
    case Inst::Op::Select: {
        // dst = a != 0 ? b : args[0]: the "no" value into the result's register, then cmovcc from the "yes" value's.
        // The condition is the flags a fused compare left (planBranches), or a test of a. Every load below is a MOV,
        // so the flags stay as they are.
        const Operand no = in.args.empty() ? Operand::none() : in.args[0];
        auto fusedAt = curPlan.selects.find(&in);
        int cc = 0x5;  // ne: a is not zero
        if (fusedAt != curPlan.selects.end() && pending.kind == 1) {
            cc = pending.cc;
            if (fusedAt->second) pending = Pending();
        } else if (in.a.kind == Operand::Kind::Imm) {
            int acc = intRegOf(in.dst) >= 0 ? intRegOf(in.dst) : Rax;
            loadReg(im, acc, in.a.imm != 0 ? in.b : no);
            storeReg(im, in.dst, acc);
            break;
        } else {
            int rc = intReg(in.a);
            if (rc < 0) {
                loadReg(im, Rdx, in.a);
                rc = Rdx;
            }
            aluReg(im, 0x85, rc, rc);  // test rc, rc
        }
        int rt = intReg(in.b);
        if (rt < 0) {
            loadReg(im, Rcx, in.b);
            rt = Rcx;
        }
        const int d = intRegOf(in.dst);
        const int acc = d >= 0 && d != rt ? d : Rax;
        loadReg(im, acc, no);
        cmovReg(im, cc, acc, rt);
        storeReg(im, in.dst, acc);
        break;
    }
    case Inst::Op::Jmp:
        if (nextBlock(in) != in.label) jmpRel(im, blockLabel(f.name, in.label));
        break;
    case Inst::Op::Br: {
        if (pending.kind != 0) {
            Pending c = pending;
            pending = Pending();
            branchOn(im, f, in, c);
            break;
        }
        int r = intReg(in.a);
        if (r < 0) {
            loadReg(im, Rax, in.a);
            r = Rax;
        }
        aluReg(im, 0x85, r, r);
        branchOn(im, f, in, Pending{1, 0x5});  // jne: not zero
        break;
    }
    case Inst::Op::Switch: {
        // cmp idx, n; jae default; lea rcx, [rip+table]; movsxd rdx, [rcx+idx*4]; add rcx, rdx; jmp rcx; table: the
        // blocks' offsets from the table, so the code needs no relocation (a shared library, a Windows image at any
        // base). rcx and rdx hold no value across instructions (they are not in kPhys).
        int r = intReg(in.a);
        if (r < 0) {
            loadReg(im, Rax, in.a);
            r = Rax;
        }
        aluImm(im, r, static_cast<std::int32_t>(in.labels.size()), 7);
        jccRel(im, 0x3, blockLabel(f.name, in.label));  // jae: unsigned, so a negative index is out of range too
        const std::size_t disp = leaRipHere(im, Rcx);
        loadMem(im, Rdx, Rcx, 0, 4, false, r, 4);
        aluReg(im, 0x01, Rcx, Rdx);
        jmpReg(im, Rcx);
        const std::size_t table = im.bytes.size();
        const auto rel = static_cast<std::uint32_t>(table - (disp + 4));
        for (int k = 0; k < 4; ++k) im.bytes[disp + static_cast<std::size_t>(k)] = static_cast<unsigned char>(rel >> (8 * k));
        note(im, [&] { return "jump table, " + std::to_string(in.labels.size()) + " entries"; });
        JumpTable t;
        t.at = table;
        for (const std::string& l : in.labels) {
            t.blocks.push_back(blockLabel(f.name, l));
            i32(im, 0);
        }
        curTables.push_back(std::move(t));
        break;
    }
    case Inst::Op::LeaFrame: {
        int d = intRegOf(in.dst) >= 0 ? intRegOf(in.dst) : Rax;
        leaRbp(im, d, static_cast<std::int32_t>(in.a.imm));
        storeReg(im, in.dst, d);
        break;
    }
    case Inst::Op::Call: {
        for (int v : spilled) spillSlot(im, v, true);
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
        // Straight into the argument registers: a value in a caller-saved home (rsi, rdi, r8, r9 among them) was written
        // to its slot above and is read from there, so no argument register is overwritten before it is read.
        for (int i = 0; i < nreg && i < regLimit; ++i)
            loadRegCall(im, intArgReg(i), in.args[static_cast<std::size_t>(i)], spilled);
        // Windows x64: the 32 bytes of shadow space sit between the return address and the stack arguments.
        if (w) aluImm(im, Rsp, kWin64ShadowBytes, 5);
        // From here to the add after the call the stack pointer is this much lower (Image::frames, the unwind tables).
        const std::size_t adjustFrom = im.bytes.size();
        const int adjustBytes = w ? kWin64ShadowBytes + 8 * (nstack + (nstack % 2))
                                  : (in.memArgs.empty() ? 8 * (nstack + (nstack % 2)) : 8 * nstack);
        if (in.func.empty()) {
            // a call through a pointer: the float and double arguments in xmm0-7 as well (System V
            // AMD64 ABI 3.2.3), al their count for a variadic one
            for (std::size_t i = 0; i < in.fpArgs.size() && i < 8; ++i)
                loadXmmCall(im, in.fpArgs[i], static_cast<int>(i), i < in.fpWidths.size() ? in.fpWidths[i] : 8, spilled);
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
                loadXmmCall(im, in.fpArgs[i], static_cast<int>(i), i < in.fpWidths.size() ? in.fpWidths[i] : 8, spilled);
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
        if (adjustBytes > 0 && !im.frames.empty()) im.frames.back().adjusts.push_back({adjustFrom, im.bytes.size(), adjustBytes});
        if (in.fp && in.dst >= 0) storeXmm(im, 0, in.dst, in.extra);
        else if (in.dst >= 0) storeReg(im, in.dst, Rax);
        if (in.b.kind == Operand::Kind::Reg && in.fpB) {
            storeXmm(im, in.fp ? 1 : 0, in.b.reg, 8);  // the second eightbyte, SSE class (ir.hpp, fpB)
        } else if (in.b.kind == Operand::Kind::Reg) {
            const int from = in.fp ? Rax : Rdx;  // the first integer eightbyte when a came in xmm0
            int h = homeOf(in.b.reg);
            if (h >= 0) movReg(im, kPhys[h], from);
            else if (fpHome(in.b.reg) >= 0) movqXmmGp(im, fpHome(in.b.reg), from, true);
            else movDisp(im, slotDisp(in.b.reg), from, true);
        }
        for (int v : reload) spillSlot(im, v, false);
        break;
    }
    case Inst::Op::Ret:
        if (in.fp) {
            loadXmm(im, in.a, 0, in.extra);
            if (in.b.kind != Operand::Kind::None && in.fpB) loadXmm(im, in.b, 1, 8);
            else if (in.b.kind != Operand::Kind::None) loadRax(im, in.b);  // after the xmm loads: they may use rax
            if (&in != curPlan.last) jmpRel(im, f.name + "_epilogue");
            break;
        }
        if (in.b.kind != Operand::Kind::None && in.fpB) {
            loadXmm(im, in.b, 0, 8);  // before rax is set: an immediate goes through rax
        } else if (in.b.kind != Operand::Kind::None) {
            if (in.b.kind == Operand::Kind::Imm) movImm(im, Rdx, in.b.imm);
            else if (homeOf(in.b.reg) >= 0) movReg(im, Rdx, kPhys[homeOf(in.b.reg)]);
            else if (fpHome(in.b.reg) >= 0) movqXmmGp(im, fpHome(in.b.reg), Rdx, false);
            else movDisp(im, slotDisp(in.b.reg), Rdx, false);
        }
        if (in.a.kind != Operand::Kind::None) {
            loadRax(im, in.a);
            sext(im, in.extra, in.uns);
        }
        if (&in != curPlan.last) jmpRel(im, f.name + "_epilogue");
        break;
    default:
        break;
    }
}

void emitMem(Image& im, const Inst& in, int localOff) {
    switch (in.op) {
    case Inst::Op::Local:
    case Inst::Op::Lea: {
        int d = intRegOf(in.dst) >= 0 ? intRegOf(in.dst) : Rax;
        leaRbp(im, d, in.op == Inst::Op::Local ? localOff : slotDisp(in.a.reg));
        storeReg(im, in.dst, d);
        break;
    }
    case Inst::Op::LeaSym: {
        const int d = intRegOf(in.dst) >= 0 ? intRegOf(in.dst) : Rax;
        if (in.tls) {
            leaTls(im, d, in.func);
        } else {
            leaRip(im, d, in.func);
        }
        storeReg(im, in.dst, d);
        break;
    }
    case Inst::Op::Load: {
        int base = intReg(in.a);
        if (base < 0) {
            loadReg(im, Rax, in.a);
            base = Rax;
        }
        const int index = memIndex(im, in);
        if (fpHome(in.dst) >= 0 && (in.extra == 4 || in.extra == 8)) {
            // a float value straight into its xmm home (for 4 bytes the upper half is unspecified, as it is for every
            // 4-byte float value: float operations leave it so)
            xmmBase(im, fpHome(in.dst), base, in.disp, in.extra, false, index, in.scale);
            break;
        }
        int d = intRegOf(in.dst) >= 0 ? intRegOf(in.dst) : Rax;
        loadMem(im, d, base, in.disp, in.extra, in.uns, index, in.scale);
        storeReg(im, in.dst, d);
        break;
    }
    case Inst::Op::Store: {
        int base = intReg(in.a);
        if (base < 0) {
            loadReg(im, Rax, in.a);
            base = Rax;
        }
        const int index = memIndex(im, in);
        const int width = in.extra == 0 ? 8 : in.extra;
        if (fpHome(in.b) >= 0 && (width == 4 || width == 8)) {
            xmmBase(im, fpHome(in.b), base, in.disp, width, true, index, in.scale);
        } else if (in.b.kind == Operand::Kind::Imm && (width < 8 || isImm32(in.b))) {
            // the low bytes of the constant
            storeMemImm(im, base, in.disp, static_cast<std::int32_t>(in.b.imm), width, index, in.scale);
        } else {
            int r = intReg(in.b);
            if (r < 0) {
                loadReg(im, Rcx, in.b);
                r = Rcx;
            }
            storeMem(im, base, in.disp, r, width, index, in.scale);
        }
        break;
    }
    case Inst::Op::GLoad:
        loadRipRax(im, in.func, in.extra, in.uns);
        storeReg(im, in.dst, Rax);
        break;
    case Inst::Op::GStore:
        loadRax(im, in.a);
        storeRipRax(im, in.func, in.extra);
        break;
    default:
        break;
    }
}

// The debugger's view of function f (Image::debugFuncs, obj/debug_info.hpp): its range, the frame base (rbp, set by
// the prologue) and where each named variable lives for the whole function: its value's register home, else its stack
// slot; a variable held by address is the memory at that address (a Local's own place in the frame when the address is
// one). A variable whose value no instruction mentions any more (the optimizer folded it away) gets no location.
// Register numbers: the System V AMD64 psABI's DWARF register mapping (figure 3.36): rax 0, rdx 1, rcx 2, rbx 3, rsi 4,
// rdi 5, rbp 6, rsp 7, r8-r15 8-15, xmm0-xmm15 17-32.
int dwarfRegOf(int machine) {
    static const int map[16] = {0, 2, 1, 3, 7, 6, 4, 5, 8, 9, 10, 11, 12, 13, 14, 15};
    return machine >= 0 && machine < 16 ? map[machine] : -1;
}

void recordDebug(Image& im, const Function& f, std::size_t start, const std::vector<int>& localOff, const RegHomes& homes) {
    DebugFrameMap map;
    map.frameReg = dwarfRegOf(Rbp);
    map.intReg = [](int v) { return intRegOf(v) >= 0 ? dwarfRegOf(intRegOf(v)) : -1; };
    map.fpReg = [](int v) { return fpHome(v) >= 0 ? 17 + fpHome(v) : -1; };
    map.slot = [](int v) { return slotDisp(v); };
    recordDebugFunction(im, f, start, localOff, homes, map);
}

}  // namespace

// d = the address of this thread's copy of the thread-local symbol `sym` (Inst::tls). Encodings from the Intel SDM vol. 2.
//  - ELF (Linux, and the Windows stand-ins' ELF objects), the initial-exec model of the System V AMD64 psABI's TLS
//    supplement: mov d, [rip + sym@gottpoff] (REX.W 8B /r, R_X86_64_GOTTPOFF: the linker puts the symbol's offset from
//    the thread pointer there, or into the instruction when it makes a program); add d, fs:[0] (64 REX.W 03 /r, SIB 25
//    disp32 0: the thread pointer's first word is its own address on x86-64).
//  - COFF (Windows objects), the PE/COFF specification's .tls section: mov eax, [rip + _tls_index] (8B 05); mov rcx,
//    gs:[0x58] (65 48 8B 0C 25 58 00 00 00: the TEB's ThreadLocalStoragePointer); mov rcx, [rcx + rax*8] (48 8B 0C C1:
//    this module's TLS block); lea d, [rcx + sym@secrel] (REX.W 8D /r, mod 10 base rcx, IMAGE_REL_AMD64_SECREL).
//    rax and rcx are the selection's scratch.
void leaTls(Image& im, int d, const std::string& sym) {
    if (im.coffTls) {
        note(im, [&] {
            return "mov eax, [rip+_tls_index]; mov rcx, gs:[0x58]; mov rcx, [rcx+rax*8]; lea " + r64(d) + ", [rcx+" + sym +
                   "@secrel]";
        });
        u8(im, 0x8B);
        u8(im, 0x05);
        rel32(im, "_tls_index", FixKind::Pc32);
        for (unsigned char c : {0x65, 0x48, 0x8B, 0x0C, 0x25, 0x58, 0x00, 0x00, 0x00, 0x48, 0x8B, 0x0C, 0xC1}) u8(im, c);
        u8(im, static_cast<unsigned>(0x48 | ((d & 8) ? 4 : 0)));
        u8(im, 0x8D);
        u8(im, static_cast<unsigned>(modrm(2, d, Rcx)));
        rel32(im, sym, FixKind::SecRel32);
        return;
    }
    note(im, [&] { return "mov " + r64(d) + ", [rip+" + sym + "@gottpoff]; add " + r64(d) + ", fs:[0]"; });
    rexW(im, d, Rbp);
    u8(im, 0x8B);
    u8(im, static_cast<unsigned>(modrm(0, d, Rbp)));
    rel32(im, sym, FixKind::TlsIe32);
    u8(im, 0x64);
    u8(im, static_cast<unsigned>(0x48 | ((d & 8) ? 4 : 0)));
    u8(im, 0x03);
    u8(im, static_cast<unsigned>(modrm(0, d, Rsp)));
    for (unsigned char c : {0x25, 0x00, 0x00, 0x00, 0x00}) u8(im, c);
}

void selectFunction(Image& im, const Function& original, Target target) {
    Function f = original;
    foldAddresses(f);
    curTarget = target;
    fuseLow32(f);
    const bool win = onWin();
    const std::vector<char> vecRegs = vectorRegs(f);
    curHasVec = false;
    for (char c : vecRegs) curHasVec = curHasVec || c;
    RegHomes homes = assignRegs(f, floatPool(target, curHasVec));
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
    curPlan = planBranches(f);
    pending = Pending();
    curPool.clear();
    curPoolOwner = f.name;
    std::size_t start = im.bytes.size();
    im.labels[f.name] = start;
    int slots = slotCount(f, homes);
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
    curVecSlot.assign(static_cast<std::size_t>(slots), 0);
    curVecScratch = 0;
    if (curHasVec) {
        for (std::size_t v = 0; v < vecRegs.size() && v < curVecSlot.size(); ++v) {
            if (!vecRegs[v]) continue;
            cursor += 16;
            curVecSlot[v] = -cursor;
        }
        cursor += 64;
        curVecScratch = -cursor;
    }
    int saveBase = cursor;
    cursor += static_cast<int>(homes.saved.size()) * 8;
    // Windows x64: the callee-saved xmm6-xmm15 this function uses, all 16 bytes of each (MOVUPS: no alignment needed).
    std::vector<int> fpSaveDisp;
    for (std::size_t i = 0; i < homes.fsaved.size(); ++i) {
        cursor += 16;
        fpSaveDisp.push_back(-cursor);
    }
    int used = cursor;
    if (used % 16) used += 8;
    std::vector<int> saveDisp;
    for (std::size_t i = 0; i < homes.saved.size(); ++i)
        saveDisp.push_back(-(saveBase + 8 * (static_cast<int>(i) + 1)));
    pushReg(im, Rbp);
    movReg(im, Rbp, Rsp);
    const std::size_t frameSet = im.bytes.size();
    if ((win || target == Target::SysVOnWindows) && used >= 4096) {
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
    // The unwind record of this prologue (Image::frames): push rbp, the allocation, then each register stored, at its
    // place above the stack pointer the prologue ends with (rbp - used).
    Image::Frame frame;
    frame.start = start;
    frame.prolog.push_back({Image::FrameStep::Push, start + 1, Rbp, 0});
    if (used) frame.prolog.push_back({Image::FrameStep::Alloc, im.bytes.size(), 0, used});
    for (std::size_t i = 0; i < homes.saved.size(); ++i) {
        movDisp(im, saveDisp[i], kPhys[homes.saved[i]], true);
        frame.prolog.push_back({Image::FrameStep::SaveGp, im.bytes.size(), kPhys[homes.saved[i]], used + saveDisp[i]});
    }
    for (std::size_t i = 0; i < homes.fsaved.size(); ++i) {
        movupsFrame(im, kFpWin[homes.fsaved[i]], fpSaveDisp[i], true);
        frame.prolog.push_back({Image::FrameStep::SaveXmm, im.bytes.size(), kFpWin[homes.fsaved[i]], used + fpSaveDisp[i]});
    }
    frame.prologEnd = im.bytes.size();
    frame.frameReg = Rbp;  // rbp = the stack pointer after the push: the frame address is rbp + 16 (obj/eh_frame.hpp)
    frame.frameRegAt = frameSet;
    im.frames.push_back(frame);
    // The float parameters arrive in xmm0, xmm1, ...; one whose home is another parameter's incoming register goes
    // through its slot (stored first, loaded last), so no parameter is overwritten before it is read.
    // They are moved before an integer parameter is put into a float home (which may be one of those registers).
    auto moveFpParams = [&] {
        const std::size_t nfp = f.fpParams.size();
        auto clashes = [&](std::size_t i) {
            const int h = fpHome(f.fpParams[i]);
            return h >= 0 && h != static_cast<int>(i) && h < static_cast<int>(nfp);
        };
        for (std::size_t i = 0; i < nfp; ++i)
            if (clashes(i)) xmmMem(im, static_cast<int>(i), slotDisp(f.fpParams[i]), 8, true);
        for (std::size_t i = 0; i < nfp; ++i) {
            if (clashes(i)) continue;
            int w = i < f.fpParamWidths.size() ? f.fpParamWidths[i] : 8;
            storeXmm(im, static_cast<int>(i), f.fpParams[i], w);
        }
        for (std::size_t i = 0; i < nfp; ++i)
            if (clashes(i)) xmmMem(im, fpHome(f.fpParams[i]), slotDisp(f.fpParams[i]), 8, false);
    };
    const int regLimit = intArgRegCount();
    int nreg = f.params < regLimit ? f.params : regLimit;
    if (f.varIntNamed >= 0) {
        // A variadic function: every parameter through its slot (the save area below reads the argument registers).
        for (int i = 0; i < nreg; ++i) {
            movReg(im, Rax, intArgReg(i));
            movDisp(im, slotDisp(i), Rax, true);
        }
        if (!localOff.empty()) {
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
        moveFpParams();
        for (int i = 0; i < nreg; ++i) {
            int h = homeOf(i);
            if (fpHome(i) >= 0) xmmMem(im, fpHome(i), slotDisp(i), 8, false);  // an integer parameter used as a float
            if (h < 0) continue;
            movDisp(im, slotDisp(i), Rax, false);
            movReg(im, kPhys[h], Rax);
        }
    } else {
        moveFpParams();
        // Each parameter register straight to its home (or its slot). A home that is itself an argument register
        // (rsi, rdi, r8, r9) could still hold a parameter not yet moved: those go through their slots, read back last.
        auto isArgReg = [&](int r) {
            for (int j = 0; j < nreg; ++j)
                if (intArgReg(j) == r) return true;
            return false;
        };
        std::vector<int> later;
        for (int i = 0; i < nreg; ++i) {
            const int from = intArgReg(i);
            const int h = intRegOf(i);
            if (fpHome(i) >= 0) {
                movqXmmGp(im, fpHome(i), from, true);  // an integer parameter used as a float: its bits, no slot
            } else if (h < 0) {
                movDisp(im, slotDisp(i), from, true);
            } else if (h == from) {
                // already there
            } else if (!isArgReg(h)) {
                movReg(im, h, from);
            } else {
                movDisp(im, slotDisp(i), from, true);
                later.push_back(i);
            }
        }
        for (int i : later) movDisp(im, slotDisp(i), intRegOf(i), false);
    }
    for (int i = regLimit; i < f.params; ++i) {
        // above the saved rbp and the return address (and, on Windows, the caller's 32-byte shadow space)
        int disp = (win ? 16 + kWin64ShadowBytes : 16) + 8 * (i - regLimit);
        movDisp(im, disp, Rax, false);
        movSlotRax(im, i);
    }
    // the code, block by block; then the return sequence at "<function>_epilogue"
    selectBlocks(im, f, start, localOff, homes, [&](const Inst& in, int off) { emitMem(im, in, off); },
                 [&](const Inst& in, const auto& spill, const auto& reload) { emitInst(im, f, in, spill, reload); });
    fillJumpTables(im, curTables);
    for (std::size_t i = 0; i < homes.saved.size(); ++i)
        movDisp(im, saveDisp[i], kPhys[homes.saved[i]], false);
    for (std::size_t i = 0; i < homes.fsaved.size(); ++i)
        movupsFrame(im, kFpWin[homes.fsaved[i]], fpSaveDisp[i], false);
    movReg(im, Rsp, Rbp);
    popReg(im, Rbp);
    im.frames.back().epilog = im.bytes.size();
    note(im, [] { return std::string("ret"); });
    u8(im, 0xC3);
    im.frames.back().end = im.bytes.size();
    if (!f.debugVars.empty() || !f.debugName.empty()) recordDebug(im, f, start, localOff, homes);
    curHomes = nullptr;
    const std::size_t codeEnd = im.bytes.size();
    emitPool(im);
    Image::Pub p;
    p.name = f.name;
    p.off = start;
    p.sec = 1;
    p.size = static_cast<int>(codeEnd - start);
    p.func = true;
    p.global = !f.localSym;
    p.weak = f.weakSym;
    p.hidden = f.hiddenSym;
    im.pubs.push_back(p);
}


}  // namespace x64
}  // namespace okaycodegen
