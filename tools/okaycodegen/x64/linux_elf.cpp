// A whole module as an x86-64 Linux ELF64 object or static executable: the selection of every
// function, the data, the start code (Linux exit system call 60) and the ELF writer. Moved here
// from okay-cc's elf.cpp (compileToObject, compileToElf), unchanged (OkayCodegen stage 1).
#include "x64/linux_elf.hpp"

#include "link/link.hpp"
#include "obj/elf.hpp"
#include "x64/encode.hpp"
#include "x64/select.hpp"

namespace okaycodegen {
namespace x64 {

std::vector<unsigned char> elfObject(const Module& m, std::string& error) {
    return elfObject(m, error, ObjectOptions());
}

std::vector<unsigned char> elfObject(const Module& m, std::string& error, const ObjectOptions& options) {
    Image im;
    im.noteGnuStack = options.noteGnuStack;
    for (const Function& f : m.funcs) selectFunction(im, f);
    im.textEnd = im.bytes.size();
    layoutData(im, m);
    if (!resolveLocal(im)) {
        error = im.why;
        return {};
    }
    return writeElfObject(im);
}

std::vector<unsigned char> elfExecutable(const Module& m, std::string& error) {
    return elfExecutable(m, error, ExecutableOptions());
}

const char* const kTraceGlobal = "__okay_trace";

namespace {

void put32(std::vector<unsigned char>& b, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + static_cast<std::size_t>(i)] = static_cast<unsigned char>((v >> (8 * i)) & 0xff);
}

// The trace table: all numbers little-endian u32 unless said, all offsets from the start of the table, all addresses
// offsets into the code image (the program adds the address of the image).
//   0  u64  address of `_start` (the loader's relocation fills it in)
//   8  "OKTR", 12 u32 version 1, 16 u32 offset of `_start` in the image, 20 u32 function count, 24 u32 row count,
//   28 u32 file count, 32 u32 functions offset, 36 u32 rows offset, 40 u32 files offset, 44 u32 end of the code
//   functions: { start, end, name offset, name length } sorted by start
//   rows:      { address, file, line, column } sorted by address; the row in force at a return address minus one tells
//              where the call was
//   files:     { name offset, name length }, then the bytes of the names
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

std::vector<unsigned char> elfExecutable(const Module& m, std::string& error, const ExecutableOptions& options) {
    Image im;
    for (const Function& f : m.funcs) selectFunction(im, f);
    if (!im.labels.count("main")) {
        error = "missing main";
        return {};
    }
    std::size_t entry = im.bytes.size();
    im.labels["_start"] = entry;
    // main(argc, argv, envp), as linkObjects's start code passes them (link.hpp).
    for (unsigned char b : kStartArgs) u8(im, b);
    // Global objects: __okay_init_* before main, __okay_fini_* after it.
    std::vector<std::string> finis;
    for (const auto& kv : im.labels) {
        if (kv.first.compare(0, 12, "__okay_init_") == 0) callRel(im, kv.first);
        if (kv.first.compare(0, 12, "__okay_fini_") == 0) finis.insert(finis.begin(), kv.first);
    }
    for (unsigned char b : kMainArgs) u8(im, b);
    callRel(im, "main");
    u8(im, 0x50);  // push rax twice: keeps the stack aligned
    u8(im, 0x50);
    for (const std::string& n : finis) callRel(im, n);
    u8(im, 0x58);
    u8(im, 0x58);
    movReg(im, Rdi, Rax);
    movImm(im, Rax, 60);
    u8(im, 0x0F);
    u8(im, 0x05);
    std::size_t codeEnd = im.bytes.size();
    while (im.bytes.size() % 8) u8(im, 0);  // the data starts 8-aligned (the trace table is read as 64-bit words)
    // The trace table global gets its contents now that every address in the code is known (data follows the code, so
    // the code does not move).
    Module data;
    data.globals = m.globals;
    for (Global& g : data.globals) {
        if (g.name != kTraceGlobal) continue;
        g.bytes = buildTraceTable(im, m, entry, codeEnd);
        g.size = static_cast<int>(g.bytes.size());
        g.rodata = true;
        g.localSym = true;
        g.relocs.assign(1, std::make_pair(0, std::string("_start")));
    }
    layoutData(im, data);
    if (!resolveAll(im)) {
        error = im.why;
        return {};
    }
    std::vector<ElfExtraSection> extras;
    if (options.debugLine && !im.lines.empty()) {
        ElfExtraSection s;
        s.name = ".debug_line";
        s.bytes = writeDebugLine(im.lines, m.files, codeEnd, executablePayloadAddress());
        extras.push_back(std::move(s));
    }
    return writeElfExecutable(im.bytes, entry, extras);
}

}  // namespace x64
}  // namespace okaycodegen
