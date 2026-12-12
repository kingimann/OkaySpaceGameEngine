// The ELF64 writers and the linker: a module that returns 42 from main written as a relocatable object
// and as an executable, their headers read back by the field offsets of the System V ELF gABI
// (Elf64_Ehdr, Elf64_Shdr, Elf64_Phdr, Elf64_Sym), then both run (the object through the linker).
#include "check.hpp"

#include "link/link.hpp"
#include "obj/image.hpp"
#include "x64/linux_elf.hpp"

#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace okaycodegen;
using okaycodegen_test::check;

static std::uint64_t rd(const std::vector<unsigned char>& b, std::size_t at, int n) {  // dup-allow: the test reads ELF fields by itself, apart from the writer and linker it checks
    std::uint64_t v = 0;
    for (int i = 0; i < n; ++i) v |= static_cast<std::uint64_t>(b[at + static_cast<std::size_t>(i)]) << (8 * i);
    return v;
}

static std::string cstr(const std::vector<unsigned char>& b, std::size_t at) {
    std::string s;
    while (at < b.size() && b[at]) s.push_back(static_cast<char>(b[at++]));
    return s;
}

static Module answerModule() {
    Module m;
    Function f;
    f.name = "main";
    Block b;
    b.name = "entry";
    Inst ret;
    ret.op = Inst::Op::Ret;
    ret.a = Operand::number(42);
    b.code.push_back(ret);
    f.blocks.push_back(b);
    m.funcs.push_back(f);
    Global g;
    g.name = "table";
    g.size = 8;
    g.bytes = {1, 2, 3, 4, 5, 6, 7, 8};
    m.globals.push_back(g);
    return m;
}

// Writes the bytes to a temporary file, runs it, gives its exit code (-1 if it did not exit).
static int runFile(const std::vector<unsigned char>& exe) {
    char tmpl[] = "/tmp/okaycodegenXXXXXX";
    int fd = mkstemp(tmpl);
    if (fd < 0) return -1;
    close(fd);
    {
        std::ofstream out(tmpl, std::ios::binary);
        out.write(reinterpret_cast<const char*>(exe.data()), static_cast<std::streamsize>(exe.size()));
    }
    chmod(tmpl, 0700);
    int rc = std::system(tmpl);
    unlink(tmpl);
    return WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
}

int main() {
    std::string error;
    std::vector<unsigned char> obj = x64::elfObject(answerModule(), error);
    check("object made", !obj.empty() && error.empty(), error);
    if (obj.size() >= 64) {
        // e_ident: 7F 'E' 'L' 'F', ELFCLASS64 (2), ELFDATA2LSB (1), EV_CURRENT (1).
        check("object ident", obj[0] == 0x7F && obj[1] == 'E' && obj[2] == 'L' && obj[3] == 'F' && obj[4] == 2 &&
                                  obj[5] == 1 && obj[6] == 1);
        check("object e_type ET_REL", rd(obj, 16, 2) == 1);
        check("object e_machine EM_X86_64", rd(obj, 18, 2) == 62);
        check("object e_shentsize, e_shnum, e_shstrndx",
              rd(obj, 58, 2) == 64 && rd(obj, 60, 2) == 10 && rd(obj, 62, 2) == 9);
        std::uint64_t shoff = rd(obj, 40, 8);
        check("object section headers inside the file", shoff + 10 * 64 == obj.size());
        if (shoff + 10 * 64 == obj.size()) {
            auto sh = [&](int i, int field, int n) { return rd(obj, shoff + 64 * static_cast<std::uint64_t>(i) + field, n); };
            std::uint64_t shstr = sh(9, 24, 8);
            check("section 1 is .text", cstr(obj, shstr + sh(1, 0, 4)) == ".text" && sh(1, 4, 4) == 1);
            check("section 3 is .data", cstr(obj, shstr + sh(3, 0, 4)) == ".data");
            // .data holds the global's eight bytes.
            check(".data bytes", sh(3, 32, 8) == 8 && obj[sh(3, 24, 8)] == 1 && obj[sh(3, 24, 8) + 7] == 8);
            // .text: the function (14 bytes, test_encode's "ret 42", whose Ret falls into the epilogue).
            check(".text size", sh(1, 32, 8) == 14 && obj[sh(1, 24, 8)] == 0x55);
            // .symtab (type SHT_SYMTAB 2, entries of 24 bytes): main and table are global symbols.
            bool sawMain = false, sawTable = false;
            std::uint64_t symOff = sh(7, 24, 8), symSize = sh(7, 32, 8), strOff = sh(8, 24, 8);
            check(".symtab type", sh(7, 4, 4) == 2 && sh(7, 56, 8) == 24);
            for (std::uint64_t at = symOff; at + 24 <= symOff + symSize; at += 24) {
                std::string name = cstr(obj, strOff + rd(obj, at, 4));
                unsigned info = obj[at + 4];
                if (name == "main") sawMain = (info >> 4) == 1 && (info & 15) == 2;     // STB_GLOBAL, STT_FUNC
                if (name == "table") sawTable = (info >> 4) == 1 && (info & 15) == 1;   // STB_GLOBAL, STT_OBJECT
            }
            check("symbols main and table", sawMain && sawTable);
        }
    }

    std::vector<unsigned char> exe = x64::elfExecutable(answerModule(), error);
    check("executable made", !exe.empty() && error.empty(), error);
    if (exe.size() >= 120) {
        check("executable e_type ET_EXEC", rd(exe, 16, 2) == 2 && rd(exe, 18, 2) == 62);
        // One program header (e_phoff 64, e_phnum 1): PT_LOAD (1), flags RWX (7), at 0x400000, over the loaded bytes;
        // the section table (.text and .data, so strip keeps them) follows it in the file.
        check("executable program header", rd(exe, 32, 8) == 64 && rd(exe, 56, 2) == 1 && rd(exe, 64, 4) == 1 &&
                                               rd(exe, 68, 4) == 7 && rd(exe, 80, 8) == 0x400000 &&
                                               rd(exe, 96, 8) <= exe.size() && rd(exe, 40, 8) >= rd(exe, 96, 8));
        std::uint64_t entry = rd(exe, 24, 8);
        check("executable entry inside the image", entry > 0x400000 + 120 && entry < 0x400000 + exe.size());
        check("executable runs, exit 42", runFile(exe) == 42);
    }
    std::vector<unsigned char> missing = x64::elfExecutable(Module{}, error);
    check("executable needs main", missing.empty() && error == "missing main", error);

    // The object linked alone (the linker adds _start, link/link.hpp).
    std::string linkError;
    std::vector<unsigned char> linked = linkObjects({obj}, linkError);
    check("linked", !linked.empty(), linkError);
    if (!linked.empty()) check("linked runs, exit 42", runFile(linked) == 42);
    // Every global is 8-aligned, the first writable one after an odd-sized read-only one included: futex(2) refuses a
    // misaligned word (EINVAL), and the Windows threads' lock table was the first writable item of their programs.
    {
        Module d;
        Global text;
        text.name = "text";
        text.rodata = true;
        text.size = 5;
        text.bytes.assign(5, 'a');
        Global word;
        word.name = "word";
        word.size = 8;
        word.bytes.assign(8, 0);
        d.globals = {text, word};
        Image im;
        im.bytes.assign(8, 0x90);  // code that ends 8-aligned, as the executable writers leave it
        layoutData(im, d);
        check("read-only data 8-aligned", im.labels["text"] % 8 == 0);
        check("first writable global 8-aligned", im.labels["word"] % 8 == 0);
    }
    return okaycodegen_test::finish("objfile");
}
