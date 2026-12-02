// A whole module as an AArch64 Linux ELF64 object or static executable: the selection of every
// function, the data, the start code (Linux arm64 exit system call 93) and the ELF writer (obj/elf).
// The process starts with sp at argc, then argv[0..argc-1], a null, envp (the Linux process entry
// convention).
#include "arm64/linux_elf.hpp"

#include "arm64/encode.hpp"
#include "arm64/select.hpp"
#include "obj/elf.hpp"

namespace okaycodegen {
namespace arm64 {
namespace {

bool selectAll(Image& im, const Module& m, std::string& error) {
    im.arch = Arch::Arm64;
    im.dataAlign = 8;  // the load and store relocations check their target's alignment
    for (const Function& f : m.funcs) selectFunction(im, f);
    if (im.bad) {
        error = im.why;
        return false;
    }
    return true;
}

}  // namespace

std::vector<unsigned char> elfObject(const Module& m, std::string& error) {
    Image im;
    if (!selectAll(im, m, error)) return {};
    im.textEnd = im.bytes.size();
    layoutData(im, m);
    if (!resolveLocal(im) || im.bad) {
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
    if (!selectAll(im, m, error)) return {};
    if (!im.labels.count("main")) {
        error = "missing main";
        return {};
    }
    std::size_t entry = im.bytes.size();
    im.labels["_start"] = entry;
    // x19 = argc ([sp]), x20 = argv (sp + 8), x21 = envp (argv + (argc + 1) * 8); x29 = 0 ends the frame chain.
    movReg(im, X29, Zr);
    ldr(im, X19, Sp, 0, 8);
    addImm(im, X20, Sp, 8);
    addReg(im, X21, X20, X19, true, LSL, 3);
    addImm(im, X21, X21, 8);
    // Global objects: __okay_init_* before main, __okay_fini_* after it.
    std::vector<std::string> finis;
    for (const auto& kv : im.labels) {
        if (kv.first.compare(0, 12, "__okay_init_") == 0) bl(im, kv.first);
        if (kv.first.compare(0, 12, "__okay_fini_") == 0) finis.insert(finis.begin(), kv.first);
    }
    movReg(im, X0, X19);
    movReg(im, X1, X20);
    movReg(im, X2, X21);
    bl(im, "main");
    movReg(im, X19, X0);  // main's result, kept across the fini calls (x19 is callee-saved)
    for (const std::string& n : finis) bl(im, n);
    movReg(im, X0, X19);
    movz(im, X8, 93);
    svc(im, 0);
    std::size_t codeEnd = im.bytes.size();
    // The trace table (obj/image.hpp) now that every address in the code is known; the data follows the code.
    Module data = withTraceTable(im, m, entry, codeEnd);
    layoutData(im, data);
    if (im.bad || !resolveAll(im)) {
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
    return writeElfExecutable(im.bytes, entry, extras, Arch::Arm64);
}

}  // namespace arm64
}  // namespace okaycodegen
