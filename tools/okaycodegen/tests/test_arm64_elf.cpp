// The AArch64 ELF files against the ELF gABI and "ELF for the Arm 64-bit Architecture (AArch64)":
// the file header (EM_AARCH64 = 183), the one PT_LOAD segment, the entry point, the start code, and
// that every call and address in an executable was resolved to the right place; and in an object
// file the relocation types and symbols a linker needs (R_AARCH64_CALL26 283, ADR_PREL_PG_HI21 275,
// ADD_ABS_LO12_NC 277, LDST*_ABS_LO12_NC 286 and 285, ABS64 257).
#include "check.hpp"

#include "arm64/linux_elf.hpp"
#include "arm64/select.hpp"

#include <map>

using namespace okaycodegen;
using okaycodegen_test::check;

namespace {

std::uint64_t rd(const std::vector<unsigned char>& b, std::size_t at, int n) {
    return okaycodegen_test::readLe(b, at, n);
}

std::string cstr(const std::vector<unsigned char>& b, std::size_t at) {
    std::string s;
    while (at < b.size() && b[at]) s.push_back(static_cast<char>(b[at++]));
    return s;
}

Inst inst(Inst::Op op) {
    Inst i;
    i.op = op;
    return i;
}

// helper(): returns 7. main(): calls helper, adds the global counter (data, 5), stores the sum
// back, loads a byte of the read-only string through its address, and returns the sum.
Module sample() {
    Module m;
    Function helper;
    helper.name = "helper";
    Block hb;
    hb.name = "entry";
    Inst r = inst(Inst::Op::Ret);
    r.a = Operand::number(7);
    hb.code.push_back(r);
    helper.blocks.push_back(hb);
    m.funcs.push_back(helper);

    Function mainFn;
    mainFn.name = "main";
    Block mb;
    mb.name = "entry";
    Inst call = inst(Inst::Op::Call);
    call.func = "helper";
    call.dst = 0;
    mb.code.push_back(call);
    Inst gl = inst(Inst::Op::GLoad);
    gl.func = "counter";
    gl.dst = 1;
    gl.extra = 8;
    mb.code.push_back(gl);
    Inst add = inst(Inst::Op::Add);
    add.dst = 2;
    add.a = Operand::vreg(0);
    add.b = Operand::vreg(1);
    mb.code.push_back(add);
    Inst gs = inst(Inst::Op::GStore);
    gs.func = "counter";
    gs.a = Operand::vreg(2);
    gs.extra = 4;
    mb.code.push_back(gs);
    Inst lea = inst(Inst::Op::LeaSym);
    lea.func = "text";
    lea.dst = 3;
    mb.code.push_back(lea);
    Inst ld = inst(Inst::Op::Load);
    ld.a = Operand::vreg(3);
    ld.dst = 4;
    ld.extra = 1;
    ld.uns = true;
    mb.code.push_back(ld);
    Inst r2 = inst(Inst::Op::Ret);
    r2.a = Operand::vreg(2);
    mb.code.push_back(r2);
    mainFn.blocks.push_back(mb);
    m.funcs.push_back(mainFn);

    Global counter;
    counter.name = "counter";
    counter.size = 8;
    counter.bytes = {5, 0, 0, 0, 0, 0, 0, 0};
    m.globals.push_back(counter);
    Global text;
    text.name = "text";
    text.size = 6;
    text.rodata = true;
    text.bytes = {'h', 'e', 'l', 'l', 'o', 0};
    m.globals.push_back(text);
    Global ptr;
    ptr.name = "ptr";
    ptr.size = 8;
    ptr.reloc = "text";  // an 8-byte address inside .data
    m.globals.push_back(ptr);
    return m;
}

}  // namespace

int main() {
    Module m = sample();
    std::string err;
    std::vector<unsigned char> exe = arm64::elfExecutable(m, err);
    check("executable built", !exe.empty() && err.empty(), err);

    // The executable's layout, rebuilt the way elfExecutable does it: the functions, the start code,
    // padding to 8 bytes, then the data. Function offsets come from the instruction selection itself.
    Image ref;
    for (const Function& f : m.funcs) arm64::selectFunction(ref, f);
    std::size_t helperOff = ref.labels["helper"], mainOff = ref.labels["main"];
    check("helper is first, main follows", helperOff == 0 && mainOff > 0 && mainOff % 4 == 0);
    const std::uint64_t kBase = 0x400000, kLoad = executablePayloadAddress();  // after room for 8 program headers

    // File header: 0x7F "ELF", ELFCLASS64 (2), little-endian (1), version 1; ET_EXEC (2); EM_AARCH64 (183).
    if (exe.size() < 120) return okaycodegen_test::finish("arm64 elf");
    check("ELF magic", exe.size() > 120 && exe[0] == 0x7F && exe[1] == 'E' && exe[2] == 'L' && exe[3] == 'F');
    check("64-bit little-endian, version 1", exe[4] == 2 && exe[5] == 1 && exe[6] == 1);
    check("ET_EXEC", rd(exe, 16, 2) == 2);
    check("EM_AARCH64", rd(exe, 18, 2) == 183);
    check("e_version 1", rd(exe, 20, 4) == 1);
    check("program header table follows the header", rd(exe, 32, 8) == 64 && rd(exe, 54, 2) == 56 && rd(exe, 56, 2) == 1);
    // two sections over the loaded bytes, .text and .data (and .shstrtab), so strip keeps them
    check("sections .text and .data", rd(exe, 40, 8) >= rd(exe, 96, 8) && rd(exe, 60, 2) == 4);

    // Program header: PT_LOAD (1), flags R+W+X (7), offset 0, at 0x400000, the whole file, 64 KiB aligned
    // (the largest page size of AArch64 Linux), and vaddr congruent to offset modulo the alignment.
    check("one PT_LOAD", rd(exe, 64, 4) == 1);
    check("flags rwx", rd(exe, 68, 4) == 7);
    check("offset 0, vaddr 0x400000", rd(exe, 72, 8) == 0 && rd(exe, 80, 8) == kBase && rd(exe, 88, 8) == kBase);
    check("file and memory size are the loaded bytes", rd(exe, 96, 8) <= exe.size() && rd(exe, 104, 8) == rd(exe, 96, 8));
    std::uint64_t align = rd(exe, 112, 8);
    check("aligned to 64 KiB, congruent", align == 0x10000 && (rd(exe, 80, 8) % align) == (rd(exe, 72, 8) % align));

    // Entry: after the functions, 4-byte aligned, inside the segment; it starts with mov x29, xzr
    // (ORR x29, xzr, xzr: sf=1 opc=01 01010 shift=00 N=0 Rm=11111 imm6=0 Rn=11111 Rd=11101 = 0xAA1F03FD).
    std::uint64_t entry = rd(exe, 24, 8);
    check("entry is inside the segment, aligned", entry >= kLoad && entry < kBase + exe.size() && entry % 4 == 0);
    check("entry follows the functions", entry == kLoad + ref.bytes.size());
    auto wordAt = [&](std::uint64_t addr) { return static_cast<std::uint32_t>(rd(exe, static_cast<std::size_t>(addr - kBase), 4)); };
    check("start code begins with mov x29, xzr", wordAt(entry) == 0xAA1F03FDu);
    // ldr x19, [sp] = F94003F3 (size 11, opc 01, imm12 0, Rn 31, Rt 19).
    check("start code loads argc", wordAt(entry + 4) == 0xF94003F3u);

    // Start code ends with: mov x0, x19; mov x1, x20; mov x2, x21; bl main; mov x19, x0; mov x0, x19;
    // movz x8, #94 (exit_group); svc #0. BL: 1 00101 imm26 (words from the instruction).
    std::uint64_t blAt = entry + 4 * 8;
    std::uint32_t bl = wordAt(blAt);
    check("bl main in the start code", (bl >> 26) == 0x25);
    auto bt = [&](std::uint64_t at) {
        std::uint32_t w = wordAt(at);
        std::int64_t imm = static_cast<std::int32_t>((w & 0x3FFFFFFu) << 6) >> 6;  // sign-extend 26 bits
        return at + static_cast<std::uint64_t>(imm * 4);
    };
    check("bl main reaches main", bt(blAt) == kLoad + mainOff, "target");
    check("exit_group system call 94 and svc", wordAt(blAt + 12) == 0xD2800BC8u && wordAt(blAt + 16) == 0xD4000001u);  // movz x8,#94 = 0xD2800BC8

    // main's call to helper: find the BL inside main and decode it.
    bool callFound = false;
    for (std::uint64_t a = kLoad + mainOff; a < entry; a += 4) {
        if ((wordAt(a) >> 26) == 0x25) {
            callFound = bt(a) == kLoad + helperOff;
            break;
        }
    }
    check("main calls helper, resolved", callFound);

    // The data accesses: adrp x16/x0, then add or ldr/str with the page offset. Rebuild the data
    // layout (functions, start code and padding, then data) to get the expected addresses.
    std::uint64_t counterAddr = 0, textAddr = 0;
    {
        // The data starts after the start code (13 words, then padding to 8); the read-only text comes
        // before the writable counter.
        std::size_t startEnd = (ref.bytes.size() + 4 * 13 + 7) & ~std::size_t{7};
        Image probe;
        probe.dataAlign = 8;
        probe.bytes.assign(startEnd, 0);
        layoutData(probe, m);
        counterAddr = kLoad + probe.labels["counter"];
        textAddr = kLoad + probe.labels["text"];
        check("data follows the start code", probe.labels["text"] == startEnd);
    }
    bool adrpOk = false, addOk = false, ldrOk = false, strOk = false;
    for (std::uint64_t a = kLoad + mainOff; a < entry; a += 4) {
        std::uint32_t w = wordAt(a);
        if ((w & 0x9F000000u) == 0x90000000u) {  // ADRP: op=1 immlo 10000 immhi Rd
            std::int64_t imm = (static_cast<std::int64_t>((w >> 5) & 0x7FFFF) << 2 | ((w >> 29) & 3));
            if (imm & (1 << 20)) imm -= (1 << 21);
            std::uint64_t page = (a & ~0xFFFULL) + static_cast<std::uint64_t>(imm << 12);
            std::uint32_t next = wordAt(a + 4);
            if ((next & 0xFFC00000u) == 0x91000000u) {  // ADD Xd, Xn, #imm12
                std::uint64_t target = page + ((next >> 10) & 0xFFF);
                if (target == textAddr) addOk = true;
                adrpOk = true;
            } else if ((next & 0xFFC00000u) == 0xF9400000u) {  // LDR X, [Xn, #imm12*8]
                if (page + ((next >> 10) & 0xFFF) * 8 == counterAddr) ldrOk = true;
            } else if ((next & 0xFFC00000u) == 0xB9000000u) {  // STR W, [Xn, #imm12*4]
                if (page + ((next >> 10) & 0xFFF) * 4 == counterAddr) strOk = true;
            }
        }
    }
    check("adrp + add reach the string", adrpOk && addOk);
    check("adrp + ldr reach the counter", ldrOk);
    check("adrp + str reach the counter", strOk);
    // The data bytes are in the file: counter = 5 and the string.
    check("counter bytes in place", rd(exe, static_cast<std::size_t>(counterAddr - kBase), 8) == 5);
    check("string bytes in place", cstr(exe, static_cast<std::size_t>(textAddr - kBase)) == "hello");
    // ptr holds the string's address (R_AARCH64_ABS64 resolved).
    {
        std::size_t startEnd = (ref.bytes.size() + 4 * 13 + 7) & ~std::size_t{7};
        Image probe;
        probe.dataAlign = 8;
        probe.bytes.assign(startEnd, 0);
        layoutData(probe, m);
        check("abs64 pointer resolved", rd(exe, static_cast<std::size_t>(kLoad - kBase + probe.labels["ptr"]), 8) == textAddr);
    }

    // The object file: ET_REL, EM_AARCH64, and the relocations of .text and .data.
    std::vector<unsigned char> obj = arm64::elfObject(m, err);
    check("object built", !obj.empty(), err);
    check("object: ET_REL, EM_AARCH64", rd(obj, 16, 2) == 1 && rd(obj, 18, 2) == 183);
    std::size_t shoff = static_cast<std::size_t>(rd(obj, 40, 8));
    unsigned shnum = static_cast<unsigned>(rd(obj, 60, 2)), shstr = static_cast<unsigned>(rd(obj, 62, 2));
    auto secField = [&](unsigned i, std::size_t field, int n) { return rd(obj, shoff + 64 * i + field, n); };
    std::size_t shstrOff = static_cast<std::size_t>(secField(shstr, 24, 8));
    std::map<std::string, unsigned> byName;
    for (unsigned i = 0; i < shnum; ++i) byName[cstr(obj, shstrOff + static_cast<std::size_t>(secField(i, 0, 4)))] = i;
    check("object has .text .rodata .data .rela.text .symtab", byName.count(".text") && byName.count(".rodata") &&
                                                                 byName.count(".data") && byName.count(".rela.text") &&
                                                                 byName.count(".symtab"));
    unsigned symIdx = byName[".symtab"], strIdx = static_cast<unsigned>(secField(symIdx, 40, 4));
    std::size_t symOff = static_cast<std::size_t>(secField(symIdx, 24, 8)), strOff = static_cast<std::size_t>(secField(strIdx, 24, 8));
    auto symName = [&](std::uint64_t idx) { return cstr(obj, strOff + static_cast<std::size_t>(rd(obj, symOff + 24 * idx, 4))); };
    // A relocation's target by name: a reference to a global this object defines is written against its section's
    // symbol (STT_SECTION) plus the global's offset there, so it also links into a shared library (obj/elf.cpp,
    // design note 42); that is mapped back to the named symbol at that offset. Otherwise the addend is 0.
    std::size_t nsyms = static_cast<std::size_t>(secField(symIdx, 32, 8)) / 24;
    auto targetName = [&](std::uint64_t idx, std::uint64_t addend, bool& ok) {
        unsigned info = obj[symOff + 24 * idx + 4];
        if ((info & 15) != 3) {
            ok = ok && addend == 0;
            return symName(idx);
        }
        auto shndx = rd(obj, symOff + 24 * idx + 6, 2);
        for (std::size_t j = 0; j < nsyms; ++j) {
            unsigned ji = obj[symOff + 24 * j + 4];
            if ((ji & 15) != 3 && (ji >> 4) == 1 && rd(obj, symOff + 24 * j + 6, 2) == shndx &&
                rd(obj, symOff + 24 * j + 8, 8) == addend)
                return symName(j);
        }
        ok = false;
        return std::string("?");
    };
    // .rela.text entries: r_offset, r_info (symbol << 32 | type), r_addend.
    std::map<std::string, std::vector<std::uint32_t>> typesOf;  // symbol -> relocation types
    {
        unsigned rt = byName[".rela.text"];
        std::size_t off = static_cast<std::size_t>(secField(rt, 24, 8));
        std::size_t n = static_cast<std::size_t>(secField(rt, 32, 8)) / 24;
        bool addendsOk = true;
        for (std::size_t i = 0; i < n; ++i) {
            std::uint64_t info = rd(obj, off + 24 * i + 8, 8);
            std::string name = targetName(info >> 32, rd(obj, off + 24 * i + 16, 8), addendsOk);
            typesOf[name].push_back(static_cast<std::uint32_t>(info & 0xFFFFFFFFu));
        }
        check("relocation targets: a named symbol with addend 0, or a section and a global's offset", addendsOk && n > 0);
    }
    auto has = [&](const std::string& sym, std::uint32_t type) {
        for (std::uint32_t t : typesOf[sym])
            if (t == type) return true;
        return false;
    };
    check("call to helper: R_AARCH64_CALL26", has("helper", 283));
    check("counter: ADR_PREL_PG_HI21, LDST64_ABS_LO12_NC, LDST32_ABS_LO12_NC",
          has("counter", 275) && has("counter", 286) && has("counter", 285));
    check("text: ADR_PREL_PG_HI21, ADD_ABS_LO12_NC", has("text", 275) && has("text", 277));
    {
        unsigned rd2 = byName[".rela.data"];
        std::size_t off = static_cast<std::size_t>(secField(rd2, 24, 8));
        std::size_t n = static_cast<std::size_t>(secField(rd2, 32, 8)) / 24;
        bool ok = true;
        check("data: one R_AARCH64_ABS64 to text",
              n == 1 && (rd(obj, off + 8, 8) & 0xFFFFFFFFu) == 257 &&
                  targetName(rd(obj, off + 8, 8) >> 32, rd(obj, off + 16, 8), ok) == "text" && ok);
    }
    // Functions and data are global symbols; main and helper are STT_FUNC.
    {
        std::size_t nsym = static_cast<std::size_t>(secField(symIdx, 32, 8)) / 24;
        int funcs = 0;
        for (std::size_t i = 0; i < nsym; ++i) {
            std::string n = symName(i);
            unsigned info = obj[symOff + 24 * i + 4];
            if ((n == "main" || n == "helper") && (info & 15) == 2 && (info >> 4) == 1) ++funcs;
        }
        check("main and helper are global functions", funcs == 2);
    }
    // A module with no main has no executable; an x86-only intrinsic has no AArch64 form.
    {
        Module none;
        none.funcs.push_back(m.funcs[0]);
        std::string e2;
        check("no main: no executable", arm64::elfExecutable(none, e2).empty() && e2 == "missing main", e2);
        Module cpu;
        Function f;
        f.name = "main";
        Block b;
        b.name = "entry";
        Inst c = inst(Inst::Op::Call);
        c.func = "__okay_cpuid";
        b.code.push_back(c);
        Inst r = inst(Inst::Op::Ret);
        r.a = Operand::number(0);
        b.code.push_back(r);
        f.blocks.push_back(b);
        cpu.funcs.push_back(f);
        std::string e3;
        check("cpuid: refused with a reason", arm64::elfExecutable(cpu, e3).empty() && e3.find("x86") != std::string::npos, e3);
    }
    {
        Module far;
        Function f;
        f.name = "main";
        Block b;
        b.name = "entry";
        Inst c = inst(Inst::Op::Call);
        c.func = "undefined_function";
        b.code.push_back(c);
        Inst r = inst(Inst::Op::Ret);
        r.a = Operand::number(0);
        b.code.push_back(r);
        f.blocks.push_back(b);
        far.funcs.push_back(f);
        std::string e4;
        check("undefined name: no executable", arm64::elfExecutable(far, e4).empty() && e4.find("undefined_function") != std::string::npos, e4);
        // The same module is a valid object: the call stays a relocation.
        std::string e5;
        check("undefined name: valid object", !arm64::elfObject(far, e5).empty(), e5);
    }
    return okaycodegen_test::finish("arm64 elf");
}
