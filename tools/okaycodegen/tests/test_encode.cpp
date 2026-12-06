// The x86-64 encoder against encodings worked out by hand from the Intel SDM vol. 2 (REX = 0100WRXB,
// ModRM = mod(2) reg(3) rm(3); each expected byte is explained beside it), and one function through
// instruction selection.
#include "check.hpp"

#include "obj/elf.hpp"
#include "x64/encode.hpp"
#include "x64/listing.hpp"
#include "x64/select.hpp"

#include <functional>

using namespace okaycodegen;
using namespace okaycodegen::x64;
using okaycodegen_test::check;
using okaycodegen_test::checkBytes;

static void enc(const char* name, const std::function<void(Image&)>& emit, std::vector<unsigned char> want) {
    Image im;
    emit(im);
    checkBytes(name, im.bytes, want);
}

int main() {
    // MOV r/m64, r64 is REX.W 89 /r.
    enc("mov rax, rcx", [](Image& im) { movReg(im, Rax, Rcx); }, {0x48, 0x89, 0xC8});  // ModRM 11 001 000
    enc("mov r8, rax", [](Image& im) { movReg(im, R8, Rax); }, {0x49, 0x89, 0xC0});    // REX.B for r8 in rm
    enc("mov rax, r12", [](Image& im) { movReg(im, Rax, R12); }, {0x4C, 0x89, 0xE0});  // REX.R; reg 100
    enc("mov rbp, rsp", [](Image& im) { movReg(im, Rbp, Rsp); }, {0x48, 0x89, 0xE5});  // 11 100 101
    // MOV r64, imm64 is REX.W B8+rd io.
    enc("mov rax, imm64", [](Image& im) { movImm(im, Rax, 0x1122334455667788LL); },
        {0x48, 0xB8, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11});
    // Shorter forms for 32-bit constants: B8+rd id zero-extends (REX.B 41 for r8-r15), REX.W C7 /0 id sign-extends.
    enc("mov r10, 1", [](Image& im) { movImm(im, R10, 1); }, {0x41, 0xBA, 1, 0, 0, 0});
    enc("mov rax, 0xFFFFFFFF", [](Image& im) { movImm(im, Rax, 0xFFFFFFFFLL); }, {0xB8, 0xFF, 0xFF, 0xFF, 0xFF});
    enc("mov rcx, -2", [](Image& im) { movImm(im, Rcx, -2); }, {0x48, 0xC7, 0xC1, 0xFE, 0xFF, 0xFF, 0xFF});
    enc("mov rax, 2^32", [](Image& im) { movImm(im, Rax, 0x100000000LL); }, {0x48, 0xB8, 0, 0, 0, 0, 1, 0, 0, 0});
    // Memory through a base register (ModRM and SIB, Intel SDM vol. 2 tables 2-2, 2-3): r12 needs SIB 24, r13 a disp8.
    enc("mov rax, [r12]", [](Image& im) { loadMem(im, Rax, R12, 0, 8, false); }, {0x49, 0x8B, 0x04, 0x24});
    enc("movsxd rbx, dword [r13]", [](Image& im) { loadMem(im, Rbx, R13, 0, 4, false); }, {0x49, 0x63, 0x5D, 0x00});
    // A jump table (x64/select.cpp, Switch): movsxd with a scaled index (REX.X for r13, SIB 10 101 001), lea of the
    // next instruction plus a displacement filled in later (mod 00 rm 101), and JMP r64 (FF /4; REX.B for r11).
    enc("movsxd rdx, dword [rcx+r13*4]", [](Image& im) { loadMem(im, Rdx, Rcx, 0, 4, false, R13, 4); },
        {0x4A, 0x63, 0x14, 0xA9});
    enc("lea rcx, [rip+0]", [](Image& im) { leaRipHere(im, Rcx); }, {0x48, 0x8D, 0x0D, 0, 0, 0, 0});
    enc("jmp rcx", [](Image& im) { jmpReg(im, Rcx); }, {0xFF, 0xE1});
    enc("jmp r11", [](Image& im) { jmpReg(im, R11); }, {0x41, 0xFF, 0xE3});
    enc("mov r8d, dword [rsi]", [](Image& im) { loadMem(im, R8, Rsi, 0, 4, true); }, {0x44, 0x8B, 0x06});
    enc("mov byte [rbx], sil", [](Image& im) { storeMem(im, Rbx, 0, Rsi, 1); }, {0x40, 0x88, 0x33});
    enc("mov dword [rdi], 7", [](Image& im) { storeMemImm(im, Rdi, 0, 7, 4); }, {0xC7, 0x07, 7, 0, 0, 0});
    enc("mov qword [rbp-16], -1", [](Image& im) { storeMemImm(im, Rbp, -16, -1, 8); },
        {0x48, 0xC7, 0x45, 0xF0, 0xFF, 0xFF, 0xFF, 0xFF});
    enc("add rbx, [rbp-8]", [](Image& im) { aluFrame(im, 0x03, Rbx, -8); }, {0x48, 0x03, 0x9D, 0xF8, 0xFF, 0xFF, 0xFF});
    enc("shl r12, 3", [](Image& im) { shiftImm(im, R12, 4, 3); }, {0x49, 0xC1, 0xE4, 3});
    enc("imul r14, r14, 1000", [](Image& im) { imulImm(im, R14, R14, 1000); }, {0x4D, 0x69, 0xF6, 0xE8, 0x03, 0, 0});
    enc("mov edi, 0; setl dil", [](Image& im) { setccReg(im, 0xC, Rdi); }, {0xBF, 0, 0, 0, 0, 0x40, 0x0F, 0x9C, 0xC7});
    enc("mov r14d, 0; setl r14b", [](Image& im) { setccReg(im, 0xC, R14); },
        {0x41, 0xBE, 0, 0, 0, 0, 0x41, 0x0F, 0x9C, 0xC6});
    enc("mov eax, 0; sete al", [](Image& im) { setccReg(im, 0x4, Rax); }, {0xB8, 0, 0, 0, 0, 0x0F, 0x94, 0xC0});
    enc("movsxd r9, r9d", [](Image& im) { sextReg(im, R9, 4, false); }, {0x4D, 0x63, 0xC9});
    // SSE with xmm8-xmm15: REX after the mandatory prefix.
    enc("addss xmm9, xmm10", [](Image& im) { sse(im, "addss", 0xF3, 0x58, 9, 10); }, {0xF3, 0x45, 0x0F, 0x58, 0xCA});
    enc("mulsd xmm8, [rbp-24]", [](Image& im) { sseFrame(im, "mulsd", 0xF2, 0x59, 8, -24); },
        {0xF2, 0x44, 0x0F, 0x59, 0x85, 0xE8, 0xFF, 0xFF, 0xFF});
    enc("movaps xmm0, xmm15", [](Image& im) { movaps(im, 0, 15); }, {0x41, 0x0F, 0x28, 0xC7});
    enc("movq r13, xmm11", [](Image& im) { movqXmmGp(im, 11, R13, false); }, {0x66, 0x4D, 0x0F, 0x7E, 0xDD});
    enc("movups [rbp-32], xmm6", [](Image& im) { movupsFrame(im, 6, -32, true); }, {0x0F, 0x11, 0xB5, 0xE0, 0xFF, 0xFF, 0xFF});
    enc("movss xmm12, [rbx+4]", [](Image& im) { xmmBase(im, 12, Rbx, 4, 4, false); }, {0xF3, 0x44, 0x0F, 0x10, 0x63, 0x04});
    // base + index * scale + disp (SIB byte ss index base after ModRM rm 100; REX.X for an index r8-r15).
    enc("mov rax, [rbx+rsi*8]", [](Image& im) { loadMem(im, Rax, Rbx, 0, 8, false, Rsi, 8); },
        {0x48, 0x8B, 0x04, 0xF3});  // ModRM 00 000 100, SIB 11 110 011
    enc("mov r9, [r13+r10*4+16]", [](Image& im) { loadMem(im, R9, R13, 16, 8, false, R10, 4); },
        {0x4F, 0x8B, 0x4C, 0x95, 0x10});  // REX.WRXB; ModRM 01 001 100; SIB 10 010 101; disp8
    enc("mov eax, dword [rbx+r9*4]", [](Image& im) { loadMem(im, Rax, Rbx, 0, 4, true, R9, 4); },
        {0x42, 0x8B, 0x04, 0x8B});  // REX.X; SIB 10 001 011
    enc("movsd xmm9, [rax+r11*8]", [](Image& im) { xmmBase(im, 9, Rax, 0, 8, false, R11, 8); },
        {0xF2, 0x46, 0x0F, 0x10, 0x0C, 0xD8});  // REX.RX; ModRM 00 001 100; SIB 11 011 000
    enc("mov dword [r12+rcx*2], 7", [](Image& im) { storeMemImm(im, R12, 0, 7, 4, Rcx, 2); },
        {0x41, 0xC7, 0x04, 0x4C, 7, 0, 0, 0});  // REX.B; SIB 01 001 100
    enc("mov byte [rdi+r8-8], cl", [](Image& im) { storeMem(im, Rdi, -8, Rcx, 1, R8, 1); },
        {0x42, 0x88, 0x4C, 0x07, 0xF8});  // REX.X; ModRM 01 001 100; SIB 00 000 111; disp8 -8
    enc("mov [rbp+rax*8+0], rdx", [](Image& im) { storeMem(im, Rbp, 0, Rdx, 8, Rax, 8); },
        {0x48, 0x89, 0x54, 0xC5, 0x00});  // base rbp needs mod 01 and a zero disp8; SIB 11 000 101
    // SUB r/m64, imm32 is REX.W 81 /5 id.
    enc("sub rsp, 16", [](Image& im) { aluImm(im, Rsp, 16, 5); }, {0x48, 0x81, 0xEC, 0x10, 0, 0, 0});  // 11 101 100
    // PUSH r64 is 50+rd, POP r64 58+rd; REX.B (41) for r8-r15.
    enc("push rbp", [](Image& im) { pushReg(im, Rbp); }, {0x55});
    enc("push r12", [](Image& im) { pushReg(im, R12); }, {0x41, 0x54});
    enc("pop r15", [](Image& im) { popReg(im, R15); }, {0x41, 0x5F});
    // IMUL r64, r/m64 is REX.W 0F AF /r.
    enc("imul rax, rcx", [](Image& im) { imulReg(im, Rax, Rcx); }, {0x48, 0x0F, 0xAF, 0xC1});  // 11 000 001
    // SHL r/m64, CL is REX.W D3 /4; SAR is /7.
    enc("shl rax, cl", [](Image& im) { shiftCl(im, Rax, 4); }, {0x48, 0xD3, 0xE0});
    enc("sar rax, cl", [](Image& im) { shiftCl(im, Rax, 7); }, {0x48, 0xD3, 0xF8});
    // IDIV r/m64 is REX.W F7 /7.
    enc("idiv rcx", [](Image& im) { unaryF7(im, Rcx, 7); }, {0x48, 0xF7, 0xF9});
    // SETE r/m8 is 0F 94; MOVZX r64, r/m8 is REX.W 0F B6 /r.
    enc("sete al", [](Image& im) { setcc(im, 0x94); }, {0x0F, 0x94, 0xC0});
    enc("movzx rax, al", [](Image& im) { movzxAl(im); }, {0x48, 0x0F, 0xB6, 0xC0});
    // MOVSXD r64, r/m32 is REX.W 63 /r.
    enc("movsxd rax, eax", [](Image& im) { sext(im, 4, false); }, {0x48, 0x63, 0xC0});
    // [rbp + disp32]: mod 10, rm 101; the displacement little-endian.
    enc("mov [rbp-8], rax", [](Image& im) { movDisp(im, -8, Rax, true); },
        {0x48, 0x89, 0x85, 0xF8, 0xFF, 0xFF, 0xFF});
    enc("mov r12, [rbp-16]", [](Image& im) { movDisp(im, -16, R12, false); },
        {0x4C, 0x8B, 0xA5, 0xF0, 0xFF, 0xFF, 0xFF});  // REX.W+R, 8B, 10 100 101
    // Loads and stores through [rax] (mod 00, rm 000).
    enc("movsxd rax, [rax]", [](Image& im) { loadMemRax(im, 4, false); }, {0x48, 0x63, 0x00});
    enc("movzx rax, byte [rax]", [](Image& im) { loadMemRax(im, 1, true); }, {0x48, 0x0F, 0xB6, 0x00});
    enc("mov eax, [rax]", [](Image& im) { loadMemRax(im, 4, true); }, {0x8B, 0x00});
    enc("mov [rax], cx", [](Image& im) { storeMemRcx(im, 2); }, {0x66, 0x89, 0x08});  // 66: 16-bit operand
    enc("mov [rax], cl", [](Image& im) { storeMemRcx(im, 1); }, {0x88, 0x08});
    // SSE: MOVSD xmm, m64 is F2 0F 10 /r; MOVSS m32, xmm is F3 0F 11 /r; ADDSD is F2 0F 58 /r;
    // MOVQ xmm, r/m64 is 66 REX.W 0F 6E /r.
    enc("movsd xmm1, [rbp-24]", [](Image& im) { xmmMem(im, 1, -24, 8, false); },
        {0xF2, 0x0F, 0x10, 0x8D, 0xE8, 0xFF, 0xFF, 0xFF});  // 10 001 101
    enc("movss [rbp-8], xmm0", [](Image& im) { xmmMem(im, 0, -8, 4, true); },
        {0xF3, 0x0F, 0x11, 0x85, 0xF8, 0xFF, 0xFF, 0xFF});
    enc("addsd xmm0, xmm1", [](Image& im) { fpBin(im, 8, 0x58); }, {0xF2, 0x0F, 0x58, 0xC1});
    enc("movq xmm0, rax", [](Image& im) { movqXmmRax(im, 0, true); }, {0x66, 0x48, 0x0F, 0x6E, 0xC0});

    // JMP rel32 (E9 cd), CALL rel32 (E8 cd) and LEA rax, [rip + disp32] (REX.W 8D, ModRM 00 000 101)
    // leave four zero bytes and a fix for the label.
    {
        Image im;
        jmpRel(im, "a");
        callRel(im, "f");
        leaRaxRip(im, "g");
        checkBytes("jmp, call, lea rip", im.bytes,
                   {0xE9, 0, 0, 0, 0, 0xE8, 0, 0, 0, 0, 0x48, 0x8D, 0x05, 0, 0, 0, 0});
        bool fixes = im.fixes.size() == 3 && im.fixes[0].kind == FixKind::Rel32 && im.fixes[0].at == 1 &&
                     im.fixes[1].kind == FixKind::Plt32 && im.fixes[1].at == 6 && im.fixes[1].target == "f" &&
                     im.fixes[2].kind == FixKind::Pc32 && im.fixes[2].at == 13;
        check("jmp, call, lea rip fixes", fixes);
        // A jump to a label 3 bytes past the end of its operand: rel32 = 3.
        Image j;
        jmpRel(j, "here");
        u8(j, 0x90);
        u8(j, 0x90);
        u8(j, 0x90);
        j.labels["here"] = j.bytes.size();
        check("resolve a local jump", resolveLocal(j) && j.bytes[1] == 3 && j.bytes[2] == 0);
    }

    // One whole function, "ret 42": push rbp; mov rbp, rsp; mov rax, 42; jmp epilogue (rel32 0, the
    // epilogue follows); mov rsp, rbp; pop rbp; ret.
    {
        Function f;
        f.name = "answer";
        Block b;
        b.name = "entry";
        Inst ret;
        ret.op = Inst::Op::Ret;
        ret.a = Operand::number(42);
        b.code.push_back(ret);
        f.blocks.push_back(b);
        Image im;
        selectFunction(im, f);
        bool resolved = resolveLocal(im);
        checkBytes("select ret 42", im.bytes,
                   {0x55, 0x48, 0x89, 0xE5, 0xB8, 42, 0, 0, 0, 0x48, 0x89, 0xEC, 0x5D, 0xC3});  // the last Ret falls into the epilogue
        check("select ret 42 labels", resolved && im.labels.count("answer") && im.labels["answer"] == 0 &&
                                          im.labels.count("answer_entry") && im.pubs.size() == 1 &&
                                          im.pubs[0].func && im.pubs[0].size == 14);
    }
    // The listing names what the encoder wrote: each instruction with its offset and bytes.
    {
        Module m;
        Function f;
        f.name = "answer";
        Block b;
        b.name = "entry";
        Inst ret;
        ret.op = Inst::Op::Ret;
        ret.a = Operand::number(42);
        b.code.push_back(ret);
        f.blocks.push_back(b);
        m.funcs.push_back(f);
        Global g;
        g.name = "slot";
        g.size = 8;
        g.reloc = "answer";
        m.globals.push_back(g);
        std::string text = x64::listing(m);
        auto has = [&](const std::string& line) { return text.find(line) != std::string::npos; };
        check("listing labels", has("\nanswer:\n") && has("\nanswer_entry:\n") && has("\nanswer_epilogue:\n"), text);
        check("listing push rbp", has("  000000  55 ") && has("push rbp\n"), text);
        check("listing mov rax, 42", has("  000004  B8 2A 00 00 00") && has("mov rax, 42\n"), text);
        check("listing: no jump from the last block to the epilogue", !has("jmp answer_epilogue\n"), text);
        check("listing ret", has("  00000d  C3 ") && has(" ret\n"), text);
        check("listing data", has(".data\nslot:\n  000000  .quad answer\n"), text);
        Image im;
        selectFunction(im, f);
        check("no notes without a listing", im.notes.empty());
    }
    // Address folding of an index "i + c" (x64/select.cpp foldAddresses): load p[i + 3] reads [p + i + 3], and the two
    // adds go; when i changes between "i + 3" and the load, the address keeps the add's value.
    {
        auto build = [](bool changeI) {
            Module m;
            Function f;
            f.name = "at";
            f.params = 2;  // v0 = p, v1 = i
            Block b;
            b.name = "entry";
            auto op = [&](Inst::Op o, int dst, Operand a, Operand bb) {
                Inst in;
                in.op = o;
                in.dst = dst;
                in.a = a;
                in.b = bb;
                b.code.push_back(in);
            };
            op(Inst::Op::Add, 2, Operand::vreg(1), Operand::number(3));
            if (changeI) op(Inst::Op::Add, 1, Operand::vreg(1), Operand::number(1));
            op(Inst::Op::Add, 3, Operand::vreg(0), Operand::vreg(2));
            Inst ld;
            ld.op = Inst::Op::Load;
            ld.dst = 4;
            ld.a = Operand::vreg(3);
            ld.extra = 1;
            ld.uns = true;
            b.code.push_back(ld);
            op(Inst::Op::Add, 5, Operand::vreg(4), Operand::vreg(1));
            Inst ret;
            ret.op = Inst::Op::Ret;
            ret.a = Operand::vreg(5);
            b.code.push_back(ret);
            f.blocks.push_back(b);
            m.funcs.push_back(f);
            return x64::listing(m);
        };
        const std::string folded = build(false), kept = build(true);
        // The listing line of the byte load (movzx); the add "i + 3", when kept, may be written as "lea r, [i+3]".
        auto loadLine = [](const std::string& s) {
            const std::size_t at = s.find("movzx");
            if (at == std::string::npos) return std::string();
            const std::size_t end = s.find('\n', at);
            return s.substr(at, end == std::string::npos ? std::string::npos : end - at);
        };
        const std::string foldedLoad = loadLine(folded), keptLoad = loadLine(kept);
        check("fold p[i + 3]: one load with the 3 as displacement",
              foldedLoad.find("+3]") != std::string::npos && folded.find(", 3\n") == std::string::npos &&
                  folded.find("lea") == std::string::npos,
              folded);
        check("fold p[i + 3]: not when i changes before the load",
              !keptLoad.empty() && keptLoad.find("+3]") == std::string::npos &&
                  (kept.find(", 3\n") != std::string::npos || kept.find("lea") != std::string::npos),
              kept);
    }
    return okaycodegen_test::finish("encode");
}
