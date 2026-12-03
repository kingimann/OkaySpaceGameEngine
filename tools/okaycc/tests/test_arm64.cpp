// okay-cc --target arm64: compile okay-cc's own run-and-compare C programs (tests/progs: the ones test_diff runs on
// x86-64, the two multi-file sets of test_link, libc/use.c and var/main.c) for AArch64 Linux, link them with our C
// library built for AArch64 (OkayCodegen's linker), and check that every one builds and links. Then run each in
// OkayCodegen's AArch64 interpreter (tools/okaycodegen/tests/arm64_sim.hpp; nothing here can run ARM64 code
// otherwise) and compare its exit code and output with the same program built for x86-64 and run natively.
// Both run the same way: in a child process with this process's environment, standard output to a file, in this
// folder; the AArch64 one's system calls are done by this machine's kernel (tests/arm64_host.hpp, the hook
// okayscript's arm64_run uses too), so files, folders, pipes, sockets, clocks and child processes are real.
// A program the interpreter cannot run (an instruction or system call it does not know) is counted and listed,
// not hidden, and so is a program whose output cannot be the same on the two machines (kNotComparable below):
// neither counts as passing. OKAY_ARM64_ONLY=<name>,<name> runs only those programs. With OKAY_ARM64_CC_OUT=<folder> the AArch64 executables are written there, each with <name>.code
// and <name>.out, the exit code and output of the x86-64 run, for the ARM64 machine of
// .github/workflows/okaycodegen-run.yml to run and compare.
#include "compile.hpp"
#include "diag.hpp"
#include "harness.hpp"
#include "link/link.hpp"
#include "target.hpp"
#include "tests/arm64_host.hpp"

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

extern char** environ;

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

// Programs whose output cannot match the x86-64 run, each with the reason; they are built and run, and listed.
struct NotComparable {
    const char* name;
    const char* why;
};
const NotComparable kNotComparable[] = {
    {"std_posix39", "prints uname's machine name (aarch64 here, x86_64 there)"},
};
const char* notComparable(const std::string& name) {
    for (const NotComparable& n : kNotComparable)
        if (name == n.name) return n.why;
    return nullptr;
}

// What one run gave: the exit code (128 + the signal that ended it), its standard output, and why the simulator
// stopped (empty when the program ran to its end).
struct Run {
    int code = -1;
    std::string out;
    std::string stop;
};

// Runs `child` in a child process with standard output going to a file of a new folder (`exe` is that folder's
// "p", written from `bin` first); `child` ends the process. A minute at most.
template <typename Child>
Run runChild(const Bytes& bin, Child child) {
    Run run;
    char tmpl[] = "/tmp/okayarmXXXXXX";
    char* dir = mkdtemp(tmpl);
    if (!dir) return run;
    std::string folder(dir);
    std::string exe = folder + "/p";
    writeFile(exe, std::string(bin.begin(), bin.end()));
    chmod(exe.c_str(), 0755);
    std::fflush(nullptr);
    pid_t pid = fork();
    if (pid == 0) {
        int fd = open((folder + "/o").c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd < 0) _exit(127);
        dup2(fd, 1);
        close(fd);
        alarm(60);
        child(exe, folder + "/stop");
        _exit(127);
    }
    int status = 0;
    if (pid > 0) waitpid(pid, &status, 0);
    if (pid > 0) run.code = WIFEXITED(status) ? WEXITSTATUS(status) : WIFSIGNALED(status) ? 128 + WTERMSIG(status) : -1;
    run.out = readFile(folder + "/o");
    run.stop = readFile(folder + "/stop");
    for (const char* f : {"/p", "/o", "/stop"}) unlink((folder + f).c_str());
    rmdir(folder.c_str());
    return run;
}

// An x86-64 executable, natively.
Run runNative(const Bytes& bin) {
    return runChild(bin, [](const std::string& exe, const std::string&) {
        char* argv[] = {const_cast<char*>(exe.c_str()), nullptr};
        execve(exe.c_str(), argv, environ);
    });
}

// An AArch64 executable in the interpreter, its system calls done by this machine's kernel.
Run runArm64(const Bytes& bin, std::uint64_t maxSteps) {
    return runChild(bin, [&](const std::string& exe, const std::string& stopFile) {
        arm64sim::Host host;
        arm64sim::Machine m;
        m.stackBytes = 8u << 20;
        m.args.push_back(exe);
        for (char** e = environ; *e; ++e) m.env.push_back(*e);
        m.hook = arm64sim::hostCalls;
        m.hookContext = &host;
        m.pid = getpid();
        arm64sim::Result r = m.run(bin, maxSteps);
        if (!r.ok) {
            writeFile(stopFile, r.error);
            _exit(125);
        }
        arm64sim::exitAs(r);
    });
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

    if (const char* only = std::getenv("OKAY_ARM64_ONLY")) {
        std::string list = std::string(",") + only + ",";
        std::vector<Program> kept;
        for (const Program& p : progs)
            if (list.find("," + p.name + ",") != std::string::npos) kept.push_back(p);
        progs = kept;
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
    std::vector<std::string> unsupportedList, notComparableList;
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
        Run native = runNative(x64);
        const std::string& want = native.out;
        int wantCode = native.code;
        // For the ARM64 machine: every C program, and the C++ programs the interpreter already proved.
        auto keep = [&] {
            if (!outDir) return;
            std::string base = std::string(outDir) + "/" + p.name;
            writeFile(base, std::string(arm.begin(), arm.end()));
            writeFile(base + ".code", std::to_string(wantCode) + "\n");
            writeFile(base + ".out", want);
        };
        if (!p.cpp) keep();
        // 2e9 steps: the slowest program here, std_strtod43 (4000 correctly rounded strtod), takes 0.82e9.
        Run r = runArm64(arm, 2000000000ULL);
        if (!r.stop.empty()) {
            ++unsupported;
            unsupportedList.push_back(p.name + ": " + r.stop);
            continue;
        }
        ++ran;
        if (const char* why = notComparable(p.name)) {
            notComparableList.push_back(p.name + ": " + why + " (exit " + std::to_string(r.code) + ", x86-64 " +
                                        std::to_string(wantCode) + "; output " + (r.out == want ? "same" : "differs") + ")");
            continue;
        }
        if (r.code == wantCode && r.out == want) {
            ++matched;
            ++okaycc_test::gPass;
            if (p.cpp) keep();
        } else {
            ++mismatched;
            ++okaycc_test::gFail;
            std::fprintf(stderr, "FAIL %s: interpreter exit %d output [%s]; x86-64 exit %d output [%s]\n", p.name.c_str(),
                         r.code, r.out.c_str(), wantCode, want.c_str());
        }
    }
    std::printf("arm64: %zu programs, %d built and linked, %d ran in the interpreter, %d matched the x86-64 run, "
                "%d the interpreter could not run, %d differ, %zu not comparable%s\n",
                progs.size(), built, ran, matched, unsupported, mismatched, notComparableList.size(),
                noNative ? " (some had no x86-64 build)" : "");
    if (notBuilt) std::printf("  %d C++ programs do not build for arm64 (x86 assembly, listed on stderr)\n", notBuilt);
    for (const std::string& u : unsupportedList) std::printf("  not run: %s\n", u.c_str());
    if (!notComparableList.empty())
        std::printf("  %zu ran but are not comparable with the x86-64 run (not counted as passing):\n", notComparableList.size());
    for (const std::string& n : notComparableList) std::printf("  not comparable: %s\n", n.c_str());
    return okaycc_test::done("arm64");
}
