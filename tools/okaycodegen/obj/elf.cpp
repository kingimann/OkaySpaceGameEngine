// ELF64 files for x86-64 from an assembled Image: a relocatable object (ET_REL with .text,
// .rodata, .data, their .rela sections, .symtab, .strtab, .shstrtab) and a static executable
// (ET_EXEC, one PT_LOAD segment at 0x400000). Written from the System V ELF gABI and the x86-64
// psABI's relocation types (R_X86_64_64, PC32, PLT32). Moved here from okay-cc's elf.cpp,
// unchanged (OkayCodegen stage 1).
#include "obj/elf.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace okaycodegen {
namespace {

constexpr std::uint64_t kBase = 0x400000;
constexpr std::size_t kHeader = 64;
constexpr std::size_t kPhdr = 56;
constexpr std::size_t kLoadOff = kHeader + kPhdr;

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

void shdr(std::vector<unsigned char>& o, std::uint32_t name, std::uint32_t type, std::uint64_t flags,
          std::uint64_t off, std::uint64_t size, std::uint32_t link, std::uint32_t info, std::uint64_t align,
          std::uint64_t entsize) {
    au32(o, name);
    au32(o, type);
    au64(o, flags);
    au64(o, 0);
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

}  // namespace

bool resolveAll(Image& im) {
    for (const Fix& f : im.fixes) {
        auto it = im.labels.find(f.target);
        if (it == im.labels.end()) {
            im.bad = true;
            im.why = "missing symbol " + f.target;
            return false;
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
        if (f.kind != FixKind::Rel32) continue;
        auto it = im.labels.find(f.target);
        if (it == im.labels.end()) {
            im.bad = true;
            im.why = "missing label " + f.target;
            return false;
        }
        auto rel = static_cast<std::int64_t>(it->second) - static_cast<std::int64_t>(f.at + 4);
        auto u = static_cast<std::uint32_t>(static_cast<std::int32_t>(rel));
        for (int i = 0; i < 4; ++i)
            im.bytes[f.at + static_cast<std::size_t>(i)] = static_cast<unsigned char>((u >> (8 * i)) & 0xffu);
    }
    return true;
}

std::vector<unsigned char> writeElfObject(Image& im) {
    std::vector<unsigned char> text(im.bytes.begin(), im.bytes.begin() + static_cast<std::ptrdiff_t>(im.textEnd));
    std::vector<unsigned char> ro;
    std::vector<unsigned char> data;
    if (im.roEnd > im.roStart)
        ro.assign(im.bytes.begin() + static_cast<std::ptrdiff_t>(im.roStart),
                  im.bytes.begin() + static_cast<std::ptrdiff_t>(im.roEnd));
    if (im.dataEnd > im.dataStart)
        data.assign(im.bytes.begin() + static_cast<std::ptrdiff_t>(im.dataStart),
                    im.bytes.begin() + static_cast<std::ptrdiff_t>(im.dataEnd));

    StrTab strs;
    std::vector<unsigned char> syms;
    auto addSym = [&](std::uint32_t name, unsigned bind, unsigned type, std::uint16_t shndx, std::uint64_t value,
                      std::uint64_t size) {
        au32(syms, name);
        syms.push_back(static_cast<unsigned char>((bind << 4) | (type & 0xf)));
        syms.push_back(0);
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
        addSym(strs.add(p.name), 0, p.func ? 2 : 1, static_cast<std::uint16_t>(p.sec), p.off, static_cast<std::uint64_t>(p.size));
    }
    auto firstGlobal = static_cast<std::uint32_t>(syms.size() / 24);
    for (const Image::Pub& p : im.pubs) {
        if (!p.global) continue;
        idx[p.name] = static_cast<std::uint32_t>(syms.size() / 24);
        addSym(strs.add(p.name), p.weak ? 2 : 1, p.func ? 2 : 1, static_cast<std::uint16_t>(p.sec), p.off, static_cast<std::uint64_t>(p.size));
    }
    auto ensure = [&](const std::string& name) {
        if (idx.count(name)) return idx[name];
        auto id = static_cast<std::uint32_t>(syms.size() / 24);
        idx[name] = id;
        addSym(strs.add(name), 1, 0, 0, 0, 0);
        return id;
    };
    std::vector<unsigned char> relaText, relaRo, relaData;
    auto addRela = [&](std::vector<unsigned char>& r, std::uint64_t off, std::uint32_t sym, std::uint32_t type,
                       std::int64_t addend) {
        au64(r, off);
        au64(r, (static_cast<std::uint64_t>(sym) << 32) | type);
        ai64(r, addend);
    };
    for (const Fix& f : im.fixes) {
        if (f.kind == FixKind::Rel32) continue;
        std::uint32_t sym = ensure(f.target);
        if (f.kind == FixKind::Abs64) {
            if (f.at >= im.dataStart && f.at < im.dataEnd)
                addRela(relaData, f.at - im.dataStart, sym, 1, 0);
            else if (f.at >= im.roStart && f.at < im.roEnd)
                addRela(relaRo, f.at - im.roStart, sym, 1, 0);
        } else if (f.at < im.textEnd) {
            std::uint32_t type = f.kind == FixKind::Plt32 ? 4u : 2u;
            addRela(relaText, f.at, sym, type, -4);
        }
    }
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
    off = align8(off);
    std::size_t oShdr = off;
    std::vector<unsigned char> out(oShdr + 10 * 64, 0);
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
    poke(18, 62, 2);
    poke(20, 1, 4);
    poke(40, oShdr, 8);
    poke(52, 64, 2);
    poke(58, 64, 2);
    poke(60, 10, 2);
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
    for (std::size_t i = 0; i < headers.size(); ++i) out[oShdr + i] = headers[i];
    return out;
}

std::vector<unsigned char> writeElfExecutable(const std::vector<unsigned char>& payload, std::size_t entryOff) {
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
    put(o, 18, 62, 2);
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
    put(o, 112, 0x1000, 8);
    for (std::size_t i = 0; i < payload.size(); ++i) o[kLoadOff + i] = payload[i];
    return o;
}

}  // namespace okaycodegen
