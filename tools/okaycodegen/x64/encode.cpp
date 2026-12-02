// The x86-64 instruction encoder (x64/encode.hpp). Written from the Intel SDM vol. 2.
#include "x64/encode.hpp"

namespace okaycodegen {
namespace x64 {

namespace {

// Mnemonics for the listing, from the Intel SDM vol. 2 opcode tables.
std::string aluName(int opcode) {
    switch (opcode) {
    case 0x89: return "mov";
    case 0x01: return "add";
    case 0x29: return "sub";
    case 0x21: return "and";
    case 0x09: return "or";
    case 0x31: return "xor";
    case 0x39: return "cmp";
    case 0x85: return "test";
    default: return "op" + std::to_string(opcode);
    }
}

// The /digit of a group opcode (81 /n, D3 /n, F7 /n).
std::string extName(int opcode, int ext) {
    static const char* const k81[] = {"add", "or", "adc", "sbb", "and", "sub", "xor", "cmp"};
    static const char* const kD3[] = {"rol", "ror", "rcl", "rcr", "shl", "shr", "sal", "sar"};
    static const char* const kF7[] = {"test", "test", "not", "neg", "mul", "imul", "div", "idiv"};
    const char* const* t = opcode == 0x81 ? k81 : opcode == 0xD3 ? kD3 : kF7;
    return t[ext & 7];
}

std::string sizeName(int width) { return width == 1 ? "byte" : width == 2 ? "word" : width == 4 ? "dword" : "qword"; }

std::string loadName(int width, bool uns) {
    if (width == 4) return uns ? "mov eax, dword " : "movsxd rax, dword ";
    return std::string(uns ? "movzx" : "movsx") + " rax, " + sizeName(width) + " ";
}

}  // namespace

std::string r64(int reg) {
    static const char* const k[] = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi",
                                    "r8",  "r9",  "r10", "r11", "r12", "r13", "r14", "r15"};
    return k[reg & 15];
}

std::string rbpAt(int disp) {
    if (disp < 0) return "[rbp-" + std::to_string(-static_cast<long long>(disp)) + "]";
    return "[rbp+" + std::to_string(disp) + "]";
}

std::string ccName(int cc) {
    static const char* const k[] = {"o", "no", "b", "ae", "e", "ne", "be", "a", "s", "ns", "p", "np", "l", "ge", "le", "g"};
    return k[cc & 15];
}

void rexW(Image& im, int reg, int rm) {
    int x = 0x48;
    if (reg & 8) x |= 0x4;
    if (rm & 8) x |= 0x1;
    u8(im, x);
}

int modrm(int mod, int reg, int rm) { return (mod << 6) | ((reg & 7) << 3) | (rm & 7); }

void opReg(Image& im, int opcode, int dstRm, int srcReg) {
    note(im, [&] { return aluName(opcode) + " " + r64(dstRm) + ", " + r64(srcReg); });
    rexW(im, srcReg, dstRm);
    u8(im, opcode);
    u8(im, modrm(3, srcReg, dstRm));
}

void movReg(Image& im, int dst, int src) { opReg(im, 0x89, dst, src); }

void sext(Image& im, int width, bool uns) {
    if (width != 1 && width != 2 && width != 4) return;
    note(im, [&] {
        if (width == 4) return std::string(uns ? "mov eax, eax" : "movsxd rax, eax");
        return std::string(uns ? "movzx" : "movsx") + " rax, " + (width == 1 ? "al" : "ax");
    });
    if (uns && width == 4) {
        u8(im, 0x89);
        u8(im, modrm(3, Rax, Rax));
        return;
    }
    rexW(im, Rax, Rax);
    if (!uns && width == 4) {
        u8(im, 0x63);
    } else {
        u8(im, 0x0F);
        u8(im, uns ? (width == 1 ? 0xB6 : 0xB7) : (width == 1 ? 0xBE : 0xBF));
    }
    u8(im, modrm(3, Rax, Rax));
}

void movImm(Image& im, int dst, std::int64_t v) {
    note(im, [&] { return "mov " + r64(dst) + ", " + std::to_string(v); });
    rexW(im, 0, dst);
    u8(im, 0xB8 + (dst & 7));
    u64(im, static_cast<std::uint64_t>(v));
}

void aluReg(Image& im, int opcode, int dst, int src) { opReg(im, opcode, dst, src); }

void aluImm(Image& im, int dst, std::int32_t imm, int ext) {
    note(im, [&] { return extName(0x81, ext) + " " + r64(dst) + ", " + std::to_string(imm); });
    rexW(im, ext, dst);
    u8(im, 0x81);
    u8(im, modrm(3, ext, dst));
    i32(im, imm);
}

void imulReg(Image& im, int dst, int src) {
    note(im, [&] { return "imul " + r64(dst) + ", " + r64(src); });
    rexW(im, dst, src);
    u8(im, 0x0F);
    u8(im, 0xAF);
    u8(im, modrm(3, dst, src));
}

void shiftCl(Image& im, int dst, int ext) {
    note(im, [&] { return extName(0xD3, ext) + " " + r64(dst) + ", cl"; });
    rexW(im, ext, dst);
    u8(im, 0xD3);
    u8(im, modrm(3, ext, dst));
}

void unaryF7(Image& im, int dst, int ext) {
    note(im, [&] { return extName(0xF7, ext) + " " + r64(dst); });
    rexW(im, ext, dst);
    u8(im, 0xF7);
    u8(im, modrm(3, ext, dst));
}

void setcc(Image& im, int cc) {
    note(im, [&] { return "set" + ccName(cc) + " al"; });
    u8(im, 0x0F);
    u8(im, cc);
    u8(im, modrm(3, 0, Rax));
}

void movzxAl(Image& im) {
    note(im, [] { return std::string("movzx rax, al"); });
    rexW(im, Rax, Rax);
    u8(im, 0x0F);
    u8(im, 0xB6);
    u8(im, modrm(3, Rax, Rax));
}

void rel32(Image& im, const std::string& target, FixKind kind) {
    Fix f;
    f.kind = kind;
    f.at = im.bytes.size();
    f.target = target;
    im.fixes.push_back(f);
    u32(im, 0);
}

void jmpRel(Image& im, const std::string& target) {
    note(im, [&] { return "jmp " + target; });
    u8(im, 0xE9);
    rel32(im, target, FixKind::Rel32);
}

void jneRel(Image& im, const std::string& target) {
    note(im, [&] { return "jne " + target; });
    u8(im, 0x0F);
    u8(im, 0x85);
    rel32(im, target, FixKind::Rel32);
}

void callRel(Image& im, const std::string& target) {
    note(im, [&] { return "call " + target; });
    u8(im, 0xE8);
    rel32(im, target, FixKind::Plt32);
}

void pushReg(Image& im, int reg) {
    note(im, [&] { return "push " + r64(reg); });
    if (reg >= 8) u8(im, 0x41);
    u8(im, 0x50 + (reg & 7));
}

void popReg(Image& im, int reg) {
    note(im, [&] { return "pop " + r64(reg); });
    if (reg >= 8) u8(im, 0x41);
    u8(im, 0x58 + (reg & 7));
}

void leaRaxRbp(Image& im, std::int32_t disp) {
    note(im, [&] { return "lea rax, " + rbpAt(disp); });
    rexW(im, Rax, Rbp);
    u8(im, 0x8D);
    u8(im, modrm(2, Rax, Rbp));
    i32(im, disp);
}

void leaRaxRip(Image& im, const std::string& target) {
    note(im, [&] { return "lea rax, [rip+" + target + "]"; });
    rexW(im, Rax, Rbp);
    u8(im, 0x8D);
    u8(im, modrm(0, Rax, Rbp));
    rel32(im, target, FixKind::Pc32);
}

void movRaxRip(Image& im, const std::string& target) {
    note(im, [&] { return "mov rax, [rip+" + target + "]"; });
    rexW(im, Rax, Rbp);
    u8(im, 0x8B);
    u8(im, modrm(0, Rax, Rbp));
    rel32(im, target, FixKind::Pc32);
}

void movRipRax(Image& im, const std::string& target) {
    note(im, [&] { return "mov [rip+" + target + "], rax"; });
    rexW(im, Rax, Rbp);
    u8(im, 0x89);
    u8(im, modrm(0, Rax, Rbp));
    rel32(im, target, FixKind::Pc32);
}

void movRaxMemRax(Image& im) {
    note(im, [] { return std::string("mov rax, [rax]"); });
    rexW(im, Rax, Rax);
    u8(im, 0x8B);
    u8(im, modrm(0, Rax, Rax));
}

void movMemRaxRcx(Image& im) {
    note(im, [] { return std::string("mov [rax], rcx"); });
    rexW(im, Rcx, Rax);
    u8(im, 0x89);
    u8(im, modrm(0, Rcx, Rax));
}

void loadMemRax(Image& im, int width, bool uns) {
    if (width == 8 || width == 0) {
        movRaxMemRax(im);
        return;
    }
    note(im, [&] { return loadName(width, uns) + "[rax]"; });
    if (uns && width == 4) {
        u8(im, 0x8B);
        u8(im, modrm(0, Rax, Rax));
        return;
    }
    rexW(im, Rax, Rax);
    if (!uns && width == 4) {
        u8(im, 0x63);
        u8(im, modrm(0, Rax, Rax));
        return;
    }
    u8(im, 0x0F);
    u8(im, uns ? (width == 1 ? 0xB6 : 0xB7) : (width == 1 ? 0xBE : 0xBF));
    u8(im, modrm(0, Rax, Rax));
}

void loadRipRax(Image& im, const std::string& target, int width, bool uns) {
    if (width == 8 || width == 0) {
        movRaxRip(im, target);
        return;
    }
    note(im, [&] { return loadName(width, uns) + "[rip+" + target + "]"; });
    if (uns && width == 4) {
        u8(im, 0x8B);
        u8(im, modrm(0, Rax, Rbp));
        rel32(im, target, FixKind::Pc32);
        return;
    }
    rexW(im, Rax, Rbp);
    if (!uns && width == 4) {
        u8(im, 0x63);
        u8(im, modrm(0, Rax, Rbp));
        rel32(im, target, FixKind::Pc32);
        return;
    }
    u8(im, 0x0F);
    u8(im, uns ? (width == 1 ? 0xB6 : 0xB7) : (width == 1 ? 0xBE : 0xBF));
    u8(im, modrm(0, Rax, Rbp));
    rel32(im, target, FixKind::Pc32);
}

void storeMemRcx(Image& im, int width) {
    if (width == 8 || width == 0) {
        movMemRaxRcx(im);
        return;
    }
    note(im, [&] { return "mov " + sizeName(width) + " [rax], " + (width == 1 ? "cl" : width == 2 ? "cx" : "ecx"); });
    if (width == 2) u8(im, 0x66);
    u8(im, width == 1 ? 0x88 : 0x89);
    u8(im, modrm(0, Rcx, Rax));
}

void storeRipRax(Image& im, const std::string& target, int width) {
    if (width == 8 || width == 0) {
        movRipRax(im, target);
        return;
    }
    note(im, [&] { return "mov " + sizeName(width) + " [rip+" + target + "], " + (width == 1 ? "al" : width == 2 ? "ax" : "eax"); });
    if (width == 2) u8(im, 0x66);
    u8(im, width == 1 ? 0x88 : 0x89);
    u8(im, modrm(0, Rax, Rbp));
    rel32(im, target, FixKind::Pc32);
}

void xmmMem(Image& im, int xmm, int disp, int width, bool store) {
    note(im, [&] {
        std::string x = "xmm" + std::to_string(xmm);
        return std::string(width <= 4 ? "movss " : "movsd ") + (store ? rbpAt(disp) + ", " + x : x + ", " + rbpAt(disp));
    });
    u8(im, width <= 4 ? 0xF3 : 0xF2);
    if (xmm & 8) u8(im, 0x44);  // REX.R
    u8(im, 0x0F);
    u8(im, store ? 0x11 : 0x10);
    u8(im, modrm(2, xmm & 7, Rbp));
    i32(im, disp);
}

void movqXmmRax(Image& im, int xmm, bool toXmm) { movqXmmGp(im, xmm, Rax, toXmm); }

namespace {

std::string xmmName(int x) { return "xmm" + std::to_string(x); }

// The mandatory prefix, then REX (W, R from reg, B from rm) when needed, then 0F and the opcode.
void sseHead(Image& im, int prefix, int opcode, int reg, int rm, bool w) {
    if (prefix) u8(im, prefix);
    int rex = 0x40 | (w ? 8 : 0) | ((reg & 8) ? 4 : 0) | ((rm & 8) ? 1 : 0);
    if (rex != 0x40) u8(im, rex);
    u8(im, 0x0F);
    u8(im, opcode);
}

}  // namespace

void sse(Image& im, const char* name, int prefix, int opcode, int reg, int rm, bool gpReg, bool gpRm, bool w) {
    note(im, [&] {
        static const char* const k32[] = {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi",
                                          "r8d", "r9d", "r10d", "r11d", "r12d", "r13d", "r14d", "r15d"};
        auto nameOf = [&](int r, bool gp) { return gp ? (w ? r64(r) : std::string(k32[r & 15])) : xmmName(r); };
        return std::string(name) + " " + nameOf(reg, gpReg) + ", " + nameOf(rm, gpRm);
    });
    sseHead(im, prefix, opcode, reg, rm, w);
    u8(im, modrm(3, reg & 7, rm & 7));
}

void sseFrame(Image& im, const char* name, int prefix, int opcode, int reg, int disp) {
    note(im, [&] { return std::string(name) + " " + xmmName(reg) + ", " + rbpAt(disp); });
    sseHead(im, prefix, opcode, reg, Rbp, false);
    u8(im, modrm(2, reg & 7, Rbp));
    i32(im, disp);
}

void movupsFrame(Image& im, int xmm, int disp, bool store) {
    note(im, [&] { return store ? "movups " + rbpAt(disp) + ", " + xmmName(xmm) : "movups " + xmmName(xmm) + ", " + rbpAt(disp); });
    sseHead(im, 0, store ? 0x11 : 0x10, xmm, Rbp, false);
    u8(im, modrm(2, xmm & 7, Rbp));
    i32(im, disp);
}

void movaps(Image& im, int dst, int src) { sse(im, "movaps", 0, 0x28, dst, src); }

void movqXmmGp(Image& im, int xmm, int gp, bool toXmm) {
    note(im, [&] { return toXmm ? "movq " + xmmName(xmm) + ", " + r64(gp) : "movq " + r64(gp) + ", " + xmmName(xmm); });
    // 6E is movq xmm, r/m64; 7E is movq r/m64, xmm. The xmm register is the ModRM reg field in both.
    sseHead(im, 0x66, toXmm ? 0x6E : 0x7E, xmm, gp, true);
    u8(im, modrm(3, xmm & 7, gp & 7));
}

void xmmBase(Image& im, int xmm, int base, int disp, int width, bool store) {
    note(im, [&] {
        std::string m = "[" + r64(base) + (disp ? "+" + std::to_string(disp) : "") + "]";
        return std::string(width <= 4 ? "movss " : "movsd ") + (store ? m + ", " + xmmName(xmm) : xmmName(xmm) + ", " + m);
    });
    sseHead(im, width <= 4 ? 0xF3 : 0xF2, store ? 0x11 : 0x10, xmm, base, false);
    // base rsp/r12 would need a SIB byte, rbp/r13 with no displacement a disp8: the selector passes rax or rcx.
    if (disp == 0 && (base & 7) != Rbp) {
        u8(im, modrm(0, xmm & 7, base & 7));
    } else {
        u8(im, modrm(2, xmm & 7, base & 7));
        i32(im, disp);
    }
}

void fpBin(Image& im, int width, int opcode) {
    note(im, [&] {
        const char* op = opcode == 0x58 ? "add" : opcode == 0x5C ? "sub" : opcode == 0x59 ? "mul" : opcode == 0x5E ? "div" : "sqrt";
        return std::string(op) + (width <= 4 ? "ss" : "sd") + " xmm0, xmm1";
    });
    u8(im, width <= 4 ? 0xF3 : 0xF2);
    u8(im, 0x0F);
    u8(im, opcode);
    u8(im, modrm(3, 0, 1));
}

void movDisp(Image& im, int disp, int reg, bool store) {
    note(im, [&] { return store ? "mov " + rbpAt(disp) + ", " + r64(reg) : "mov " + r64(reg) + ", " + rbpAt(disp); });
    rexW(im, reg, Rbp);
    u8(im, store ? 0x89 : 0x8B);
    u8(im, modrm(2, reg, Rbp));
    i32(im, disp);
}

}  // namespace x64
}  // namespace okaycodegen
