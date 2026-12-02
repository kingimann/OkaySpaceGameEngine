#pragma once

// Compile a program with okay-cc and run it: test_elf and test_codegen use this. The program is one
// static executable (compileToElf), or, when it needs our C library, an object linked with the
// library objects it may call (OkayCodegen's linker).
#include "compile.hpp"
#include "diag.hpp"
#include "link/link.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace okaycc_test {

inline std::vector<std::vector<unsigned char>> smallLibc() {
    const char* files[] = {"lib/write.c", "lib/exit.c", "lib/mem.c", "lib/str.c", "lib/printf.c", "lib/extra.c",
                           "lib/alloc.c"};
    std::vector<std::string> inc = {"include"};
    std::vector<std::vector<unsigned char>> objs;
    for (const char* path : files) {
        std::ifstream in(path);
        std::string src((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        okaycc::Diagnostics d;
        auto obj = okaycc::compileToObject(src, d, path, inc);
        if (!d.ok() || obj.empty()) return {};
        objs.push_back(std::move(obj));
    }
    return objs;
}

// The program's exit code, or -1 when it did not compile, link or exit.
inline int runExit(const std::string& src) {
    okaycc::Diagnostics d;
    std::vector<unsigned char> bin = okaycc::compileToElf(src, d);
    if (!d.ok() || bin.empty()) {
        okaycc::Diagnostics d2;
        auto obj = okaycc::compileToObject(src, d2, "t.c");
        auto libc = smallLibc();
        std::string error;
        if (d2.ok() && !obj.empty() && !libc.empty()) {
            libc.insert(libc.begin(), std::move(obj));
            bin = okaycodegen::linkObjects(libc, error);
            if (!bin.empty()) d.clear();
        }
    }
    if (!d.ok() || bin.empty()) {
        std::fprintf(stderr, "no elf\n%s", d.format().c_str());
        return -1;
    }
    char tmpl[] = "/tmp/okayccXXXXXX";
    char* dir = mkdtemp(tmpl);
    if (!dir) return -1;
    std::string folder(dir);
    std::string path = folder + "/p";
    {
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bin.data()), static_cast<std::streamsize>(bin.size()));
    }
    if (chmod(path.c_str(), 0755) != 0) {
        std::system(("rm -rf " + folder).c_str());
        return -1;
    }
    int run = std::system(path.c_str());
    std::system(("rm -rf " + folder).c_str());
    if (!WIFEXITED(run)) return -1;
    return WEXITSTATUS(run);
}

}  // namespace okaycc_test
