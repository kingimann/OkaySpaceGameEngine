#pragma once

#include "ir/ir.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace okaycodegen {

// One module assembled into bytes: the code (.text, [0, textEnd)), then the read-only data
// [roStart, roEnd) and the writable data [dataStart, dataEnd), the labels (functions, blocks,
// globals) and the places still to fill in (fixes). The target's instruction selection fills
// the code (x64/select.hpp), layoutData the data; an object writer (obj/elf.hpp) turns it into a
// file. Moved here from okay-cc's elf.cpp (OkayCodegen stage 1).
enum class FixKind { Rel32, Plt32, Pc32, Abs64 };

struct Fix {
    FixKind kind;
    std::size_t at = 0;
    std::string target;
};

struct Image {
    std::vector<unsigned char> bytes;
    std::map<std::string, std::size_t> labels;
    std::vector<Fix> fixes;
    bool bad = false;
    std::string why;
    std::size_t textEnd = 0;
    std::size_t roStart = 0;
    std::size_t roEnd = 0;
    std::size_t dataStart = 0;
    std::size_t dataEnd = 0;
    struct Pub {
        std::string name;
        std::size_t off = 0;
        int sec = 1;
        int size = 0;
        bool func = false;
        bool global = true;
        bool weak = false;  // STB_WEAK (ELF gABI): a duplicate definition in another object is allowed
    };
    std::vector<Pub> pubs;
    // The listing (okay-cc --asm): with `listing` on, the encoder notes the text of each
    // instruction at the offset where it starts (x64/listing.hpp prints them). Off, nothing is
    // recorded and the bytes are the same either way.
    bool listing = false;
    std::vector<std::pair<std::size_t, std::string>> notes;
};

// Bytes, little-endian.
inline void u8(Image& im, unsigned v) { im.bytes.push_back(static_cast<unsigned char>(v)); }

inline void u32(Image& im, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) u8(im, (v >> (8 * i)) & 0xffu);
}

inline void u64(Image& im, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) u8(im, static_cast<unsigned>(v >> (8 * i)) & 0xffu);
}

inline void i32(Image& im, std::int32_t v) { u32(im, static_cast<std::uint32_t>(v)); }

// The module's globals after the code: the read-only ones, then the writable ones.
void layoutData(Image& im, const Module& m);

}  // namespace okaycodegen
