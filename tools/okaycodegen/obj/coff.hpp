#pragma once

#include "obj/image.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace okaycodegen {

// A relocatable x86-64 COFF object, written from the Microsoft PE/COFF spec. writeCoffObject turns an
// assembled Image (obj/image.hpp) into one, the way writeElfObject (obj/elf.hpp) does for ELF. It shares
// no code with okayms; okay-link's linker reads these objects (obj/pe.hpp).
struct CoffReloc {
    std::uint32_t offset = 0;
    std::uint32_t symbol = 0;
    std::uint16_t type = 4;  // IMAGE_REL_AMD64_REL32 (1 ADDR64, 3 ADDR32NB)
};

struct CoffSection {
    std::string name;
    std::vector<unsigned char> bytes;
    std::vector<CoffReloc> relocs;
    std::uint32_t flags = 0;
};

struct CoffSymbol {
    std::string name;
    std::int16_t section = 0;  // 1-based, 0 when the name is undefined
    std::uint32_t value = 0;
    bool function = false;
    bool external = true;
};

struct CoffObject {
    std::vector<CoffSection> sections;
    std::vector<CoffSymbol> symbols;
};

std::vector<unsigned char> writeCoff(const CoffObject& obj);

// A relocatable COFF object (AMD64) of the Image: .text, .rdata and .data (always all three, so symbol
// section numbers 1, 2, 3 are the Image's), the Image's public names as symbols, the names its code and
// data use and nothing defines as undefined symbols, REL32 relocations for calls and rip-relative operands
// and ADDR64 for 8-byte addresses in data. Call resolveLocal (obj/elf.hpp) first: jumps between labels of
// the Image are filled in there and are not relocations. A weak definition is written as an ordinary one.
std::vector<unsigned char> writeCoffObject(const Image& im);

// The Windows x64 unwind tables of an object (Microsoft PE Format, ".pdata", and Microsoft Learn "x64 exception
// handling"): `xdata`, the UNWIND_INFO records, each 4-byte aligned, and one `pdata` entry per stretch of code
// {begin, end} (offsets in .text) with the offset of its UNWIND_INFO in `xdata`, sorted by begin. x64/windows_coff.cpp
// builds them from Image::frames. writeCoffObject with them adds a ".xdata" and a ".pdata" section (read-only data,
// 4-byte aligned); each RUNTIME_FUNCTION's three fields are IMAGE_REL_AMD64_ADDR32NB relocations (image-relative
// addresses, filled in by the linker) against two local symbols at the start of .text and .xdata, the offset in the
// field. Without them (or with none) the bytes are the same as writeCoffObject(im).
struct CoffUnwind {
    std::vector<unsigned char> xdata;
    struct Entry {
        std::uint32_t begin = 0, end = 0, info = 0;
    };
    std::vector<Entry> pdata;
};
std::vector<unsigned char> writeCoffObject(const Image& im, const CoffUnwind& unwind);

}  // namespace okaycodegen
