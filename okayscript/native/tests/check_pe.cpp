// check_pe: the structure check of a windows-x64 program (`okayscript build --target windows-x64`), for the exit test
// on a machine that cannot run it.
//   check_pe <program.exe> <map>
// The file must be a PE32+ console program for x86-64: the "MZ" header and its pointer to "PE\0\0", machine AMD64
// (0x8664), an executable image, the PE32+ optional header (magic 0x20B), the console subsystem (3), an entry point
// inside an executable section, an 8 MiB stack reserve, and an import directory with kernel32.dll first (as the
// compiler writes the name) and at most ws2_32.dll besides (okay.net's Winsock functions, stage 14), whose imported
// names are exactly the map's "import NAME DLL" lines (by name, none by ordinal). No C runtime DLL or name may be in
// the file. The map is checked as check_exe checks it (reader_util.hpp, checkMap).
//   check_pe --linked <program.exe> <map>
// A C or C++ program on Windows with OkayScript objects linked in (`--target windows-x64 --emit obj`, design note section
// 33; linked by MinGW's g++): the same PE32+ console checks except the stack size; kernel32.dll is among the imported
// DLLs and every "import" line of the object's map is imported from it (the program's C runtime may import more); and
// the exception directory (data directory 3, .pdata) holds RUNTIME_FUNCTION entries sorted by address, not overlapping,
// each inside an executable section, each pointing at an UNWIND_INFO of version 1 inside the file (PE Format, "The
// .pdata Section"; Microsoft Learn, "x64 exception handling").
// Written from Microsoft's "PE Format" document (MS-DOS stub, signature, COFF file header, optional header and its
// data directories, section table, the .idata import directory table, import lookup table and hint/name table).
// Our own code.
#include "reader_util.hpp"

#include <algorithm>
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

}  // namespace

// The --linked checks after the common ones (see the top of the file). `names` are every imported name, in DLL order.
int checkLinked(const std::vector<unsigned char>& b, std::size_t opt, const std::vector<Section>& secs,
                const std::vector<std::string>& dlls, const std::vector<std::string>& names, const char* map) {
    bool kernel32 = false;
    for (const std::string& d : dlls) {
        std::string low = d;
        for (char& c : low) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
        kernel32 = kernel32 || low == "kernel32.dll";
    }
    if (!kernel32) return fail("kernel32.dll is not imported");
    std::vector<std::string> mapImports;
    const std::string mapProblem = checkMap(map, &mapImports);
    if (!mapProblem.empty()) return fail(mapProblem);
    for (const std::string& n : mapImports)
        if (std::find(names.begin(), names.end(), n) == names.end()) return fail("the map's import " + n + " is not imported");
    if (le(b, opt + 108, 4) < 4) return fail("no exception data directory");
    const std::uint64_t pdataRva = le(b, opt + 112 + 3 * 8, 4), pdataSize = le(b, opt + 112 + 3 * 8 + 4, 4);
    if (!pdataRva || !pdataSize || pdataSize % 12) return fail("no exception directory (.pdata), or not whole entries");
    const std::size_t at = FileOffset(secs, pdataRva);
    if (!at || at + pdataSize > b.size()) return fail("the exception directory is outside the sections");
    auto executable = [&](std::uint64_t rva) {
        for (const Section& s : secs)
            if ((s.flags & 0x20000000u) && rva >= s.rva && rva < static_cast<std::uint64_t>(s.rva) + s.virtualSize) return true;
        return false;
    };
    std::uint64_t lastEnd = 0;
    for (std::size_t e = at; e < at + pdataSize; e += 12) {
        const std::uint64_t begin = le(b, e, 4), end = le(b, e + 4, 4), info = le(b, e + 8, 4);
        if (end <= begin || begin < lastEnd) return fail("exception directory entries out of order or overlapping");
        if (!executable(begin) || !executable(end - 1)) return fail("an exception directory entry is outside the code");
        const std::size_t u = FileOffset(secs, info & ~1ULL);
        // The low bit set: the entry points at another RUNTIME_FUNCTION (a shared record), not at an UNWIND_INFO.
        if (!u || (!(info & 1) && (b[u] & 7) != 1)) return fail("an UNWIND_INFO is outside the file or not version 1");
        lastEnd = end;
    }
    return 0;
}

int main(int argc, char** argv) {
    const bool linked = argc == 4 && std::string(argv[1]) == "--linked";
    if (linked) {
        ++argv;
        --argc;
    }
    if (argc != 3) return fail("usage: check_pe [--linked] <program.exe> <map>");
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
    if (!linked && le(b, opt + 72, 8) != (8u << 20)) return fail("stack reserve is not 8 MiB");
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
        dlls.push_back(CString(b, nameAt));
        std::size_t t = FileOffset(secs, lookup ? lookup : iat);
        if (!t) return fail("an import lookup table is outside the sections");
        for (;; t += 8) {
            if (t + 8 > b.size()) return fail("an import lookup table runs past the file");
            std::uint64_t e = le(b, t, 8);
            if (!e) break;
            if (e >> 63) return fail("an import by ordinal");
            std::size_t hint = FileOffset(secs, e & 0x7FFFFFFFULL);
            if (!hint) return fail("a hint/name entry is outside the sections");
            std::string dll = dlls.back();
            for (char& c : dll) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);  // DLL names: any case
            names.push_back(dll + " " + CString(b, hint + 2));
        }
    }
    if (linked) return checkLinked(b, opt, secs, dlls, names, argv[2]);
    // kernel32.dll first; ws2_32.dll too when the program uses okay.net (stage 14); no other DLL.
    bool wrongDll = dlls.empty() || dlls[0] != "kernel32.dll";
    for (std::size_t i = 1; i < dlls.size(); ++i) wrongDll = wrongDll || dlls[i] != "ws2_32.dll" || i > 1;
    if (wrongDll) {
        std::string all;
        for (const std::string& d : dlls) all += " " + d;
        return fail("imports from other DLLs than kernel32.dll (and ws2_32.dll):" + all);
    }
    const std::string bytes(b.begin(), b.end());
    for (const char* word : {"msvcrt", "MSVCRT", "ucrtbase", "UCRTBASE", "vcruntime", "VCRUNTIME", "api-ms-win-crt", "libc"})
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
        return fail("the imports are" + got + ", the map says" + want);
    }
    return 0;
}
