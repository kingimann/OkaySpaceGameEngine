// ELF64 files for x86-64 from an assembled Image: a relocatable object (ET_REL with .text,
// .rodata, .data, their .rela sections, .symtab, .strtab, .shstrtab) and a static executable
// (ET_EXEC, one PT_LOAD segment at 0x400000). Written from the System V ELF gABI and the x86-64
// psABI's relocation types (R_X86_64_64, PC32, PLT32). Moved here from okay-cc's elf.cpp,
// unchanged (OkayCodegen stage 1). The same writers make AArch64 files (EM_AARCH64 = 183) for an
// Image whose arch is Arm64, with the relocation types of "ELF for the Arm 64-bit Architecture
// (AArch64)": R_AARCH64_ABS64 257, ADR_PREL_PG_HI21 275, ADD_ABS_LO12_NC 277, LDST8_ABS_LO12_NC 278,
// JUMP26 282, CALL26 283, LDST16 284, LDST32 285, LDST64 286 (OkayCodegen stage 13 part A).
#include "obj/elf.hpp"

#include "obj/debug_info.hpp"
#include "obj/eh_frame.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace okaycodegen {
namespace {

constexpr std::uint64_t kBase = 0x400000;
constexpr std::size_t kHeader = 64;
constexpr std::size_t kPhdr = 56;
// Room for 8 program headers between the ELF header and the payload (a hosted program has 6): the table is always
// right after the ELF header, where `strip` and objcopy put it when they rewrite a file (with the table at the end of
// the payload, strip wrote it over the first code bytes and the program crashed at its start).
constexpr std::size_t kPhdrRoom = 8;
constexpr std::size_t kLoadOff = kHeader + kPhdrRoom * kPhdr;

struct StrTab {
    std::string bytes = std::string(1, '\0');
    std::uint32_t add(const std::string& s) {
        auto at = static_cast<std::uint32_t>(bytes.size());
        bytes += s;
        bytes.push_back('\0');
        return at;
    }
};

void au32(std::vector<unsigned char>& o, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) o.push_back(static_cast<unsigned char>((v >> (8 * i)) & 0xffu));
}
void au64(std::vector<unsigned char>& o, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) o.push_back(static_cast<unsigned char>((v >> (8 * i)) & 0xffu));
}
void ai64(std::vector<unsigned char>& o, std::int64_t v) { au64(o, static_cast<std::uint64_t>(v)); }
void ai32(std::vector<unsigned char>& o, std::int64_t v) { au32(o, static_cast<std::uint32_t>(v)); }

void shdr(std::vector<unsigned char>& o, std::uint32_t name, std::uint32_t type, std::uint64_t flags,
          std::uint64_t off, std::uint64_t size, std::uint32_t link, std::uint32_t info, std::uint64_t align,
          std::uint64_t entsize, std::uint64_t addr = 0) {
    au32(o, name);
    au32(o, type);
    au64(o, flags);
    au64(o, addr);
    au64(o, off);
    au64(o, size);
    au32(o, link);
    au32(o, info);
    au64(o, align);
    au64(o, entsize);
}

void put(std::vector<unsigned char>& o, std::size_t at, std::uint64_t v, int n) {
    for (int i = 0; i < n; ++i) o[at + static_cast<std::size_t>(i)] = static_cast<unsigned char>((v >> (8 * i)) & 0xffu);
}

bool isA64(FixKind k) { return k >= FixKind::A64Jump26; }
// The fixes of an AArch64 image that are between labels of the image itself.
bool isA64Local(FixKind k) { return k == FixKind::A64Jump26 || k == FixKind::A64Branch19; }

// Fill in one AArch64 instruction's immediate (the word was appended with a zero immediate). `place`
// is where the instruction will be and `target` what it refers to, in one address space (the
// image's own offsets for a local branch, load addresses for an executable). Returns "" or why not.
std::string patchA64(std::vector<unsigned char>& bytes, const Fix& f, std::uint64_t place, std::uint64_t target) {
    if (f.at + 4 > bytes.size()) return "instruction outside the image";
    std::uint32_t w = static_cast<std::uint32_t>(bytes[f.at]) | static_cast<std::uint32_t>(bytes[f.at + 1]) << 8 |
                      static_cast<std::uint32_t>(bytes[f.at + 2]) << 16 | static_cast<std::uint32_t>(bytes[f.at + 3]) << 24;
    auto delta = static_cast<std::int64_t>(target) - static_cast<std::int64_t>(place);
    switch (f.kind) {
    case FixKind::A64Jump26:
    case FixKind::A64Call26: {  // imm26 words, +-128 MiB
        if (delta % 4 != 0) return "branch target is not aligned";
        std::int64_t words = delta / 4;
        if (words < -(1 << 25) || words >= (1 << 25)) return "jump is too far";
        w |= static_cast<std::uint32_t>(words) & 0x3FFFFFFu;
        break;
    }
    case FixKind::A64Branch19: {  // imm19 words at bit 5, +-1 MiB
        if (delta % 4 != 0) return "branch target is not aligned";
        std::int64_t words = delta / 4;
        if (words < -(1 << 18) || words >= (1 << 18)) return "conditional jump is too far";
        w |= (static_cast<std::uint32_t>(words) & 0x7FFFFu) << 5;
        break;
    }
    case FixKind::A64AdrpHi21: {  // pages between the two 4 KiB pages: immlo at bit 29, immhi at bit 5
        std::int64_t pages = static_cast<std::int64_t>(target >> 12) - static_cast<std::int64_t>(place >> 12);
        if (pages < -(1 << 20) || pages >= (1 << 20)) return "adrp target is too far";
        auto p = static_cast<std::uint32_t>(pages);
        w |= (p & 3u) << 29 | ((p >> 2) & 0x7FFFFu) << 5;
        break;
    }
    case FixKind::A64AddLo12:
        w |= static_cast<std::uint32_t>(target & 0xFFFu) << 10;
        break;
    case FixKind::A64Ldst8:
    case FixKind::A64Ldst16:
    case FixKind::A64Ldst32:
    case FixKind::A64Ldst64: {
        unsigned shift = f.kind == FixKind::A64Ldst8 ? 0 : f.kind == FixKind::A64Ldst16 ? 1 : f.kind == FixKind::A64Ldst32 ? 2 : 3;
        std::uint64_t lo = target & 0xFFFu;
        if (lo & ((1u << shift) - 1)) return "load or store target is not aligned for its size";
        w |= static_cast<std::uint32_t>(lo >> shift) << 10;
        break;
    }
    default:
        return "not an AArch64 fix";
    }
    for (int i = 0; i < 4; ++i) bytes[f.at + static_cast<std::size_t>(i)] = static_cast<unsigned char>((w >> (8 * i)) & 0xffu);
    return "";
}

// R_AARCH64_* relocation numbers for the AArch64 fixes that stay in an object file.
std::uint32_t a64RelocType(FixKind k) {
    switch (k) {
    case FixKind::Abs64: return 257;
    case FixKind::A64AdrpHi21: return 275;
    case FixKind::A64AddLo12: return 277;
    case FixKind::A64Ldst8: return 278;
    case FixKind::A64Call26: return 283;
    case FixKind::A64Ldst16: return 284;
    case FixKind::A64Ldst32: return 285;
    case FixKind::A64Ldst64: return 286;
    case FixKind::A64TlsIeHi21: return 541;  // R_AARCH64_TLSIE_ADR_GOTTPREL_PAGE21
    case FixKind::A64TlsIeLo12: return 542;  // R_AARCH64_TLSIE_LD64_GOTTPREL_LO12_NC
    default: return 0;
    }
}

}  // namespace

bool resolveAll(Image& im) {
    for (const Fix& f : im.fixes) {
        if (f.kind == FixKind::TlsIe32 || f.kind == FixKind::SecRel32 || f.kind == FixKind::A64TlsIeHi21 ||
            f.kind == FixKind::A64TlsIeLo12) {
            im.bad = true;
            im.why = "thread-local data (" + f.target + ") is only for objects: an executable has no loader that copies it";
            return false;
        }
        auto it = im.labels.find(f.target);
        if (it == im.labels.end()) {
            im.bad = true;
            im.why = "missing symbol " + f.target;
            return false;
        }
        if (isA64(f.kind)) {
            std::string why = patchA64(im.bytes, f, kBase + kLoadOff + f.at, kBase + kLoadOff + it->second);
            if (!why.empty()) {
                im.bad = true;
                im.why = why + " (" + f.target + ")";
                return false;
            }
            continue;
        }
        if (f.kind == FixKind::Rel32 || f.kind == FixKind::Plt32 || f.kind == FixKind::Pc32) {
            auto rel = static_cast<std::int64_t>(it->second) - static_cast<std::int64_t>(f.at + 4);
            if (rel < -2147483648LL || rel > 2147483647LL) {
                im.bad = true;
                im.why = "jump is too far";
                return false;
            }
            auto u = static_cast<std::uint32_t>(static_cast<std::int32_t>(rel));
            for (int i = 0; i < 4; ++i) im.bytes[f.at + static_cast<std::size_t>(i)] = static_cast<unsigned char>((u >> (8 * i)) & 0xffu);
        } else {
            std::uint64_t v = kBase + kLoadOff + it->second;
            for (int i = 0; i < 8; ++i)
                im.bytes[f.at + static_cast<std::size_t>(i)] = static_cast<unsigned char>((v >> (8 * i)) & 0xffu);
        }
    }
    return true;
}

bool resolveLocal(Image& im) {
    for (const Fix& f : im.fixes) {
        if (f.kind != FixKind::Rel32 && !isA64Local(f.kind)) continue;
        auto it = im.labels.find(f.target);
        if (it == im.labels.end()) {
            im.bad = true;
            im.why = "missing label " + f.target;
            return false;
        }
        if (isA64Local(f.kind)) {
            std::string why = patchA64(im.bytes, f, f.at, it->second);
            if (!why.empty()) {
                im.bad = true;
                im.why = why + " (" + f.target + ")";
                return false;
            }
            continue;
        }
        auto rel = static_cast<std::int64_t>(it->second) - static_cast<std::int64_t>(f.at + 4);
        auto u = static_cast<std::uint32_t>(static_cast<std::int32_t>(rel));
        for (int i = 0; i < 4; ++i)
            im.bytes[f.at + static_cast<std::size_t>(i)] = static_cast<unsigned char>((u >> (8 * i)) & 0xffu);
    }
    return true;
}

std::vector<unsigned char> writeElfObject(Image& im) {
    EhFrame eh;
    if (im.unwindTables) {
        eh = ehFrame(im);
        if (!eh.error.empty()) {
            im.bad = true;
            im.why = "unwind tables: " + eh.error;
            return {};
        }
    }
    std::vector<unsigned char> text(im.bytes.begin(), im.bytes.begin() + static_cast<std::ptrdiff_t>(im.textEnd));
    std::vector<unsigned char> ro;
    std::vector<unsigned char> data;
    if (im.roEnd > im.roStart)
        ro.assign(im.bytes.begin() + static_cast<std::ptrdiff_t>(im.roStart),
                  im.bytes.begin() + static_cast<std::ptrdiff_t>(im.roEnd));
    if (im.dataEnd > im.dataStart)
        data.assign(im.bytes.begin() + static_cast<std::ptrdiff_t>(im.dataStart),
                    im.bytes.begin() + static_cast<std::ptrdiff_t>(im.dataEnd));
    // Thread-local items (Image::tlsStart): a .tdata section (SHF_TLS) after every other section, only when there are
    // any, so other objects keep their bytes. Its symbols are STT_TLS, their values offsets in it (gABI "Thread-Local
    // Storage"); so are the undefined names the code reaches through a TLS relocation.
    std::vector<unsigned char> tdata;
    if (im.tlsEnd > im.tlsStart)
        tdata.assign(im.bytes.begin() + static_cast<std::ptrdiff_t>(im.tlsStart),
                     im.bytes.begin() + static_cast<std::ptrdiff_t>(im.tlsEnd));
    bool anyTls = !tdata.empty();
    std::set<std::string> tlsNames;
    for (const Fix& f : im.fixes)
        if (f.kind == FixKind::TlsIe32 || f.kind == FixKind::A64TlsIeHi21 || f.kind == FixKind::A64TlsIeLo12)
            tlsNames.insert(f.target);
    for (const Image::Pub& p : im.pubs) anyTls = anyTls || p.sec == 4;
    const int tdataIndex = (im.noteGnuStack ? 11 : 10) + (im.unwindTables ? 2 : 0);
    auto shndxOf = [&](int sec) { return static_cast<std::uint16_t>(sec == 4 ? tdataIndex : sec); };
    auto symType = [](const Image::Pub& p) { return p.sec == 4 ? 6u : p.func ? 2u : 1u; };  // STT_TLS, FUNC, OBJECT

    StrTab strs;
    std::vector<unsigned char> syms;
    auto addSym = [&](std::uint32_t name, unsigned bind, unsigned type, std::uint16_t shndx, std::uint64_t value,
                      std::uint64_t size, bool hidden = false) {
        au32(syms, name);
        syms.push_back(static_cast<unsigned char>((bind << 4) | (type & 0xf)));
        syms.push_back(hidden ? 2 : 0);  // st_other: STV_HIDDEN 2, or STV_DEFAULT
        syms.push_back(static_cast<unsigned char>(shndx & 0xff));
        syms.push_back(static_cast<unsigned char>((shndx >> 8) & 0xff));
        au64(syms, value);
        au64(syms, size);
    };
    addSym(0, 0, 0, 0, 0, 0);
    addSym(0, 0, 3, 1, 0, 0);
    addSym(0, 0, 3, 2, 0, 0);
    addSym(0, 0, 3, 3, 0, 0);
    std::map<std::string, std::uint32_t> idx;
    for (const Image::Pub& p : im.pubs) {
        if (p.global) continue;
        idx[p.name] = static_cast<std::uint32_t>(syms.size() / 24);
        addSym(strs.add(p.name), 0, symType(p), shndxOf(p.sec), p.off, static_cast<std::uint64_t>(p.size));
    }
    auto firstGlobal = static_cast<std::uint32_t>(syms.size() / 24);
    for (const Image::Pub& p : im.pubs) {
        if (!p.global) continue;
        idx[p.name] = static_cast<std::uint32_t>(syms.size() / 24);
        addSym(strs.add(p.name), p.weak ? 2 : 1, symType(p), shndxOf(p.sec), p.off, static_cast<std::uint64_t>(p.size),
               p.hidden);
    }
    // Module::hiddenRefs: undefined, but defined (hidden) by another object of the same program or shared library.
    const std::set<std::string> hiddenRefs(im.hiddenRefs.begin(), im.hiddenRefs.end());
    auto ensure = [&](const std::string& name) {
        if (idx.count(name)) return idx[name];
        auto id = static_cast<std::uint32_t>(syms.size() / 24);
        idx[name] = id;
        addSym(strs.add(name), 1, tlsNames.count(name) ? 6 : 0, 0, 0, 0, hiddenRefs.count(name) != 0);
        return id;
    };
    std::vector<unsigned char> relaText, relaRo, relaData, relaTdata;
    auto addRela = [&](std::vector<unsigned char>& r, std::uint64_t off, std::uint32_t sym, std::uint32_t type,
                       std::int64_t addend) {
        au64(r, off);
        au64(r, (static_cast<std::uint64_t>(sym) << 32) | type);
        ai64(r, addend);
    };
    bool arm = im.arch == Arch::Arm64;
    // So the object can also go into a shared library (`-shared`, an Android .so; design note 42), two kinds of
    // reference are written the way position-independent code needs them, and work in a program just the same:
    // - to a strong global this object defines: against its section's symbol (1-3) plus its offset, so the
    //   reference is local (a global with default visibility can be preempted in a shared library, and the linker
    //   refuses a PC-relative reference to it: "recompile with -fPIC"). A weak definition stays against its name,
    //   since another object's strong one replaces it.
    // - the address of a symbol no object here defines (a C function named as a value, design note 41): loaded
    //   from the GOT, the table of addresses the dynamic loader fills in. x86-64: `lea r, [rip+s]` becomes
    //   `mov r, [rip+s@GOTPCREL]` (opcode 8D to 8B, R_X86_64_REX_GOTPCRELX 42; System V AMD64 psABI 4.4); AArch64:
    //   `adrp` + `add :lo12:` becomes `adrp :got:` + `ldr :got_lo12:` (R_AARCH64_ADR_GOT_PAGE 311 and
    //   R_AARCH64_LD64_GOT_LO12_NC 312; ELF for the Arm 64-bit Architecture 5.7.3). A linker making a program may
    //   turn them back into the direct form.
    std::map<std::string, const Image::Pub*> strong;
    for (const Image::Pub& p : im.pubs)
        if (p.global && !p.weak && p.sec >= 1 && p.sec <= 3) strong[p.name] = &p;
    for (const Fix& f : im.fixes) {
        if (f.kind == FixKind::Rel32 || isA64Local(f.kind)) continue;
        if (f.kind == FixKind::TlsIe32 || f.kind == FixKind::A64TlsIeHi21 || f.kind == FixKind::A64TlsIeLo12) {
            // Initial exec, against the symbol itself (never its section): the linker makes a GOT entry holding the
            // symbol's offset from the thread pointer, or (making a program) puts the offset into the instruction.
            // x86-64: R_X86_64_GOTTPOFF (22) on the rip-relative operand of `mov r, [rip+s@gottpoff]`.
            if (f.at < im.textEnd)
                addRela(relaText, f.at, ensure(f.target), arm ? a64RelocType(f.kind) : 22u, arm ? 0 : -4);
            continue;
        }
        if (f.kind == FixKind::SecRel32) {
            im.bad = true;
            im.why = "a COFF section-relative offset (" + f.target + ") in an ELF object";
            return {};
        }
        std::uint32_t sym = ensure(f.target);
        std::int64_t add = 0;
        auto own = strong.find(f.target);
        if (own != strong.end()) {
            sym = static_cast<std::uint32_t>(own->second->sec);
            add = static_cast<std::int64_t>(own->second->off);
        }
        // (a hidden one is in the same program or library: reached directly, as the linker resolves it there)
        bool undefined = own == strong.end() && !im.labels.count(f.target) && !hiddenRefs.count(f.target);
        if (f.kind == FixKind::Abs64) {
            std::uint32_t abs = arm ? a64RelocType(FixKind::Abs64) : 1u;
            if (f.at >= im.dataStart && f.at < im.dataEnd)
                addRela(relaData, f.at - im.dataStart, sym, abs, add);
            else if (f.at >= im.roStart && f.at < im.roEnd)
                addRela(relaRo, f.at - im.roStart, sym, abs, add);
            else if (f.at >= im.tlsStart && f.at < im.tlsEnd)
                addRela(relaTdata, f.at - im.tlsStart, sym, abs, add);
        } else if (f.at < im.textEnd) {
            if (isA64(f.kind)) {
                std::uint32_t type = a64RelocType(f.kind);
                if (undefined && f.kind == FixKind::A64AdrpHi21) {
                    type = 311;
                } else if (undefined && f.kind == FixKind::A64AddLo12 && f.at + 4 <= text.size()) {
                    std::uint32_t w = static_cast<std::uint32_t>(text[f.at]) | static_cast<std::uint32_t>(text[f.at + 1]) << 8 |
                                      static_cast<std::uint32_t>(text[f.at + 2]) << 16 |
                                      static_cast<std::uint32_t>(text[f.at + 3]) << 24;
                    if ((w & 0xFFC00000u) == 0x91000000u) {  // add xd, xn, #imm (64-bit, no shift)
                        w = 0xF9400000u | (w & 0x3FFu);         // ldr xd, [xn, #imm] (64-bit, unsigned offset)
                        for (int i = 0; i < 4; ++i) text[f.at + static_cast<std::size_t>(i)] = static_cast<unsigned char>(w >> (8 * i));
                        type = 312;
                    }
                }
                addRela(relaText, f.at, sym, type, add);
            } else {
                std::uint32_t type = f.kind == FixKind::Plt32 ? 4u : 2u;
                // lea with RIP + disp32: REX.W (48 or 4C), 8D, ModRM with mod 00 and rm 101.
                if (undefined && f.kind == FixKind::Pc32 && f.at >= 3 && text[f.at - 2] == 0x8D &&
                    (text[f.at - 1] & 0xC7) == 0x05 && (text[f.at - 3] & 0xFB) == 0x48) {
                    text[f.at - 2] = 0x8B;
                    type = 42;
                }
                addRela(relaText, f.at, sym, type, add - 4);
            }
        }
    }
    // .eh_frame's pc_begin fields: place-relative 32-bit values against the .text section symbol (index 1),
    // R_AARCH64_PREL32 (261) or R_X86_64_PC32 (2), the addend the function's offset in .text.
    std::vector<unsigned char> relaEh;
    for (const auto& ref : eh.textRefs) addRela(relaEh, ref.first, 1, arm ? 261u : 2u, static_cast<std::int64_t>(ref.second));
    StrTab sh;
    auto nText = sh.add(".text");
    auto nRo = sh.add(".rodata");
    auto nData = sh.add(".data");
    auto nRelaT = sh.add(".rela.text");
    auto nRelaR = sh.add(".rela.rodata");
    auto nRelaD = sh.add(".rela.data");
    auto nSym = sh.add(".symtab");
    auto nStr = sh.add(".strtab");
    auto nSh = sh.add(".shstrtab");
    const int nsecBase = im.noteGnuStack ? 11 : 10;
    // .eh_frame and .rela.eh_frame, then .tdata and .rela.tdata, come last
    const int nsec = nsecBase + (im.unwindTables ? 2 : 0) + (anyTls ? 2 : 0);
    auto nStack = im.noteGnuStack ? sh.add(".note.GNU-stack") : 0;
    auto nEh = im.unwindTables ? sh.add(".eh_frame") : 0;
    auto nRelaEh = im.unwindTables ? sh.add(".rela.eh_frame") : 0;
    auto nTdata = anyTls ? sh.add(".tdata") : 0;
    auto nRelaTdata = anyTls ? sh.add(".rela.tdata") : 0;
    auto align8 = [](std::size_t n) { return (n + 7) & ~std::size_t{7}; };
    std::size_t off = 64;
    auto place = [&](std::size_t n) {
        off = align8(off);
        std::size_t at = off;
        off += n;
        return at;
    };
    std::size_t oText = place(text.size());
    std::size_t oRo = place(ro.size());
    std::size_t oData = place(data.size());
    std::size_t oRelaT = place(relaText.size());
    std::size_t oRelaR = place(relaRo.size());
    std::size_t oRelaD = place(relaData.size());
    std::size_t oSym = place(syms.size());
    std::size_t oStr = place(strs.bytes.size());
    std::size_t oSh = place(sh.bytes.size());
    std::size_t oEh = place(eh.bytes.size());
    std::size_t oRelaEh = place(relaEh.size());
    std::size_t oTdata = place(tdata.size());
    std::size_t oRelaTdata = place(relaTdata.size());
    off = align8(off);
    std::size_t oShdr = off;
    std::vector<unsigned char> out(oShdr + static_cast<std::size_t>(nsec) * 64, 0);
    out[0] = 0x7f;
    out[1] = 'E';
    out[2] = 'L';
    out[3] = 'F';
    out[4] = 2;
    out[5] = 1;
    out[6] = 1;
    auto poke = [&](std::size_t at, std::uint64_t v, int n) {
        for (int i = 0; i < n; ++i) out[at + static_cast<std::size_t>(i)] = static_cast<unsigned char>((v >> (8 * i)) & 0xffu);
    };
    poke(16, 1, 2);
    poke(18, arm ? 183 : 62, 2);  // EM_AARCH64 or EM_X86_64
    poke(20, 1, 4);
    poke(40, oShdr, 8);
    poke(52, 64, 2);
    poke(58, 64, 2);
    poke(60, static_cast<std::uint64_t>(nsec), 2);
    poke(62, 9, 2);
    auto copyAt = [&](std::size_t at, const std::vector<unsigned char>& b) {
        for (std::size_t i = 0; i < b.size(); ++i) out[at + i] = b[i];
    };
    auto copyStr = [&](std::size_t at, const std::string& s) {
        for (std::size_t i = 0; i < s.size(); ++i) out[at + i] = static_cast<unsigned char>(s[i]);
    };
    copyAt(oText, text);
    copyAt(oRo, ro);
    copyAt(oData, data);
    copyAt(oRelaT, relaText);
    copyAt(oRelaR, relaRo);
    copyAt(oRelaD, relaData);
    copyAt(oSym, syms);
    copyStr(oStr, strs.bytes);
    copyStr(oSh, sh.bytes);
    copyAt(oEh, eh.bytes);
    copyAt(oRelaEh, relaEh);
    copyAt(oTdata, tdata);
    copyAt(oRelaTdata, relaTdata);
    std::vector<unsigned char> headers;
    shdr(headers, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    shdr(headers, nText, 1, 6, oText, text.size(), 0, 0, 16, 0);
    shdr(headers, nRo, 1, 2, oRo, ro.size(), 0, 0, 8, 0);
    shdr(headers, nData, 1, 3, oData, data.size(), 0, 0, 8, 0);
    shdr(headers, nRelaT, 4, 0, oRelaT, relaText.size(), 7, 1, 8, 24);
    shdr(headers, nRelaR, 4, 0, oRelaR, relaRo.size(), 7, 2, 8, 24);
    shdr(headers, nRelaD, 4, 0, oRelaD, relaData.size(), 7, 3, 8, 24);
    shdr(headers, nSym, 2, 0, oSym, syms.size(), 8, firstGlobal, 8, 24);
    shdr(headers, nStr, 3, 0, oStr, strs.bytes.size(), 0, 0, 1, 0);
    shdr(headers, nSh, 3, 0, oSh, sh.bytes.size(), 0, 0, 1, 0);
    if (im.noteGnuStack) shdr(headers, nStack, 1, 0, oSh, 0, 0, 0, 1, 0);  // SHT_PROGBITS, no flags (not SHF_EXECINSTR)
    if (im.unwindTables) {
        // SHT_X86_64_UNWIND (0x70000001, x86-64 psABI) or SHT_PROGBITS on AArch64; SHF_ALLOC: loaded with the program.
        shdr(headers, nEh, arm ? 1u : 0x70000001u, 2, oEh, eh.bytes.size(), 0, 0, 8, 0);
        shdr(headers, nRelaEh, 4, 0, oRelaEh, relaEh.size(), 7, static_cast<std::uint32_t>(nsecBase), 8, 24);
    }
    if (anyTls) {
        // SHT_PROGBITS with SHF_WRITE | SHF_ALLOC | SHF_TLS (0x403); 16-aligned, so every item keeps its alignment
        shdr(headers, nTdata, 1, 0x403, oTdata, tdata.size(), 0, 0, 16, 0);
        shdr(headers, nRelaTdata, 4, 0, oRelaTdata, relaTdata.size(), 7, static_cast<std::uint32_t>(tdataIndex), 8, 24);
    }
    for (std::size_t i = 0; i < headers.size(); ++i) out[oShdr + i] = headers[i];
    return out;
}

std::vector<unsigned char> writeElfExecutable(const std::vector<unsigned char>& payload, std::size_t entryOff,
                                              Arch arch) {
    std::uint64_t filesz = kLoadOff + payload.size();
    std::uint64_t entry = kBase + kLoadOff + entryOff;
    std::vector<unsigned char> o(kLoadOff + payload.size(), 0);
    o[0] = 0x7f;
    o[1] = 'E';
    o[2] = 'L';
    o[3] = 'F';
    o[4] = 2;
    o[5] = 1;
    o[6] = 1;
    put(o, 16, 2, 2);
    put(o, 18, arch == Arch::Arm64 ? 183 : 62, 2);  // EM_AARCH64 or EM_X86_64
    put(o, 20, 1, 4);
    put(o, 24, entry, 8);
    put(o, 32, kHeader, 8);
    put(o, 52, 64, 2);
    put(o, 54, 56, 2);
    put(o, 56, 1, 2);
    put(o, 64, 1, 4);
    put(o, 68, 7, 4);
    put(o, 72, 0, 8);
    put(o, 80, kBase, 8);
    put(o, 88, kBase, 8);
    put(o, 96, filesz, 8);
    put(o, 104, filesz, 8);
    put(o, 112, arch == Arch::Arm64 ? 0x10000 : 0x1000, 8);  // p_align: AArch64's largest page size
    for (std::size_t i = 0; i < payload.size(); ++i) o[kLoadOff + i] = payload[i];
    return o;
}

// ---- debug information (see elf.hpp)

std::uint64_t executablePayloadAddress() { return kBase + kLoadOff; }

namespace {

// An executable `o` with the section header table of `extras` added after it (see writeElfExecutable with extras).
std::vector<unsigned char> withSections(std::vector<unsigned char> o, const std::vector<ElfExtraSection>& extras) {
    if (extras.empty()) return o;
    StrTab names;
    std::vector<std::uint32_t> nameAt;
    for (const ElfExtraSection& e : extras) nameAt.push_back(names.add(e.name));
    std::uint32_t shstrName = names.add(".shstrtab");
    std::vector<std::uint64_t> offsets;
    for (const ElfExtraSection& e : extras) {
        if (e.addr != 0) {
            offsets.push_back(e.addr - kBase);  // already in the segment, which maps file offset 0 at kBase
            continue;
        }
        offsets.push_back(o.size());
        o.insert(o.end(), e.bytes.begin(), e.bytes.end());
    }
    std::uint64_t strOff = o.size();
    o.insert(o.end(), names.bytes.begin(), names.bytes.end());
    while (o.size() % 8) o.push_back(0);
    std::uint64_t shoff = o.size();
    std::vector<unsigned char> headers;
    shdr(headers, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    for (std::size_t i = 0; i < extras.size(); ++i) {
        const ElfExtraSection& e = extras[i];
        std::uint32_t link = 0;
        for (std::size_t k = 0; k < extras.size() && !e.link.empty(); ++k)
            if (extras[k].name == e.link) link = static_cast<std::uint32_t>(k + 1);
        if (e.addr != 0) shdr(headers, nameAt[i], e.type, e.flags, offsets[i], e.size, link, e.info, 4, e.entsize, e.addr);
        else shdr(headers, nameAt[i], e.type, 0, offsets[i], e.bytes.size(), 0, 0, 1, 0);           // not allocated
    }
    shdr(headers, shstrName, 3, 0, strOff, names.bytes.size(), 0, 0, 1, 0);              // SHT_STRTAB
    o.insert(o.end(), headers.begin(), headers.end());
    put(o, 40, shoff, 8);                // e_shoff
    put(o, 58, 64, 2);                   // e_shentsize
    put(o, 60, extras.size() + 2, 2);    // e_shnum
    put(o, 62, extras.size() + 1, 2);    // e_shstrndx
    return o;
}

}  // namespace

std::vector<unsigned char> writeElfExecutable(const std::vector<unsigned char>& payload, std::size_t entryOff,
                                              const std::vector<ElfExtraSection>& extras, Arch arch) {
    return withSections(writeElfExecutable(payload, entryOff, arch), extras);
}

std::vector<unsigned char> writeElfExecutable(const Image& im, std::size_t entryOff, std::size_t codeEnd,
                                              const std::vector<std::string>& files, const ExecutableOptions& options) {
    std::vector<ElfExtraSection> extras;
    if (options.debugLine && !im.lines.empty()) {
        ElfExtraSection s;
        s.name = ".debug_line";
        s.bytes = writeDebugLine(im.lines, files, codeEnd, executablePayloadAddress());
        extras.push_back(std::move(s));
    }
    if (options.debugLine && !im.lines.empty() && !im.debugFuncs.empty()) {
        // the types, functions and variables (obj/debug_info.hpp); their compile unit names .debug_line at offset 0
        DebugInfoSections d = writeDebugInfo(im, files, codeEnd, executablePayloadAddress());
        ElfExtraSection a, i;
        a.name = ".debug_abbrev";
        a.bytes = std::move(d.abbrev);
        i.name = ".debug_info";
        i.bytes = std::move(d.info);
        extras.push_back(std::move(a));
        extras.push_back(std::move(i));
        if (!d.loclists.empty()) {
            ElfExtraSection l;
            l.name = ".debug_loclists";
            l.bytes = std::move(d.loclists);
            extras.push_back(std::move(l));
        }
    }
    const bool hosted = !options.needed.empty();
    EhFrame eh;
    // Every loaded byte in a section: `strip` and objcopy keep a segment's bytes only where a section covers them (they
    // wrote zeros over the code of a program whose code and data had none, and it crashed at its start).
    {
        ElfExtraSection text, data;
        text.name = ".text";
        text.addr = executablePayloadAddress();
        text.size = codeEnd;
        text.flags = 6;  // SHF_ALLOC | SHF_EXECINSTR
        data.name = ".data";
        data.addr = executablePayloadAddress() + codeEnd;
        data.size = im.bytes.size() - codeEnd;
        data.flags = 3;  // SHF_ALLOC | SHF_WRITE (read-only data, the trace table and a hosted program's slots too)
        extras.insert(extras.begin(), data);
        extras.insert(extras.begin(), text);
    }
    const bool unwind = options.unwindTables && !im.frames.empty() && (eh = ehFrame(im)).error.empty();
    if (!unwind && !hosted) return writeElfExecutable(im.bytes, entryOff, extras, im.arch);
    // The loaded tail after the code and data, then the program header table at its end (e_phoff points at it; it is
    // loaded, so AT_PHDR is the address of a mapped table). The code's addresses do not change: the payload still
    // starts at executablePayloadAddress(), and the one PT_LOAD written at kHeader is copied to the new table.
    const std::uint64_t base = executablePayloadAddress();
    std::vector<unsigned char> payload = im.bytes;
    struct Phdr {
        std::uint32_t type, flags;
        std::size_t off, size;
        std::uint64_t align;
    };
    std::vector<Phdr> before, after;  // around the PT_LOAD: PT_PHDR and PT_INTERP must come before it (gABI)
    if (unwind) {
        // .eh_frame (its pc_begin fields resolved here, 4-byte place-relative), the 4-byte zero terminator that ends the
        // section, then .eh_frame_hdr.
        while (payload.size() % 8) payload.push_back(0);
        const std::size_t ehOff = payload.size();
        payload.insert(payload.end(), eh.bytes.begin(), eh.bytes.end());
        for (const auto& ref : eh.textRefs) {
            std::int64_t v = static_cast<std::int64_t>(ref.second) - static_cast<std::int64_t>(ehOff + ref.first);
            put(payload, ehOff + ref.first, static_cast<std::uint64_t>(v), 4);
        }
        au32(payload, 0);
        const std::size_t ehSize = payload.size() - ehOff;
        // .eh_frame_hdr (Linux Standard Base Core, ".eh_frame_hdr"): version 1; eh_frame_ptr pc-relative sdata4 (0x1b);
        // fde_count udata4 (0x03); the table data-relative sdata4 (0x3b, from the start of .eh_frame_hdr): one
        // (initial location, FDE address) pair per FDE, sorted by initial location.
        const std::size_t hdrOff = payload.size();
        std::vector<std::pair<std::int64_t, std::int64_t>> table;
        for (const auto& ref : eh.textRefs)  // an FDE starts 8 bytes before its pc_begin (length, CIE pointer)
            table.push_back({static_cast<std::int64_t>(ref.second) - static_cast<std::int64_t>(hdrOff),
                             static_cast<std::int64_t>(ehOff + ref.first - 8) - static_cast<std::int64_t>(hdrOff)});
        std::sort(table.begin(), table.end());
        payload.push_back(1);
        payload.push_back(0x1b);
        payload.push_back(0x03);
        payload.push_back(0x3b);
        ai32(payload, static_cast<std::int64_t>(ehOff) - static_cast<std::int64_t>(hdrOff + 4));
        au32(payload, static_cast<std::uint32_t>(table.size()));
        for (const auto& t : table) {
            ai32(payload, t.first);
            ai32(payload, t.second);
        }
        const std::size_t hdrSize = payload.size() - hdrOff;
        after.push_back({0x6474e550u, 4, hdrOff, hdrSize, 4});  // PT_GNU_EH_FRAME, read only
        ElfExtraSection ehs;
        ehs.name = ".eh_frame";
        ehs.addr = base + ehOff;
        ehs.size = ehSize;
        ehs.type = im.arch == Arch::Arm64 ? 1u : 0x70000001u;  // SHT_X86_64_UNWIND on x86-64 (psABI), PROGBITS on AArch64
        ElfExtraSection hdr;
        hdr.name = ".eh_frame_hdr";
        hdr.addr = base + hdrOff;
        hdr.size = hdrSize;
        extras.push_back(ehs);
        extras.push_back(hdr);
    }
    if (hosted) {
        // A dynamically linked program (System V gABI chapter 5, "Program Loading and Dynamic Linking"; x86-64 psABI
        // 4.4 and 5.2): the interpreter's path (PT_INTERP), the dynamic symbols of the imported C functions (undefined,
        // global functions), their string table with the needed libraries' names, an empty symbol hash table (the
        // program defines nothing for others: one bucket, no chain), one R_X86_64_GLOB_DAT (6) relocation per slot of
        // Image::imports, and the dynamic section. Everything is bound when the program is loaded (DF_BIND_NOW, DF_1_NOW),
        // so a function no library has stops the program before it starts, with the loader's message.
        auto align8 = [&] {
            while (payload.size() % 8) payload.push_back(0);
        };
        const std::size_t interpOff = payload.size();
        payload.insert(payload.end(), options.interpreter.begin(), options.interpreter.end());
        payload.push_back(0);
        const std::size_t interpSize = payload.size() - interpOff;
        StrTab dynstr;
        std::vector<std::uint32_t> neededAt, symName;
        for (const std::string& n : options.needed) neededAt.push_back(dynstr.add(n));
        for (const auto& imp : im.imports) symName.push_back(dynstr.add(imp.first));
        align8();
        const std::size_t strOff = payload.size();
        payload.insert(payload.end(), dynstr.bytes.begin(), dynstr.bytes.end());
        align8();
        const std::size_t symOff = payload.size();
        payload.resize(payload.size() + 24, 0);  // symbol 0
        for (std::uint32_t name : symName) {
            au32(payload, name);
            payload.push_back(0x12);  // STB_GLOBAL, STT_FUNC
            payload.push_back(0);     // STV_DEFAULT
            payload.push_back(0);     // SHN_UNDEF
            payload.push_back(0);
            au64(payload, 0);
            au64(payload, 0);
        }
        const std::size_t hashOff = payload.size();
        const std::uint32_t nsyms = static_cast<std::uint32_t>(im.imports.size() + 1);
        au32(payload, 1);      // nbucket
        au32(payload, nsyms);  // nchain
        au32(payload, 0);      // bucket[0]: empty
        for (std::uint32_t i = 0; i < nsyms; ++i) au32(payload, 0);
        align8();
        const std::size_t relaOff = payload.size();
        for (std::size_t i = 0; i < im.imports.size(); ++i) {
            au64(payload, base + im.imports[i].second);
            au64(payload, (static_cast<std::uint64_t>(i + 1) << 32) | 6u);
            au64(payload, 0);
        }
        const std::size_t relaSize = payload.size() - relaOff;
        const std::size_t dynOff = payload.size();
        auto dyn = [&](std::uint64_t tag, std::uint64_t v) {
            au64(payload, tag);
            au64(payload, v);
        };
        for (std::uint32_t at : neededAt) dyn(1, at);  // DT_NEEDED
        dyn(4, base + hashOff);                         // DT_HASH
        dyn(5, base + strOff);                          // DT_STRTAB
        dyn(6, base + symOff);                          // DT_SYMTAB
        dyn(10, dynstr.bytes.size());                   // DT_STRSZ
        dyn(11, 24);                                    // DT_SYMENT
        if (relaSize) {
            dyn(7, base + relaOff);  // DT_RELA
            dyn(8, relaSize);        // DT_RELASZ
            dyn(9, 24);              // DT_RELAENT
        }
        dyn(21, 0);           // DT_DEBUG: a debugger finds the loader's list of libraries through it
        dyn(30, 8);           // DT_FLAGS: DF_BIND_NOW
        dyn(0x6ffffffb, 1);   // DT_FLAGS_1: DF_1_NOW
        dyn(0, 0);            // DT_NULL
        const std::size_t dynSize = payload.size() - dynOff;
        before.push_back({3, 4, interpOff, interpSize, 1});   // PT_INTERP
        after.insert(after.begin(), Phdr{2, 6, dynOff, dynSize, 8});  // PT_DYNAMIC
        after.push_back({0x6474e551u, 6, 0, 0, 16});           // PT_GNU_STACK: the stack is not executable
        ElfExtraSection is, ds;
        is.name = ".interp";
        is.addr = base + interpOff;
        is.size = interpSize;
        ds.name = ".dynamic";
        ds.addr = base + dynOff;
        ds.size = dynSize;
        ds.type = 6;  // SHT_DYNAMIC
        ds.flags = 3;
        ds.link = ".dynstr";
        ds.entsize = 16;
        ElfExtraSection str, sym, hash, rela;
        str.name = ".dynstr";
        str.addr = base + strOff;
        str.size = dynstr.bytes.size();
        str.type = 3;  // SHT_STRTAB
        sym.name = ".dynsym";
        sym.addr = base + symOff;
        sym.size = 24 * static_cast<std::uint64_t>(nsyms);
        sym.type = 11;  // SHT_DYNSYM; sh_info: the first global symbol
        sym.link = ".dynstr";
        sym.info = 1;
        sym.entsize = 24;
        hash.name = ".hash";
        hash.addr = base + hashOff;
        hash.size = 4 * (3 + static_cast<std::uint64_t>(nsyms));
        hash.type = 5;  // SHT_HASH
        hash.link = ".dynsym";
        hash.entsize = 4;
        extras.push_back(is);
        extras.push_back(str);
        extras.push_back(sym);
        extras.push_back(hash);
        if (relaSize) {
            rela.name = ".rela.dyn";
            rela.addr = base + relaOff;
            rela.size = relaSize;
            rela.type = 4;  // SHT_RELA
            rela.link = ".dynsym";
            rela.entsize = 24;
            rela.flags = 2;
            extras.push_back(rela);
        }
        extras.push_back(ds);
    }
    while (payload.size() % 8) payload.push_back(0);
    const std::size_t count = before.size() + after.size() + 1 + (hosted ? 1 : 0);
    // the table right after the ELF header (kPhdrRoom); its offsets below are file offsets
    const auto fileOff = [&](std::size_t payloadOff) { return kLoadOff + payloadOff; };
    if (hosted) before.insert(before.begin(), Phdr{6, 4, 0, count * kPhdr, 8});  // PT_PHDR: the table itself
    std::vector<unsigned char> o = writeElfExecutable(payload, entryOff, std::vector<ElfExtraSection>(), im.arch);
    std::size_t at = kHeader;
    auto phdr = [&](const Phdr& p) {
        const bool stack = p.type == 0x6474e551u;
        const bool table = p.type == 6;
        const std::uint64_t off = stack ? 0 : table ? kHeader : fileOff(p.off);
        put(o, at, p.type, 4);
        put(o, at + 4, p.flags, 4);
        put(o, at + 8, off, 8);
        put(o, at + 16, stack ? 0 : kBase + off, 8);
        put(o, at + 24, stack ? 0 : kBase + off, 8);
        put(o, at + 32, p.size, 8);
        put(o, at + 40, p.size, 8);
        put(o, at + 48, p.align, 8);
        at += kPhdr;
    };
    std::vector<unsigned char> load(o.begin() + kHeader, o.begin() + kHeader + kPhdr);  // the PT_LOAD, covering the tail
    for (const Phdr& p : before) phdr(p);
    for (std::size_t i = 0; i < kPhdr; ++i) o[at + i] = load[i];
    at += kPhdr;
    for (const Phdr& p : after) phdr(p);
    put(o, 56, count, 2);  // e_phnum (e_phoff stays kHeader)
    return withSections(std::move(o), extras);
}

namespace {

void uleb(std::vector<unsigned char>& o, std::uint64_t v) {
    do {
        unsigned char c = v & 0x7f;
        v >>= 7;
        if (v) c |= 0x80;
        o.push_back(c);
    } while (v);
}

void sleb(std::vector<unsigned char>& o, std::int64_t v) {
    bool more = true;
    while (more) {
        unsigned char c = v & 0x7f;
        v >>= 7;  // arithmetic shift
        if ((v == 0 && !(c & 0x40)) || (v == -1 && (c & 0x40))) more = false;
        else c |= 0x80;
        o.push_back(c);
    }
}

void put32(std::vector<unsigned char>& o, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) o[at + static_cast<std::size_t>(i)] = static_cast<unsigned char>((v >> (8 * i)) & 0xff);
}

}  // namespace

std::vector<unsigned char> writeDebugLine(const std::vector<Image::LineRow>& rows, const std::vector<std::string>& files,
                                          std::size_t codeEnd, std::uint64_t payloadAddress) {
    std::vector<unsigned char> o;
    for (int i = 0; i < 4; ++i) o.push_back(0);  // unit_length, filled in at the end
    o.push_back(5);                              // version
    o.push_back(0);
    o.push_back(8);                              // address_size
    o.push_back(0);                              // segment_selector_size
    std::size_t headerLengthAt = o.size();
    for (int i = 0; i < 4; ++i) o.push_back(0);  // header_length, filled in below
    std::size_t afterHeaderLength = o.size();
    o.push_back(1);                              // minimum_instruction_length
    o.push_back(1);                              // maximum_operations_per_instruction
    o.push_back(1);                              // default_is_stmt
    const int lineBase = -5, lineRange = 14, opcodeBase = 13;
    o.push_back(static_cast<unsigned char>(lineBase));
    o.push_back(static_cast<unsigned char>(lineRange));
    o.push_back(static_cast<unsigned char>(opcodeBase));
    // standard_opcode_lengths for opcodes 1..12: copy 0, advance_pc 1, advance_line 1, set_file 1, set_column 1,
    // negate_stmt 0, set_basic_block 0, const_add_pc 0, fixed_advance_pc 1, prologue_end 0, epilogue_begin 0, set_isa 1
    static const unsigned char lengths[12] = {0, 1, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1};
    for (unsigned char n : lengths) o.push_back(n);
    // directory table: one format (DW_LNCT_path 1, DW_FORM_string 0x08), one directory "."
    o.push_back(1);
    uleb(o, 1);
    uleb(o, 0x08);
    uleb(o, 1);
    o.push_back('.');
    o.push_back(0);
    // file table: formats (DW_LNCT_path, DW_FORM_string), (DW_LNCT_directory_index 2, DW_FORM_udata 0x0f)
    o.push_back(2);
    uleb(o, 1);
    uleb(o, 0x08);
    uleb(o, 2);
    uleb(o, 0x0f);
    uleb(o, files.size());
    for (const std::string& f : files) {
        for (char ch : f) o.push_back(static_cast<unsigned char>(ch));
        o.push_back(0);
        uleb(o, 0);
    }
    put32(o, headerLengthAt, static_cast<std::uint32_t>(o.size() - afterHeaderLength));
    // the program
    std::uint64_t address = 0;
    std::int64_t line = 1;
    std::uint64_t file = 1, column = 0;
    bool first = true;
    for (const Image::LineRow& r : rows) {
        std::uint64_t at = payloadAddress + r.addr;
        if (first) {
            o.push_back(0);  // DW_LNE_set_address
            uleb(o, 9);
            o.push_back(2);
            for (int i = 0; i < 8; ++i) o.push_back(static_cast<unsigned char>((at >> (8 * i)) & 0xff));
            address = at;
            first = false;
        } else if (at != address) {
            o.push_back(2);  // DW_LNS_advance_pc
            uleb(o, at - address);
            address = at;
        }
        if (static_cast<std::uint64_t>(r.file) != file) {
            o.push_back(4);  // DW_LNS_set_file
            uleb(o, static_cast<std::uint64_t>(r.file));
            file = static_cast<std::uint64_t>(r.file);
        }
        if (r.line != line) {
            o.push_back(3);  // DW_LNS_advance_line
            sleb(o, static_cast<std::int64_t>(r.line) - line);
            line = r.line;
        }
        if (static_cast<std::uint64_t>(r.col) != column) {
            o.push_back(5);  // DW_LNS_set_column
            uleb(o, static_cast<std::uint64_t>(r.col));
            column = static_cast<std::uint64_t>(r.col);
        }
        o.push_back(1);  // DW_LNS_copy: append a row
    }
    std::uint64_t end = payloadAddress + codeEnd;
    if (first) {
        o.push_back(0);
        uleb(o, 9);
        o.push_back(2);
        for (int i = 0; i < 8; ++i) o.push_back(static_cast<unsigned char>((end >> (8 * i)) & 0xff));
    } else if (end != address) {
        o.push_back(2);
        uleb(o, end - address);
    }
    o.push_back(0);  // DW_LNE_end_sequence
    uleb(o, 1);
    o.push_back(1);
    put32(o, 0, static_cast<std::uint32_t>(o.size() - 4));
    return o;
}

}  // namespace okaycodegen
