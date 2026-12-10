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
    im.unwindTables = options.unwindTables;
    for (const Function& f : m.funcs) selectFunction(im, f);
    im.textEnd = im.bytes.size();
    layoutData(im, m);
    if (!resolveLocal(im)) {
        error = im.why;
        return {};
    }
    std::vector<unsigned char> out = writeElfObject(im);
    if (out.empty()) error = im.why;
    return out;
}

std::vector<unsigned char> elfExecutable(const Module& m, std::string& error) {
    return elfExecutable(m, error, ExecutableOptions());
}

std::vector<unsigned char> elfExecutable(const Module& m, std::string& error, const ExecutableOptions& options) {
    Image im;
    im.debugTypes = m.debugTypes;  // for .debug_info (obj/debug_info.hpp); the selector records the functions
    for (const Function& f : m.funcs) selectFunction(im, f);
    std::size_t entry = 0;
    std::vector<std::string> inits, finis;
    const bool freestanding = !options.entry.empty();
    if (!beginStart(im, error, entry, inits, finis, freestanding ? options.entry : "main")) return {};
    if (freestanding) {
        // no operating system (ExecutableOptions::entry): rbp 0 ends the frame chain, the stack 16-aligned at each call
        // (System V), the initializers, the entry, the finalizers, then `jmp .` for ever: no system call
        u8(im, 0x31);  // xor ebp, ebp
        u8(im, 0xED);
        for (unsigned char b : {0x48, 0x83, 0xE4, 0xF0}) u8(im, b);  // and rsp, -16
        for (const std::string& n : inits) callRel(im, n);
        callRel(im, options.entry);
        for (const std::string& n : finis) callRel(im, n);
        u8(im, 0xEB);  // jmp . (rel8 -2)
        u8(im, 0xFE);
    } else {
        // main(argc, argv, envp), as linkObjects's start code passes them (link.hpp).
        for (unsigned char b : kStartArgs) u8(im, b);
        // Global objects: __okay_init_* before main, __okay_fini_* after it.
        for (const std::string& n : inits) callRel(im, n);
        for (unsigned char b : kMainArgs) u8(im, b);
        callRel(im, "main");
        u8(im, 0x50);  // push rax twice: keeps the stack aligned
        u8(im, 0x50);
        for (const std::string& n : finis) callRel(im, n);
        u8(im, 0x58);
        u8(im, 0x58);
        // exit_group (231), not exit (60): main's return ends the whole process, every thread with it (a program of
        // one thread sees no difference).
        movReg(im, Rdi, Rax);
        movImm(im, Rax, 231);
        u8(im, 0x0F);
        u8(im, 0x05);
    }
    std::size_t codeEnd = im.bytes.size();
    Image::Frame start;  // the start code is the outermost frame of the unwind tables (ExecutableOptions::unwindTables)
    start.start = start.prologEnd = entry;
    start.end = codeEnd;
    start.outermost = true;
    im.frames.push_back(start);
    while (im.bytes.size() % 8) u8(im, 0);  // the data starts 8-aligned (the trace table is read as 64-bit words)
    // The trace table global gets its contents now that every address in the code is known (data follows the code, so
    // the code does not move).
    Module data = withTraceTable(im, m, entry, codeEnd);
    layoutData(im, data);
    if (!resolveAll(im)) {
        error = im.why;
        return {};
    }
    return writeElfExecutable(im, entry, codeEnd, m.files, options);
}

}  // namespace x64
}  // namespace okaycodegen
