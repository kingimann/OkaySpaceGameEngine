// The COFF object writer (obj/coff.hpp), read back by the field offsets of the Microsoft PE/COFF
// specification (file header, section header, relocation, symbol record). Moved from okay-cc's tests.
#include "check.hpp"

#include "obj/coff.hpp"

#include <cstdint>
#include <cstdio>
#include <string>

static std::uint16_t r16(const std::vector<unsigned char>& b, std::size_t at) {
    return static_cast<std::uint16_t>(b[at] | (b[at + 1] << 8));
}

static std::uint32_t r32(const std::vector<unsigned char>& b, std::size_t at) {
    std::uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(b[at + static_cast<std::size_t>(i)]) << (8 * i);
    return v;
}

// writeCoffObject with unwind tables (obj/coff.hpp, CoffUnwind): after .text (and no empty .rdata or .data) come
// .xdata and .pdata, read-only initialized data aligned to 4 bytes (flags 0x40300040); .pdata holds the entries as
// written, each field with an IMAGE_REL_AMD64_ADDR32NB (3) relocation: begin and end against a local symbol at the start
// of .text, the unwind record against one at the start of .xdata (the offset stays in the field, which the linker adds).
// Without entries the object is the same bytes as writeCoffObject(im).
void checkUnwindSections() {
    using okaycodegen_test::check;
    okaycodegen::Image im;
    im.bytes = {0x55, 0x48, 0x89, 0xE5, 0x5D, 0xC3, 0xC3, 0xCC};
    im.textEnd = im.bytes.size();
    im.roStart = im.roEnd = im.dataStart = im.dataEnd = im.bytes.size();
    im.pubs.push_back(okaycodegen::Image::Pub{"f", 0, 1, 6, true, true, false});
    okaycodegen::CoffUnwind u;
    u.xdata = {1, 1, 1, 0, 1, 0x50, 0, 0};  // one PUSH_NONVOL rbp at offset 1, padded to an even count
    u.pdata.push_back({0, 6, 0});
    u.pdata.push_back({6, 7, 4});
    check("coff unwind: none is the plain object", okaycodegen::writeCoffObject(im, okaycodegen::CoffUnwind()) ==
                                                        okaycodegen::writeCoffObject(im));
    const std::vector<unsigned char> b = okaycodegen::writeCoffObject(im, u);
    check("coff unwind: three sections", r16(b, 2) == 3);
    auto sectionName = [&](int i) {
        std::string n;
        for (int k = 0; k < 8 && b[20 + 40 * i + k]; ++k) n.push_back(static_cast<char>(b[20 + 40 * i + k]));
        return n;
    };
    check("coff unwind: names", sectionName(0) == ".text" && sectionName(1) == ".xdata" && sectionName(2) == ".pdata");
    check("coff unwind: flags", r32(b, 20 + 40 + 36) == 0x40300040u && r32(b, 20 + 80 + 36) == 0x40300040u);
    const std::size_t x = 20 + 40, p = 20 + 80;
    check("coff unwind: xdata bytes", r32(b, x + 16) == 8 && b[r32(b, x + 20) + 5] == 0x50 && r16(b, x + 32) == 0);
    const std::uint32_t pRaw = r32(b, p + 20), pRel = r32(b, p + 24);
    check("coff unwind: pdata size", r32(b, p + 16) == 24 && r16(b, p + 32) == 6);
    check("coff unwind: pdata fields", r32(b, pRaw) == 0 && r32(b, pRaw + 4) == 6 && r32(b, pRaw + 8) == 0 &&
                                           r32(b, pRaw + 12) == 6 && r32(b, pRaw + 16) == 7 && r32(b, pRaw + 20) == 4);
    const std::uint32_t symAt = r32(b, 8), nsym = r32(b, 12);
    auto symbol = [&](std::uint32_t i, std::string& name, std::int16_t& section, int& storage) {
        const std::size_t at = symAt + i * 18;
        const std::uint32_t off = r32(b, at + 4);
        name.clear();
        for (std::size_t k = symAt + nsym * 18 + off; k < b.size() && b[k]; ++k) name.push_back(static_cast<char>(b[k]));
        section = static_cast<std::int16_t>(r16(b, at + 12));
        storage = b[at + 16];
    };
    bool relocs = true;
    for (int k = 0; k < 6; ++k) {
        const std::size_t at = pRel + 10 * static_cast<std::size_t>(k);
        std::string name;
        std::int16_t section = 0;
        int storage = 0;
        symbol(r32(b, at + 4), name, section, storage);
        const bool info = k % 3 == 2;
        relocs = relocs && r32(b, at) == static_cast<std::uint32_t>(4 * k) && r16(b, at + 8) == 3 && storage == 3 &&
                 name == (info ? "__okay_xdata" : "__okay_text") && section == (info ? 2 : 1);
    }
    check("coff unwind: ADDR32NB relocations against the local section starts", relocs);
}

int main() {
    okaycodegen::CoffObject obj;
    okaycodegen::CoffSection text;
    text.name = ".text";
    text.bytes = {0xE8, 0, 0, 0, 0, 0xC3};
    okaycodegen::CoffReloc rel;
    rel.offset = 1;
    rel.symbol = 1;
    rel.type = 4;
    text.relocs.push_back(rel);
    text.flags = 0x60000020u;
    obj.sections.push_back(std::move(text));

    okaycodegen::CoffSymbol def;
    def.name = "answer";
    def.section = 1;
    def.function = true;
    obj.symbols.push_back(def);
    okaycodegen::CoffSymbol undef;
    undef.name = "puts";
    undef.section = 0;
    undef.function = true;
    obj.symbols.push_back(undef);

    std::vector<unsigned char> bytes = okaycodegen::writeCoff(obj);
    bool ok = true;
    auto fail = [&](const char* msg) {
        std::fprintf(stderr, "FAIL coff %s\n", msg);
        ok = false;
    };
    if (bytes.size() < 20 || r16(bytes, 0) != 0x8664) fail("machine");
    if (r16(bytes, 2) != 1) fail("section count");
    if (r16(bytes, 16) != 0) fail("optional header");
    std::uint32_t symAt = r32(bytes, 8);
    std::uint32_t nsym = r32(bytes, 12);
    if (nsym != 2 || symAt + 36 > bytes.size()) fail("symbol table");
    std::uint32_t raw = r32(bytes, 20 + 20);
    std::uint32_t rawSize = r32(bytes, 20 + 16);
    if (rawSize != 6 || raw + 6 > bytes.size() || bytes[raw + 5] != 0xC3) fail("text bytes");
    std::uint32_t reloc = r32(bytes, 20 + 24);
    if (r16(bytes, 20 + 32) != 1 || reloc + 10 > bytes.size()) fail("reloc count");
    if (r32(bytes, reloc) != 1 || r32(bytes, reloc + 4) != 1 || r16(bytes, reloc + 8) != 4) fail("reloc");
    auto nameOf = [&](std::size_t sym) {
        std::size_t at = symAt + sym * 18;
        std::uint32_t off = r32(bytes, at + 4);
        std::uint32_t strAt = symAt + nsym * 18;
        std::string s;
        for (std::size_t i = strAt + off; i < bytes.size() && bytes[i]; ++i) s.push_back(static_cast<char>(bytes[i]));
        return s;
    };
    if (nameOf(0) != "answer" || nameOf(1) != "puts") fail("names");
    if (static_cast<std::int16_t>(r16(bytes, symAt + 12)) != 1) fail("defined section");
    if (r16(bytes, symAt + 18 + 12) != 0) fail("undefined section");
    okaycodegen_test::check("coff object", ok);
    checkUnwindSections();
    return okaycodegen_test::finish("coff");
}
