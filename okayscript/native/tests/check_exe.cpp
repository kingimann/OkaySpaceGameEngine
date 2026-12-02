// check_exe: the "no C library, no engine" check of the native compiler's exit test, without readelf.
//   check_exe <executable> <map>
// The executable must be a static x86-64 Linux ELF64 program: type ET_EXEC, machine EM_X86_64, at least one PT_LOAD
// segment, no PT_INTERP (no program interpreter, so no dynamic loader) and no PT_DYNAMIC (no shared libraries), and
// none of the names a C library or dynamic loader would leave in a file (libc.so, GLIBC_, ld-linux, __libc_). The map
// (`okayscript build --map`) lists everything the executable was made from, one "kind name module" line each; every
// module must be the program's own module, one it imports ("module NAME" lines), the prelude std.core, or OkayCodegen's start code.
// Written from the System V ELF gABI (ELF header, program header table, segment types). Our own code.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::uint64_t le(const std::vector<unsigned char>& b, std::size_t at, int n) {
    std::uint64_t v = 0;
    for (int i = n - 1; i >= 0; --i) v = (v << 8) | b[at + static_cast<std::size_t>(i)];
    return v;
}

int fail(const std::string& why) {
    std::fprintf(stderr, "%s\n", why.c_str());
    return 1;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 3) return fail("usage: check_exe <executable> <map>");
    std::ifstream in(argv[1], std::ios::binary);
    std::vector<unsigned char> b((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (b.size() < 64) return fail("too small for an ELF64 header");
    if (b[0] != 0x7F || b[1] != 'E' || b[2] != 'L' || b[3] != 'F') return fail("not an ELF file");
    if (b[4] != 2 || b[5] != 1) return fail("not ELF64 little-endian");
    if (le(b, 16, 2) != 2) return fail("e_type is not ET_EXEC");
    if (le(b, 18, 2) != 62) return fail("e_machine is not EM_X86_64");
    std::uint64_t phoff = le(b, 32, 8);
    std::uint64_t phentsize = le(b, 54, 2);
    std::uint64_t phnum = le(b, 56, 2);
    if (phentsize < 56 || phoff + phentsize * phnum > b.size()) return fail("bad program header table");
    int loads = 0;
    for (std::uint64_t i = 0; i < phnum; ++i) {
        std::uint64_t type = le(b, static_cast<std::size_t>(phoff + i * phentsize), 4);
        if (type == 1) ++loads;
        if (type == 2) return fail("has a PT_DYNAMIC segment (shared libraries)");
        if (type == 3) return fail("has a PT_INTERP segment (a dynamic loader)");
    }
    if (loads == 0) return fail("no PT_LOAD segment");
    const std::string bytes(b.begin(), b.end());
    for (const char* word : {"libc.so", "GLIBC_", "ld-linux", "__libc_"}) {
        if (bytes.find(word) != std::string::npos) return fail(std::string("contains '") + word + "'");
    }
    std::ifstream mapFile(argv[2]);
    std::string line;
    std::string program;
    int entries = 0;
    std::vector<std::string> imported;  // "module NAME" lines: the files the program imports
    while (std::getline(mapFile, line)) {
        std::istringstream ls(line);
        std::string kind, name, module;
        ls >> kind >> name >> module;
        if (kind == "program") {
            program = name;
            continue;
        }
        if (kind.empty()) continue;
        if (kind == "module") {
            imported.push_back(name);
            continue;
        }
        ++entries;
        if (module != program && module != "std.core" && module != "okaycodegen" &&
            std::find(imported.begin(), imported.end(), module) == imported.end())
            return fail("map: " + name + " comes from " + module);
    }
    if (program.empty() || entries == 0) return fail("map: empty or no program line");
    return 0;
}
