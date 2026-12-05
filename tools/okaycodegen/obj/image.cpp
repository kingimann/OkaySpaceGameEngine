// Laying out a module's globals in an Image. Moved here from okay-cc's elf.cpp (emitData),
// unchanged (OkayCodegen stage 1). The layout follows the ELF gABI's section model.
// The trace table (moved here from x64/linux_elf.cpp so every target's executable writer fills it the same way).
#include "obj/image.hpp"

#include <set>

namespace okaycodegen {

void fillJumpTables(Image& im, std::vector<JumpTable>& tables) {
    for (const JumpTable& t : tables) {
        for (std::size_t k = 0; k < t.blocks.size(); ++k) {
            auto it = im.labels.find(t.blocks[k]);
            if (it == im.labels.end()) {
                im.bad = true;
                im.why = "missing label " + t.blocks[k];
                continue;
            }
            const auto off = static_cast<std::uint32_t>(static_cast<std::int64_t>(it->second) - static_cast<std::int64_t>(t.at));
            for (int b = 0; b < 4; ++b)
                im.bytes[t.at + 4 * k + static_cast<std::size_t>(b)] = static_cast<unsigned char>(off >> (8 * b));
        }
    }
    tables.clear();
}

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

void padCode(Image& im, std::size_t align) {
    if (align < 2) return;
    if (im.arch == Arch::Arm64) {
        while (im.bytes.size() % align) {
            for (unsigned char c : {0x1F, 0x20, 0x03, 0xD5}) u8(im, c);
        }
        return;
    }
    // the NOP of each length 1 to 9: 90; 66 90; 0F 1F 00; 0F 1F 40 00; 0F 1F 44 00 00; 66 0F 1F 44 00 00;
    // 0F 1F 80 00000000; 0F 1F 84 00 00000000; 66 0F 1F 84 00 00000000
    static const std::vector<std::vector<unsigned char>> nops = {
        {0x90},
        {0x66, 0x90},
        {0x0F, 0x1F, 0x00},
        {0x0F, 0x1F, 0x40, 0x00},
        {0x0F, 0x1F, 0x44, 0x00, 0x00},
        {0x66, 0x0F, 0x1F, 0x44, 0x00, 0x00},
        {0x0F, 0x1F, 0x80, 0x00, 0x00, 0x00, 0x00},
        {0x0F, 0x1F, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00},
        {0x66, 0x0F, 0x1F, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00}};
    std::size_t gap = (align - im.bytes.size() % align) % align;
    while (gap > 0) {
        const std::size_t n = gap < nops.size() ? gap : nops.size();
        for (unsigned char c : nops[n - 1]) u8(im, c);
        gap -= n;
    }
}

bool beginStart(Image& im, std::string& error, std::size_t& entry, std::vector<std::string>& inits,
                std::vector<std::string>& finis) {
    if (!im.labels.count("main")) {
        error = "missing main";
        return false;
    }
    entry = im.bytes.size();
    im.labels["_start"] = entry;
    // functions only: a block's label starts with its function's name (blockLabel), and a block is not called
    std::set<std::string> funcs;
    for (const Image::Pub& p : im.pubs)
        if (p.func) funcs.insert(p.name);
    for (const auto& kv : im.labels) {
        if (!funcs.count(kv.first)) continue;
        if (kv.first.compare(0, 12, "__okay_init_") == 0) inits.push_back(kv.first);
        if (kv.first.compare(0, 12, "__okay_fini_") == 0) finis.insert(finis.begin(), kv.first);
    }
    return true;
}

const char* const kTraceGlobal = "__okay_trace";

namespace {

void put32(std::vector<unsigned char>& b, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + static_cast<std::size_t>(i)] = static_cast<unsigned char>((v >> (8 * i)) & 0xff);
}

// The table's bytes (the layout is in image.hpp).
std::vector<unsigned char> buildTraceTable(const Image& im, const Module& m, std::size_t startOff, std::size_t codeEnd) {
    std::vector<const Image::Pub*> funcs;
    for (const Image::Pub& p : im.pubs)
        if (p.func) funcs.push_back(&p);
    const std::size_t headerSize = 48;
    const std::size_t funcsOff = headerSize;
    const std::size_t rowsOff = funcsOff + funcs.size() * 16;
    const std::size_t filesOff = rowsOff + im.lines.size() * 16;
    const std::size_t stringsOff = filesOff + m.files.size() * 8;
    std::vector<unsigned char> t(stringsOff, 0);
    std::string strings;
    auto addString = [&](const std::string& s, std::size_t& at) {
        at = stringsOff + strings.size();
        strings += s;
    };
    t[8] = 'O';
    t[9] = 'K';
    t[10] = 'T';
    t[11] = 'R';
    put32(t, 12, 1);
    put32(t, 16, static_cast<std::uint32_t>(startOff));
    put32(t, 20, static_cast<std::uint32_t>(funcs.size()));
    put32(t, 24, static_cast<std::uint32_t>(im.lines.size()));
    put32(t, 28, static_cast<std::uint32_t>(m.files.size()));
    put32(t, 32, static_cast<std::uint32_t>(funcsOff));
    put32(t, 36, static_cast<std::uint32_t>(rowsOff));
    put32(t, 40, static_cast<std::uint32_t>(filesOff));
    put32(t, 44, static_cast<std::uint32_t>(codeEnd));
    for (std::size_t i = 0; i < funcs.size(); ++i) {
        std::size_t at = funcsOff + i * 16, nameAt = 0;
        addString(funcs[i]->name, nameAt);
        put32(t, at, static_cast<std::uint32_t>(funcs[i]->off));
        put32(t, at + 4, static_cast<std::uint32_t>(funcs[i]->off + static_cast<std::size_t>(funcs[i]->size)));
        put32(t, at + 8, static_cast<std::uint32_t>(nameAt));
        put32(t, at + 12, static_cast<std::uint32_t>(funcs[i]->name.size()));
    }
    for (std::size_t i = 0; i < im.lines.size(); ++i) {
        std::size_t at = rowsOff + i * 16;
        put32(t, at, static_cast<std::uint32_t>(im.lines[i].addr));
        put32(t, at + 4, static_cast<std::uint32_t>(im.lines[i].file));
        put32(t, at + 8, static_cast<std::uint32_t>(im.lines[i].line));
        put32(t, at + 12, static_cast<std::uint32_t>(im.lines[i].col));
    }
    for (std::size_t i = 0; i < m.files.size(); ++i) {
        std::size_t at = filesOff + i * 8, nameAt = 0;
        addString(m.files[i], nameAt);
        put32(t, at, static_cast<std::uint32_t>(nameAt));
        put32(t, at + 4, static_cast<std::uint32_t>(m.files[i].size()));
    }
    t.insert(t.end(), strings.begin(), strings.end());
    while (t.size() % 8) t.push_back(0);
    return t;
}

}  // namespace

Module withTraceTable(const Image& im, const Module& m, std::size_t startOff, std::size_t codeEnd) {
    Module data;
    data.globals = m.globals;
    for (Global& g : data.globals) {
        if (g.name != kTraceGlobal) continue;
        g.bytes = buildTraceTable(im, m, startOff, codeEnd);
        g.size = static_cast<int>(g.bytes.size());
        g.rodata = true;
        g.localSym = true;
        g.relocs.assign(1, std::make_pair(0, std::string("_start")));
    }
    return data;
}

}  // namespace okaycodegen
