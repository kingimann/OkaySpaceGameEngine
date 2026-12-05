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

// The general registers' names by size (Intel SDM vol. 1, 3.4.1 and 3.7.2.1): row 0 64-bit, 1 32-bit, 2 16-bit, 3 8-bit.
const char* const kRegNames[4][16] = {
    {"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15"},
    {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi", "r8d", "r9d", "r10d", "r11d", "r12d", "r13d", "r14d", "r15d"},
    {"ax", "cx", "dx", "bx", "sp", "bp", "si", "di", "r8w", "r9w", "r10w", "r11w", "r12w", "r13w", "r14w", "r15w"},
    {"al", "cl", "dl", "bl", "spl", "bpl", "sil", "dil", "r8b", "r9b", "r10b", "r11b", "r12b", "r13b", "r14b", "r15b"}};
}  // namespace

std::string r64(int reg) { return kRegNames[0][reg & 15]; }
std::string r32(int reg) { return kRegNames[1][reg & 15]; }
std::string r16(int reg) { return kRegNames[2][reg & 15]; }
std::string r8(int reg) { return kRegNames[3][reg & 15]; }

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

void sext(Image& im, int width, bool uns) { sextReg(im, Rax, width, uns); }

void sextReg(Image& im, int reg, int width, bool uns) { sextFrom(im, reg, reg, width, uns); }

void sextFrom(Image& im, int dst, int src, int width, bool uns) {
    if (width != 1 && width != 2 && width != 4) return;
    note(im, [&] {
        std::string r = r64(dst);
        if (width == 4) return uns ? "mov " + r32(dst) + ", " + r32(src) : "movsxd " + r + ", " + r32(src);
        return std::string(uns ? "movzx " : "movsx ") + r + ", " + (width == 1 ? r8(src) : r16(src));
    });
    if (uns && width == 4) {
        // MOV r/m32, r32 (89 /r): writing a 32-bit register clears the upper half
        if ((src & 8) || (dst & 8)) u8(im, 0x40 | ((src & 8) ? 4 : 0) | ((dst & 8) ? 1 : 0));
        u8(im, 0x89);
        u8(im, modrm(3, src, dst));
        return;
    }
    rexW(im, dst, src);
    if (!uns && width == 4) {
        u8(im, 0x63);
    } else {
        u8(im, 0x0F);
        u8(im, uns ? (width == 1 ? 0xB6 : 0xB7) : (width == 1 ? 0xBE : 0xBF));
    }
    u8(im, modrm(3, dst, src));
}

// The shortest move of a constant: mov r32, imm32 (zero-extends) for 0..2^32-1, mov r/m64, imm32 (sign-extends)
// for the other 32-bit values, else mov r64, imm64 (Intel SDM vol. 2, MOV: B8+rd id, REX.W C7 /0 id, REX.W B8+rd io).
void movImm(Image& im, int dst, std::int64_t v) {
    note(im, [&] { return "mov " + r64(dst) + ", " + std::to_string(v); });
    if (v >= 0 && v <= 0xFFFFFFFFLL) {
        if (dst & 8) u8(im, 0x41);
        u8(im, 0xB8 + (dst & 7));
        u32(im, static_cast<std::uint32_t>(v));
    } else if (v >= -2147483648LL && v < 0) {
        rexW(im, 0, dst);
        u8(im, 0xC7);
        u8(im, modrm(3, 0, dst));
        i32(im, static_cast<std::int32_t>(v));
    } else {
        rexW(im, 0, dst);
        u8(im, 0xB8 + (dst & 7));
        u64(im, static_cast<std::uint64_t>(v));
    }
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

// A REX prefix only where a register number needs its fourth bit (r8d-r15d): no W, so the operation is 32-bit.
void rex32(Image& im, int reg, int rm) {
    if ((reg & 8) || (rm & 8)) u8(im, 0x40 | ((reg & 8) ? 0x4 : 0) | ((rm & 8) ? 0x1 : 0));
}

void aluReg32(Image& im, int opcode, int dst, int src) {
    note(im, [&] { return aluName(opcode) + " " + r32(dst) + ", " + r32(src); });
    rex32(im, src, dst);
    u8(im, opcode);
    u8(im, modrm(3, src, dst));
}

void aluImm32(Image& im, int dst, std::int32_t imm, int ext) {
    note(im, [&] { return extName(0x81, ext) + " " + r32(dst) + ", " + std::to_string(imm); });
    rex32(im, ext, dst);
    u8(im, 0x81);
    u8(im, modrm(3, ext, dst));
    i32(im, imm);
}

void imulReg32(Image& im, int dst, int src) {
    note(im, [&] { return "imul " + r32(dst) + ", " + r32(src); });
    rex32(im, dst, src);
    u8(im, 0x0F);
    u8(im, 0xAF);
    u8(im, modrm(3, dst, src));
}

void imulImm32(Image& im, int dst, int src, std::int32_t imm) {
    note(im, [&] { return "imul " + r32(dst) + ", " + r32(src) + ", " + std::to_string(imm); });
    rex32(im, dst, src);
    u8(im, 0x69);
    u8(im, modrm(3, dst, src));
    i32(im, imm);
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

// FF /4 with a register operand: an indirect jump to the address in reg (Intel SDM vol. 2, JMP).
void jmpReg(Image& im, int reg) {
    note(im, [&] { return "jmp " + r64(reg); });
    if (reg & 8) u8(im, 0x41);
    u8(im, 0xFF);
    u8(im, modrm(3, 4, reg));
}

// REX.W 8D /r with mod 00, rm 101: dst = the address of the next instruction plus disp. Returns where disp is, for the
// caller to fill in once it knows the target (a jump table placed right after the code that reads it).
std::size_t leaRipHere(Image& im, int dst) {
    note(im, [&] { return "lea " + r64(dst) + ", [rip+table]"; });
    rexW(im, dst, Rbp);
    u8(im, 0x8D);
    u8(im, modrm(0, dst, Rbp));
    const std::size_t at = im.bytes.size();
    i32(im, 0);
    return at;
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

void leaRaxRbp(Image& im, std::int32_t disp) { leaRbp(im, Rax, disp); }

void leaRaxRip(Image& im, const std::string& target) { leaRip(im, Rax, target); }

// lea dst, [rip + target]: REX.W 8D /r with ModRM mod 00, rm 101 (RIP + disp32; Intel SDM vol. 2, 2.2.1.6).
void leaRip(Image& im, int dst, const std::string& target) {
    note(im, [&] { return "lea " + r64(dst) + ", [rip+" + target + "]"; });
    rexW(im, dst, Rbp);
    u8(im, 0x8D);
    u8(im, modrm(0, dst, Rbp));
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
    loadMem(im, Rax, Rax, 0, width, uns);
}

std::string memAt(int base, int disp, int index, int scale) {
    std::string s = "[" + r64(base);
    if (index >= 0) s += "+" + r64(index) + (scale > 1 ? "*" + std::to_string(scale) : "");
    if (disp != 0) s += (disp < 0 ? "-" : "+") + std::to_string(disp < 0 ? -static_cast<long long>(disp) : disp);
    return s + "]";
}

static int rexX(int index) { return index >= 0 && (index & 8) ? 2 : 0; }

void memOperand(Image& im, int reg, int base, int disp, int index, int scale) {
    // mod 00 with rm 101 is rip-relative and rm 100 needs a SIB byte (Intel SDM vol. 2, tables 2-2 and 2-3): rbp and r13
    // take a displacement, rsp and r12 the SIB byte 24 (no index, the base itself). With an index, rm is 100 and the
    // SIB byte holds scale (00 1, 01 2, 10 4, 11 8), index and base (table 2-3; index 100 would mean none, so rsp is
    // never an index).
    int mod = disp == 0 && (base & 7) != Rbp ? 0 : (disp >= -128 && disp <= 127 ? 1 : 2);
    if (index >= 0) {
        const int ss = scale == 8 ? 3 : scale == 4 ? 2 : scale == 2 ? 1 : 0;
        u8(im, modrm(mod, reg, Rsp));
        u8(im, (ss << 6) | ((index & 7) << 3) | (base & 7));
    } else {
        u8(im, modrm(mod, reg, base));
        if ((base & 7) == Rsp) u8(im, 0x24);
    }
    if (mod == 1) u8(im, static_cast<unsigned>(disp) & 0xffu);
    else if (mod == 2) i32(im, disp);
}

void loadMem(Image& im, int dst, int base, int disp, int width, bool uns, int index, int scale) {
    note(im, [&] {
        const std::string m = memAt(base, disp, index, scale);
        if (width == 8 || width == 0) return "mov " + r64(dst) + ", " + m;
        if (width == 4) return (uns ? "mov " + r32(dst) : "movsxd " + r64(dst)) + ", dword " + m;
        return std::string(uns ? "movzx " : "movsx ") + r64(dst) + ", " + sizeName(width) + " " + m;
    });
    if (width == 4 && uns) {
        if ((dst & 8) || (base & 8) || rexX(index)) u8(im, 0x40 | ((dst & 8) ? 4 : 0) | rexX(index) | ((base & 8) ? 1 : 0));
        u8(im, 0x8B);
    } else {
        u8(im, 0x48 | ((dst & 8) ? 4 : 0) | rexX(index) | ((base & 8) ? 1 : 0));
        if (width == 8 || width == 0) {
            u8(im, 0x8B);
        } else if (width == 4) {
            u8(im, 0x63);
        } else {
            u8(im, 0x0F);
            u8(im, uns ? (width == 1 ? 0xB6 : 0xB7) : (width == 1 ? 0xBE : 0xBF));
        }
    }
    memOperand(im, dst, base, disp, index, scale);
}

void storeMem(Image& im, int base, int disp, int src, int width, int index, int scale) {
    note(im, [&] {
        std::string v = width == 1 ? r8(src) : width == 2 ? r16(src) : width == 4 ? r32(src) : r64(src);
        return "mov " + (width == 8 || width == 0 ? std::string() : sizeName(width) + " ") + memAt(base, disp, index, scale) +
               ", " + v;
    });
    if (width == 2) u8(im, 0x66);
    int rex = 0x40 | ((width == 8 || width == 0) ? 8 : 0) | ((src & 8) ? 4 : 0) | rexX(index) | ((base & 8) ? 1 : 0);
    // a byte of sil or dil (rather than dh, bh) needs a REX prefix even when it has no other bits
    if (rex != 0x40 || (width == 1 && src >= 4)) u8(im, rex);
    u8(im, width == 1 ? 0x88 : 0x89);
    memOperand(im, src, base, disp, index, scale);
}

void storeMemImm(Image& im, int base, int disp, std::int32_t imm, int width, int index, int scale) {
    note(im, [&] {
        return "mov " + sizeName(width == 0 ? 8 : width) + " " + memAt(base, disp, index, scale) + ", " + std::to_string(imm);
    });
    if (width == 2) u8(im, 0x66);
    int rex = 0x40 | ((width == 8 || width == 0) ? 8 : 0) | rexX(index) | ((base & 8) ? 1 : 0);
    if (rex != 0x40) u8(im, rex);
    u8(im, width == 1 ? 0xC6 : 0xC7);
    memOperand(im, 0, base, disp, index, scale);
    if (width == 1) u8(im, static_cast<unsigned>(imm) & 0xffu);
    else if (width == 2) {
        u8(im, static_cast<unsigned>(imm) & 0xffu);
        u8(im, (static_cast<unsigned>(imm) >> 8) & 0xffu);
    } else {
        i32(im, imm);
    }
}

void aluFrame(Image& im, int opcode, int reg, int disp) {
    note(im, [&] {
        const char* n = opcode == 0x03 ? "add" : opcode == 0x2B ? "sub" : opcode == 0x23 ? "and" : opcode == 0x0B ? "or"
                        : opcode == 0x33 ? "xor" : opcode == 0x3B ? "cmp" : "imul";
        return std::string(n) + " " + r64(reg) + ", " + rbpAt(disp);
    });
    rexW(im, reg, Rbp);
    if (opcode == 0xAF) u8(im, 0x0F);
    u8(im, opcode);
    u8(im, modrm(2, reg, Rbp));
    i32(im, disp);
}

void shiftImm(Image& im, int dst, int ext, int count) {
    note(im, [&] { return extName(0xD3, ext) + " " + r64(dst) + ", " + std::to_string(count); });
    rexW(im, ext, dst);
    u8(im, 0xC1);
    u8(im, modrm(3, ext, dst));
    u8(im, static_cast<unsigned>(count) & 63u);
}

void imulImm(Image& im, int dst, int src, std::int32_t imm) {
    note(im, [&] { return "imul " + r64(dst) + ", " + r64(src) + ", " + std::to_string(imm); });
    rexW(im, dst, src);
    u8(im, 0x69);
    u8(im, modrm(3, dst, src));
    i32(im, imm);
}

void jccRel(Image& im, int cc, const std::string& target) {
    note(im, [&] { return "j" + ccName(cc) + " " + target; });
    u8(im, 0x0F);
    u8(im, 0x80 | (cc & 15));
    rel32(im, target, FixKind::Rel32);
}

void leaRbp(Image& im, int dst, std::int32_t disp) {
    note(im, [&] { return "lea " + r64(dst) + ", " + rbpAt(disp); });
    rexW(im, dst, Rbp);
    u8(im, 0x8D);
    u8(im, modrm(2, dst, Rbp));
    i32(im, disp);
}

void cmovReg(Image& im, int cc, int dst, int src) {
    note(im, [&] { return "cmov" + ccName(0x90 | (cc & 15)) + " " + r64(dst) + ", " + r64(src); });
    rexW(im, dst, src);
    u8(im, 0x0F);
    u8(im, 0x40 | (cc & 15));
    u8(im, modrm(3, dst, src));
}

void leaMem(Image& im, int dst, int base, int disp, int index, int scale) {
    note(im, [&] { return "lea " + r64(dst) + ", " + memAt(base, disp, index, scale); });
    u8(im, 0x48 | ((dst & 8) ? 4 : 0) | rexX(index) | ((base & 8) ? 1 : 0));
    u8(im, 0x8D);
    memOperand(im, dst, base, disp, index, scale);
}

void setccReg(Image& im, int cc, int reg) {
    // MOV r32, 0 first (it leaves the flags alone): SETcc writes only the low byte, which would otherwise wait for the
    // register's previous value, a chain from one turn of a loop to the next (Intel's optimization manual, partial
    // register writes). The MOV writes the whole register, so SETcc needs no MOVZX after it.
    note(im, [&] { return "mov " + r32(reg) + ", 0; set" + ccName(cc) + " " + r8(reg); });
    if (reg & 8) u8(im, 0x41);
    u8(im, 0xB8 | (reg & 7));
    for (int k = 0; k < 4; ++k) u8(im, 0);
    if (reg >= 4) u8(im, 0x40 | ((reg & 8) ? 1 : 0));
    u8(im, 0x0F);
    u8(im, 0x90 | (cc & 15));
    u8(im, modrm(3, 0, reg));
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
    storeMem(im, Rax, 0, Rcx, width);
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
void sseHead(Image& im, int prefix, int opcode, int reg, int rm, bool w, int index = -1) {
    if (prefix) u8(im, prefix);
    int rex = 0x40 | (w ? 8 : 0) | ((reg & 8) ? 4 : 0) | rexX(index) | ((rm & 8) ? 1 : 0);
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

void sseMem(Image& im, const char* name, int prefix, int opcode, int reg, int base, int disp, int index, int scale) {
    note(im, [&] { return std::string(name) + " " + xmmName(reg) + ", " + memAt(base, disp, index, scale); });
    sseHead(im, prefix, opcode, reg, base, false, index);
    memOperand(im, reg & 7, base, disp, index, scale);
}

void sseRip(Image& im, const char* name, int prefix, int opcode, int reg, const std::string& label) {
    note(im, [&] { return std::string(name) + " " + xmmName(reg) + ", [rip+" + label + "]"; });
    sseHead(im, prefix, opcode, reg, Rbp, false);
    u8(im, modrm(0, reg & 7, Rbp));
    rel32(im, label, FixKind::Rel32);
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

void xmmBase(Image& im, int xmm, int base, int disp, int width, bool store, int index, int scale) {
    note(im, [&] {
        std::string m = memAt(base, disp, index, scale);
        return std::string(width <= 4 ? "movss " : "movsd ") + (store ? m + ", " + xmmName(xmm) : xmmName(xmm) + ", " + m);
    });
    sseHead(im, width <= 4 ? 0xF3 : 0xF2, store ? 0x11 : 0x10, xmm, base, false, index);
    memOperand(im, xmm & 7, base, disp, index, scale);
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
