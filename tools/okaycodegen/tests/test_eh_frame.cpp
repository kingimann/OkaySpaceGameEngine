// Unwind tables of ELF objects (obj/eh_frame.hpp) and the AAPCS64 edge stubs (arm64/c_edge.hpp), design note 37.
// Every expected byte here was worked out by hand:
//  - the CIE and FDE layout, the DW_CFA_* instruction bytes and their factored operands from the DWARF 5 standard
//    (6.4.1 and 6.4.2, table 7.29: advance_loc 0x40|delta, offset 0x80|reg + ULEB, restore 0xC0|reg, def_cfa 0x0C,
//    def_cfa_register 0x0D, def_cfa_offset 0x0E, offset_extended 0x05, restore_extended 0x06, offset_extended_sf 0x11),
//    the "zR" augmentation and pointer encoding 0x1B from the LSB's .eh_frame section;
//  - DWARF register numbers from the System V AMD64 psABI 3.6 (rbx 3, rbp 6, rsp 7, return address 16) and "DWARF for
//    the Arm 64-bit Architecture" (x19 19, x29 29, x30 30, sp 31, v8 72);
//  - the A64 encodings of the stubs from the Arm Architecture Reference Manual (STP/LDP pre/post-index, LDR/STR unsigned
//    offset, SIMD&FP LDR/STR, BL, RET);
//  - the relocation types from the x86-64 psABI (R_X86_64_PC32 2) and "ELF for the Arm 64-bit Architecture"
//    (R_AARCH64_PREL32 261, R_AARCH64_CALL26 283).
// Our own code.
#include "check.hpp"

#include "arm64/c_edge.hpp"
#include "arm64/encode.hpp"
#include "arm64/linux_elf.hpp"
#include "ir/build.hpp"
#include "obj/eh_frame.hpp"
#include "x64/encode.hpp"
#include "x64/linux_elf.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace {

using namespace okaycodegen;
using okaycodegen_test::check;
using okaycodegen_test::checkBytes;
using Bytes = std::vector<unsigned char>;
using Step = Image::FrameStep;

std::uint64_t rd(const Bytes& b, std::size_t at, int n) {
    std::uint64_t v = 0;
    if (at + static_cast<std::size_t>(n) > b.size()) return 0;
    for (int i = n - 1; i >= 0; --i) v = (v << 8) | b[at + static_cast<std::size_t>(i)];
    return v;
}

Bytes slice(const Bytes& b, std::size_t at, std::size_t n) {
    if (at + n > b.size()) return {};
    return Bytes(b.begin() + static_cast<std::ptrdiff_t>(at), b.begin() + static_cast<std::ptrdiff_t>(at + n));
}

Bytes words(const std::vector<std::uint32_t>& ws) {
    Bytes b;
    for (std::uint32_t w : ws)
        for (int i = 0; i < 4; ++i) b.push_back(static_cast<unsigned char>(w >> (8 * i)));
    return b;
}

const Bytes kCieX64 = {0x14, 0, 0, 0, 0, 0, 0, 0, 1, 'z', 'R', 0, 0x01, 0x78, 0x10, 0x01, 0x1B, 0x0C, 0x07, 0x08,
                       0x90, 0x01, 0, 0};
const Bytes kCieA64 = {0x14, 0, 0, 0, 0, 0, 0, 0, 1, 'z', 'R', 0, 0x04, 0x78, 0x1E, 0x01, 0x1B, 0x0C, 0x1F, 0x00,
                       0, 0, 0, 0};

// x86-64: push rbp (ends 0x11), mov rbp, rsp (ends 0x14), sub rsp, 0x20 (ends 0x18), mov [rbp - 8], rbx = rsp + 0x18
// (ends 0x1c), ..., pop rbp (ends 0x2f), ret (0x2f-0x30). The whole prologue is 8 + 8 + 0x20 = 48 bytes deep, so rbx is
// at CFA + 0x18 - 48 = CFA - 24 (factored 3).
void x64Frame() {
    Image im;
    Image::Frame f;
    f.start = 0x10;
    f.prolog.push_back({Step::Push, 0x11, x64::Rbp, 0});
    f.prolog.push_back({Step::Alloc, 0x18, 0, 0x20});
    f.prolog.push_back({Step::SaveGp, 0x1c, x64::Rbx, 0x18});
    f.prologEnd = 0x1c;
    f.frameReg = x64::Rbp;
    f.frameRegAt = 0x14;
    f.epilog = 0x2f;
    f.end = 0x30;
    im.frames.push_back(f);
    EhFrame eh = ehFrame(im);
    check("x64 cfi: no error", eh.error.empty(), eh.error);
    checkBytes("x64 cfi: CIE", slice(eh.bytes, 0, 24), kCieX64);
    const Bytes fde = {0x24, 0, 0, 0, 0x1C, 0, 0, 0, 0, 0, 0, 0, 0x20, 0, 0, 0, 0x00,
                       0x41, 0x0E, 0x10, 0x86, 0x02,        // at 0x11: CFA = rsp + 16, rbp at CFA - 16
                       0x43, 0x0D, 0x06,                    // at 0x14: CFA = rbp + 16
                       0x48, 0x83, 0x03,                    // at 0x1c: rbx at CFA - 24 (the allocation adds no rule)
                       0x53, 0x0C, 0x07, 0x08, 0xC6, 0xC3,  // at 0x2f: CFA = rsp + 8, rbp and rbx restored
                       0, 0, 0, 0, 0, 0};
    checkBytes("x64 cfi: FDE", slice(eh.bytes, 24, fde.size()), fde);
    check("x64 cfi: size", eh.bytes.size() == 24 + fde.size());
    check("x64 cfi: pc_begin reference", eh.textRefs.size() == 1 && eh.textRefs[0].first == 32 && eh.textRefs[0].second == 0x10);
    check("x64 cfi: register numbers", dwarfRegister(Arch::X64, x64::Rsi, false) == 4 &&
                                           dwarfRegister(Arch::X64, x64::Rdi, false) == 5 &&
                                           dwarfRegister(Arch::X64, x64::R12, false) == 12 &&
                                           dwarfRegister(Arch::X64, 6, true) == 23);
}

// A frame without a frame register (a Windows adapter's shape): the CFA follows the stack pointer, and a stretch with
// 0x10 bytes of stack arguments moves it for that stretch only.
void x64FrameNoFp() {
    Image im;
    Image::Frame f;
    f.start = 0;
    f.prolog.push_back({Step::Alloc, 4, 0, 0x28});
    f.prologEnd = 4;
    f.adjusts.push_back({0x10, 0x20, 0x10});
    f.end = 0x30;
    im.frames.push_back(f);
    EhFrame eh = ehFrame(im);
    const Bytes fde = {0x1C, 0, 0, 0, 0x1C, 0, 0, 0, 0, 0, 0, 0, 0x30, 0, 0, 0, 0x00,
                       0x44, 0x0E, 0x30,  // at 4: CFA = rsp + 0x30
                       0x4C, 0x0E, 0x40,  // at 0x10: + 0x10
                       0x50, 0x0E, 0x30,  // at 0x20: back
                       0, 0, 0, 0, 0, 0};
    checkBytes("x64 cfi: stretch FDE", slice(eh.bytes, 24, fde.size()), fde);
}

// AArch64: stp x29, x30, [sp, #-16]! (ends 0x44), mov x29, sp (ends 0x48), sub sp, sp, #0x30 (ends 0x4c),
// str x19, [x29, #-8] (ends 0x50), str d8, [x29, #-16] (ends 0x54), ..., ldp x29, x30, [sp], #16 (ends 0x7c), ret. The
// prologue is 16 + 0x30 = 64 bytes deep: x29 at CFA - 16, x30 at CFA - 8, x19 at 0x28 - 64 = CFA - 24, v8 (72) at
// 0x20 - 64 = CFA - 32 (offset_extended: 72 does not fit the 6 bits of DW_CFA_offset).
void a64Frame() {
    Image im;
    im.arch = Arch::Arm64;
    Image::Frame f;
    f.start = 0x40;
    f.prolog.push_back({Step::Alloc, 0x44, 0, 16});
    f.prolog.push_back({Step::SaveGp, 0x44, arm64::X29, 0x30});
    f.prolog.push_back({Step::SaveGp, 0x44, arm64::X30, 0x38});
    f.prolog.push_back({Step::Alloc, 0x4c, 0, 0x30});
    f.prolog.push_back({Step::SaveGp, 0x50, arm64::X19, 0x28});
    f.prolog.push_back({Step::SaveXmm, 0x54, 8, 0x20});
    f.prologEnd = 0x54;
    f.frameReg = arm64::X29;
    f.frameRegAt = 0x48;
    f.epilog = 0x7c;
    f.end = 0x80;
    im.frames.push_back(f);
    EhFrame eh = ehFrame(im);
    check("a64 cfi: no error", eh.error.empty(), eh.error);
    checkBytes("a64 cfi: CIE", slice(eh.bytes, 0, 24), kCieA64);
    const Bytes fde = {0x2C, 0, 0, 0, 0x1C, 0, 0, 0, 0, 0, 0, 0, 0x40, 0, 0, 0, 0x00,
                       0x41, 0x0E, 0x10, 0x9D, 0x02, 0x9E, 0x01,                    // at 0x44
                       0x41, 0x0D, 0x1D,                                            // at 0x48: CFA = x29 + 16
                       0x42, 0x93, 0x03,                                            // at 0x50: x19
                       0x41, 0x05, 0x48, 0x04,                                      // at 0x54: v8
                       0x4A, 0x0C, 0x1F, 0x00, 0xDD, 0xDE, 0xD3, 0x06, 0x48,        // at 0x7c: entry rule, restores
                       0, 0, 0, 0, 0};
    checkBytes("a64 cfi: FDE", slice(eh.bytes, 24, fde.size()), fde);
    check("a64 cfi: pc_begin reference", eh.textRefs.size() == 1 && eh.textRefs[0].first == 32 && eh.textRefs[0].second == 0x40);
}

// The export stub of `vec` (an HFA of three floats) and the extern stub of `pair` (an HFA of two doubles, two stack words
// before the stub's own two).
void edgeStubs() {
    Image im;
    im.arch = Arch::Arm64;
    arm64::CEdge ex;
    ex.kind = arm64::CEdge::Export;
    ex.name = "vec";
    ex.other = "body";
    ex.hfaMembers = 3;
    ex.hfaWidth = 4;
    arm64::writeCEdge(im, ex);
    // stp x8, x30, [sp, #-48]!: A9800000 | imm7 (-6 = 0x7A) << 15 | Rt2 30 << 10 | Rn 31 << 5 | Rt 8; bl (0, a
    // relocation); ldr s0..s2, [sp, #16 + 4k]: BD400000 | (imm12 = offset / 4) << 10 | 31 << 5 | k; ldp x8, x30, [sp], #48:
    // A8C00000 | 6 << 15 | 30 << 10 | 31 << 5 | 8; ret: D65F03C0.
    checkBytes("stub: export bytes", im.bytes,
               words({0xA9BD7BE8u, 0x94000000u, 0xBD4013E0u, 0xBD4017E1u, 0xBD401BE2u, 0xA8C37BE8u, 0xD65F03C0u}));
    check("stub: export call fix", im.fixes.size() == 1 && im.fixes[0].kind == FixKind::A64Call26 && im.fixes[0].at == 4 &&
                                       im.fixes[0].target == "body");
    check("stub: export symbol", im.pubs.size() == 1 && im.pubs[0].name == "vec" && im.pubs[0].global &&
                                     im.pubs[0].size == 28 && im.labels["vec"] == 0);
    const std::size_t at = im.bytes.size();
    arm64::CEdge cx;
    cx.kind = arm64::CEdge::Extern;
    cx.name = "pair";
    cx.other = std::string(arm64::kExternEdgePrefix) + "pair";
    cx.hfaMembers = 2;
    cx.hfaWidth = 8;
    cx.stackWords = 2;
    arm64::writeCEdge(im, cx);
    // str x30, [sp, #24]: F9000000 | 3 << 10 | 31 << 5 | 30; ldr x8, [sp, #16]: F9400000 | 2 << 10 | 31 << 5 | 8; bl;
    // ldr x30, [sp, #24]; ldr x16, [sp, #16]; str d0, [x16]: FD000000 | 16 << 5; str d1, [x16, #8]: | 1 << 10 | 1; ret.
    checkBytes("stub: extern bytes", slice(im.bytes, at, im.bytes.size() - at),
               words({0xF9000FFEu, 0xF9400BE8u, 0x94000000u, 0xF9400FFEu, 0xF9400BF0u, 0xFD000200u, 0xFD000601u,
                      0xD65F03C0u}));
    check("stub: extern call fix", im.fixes.size() == 2 && im.fixes[1].at == at + 8 && im.fixes[1].target == "pair");
    check("stub: extern symbol local", im.pubs.size() == 2 && !im.pubs[1].global && im.pubs[1].name == "__okay_ccall.pair");
    EhFrame eh = ehFrame(im);
    check("stub cfi: no error", eh.error.empty(), eh.error);
    // Export: at 4, CFA = sp + 48 and x30 at 8 - 48 = CFA - 40 (factored 5); at 24 (after the ldp) the entry rule.
    const Bytes fde1 = {0x1C, 0, 0, 0, 0x1C, 0, 0, 0, 0, 0, 0, 0, 28, 0, 0, 0, 0x00,
                        0x41, 0x0E, 0x30, 0x9E, 0x05, 0x45, 0x0C, 0x1F, 0x00, 0xDE, 0, 0, 0, 0, 0};
    checkBytes("stub cfi: export FDE", slice(eh.bytes, 24, fde1.size()), fde1);
    // Extern: the stack pointer never moves; at 4, x30 at CFA + 24 (offset_extended_sf, factored -3 = SLEB 0x7D); at 16
    // (after x30 is loaded back) the entry rule.
    const std::size_t at2 = 24 + fde1.size();
    const Bytes fde2 = {0x1C, 0, 0, 0, static_cast<unsigned char>(at2 + 4), 0, 0, 0, 0, 0, 0, 0, 32, 0, 0, 0, 0x00,
                        0x41, 0x11, 0x1E, 0x7D, 0x43, 0x0C, 0x1F, 0x00, 0xDE, 0, 0, 0, 0, 0, 0};
    checkBytes("stub cfi: extern FDE", slice(eh.bytes, at2, fde2.size()), fde2);
    check("stub cfi: references", eh.textRefs.size() == 2 && eh.textRefs[1].first == at2 + 8 && eh.textRefs[1].second == at);
}

// One section of an ELF64 object by name: its offset, size and index (0 when missing).
struct Sec {
    std::size_t off = 0, size = 0, index = 0;
    std::uint32_t type = 0, link = 0, info = 0;
    std::uint64_t flags = 0;
};
Sec section(const Bytes& o, const std::string& name) {
    const std::size_t shoff = rd(o, 40, 8), shnum = rd(o, 60, 2), shstr = rd(o, 62, 2);
    const std::size_t strOff = rd(o, shoff + 64 * shstr + 24, 8);
    for (std::size_t i = 0; i < shnum; ++i) {
        const std::size_t h = shoff + 64 * i;
        std::string n;
        for (std::size_t at = strOff + rd(o, h, 4); at < o.size() && o[at]; ++at) n.push_back(static_cast<char>(o[at]));
        if (n != name) continue;
        Sec s;
        s.index = i;
        s.type = static_cast<std::uint32_t>(rd(o, h + 4, 4));
        s.flags = rd(o, h + 8, 8);
        s.off = rd(o, h + 24, 8);
        s.size = rd(o, h + 32, 8);
        s.link = static_cast<std::uint32_t>(rd(o, h + 40, 4));
        s.info = static_cast<std::uint32_t>(rd(o, h + 44, 4));
        return s;
    }
    return Sec();
}

// Two functions (f calls g); both machines' objects with unwind tables: .eh_frame (SHF_ALLOC; SHT_X86_64_UNWIND on
// x86-64, SHT_PROGBITS on AArch64) and .rela.eh_frame with one place-relative relocation per function, against the .text
// section symbol (1), the addend the function's offset.
void objects() {
    using namespace build;
    Module m;
    m.funcs.push_back(func("g", 1, {block("entry", {ret(v(0))})}));
    m.funcs.push_back(func("f", 1, {block("entry", {call("g", 1, {v(0)}), ret(v(1))})}));
    for (int arch = 0; arch < 2; ++arch) {
        const bool a64 = arch == 1;
        const std::string tag = a64 ? "a64 object: " : "x64 object: ";
        ObjectOptions oo;
        oo.unwindTables = true;
        std::string error;
        Bytes o = a64 ? arm64::elfObject(m, error, oo, {}) : x64::elfObject(m, error, oo);
        check(tag + "written", !o.empty(), error);
        if (o.empty()) continue;
        Sec eh = section(o, ".eh_frame"), rela = section(o, ".rela.eh_frame");
        check(tag + ".eh_frame", eh.index != 0 && eh.flags == 2 && eh.type == (a64 ? 1u : 0x70000001u));
        check(tag + ".rela.eh_frame", rela.index != 0 && rela.type == 4 && rela.info == eh.index && rela.size == 2 * 24);
        checkBytes(tag + "CIE", slice(o, eh.off, 24), a64 ? kCieA64 : kCieX64);
        // The first FDE starts at 24; its pc_begin at 32 points at g (offset 0); the second's at f.
        const std::size_t fde2 = 24 + 4 + rd(o, eh.off + 24, 4);
        check(tag + "relocation 1", rd(o, rela.off, 8) == 32 && rd(o, rela.off + 8, 8) == ((1ull << 32) | (a64 ? 261u : 2u)) &&
                                        rd(o, rela.off + 16, 8) == 0);
        check(tag + "relocation 2", rd(o, rela.off + 24, 8) == fde2 + 8 && (rd(o, rela.off + 32, 8) & 0xffffffffu) == (a64 ? 261u : 2u) &&
                                        rd(o, rela.off + 40, 8) == rd(o, eh.off + 24 + 12, 4));
        // Without the option, no .eh_frame (okay-cc's objects keep their bytes).
        Bytes plain = a64 ? arm64::elfObject(m, error) : x64::elfObject(m, error);
        check(tag + "off by default", section(plain, ".eh_frame").index == 0);
    }
    // An AArch64 object with an export stub: the stub's symbol is global, the body local, the call a CALL26 relocation.
    Module e;
    Function body = func("__okay_cbody.big", 0, {block("entry", {ret(Operand::none())})});
    body.localSym = true;
    e.funcs.push_back(body);
    arm64::CEdge ex;
    ex.name = "big";
    ex.other = "__okay_cbody.big";
    ObjectOptions oo;
    oo.unwindTables = true;
    oo.noteGnuStack = true;
    std::string error;
    Bytes o = arm64::elfObject(e, error, oo, {ex});
    Sec text = section(o, ".rela.text"), eh = section(o, ".rela.eh_frame");
    check("a64 edge object: written", !o.empty() && section(o, ".note.GNU-stack").index != 0, error);
    check("a64 edge object: CALL26", text.size == 24 && (rd(o, text.off + 8, 8) & 0xffffffffu) == 283);
    check("a64 edge object: two FDEs", eh.size == 2 * 24);
}

}  // namespace

int main() {
    x64Frame();
    x64FrameNoFp();
    a64Frame();
    edgeStubs();
    objects();
    return okaycodegen_test::finish("eh_frame");
}
