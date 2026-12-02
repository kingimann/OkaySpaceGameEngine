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
    Image im;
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
    Module data = withTraceTable(im, m, entry, codeEnd);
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
    return writeElfExecutable(im.bytes, entry, extras, Arch::X64);
}

}  // namespace x64
}  // namespace okaycodegen
