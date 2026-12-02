// Laying out a module's globals in an Image. Moved here from okay-cc's elf.cpp (emitData),
// unchanged (OkayCodegen stage 1). The layout follows the ELF gABI's section model.
#include "obj/image.hpp"

namespace okaycodegen {

void layoutData(Image& im, const Module& m) {
    // Read-only items first, then the writable ones: each section is one run of bytes
    // [roStart, roEnd) and [dataStart, dataEnd). Interleaved, a vtable in .rodata between two .data
    // items fell inside the .data run and its relocations were written for the wrong section (its
    // slots were null at run time).
    for (int pass = 0; pass < 2; ++pass)
    for (const Global& g : m.globals) {
        bool ro = g.rodata;
        if (ro != (pass == 0)) continue;
        if (ro) {
            if (im.roStart == im.roEnd) {
                while (im.bytes.size() % im.dataAlign) u8(im, 0);
                im.roStart = im.bytes.size();
            } else
                while (im.bytes.size() % 8) u8(im, 0);
        } else {
            if (im.dataStart == im.dataEnd) {
                while (im.bytes.size() % im.dataAlign) u8(im, 0);
                im.dataStart = im.bytes.size();
            } else
                while (im.bytes.size() % 8) u8(im, 0);
        }
        im.labels[g.name] = im.bytes.size();
        std::size_t item = im.bytes.size();
        if (!g.reloc.empty()) {
            Fix f;
            f.kind = FixKind::Abs64;
            f.at = im.bytes.size();
            f.target = g.reloc;
            im.fixes.push_back(f);
            u64(im, 0);
        } else if (!g.relocs.empty()) {
            // Addresses at their offsets; the other bytes as they are (a table of structs mixes
            // pointers and numbers: { "name", 0.25f, ... }).
            int total = g.size > 0 ? g.size : static_cast<int>(g.bytes.size());
            for (int off = 0; off < total; off += 8) {
                std::string sym;
                for (const auto& r : g.relocs)
                    if (r.first == off) sym = r.second;
                if (!sym.empty()) {
                    Fix f;
                    f.kind = FixKind::Abs64;
                    f.at = im.bytes.size();
                    f.target = sym;
                    im.fixes.push_back(f);
                    u64(im, 0);
                    continue;
                }
                for (int k = off; k < off + 8 && k < total; ++k)
                    u8(im, static_cast<std::size_t>(k) < g.bytes.size() ? g.bytes[static_cast<std::size_t>(k)] : 0);
            }
        } else if (!g.bytes.empty()) {
            bool zero = true;
            for (unsigned char c : g.bytes)
                if (c) zero = false;
            if (!zero) {
                for (unsigned char c : g.bytes) u8(im, c);
            } else {
                int n = g.size > 0 ? g.size : static_cast<int>(g.bytes.size());
                for (int i = 0; i < n; ++i) u8(im, 0);
            }
        } else {
            int n = g.size > 0 ? g.size : static_cast<int>(g.bytes.size());
            for (int i = 0; i < n; ++i) u8(im, 0);
        }
        if (ro) im.roEnd = im.bytes.size();
        else im.dataEnd = im.bytes.size();
        Image::Pub p;
        p.name = g.name;
        p.off = item - (ro ? im.roStart : im.dataStart);
        p.sec = ro ? 2 : 3;
        p.size = static_cast<int>(im.bytes.size() - item);
        p.func = false;
        p.global = !g.localSym && (g.name.empty() || g.name[0] != '.');
        p.weak = g.weakSym;
        im.pubs.push_back(p);
    }
}

}  // namespace okaycodegen
