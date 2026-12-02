// The driver: three programs built by hand as IR (tests/win64_programs.hpp) become Windows .exe files in a
// temporary folder (exit code 42; the sum 1..100 printed; the recursive fib(20) printed). They are NOT run
// here: there is no Windows (and no Wine) on this machine. tests/win64_expect.txt lists what each must do;
// a Windows run (the CI step proposed in the stage 8 report) checks it. Set OKAYCODEGEN_EXE_DIR to keep the
// files in a folder of your choice; otherwise they are written to a fresh folder under $TMPDIR (or /tmp) and
// removed again.
#include "check.hpp"

#include "win64_programs.hpp"
#include "x64/windows_pe.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

using namespace okaycodegen;
using okaycodegen_test::check;

namespace {

struct Program {
    const char* file;
    Module (*build)();
};

}  // namespace

int main() {
    const char* keepDir = std::getenv("OKAYCODEGEN_EXE_DIR");
    std::string dir;
    if (keepDir && *keepDir) {
        dir = keepDir;
        mkdir(dir.c_str(), 0755);
    } else {
        const char* tmp = std::getenv("TMPDIR");
        std::string tmpl = std::string(tmp && *tmp ? tmp : "/tmp") + "/okaycodegen-win64-XXXXXX";
        std::vector<char> buf(tmpl.begin(), tmpl.end());
        buf.push_back('\0');
        if (!mkdtemp(buf.data())) {
            std::fprintf(stderr, "FAIL no temporary folder\n");
            return 1;
        }
        dir = buf.data();
    }
    const Program programs[] = {
        {"exit42.exe", win64_programs::exit42},
        {"sum100.exe", win64_programs::sum100},
        {"fib20.exe", win64_programs::fib20},
    };
    std::vector<std::string> written;
    for (const Program& p : programs) {
        std::string error;
        std::vector<unsigned char> exe = x64::peExecutable(p.build(), error);
        check(std::string(p.file) + " built", !exe.empty() && error.empty(), error);
        if (exe.empty()) continue;
        std::string path = dir + "/" + p.file;
        {
            std::ofstream out(path, std::ios::binary);
            out.write(reinterpret_cast<const char*>(exe.data()), static_cast<std::streamsize>(exe.size()));
        }
        std::ifstream back(path, std::ios::binary | std::ios::ate);
        check(std::string(p.file) + " written", back && static_cast<std::size_t>(back.tellg()) == exe.size());
        check(std::string(p.file) + " starts with MZ", exe.size() > 2 && exe[0] == 'M' && exe[1] == 'Z');
        written.push_back(path);
    }
    // The same program twice gives the same bytes (no time stamps or addresses leak in).
    {
        std::string e1, e2;
        std::vector<unsigned char> a = x64::peExecutable(win64_programs::fib20(), e1);
        std::vector<unsigned char> b = x64::peExecutable(win64_programs::fib20(), e2);
        check("the output is reproducible", !a.empty() && a == b);
    }
    if (keepDir && *keepDir) {
        std::printf("win64 programs kept in %s (not run: needs Windows)\n", dir.c_str());
    } else {
        for (const std::string& f : written) unlink(f.c_str());
        rmdir(dir.c_str());
    }
    return okaycodegen_test::finish("win64_programs");
}
