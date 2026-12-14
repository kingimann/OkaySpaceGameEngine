// check_exe: the "no C library, no engine" check of the native compiler's exit test, without readelf.
//   check_exe <executable> <map> [--machine arm64]
// The executable must be a static x86-64 (with --machine arm64: AArch64) Linux ELF64 program: type ET_EXEC, machine
// EM_X86_64 (EM_AARCH64), at least one PT_LOAD
// segment, no PT_INTERP (no program interpreter, so no dynamic loader) and no PT_DYNAMIC (no shared libraries), and
// none of the names a C library or dynamic loader would leave in a file (libc.so, GLIBC_, ld-linux, __libc_). The map
// (`okayscript build --map`) is checked by reader_util.hpp's checkMap.
// With --hosted (an x86-64 program that loads libraries, design note 60): the program must instead be dynamically
// linked to the C library: a PT_INTERP naming /lib64/ld-linux-x86-64.so.2 and a PT_DYNAMIC; the C library's names are
// then expected, but no versioned symbol (GLIBC_: no C library code was linked in, only its functions are named).
// Written from the System V ELF gABI (ELF header, program header table, segment types). Our own code.
#include "reader_util.hpp"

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

}  // namespace

int main(int argc, char** argv) {
    bool arm64 = argc == 5 && std::string(argv[3]) == "--machine" && std::string(argv[4]) == "arm64";
    const bool hosted = argc == 4 && std::string(argv[3]) == "--hosted";
    if (argc != 3 && !arm64 && !hosted) return fail("usage: check_exe <executable> <map> [--machine arm64 | --hosted]");
    std::ifstream in(argv[1], std::ios::binary);
    std::vector<unsigned char> b((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (b.size() < 64) return fail("too small for an ELF64 header");
    if (b[0] != 0x7F || b[1] != 'E' || b[2] != 'L' || b[3] != 'F') return fail("not an ELF file");
    if (b[4] != 2 || b[5] != 1) return fail("not ELF64 little-endian");
    if (le(b, 16, 2) != 2) return fail("e_type is not ET_EXEC");
    if (!arm64 && le(b, 18, 2) != 62) return fail("e_machine is not EM_X86_64");
    if (arm64 && le(b, 18, 2) != 183) return fail("e_machine is not EM_AARCH64");
    std::uint64_t phoff = le(b, 32, 8);
    std::uint64_t phentsize = le(b, 54, 2);
    std::uint64_t phnum = le(b, 56, 2);
    if (phentsize < 56 || phoff + phentsize * phnum > b.size()) return fail("bad program header table");
    int loads = 0;
    bool dynamic = false;
    std::string interp;
    for (std::uint64_t i = 0; i < phnum; ++i) {
        const auto at = static_cast<std::size_t>(phoff + i * phentsize);
        std::uint64_t type = le(b, at, 4);
        if (type == 1) ++loads;
        if (type == 2 && !hosted) return fail("has a PT_DYNAMIC segment (shared libraries)");
        if (type == 3 && !hosted) return fail("has a PT_INTERP segment (a dynamic loader)");
        if (type == 2) dynamic = true;
        if (type == 3) {
            std::uint64_t off = le(b, at + 8, 8), size = le(b, at + 32, 8);
            if (size == 0 || off + size > b.size()) return fail("bad PT_INTERP");
            interp.assign(b.begin() + static_cast<std::ptrdiff_t>(off), b.begin() + static_cast<std::ptrdiff_t>(off + size - 1));
        }
    }
    if (loads == 0) return fail("no PT_LOAD segment");
    if (hosted && interp != "/lib64/ld-linux-x86-64.so.2") return fail("hosted, but PT_INTERP is '" + interp + "'");
    if (hosted && !dynamic) return fail("hosted, but no PT_DYNAMIC segment");
    const std::string bytes(b.begin(), b.end());
    for (const char* word : {"libc.so", "GLIBC_", "ld-linux", "__libc_"}) {
        if (hosted && std::strcmp(word, "GLIBC_") != 0) continue;
        if (bytes.find(word) != std::string::npos) return fail(std::string("contains '") + word + "'");
    }
    const std::string mapProblem = checkMap(argv[2]);
    if (!mapProblem.empty()) return fail(mapProblem);
    return 0;
}
