#include "obj/coff.hpp"

#include <map>
#include <string>

namespace okaycodegen {
namespace {

void u16(std::vector<unsigned char>& b, std::uint16_t v) {
    b.push_back(static_cast<unsigned char>(v & 0xffu));
    b.push_back(static_cast<unsigned char>((v >> 8) & 0xffu));
}

void u32(std::vector<unsigned char>& b, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back(static_cast<unsigned char>((v >> (8 * i)) & 0xffu));
}

void patch32(std::vector<unsigned char>& b, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + static_cast<std::size_t>(i)] = static_cast<unsigned char>((v >> (8 * i)) & 0xffu);
}

}  // namespace

std::vector<unsigned char> writeCoff(const CoffObject& obj) {
    const std::size_t nsec = obj.sections.size();
    std::vector<unsigned char> out(20 + nsec * 40, 0);
    out[0] = 0x64;
    out[1] = 0x86;
    out[2] = static_cast<unsigned char>(nsec & 0xffu);
    out[3] = static_cast<unsigned char>((nsec >> 8) & 0xffu);

    std::size_t cursor = out.size();
    std::vector<std::size_t> rawAt(nsec), relocAt(nsec);
    for (std::size_t i = 0; i < nsec; ++i) {
        rawAt[i] = cursor;
        const auto& sec = obj.sections[i];
        out.insert(out.end(), sec.bytes.begin(), sec.bytes.end());
        while (out.size() % 4) out.push_back(0);
        cursor = out.size();
        relocAt[i] = sec.relocs.empty() ? 0 : cursor;
        for (const CoffReloc& r : sec.relocs) {
            u32(out, r.offset);
            u32(out, r.symbol);
            u16(out, r.type);
        }
        cursor = out.size();
    }

    for (std::size_t i = 0; i < nsec; ++i) {
        const CoffSection& sec = obj.sections[i];
        std::size_t h = 20 + i * 40;
        std::string name = sec.name.size() > 8 ? sec.name.substr(0, 8) : sec.name;
        for (std::size_t k = 0; k < name.size() && k < 8; ++k) out[h + k] = static_cast<unsigned char>(name[k]);
        patch32(out, h + 16, static_cast<std::uint32_t>(sec.bytes.size()));
        patch32(out, h + 20, sec.bytes.empty() ? 0 : static_cast<std::uint32_t>(rawAt[i]));
        patch32(out, h + 24, sec.relocs.empty() ? 0 : static_cast<std::uint32_t>(relocAt[i]));
        out[h + 32] = static_cast<unsigned char>(sec.relocs.size() & 0xffu);
        out[h + 33] = static_cast<unsigned char>((sec.relocs.size() >> 8) & 0xffu);
        patch32(out, h + 36, sec.flags);
    }

    std::size_t symAt = out.size();
    patch32(out, 8, static_cast<std::uint32_t>(symAt));
    patch32(out, 12, static_cast<std::uint32_t>(obj.symbols.size()));

    std::string strings;
    for (const CoffSymbol& s : obj.symbols) {
        std::uint32_t off = static_cast<std::uint32_t>(4 + strings.size());
        strings += s.name;
        strings.push_back('\0');
        for (int i = 0; i < 4; ++i) out.push_back(0);
        u32(out, off);
        u32(out, s.value);
        u16(out, static_cast<std::uint16_t>(s.section));
        u16(out, s.function ? 0x20 : 0);
        out.push_back(s.external ? 2 : 3);
        out.push_back(0);
    }
    u32(out, static_cast<std::uint32_t>(4 + strings.size()));
    out.insert(out.end(), strings.begin(), strings.end());
    return out;
}

std::vector<unsigned char> writeCoffObject(const Image& im) { return writeCoffObject(im, CoffUnwind()); }

std::vector<unsigned char> writeCoffObject(const Image& im, const CoffUnwind& unwind) {
    // IMAGE_SCN_CNT_CODE | MEM_EXECUTE | MEM_READ, CNT_INITIALIZED_DATA, MEM_WRITE, and the alignments
    // (PE Format, "Section Flags"): ALIGN_16BYTES 0x00500000, ALIGN_8BYTES 0x00400000.
    constexpr std::uint32_t kText = 0x60000020u | 0x00500000u;
    constexpr std::uint32_t kRdata = 0x40000040u | 0x00400000u;
    constexpr std::uint32_t kData = 0xC0000040u | 0x00400000u;
    constexpr std::uint16_t kRelAddr64 = 1;  // IMAGE_REL_AMD64_ADDR64
    constexpr std::uint16_t kRelRel32 = 4;   // IMAGE_REL_AMD64_REL32

    CoffObject obj;
    auto slice = [&](std::size_t from, std::size_t to) {
        if (to <= from) return std::vector<unsigned char>();
        return std::vector<unsigned char>(im.bytes.begin() + static_cast<std::ptrdiff_t>(from),
                                          im.bytes.begin() + static_cast<std::ptrdiff_t>(to));
    };
    CoffSection text, rdata, data;
    text.name = ".text";
    text.bytes = slice(0, im.textEnd);
    text.flags = kText;
    rdata.name = ".rdata";
    rdata.bytes = slice(im.roStart, im.roEnd);
    rdata.flags = kRdata;
    data.name = ".data";
    data.bytes = slice(im.dataStart, im.dataEnd);
    data.flags = kData;
    // Thread-local items (Image::tlsStart): `.tls$`, which the linker puts between the C runtime's `.tls` (its
    // _tls_start) and `.tls$ZZZ` (_tls_end), so the loader gives each thread a copy (PE Format, "The .tls Section").
    CoffSection tls;
    tls.name = ".tls$";
    tls.bytes = slice(im.tlsStart, im.tlsEnd);
    tls.flags = kData & ~0x00F00000u;
    tls.flags |= 0x00500000u;  // ALIGN_16BYTES

    std::map<std::string, std::uint32_t> index;
    for (const Image::Pub& p : im.pubs) {
        CoffSymbol s;
        s.name = p.name;
        s.section = static_cast<std::int16_t>(p.sec);
        s.value = static_cast<std::uint32_t>(p.off);
        s.function = p.func;
        s.external = p.global;
        index[p.name] = static_cast<std::uint32_t>(obj.symbols.size());
        obj.symbols.push_back(s);
    }
    auto symbolOf = [&](const std::string& name) {
        auto it = index.find(name);
        if (it != index.end()) return it->second;
        CoffSymbol s;  // used here, defined in another object (or imported)
        s.name = name;
        s.section = 0;
        s.function = false;
        s.external = true;
        auto id = static_cast<std::uint32_t>(obj.symbols.size());
        index[name] = id;
        obj.symbols.push_back(s);
        return id;
    };
    for (const Fix& f : im.fixes) {
        if (f.kind == FixKind::Rel32) continue;  // a jump inside the Image: resolved
        CoffReloc r;
        r.symbol = symbolOf(f.target);
        if (f.kind == FixKind::Abs64) {
            r.type = kRelAddr64;
            if (f.at >= im.dataStart && f.at < im.dataEnd) {
                r.offset = static_cast<std::uint32_t>(f.at - im.dataStart);
                data.relocs.push_back(r);
            } else if (f.at >= im.roStart && f.at < im.roEnd) {
                r.offset = static_cast<std::uint32_t>(f.at - im.roStart);
                rdata.relocs.push_back(r);
            } else if (f.at >= im.tlsStart && f.at < im.tlsEnd) {
                r.offset = static_cast<std::uint32_t>(f.at - im.tlsStart);
                tls.relocs.push_back(r);
            }
        } else if (f.at < im.textEnd) {
            // IMAGE_REL_AMD64_SECREL (0x0B): the symbol's offset from the start of its section in the image (a
            // thread-local symbol: from the start of .tls, which is where each thread's copy starts too)
            // the others: the field holds 0, the address of the next instruction is the base
            r.type = f.kind == FixKind::SecRel32 ? 0x0B : kRelRel32;
            r.offset = static_cast<std::uint32_t>(f.at);
            text.relocs.push_back(r);
        }
    }
    // A section with no bytes and no symbol in it is left out, as compilers do: a linker that copies it makes an
    // image section of size 0, and Windows refuses such an image ("not a valid Win32 application", seen on the
    // okaycodegen-run Windows runner). Symbols' section numbers (1-based) follow the sections that stay.
    CoffSection* all[4] = {&text, &rdata, &data, &tls};
    std::int16_t renumber[5] = {0, 0, 0, 0, 0};
    for (int i = 0; i < 4; ++i) {
        bool used = !all[i]->bytes.empty() || !all[i]->relocs.empty();
        for (const CoffSymbol& s : obj.symbols) used = used || s.section == i + 1;
        if (!used) continue;
        obj.sections.push_back(std::move(*all[i]));
        renumber[i + 1] = static_cast<std::int16_t>(obj.sections.size());
    }
    for (CoffSymbol& s : obj.symbols)
        if (s.section > 0 && s.section <= 4) s.section = renumber[s.section];
    if (!unwind.pdata.empty()) {
        // IMAGE_SCN_CNT_INITIALIZED_DATA | MEM_READ | ALIGN_4BYTES (PE Format, "Section Flags"); ADDR32NB is type 3.
        constexpr std::uint32_t kUnwindFlags = 0x40000040u | 0x00300000u;
        constexpr std::uint16_t kRelAddr32Nb = 3;
        if (renumber[1] == 0) return {};  // unwind entries need code
        auto local = [&](const char* name, std::int16_t section) {
            CoffSymbol s;
            s.name = name;
            s.section = section;
            s.external = false;
            obj.symbols.push_back(s);
            return static_cast<std::uint32_t>(obj.symbols.size() - 1);
        };
        CoffSection xdata, pdata;
        xdata.name = ".xdata";
        xdata.bytes = unwind.xdata;
        xdata.flags = kUnwindFlags;
        pdata.name = ".pdata";
        pdata.flags = kUnwindFlags;
        obj.sections.push_back(std::move(xdata));
        const std::uint32_t textSym = local("__okay_text", renumber[1]);
        const std::uint32_t xdataSym = local("__okay_xdata", static_cast<std::int16_t>(obj.sections.size()));
        for (const CoffUnwind::Entry& e : unwind.pdata) {
            const std::uint32_t at = static_cast<std::uint32_t>(pdata.bytes.size());
            u32(pdata.bytes, e.begin);
            u32(pdata.bytes, e.end);
            u32(pdata.bytes, e.info);
            pdata.relocs.push_back({at, textSym, kRelAddr32Nb});
            pdata.relocs.push_back({at + 4, textSym, kRelAddr32Nb});
            pdata.relocs.push_back({at + 8, xdataSym, kRelAddr32Nb});
        }
        obj.sections.push_back(std::move(pdata));
    }
    return writeCoff(obj);
}

}  // namespace okaycodegen
