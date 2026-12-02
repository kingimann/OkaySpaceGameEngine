// check_pe: the structure check of a windows-x64 program (`okayscript build --target windows-x64`), for the exit test
// on a machine that cannot run it.
//   check_pe <program.exe> <map>
// The file must be a PE32+ console program for x86-64: the "MZ" header and its pointer to "PE\0\0", machine AMD64
// (0x8664), an executable image, the PE32+ optional header (magic 0x20B), the console subsystem (3), an entry point
// inside an executable section, an 8 MiB stack reserve, and an import directory with one DLL, kernel32.dll, whose
// imported names are exactly the map's "import" lines (by name, none by ordinal). No C runtime DLL or name may be in
// the file. The map is checked as check_exe checks it (reader_util.hpp, checkMap).
// Written from Microsoft's "PE Format" document (MS-DOS stub, signature, COFF file header, optional header and its
// data directories, section table, the .idata import directory table, import lookup table and hint/name table).
// Our own code.
#include "reader_util.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

struct Section {
    std::uint32_t rva = 0, virtualSize = 0, rawSize = 0, rawAt = 0, flags = 0;
};

// The file offset of an RVA, or 0 when no section holds it.
std::size_t FileOffset(const std::vector<Section>& secs, std::uint64_t rva) {
    for (const Section& s : secs) {
        std::uint32_t size = std::max(s.virtualSize, s.rawSize);
        if (rva >= s.rva && rva < static_cast<std::uint64_t>(s.rva) + size && rva - s.rva < s.rawSize)
            return static_cast<std::size_t>(s.rawAt + (rva - s.rva));
    }
    return 0;
}

std::string CString(const std::vector<unsigned char>& b, std::size_t at) {
    std::string s;
    while (at < b.size() && b[at]) s.push_back(static_cast<char>(b[at++]));
    return s;
}

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 3) return fail("usage: check_pe <program.exe> <map>");
    std::ifstream in(argv[1], std::ios::binary);
    std::vector<unsigned char> b((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (b.size() < 0x40 || b[0] != 'M' || b[1] != 'Z') return fail("no MZ header");
    std::size_t pe = static_cast<std::size_t>(le(b, 0x3C, 4));
    if (pe + 24 + 112 > b.size()) return fail("bad PE header offset");
    if (b[pe] != 'P' || b[pe + 1] != 'E' || b[pe + 2] != 0 || b[pe + 3] != 0) return fail("no PE signature");
    const std::size_t coff = pe + 4;
    if (le(b, coff, 2) != 0x8664) return fail("machine is not AMD64");
    const std::size_t nsec = static_cast<std::size_t>(le(b, coff + 2, 2));
    const std::size_t optSize = static_cast<std::size_t>(le(b, coff + 16, 2));
    if (!(le(b, coff + 18, 2) & 0x0002)) return fail("not an executable image");
    const std::size_t opt = coff + 20;
    if (le(b, opt, 2) != 0x20B) return fail("not a PE32+ optional header");
    const std::uint64_t entry = le(b, opt + 16, 4);
    if (le(b, opt + 68, 2) != 3) return fail("subsystem is not the console (3)");
    if (le(b, opt + 72, 8) != (8u << 20)) return fail("stack reserve is not 8 MiB");
    if (le(b, opt + 108, 4) < 2) return fail("no import data directory");
    const std::uint64_t importRva = le(b, opt + 120, 4);
    const std::size_t secAt = opt + optSize;
    if (secAt + nsec * 40 > b.size()) return fail("bad section table");
    std::vector<Section> secs;
    bool entryOk = false;
    for (std::size_t i = 0; i < nsec; ++i) {
        std::size_t h = secAt + i * 40;
        Section s;
        s.virtualSize = static_cast<std::uint32_t>(le(b, h + 8, 4));
        s.rva = static_cast<std::uint32_t>(le(b, h + 12, 4));
        s.rawSize = static_cast<std::uint32_t>(le(b, h + 16, 4));
        s.rawAt = static_cast<std::uint32_t>(le(b, h + 20, 4));
        s.flags = static_cast<std::uint32_t>(le(b, h + 36, 4));
        if (static_cast<std::uint64_t>(s.rawAt) + s.rawSize > b.size()) return fail("a section is past the end of the file");
        if ((s.flags & 0x20000000u) && entry >= s.rva && entry < static_cast<std::uint64_t>(s.rva) + s.virtualSize)
            entryOk = true;
        secs.push_back(s);
    }
    if (!entryOk) return fail("the entry point is not in an executable section");
    // The import directory table: 20-byte entries up to an all-zero one.
    std::size_t dir = FileOffset(secs, importRva);
    if (!importRva || !dir) return fail("no import directory");
    std::vector<std::string> dlls, names;
    for (;; dir += 20) {
        if (dir + 20 > b.size()) return fail("import directory runs past the file");
        std::uint64_t lookup = le(b, dir, 4), nameRva = le(b, dir + 12, 4), iat = le(b, dir + 16, 4);
        if (!lookup && !nameRva && !iat) break;
        std::size_t nameAt = FileOffset(secs, nameRva);
        if (!nameAt) return fail("an imported DLL's name is outside the sections");
        dlls.push_back(Lower(CString(b, nameAt)));
        std::size_t t = FileOffset(secs, lookup ? lookup : iat);
        if (!t) return fail("an import lookup table is outside the sections");
        for (;; t += 8) {
            if (t + 8 > b.size()) return fail("an import lookup table runs past the file");
            std::uint64_t e = le(b, t, 8);
            if (!e) break;
            if (e >> 63) return fail("an import by ordinal");
            std::size_t hint = FileOffset(secs, e & 0x7FFFFFFFULL);
            if (!hint) return fail("a hint/name entry is outside the sections");
            names.push_back(CString(b, hint + 2));
        }
    }
    if (dlls.size() != 1 || dlls[0] != "kernel32.dll") {
        std::string all;
        for (const std::string& d : dlls) all += " " + d;
        return fail("imports from other DLLs than kernel32.dll:" + all);
    }
    const std::string bytes = Lower(std::string(b.begin(), b.end()));
    for (const char* word : {"msvcrt", "ucrtbase", "vcruntime", "api-ms-win-crt", "libc"})
        if (bytes.find(word) != std::string::npos) return fail(std::string("contains '") + word + "'");
    std::vector<std::string> mapImports;
    const std::string mapProblem = checkMap(argv[2], &mapImports);
    if (!mapProblem.empty()) return fail(mapProblem);
    std::sort(names.begin(), names.end());
    std::sort(mapImports.begin(), mapImports.end());
    if (names != mapImports) {
        std::string got, want;
        for (const std::string& n : names) got += " " + n;
        for (const std::string& n : mapImports) want += " " + n;
        return fail("kernel32 imports are" + got + ", the map says" + want);
    }
    return 0;
}
