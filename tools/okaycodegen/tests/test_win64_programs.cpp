// The driver: three programs built by hand as IR (tests/win64_programs.hpp) become Windows .exe files in a
// temporary folder (exit code 42; the sum 1..100 printed; the recursive fib(20) printed). They are NOT run
// here: there is no Windows (and no Wine) on this machine. tests/win64_expect.txt lists what each must do;
// a Windows run (the CI step proposed in the stage 8 report) checks it. Set OKAYCODEGEN_EXE_DIR to keep the
// files in a folder of your choice; otherwise they are written to a fresh folder under $TMPDIR (or /tmp) and
// removed again.
// A fourth program, sysv_mixed.exe, is built with PeOptions::systemVInside: main calls f(40, 2.0), an integer and a
// float argument in one call (the Microsoft x64 selection refuses that); it exits with 42. Its stand-in build
// (x64/windows_pe.hpp, standInElf) runs here and must exit with 42 too.
#include "check.hpp"

#include "win64_programs.hpp"
#include "x64/windows_pe.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace okaycodegen;
using okaycodegen_test::check;

namespace {

struct Program {
    const char* file;
    Module (*build)();
};

// f(i, d) = i + (i64)d; main() = f(40, 2.0).
Module mixedArguments() {
    Function f;
    f.name = "f";
    f.params = 1;
    f.fpParams = {1};
    f.fpParamWidths = {8};
    Inst toInt;
    toInt.op = Inst::Op::Cvt;
    toInt.fp = true;
    toInt.dst = 2;
    toInt.a = Operand::vreg(1);
    toInt.extra = 8;                 // from a double
    toInt.b = Operand::number(-8);   // to a 64-bit integer, toward zero
    Inst add;
    add.op = Inst::Op::Add;
    add.dst = 3;
    add.a = Operand::vreg(0);
    add.b = Operand::vreg(2);
    Inst ret;
    ret.op = Inst::Op::Ret;
    ret.a = Operand::vreg(3);
    f.blocks.push_back(Block{"entry", {toInt, add, ret}, -1, 0});
    Function m;
    m.name = "main";
    Inst toDouble;
    toDouble.op = Inst::Op::Cvt;
    toDouble.fp = true;
    toDouble.dst = 0;
    toDouble.a = Operand::number(2);
    toDouble.extra = 0;               // from an integer
    toDouble.b = Operand::number(8);  // to a double
    Inst call;
    call.op = Inst::Op::Call;
    call.func = "f";
    call.dst = 1;
    call.args = {Operand::number(40)};
    call.fpArgs = {Operand::vreg(0)};
    call.fpWidths = {8};
    Inst mret;
    mret.op = Inst::Op::Ret;
    mret.a = Operand::vreg(1);
    m.blocks.push_back(Block{"entry", {toDouble, call, mret}, -1, 0});
    Module mod;
    mod.funcs = {f, m};
    return mod;
}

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
    // System V inside: the program the Microsoft x64 selection refuses, as a .exe and as the stand-in ELF that runs here.
    {
        x64::PeOptions po;
        po.systemVInside = true;
        po.imports = {"ExitProcess"};
        std::string error;
        std::vector<unsigned char> plain = x64::peExecutable(mixedArguments(), error);
        check("the Microsoft x64 selection refuses an integer and a float argument", plain.empty() && !error.empty());
        error.clear();
        std::vector<unsigned char> exe = x64::peExecutable(mixedArguments(), error, po);
        check("sysv_mixed.exe built", !exe.empty() && exe[0] == 'M' && exe[1] == 'Z', error);
        std::string path = dir + "/sysv_mixed.exe";
        {
            std::ofstream out(path, std::ios::binary);
            out.write(reinterpret_cast<const char*>(exe.data()), static_cast<std::streamsize>(exe.size()));
        }
        written.push_back(path);
        std::vector<unsigned char> elf = x64::standInElf(mixedArguments(), error, po);
        check("its stand-in build", !elf.empty(), error);
        std::string elfPath = dir + "/sysv_mixed.elf";
        {
            std::ofstream out(elfPath, std::ios::binary);
            out.write(reinterpret_cast<const char*>(elf.data()), static_cast<std::streamsize>(elf.size()));
        }
        chmod(elfPath.c_str(), 0755);
        int status = -1;
        pid_t pid = fork();
        if (pid == 0) {
            execl(elfPath.c_str(), elfPath.c_str(), static_cast<char*>(nullptr));
            _exit(127);
        }
        if (pid > 0) waitpid(pid, &status, 0);
        check("the stand-in build exits with 42", WIFEXITED(status) && WEXITSTATUS(status) == 42,
              "status " + std::to_string(status));
        unlink(elfPath.c_str());
        po.imports = {"WriteFile"};
        check("ExitProcess must be imported", x64::peExecutable(mixedArguments(), error, po).empty());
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
