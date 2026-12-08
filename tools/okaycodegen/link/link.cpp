#include "link/link.hpp"

#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace okaycodegen {

// Encoded from the Intel SDM vol. 2 (MOV 8B/89, LEA 8D, REX, ModRM and SIB bytes).
const unsigned char kStartArgs[14] = {
    0x48, 0x8B, 0x1C, 0x24,        // mov rbx, [rsp]
    0x4C, 0x8D, 0x64, 0x24, 0x08,  // lea r12, [rsp + 8]
    0x4D, 0x8D, 0x6C, 0xDC, 0x08,  // lea r13, [r12 + rbx * 8 + 8]
};
const unsigned char kMainArgs[8] = {
    0x89, 0xDF,        // mov edi, ebx
    0x4C, 0x89, 0xE6,  // mov rsi, r12
    0x4C, 0x89, 0xEA,  // mov rdx, r13
};

namespace {

constexpr std::uint64_t kBase = 0x400000;
constexpr std::uint64_t kLoad = 64 + 56;
constexpr std::uint16_t kEmX64 = 62;       // e_machine of an x86-64 file
constexpr std::uint16_t kEmAarch64 = 183;  // e_machine of an AArch64 file (ELF for the Arm 64-bit Architecture)

std::uint64_t rd(const std::vector<unsigned char>& b, std::size_t at, int n) {
    std::uint64_t v = 0;
    for (int i = 0; i < n; ++i) v |= static_cast<std::uint64_t>(b[at + static_cast<std::size_t>(i)]) << (8 * i);
    return v;
}

void wr(std::vector<unsigned char>& b, std::size_t at, std::uint64_t v, int n) {
    for (int i = 0; i < n; ++i) b[at + static_cast<std::size_t>(i)] = static_cast<unsigned char>((v >> (8 * i)) & 0xffu);
}

struct Sym {
    std::string name;
    unsigned bind = 0;
    unsigned type = 0;
    std::uint16_t shndx = 0;
    std::uint64_t value = 0;
    std::uint64_t size = 0;
};

struct Rela {
    int sec = 0;
    std::uint64_t offset = 0;
    std::uint32_t sym = 0;
    std::uint32_t type = 0;
    std::int64_t addend = 0;
};

struct Obj {
    std::uint16_t machine = 0;
    std::vector<unsigned char> text, ro, data;
    // Thread-local data (.tdata, SHF_TLS): the first values of every thread's copy (gABI "Thread-Local Storage").
    std::vector<unsigned char> tdata;
    std::uint64_t tdataAlign = 1;
    std::uint64_t tdataVa = 0;  // where the main thread's copy is (see linkObjects)
    int tdataId = -1;
    std::vector<Sym> syms;
    std::vector<Rela> relas;
    std::uint64_t textVa = 0;
    std::uint64_t roVa = 0;
    std::uint64_t dataVa = 0;
    int textId = 0;
    int roId = 0;
    int dataId = 0;
};

std::string cstr(const std::vector<unsigned char>& b, std::size_t at) {
    std::string s;
    while (at < b.size() && b[at]) s.push_back(static_cast<char>(b[at++]));
    return s;
}

bool parseObj(const std::vector<unsigned char>& b, Obj& o, std::string& error) {
    if (b.size() < 64 || b[0] != 0x7f || b[1] != 'E' || b[2] != 'L' || b[3] != 'F' || b[4] != 2) {
        error = "not an ELF64 object";
        return false;
    }
    o.machine = static_cast<std::uint16_t>(rd(b, 18, 2));
    if (rd(b, 16, 2) != 1 || (o.machine != kEmX64 && o.machine != kEmAarch64)) {
        error = "not a relocatable x86-64 or AArch64 object";
        return false;
    }
    std::uint64_t shoff = rd(b, 40, 8);
    int shentsize = static_cast<int>(rd(b, 58, 2));
    int shnum = static_cast<int>(rd(b, 60, 2));
    int shstr = static_cast<int>(rd(b, 62, 2));
    if (shentsize < 64 || shoff + static_cast<std::uint64_t>(shnum) * static_cast<std::uint64_t>(shentsize) > b.size()) {
        error = "bad section headers";
        return false;
    }
    auto field = [&](int si, int off, int n) { return rd(b, shoff + static_cast<std::uint64_t>(si * shentsize + off), n); };
    std::uint64_t strOff = field(shstr, 24, 8);
    std::uint64_t strSize = field(shstr, 32, 8);
    std::vector<unsigned char> shstrtab(b.begin() + static_cast<std::ptrdiff_t>(strOff),
                                        b.begin() + static_cast<std::ptrdiff_t>(strOff + strSize));
    struct Sec {
        std::string name;
        std::uint32_t type = 0;
        std::uint64_t off = 0;
        std::uint64_t size = 0;
        std::uint32_t link = 0;
        std::uint32_t info = 0;
        std::vector<unsigned char> data;
    };
    std::vector<Sec> secs(static_cast<std::size_t>(shnum));
    for (int i = 0; i < shnum; ++i) {
        secs[static_cast<std::size_t>(i)].name = cstr(shstrtab, static_cast<std::size_t>(field(i, 0, 4)));
        secs[static_cast<std::size_t>(i)].type = static_cast<std::uint32_t>(field(i, 4, 4));
        secs[static_cast<std::size_t>(i)].off = field(i, 24, 8);
        secs[static_cast<std::size_t>(i)].size = field(i, 32, 8);
        secs[static_cast<std::size_t>(i)].link = static_cast<std::uint32_t>(field(i, 40, 4));
        secs[static_cast<std::size_t>(i)].info = static_cast<std::uint32_t>(field(i, 44, 4));
        auto off = secs[static_cast<std::size_t>(i)].off;
        auto sz = secs[static_cast<std::size_t>(i)].size;
        if (off + sz > b.size()) {
            error = "section runs past the file";
            return false;
        }
        secs[static_cast<std::size_t>(i)].data.assign(b.begin() + static_cast<std::ptrdiff_t>(off),
                                                      b.begin() + static_cast<std::ptrdiff_t>(off + sz));
    }
    auto find = [&](const char* name) -> int {
        for (int i = 0; i < shnum; ++i)
            if (secs[static_cast<std::size_t>(i)].name == name) return i;
        return -1;
    };
    int itext = find(".text");
    int iro = find(".rodata");
    int idata = find(".data");
    int isym = find(".symtab");
    int istr = find(".strtab");
    if (itext < 0 || isym < 0 || istr < 0) {
        error = "object is missing .text or the symbol table";
        return false;
    }
    o.text = secs[static_cast<std::size_t>(itext)].data;
    if (iro >= 0) o.ro = secs[static_cast<std::size_t>(iro)].data;
    if (idata >= 0) o.data = secs[static_cast<std::size_t>(idata)].data;
    o.textId = itext;
    o.roId = iro;
    o.dataId = idata;
    const std::vector<unsigned char>& strs = secs[static_cast<std::size_t>(istr)].data;
    const std::vector<unsigned char>& sy = secs[static_cast<std::size_t>(isym)].data;
    for (std::size_t i = 0; i + 24 <= sy.size(); i += 24) {
        Sym s;
        s.name = cstr(strs, static_cast<std::size_t>(rd(sy, i, 4)));
        unsigned info = sy[i + 4];
        s.bind = info >> 4;
        s.type = info & 0xf;
        s.shndx = static_cast<std::uint16_t>(rd(sy, i + 6, 2));
        s.value = rd(sy, i + 8, 8);
        s.size = rd(sy, i + 16, 8);
        o.syms.push_back(s);
    }
    auto loadRela = [&](int si, int targetSec) {
        if (si < 0) return;
        const std::vector<unsigned char>& r = secs[static_cast<std::size_t>(si)].data;
        for (std::size_t i = 0; i + 24 <= r.size(); i += 24) {
            Rela rel;
            rel.sec = targetSec;
            rel.offset = rd(r, i, 8);
            std::uint64_t info = rd(r, i + 8, 8);
            rel.sym = static_cast<std::uint32_t>(info >> 32);
            rel.type = static_cast<std::uint32_t>(info & 0xffffffffu);
            rel.addend = static_cast<std::int64_t>(rd(r, i + 16, 8));
            o.relas.push_back(rel);
        }
    };
    int itd = find(".tdata");
    for (int i = 0; i < shnum; ++i) {
        // SHF_TLS (0x400) on any other section (.tbss, or a .tdata.name of its own) is not linked here: refused, so
        // nothing thread-local is dropped without a word.
        if (i != itd && (field(i, 8, 8) & 0x400u) != 0) {
            error = "thread-local section " + secs[static_cast<std::size_t>(i)].name + " is not supported (only .tdata)";
            return false;
        }
    }
    if (itd >= 0) {
        o.tdata = secs[static_cast<std::size_t>(itd)].data;
        o.tdataId = itd;
        o.tdataAlign = field(itd, 48, 8);
        if (o.tdataAlign == 0) o.tdataAlign = 1;
        if (o.tdataAlign & (o.tdataAlign - 1)) {
            error = ".tdata alignment is not a power of two";
            return false;
        }
    }
    int irt = find(".rela.text");
    int irr = find(".rela.rodata");
    int ird = find(".rela.data");
    int irtd = find(".rela.tdata");
    loadRela(irt, itext);
    loadRela(irr, iro);
    loadRela(ird, idata);
    loadRela(irtd, itd);
    return true;
}

std::uint64_t align16(std::uint64_t n) { return (n + 15) & ~std::uint64_t{15}; }
std::uint64_t alignUp(std::uint64_t n, std::uint64_t a) { return (n + a - 1) & ~(a - 1); }

void poke(std::vector<unsigned char>& b, std::size_t at, std::uint64_t v, int n) {
    for (int i = 0; i < n; ++i) b[at + static_cast<std::size_t>(i)] = static_cast<unsigned char>((v >> (8 * i)) & 0xffu);
}

// Apply one AArch64 relocation (ELF for the Arm 64-bit Architecture, "Relocation operations": S the symbol's
// address, A the addend, P the place; the immediates are those of the A64 encodings in the Arm Architecture
// Reference Manual). `at` is where the field is in `image`. Returns "" or why it does not fit.
std::string applyAarch64(std::vector<unsigned char>& image, std::size_t at, std::uint32_t type, std::uint64_t P,
                         std::uint64_t S, std::int64_t A) {
    const std::uint64_t V = S + static_cast<std::uint64_t>(A);
    const auto rel = static_cast<std::int64_t>(V - P);
    if (type == 257) {  // R_AARCH64_ABS64
        wr(image, at, V, 8);
        return "";
    }
    if (type == 261) {  // R_AARCH64_PREL32
        if (rel < -2147483648LL || rel > 2147483647LL) return "32-bit relative value does not fit";
        wr(image, at, static_cast<std::uint64_t>(rel), 4);
        return "";
    }
    auto w = static_cast<std::uint32_t>(rd(image, at, 4));
    switch (type) {
    case 282:    // JUMP26: B
    case 283: {  // CALL26: BL; imm26 words, +-128 MiB
        if (rel % 4 != 0) return "branch target is not aligned";
        std::int64_t words = rel / 4;
        if (words < -(1 << 25) || words >= (1 << 25)) return "branch is too far";
        w |= static_cast<std::uint32_t>(words) & 0x3FFFFFFu;
        break;
    }
    case 280: {  // CONDBR19: B.cond, CBZ, CBNZ; imm19 words at bit 5
        if (rel % 4 != 0) return "branch target is not aligned";
        std::int64_t words = rel / 4;
        if (words < -(1 << 18) || words >= (1 << 18)) return "conditional branch is too far";
        w |= (static_cast<std::uint32_t>(words) & 0x7FFFFu) << 5;
        break;
    }
    // A GOT load (ADR_GOT_PAGE 311 on the ADRP, LD64_GOT_LO12_NC 312 on the LDR): this linker makes one program and
    // knows every address, so it keeps no GOT and turns the pair back into ADRP + ADD of the symbol's own address.
    case 311:
    case 541:    // TLSIE_ADR_GOTTPREL_PAGE21: ADRP of the GOT entry holding the TP offset (S here is that entry)
    case 275: {  // ADR_PREL_PG_HI21: ADRP; the distance in 4 KiB pages, immlo at bit 29 and immhi at bit 5
        std::int64_t pages = static_cast<std::int64_t>(V >> 12) - static_cast<std::int64_t>(P >> 12);
        if (pages < -(1 << 20) || pages >= (1 << 20)) return "adrp target is too far";
        auto p = static_cast<std::uint32_t>(pages);
        w |= (p & 3u) << 29 | ((p >> 2) & 0x7FFFFu) << 5;
        break;
    }
    case 277:  // ADD_ABS_LO12_NC: ADD with the low 12 bits of the address
        w |= static_cast<std::uint32_t>(V & 0xFFFu) << 10;
        break;
    case 312:  // LD64_GOT_LO12_NC (see 311 above)
        if ((w & 0xFFC00000u) != 0xF9400000u) return "GOT relocation is not on a 64-bit LDR";
        w = 0x91000000u | (w & 0x3FFu) | static_cast<std::uint32_t>(V & 0xFFFu) << 10;  // add xt, xn, #lo12
        break;
    case 542:  // TLSIE_LD64_GOTTPREL_LO12_NC: the LDR of that GOT entry, its low 12 bits scaled by 8 (S is the entry)
        if ((w & 0xFFC00000u) != 0xF9400000u) return "initial-exec TLS relocation is not on a 64-bit LDR";
        if (V & 7u) return "TLS GOT entry is not 8-byte aligned";
        w |= static_cast<std::uint32_t>((V & 0xFF8u) >> 3) << 10;
        break;
    case 278:    // LDST8_ABS_LO12_NC
    case 284:    // LDST16
    case 285:    // LDST32
    case 286:    // LDST64
    case 299: {  // LDST128: the low 12 bits, scaled by the access size
        unsigned shift = type == 278 ? 0 : type == 284 ? 1 : type == 285 ? 2 : type == 286 ? 3 : 4;
        std::uint64_t lo = V & 0xFFFu;
        if (lo & ((1u << shift) - 1)) return "load or store target is not aligned for its size";
        w |= static_cast<std::uint32_t>(lo >> shift) << 10;
        break;
    }
    default:
        return "unsupported AArch64 relocation " + std::to_string(type);
    }
    wr(image, at, w, 4);
    return "";
}

// The start code of an AArch64 program: the same job as x86-64's below (the process starts with sp at argc,
// then argv, a null, envp). The words are A64 encodings written out here (Arm Architecture Reference Manual:
// ORR (shifted register) for MOV, LDR (immediate), ADD (immediate and shifted register), BL, MOVZ, SVC), so the
// linker needs none of the code generator's other files. `calls` gets the offset of each BL and its target's name.
//
// With `setTp` (the program has thread-local data) it first points TPIDR_EL0, the thread pointer, at the main thread's
// block, which the linker lays out in the image (see linkObjects): ADRP + ADD of its address (the caller patches them,
// they are the first two words) and MSR TPIDR_EL0 (op0 3, op1 3, CRn 13, CRm 0, op2 2).
std::vector<unsigned char> aarch64Start(const std::vector<std::string>& inits, const std::vector<std::string>& finis,
                                        std::vector<std::pair<std::size_t, std::string>>& calls, bool setTp) {
    std::vector<unsigned char> code;
    auto emit = [&](std::uint32_t w) {
        for (int i = 0; i < 4; ++i) code.push_back(static_cast<unsigned char>((w >> (8 * i)) & 0xffu));
    };
    auto mov = [&](unsigned d, unsigned m) { emit(0xAA0003E0u | m << 16 | d); };  // ORR xd, xzr, xm
    auto addImm = [&](unsigned d, unsigned n, unsigned imm) { emit(0x91000000u | imm << 10 | n << 5 | d); };
    auto bl = [&](const std::string& name) {
        calls.emplace_back(code.size(), name);
        emit(0x94000000u);
    };
    if (setTp) {
        emit(0x90000000u);  // adrp x0, block
        addImm(0, 0, 0);    // add x0, x0, :lo12:block
        emit(0xD51BD040u);  // msr tpidr_el0, x0
    }
    // x19 = argc, x20 = argv, x21 = envp (all callee-saved, so the constructors called first keep them); x29 = 0
    // ends the frame chain.
    mov(29, 31);
    emit(0xF94003E0u | 19);  // ldr x19, [sp]
    addImm(20, 31, 8);       // add x20, sp, #8
    emit(0x8B000000u | 19u << 16 | 3u << 10 | 20u << 5 | 21u);  // add x21, x20, x19, lsl #3
    addImm(21, 21, 8);
    for (const std::string& n : inits) bl(n);
    mov(0, 19);
    mov(1, 20);
    mov(2, 21);
    bl("main");
    mov(19, 0);  // main's result, kept across the fini calls
    for (const std::string& n : finis) bl(n);
    mov(0, 19);
    emit(0xD2800000u | 93u << 5 | 8u);  // movz x8, #93 (exit)
    emit(0xD4000001u);                   // svc #0
    return code;
}

}  // namespace

std::vector<unsigned char> linkObjects(const std::vector<std::vector<unsigned char>>& files, std::string& error) {
    std::vector<Obj> objs;
    for (const auto& f : files) {
        Obj o;
        if (!parseObj(f, o, error)) return {};
        objs.push_back(std::move(o));
    }
    // One output machine: every object must be for the same one.
    const bool arm = !objs.empty() && objs[0].machine == kEmAarch64;
    for (const Obj& o : objs)
        if ((o.machine == kEmAarch64) != arm) {
            error = "objects for different machines (x86-64 and AArch64) cannot be linked together";
            return {};
        }
    std::uint64_t va = kBase + kLoad;
    for (Obj& o : objs) {
        if (!o.text.empty()) {
            o.textVa = va;
            va = align16(va + o.text.size());
        }
    }
    bool needStart = true;
    for (const Obj& o : objs)
        for (const Sym& s : o.syms)
            if (s.name == "_start" && s.shndx != 0) needStart = false;
    std::uint64_t startVa = 0;
    // Global objects with constructors or destructors: each object file may define
    // __okay_init_<file> (run before main, in link order) and __okay_fini_<file> (after main, in
    // reverse order).
    std::vector<std::string> inits;
    std::vector<std::string> finis;
    for (const Obj& o : objs)
        for (const Sym& s : o.syms) {
            if (s.bind != 1 || s.shndx == 0) continue;
            if (s.name.compare(0, 12, "__okay_init_") == 0) inits.push_back(s.name);
            if (s.name.compare(0, 12, "__okay_fini_") == 0) finis.insert(finis.begin(), s.name);
        }
    // Thread-local data (each object's .tdata). AArch64 uses TLS variant 1 ("ELF for the Arm 64-bit Architecture"
    // and the TLS model it names, Drepper's "ELF Handling For Thread-Local Storage"): the thread pointer TPIDR_EL0
    // points at a 16-byte thread control block, and the thread's TLS block follows it at the TCB size rounded up to
    // the block's alignment; a variable's TP offset is that plus its offset in the block. No loader runs before this
    // program, so the linker lays out the main thread's block in the image itself, already holding the first values
    // (.tdata, with its relocations applied in place), and the start code points TPIDR_EL0 at it. The C library
    // linked with okay-ld starts no threads, so no copy of the block is made at run time.
    bool anyTls = false;
    std::uint64_t tlsAlign = 16;
    for (const Obj& o : objs)
        if (o.tdataId >= 0) {
            anyTls = true;
            if (o.tdataAlign > tlsAlign) tlsAlign = o.tdataAlign;
        }
    if (anyTls && !arm) {
        error = "thread-local data (.tdata) is linked only into AArch64 programs";
        return {};
    }
    std::vector<std::pair<std::size_t, std::string>> armCalls;
    std::vector<unsigned char> armStart;
    if (arm) armStart = aarch64Start(inits, finis, armCalls, anyTls && needStart);
    const int kStart = arm ? static_cast<int>(armStart.size()) : 21 + 22 + 5 * static_cast<int>(inits.size() + finis.size());
    if (needStart) {
        startVa = va;
        va = align16(va + kStart);
    }
    for (Obj& o : objs) {
        if (!o.ro.empty()) {
            o.roVa = va;
            va = align16(va + o.ro.size());
        }
    }
    for (Obj& o : objs) {
        if (!o.data.empty()) {
            o.dataVa = va;
            va = align16(va + o.data.size());
        }
    }
    // The main thread's block: the TCB (16 bytes, zero), then each object's .tdata at its own alignment.
    std::uint64_t tpVa = 0;
    if (anyTls) {
        tpVa = alignUp(va, tlsAlign);
        std::uint64_t off = alignUp(16, tlsAlign);
        for (Obj& o : objs) {
            if (o.tdataId < 0) continue;
            off = alignUp(off, o.tdataAlign);
            o.tdataVa = tpVa + off;
            off += o.tdata.size();
        }
        va = align16(tpVa + off);
    }
    // A global (STB_GLOBAL) symbol may be defined once. A weak one (STB_WEAK, an inline function
    // or a vtable) may be defined in many objects: the first is kept, and a global definition
    // wins over a weak one (ELF gABI, "Symbol Table").
    std::map<std::string, std::uint64_t> global;
    std::set<std::string> weakOnly;
    std::set<std::string> tlsGlobal;  // global names defined in a .tdata
    for (const Obj& o : objs) {
        for (const Sym& s : o.syms) {
            if ((s.bind != 1 && s.bind != 2) || s.shndx == 0 || s.name.empty()) continue;
            std::uint64_t base = 0;
            if (s.shndx == o.textId) base = o.textVa;
            else if (s.shndx == o.roId) base = o.roVa;
            else if (s.shndx == o.dataId) base = o.dataVa;
            else if (s.shndx == o.tdataId) base = o.tdataVa;
            else continue;
            if (s.shndx == o.tdataId) tlsGlobal.insert(s.name);
            if (s.bind == 2) {
                if (global.count(s.name)) continue;
                weakOnly.insert(s.name);
                global[s.name] = base + s.value;
                continue;
            }
            if (global.count(s.name) && !weakOnly.count(s.name)) {
                error = "duplicate symbol " + s.name;
                return {};
            }
            weakOnly.erase(s.name);
            global[s.name] = base + s.value;
        }
    }
    if (needStart) {
        if (!global.count("main")) {
            error = "missing main";
            return {};
        }
        global["_start"] = startVa;
    }
    auto secVa = [&](const Obj& o, int shndx) -> std::uint64_t {
        if (shndx == o.textId) return o.textVa;
        if (shndx == o.roId) return o.roVa;
        if (shndx == o.dataId) return o.dataVa;
        if (shndx == o.tdataId) return o.tdataVa;
        return 0;
    };
    auto isTls = [&](const Obj& o, std::uint32_t si) {
        const Sym& s = o.syms[si];
        if (s.shndx != 0) return o.tdataId >= 0 && s.shndx == o.tdataId;
        return tlsGlobal.count(s.name) != 0;
    };
    auto resolve = [&](const Obj& o, std::uint32_t si, std::uint64_t& out) -> bool {
        if (si >= o.syms.size()) return false;
        const Sym& s = o.syms[si];
        if (s.shndx != 0 && (s.bind == 2 || s.bind == 1) && !s.name.empty() && global.count(s.name)) {
            out = global[s.name];  // the one kept definition
            return true;
        }
        if (s.shndx != 0) {
            out = secVa(o, s.shndx) + s.value;
            return true;
        }
        auto it = global.find(s.name);
        if (it == global.end()) {
            error = "undefined symbol " + s.name;
            return false;
        }
        out = it->second;
        return true;
    };
    // OKAYLD_MAP=file writes "address name" for every named symbol with a section (a link map for a debugger;
    // the executable itself has no symbol table).
    if (const char* mapPath = std::getenv("OKAYLD_MAP")) {
        std::ofstream map(mapPath);
        if (needStart) map << std::hex << startVa << " _start\n";
        for (const Obj& o : objs)
            for (const Sym& s : o.syms)
                if (s.shndx != 0 && !s.name.empty() && secVa(o, s.shndx) != 0)
                    map << std::hex << secVa(o, s.shndx) + s.value << ' ' << s.name << '\n';
    }
    // Initial-exec TLS (R_AARCH64_TLSIE_*, 541 and 542): the code loads the variable's TP offset from a GOT entry,
    // G(GTPREL(S+A)) in AAELF64's relocation table. One 8-byte entry per symbol and addend, after everything else;
    // the linker knows every TP offset, so it writes them in (no dynamic relocation).
    std::map<std::string, std::size_t> tlsGot;
    auto tlsKey = [&](std::size_t oi, const Rela& r) {
        const Sym& s = objs[oi].syms[r.sym];
        bool byName = !s.name.empty() && (s.shndx == 0 || ((s.bind == 1 || s.bind == 2) && global.count(s.name)));
        return (byName ? "g" + s.name : "l" + std::to_string(oi) + ":" + std::to_string(r.sym)) + "+" +
               std::to_string(r.addend);
    };
    if (arm)
        for (std::size_t oi = 0; oi < objs.size(); ++oi)
            for (const Rela& r : objs[oi].relas)
                if ((r.type == 541 || r.type == 542) && r.sym < objs[oi].syms.size())
                    tlsGot.emplace(tlsKey(oi, r), tlsGot.size());
    std::uint64_t gotVa = 0;
    if (!tlsGot.empty()) {
        gotVa = va;
        va = align16(va + 8 * tlsGot.size());
    }
    std::vector<unsigned char> image(static_cast<std::size_t>(va - (kBase + kLoad)), 0);
    auto place = [&](std::uint64_t at, const std::vector<unsigned char>& bytes) {
        if (bytes.empty()) return;
        std::size_t off = static_cast<std::size_t>(at - (kBase + kLoad));
        for (std::size_t i = 0; i < bytes.size(); ++i) image[off + i] = bytes[i];
    };
    for (std::size_t oi = 0; oi < objs.size(); ++oi) {
        Obj& o = objs[oi];
        place(o.textVa, o.text);
        place(o.roVa, o.ro);
        place(o.dataVa, o.data);
        place(o.tdataVa, o.tdata);
        for (const Rela& r : o.relas) {
            std::uint64_t S = 0;
            if (!resolve(o, r.sym, S)) return {};
            std::uint64_t P = secVa(o, r.sec) + r.offset;
            std::size_t at = static_cast<std::size_t>(P - (kBase + kLoad));
            if (arm) {
                const bool tlsRel = r.type == 541 || r.type == 542;
                if (tlsRel != isTls(o, r.sym)) {
                    error = tlsRel ? "TLS relocation against " + o.syms[r.sym].name + ", which is not thread-local"
                                   : "thread-local " + o.syms[r.sym].name + " used by a relocation that is not for TLS";
                    return {};
                }
                std::int64_t A = r.addend;
                if (tlsRel) {
                    // The GOT entry gets the TP offset of S + A; the instruction reaches the entry.
                    std::uint64_t entry = gotVa + 8 * tlsGot.at(tlsKey(oi, r));
                    wr(image, static_cast<std::size_t>(entry - (kBase + kLoad)), S + static_cast<std::uint64_t>(A) - tpVa, 8);
                    S = entry;
                    A = 0;
                }
                std::string why = applyAarch64(image, at, r.type, P, S, A);
                if (!why.empty()) {
                    error = why;
                    return {};
                }
            } else if (r.type == 1) {
                wr(image, at, S + static_cast<std::uint64_t>(r.addend), 8);
            } else if (r.type == 2 || r.type == 4 || r.type == 42) {
                // 42, REX_GOTPCRELX on `mov r, [rip+s@GOTPCREL]`: no GOT here (every address is known), so the mov
                // becomes `lea r, [rip+s]` (opcode 8B to 8D), as the psABI allows a linker to do.
                if (r.type == 42) {
                    if (at < 2 || image[at - 2] != 0x8B) {
                        error = "GOTPCRELX relocation is not on a mov";
                        return {};
                    }
                    image[at - 2] = 0x8D;
                }
                auto rel = static_cast<std::int64_t>(S) + r.addend - static_cast<std::int64_t>(P);
                wr(image, at, static_cast<std::uint64_t>(static_cast<std::int32_t>(rel)), 4);
            } else {
                error = "unsupported relocation";
                return {};
            }
        }
    }
    if (needStart && arm) {
        std::size_t at = static_cast<std::size_t>(startVa - (kBase + kLoad));
        for (std::size_t i = 0; i < armStart.size(); ++i) image[at + i] = armStart[i];
        if (anyTls) {  // the first two words: adrp + add of the main thread's block (aarch64Start)
            std::string why = applyAarch64(image, at, 275, startVa, tpVa, 0);
            if (why.empty()) why = applyAarch64(image, at + 4, 277, startVa + 4, tpVa, 0);
            if (!why.empty()) {
                error = why;
                return {};
            }
        }
        for (const auto& c : armCalls) {
            std::string why = applyAarch64(image, at + c.first, 283, startVa + c.first, global[c.second], 0);
            if (!why.empty()) {
                error = why;
                return {};
            }
        }
    } else if (needStart) {
        std::size_t at = static_cast<std::size_t>(startVa - (kBase + kLoad));
        std::uint64_t pc = startVa;
        auto emit = [&](unsigned char byte) { image[at++] = byte; ++pc; };
        auto callTo = [&](const std::string& name) {
            emit(0xE8);
            auto rel = static_cast<std::int64_t>(global[name]) - static_cast<std::int64_t>(pc + 4);
            wr(image, at, static_cast<std::uint64_t>(static_cast<std::int32_t>(rel)), 4);
            at += 4;
            pc += 4;
        };
        // main(argc, argv, envp): at the entry rsp points to argc, then argv[0..argc-1], a null,
        // then the environment (System V AMD64 ABI 3.4.1, figure 3.9). They are kept in rbx, r12
        // and r13, which the constructors called first preserve (3.2.1), and passed in edi, rsi
        // and rdx.
        for (unsigned char b : kStartArgs) emit(b);
        for (const std::string& n : inits) callTo(n);
        for (unsigned char b : kMainArgs) emit(b);
        callTo("main");
        emit(0x50);  // push rax twice: keeps the stack aligned for the calls below
        emit(0x50);
        for (const std::string& n : finis) callTo(n);
        emit(0x58);  // pop rax
        emit(0x58);
        emit(0x48);  // mov rdi, rax
        emit(0x89);
        emit(0xC7);
        emit(0x48);  // mov rax, 60
        emit(0xC7);
        emit(0xC0);
        emit(0x3C);
        emit(0x00);
        emit(0x00);
        emit(0x00);
        emit(0x0F);  // syscall
        emit(0x05);
    }
    std::uint64_t filesz = kLoad + image.size();
    std::uint64_t entry = needStart ? startVa : global["_start"];
    std::vector<unsigned char> out(static_cast<std::size_t>(filesz), 0);
    out[0] = 0x7f;
    out[1] = 'E';
    out[2] = 'L';
    out[3] = 'F';
    out[4] = 2;
    out[5] = 1;
    out[6] = 1;
    poke(out, 16, 2, 2);
    poke(out, 18, arm ? kEmAarch64 : kEmX64, 2);
    poke(out, 20, 1, 4);
    poke(out, 24, entry, 8);
    poke(out, 32, 64, 8);
    poke(out, 52, 64, 2);
    poke(out, 54, 56, 2);
    poke(out, 56, 1, 2);
    poke(out, 64, 1, 4);
    poke(out, 68, 7, 4);
    poke(out, 80, kBase, 8);
    poke(out, 88, kBase, 8);
    poke(out, 96, filesz, 8);
    poke(out, 104, filesz, 8);
    poke(out, 112, arm ? 0x10000 : 0x1000, 8);  // p_align: AArch64's largest page size
    for (std::size_t i = 0; i < image.size(); ++i) out[kLoad + i] = image[i];
    return out;
}

}  // namespace okaycodegen
