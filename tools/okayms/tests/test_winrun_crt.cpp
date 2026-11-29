// okay-winrun (tools/okaywinrun) with programs built by MinGW: its own C runtime (msvcrt.dll: printf and wprintf,
// scanf, setjmp, files, strings, time, ...), kernel32's file, text,
// time and system functions, threads, semaphores and handles (sys.c), advapi32, ws2_32 and bcrypt. Each program in tests/winrun_crt is built with MinGW (C programs three
// ways: against msvcrt's printf, the same fully static, and with MinGW's own printf; the C++ program static, as the
// suite's reference programs are), run under Wine and under okay-winrun in the same folder, and the two runs must give
// the same stdout, stderr and exit code, byte for byte. Without Wine, only okay-winrun's exit codes are checked. Without
// MinGW the test is skipped. refused.c checks what okay-winrun does differently on purpose (no Wine comparison).
#include "check.hpp"

#include <climits>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/wait.h>
#include <vector>

using namespace okayms_test;

namespace {

const std::string kDir = "/tmp/okayms-winrun-crt";

int Shell(const std::string& cmd) {
    const int rc = std::system(cmd.c_str());
    if (rc == -1 || !WIFEXITED(rc)) return -1;
    return WEXITSTATUS(rc);
}

std::string Slurp(const std::string& path) {
    std::ifstream in(path.c_str(), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// The real Wine, never okay-winrun itself (OKAYMS_RUNNER=own puts okay-winrun first on PATH under the name "wine").
std::string FindWine() {
    for (const char* c : {"/usr/lib/wine/wine64", "/usr/lib/x86_64-linux-gnu/wine/wine64", "/usr/bin/wine64"}) {
        if (Shell(std::string("test -x ") + c) == 0) return c;
    }
    return "";
}

struct Program {
    const char* source;    // in tests/winrun_crt
    const char* args;      // command-line arguments
    int exitCode;          // what both runs must end with
    bool cxx;
    const char* libs;
};

const Program kPrograms[] = {
    {"print.c", "", 0, false, ""},
    {"wide.c", "", 0, false, ""},
    {"scan.c", "", 0, false, ""},
    {"jmp.c", "", 3, false, ""},
    {"strings.c", "", 0, false, ""},
    {"files.c", "", 0, false, ""},
    {"time.c", "", 0, false, ""},
    {"misc.c", "", 0, false, ""},
    {"misc.c", "7 \"two words\"", 7, false, ""},
    {"k32.c", "", 0, false, ""},
    {"net.c", "", 0, false, " -lws2_32 -lbcrypt"},
    {"cpp.cpp", "", 4, true, ""},
    {"sys.c", "", 0, false, " -lws2_32"},
};

// TMPDIR is left out for Wine (it crashed at start with it set in a sandbox, program_check.hpp). time.c leaves out %Z:
// Wine names a zone differently when TZ is set.
int Run(const std::string& runner, const std::string& exe, const std::string& args, const std::string& tag) {
    return Shell("cd " + kDir + " && env -u TMPDIR WINEDEBUG=-all WINEPREFIX=$HOME/.okayms-wine timeout 60 " + runner + " " +
                 exe + " " + args + " >" + tag + ".out 2>" + tag + ".err");
}

}  // namespace

int main() {
    Tally tally;
    std::printf("okay-winrun: MinGW programs (msvcrt, kernel32 files, ws2_32, bcrypt) against Wine\n");
    if (Shell("command -v x86_64-w64-mingw32-gcc >/dev/null && command -v x86_64-w64-mingw32-g++ >/dev/null") != 0) {
        std::printf("skipping: MinGW is not installed\n");
        return tally.finish(0);
    }
    char real[PATH_MAX];
    CHECK(tally, realpath("build/okay-winrun", real) != nullptr);
    const std::string runner = real;
    Shell("rm -rf " + kDir + " && mkdir -p " + kDir);
    const std::string wine = FindWine();
    if (wine.empty()) std::printf("Wine is not installed: only okay-winrun's exit codes are checked\n");

    int tests = 0, same = 0, compared = 0;
    for (const Program& p : kPrograms) {
        const std::string src = "tests/winrun_crt/" + std::string(p.source);
        std::vector<std::pair<std::string, std::string>> builds;  // (tag, flags)
        if (p.cxx) {
            builds.push_back({"static", "-static -O1"});
        } else {
            builds.push_back({"msvcrt", "-D__USE_MINGW_ANSI_STDIO=0"});
            builds.push_back({"static", "-static -D__USE_MINGW_ANSI_STDIO=0"});
            builds.push_back({"mingw", ""});
        }
        ++tests;
        for (const auto& b : builds) {
            const std::string base = std::string(p.source) + "-" + b.first + (p.args[0] ? "-args" : "");
            const std::string exe = kDir + "/" + base + ".exe";
            const std::string compiler = p.cxx ? "x86_64-w64-mingw32-g++" : "x86_64-w64-mingw32-gcc";
            const int built = Shell(compiler + " " + b.second + " -w -o " + exe + " " + src + p.libs + " 2>" + kDir + "/" + base + ".log");
            CHECK(tally, built == 0);
            if (built != 0) continue;
            const int own = Run(runner, exe, p.args, base + ".own");
            CHECK(tally, own == p.exitCode);
            if (own != p.exitCode)
                std::fprintf(stderr, "  %s: okay-winrun exit %d, wanted %d [%s]\n", base.c_str(), own, p.exitCode,
                             Slurp(kDir + "/" + base + ".own.err").c_str());
            if (wine.empty()) continue;
            const int ref = Run(wine, exe, p.args, base + ".wine");
            const std::string wo = Slurp(kDir + "/" + base + ".wine.out"), oo = Slurp(kDir + "/" + base + ".own.out");
            const std::string we = Slurp(kDir + "/" + base + ".wine.err"), oe = Slurp(kDir + "/" + base + ".own.err");
            ++compared;
            const bool match = ref == own && wo == oo && we == oe;
            CHECK(tally, ref == own);
            CHECK(tally, wo == oo);
            CHECK(tally, we == oe);
            if (match) ++same;
            else std::fprintf(stderr, "  %s differs from Wine (exit %d / %d): diff %s/%s.wine.out %s/%s.own.out\n", base.c_str(), ref,
                              own, kDir.c_str(), base.c_str(), kDir.c_str(), base.c_str());
        }
    }
    if (!wine.empty()) std::printf("%d of %d runs give the same output and exit code as Wine\n", same, compared);

    // What okay-winrun does differently on purpose: "%n" stores nothing, the ANSI code page is UTF-8, and CancelIoEx with
    // nothing pending fails (ERROR_NOT_FOUND) as Microsoft documents.
    {
        ++tests;
        const std::string exe = kDir + "/refused.exe";
        const int built = Shell("x86_64-w64-mingw32-gcc -D__USE_MINGW_ANSI_STDIO=0 -w -o " + exe + " tests/winrun_crt/refused.c 2>" + kDir +
                                "/refused.log");
        CHECK(tally, built == 0);
        if (built == 0) {
            CHECK(tally, Run(runner, exe, "", "refused") == 0);
            CHECK(tally, Slurp(kDir + "/refused.out") == "abcd\r\nn=5 acp=65001\r\ncancel=0 err=1168\r\n");
        }
    }
    return tally.finish(tests);
}
