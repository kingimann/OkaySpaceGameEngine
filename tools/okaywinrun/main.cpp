// okay-winrun: run a 64-bit Windows console program made by okay-ms, on Linux x86-64, without Wine.
//   okay-winrun program.exe [arguments]     run it; the exit code is the program's
//   okay-winrun --info program.exe          list its sections and imports, and say which imports are missing
// 127 and one line on stderr when the program cannot be started (not a PE32+ x64 file), or when it calls a function
// okay-winrun does not have yet (OKAY_WINRUN_STRICT=1 refuses such a program before it starts).
#include "winrun.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

namespace {
bool ReadFile(const char* path, std::vector<uint8_t>& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}
}  // namespace

int main(int argc, char** argv) {
    int i = 1;
    const bool infoOnly = argc > 1 && std::string(argv[1]) == "--info";
    if (infoOnly) ++i;
    if (i >= argc) {
        std::fprintf(stderr, "usage: okay-winrun [--info] program.exe [arguments]\n");
        return 127;
    }
    std::vector<uint8_t> bytes;
    if (!ReadFile(argv[i], bytes)) {
        std::fprintf(stderr, "okay-winrun: cannot read %s\n", argv[i]);
        return 127;
    }
    std::string error;
    if (infoOnly) {
        okaywinrun::ImageInfo info;
        if (!okaywinrun::ReadImage(bytes, info, error)) {
            std::fprintf(stderr, "okay-winrun: %s: %s\n", argv[i], error.c_str());
            return 127;
        }
        std::printf("base 0x%llx, entry 0x%x, image %u bytes, subsystem %u\n", static_cast<unsigned long long>(info.preferredBase),
                    info.entryRva, info.sizeOfImage, info.subsystem);
        for (const auto& s : info.sections)
            std::printf("section %-8s rva 0x%06x size %u flags 0x%08x\n", s.name.c_str(), s.rva, s.virtualSize, s.flags);
        int missing = 0;
        for (const auto& imp : info.imports) {
            const bool have = okaywinrun::FindExport(imp.dll, imp.name) != nullptr;
            if (!have) ++missing;
            std::printf("import %s!%s%s\n", imp.dll.c_str(), imp.name.c_str(), have ? "" : "  (missing)");
        }
        std::printf("%zu imports, %d missing\n", info.imports.size(), missing);
        return missing ? 1 : 0;
    }
    std::vector<std::string> args(argv + i, argv + argc);
    okaywinrun::RunOptions options;
    const char* strict = std::getenv("OKAY_WINRUN_STRICT");
    options.strict = strict && *strict == '1';
    const int code = okaywinrun::RunImage(bytes, args, error, options);
    if (!error.empty()) std::fprintf(stderr, "okay-winrun: %s: %s\n", argv[i], error.c_str());
    return code;
}
