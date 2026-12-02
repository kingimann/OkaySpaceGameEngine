// The Windows x64 path: a module as a COFF object (x64/windows_coff.hpp) and as a PE32+ console program
// (x64/windows_pe.hpp, linked by okay-link's linker through obj/pe.hpp), read back by the field offsets of
// Microsoft's "PE Format" document: DOS header, PE signature, file header, optional header, section table,
// import directory (kernel32.dll with GetStdHandle, WriteFile, ExitProcess), entry point inside .text.
#include "check.hpp"

#include "obj/pe.hpp"
#include "win64_programs.hpp"
#include "x64/windows_coff.hpp"
#include "x64/windows_pe.hpp"

#include <algorithm>
#include <cstdint>
#include <set>
#include <string>

using namespace okaycodegen;
using okaycodegen_test::check;

namespace {

using Bytes = std::vector<unsigned char>;

std::uint64_t rd(const Bytes& b, std::size_t at, int n) {  // dup-allow: the test reads PE fields by itself, apart from the linker it checks
    std::uint64_t v = 0;
    for (int i = 0; i < n && at + static_cast<std::size_t>(i) < b.size(); ++i)
        v |= static_cast<std::uint64_t>(b[at + static_cast<std::size_t>(i)]) << (8 * i);
    return v;
}

std::string cstr(const Bytes& b, std::size_t at) {
    std::string s;
    while (at < b.size() && b[at]) s.push_back(static_cast<char>(b[at++]));
    return s;
}

std::string lower(std::string s) {  // dup-allow: OkayCodegen's tests are standalone and do not link the engine (okay::str)
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

struct Section {
    std::string name;
    std::uint32_t vsize = 0, rva = 0, rawSize = 0, rawAt = 0, flags = 0;
};

// What the tests read from a PE file; ok is false when the headers are not what the format says.
struct Pe {
    bool ok = false;
    std::uint64_t peAt = 0;
    std::uint16_t machine = 0, nsec = 0, optSize = 0, fileFlags = 0, magic = 0, subsystem = 0;
    std::uint32_t entry = 0, importRva = 0, importSize = 0, alignSection = 0, alignFile = 0, sizeOfImage = 0;
    std::uint64_t base = 0;
    std::vector<Section> sections;

    std::size_t offsetOf(std::uint32_t rva) const {
        for (const Section& s : sections)
            if (rva >= s.rva && rva < s.rva + std::max(s.vsize, s.rawSize)) return s.rawAt + (rva - s.rva);
        return 0;
    }
    const Section* sectionOf(std::uint32_t rva) const {
        for (const Section& s : sections)
            if (rva >= s.rva && rva < s.rva + std::max(s.vsize, s.rawSize)) return &s;
        return nullptr;
    }
};

Pe parse(const Bytes& b) {
    Pe p;
    if (b.size() < 0x200 || b[0] != 'M' || b[1] != 'Z') return p;
    p.peAt = rd(b, 0x3C, 4);
    if (p.peAt + 24 + 240 > b.size() || rd(b, p.peAt, 4) != 0x00004550u) return p;
    std::size_t fh = static_cast<std::size_t>(p.peAt) + 4;
    p.machine = static_cast<std::uint16_t>(rd(b, fh, 2));
    p.nsec = static_cast<std::uint16_t>(rd(b, fh + 2, 2));
    p.optSize = static_cast<std::uint16_t>(rd(b, fh + 16, 2));
    p.fileFlags = static_cast<std::uint16_t>(rd(b, fh + 18, 2));
    std::size_t opt = fh + 20;
    p.magic = static_cast<std::uint16_t>(rd(b, opt, 2));
    p.entry = static_cast<std::uint32_t>(rd(b, opt + 16, 4));
    p.base = rd(b, opt + 24, 8);
    p.alignSection = static_cast<std::uint32_t>(rd(b, opt + 32, 4));
    p.alignFile = static_cast<std::uint32_t>(rd(b, opt + 36, 4));
    p.sizeOfImage = static_cast<std::uint32_t>(rd(b, opt + 56, 4));
    p.subsystem = static_cast<std::uint16_t>(rd(b, opt + 68, 2));
    p.importRva = static_cast<std::uint32_t>(rd(b, opt + 112 + 8, 4));
    p.importSize = static_cast<std::uint32_t>(rd(b, opt + 112 + 12, 4));
    std::size_t st = opt + p.optSize;
    for (int i = 0; i < p.nsec && st + 40 * static_cast<std::size_t>(i + 1) <= b.size(); ++i) {
        std::size_t h = st + 40 * static_cast<std::size_t>(i);
        Section s;
        for (int k = 0; k < 8 && b[h + static_cast<std::size_t>(k)]; ++k) s.name.push_back(static_cast<char>(b[h + static_cast<std::size_t>(k)]));
        s.vsize = static_cast<std::uint32_t>(rd(b, h + 8, 4));
        s.rva = static_cast<std::uint32_t>(rd(b, h + 12, 4));
        s.rawSize = static_cast<std::uint32_t>(rd(b, h + 16, 4));
        s.rawAt = static_cast<std::uint32_t>(rd(b, h + 20, 4));
        s.flags = static_cast<std::uint32_t>(rd(b, h + 36, 4));
        p.sections.push_back(s);
    }
    p.ok = true;
    return p;
}

// DLL names and, for each, the function names its lookup table lists.
std::vector<std::pair<std::string, std::set<std::string>>> imports(const Bytes& b, const Pe& p) {
    std::vector<std::pair<std::string, std::set<std::string>>> out;
    std::size_t at = p.offsetOf(p.importRva);
    if (!at) return out;
    for (; at + 20 <= b.size(); at += 20) {
        std::uint32_t lookup = static_cast<std::uint32_t>(rd(b, at, 4));
        std::uint32_t name = static_cast<std::uint32_t>(rd(b, at + 12, 4));
        std::uint32_t iat = static_cast<std::uint32_t>(rd(b, at + 16, 4));
        if (!lookup && !name && !iat) break;
        std::set<std::string> fns;
        std::size_t t = p.offsetOf(lookup ? lookup : iat);
        for (; t + 8 <= b.size(); t += 8) {
            std::uint64_t e = rd(b, t, 8);
            if (!e) break;
            if (e >> 63) continue;  // by ordinal
            fns.insert(cstr(b, p.offsetOf(static_cast<std::uint32_t>(e & 0x7fffffffu)) + 2));  // after the 2-byte hint
        }
        out.emplace_back(cstr(b, p.offsetOf(name)), fns);
    }
    return out;
}

void checkProgram(const std::string& label, const Module& m) {
    std::string error;
    Bytes exe = x64::peExecutable(m, error);
    check(label + ": built", !exe.empty() && error.empty(), error);
    if (exe.empty()) return;
    Pe p = parse(exe);
    check(label + ": DOS and PE signatures", p.ok);
    if (!p.ok) return;
    check(label + ": machine AMD64", p.machine == 0x8664);
    check(label + ": optional header PE32+ of 240 bytes", p.magic == 0x20B && p.optSize == 240);
    check(label + ": an executable, not a DLL", (p.fileFlags & 0x0002) && !(p.fileFlags & 0x2000));
    check(label + ": console subsystem", p.subsystem == 3);
    check(label + ": alignments 0x1000 and 0x200", p.alignSection == 0x1000 && p.alignFile == 0x200);
    check(label + ": image base is 64-bit", p.base >= 0x10000 && p.sizeOfImage % p.alignSection == 0);
    bool hasText = false, hasIdata = false, sane = true;
    for (const Section& s : p.sections) {
        if (s.name == ".text") hasText = (s.flags & 0x20) && (s.flags & 0x20000000) && (s.flags & 0x40000000);
        if (s.name == ".idata") hasIdata = (s.flags & 0x40000000) != 0;
        if (s.rawAt % p.alignFile || s.rawSize % p.alignFile || s.rva % p.alignSection || s.rawAt + s.rawSize > exe.size())
            sane = false;
    }
    check(label + ": sections .text (code, execute, read) and .idata", hasText && hasIdata);
    check(label + ": section addresses and file offsets aligned, inside the file", sane);
    // The Windows loader's layout rules (PE Format, "Section Table"): every section has a size, the sections are in
    // ascending address order with no gap (each starts where the one before ends, rounded up to the section
    // alignment), and SizeOfImage is where the last one ends. An empty section broke all three programs on Windows.
    bool contiguous = !p.sections.empty() && p.sections[0].rva == 0x1000;
    std::uint32_t end = 0;
    for (std::size_t i = 0; i < p.sections.size(); ++i) {
        const Section& s = p.sections[i];
        const std::uint32_t span = std::max(s.vsize, s.rawSize);
        if (span == 0) contiguous = false;
        if (i > 0 && s.rva != end) contiguous = false;
        end = s.rva + (span + p.alignSection - 1) / p.alignSection * p.alignSection;
    }
    check(label + ": no empty section, sections back to back, SizeOfImage at the end", contiguous && p.sizeOfImage == end);
    const Section* in = p.sectionOf(p.entry);
    check(label + ": the entry point is inside .text", in && in->name == ".text");
    auto imps = imports(exe, p);
    bool found = false;
    for (const auto& dll : imps) {
        if (lower(dll.first) != "kernel32.dll") continue;
        found = dll.second.count("GetStdHandle") && dll.second.count("WriteFile") && dll.second.count("ExitProcess");
    }
    check(label + ": the import directory names kernel32.dll with GetStdHandle, WriteFile, ExitProcess", found);
}

}  // namespace

int main() {
    std::string error;
    {
        // The COFF object: machine AMD64, .text with the code, main and entry defined, the three kernel32 names undefined.
        Bytes obj = x64::coffObject(win64_programs::sum100(), error);
        check("coff object made", !obj.empty() && error.empty(), error);
        check("coff machine AMD64, no optional header", rd(obj, 0, 2) == 0x8664 && rd(obj, 16, 2) == 0);
        std::uint32_t symAt = static_cast<std::uint32_t>(rd(obj, 8, 4)), nsym = static_cast<std::uint32_t>(rd(obj, 12, 4));
        std::set<std::string> defined, undefined;
        std::size_t strAt = symAt + 18 * static_cast<std::size_t>(nsym);
        for (std::uint32_t i = 0; i < nsym && symAt + 18 * (i + 1) <= obj.size(); ++i) {
            std::size_t s = symAt + 18 * static_cast<std::size_t>(i);
            std::string name = rd(obj, s, 4) == 0 ? cstr(obj, strAt + rd(obj, s + 4, 4)) : cstr(obj, s);
            (rd(obj, s + 12, 2) == 0 ? undefined : defined).insert(name);
        }
        check("coff defines main", defined.count("main") != 0);
        check("coff leaves the runtime name __okay_print_i64 undefined", undefined.count("__okay_print_i64") != 0);
    }
    checkProgram("exit42", win64_programs::exit42());
    checkProgram("sum100", win64_programs::sum100());
    checkProgram("fib20", win64_programs::fib20());
    {
        // No main: refused with a reason.
        std::string err;
        Bytes none = x64::peExecutable(Module{}, err);
        check("a program needs main", none.empty() && err == "missing main", err);
    }
    {
        // A name nothing defines or imports is an error from the linker, not a broken program.
        Module m = win64_programs::exit42();
        m.funcs[0].blocks[0].code.insert(m.funcs[0].blocks[0].code.begin(), win64_programs::call("nowhere", -1, {}));
        std::string err;
        Bytes bad = x64::peExecutable(m, err);
        check("an undefined name is an error", bad.empty() && err.find("nowhere") != std::string::npos, err);
    }
    return okaycodegen_test::finish("win64_pe");
}
