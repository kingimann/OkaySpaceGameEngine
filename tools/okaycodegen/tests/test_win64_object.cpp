// Windows x64 objects whose code is System V inside (x64/windows_pe.hpp, WindowsObjectOptions; OkayScript's
// `--target windows-x64 --emit obj`, design note section 33): the unwind tables (unwindTables) from a hand-made frame,
// checked byte for byte against UNWIND_INFO records worked out by hand from Microsoft Learn's "x64 exception handling"
// (version 1, prologue size, code count, the codes last step first: UWOP_SAVE_NONVOL 4 with the offset / 8 in the next
// slot, UWOP_ALLOC_SMALL 2 with size / 8 - 1, UWOP_ALLOC_LARGE 1 with size / 8, UWOP_PUSH_NONVOL 0, UWOP_SAVE_XMM128 8
// with the offset / 16; registers rbx 3, rbp 5, rsi 6, rdi 7), and a whole object read back by the PE/COFF field offsets:
// the export's Microsoft x64 entry, the import through __imp_, and .pdata covering every function without a gap.
// Our own code.
#include "check.hpp"

#include "ir/build.hpp"
#include "obj/coff.hpp"
#include "x64/windows_pe.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace {

using namespace okaycodegen;
using okaycodegen_test::check;
using okaycodegen_test::checkBytes;
using Bytes = std::vector<unsigned char>;

std::uint64_t rd(const Bytes& b, std::size_t at, int n) {
    std::uint64_t v = 0;
    for (int i = 0; i < n; ++i) v |= static_cast<std::uint64_t>(b[at + static_cast<std::size_t>(i)]) << (8 * i);
    return v;
}

Bytes slice(const Bytes& b, std::size_t at, std::size_t n) {
    return Bytes(b.begin() + static_cast<std::ptrdiff_t>(at), b.begin() + static_cast<std::ptrdiff_t>(at + n));
}

void handMadeFrame() {
    // push rbp (ends 0x11); sub rsp, 0x40 (ends 0x18); mov [rbp-8], rbx = rsp + 0x38 (ends 0x1c); a call at 0x30-0x40
    // with 0x20 bytes of stack arguments pushed; the function ends at 0x60.
    Image im;
    Image::Frame f;
    f.start = 0x10;
    f.prolog.push_back({Image::FrameStep::Push, 0x11, 5, 0});
    f.prolog.push_back({Image::FrameStep::Alloc, 0x18, 0, 0x40});
    f.prolog.push_back({Image::FrameStep::SaveGp, 0x1c, 3, 0x38});
    f.prologEnd = 0x1c;
    f.end = 0x60;
    f.adjusts.push_back({0x30, 0x40, 0x20});
    im.frames.push_back(f);
    CoffUnwind u;
    std::string error;
    check("unwind: made", x64::unwindTables(im, u, error), error);
    check("unwind: three stretches", u.pdata.size() == 3);
    if (u.pdata.size() != 3) return;
    check("unwind: stretches", u.pdata[0].begin == 0x10 && u.pdata[0].end == 0x30 && u.pdata[1].begin == 0x30 &&
                                   u.pdata[1].end == 0x40 && u.pdata[2].begin == 0x40 && u.pdata[2].end == 0x60);
    check("unwind: records", u.pdata[0].info == 0 && u.pdata[1].info == 12 && u.pdata[2].info == 24 && u.xdata.size() == 36);
    if (u.xdata.size() != 36) return;
    // The prologue: size 0x0c, 4 slots; save rbx at 0x0c (offset 0x38 / 8 = 7), alloc 0x40 at 0x08, push rbp at 0x01.
    checkBytes("unwind: prologue record", slice(u.xdata, 0, 12),
               {0x01, 0x0C, 0x04, 0x00, 0x0C, 0x34, 0x07, 0x00, 0x08, 0x72, 0x01, 0x50});
    // Around the call: 0x20 more allocated (0x60: 0xB2) and the save 0x20 further up (0x58 / 8 = 11), no prologue.
    checkBytes("unwind: call stretch record", slice(u.xdata, 12, 12),
               {0x01, 0x00, 0x04, 0x00, 0x00, 0x34, 0x0B, 0x00, 0x00, 0xB2, 0x00, 0x50});
    checkBytes("unwind: body record", slice(u.xdata, 24, 12),
               {0x01, 0x00, 0x04, 0x00, 0x00, 0x34, 0x07, 0x00, 0x00, 0x72, 0x00, 0x50});
}

struct Coff {
    Bytes b;
    std::uint32_t symAt = 0, nsym = 0;
    struct Section {
        std::string name;
        std::uint32_t size = 0, raw = 0, rel = 0, nrel = 0, flags = 0;
    };
    std::vector<Section> secs;
    struct Symbol {
        std::string name;
        std::uint32_t value = 0;
        int section = 0, type = 0, storage = 0;
    };
    std::vector<Symbol> syms;
    explicit Coff(const Bytes& bytes) : b(bytes) {
        const std::size_t n = rd(b, 2, 2);
        symAt = static_cast<std::uint32_t>(rd(b, 8, 4));
        nsym = static_cast<std::uint32_t>(rd(b, 12, 4));
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t h = 20 + 40 * i;
            Section s;
            for (int k = 0; k < 8 && b[h + static_cast<std::size_t>(k)]; ++k) s.name.push_back(static_cast<char>(b[h + static_cast<std::size_t>(k)]));
            s.size = static_cast<std::uint32_t>(rd(b, h + 16, 4));
            s.raw = static_cast<std::uint32_t>(rd(b, h + 20, 4));
            s.rel = static_cast<std::uint32_t>(rd(b, h + 24, 4));
            s.nrel = static_cast<std::uint32_t>(rd(b, h + 32, 2));
            s.flags = static_cast<std::uint32_t>(rd(b, h + 36, 4));
            secs.push_back(s);
        }
        const std::size_t strAt = symAt + 18 * static_cast<std::size_t>(nsym);
        for (std::uint32_t i = 0; i < nsym; ++i) {
            const std::size_t at = symAt + 18 * static_cast<std::size_t>(i);
            Symbol s;
            if (rd(b, at, 4) == 0) {
                for (std::size_t k = strAt + rd(b, at + 4, 4); k < b.size() && b[k]; ++k) s.name.push_back(static_cast<char>(b[k]));
            } else {
                for (int k = 0; k < 8 && b[at + static_cast<std::size_t>(k)]; ++k) s.name.push_back(static_cast<char>(b[at + static_cast<std::size_t>(k)]));
            }
            s.value = static_cast<std::uint32_t>(rd(b, at + 8, 4));
            s.section = static_cast<std::int16_t>(rd(b, at + 12, 2));
            s.type = static_cast<int>(rd(b, at + 14, 2));
            s.storage = b[at + 16];
            syms.push_back(s);
        }
    }
    int section(const std::string& name) const {
        for (std::size_t i = 0; i < secs.size(); ++i)
            if (secs[i].name == name) return static_cast<int>(i);
        return -1;
    }
    const Symbol* symbol(const std::string& name) const {
        for (const Symbol& s : syms)
            if (s.name == name) return &s;
        return nullptr;
    }
};

void wholeObject() {
    using namespace build;
    // The body of `pick(a, b, c, d, e, f)`: returns its sixth argument, a stack slot (position 5) read where the
    // Microsoft x64 convention puts it, and writes through the kernel32 adapter once (so WriteFile is imported).
    Module m;
    Inst slot = op(Inst::Op::LeaFrame, 6, n(16 + 32 + 8));
    Inst load = op(Inst::Op::Load, 7, v(6));
    load.extra = 8;
    m.funcs.push_back(func(std::string(x64::kExportBodyPrefix) + "pick", 6,
                           {block("entry", {slot, load, call(std::string(x64::kWin64AdapterPrefix) + "WriteFile", 8,
                                                             {n(0), n(0), n(0), n(0), n(0)}),
                                            ret(v(7))})}));
    m.funcs.back().localSym = true;
    x64::WindowsObjectOptions o;
    o.imports = {"WriteFile"};
    o.exports.push_back({"pick", std::string(x64::kExportBodyPrefix) + "pick", 6});
    std::string error;
    const Bytes obj = x64::coffObject(m, error, o);
    check("object: made", !obj.empty(), error);
    if (obj.empty()) return;
    Coff c(obj);
    check("object: AMD64", rd(obj, 0, 2) == 0x8664);
    const int text = c.section(".text"), xdata = c.section(".xdata"), pdata = c.section(".pdata");
    check("object: .text .xdata .pdata", text == 0 && xdata > 0 && pdata > xdata);
    if (text != 0 || xdata <= 0 || pdata <= xdata) return;
    const Coff::Symbol* pick = c.symbol("pick");
    check("object: pick is a global function in .text", pick && pick->section == 1 && pick->storage == 2 && pick->type == 0x20);
    const Coff::Symbol* body = c.symbol(std::string(x64::kExportBodyPrefix) + "pick");
    check("object: the body is local", body && body->section == 1 && body->storage == 3);
    const Coff::Symbol* imp = c.symbol("__imp_WriteFile");
    check("object: __imp_WriteFile is undefined", imp && imp->section == 0 && imp->storage == 2);
    check("object: WriteFile itself is not named", c.symbol("WriteFile") == nullptr);
    if (!pick) return;
    // The entry: push rsi; push rdi; sub rsp, 0xD8 (6 slots: 48 + 160 xmm bytes + 8); movups [rsp+0x30], xmm6; ...;
    // slot 4 and 5 copied: mov rax, [rsp+0xD8+24+32]; mov [rsp+32], rax.
    const std::size_t e = c.secs[0].raw + pick->value;
    checkBytes("object: entry prologue", slice(obj, e, 9), {0x56, 0x57, 0x48, 0x81, 0xEC, 0xD8, 0x00, 0x00, 0x00});
    checkBytes("object: entry saves xmm6", slice(obj, e + 9, 8), {0x0F, 0x11, 0xB4, 0x24, 0x30, 0x00, 0x00, 0x00});
    checkBytes("object: entry saves xmm15", slice(obj, e + 9 + 16 + 63, 9), {0x44, 0x0F, 0x11, 0xBC, 0x24, 0xC0, 0x00, 0x00, 0x00});
    checkBytes("object: entry copies slot 4", slice(obj, e + 0x61, 16),
               {0x48, 0x8B, 0x84, 0x24, 0x10, 0x01, 0x00, 0x00, 0x48, 0x89, 0x84, 0x24, 0x20, 0x00, 0x00, 0x00});
    // .pdata: sorted, no gaps inside a function, every entry's three fields relocated (ADDR32NB).
    const Coff::Section& p = c.secs[static_cast<std::size_t>(pdata)];
    check("object: pdata whole entries, 3 relocations each", p.size % 12 == 0 && p.nrel == p.size / 4);
    bool types = true;
    for (std::uint32_t k = 0; k < p.nrel; ++k) types = types && rd(obj, p.rel + 10 * k + 8, 2) == 3;
    check("object: pdata relocations are ADDR32NB", types);
    std::map<std::uint32_t, std::uint32_t> ranges;
    for (std::uint32_t at = 0; at < p.size; at += 12) ranges[static_cast<std::uint32_t>(rd(obj, p.raw + at, 4))] =
        static_cast<std::uint32_t>(rd(obj, p.raw + at + 4, 4));
    // The entry's record: its prologue is 0x61 bytes; 24 slots (ten SAVE_XMM128, ALLOC_LARGE with its slot, two pushes).
    bool found = false;
    for (std::uint32_t at = 0; at < p.size; at += 12) {
        if (rd(obj, p.raw + at, 4) != pick->value) continue;
        found = true;
        const std::size_t x = c.secs[static_cast<std::size_t>(xdata)].raw + rd(obj, p.raw + at + 8, 4);
        checkBytes("object: entry record header", slice(obj, x, 4), {0x01, 0x61, 0x18, 0x00});
        checkBytes("object: entry record xmm15 and xmm6", {obj[x + 4], obj[x + 5], obj[x + 6], obj[x + 7], obj[x + 40],
                                                           obj[x + 41], obj[x + 42], obj[x + 43]},
                   {0x61, 0xF8, 0x0C, 0x00, 0x11, 0x68, 0x03, 0x00});
        checkBytes("object: entry record alloc and pushes", slice(obj, x + 44, 8),
                   {0x09, 0x01, 0x1B, 0x00, 0x02, 0x70, 0x01, 0x60});
    }
    check("object: the entry has a pdata entry", found);
    // Every function (the body, the adapter, the entry) is covered from its first byte to its last, without gaps.
    std::uint32_t covered = 0, at = ranges.empty() ? 0 : ranges.begin()->first;
    bool contiguous = true;
    for (const auto& r : ranges) {
        contiguous = contiguous && r.first == at && r.second > r.first;
        covered += r.second - r.first;
        at = r.second;
    }
    check("object: pdata covers the code without gaps", contiguous && !ranges.empty() && ranges.begin()->first == 0);
    check("object: pdata ends at the last function", covered > 0 && at <= c.secs[0].size && c.secs[0].size - at < 16);
}

}  // namespace

int main() {
    handMadeFrame();
    wholeObject();
    return okaycodegen_test::finish("win64_object");
}
