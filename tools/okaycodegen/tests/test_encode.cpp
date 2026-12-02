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
    enc("mov r10, 1", [](Image& im) { movImm(im, R10, 1); }, {0x49, 0xBA, 1, 0, 0, 0, 0, 0, 0, 0});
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
                   {0x55, 0x48, 0x89, 0xE5, 0x48, 0xB8, 42, 0, 0, 0, 0, 0, 0, 0, 0xE9, 0, 0, 0, 0, 0x48, 0x89, 0xEC,
                    0x5D, 0xC3});
        check("select ret 42 labels", resolved && im.labels.count("answer") && im.labels["answer"] == 0 &&
                                          im.labels.count("answer_entry") && im.pubs.size() == 1 &&
                                          im.pubs[0].func && im.pubs[0].size == 24);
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
        check("listing mov rax, 42", has("  000004  48 B8 2A 00 00 00 00 00 00 00") && has("mov rax, 42\n"), text);
        check("listing jmp", has("E9 00 00 00 00") && has("jmp answer_epilogue\n"), text);
        check("listing ret", has("  000017  C3 ") && has(" ret\n"), text);
        check("listing data", has(".data\nslot:\n  000000  .quad answer\n"), text);
        Image im;
        selectFunction(im, f);
        check("no notes without a listing", im.notes.empty());
    }
    return okaycodegen_test::finish("encode");
}
