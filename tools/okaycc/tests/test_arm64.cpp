// okay-cc --target arm64: compile okay-cc's own run-and-compare C programs (tests/progs: the ones test_diff runs on
// x86-64, the two multi-file sets of test_link, libc/use.c and var/main.c) for AArch64 Linux, link them with our C
// library built for AArch64 (OkayCodegen's linker), and check that every one builds and links. Then run each in
// OkayCodegen's AArch64 interpreter (tools/okaycodegen/tests/arm64_sim.hpp; nothing here can run ARM64 code
// otherwise) and compare its exit code and output with the same program built for x86-64 and run natively.
// A program the interpreter cannot run (an instruction or system call it does not know) is counted and listed,
// not hidden. With OKAY_ARM64_CC_OUT=<folder> the AArch64 executables are written there, each with <name>.code
// and <name>.out, the exit code and output of the x86-64 run, for the ARM64 machine of
// .github/workflows/okaycodegen-run.yml to run and compare.
#include "compile.hpp"
#include "diag.hpp"
#include "harness.hpp"
#include "link/link.hpp"
#include "target.hpp"
#include "tests/arm64_sim.hpp"

#include <dirent.h>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {

using Bytes = std::vector<unsigned char>;

std::string readFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void writeFile(const std::string& path, const std::string& bytes) {
    std::ofstream out(path, std::ios::binary);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

// Our C library for the current target (the files test_diff links), compiled with our include folder.
// The small set test_diff links, or with `all` the files test_cppdiff links (exceptions, math, files, time, ...).
std::vector<Bytes> libcObjects(bool all) {
    std::vector<const char*> files = {"lib/write.c", "lib/exit.c", "lib/mem.c", "lib/str.c", "lib/printf.c",
                                      "lib/extra.c", "lib/alloc.c"};
    if (all)
        for (const char* more : {"lib/eh.c", "lib/m.c", "lib/stdio.c", "lib/time.c", "lib/signal.c", "lib/net.c",
                                 "lib/sys.c"})
            files.push_back(more);
    std::vector<std::string> inc = {"include"};
    std::vector<Bytes> objs;
    for (const char* path : files) {
        okaycc::Diagnostics d;
        Bytes obj = okaycc::compileToObject(readFile(path), d, path, inc);
        if (!d.ok() || obj.empty()) {
            std::fprintf(stderr, "FAIL libc %s\n%s", path, d.format().c_str());
            return {};
        }
        objs.push_back(std::move(obj));
    }
    return objs;
}

struct Program {
    std::string name;
    std::vector<std::string> sources;
    std::vector<std::string> includes;
    bool cpp = false;  // a C++ program: linked with the whole C library
};

// One program for the current target: a single self-contained executable if it compiles that way, else the objects of
// its files linked with our C library.
Bytes build(const Program& p, const std::vector<Bytes>& libc, std::string& why) {
    if (p.sources.size() == 1) {
        okaycc::Diagnostics d;
        Bytes bin = okaycc::compileToElf(readFile(p.sources[0]), d, p.sources[0], p.includes);
        if (d.ok() && !bin.empty()) return bin;
    }
    std::vector<Bytes> objs;
    for (const std::string& s : p.sources) {
        okaycc::Diagnostics d;
        Bytes obj = okaycc::compileToObject(readFile(s), d, s, p.includes);
        if (!d.ok() || obj.empty()) {
            why = "compile " + s + ": " + d.format();
            return {};
        }
        objs.push_back(std::move(obj));
    }
    for (const Bytes& o : libc) objs.push_back(o);
    std::string error;
    Bytes bin = okaycodegen::linkObjects(objs, error);
    if (bin.empty()) why = "link: " + error;
    return bin;
}

// Run an x86-64 executable natively: its exit code (-1 if it did not exit) and standard output.
int runNative(const Bytes& bin, std::string& out) {
    char tmpl[] = "/tmp/okayarmXXXXXX";
    char* dir = mkdtemp(tmpl);
    if (!dir) return -1;
    std::string folder(dir);
    std::string exe = folder + "/p";
    writeFile(exe, std::string(bin.begin(), bin.end()));
    chmod(exe.c_str(), 0755);
    int run = std::system((exe + " > " + folder + "/o").c_str());
    out = readFile(folder + "/o");
    std::system(("rm -rf " + folder).c_str());
    return WIFEXITED(run) ? WEXITSTATUS(run) : -1;
}

}  // namespace

int main() {
    std::vector<Program> progs;
    if (DIR* dir = opendir("tests/progs")) {
        std::vector<std::string> names;
        while (dirent* ent = readdir(dir)) {
            std::string n = ent->d_name;
            if (n.size() > 2 && n.compare(n.size() - 2, 2, ".c") == 0) names.push_back(n);
        }
        closedir(dir);
        std::sort(names.begin(), names.end());
        for (const std::string& n : names) progs.push_back({n.substr(0, n.size() - 2), {"tests/progs/" + n}, {}});
    } else {
        std::fprintf(stderr, "FAIL cannot open tests/progs\n");
        return 1;
    }
    progs.push_back({"multi", {"tests/progs/multi/a.c", "tests/progs/multi/b.c", "tests/progs/multi/main.c"}, {}});
    progs.push_back({"five",
                     {"tests/progs/five/a.c", "tests/progs/five/b.c", "tests/progs/five/c.c", "tests/progs/five/d.c",
                      "tests/progs/five/main.c"},
                     {}});
    progs.push_back({"libc_use", {"tests/progs/libc/use.c"}, {}});
    progs.push_back({"var_main", {"tests/progs/var/main.c"}, {"include"}});

    // OKAY_ARM64_CPP=1 adds the C++ programs of test_cppdiff (tests/progs_cpp, tests/progs_cpp_std): many, so not
    // part of the default run.
    if (std::getenv("OKAY_ARM64_CPP")) {
        for (const char* group : {"tests/progs_cpp", "tests/progs_cpp_std"}) {
            DIR* dir = opendir(group);
            if (!dir) continue;
            std::vector<std::string> names;
            while (dirent* ent = readdir(dir)) {
                std::string n = ent->d_name;
                if (n.size() > 4 && n.compare(n.size() - 4, 4, ".cpp") == 0) names.push_back(n);
            }
            closedir(dir);
            std::sort(names.begin(), names.end());
            bool isStd = std::string(group) == "tests/progs_cpp_std";
            for (const std::string& n : names) {
                Program p;
                p.name = std::string(isStd ? "std_" : "cpp_") + n.substr(0, n.size() - 4);
                p.sources = {std::string(group) + "/" + n};
                if (isStd) p.includes = {"include"};
                p.cpp = true;
                progs.push_back(p);
            }
        }
    }

    const char* outDir = std::getenv("OKAY_ARM64_CC_OUT");
    if (outDir) mkdir(outDir, 0755);

    okaycc::setTarget(okaycc::Target::X64);
    std::vector<Bytes> libcX64 = libcObjects(false);
    std::vector<Bytes> libcX64All = libcObjects(true);
    okaycc::setTarget(okaycc::Target::Arm64);
    std::vector<Bytes> libcArm = libcObjects(false);
    std::vector<Bytes> libcArmAll = libcObjects(true);
    if (libcX64.empty() || libcArm.empty() || libcX64All.empty() || libcArmAll.empty()) return 1;

    int built = 0, ran = 0, matched = 0, unsupported = 0, mismatched = 0, noNative = 0, notBuilt = 0;
    std::vector<std::string> unsupportedList;
    for (const Program& p : progs) {
        okaycc::setTarget(okaycc::Target::X64);
        std::string whyX;
        Bytes x64 = build(p, p.cpp ? libcX64All : libcX64, whyX);
        okaycc::setTarget(okaycc::Target::Arm64);
        std::string whyA;
        Bytes arm = build(p, p.cpp ? libcArmAll : libcArm, whyA);
        if (arm.empty()) {
            // A C++ program may use what has no AArch64 form (inline x86 assembly: asm40.cpp): listed, not a failure.
            std::fprintf(stderr, "%s %s does not build for arm64: %s\n", p.cpp ? "note" : "FAIL", p.name.c_str(),
                         whyA.c_str());
            if (p.cpp) ++notBuilt;
            else ++okaycc_test::gFail;
            continue;
        }
        if (arm.size() < 20 || arm[18] != 183) {
            std::fprintf(stderr, "FAIL %s: not an AArch64 file\n", p.name.c_str());
            ++okaycc_test::gFail;
            continue;
        }
        ++built;
        ++okaycc_test::gPass;
        if (x64.empty()) {
            // The x86-64 build is what the expected output comes from; without it there is nothing to compare with.
            ++noNative;
            std::fprintf(stderr, "note %s: no x86-64 build to compare with: %s\n", p.name.c_str(), whyX.c_str());
            continue;
        }
        std::string want;
        int wantCode = runNative(x64, want);
        // For the ARM64 machine: every C program, and the C++ programs the interpreter already proved.
        auto keep = [&] {
            if (!outDir) return;
            std::string base = std::string(outDir) + "/" + p.name;
            writeFile(base, std::string(arm.begin(), arm.end()));
            writeFile(base + ".code", std::to_string(wantCode) + "\n");
            writeFile(base + ".out", want);
        };
        if (!p.cpp) keep();
        arm64sim::Machine m;
        arm64sim::Result r = m.run(arm, 600000000ULL);
        if (!r.ok) {
            ++unsupported;
            unsupportedList.push_back(p.name + ": " + r.error);
            continue;
        }
        ++ran;
        if (r.exitCode == wantCode && r.out1 == want) {
            ++matched;
            ++okaycc_test::gPass;
            if (p.cpp) keep();
        } else {
            ++mismatched;
            ++okaycc_test::gFail;
            std::fprintf(stderr, "FAIL %s: interpreter exit %d output [%s]; x86-64 exit %d output [%s]\n", p.name.c_str(),
                         r.exitCode, r.out1.c_str(), wantCode, want.c_str());
        }
    }
    std::printf("arm64: %zu programs, %d built and linked, %d ran in the interpreter, %d matched the x86-64 run, "
                "%d the interpreter could not run, %d differ%s\n",
                progs.size(), built, ran, matched, unsupported, mismatched, noNative ? " (some had no x86-64 build)" : "");
    if (notBuilt) std::printf("  %d C++ programs do not build for arm64 (x86 assembly, listed on stderr)\n", notBuilt);
    for (const std::string& u : unsupportedList) std::printf("  not run: %s\n", u.c_str());
    return okaycc_test::done("arm64");
}
