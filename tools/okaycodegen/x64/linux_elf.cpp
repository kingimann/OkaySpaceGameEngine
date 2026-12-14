// A whole module as an x86-64 Linux ELF64 object or static executable: the selection of every
// function, the data, the start code (Linux exit system call 60) and the ELF writer. Moved here
// from okay-cc's elf.cpp (compileToObject, compileToElf), unchanged (OkayCodegen stage 1).
#include "x64/linux_elf.hpp"

#include "link/link.hpp"
#include "obj/elf.hpp"
#include "x64/encode.hpp"
#include "x64/select.hpp"

#include <set>

namespace okaycodegen {
namespace x64 {

namespace {

const char* const kGotPrefix = "__okay_got.";

// The start code of a hosted program (ExecutableOptions::needed): the system's loader has loaded the program and its
// libraries and jumps here with the stack as the kernel left it (argc at [rsp]) and its own finalizer in rdx. The C
// library's start, __libc_start_main(main, argc, argv, init, fini, rtld_fini, stack_end), sets up the C library
// (glibc runs its constructors and those of every library it loaded) and calls __okay_cmain(argc, argv, envp), whose
// result it gives to exit(), which runs the C library's and the libraries' finalizers. From the System V AMD64 psABI
// (3.4.1, the process's initial stack and rdx at entry) and the Linux Standard Base Core specification's
// __libc_start_main; encodings from the Intel SDM vol. 2.
void hostedStart(Image& im, const std::vector<std::string>& inits, const std::vector<std::string>& finis) {
    for (unsigned char b : {0x31, 0xED,              // xor ebp, ebp: the end of the frame chain
                            0x49, 0x89, 0xD1,        // mov r9, rdx: rtld_fini
                            0x5E,                    // pop rsi: argc
                            0x48, 0x89, 0xE2,        // mov rdx, rsp: argv
                            0x48, 0x83, 0xE4, 0xF0,  // and rsp, -16
                            0x50,                    // push rax: keeps the stack 16-aligned
                            0x54,                    // push rsp: stack_end
                            0x45, 0x31, 0xC0,        // xor r8d, r8d: fini (none)
                            0x31, 0xC9,              // xor ecx, ecx: init (none)
                            0x48, 0x8D, 0x3D})       // lea rdi, [rip + __okay_cmain]
        u8(im, b);
    rel32(im, "__okay_cmain", FixKind::Pc32);
    callRel(im, "__libc_start_main");
    u8(im, 0xF4);  // hlt: __libc_start_main does not return
    // __okay_cmain(argc edi, argv rsi, envp rdx), called by the C library as a C function: keeps every register the
    // System V convention says a callee keeps (OkayScript code keeps them too; saved all the same), clears rbp so a
    // stack walk ends at main, runs the initializers, main, the finalizers, and returns main's result.
    im.labels["__okay_cmain"] = im.bytes.size();
    for (unsigned char b : {0x53, 0x55, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57,  // push rbx, rbp, r12-r15
                            0x48, 0x83, 0xEC, 0x08,                                      // sub rsp, 8: 16-aligned
                            0x31, 0xED,                                                  // xor ebp, ebp
                            0x89, 0xFB,                                                  // mov ebx, edi
                            0x49, 0x89, 0xF4,                                            // mov r12, rsi
                            0x49, 0x89, 0xD5})                                           // mov r13, rdx
        u8(im, b);
    for (const std::string& n : inits) callRel(im, n);
    for (unsigned char b : kMainArgs) u8(im, b);
    callRel(im, "main");
    for (unsigned char b : {0x48, 0x89, 0xC3}) u8(im, b);  // mov rbx, rax
    for (const std::string& n : finis) callRel(im, n);
    for (unsigned char b : {0x48, 0x89, 0xD8,              // mov rax, rbx
                            0x48, 0x83, 0xC4, 0x08,        // add rsp, 8
                            0x41, 0x5F, 0x41, 0x5E, 0x41, 0x5D, 0x41, 0x5C, 0x5D, 0x5B,  // pop r15-r12, rbp, rbx
                            0xC3})                         // ret
        u8(im, b);
}

// A stub for each name the code calls or takes the address of that nothing in the program defines (a C function of a
// library the loader loads): `jmp [rip + slot]` through its slot (Image::imports), which the loader fills when the
// program is loaded. The name's label is the stub, so calls and addresses of it go there.
void importStubs(Image& im, const Module& m) {
    std::set<std::string> defined;
    for (const Global& g : m.globals) defined.insert(g.name);
    defined.insert(kTraceGlobal);
    std::set<std::string> seen;
    for (const Fix& f : std::vector<Fix>(im.fixes)) {
        if (im.labels.count(f.target) || defined.count(f.target) || f.target.compare(0, 11, kGotPrefix) == 0) continue;
        if (!seen.insert(f.target).second) continue;
        while (im.bytes.size() % 8) u8(im, 0xCC);
        im.labels[f.target] = im.bytes.size();
        u8(im, 0xFF);  // jmp qword [rip + disp32]
        u8(im, 0x25);
        rel32(im, kGotPrefix + f.target, FixKind::Pc32);
        im.imports.push_back({f.target, 0});
    }
}

}  // namespace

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
    } else if (!options.needed.empty()) {
        hostedStart(im, inits, finis);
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
    if (!options.needed.empty()) importStubs(im, m);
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
    for (auto& imp : im.imports) {  // the slots the loader fills (Image::imports), after the data
        while (im.bytes.size() % 8) u8(im, 0);
        imp.second = im.bytes.size();
        im.labels[kGotPrefix + imp.first] = imp.second;
        u64(im, 0);
    }
    if (!resolveAll(im)) {
        error = im.why;
        return {};
    }
    return writeElfExecutable(im, entry, codeEnd, m.files, options);
}

}  // namespace x64
}  // namespace okaycodegen
