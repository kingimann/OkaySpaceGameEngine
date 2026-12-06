// check_pdb: our own reader for the PDB the native compiler writes beside a windows-x64 .exe, and a cross-check with the
// .exe itself and its run-time trace table.
//   check_pdb <program.exe> <program.pdb> [expected.vars]
// It reads:
//   - the .exe: the section table, the debug directory's RSDS CodeView record (GUID, age, PDB path), the image base,
//     and the trace table the panic routine walks (found by its "OKTR" magic; OkayCodegen obj/image.hpp);
//   - the PDB's MSF container (superblock, free block map, stream directory) and its streams: the PDB info stream (the
//     GUID and age must match the .exe's; "/names" found through the named stream map's hash table), DBI (header,
//     the module, section contributions, the file list, the section headers stream, which must equal the .exe's table),
//     the module's CodeView symbols (every S_GPROC32 with its S_END, every S_LOCAL and S_DEFRANGE_* inside its function,
//     every record inside the stream), its C13 lines (DEBUG_S_FILECHKSMS, DEBUG_S_LINES), the string table, TPI (every
//     record names only earlier records, the hash stream has a value per record and a named structure's value is its
//     name's hash), the global and public symbol hash tables (every record found in the bucket of its name's hash);
// and checks that the line rows are the trace table's rows: every PDB row (but a function's first byte, which gets the
// function's own line) is the trace table's last row at that address, with the same line and file, and every address
// of the trace table inside a PDB function has a PDB row, or the PDB row before it says the same line and file (rows
// that repeat the line before them are merged). For each line `FUNCTION VARIABLE TYPE` of an expected.vars
// file: the function of that name has that parameter or variable, with a location, of a type of that name (a pointer
// is `*T`, an array `T[N]`; a simple type has its C name: int, long, double, bool, ...).
// Prints "ok: ..." or a reason on standard error; exit code 1 on a failure.
// Written from Microsoft's "PE Format" (the debug directory), the LLVM project's documentation of the PDB format ("The
// PDB File Format": MSF, PDB info, TPI, DBI, module information and the hash tables) and the CodeView record layouts
// as Microsoft publishes them. Our own code; it shares nothing with the writer (OkayCodegen obj/pdb.cpp).
#include "reader_util.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

using Bytes = std::vector<unsigned char>;

bool readFile(const std::string& path, Bytes& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

// The name hash of the format's hash tables: the bytes as little-endian 32-bit words xored together, then the 16-bit
// and 8-bit rest, lower-cased by or-ing 0x20 into every byte, and folded (LLVM's "hashStringV1").
std::uint32_t nameHash(const std::string& s) {
    std::uint32_t h = 0;
    const std::size_t n = s.size();
    std::size_t i = 0;
    auto byte = [&](std::size_t k) { return static_cast<std::uint32_t>(static_cast<unsigned char>(s[k])); };
    while (n - i >= 4) {
        h ^= byte(i) | byte(i + 1) << 8 | byte(i + 2) << 16 | byte(i + 3) << 24;
        i += 4;
    }
    if (n - i >= 2) {
        h ^= byte(i) | byte(i + 1) << 8;
        i += 2;
    }
    if (n - i == 1) h ^= byte(i);
    h |= 0x20202020u;
    h ^= h >> 11;
    h ^= h >> 16;
    return h;
}

std::string cstr(const Bytes& b, std::size_t at, std::size_t end) {
    std::string s;
    while (at < end && at < b.size() && b[at]) s += static_cast<char>(b[at++]);
    return s;
}

struct Msf {
    std::vector<Bytes> streams;
};

std::string readMsf(const Bytes& f, Msf& m) {
    static const char magic[] = "Microsoft C/C++ MSF 7.00\r\n\x1a" "DS";
    if (f.size() < 56 || std::memcmp(f.data(), magic, sizeof magic - 1) != 0) return "not an MSF 7.00 file";
    const std::uint32_t bs = static_cast<std::uint32_t>(le(f, 32, 4));
    const std::uint32_t fpm = static_cast<std::uint32_t>(le(f, 36, 4));
    const std::uint32_t nblocks = static_cast<std::uint32_t>(le(f, 40, 4));
    const std::uint32_t dirBytes = static_cast<std::uint32_t>(le(f, 44, 4));
    const std::uint32_t mapAddr = static_cast<std::uint32_t>(le(f, 52, 4));
    if (bs != 512 && bs != 1024 && bs != 2048 && bs != 4096) return "block size " + std::to_string(bs);
    if (fpm != 1 && fpm != 2) return "free block map block " + std::to_string(fpm);
    if (static_cast<std::uint64_t>(nblocks) * bs != f.size()) return "the file is not its block count times the block size";
    std::set<std::uint32_t> used{0, mapAddr};
    auto block = [&](std::uint32_t b) -> const unsigned char* { return b < nblocks ? f.data() + static_cast<std::size_t>(b) * bs : nullptr; };
    Bytes dir;
    const std::uint32_t dirBlocks = (dirBytes + bs - 1) / bs;
    for (std::uint32_t i = 0; i < dirBlocks; ++i) {
        const std::uint32_t b = static_cast<std::uint32_t>(le(f, static_cast<std::size_t>(mapAddr) * bs + 4 * i, 4));
        if (!block(b)) return "directory block out of the file";
        used.insert(b);
        dir.insert(dir.end(), block(b), block(b) + bs);
    }
    dir.resize(dirBytes);
    if (dir.size() < 4) return "empty stream directory";
    const std::uint32_t n = static_cast<std::uint32_t>(le(dir, 0, 4));
    std::size_t at = 4 + 4 * static_cast<std::size_t>(n);
    if (at > dir.size()) return "stream directory cut short";
    for (std::uint32_t s = 0; s < n; ++s) {
        std::uint32_t size = static_cast<std::uint32_t>(le(dir, 4 + 4 * s, 4));
        if (size == 0xFFFFFFFFu) size = 0;
        Bytes data;
        for (std::uint32_t k = 0; k < (size + bs - 1) / bs; ++k) {
            if (at + 4 > dir.size()) return "stream directory cut short";
            const std::uint32_t b = static_cast<std::uint32_t>(le(dir, at, 4));
            at += 4;
            if (!block(b) || b % bs == 1 || b % bs == 2) return "stream " + std::to_string(s) + " uses block " + std::to_string(b);
            if (!used.insert(b).second) return "block " + std::to_string(b) + " used twice";
            data.insert(data.end(), block(b), block(b) + bs);
        }
        data.resize(size);
        m.streams.push_back(std::move(data));
    }
    // every block a stream uses is marked used (bit clear) in the free block map
    const unsigned char* map = block(fpm);
    for (std::uint32_t b : used)
        if (map[b / 8] & (1u << (b % 8))) return "block " + std::to_string(b) + " is in use but marked free";
    return "";
}

// ---- the .exe
struct Pe {
    std::uint64_t imageBase = 0;
    Bytes sectionTable;
    struct Sec {
        std::string name;
        std::uint32_t rva, vsize, raw, rawSize;
    };
    std::vector<Sec> secs;
    unsigned char guid[16] = {};
    std::uint32_t age = 0;
    std::string pdbPath;
    std::uint64_t traceStart = 0;  // the trace table's fields
    std::uint32_t startOff = 0;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> traceFuncs;
    struct Row {
        std::uint32_t addr, file, line, col;
    };
    std::vector<Row> rows;
    std::vector<std::string> files;
    std::uint32_t codeBaseRva = 0;
};

std::string readPe(const Bytes& f, Pe& pe) {
    if (f.size() < 0x40 || f[0] != 'M' || f[1] != 'Z') return "not a PE file";
    const std::size_t p = le(f, 0x3C, 4);
    if (p + 24 > f.size() || std::memcmp(f.data() + p, "PE\0\0", 4) != 0) return "no PE signature";
    const std::size_t count = le(f, p + 6, 2);
    const std::size_t optSize = le(f, p + 20, 2);
    const std::size_t opt = p + 24;
    if (le(f, opt, 2) != 0x20B) return "not PE32+";
    pe.imageBase = le(f, opt + 24, 8);
    const std::size_t table = opt + optSize;
    if (table + 40 * count > f.size()) return "section table cut short";
    pe.sectionTable.assign(f.begin() + static_cast<std::ptrdiff_t>(table), f.begin() + static_cast<std::ptrdiff_t>(table + 40 * count));
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t s = table + 40 * i;
        Pe::Sec sec{cstr(f, s, s + 8), static_cast<std::uint32_t>(le(f, s + 12, 4)), static_cast<std::uint32_t>(le(f, s + 8, 4)),
                    static_cast<std::uint32_t>(le(f, s + 20, 4)), static_cast<std::uint32_t>(le(f, s + 16, 4))};
        pe.secs.push_back(sec);
    }
    // "PE Format": the sections' VirtualAddresses ascend and are adjacent, each covering its VirtualSize rounded up to
    // SectionAlignment; Windows refuses an image with a hole ("%1 is not a valid Win32 application")
    const std::uint64_t align = le(f, opt + 32, 4);
    if (align == 0) return "SectionAlignment is 0";
    for (std::size_t i = 0; i + 1 < pe.secs.size(); ++i) {
        const std::uint64_t end = (static_cast<std::uint64_t>(pe.secs[i].rva) + pe.secs[i].vsize + align - 1) / align * align;
        if (pe.secs[i + 1].rva != end)
            return "sections " + pe.secs[i].name + " and " + pe.secs[i + 1].name + " are not adjacent (a hole or an overlap)";
    }
    auto fileOf = [&](std::uint32_t rva, std::size_t& at) {
        for (const Pe::Sec& s : pe.secs)
            if (rva >= s.rva && rva < s.rva + s.rawSize) {
                at = s.raw + (rva - s.rva);
                return true;
            }
        return false;
    };
    // data directory 6: the debug directory (28-byte entries); type 2 is CodeView
    const std::uint32_t dirRva = static_cast<std::uint32_t>(le(f, opt + 112 + 8 * 6, 4));
    const std::uint32_t dirSize = static_cast<std::uint32_t>(le(f, opt + 112 + 8 * 6 + 4, 4));
    std::size_t d = 0;
    if (dirRva == 0 || dirSize < 28 || !fileOf(dirRva, d)) return "no debug directory";
    bool found = false;
    for (std::size_t e = 0; e + 28 <= dirSize; e += 28) {
        if (le(f, d + e + 12, 4) != 2) continue;
        const std::size_t rec = le(f, d + e + 24, 4);
        const std::size_t len = le(f, d + e + 16, 4);
        if (rec + len > f.size() || len < 25 || std::memcmp(f.data() + rec, "RSDS", 4) != 0) return "bad RSDS record";
        std::memcpy(pe.guid, f.data() + rec + 4, 16);
        pe.age = static_cast<std::uint32_t>(le(f, rec + 20, 4));
        pe.pdbPath = cstr(f, rec + 24, rec + len);
        found = true;
    }
    if (!found) return "no CodeView entry in the debug directory";
    // the trace table: "OKTR" 8 bytes into it
    for (std::size_t i = 8; i + 48 <= f.size(); ++i) {
        if (std::memcmp(f.data() + i, "OKTR", 4) != 0 || le(f, i + 4, 4) != 1) continue;
        const std::size_t t = i - 8;
        pe.traceStart = le(f, t, 8);
        pe.startOff = static_cast<std::uint32_t>(le(f, t + 16, 4));
        const std::size_t nf = le(f, t + 20, 4), nr = le(f, t + 24, 4), nfiles = le(f, t + 28, 4);
        const std::size_t fo = t + le(f, t + 32, 4), ro = t + le(f, t + 36, 4), fio = t + le(f, t + 40, 4);
        if (fo + 16 * nf > f.size() || ro + 16 * nr > f.size() || fio + 8 * nfiles > f.size()) return "trace table cut short";
        for (std::size_t k = 0; k < nf; ++k)
            pe.traceFuncs.push_back({static_cast<std::uint32_t>(le(f, fo + 16 * k, 4)), static_cast<std::uint32_t>(le(f, fo + 16 * k + 4, 4))});
        for (std::size_t k = 0; k < nr; ++k)
            pe.rows.push_back({static_cast<std::uint32_t>(le(f, ro + 16 * k, 4)), static_cast<std::uint32_t>(le(f, ro + 16 * k + 4, 4)),
                               static_cast<std::uint32_t>(le(f, ro + 16 * k + 8, 4)), static_cast<std::uint32_t>(le(f, ro + 16 * k + 12, 4))});
        for (std::size_t k = 0; k < nfiles; ++k) {
            const std::size_t no = t + le(f, fio + 8 * k, 4), nl = le(f, fio + 8 * k + 4, 4);
            if (no + nl > f.size()) return "trace table file name cut short";
            pe.files.push_back(std::string(reinterpret_cast<const char*>(f.data() + no), nl));
        }
        // the code's place: _start's address (filled in by the linker: no base relocation is applied to this image)
        // minus the image base is _start's address relative to the image; minus its offset in the code, the code's
        pe.codeBaseRva = static_cast<std::uint32_t>(pe.traceStart - pe.imageBase - pe.startOff);
        return "";
    }
    return "no trace table";
}

// ---- types
struct Types {
    std::map<std::uint32_t, Bytes> recs;  // index -> the record's fields (after kind)
    std::map<std::uint32_t, std::uint16_t> kinds;
};

std::string simpleName(std::uint32_t ti) {
    const std::uint32_t mode = (ti >> 8) & 0xF, kind = ti & 0xFF;
    static const std::map<std::uint32_t, std::string> names = {
        {0x03, "void"}, {0x10, "signed char"}, {0x20, "unsigned char"}, {0x30, "bool"}, {0x40, "float"}, {0x41, "double"},
        {0x68, "sbyte"}, {0x69, "byte"}, {0x72, "short"}, {0x73, "unsigned short"}, {0x74, "int"}, {0x75, "unsigned int"},
        {0x76, "long"}, {0x77, "unsigned long"}, {0x7a, "char16"}, {0x7b, "char"}, {0x23, "unsigned long"}, {0x00, "?"}};
    auto it = names.find(kind);
    std::string n = it == names.end() ? "?" + std::to_string(kind) : it->second;
    return mode ? "*" + n : n;
}

// A numeric leaf at `at` (advanced past it).
bool numeric(const Bytes& b, std::size_t& at, std::uint64_t& v) {
    if (at + 2 > b.size()) return false;
    const std::uint32_t k = static_cast<std::uint32_t>(le(b, at, 2));
    at += 2;
    if (k < 0x8000) {
        v = k;
        return true;
    }
    int n = k == 0x8000 ? 1 : (k == 0x8001 || k == 0x8002) ? 2 : (k == 0x8003 || k == 0x8004) ? 4 : (k == 0x8009 || k == 0x800A) ? 8 : 0;
    if (!n || at + static_cast<std::size_t>(n) > b.size()) return false;
    v = le(b, at, n);
    at += static_cast<std::size_t>(n);
    return true;
}

std::string typeName(const Types& t, std::uint32_t ti, int depth = 0) {
    if (ti < 0x1000) return simpleName(ti);
    auto r = t.recs.find(ti);
    if (r == t.recs.end() || depth > 20) return "?";
    const Bytes& b = r->second;
    switch (t.kinds.at(ti)) {
    case 0x1002: return "*" + typeName(t, static_cast<std::uint32_t>(le(b, 0, 4)), depth + 1);
    case 0x1503: {
        const std::uint32_t elem = static_cast<std::uint32_t>(le(b, 0, 4));
        std::size_t at = 8;
        std::uint64_t bytes = 0;
        numeric(b, at, bytes);
        // the element's size: a simple type's from its kind, a structure's from its record
        std::uint64_t es = 0;
        if (elem < 0x1000) {
            static const std::map<std::uint32_t, int> sizes = {{0x10, 1}, {0x20, 1}, {0x30, 1}, {0x40, 4}, {0x41, 8}, {0x68, 1},
                                                               {0x69, 1}, {0x72, 2}, {0x73, 2}, {0x74, 4}, {0x75, 4}, {0x76, 8},
                                                               {0x77, 8}, {0x7a, 2}, {0x7b, 4}, {0x23, 8}};
            auto s = sizes.find(elem & 0xFF);
            es = ((elem >> 8) & 0xF) ? 8 : (s == sizes.end() ? 0 : static_cast<std::uint64_t>(s->second));
        }
        std::string n = typeName(t, elem, depth + 1);
        return n + "[" + (es ? std::to_string(bytes / es) : std::to_string(bytes) + "b") + "]";
    }
    case 0x1505: case 0x1506: case 0x1507: {
        std::size_t at = t.kinds.at(ti) == 0x1505 ? 16 : t.kinds.at(ti) == 0x1506 ? 8 : 12;
        std::uint64_t size = 0;
        if (t.kinds.at(ti) != 0x1507 && !numeric(b, at, size)) return "?";
        return cstr(b, at, b.size());
    }
    default: return "?";
    }
}

std::string readTypes(const Bytes& tpi, const Bytes* hash, Types& t, int& udts) {
    if (tpi.size() < 56 || le(tpi, 0, 4) != 20040203 || le(tpi, 4, 4) != 56) return "TPI header";
    const std::uint32_t begin = static_cast<std::uint32_t>(le(tpi, 8, 4)), end = static_cast<std::uint32_t>(le(tpi, 12, 4));
    const std::size_t bytes = le(tpi, 16, 4);
    const std::uint32_t buckets = static_cast<std::uint32_t>(le(tpi, 28, 4));
    if (begin != 0x1000 || 56 + bytes != tpi.size()) return "TPI sizes";
    std::size_t at = 56;
    std::uint32_t ti = begin;
    std::vector<std::uint32_t> wantHash;  // the hash a named structure's record must have, else ~0
    while (at < tpi.size()) {
        const std::size_t len = le(tpi, at, 2);
        if (len < 2 || at + 2 + len > tpi.size() || (len + 2) % 4) return "TPI record " + std::to_string(ti) + " length";
        const std::uint16_t kind = static_cast<std::uint16_t>(le(tpi, at + 2, 2));
        Bytes body(tpi.begin() + static_cast<std::ptrdiff_t>(at + 4), tpi.begin() + static_cast<std::ptrdiff_t>(at + 2 + len));
        // the indexes it names must be earlier ones (simple types are below 0x1000)
        auto earlier = [&](std::size_t off) { return off + 4 > body.size() || le(body, off, 4) < ti; };
        bool ok = true;
        std::uint32_t want = ~0u;
        switch (kind) {
        case 0x1002: case 0x1503: ok = earlier(0); break;
        case 0x1008: ok = earlier(0) && earlier(8); break;
        case 0x1201:
            for (std::size_t k = 0; k < le(body, 0, 4); ++k) ok = ok && earlier(4 + 4 * k);
            break;
        case 0x1203: {
            std::size_t p = 0;
            while (p < body.size()) {
                if (body[p] >= 0xF0) {  // padding
                    ++p;
                    continue;
                }
                const std::uint32_t sub = static_cast<std::uint32_t>(le(body, p, 2));
                std::uint64_t v = 0;
                if (sub == 0x150D) {
                    ok = ok && earlier(p + 4);
                    p += 8;
                } else if (sub == 0x1502) {
                    p += 4;
                } else {
                    return "TPI field list " + std::to_string(ti) + ": unknown member kind";
                }
                if (!numeric(body, p, v)) return "TPI field list numeric";
                while (p < body.size() && body[p]) ++p;
                ++p;
            }
            break;
        }
        case 0x1505: case 0x1506: case 0x1507: {
            const std::uint16_t props = static_cast<std::uint16_t>(le(body, 2, 2));
            ok = earlier(4) && (kind != 0x1507 || earlier(8));
            if (!(props & 0x80)) {
                ++udts;
                t.kinds[ti] = kind;
                t.recs[ti] = body;
                want = nameHash(typeName(t, ti)) % buckets;
            }
            break;
        }
        default: return "TPI record " + std::to_string(ti) + ": unknown kind " + std::to_string(kind);
        }
        if (!ok) return "TPI record " + std::to_string(ti) + " names a later record";
        t.kinds[ti] = kind;
        t.recs[ti] = body;
        wantHash.push_back(want);
        at += 2 + len;
        ++ti;
    }
    if (ti != end) return "TPI record count";
    if (hash) {
        const std::size_t ho = le(tpi, 32, 4), hl = le(tpi, 36, 4);
        if (hl != 4 * wantHash.size() || ho + hl > hash->size()) return "TPI hash stream: one value per record";
        for (std::size_t k = 0; k < wantHash.size(); ++k) {
            const std::uint32_t v = static_cast<std::uint32_t>(le(*hash, ho + 4 * k, 4));
            if (v >= buckets) return "TPI hash value out of range";
            if (wantHash[k] != ~0u && v != wantHash[k]) return "TPI hash of record " + std::to_string(0x1000 + k) + " is not its name's";
        }
    }
    return "";
}

// A global or public symbol hash table at `h` (`size` bytes): every record must be in its name's bucket.
std::string checkGsi(const Bytes& h, std::size_t at, std::size_t size, const Bytes& syms, std::size_t& count) {
    if (size < 16 || le(h, at, 4) != 0xFFFFFFFFu || le(h, at + 4, 4) != 0xEFFE0000u + 19990810u) return "hash header";
    const std::size_t hr = le(h, at + 8, 4), nb = le(h, at + 12, 4);
    if (16 + hr + nb != size || hr % 8) return "hash sizes";
    count = hr / 8;
    const std::size_t recs = at + 16, bitmap = recs + hr;
    const std::size_t words = (4096 + 1 + 31) / 32;
    std::vector<std::size_t> starts;
    std::vector<std::uint32_t> bucketOf;
    for (std::uint32_t b = 0; b <= 4096; ++b)
        if (le(h, bitmap + 4 * (b / 32), 4) & (1u << (b % 32))) {
            starts.push_back(le(h, bitmap + 4 * words + 4 * starts.size(), 4) / 12);
            bucketOf.push_back(b);
        }
    if (4 * words + 4 * starts.size() != nb) return "hash bucket count";
    for (std::size_t k = 0; k < starts.size(); ++k) {
        const std::size_t to = k + 1 < starts.size() ? starts[k + 1] : count;
        for (std::size_t r = starts[k]; r < to; ++r) {
            const std::size_t off = le(h, recs + 8 * r, 4) - 1;
            if (off + 4 > syms.size()) return "hash record outside the symbol records";
            const std::uint32_t kind = static_cast<std::uint32_t>(le(syms, off + 2, 2));
            const std::size_t nameAt = kind == 0x110E ? off + 14 : kind == 0x1125 ? off + 14 : 0;
            if (!nameAt) return "hash record is not S_PUB32 or S_PROCREF";
            const std::string name = cstr(syms, nameAt, syms.size());
            if (nameHash(name) % 4096 != bucketOf[k]) return "symbol " + name + " is not in its name's bucket";
        }
    }
    return "";
}

struct Local {
    std::string name;
    std::uint32_t type = 0;
    bool param = false, located = false;
};
struct Proc {
    std::string name;
    std::uint32_t rva = 0, size = 0;
    std::vector<Local> locals;
};

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) return fail("usage: check_pdb <program.exe> <program.pdb> [expected.vars]");
    Bytes exe, pdbFile;
    if (!readFile(argv[1], exe)) return fail(std::string("can't read ") + argv[1]);
    if (!readFile(argv[2], pdbFile)) return fail(std::string("can't read ") + argv[2]);
    Pe pe;
    std::string why = readPe(exe, pe);
    if (!why.empty()) return fail("exe: " + why);
    std::string pdbName = argv[2];
    pdbName = pdbName.substr(pdbName.find_last_of("/\\") + 1);
    if (pe.pdbPath.size() < pdbName.size() || pe.pdbPath.compare(pe.pdbPath.size() - pdbName.size(), pdbName.size(), pdbName) != 0)
        return fail("exe: the RSDS record names " + pe.pdbPath + ", not " + pdbName);
    Msf m;
    why = readMsf(pdbFile, m);
    if (!why.empty()) return fail("pdb: " + why);
    if (m.streams.size() < 5) return fail("pdb: fewer than 5 streams");
    const Bytes& info = m.streams[1];
    if (info.size() < 28 || le(info, 0, 4) != 20000404) return fail("pdb: PDB info stream version");
    if (le(info, 8, 4) != pe.age || std::memcmp(info.data() + 12, pe.guid, 16) != 0) return fail("pdb: GUID or age differs from the exe's");
    // the named streams: the strings, then the hash table (size, capacity, present bits, deleted bits, key/value pairs)
    std::size_t at = 28;
    const std::size_t strLen = le(info, at, 4);
    const std::size_t strs = at + 4;
    at = strs + strLen;
    const std::size_t entries = le(info, at, 4), capacity = le(info, at + 4, 4);
    const std::size_t presentWords = le(info, at + 8, 4);
    std::vector<std::uint32_t> present;
    for (std::size_t w = 0; w < presentWords; ++w) present.push_back(static_cast<std::uint32_t>(le(info, at + 12 + 4 * w, 4)));
    at += 12 + 4 * presentWords;
    const std::size_t deletedWords = le(info, at, 4);
    at += 4 + 4 * deletedWords;
    std::map<std::string, std::uint32_t> named;
    std::map<std::size_t, std::string> keyAt;
    for (std::size_t b = 0; b < capacity; ++b) {
        if (b / 32 >= present.size() || !(present[b / 32] & (1u << (b % 32)))) continue;
        const std::string name = cstr(info, strs + le(info, at, 4), strs + strLen);
        named[name] = static_cast<std::uint32_t>(le(info, at + 4, 4));
        keyAt[b] = name;
        at += 8;
    }
    if (named.size() != entries) return fail("pdb: named stream count");
    for (const auto& k : keyAt) {  // each found by probing from its hash's bucket (the low 16 bits of the hash)
        std::size_t b = (nameHash(k.second) & 0xFFFF) % capacity;
        while (b != k.first && keyAt.count(b)) b = (b + 1) % capacity;
        if (b != k.first) return fail("pdb: named stream " + k.second + " is not where its hash puts it");
    }
    if (!named.count("/names") || named["/names"] >= m.streams.size()) return fail("pdb: no /names stream");
    const Bytes& names = m.streams[named["/names"]];
    if (names.size() < 12 || le(names, 0, 4) != 0xEFFEEFFEu) return fail("pdb: /names signature");
    const std::size_t namesLen = le(names, 8, 4);
    auto nameAt = [&](std::uint32_t off) { return cstr(names, 12 + off, 12 + namesLen); };
    {  // its hash table: each name in the bucket its hash says, or after it
        std::size_t p = 12 + namesLen;
        const std::size_t nb = le(names, p, 4);
        std::map<std::size_t, std::uint32_t> ids;
        for (std::size_t b = 0; b < nb; ++b)
            if (std::uint32_t id = static_cast<std::uint32_t>(le(names, p + 4 + 4 * b, 4))) ids[b] = id;
        for (const auto& kv : ids) {
            std::size_t b = nameHash(nameAt(kv.second)) % nb;
            while (b != kv.first && ids.count(b)) b = (b + 1) % nb;
            if (b != kv.first) return fail("pdb: /names: " + nameAt(kv.second) + " is not where its hash puts it");
        }
        if (le(names, p + 4 + 4 * nb, 4) != ids.size()) return fail("pdb: /names count");
    }

    // DBI
    const Bytes& dbi = m.streams[3];
    if (dbi.size() < 64 || le(dbi, 0, 4) != 0xFFFFFFFFu || le(dbi, 4, 4) != 19990903 || le(dbi, 8, 4) != pe.age)
        return fail("pdb: DBI header");
    const std::size_t gsiStream = le(dbi, 12, 2), pubStream = le(dbi, 16, 2), symStream = le(dbi, 20, 2);
    const std::size_t modSize = le(dbi, 24, 4), scSize = le(dbi, 28, 4), smSize = le(dbi, 32, 4), fiSize = le(dbi, 36, 4);
    const std::size_t tsmSize = le(dbi, 40, 4), optSize = le(dbi, 48, 4), ecSize = le(dbi, 52, 4);
    if (le(dbi, 58, 2) != 0x8664) return fail("pdb: DBI machine is not x64");
    if (64 + modSize + scSize + smSize + fiSize + tsmSize + ecSize + optSize != dbi.size()) return fail("pdb: DBI substream sizes");
    // the module (only one: the program)
    std::size_t mi = 64;
    const std::size_t modStream = le(dbi, mi + 34, 2), symBytes = le(dbi, mi + 36, 4), c13Bytes = le(dbi, mi + 44, 4);
    const std::size_t opt = 64 + modSize + scSize + smSize + fiSize + tsmSize + ecSize;
    const std::size_t shStream = le(dbi, opt + 10, 2);
    if (shStream >= m.streams.size() || m.streams[shStream] != pe.sectionTable)
        return fail("pdb: the section headers stream is not the exe's section table");
    {  // file info: one module, its files' names
        const std::size_t fi = 64 + modSize + scSize + smSize;
        if (le(dbi, fi, 2) != 1) return fail("pdb: DBI file info: not one module");
    }
    if (modStream >= m.streams.size()) return fail("pdb: no module stream");
    const Bytes& mod = m.streams[modStream];
    if (mod.size() < symBytes + c13Bytes + 4 || le(mod, 0, 4) != 4) return fail("pdb: module stream signature or size");
    auto rvaOf = [&](std::uint32_t sec, std::uint32_t off) -> std::uint32_t {
        return sec >= 1 && sec <= pe.secs.size() ? pe.secs[sec - 1].rva + off : 0xFFFFFFFFu;
    };
    // symbols
    std::vector<Proc> procs;
    std::map<std::uint32_t, std::size_t> procAtOff;
    std::size_t s = 4;
    int depth = 0;
    std::size_t endWanted = 0;
    while (s < symBytes) {
        const std::size_t len = le(mod, s, 2);
        if (len < 2 || s + 2 + len > symBytes || (len + 2) % 4) return fail("pdb: module symbol at " + std::to_string(s) + " has a bad length");
        const std::uint32_t kind = static_cast<std::uint32_t>(le(mod, s + 2, 2));
        const std::size_t b = s + 4, e = s + 2 + len;
        switch (kind) {
        case 0x1101: case 0x113C: case 0x1012: break;  // S_OBJNAME, S_COMPILE3, S_FRAMEPROC
        case 0x1110: {  // S_GPROC32
            if (depth) return fail("pdb: a function inside a function");
            Proc p;
            endWanted = le(mod, b + 4, 4);
            p.size = static_cast<std::uint32_t>(le(mod, b + 12, 4));
            p.rva = rvaOf(static_cast<std::uint32_t>(le(mod, b + 32, 2)), static_cast<std::uint32_t>(le(mod, b + 28, 4)));
            p.name = cstr(mod, b + 35, e);
            procAtOff[static_cast<std::uint32_t>(s)] = procs.size();
            procs.push_back(p);
            depth = 1;
            break;
        }
        case 0x113E: {  // S_LOCAL
            if (!depth) return fail("pdb: a local outside a function");
            Local l;
            l.type = static_cast<std::uint32_t>(le(mod, b, 4));
            l.param = le(mod, b + 4, 2) & 1;
            l.name = cstr(mod, b + 6, e);
            procs.back().locals.push_back(l);
            break;
        }
        case 0x1141: case 0x1145: {  // S_DEFRANGE_REGISTER, S_DEFRANGE_REGISTER_REL
            if (!depth || procs.back().locals.empty()) return fail("pdb: a range with no local");
            const std::size_t r = b + (kind == 0x1141 ? 4 : 8);
            const std::uint32_t from = rvaOf(static_cast<std::uint32_t>(le(mod, r + 4, 2)), static_cast<std::uint32_t>(le(mod, r, 4)));
            const std::uint32_t n = static_cast<std::uint32_t>(le(mod, r + 6, 2));
            const Proc& p = procs.back();
            if (from < p.rva || from + n > p.rva + p.size || n == 0)
                return fail("pdb: " + p.name + "." + p.locals.back().name + ": a range outside its function");
            procs.back().locals.back().located = true;
            break;
        }
        case 0x0006:  // S_END
            if (!depth || s != endWanted) return fail("pdb: S_END not where its function says");
            depth = 0;
            break;
        default: return fail("pdb: unknown symbol kind " + std::to_string(kind));
        }
        s += 2 + len;
    }
    if (depth) return fail("pdb: a function with no S_END");
    // C13 lines: the file checksums, then the lines of each function
    std::map<std::uint32_t, std::string> checksumFile;
    std::map<std::uint32_t, std::pair<std::uint32_t, std::string>> pdbRows;  // rva -> line, file
    std::set<std::uint32_t> funcStarts;
    for (const Proc& p : procs) funcStarts.insert(p.rva);
    for (int pass = 0; pass < 2; ++pass) {
        std::size_t c = symBytes;
        while (c + 8 <= symBytes + c13Bytes) {
            const std::uint32_t kind = static_cast<std::uint32_t>(le(mod, c, 4));
            const std::size_t len = le(mod, c + 4, 4);
            const std::size_t b = c + 8;
            if (b + len > symBytes + c13Bytes) return fail("pdb: C13 subsection cut short");
            if (kind == 0xF4 && pass == 0) {
                for (std::size_t k = b; k + 6 <= b + len;) {
                    checksumFile[static_cast<std::uint32_t>(k - b)] = nameAt(static_cast<std::uint32_t>(le(mod, k, 4)));
                    k += 6 + mod[k + 4];
                    k = (k + 3) & ~static_cast<std::size_t>(3);
                }
            } else if (kind == 0xF2 && pass == 1) {
                const std::uint32_t base = rvaOf(static_cast<std::uint32_t>(le(mod, b + 4, 2)), static_cast<std::uint32_t>(le(mod, b, 4)));
                const std::uint32_t size = static_cast<std::uint32_t>(le(mod, b + 8, 4));
                if (le(mod, b + 6, 2) & 1) return fail("pdb: columns are not expected");
                if (!funcStarts.count(base)) return fail("pdb: a line table that starts at no function");
                for (std::size_t k = b + 12; k < b + len;) {
                    const std::uint32_t file = static_cast<std::uint32_t>(le(mod, k, 4));
                    const std::size_t n = le(mod, k + 4, 4), blockSize = le(mod, k + 8, 4);
                    if (!checksumFile.count(file) || blockSize != 12 + 8 * n || k + blockSize > b + len)
                        return fail("pdb: a line block with a bad file or size");
                    for (std::size_t r = 0; r < n; ++r) {
                        const std::uint32_t off = static_cast<std::uint32_t>(le(mod, k + 12 + 8 * r, 4));
                        const std::uint32_t line = static_cast<std::uint32_t>(le(mod, k + 16 + 8 * r, 4)) & 0xFFFFFF;
                        if (off >= size) return fail("pdb: a line row outside its function");
                        if (pdbRows.count(base + off)) return fail("pdb: two line rows at one address");
                        pdbRows[base + off] = {line, checksumFile[file]};
                    }
                    k += blockSize;
                }
            }
            c = b + ((len + 3) & ~static_cast<std::size_t>(3));
        }
    }
    // the rows against the trace table: the last trace row at each address
    std::map<std::uint32_t, const Pe::Row*> traceAt;
    for (const Pe::Row& r : pe.rows) traceAt[pe.codeBaseRva + r.addr] = &r;
    auto sameFile = [&](const std::string& pdbPath, std::uint32_t traceFile) {
        if (traceFile >= pe.files.size()) return false;
        std::string t = pe.files[traceFile];
        while (t.compare(0, 2, "./") == 0) t = t.substr(2);
        std::string p = pdbPath;
        for (char& ch : p)
            if (ch == '\\') ch = '/';
        return p.size() >= t.size() && p.compare(p.size() - t.size(), t.size(), t) == 0;
    };
    std::size_t matched = 0;
    for (const auto& r : pdbRows) {
        auto t = traceAt.find(r.first);
        if (t == traceAt.end()) {
            if (funcStarts.count(r.first)) continue;  // a function's first byte: its own line
            return fail("pdb: a line row at rva " + std::to_string(r.first) + " the trace table does not have");
        }
        if (t->second->line != r.second.first || !sameFile(r.second.second, t->second->file))
            return fail("pdb: the row at rva " + std::to_string(r.first) + " says " + r.second.second + ":" +
                        std::to_string(r.second.first) + ", the trace table line " + std::to_string(t->second->line));
        ++matched;
    }
    // no row repeats the line before it in the same function (a Microsoft debugger would see two ranges for one line)
    for (const Proc& p : procs) {
        auto it = pdbRows.lower_bound(p.rva);
        const std::pair<std::uint32_t, std::string>* prev = nullptr;
        for (; it != pdbRows.end() && it->first < p.rva + p.size; ++it) {
            if (prev && *prev == it->second)
                return fail("pdb: the row at rva " + std::to_string(it->first) + " repeats line " + std::to_string(it->second.first));
            prev = &it->second;
        }
    }
    // every trace row inside a function is covered: a PDB row at its address, or (rows that repeat the line before them
    // are merged) the PDB row before it in the same function says the same file and line
    for (const auto& t : traceAt) {
        const Proc* in = nullptr;
        for (const Proc& p : procs)
            if (t.first >= p.rva && t.first < p.rva + p.size) in = &p;
        if (!in || pdbRows.count(t.first)) continue;
        auto before = pdbRows.upper_bound(t.first);
        if (before == pdbRows.begin()) return fail("pdb: the trace table's row at rva " + std::to_string(t.first) + " is missing");
        --before;
        if (before->first < in->rva || before->second.first != t.second->line || !sameFile(before->second.second, t.second->file))
            return fail("pdb: the trace table's row at rva " + std::to_string(t.first) + " (line " +
                        std::to_string(t.second->line) + ") is missing");
    }
    // types
    Types types;
    int udts = 0;
    const std::size_t hashStream = le(m.streams[2], 20, 2);
    why = readTypes(m.streams[2], hashStream < m.streams.size() ? &m.streams[hashStream] : nullptr, types, udts);
    if (!why.empty()) return fail("pdb: " + why);
    // the global and public symbols
    if (symStream >= m.streams.size() || gsiStream >= m.streams.size() || pubStream >= m.streams.size())
        return fail("pdb: no symbol record, global or public stream");
    const Bytes& syms = m.streams[symStream];
    std::size_t globals = 0, publics = 0;
    why = checkGsi(m.streams[gsiStream], 0, m.streams[gsiStream].size(), syms, globals);
    if (!why.empty()) return fail("pdb: globals: " + why);
    const Bytes& pub = m.streams[pubStream];
    if (pub.size() < 28) return fail("pdb: publics header");
    why = checkGsi(pub, 28, le(pub, 0, 4), syms, publics);
    if (!why.empty()) return fail("pdb: publics: " + why);
    if (le(pub, 4, 4) != 4 * publics) return fail("pdb: publics address map size");
    // each S_PROCREF names the offset of an S_GPROC32 in the module stream
    for (std::size_t o = 0; o + 4 <= syms.size();) {
        const std::size_t len = le(syms, o, 2);
        if (le(syms, o + 2, 2) == 0x1125 && !procAtOff.count(static_cast<std::uint32_t>(le(syms, o + 8, 4))))
            return fail("pdb: an S_PROCREF that points at no function");
        o += 2 + len;
    }
    // expected variables
    std::size_t expected = 0, located = 0;
    for (const Proc& p : procs)
        for (const Local& l : p.locals) located += l.located;
    if (argc > 3) {
        std::ifstream vars(argv[3]);
        std::string line;
        while (std::getline(vars, line)) {
            if (line.empty() || line[0] == '#') continue;
            std::istringstream ls(line);
            std::string fn, var, type;
            ls >> fn >> var >> type;
            bool found = false;
            std::string seen;
            for (const Proc& p : procs) {
                if (p.name != fn) continue;
                for (const Local& l : p.locals) {
                    if (l.name != var) continue;
                    seen += " " + typeName(types, l.type) + (l.located ? "" : "(no location)");
                    found = found || (l.located && typeName(types, l.type) == type);
                }
            }
            if (!found) return fail("pdb: function " + fn + ": no variable " + var + " of type " + type + " with a location (found:" + (seen.empty() ? " none" : seen) + ")");
            ++expected;
        }
    }
    std::printf("ok: %zu functions, %zu line rows (%zu matched with the trace table), %zu types (%d named), %zu located variables, %zu globals, %zu publics, %zu expected variables found\n",
                procs.size(), pdbRows.size(), matched, types.recs.size(), udts, located, globals, publics, expected);
    return 0;
}
