// okay-pedump: prints the facts of a PE32+ image (EXE or DLL) that matter when two linkers' outputs are compared, and
// compares two images. Written from Microsoft's "PE Format" document (the optional header's data directories, the
// import directory and lookup tables, the export directory, the TLS directory and the x64 exception table). Our own
// code: OkayLink's compatibility tests use it beside link.exe. Round 2 adds the resource directory ("The .rsrc Section"):
// one line per resource with its type, name, language, size and a checksum of its bytes (FNV-1a, 32 bits) (docs/platform/okaylink.md, "Compatibility tests").
// Round 3 adds the delay-load imports ("Delay-Load Import Tables": data directory 13, one 32-byte entry per DLL with the
// RVAs of its name and of its name table), one line "delay-import dll!name" each.
//   okay-pedump image.exe              every fact, one per line
//   okay-pedump --compare ref.exe our.exe
//        compares the facts two linkers must agree on; prints what differs; exit 0 when they agree, 1 when not.
//        Extra imports in the second image are listed as notes, not failures (link.exe drops the imports of code
//        that /OPT:REF removed; OkayLink keeps a little more). So are extra delay imports (GNU ld leaves data directory 13
//        empty even for a program that delay-loads through dlltool's delay-import library).
//   okay-pedump --check image.exe
//        checks the header and section layout rules the Windows loader enforces (check_layout); prints "BAD ..." per
//        problem and "layout ok" or "layout BAD"; exit 0 when the layout is valid, 1 when not.

#include "okayms/file_io.hpp"
#include "okayms/link_rsrc.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

namespace {

struct Facts {
    bool ok = false;
    std::string error;
    std::string kind;  // exe or dll
    uint16_t machine = 0;
    uint16_t subsystem = 0;
    bool entry = false;
    std::vector<std::string> sections;  // "name rwx"
    std::set<std::string> imports;      // "dll!name" with the DLL name in lower case, or "dll!#ordinal"
    std::set<std::string> exports;      // names, or "#ordinal" for one with no name
    std::set<std::string> delay_imports;  // "dll!name" (round 3), as imports
    bool tls = false;
    size_t tls_callbacks = 0;
    size_t exceptions = 0;
    bool exceptions_sorted = true;
    bool base_relocations = false;
    bool load_config = false;
    std::set<std::string> resources;  // "type name language size N fnv XXXXXXXX"
};

struct Image {
    std::vector<uint8_t> bytes;
    struct Sec {
        uint32_t rva, vsize, raw, rawsize;
    };
    std::vector<Sec> secs;
    uint64_t base = 0;
    bool in(size_t at, size_t n) const { return at <= bytes.size() && n <= bytes.size() - at; }
    uint16_t u16(size_t at) const { return in(at, 2) ? static_cast<uint16_t>(bytes[at] | (bytes[at + 1] << 8)) : 0; }
    uint32_t u32(size_t at) const {
        return in(at, 4) ? static_cast<uint32_t>(bytes[at]) | (static_cast<uint32_t>(bytes[at + 1]) << 8) |
                               (static_cast<uint32_t>(bytes[at + 2]) << 16) | (static_cast<uint32_t>(bytes[at + 3]) << 24)
                         : 0;
    }
    uint64_t u64(size_t at) const { return static_cast<uint64_t>(u32(at)) | (static_cast<uint64_t>(u32(at + 4)) << 32); }
    // File offset of an RVA, or SIZE_MAX.
    size_t off(uint32_t rva) const {
        for (const Sec& s : secs) {
            const uint32_t span = std::max(s.vsize, s.rawsize);
            if (rva >= s.rva && rva < s.rva + span) {
                if (rva - s.rva >= s.rawsize) return SIZE_MAX;  // zero-filled tail, not in the file
                return static_cast<size_t>(s.raw) + (rva - s.rva);
            }
        }
        return SIZE_MAX;
    }
    std::string str(uint32_t rva) const {
        size_t at = off(rva);
        std::string text;
        while (at != SIZE_MAX && at < bytes.size() && bytes[at] != 0 && text.size() < 4096) text.push_back(static_cast<char>(bytes[at++]));
        return text;
    }
};

Facts read_facts(const std::string& path) {
    Facts f;
    Image img;
    img.bytes = okayms::read_file(path, &f.error);
    if (!f.error.empty()) return f;
    if (img.bytes.size() < 0x40 || img.bytes[0] != 'M' || img.bytes[1] != 'Z') {
        f.error = path + ": not an MZ file";
        return f;
    }
    const uint32_t pe = img.u32(0x3C);
    if (img.u32(pe) != 0x00004550u) {
        f.error = path + ": no PE signature";
        return f;
    }
    f.machine = img.u16(pe + 4);
    const uint16_t nsec = img.u16(pe + 6);
    const uint16_t opt_size = img.u16(pe + 20);
    const uint16_t chars = img.u16(pe + 22);
    const size_t opt = pe + 24;
    if (img.u16(opt) != 0x20B) {
        f.error = path + ": not PE32+";
        return f;
    }
    f.kind = (chars & 0x2000) != 0 ? "dll" : "exe";
    f.entry = img.u32(opt + 16) != 0;
    img.base = img.u64(opt + 24);
    f.subsystem = img.u16(opt + 68);
    const uint32_t ndirs = img.u32(opt + 108);
    auto dir = [&](uint32_t i, uint32_t* rva, uint32_t* size) {
        *rva = i < ndirs ? img.u32(opt + 112 + i * 8) : 0;
        *size = i < ndirs ? img.u32(opt + 112 + i * 8 + 4) : 0;
    };
    const size_t sh = opt + opt_size;
    for (uint16_t i = 0; i < nsec; ++i) {
        const size_t at = sh + i * 40u;
        if (!img.in(at, 40)) break;
        std::string name(reinterpret_cast<const char*>(img.bytes.data() + at), 8);
        name = name.substr(0, name.find('\0'));
        const uint32_t ch = img.u32(at + 36);
        std::string rwx;
        rwx += (ch & 0x40000000u) ? 'r' : '-';
        rwx += (ch & 0x80000000u) ? 'w' : '-';
        rwx += (ch & 0x20000000u) ? 'x' : '-';
        f.sections.push_back(name + " " + rwx);
        img.secs.push_back({img.u32(at + 12), img.u32(at + 8), img.u32(at + 20), img.u32(at + 16)});
    }
    uint32_t rva = 0, size = 0;
    dir(1, &rva, &size);  // imports
    if (rva != 0) {
        for (uint32_t d = 0;; ++d) {
            const size_t at = img.off(rva + d * 20u);
            if (at == SIZE_MAX || !img.in(at, 20)) break;
            const uint32_t ilt = img.u32(at), name = img.u32(at + 12), iat = img.u32(at + 16);
            if (ilt == 0 && name == 0 && iat == 0) break;
            const std::string dll = okayms::lower_ascii(img.str(name));
            const uint32_t table = ilt != 0 ? ilt : iat;
            for (uint32_t k = 0; k < 65536; ++k) {
                const size_t e = img.off(table + k * 8u);
                if (e == SIZE_MAX) break;
                const uint64_t entry = img.u64(e);
                if (entry == 0) break;
                if ((entry >> 63) != 0) f.imports.insert(dll + "!#" + std::to_string(entry & 0xFFFF));
                else f.imports.insert(dll + "!" + img.str(static_cast<uint32_t>(entry) + 2));
            }
        }
    }
    dir(13, &rva, &size);  // delay-load imports: {attributes, name, module handle, address table, name table, ...}
    if (rva != 0) {
        for (uint32_t d = 0; d < 4096; ++d) {
            const size_t at = img.off(rva + d * 32u);
            if (at == SIZE_MAX || !img.in(at, 32)) break;
            const uint32_t name = img.u32(at + 4), names = img.u32(at + 16);
            if (name == 0 && names == 0) break;
            const std::string dll = okayms::lower_ascii(img.str(name));
            for (uint32_t k = 0; k < 65536; ++k) {
                const size_t e = img.off(names + k * 8u);
                if (e == SIZE_MAX) break;
                const uint64_t entry = img.u64(e);
                if (entry == 0) break;
                if ((entry >> 63) != 0) f.delay_imports.insert(dll + "!#" + std::to_string(entry & 0xFFFF));
                else f.delay_imports.insert(dll + "!" + img.str(static_cast<uint32_t>(entry) + 2));
            }
        }
    }
    dir(0, &rva, &size);  // exports
    if (rva != 0) {
        const size_t at = img.off(rva);
        if (at != SIZE_MAX) {
            const uint32_t base = img.u32(at + 16), nfun = img.u32(at + 20), nnames = img.u32(at + 24);
            const uint32_t fun = img.u32(at + 28), names = img.u32(at + 32), ords = img.u32(at + 36);
            std::set<uint32_t> named;
            for (uint32_t i = 0; i < nnames && i < 65536; ++i) {
                f.exports.insert(img.str(img.u32(img.off(names + i * 4))));
                named.insert(img.u16(img.off(ords + i * 2)));
            }
            for (uint32_t i = 0; i < nfun && i < 65536; ++i)
                if (named.count(i) == 0 && img.u32(img.off(fun + i * 4)) != 0) f.exports.insert("#" + std::to_string(base + i));
        }
    }
    dir(9, &rva, &size);  // TLS
    if (rva != 0) {
        f.tls = true;
        const size_t at = img.off(rva);
        const uint64_t callbacks = at == SIZE_MAX ? 0 : img.u64(at + 24);
        if (callbacks != 0 && callbacks > img.base) {
            for (uint32_t k = 0; k < 1024; ++k) {
                const size_t e = img.off(static_cast<uint32_t>(callbacks - img.base) + k * 8u);
                if (e == SIZE_MAX || img.u64(e) == 0) break;
                ++f.tls_callbacks;
            }
        }
    }
    dir(3, &rva, &size);  // exceptions
    if (rva != 0 && size >= 12) {
        f.exceptions = size / 12u;
        uint32_t last = 0;
        for (size_t i = 0; i < f.exceptions; ++i) {
            const size_t e = img.off(rva + static_cast<uint32_t>(i * 12));
            const uint32_t begin = e == SIZE_MAX ? 0 : img.u32(e);
            if (begin < last) f.exceptions_sorted = false;
            last = begin;
        }
    }
    dir(2, &rva, &size);  // resources
    if (rva != 0 && size != 0) {
        // The bytes from the directory to the end of its section (the data entries point into the same section).
        for (const Image::Sec& sec : img.secs) {
            if (rva < sec.rva || rva >= sec.rva + std::max(sec.vsize, sec.rawsize)) continue;
            const size_t from = img.off(rva);
            const size_t end = static_cast<size_t>(sec.raw) + sec.rawsize;
            if (from == SIZE_MAX || end > img.bytes.size() || from > end) break;
            const std::vector<uint8_t> bytes(img.bytes.begin() + static_cast<long>(from), img.bytes.begin() + static_cast<long>(end));
            const auto leaves = okayms::read_image_resources(bytes, rva);
            if (!leaves.ok()) {
                f.resources.insert("UNREADABLE " + leaves.error);
                break;
            }
            for (const okayms::ResourceLeaf& leaf : leaves.value) {
                uint32_t hash = 2166136261u;  // dup-allow: okay-ms is standalone (no engine library)
                for (uint8_t byte : leaf.data) hash = (hash ^ byte) * 16777619u;  // dup-allow: okay-ms is standalone
                char tail[64];
                std::snprintf(tail, sizeof tail, " size %zu fnv %08x", leaf.data.size(), hash);
                f.resources.insert(okayms::resource_id_text(leaf.type) + " " + okayms::resource_id_text(leaf.name) + " " +
                                   okayms::resource_id_text(leaf.language) + tail);
            }
            break;
        }
    }
    dir(5, &rva, &size);
    f.base_relocations = rva != 0 && size != 0;
    dir(10, &rva, &size);
    f.load_config = rva != 0 && size != 0;
    f.ok = true;
    return f;
}

// --check: the layout rules of "PE Format" that the Windows loader enforces before a program starts (it refuses an
// image that breaks one with "%1 is not a valid Win32 application"; Wine is more lenient, so the Linux tests check them
// here). From the document's "Optional Header Windows-Specific Fields" (ImageBase a multiple of 64 K, SectionAlignment
// at least FileAlignment, FileAlignment a power of 2 from 512 to 64 K, SizeOfImage a multiple of SectionAlignment,
// SizeOfHeaders a multiple of FileAlignment covering the headers) and "Section Table" ("the VAs for sections must be
// assigned by the linker so that they are in ascending order and adjacent, and they must be a multiple of the
// SectionAlignment value"; SizeOfRawData and PointerToRawData multiples of FileAlignment). A section's span is its
// VirtualSize, or SizeOfRawData when VirtualSize is 0; a span of 0 is an empty section, which cannot be adjacent to
// the next. Each problem is one line in `problems`.
void check_layout(const std::vector<uint8_t>& bytes, std::vector<std::string>* problems) {
    Image img;
    img.bytes = bytes;
    auto bad = [&](const std::string& text) { problems->push_back(text); };
    auto hex = [](uint64_t v) {
        char text[32];
        std::snprintf(text, sizeof text, "0x%llx", static_cast<unsigned long long>(v));
        return std::string(text);
    };
    if (bytes.size() < 0x40 || bytes[0] != 'M' || bytes[1] != 'Z') return bad("not an MZ file");
    const uint32_t pe = img.u32(0x3C);
    if (!img.in(pe, 24) || img.u32(pe) != 0x00004550u) return bad("no PE signature at e_lfanew " + hex(pe));
    const uint16_t nsec = img.u16(pe + 6);
    const uint16_t opt_size = img.u16(pe + 20);
    const uint16_t chars = img.u16(pe + 22);
    const size_t opt = pe + 24;
    if ((chars & 0x0002) == 0) bad("Characteristics lacks IMAGE_FILE_EXECUTABLE_IMAGE");
    if (img.u16(opt) != 0x20B) return bad("not PE32+");
    if (opt_size < 112 || !img.in(opt, opt_size)) return bad("SizeOfOptionalHeader " + hex(opt_size) + " is too small or outside the file");
    const uint64_t base = img.u64(opt + 24);
    const uint32_t sa = img.u32(opt + 32);
    const uint32_t fa = img.u32(opt + 36);
    const uint32_t size_of_image = img.u32(opt + 56);
    const uint32_t size_of_headers = img.u32(opt + 60);
    const uint32_t entry = img.u32(opt + 16);
    const uint32_t ndirs = img.u32(opt + 108);
    if (base % 0x10000u != 0) bad("ImageBase " + hex(base) + " is not a multiple of 64 K");
    if (fa < 512 || fa > 0x10000u || (fa & (fa - 1)) != 0) bad("FileAlignment " + hex(fa) + " is not a power of 2 from 512 to 64 K");
    if (sa < fa || (sa & (sa - 1)) != 0) return bad("SectionAlignment " + hex(sa) + " is not a power of 2 at least FileAlignment");
    if (size_of_image % sa != 0) bad("SizeOfImage " + hex(size_of_image) + " is not a multiple of SectionAlignment");
    if (fa != 0 && size_of_headers % fa != 0) bad("SizeOfHeaders " + hex(size_of_headers) + " is not a multiple of FileAlignment");
    const size_t table = opt + opt_size;
    const uint64_t headers_end = table + 40u * static_cast<uint64_t>(nsec);
    if (size_of_headers < headers_end) bad("SizeOfHeaders " + hex(size_of_headers) + " does not cover the section table (ends at " + hex(headers_end) + ")");
    if (size_of_headers > bytes.size()) bad("SizeOfHeaders " + hex(size_of_headers) + " is beyond the end of the file");
    if (ndirs > 16 || 112u + 8u * static_cast<uint64_t>(ndirs) > opt_size) bad("NumberOfRvaAndSizes " + hex(ndirs) + " does not fit the optional header");
    if (nsec == 0) bad("no sections");
    uint64_t next = (static_cast<uint64_t>(size_of_headers) + sa - 1) / sa * sa;
    for (uint16_t i = 0; i < nsec; ++i) {
        const size_t at = table + i * 40u;
        if (!img.in(at, 40)) return bad("section table is outside the file");
        std::string name(reinterpret_cast<const char*>(bytes.data() + at), 8);
        name = "section " + std::to_string(i + 1) + " " + name.substr(0, name.find('\0'));
        const uint32_t vsize = img.u32(at + 8);
        const uint32_t va = img.u32(at + 12);
        const uint32_t raw_size = img.u32(at + 16);
        const uint32_t raw_at = img.u32(at + 20);
        const uint32_t span = vsize != 0 ? vsize : raw_size;
        if (va % sa != 0) bad(name + ": VirtualAddress " + hex(va) + " is not a multiple of SectionAlignment");
        if (va != next) bad(name + ": VirtualAddress " + hex(va) + " is not adjacent to the section before (expected " + hex(next) + ")");
        if (span == 0) bad(name + ": empty (VirtualSize and SizeOfRawData are 0)");
        if (raw_size % fa != 0) bad(name + ": SizeOfRawData " + hex(raw_size) + " is not a multiple of FileAlignment");
        if (raw_size != 0 && raw_at % fa != 0) bad(name + ": PointerToRawData " + hex(raw_at) + " is not a multiple of FileAlignment");
        if (raw_size != 0 && static_cast<uint64_t>(raw_at) + raw_size > bytes.size())
            bad(name + ": raw data " + hex(raw_at) + "+" + hex(raw_size) + " is beyond the end of the file (" + hex(bytes.size()) + ")");
        if (raw_size != 0 && raw_at < size_of_headers) bad(name + ": raw data starts inside the headers");
        next = static_cast<uint64_t>(va) + (static_cast<uint64_t>(span) + sa - 1) / sa * sa;
    }
    if (nsec != 0 && size_of_image != next) bad("SizeOfImage " + hex(size_of_image) + " is not where the last section ends (" + hex(next) + ")");
    if (entry != 0 && entry >= size_of_image) bad("AddressOfEntryPoint " + hex(entry) + " is outside the image");
    for (uint32_t d = 0; d < ndirs && d < 16; ++d) {
        const uint32_t rva = img.u32(opt + 112 + d * 8);
        const uint32_t size = img.u32(opt + 112 + d * 8 + 4);
        if (d == 4 || size == 0) continue;  // directory 4 (certificates) holds a file offset, not an RVA
        if (static_cast<uint64_t>(rva) + size > size_of_image) bad("data directory " + std::to_string(d) + " " + hex(rva) + "+" + hex(size) + " is outside the image");
    }
}

void print(const Facts& f) {
    std::printf("kind %s\nmachine %04x\nsubsystem %u\nentry %s\n", f.kind.c_str(), f.machine, f.subsystem, f.entry ? "yes" : "no");
    for (const std::string& s : f.sections) std::printf("section %s\n", s.c_str());
    for (const std::string& s : f.imports) std::printf("import %s\n", s.c_str());
    for (const std::string& s : f.delay_imports) std::printf("delay-import %s\n", s.c_str());
    for (const std::string& s : f.exports) std::printf("export %s\n", s.c_str());
    std::printf("tls %s callbacks %zu\n", f.tls ? "yes" : "no", f.tls_callbacks);
    std::printf("exceptions %zu %s\n", f.exceptions, f.exceptions_sorted ? "sorted" : "NOT-SORTED");
    std::printf("base-relocations %s\nload-config %s\n", f.base_relocations ? "yes" : "no", f.load_config ? "yes" : "no");
    for (const std::string& r : f.resources) std::printf("resource %s\n", r.c_str());
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 2) {
        const Facts f = read_facts(argv[1]);
        if (!f.ok) {
            std::fprintf(stderr, "okay-pedump: %s\n", f.error.c_str());
            return 2;
        }
        print(f);
        return 0;
    }
    if (argc == 3 && std::string(argv[1]) == "--check") {
        std::string error;
        const std::vector<uint8_t> bytes = okayms::read_file(argv[2], &error);
        if (!error.empty()) {
            std::fprintf(stderr, "okay-pedump: %s\n", error.c_str());
            return 2;
        }
        std::vector<std::string> problems;
        check_layout(bytes, &problems);
        for (const std::string& p : problems) std::printf("BAD %s\n", p.c_str());
        std::printf("%s\n", problems.empty() ? "layout ok" : "layout BAD");
        return problems.empty() ? 0 : 1;
    }
    if (argc == 4 && std::string(argv[1]) == "--compare") {
        const Facts a = read_facts(argv[2]);
        const Facts b = read_facts(argv[3]);
        if (!a.ok || !b.ok) {
            std::fprintf(stderr, "okay-pedump: %s\n", (!a.ok ? a.error : b.error).c_str());
            return 2;
        }
        int differ = 0;
        auto same = [&](const char* what, const std::string& x, const std::string& y) {
            if (x == y) return;
            std::printf("DIFFERS %s: %s vs %s\n", what, x.c_str(), y.c_str());
            differ = 1;
        };
        same("kind", a.kind, b.kind);
        same("machine", std::to_string(a.machine), std::to_string(b.machine));
        same("subsystem", std::to_string(a.subsystem), std::to_string(b.subsystem));
        same("entry", a.entry ? "yes" : "no", b.entry ? "yes" : "no");
        same("tls", a.tls ? "yes" : "no", b.tls ? "yes" : "no");
        same("tls callbacks", std::to_string(a.tls_callbacks), std::to_string(b.tls_callbacks));
        same("exception table", a.exceptions > 0 ? "yes" : "no", b.exceptions > 0 ? "yes" : "no");
        same("exception table sorted", b.exceptions_sorted ? "yes" : "no", "yes");
        same("base relocations", a.base_relocations ? "yes" : "no", b.base_relocations ? "yes" : "no");
        for (const std::string& e : a.exports)
            if (b.exports.count(e) == 0) same("export", e, "(missing)");
        for (const std::string& e : b.exports)
            if (a.exports.count(e) == 0) same("export", "(missing)", e);
        for (const std::string& i : a.imports)
            if (b.imports.count(i) == 0) same("import", i, "(missing)");
        for (const std::string& i : b.imports)
            if (a.imports.count(i) == 0) std::printf("note: extra import %s\n", i.c_str());
        for (const std::string& i : a.delay_imports)
            if (b.delay_imports.count(i) == 0) same("delay-import", i, "(missing)");
        for (const std::string& i : b.delay_imports)
            if (a.delay_imports.count(i) == 0) std::printf("note: extra delay-import %s\n", i.c_str());
        for (const std::string& r : a.resources)
            if (b.resources.count(r) == 0) same("resource", r, "(missing or different)");
        for (const std::string& r : b.resources)
            if (a.resources.count(r) == 0) same("resource", "(missing or different)", r);
        if (a.load_config != b.load_config) std::printf("note: load config %s vs %s\n", a.load_config ? "yes" : "no", b.load_config ? "yes" : "no");
        std::printf("%s\n", differ ? "facts differ" : "facts agree");
        return differ;
    }
    std::fprintf(stderr, "usage: okay-pedump image | okay-pedump --compare reference image | okay-pedump --check image\n");
    return 2;
}
