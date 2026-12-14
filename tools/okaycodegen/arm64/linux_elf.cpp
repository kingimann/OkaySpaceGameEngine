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
    return elfObject(m, error, ObjectOptions(), {});
}

std::vector<unsigned char> elfObject(const Module& m, std::string& error, const ObjectOptions& options,
                                     const std::vector<CEdge>& edges) {
    Image im;
    im.noteGnuStack = options.noteGnuStack;
    im.unwindTables = options.unwindTables;
    if (!selectAll(im, m, error)) return {};
    for (const CEdge& e : edges) writeCEdge(im, e);
    im.textEnd = im.bytes.size();
    layoutData(im, m);
    if (im.bad || !resolveLocal(im) || im.bad) {
        error = im.why;
        return {};
    }
    std::vector<unsigned char> out = writeElfObject(im);
    if (out.empty()) error = im.why;
    return out;
}

std::vector<unsigned char> elfExecutable(const Module& m, std::string& error, const ExecutableOptions& options) {
    Image im;
    std::size_t entry = 0;
    std::vector<std::string> inits, finis;
    im.debugTypes = m.debugTypes;  // for .debug_info (obj/debug_info.hpp); the selector records the functions
    const bool freestanding = !options.entry.empty();
    if (!selectAll(im, m, error) || !beginStart(im, error, entry, inits, finis, freestanding ? options.entry : "main"))
        return {};
    if (freestanding) {
        // no operating system (ExecutableOptions::entry): x29 = 0 ends the frame chain (sp is 16-aligned at the entry,
        // AAPCS64), the initializers, the entry, the finalizers, then `b .` for ever: no svc
        movReg(im, X29, Zr);
        for (const std::string& n : inits) bl(im, n);
        bl(im, options.entry);
        for (const std::string& n : finis) bl(im, n);
        emit32(im, 0x14000000u);  // b . (offset 0)
    } else {
        // x19 = argc ([sp]), x20 = argv (sp + 8), x21 = envp (argv + (argc + 1) * 8); x29 = 0 ends the frame chain.
        movReg(im, X29, Zr);
        ldr(im, X19, Sp, 0, 8);
        addImm(im, X20, Sp, 8);
        addReg(im, X21, X20, X19, true, LSL, 3);
        addImm(im, X21, X21, 8);
        // Global objects: __okay_init_* before main, __okay_fini_* after it.
        for (const std::string& n : inits) bl(im, n);
        movReg(im, X0, X19);
        movReg(im, X1, X20);
        movReg(im, X2, X21);
        bl(im, "main");
        movReg(im, X19, X0);  // main's result, kept across the fini calls (x19 is callee-saved)
        for (const std::string& n : finis) bl(im, n);
        movReg(im, X0, X19);
        movz(im, X8, 94);  // exit_group: main's return ends every thread of the process
        svc(im, 0);
    }
    std::size_t codeEnd = im.bytes.size();
    Image::Frame start;  // the start code is the outermost frame of the unwind tables (ExecutableOptions::unwindTables)
    start.start = start.prologEnd = entry;
    start.end = codeEnd;
    start.outermost = true;
    im.frames.push_back(start);
    // The trace table (obj/image.hpp) now that every address in the code is known; the data follows the code.
    Module data = withTraceTable(im, m, entry, codeEnd);
    layoutData(im, data);
    if (im.bad || !resolveAll(im)) {
        error = im.why;
        return {};
    }
    return writeElfExecutable(im, entry, codeEnd, m.files, options);
}

}  // namespace arm64
}  // namespace okaycodegen
