// The `okayscript` command with the native compiler (design note 6.6 and 10):
//   okayscript build <file.okay> [-o <executable>] [--map <file>] [--ir] [--no-opt] [--release]
//   okayscript check <file.okay>
//   okayscript run <file.okay> [args...]
// Anything else goes to the VM command line (okayscript/cli/main.cpp, unchanged), so `okayscript file.okay` runs a
// script exactly as before. A module file (first line `module name`) becomes a static x86-64 Linux executable made by
// OkayCodegen; nothing from a C library or the engine is in it.
// Exit codes, as the VM command line's: 0 done, 2 the source has a mistake, 64 usage, 66 the file can't be read,
// 73 the executable can't be written; `run` ends with the program's own exit code.
// Our own code.
#include "Check.hpp"
#include "Diag.hpp"
#include "Lower.hpp"
#include "ModuleParser.hpp"
#include "StdFiles.hpp"

#include "ir/ir.hpp"
#include "x64/linux_elf.hpp"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

int okayscript_vm_main(int argc, char** argv);  // okayscript/cli/main.cpp's main, renamed by build.sh

namespace okayscript {
namespace native {
namespace {

struct Options {
    std::string command;
    std::string input;
    std::string output;
    std::string mapPath;
    bool printIr = false;
    bool optimize = true;
    bool release = false;  // integer overflow wraps instead of panicking (design note 3.2)
    std::vector<std::string> runArgs;
};

int Usage(const std::string& why) {
    if (!why.empty()) std::cerr << "okayscript: " << why << "\n";
    std::cerr << "usage: okayscript build <file.okay> [-o <executable>] [--map <file>] [--ir] [--no-opt] [--release]\n"
                 "       okayscript check <file.okay>\n"
                 "       okayscript run <file.okay> [args...]\n";
    return 64;
}

bool ReadFile(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

// "file:line:col: error CODE: message", then the source line and a caret under the column.
void Report(const std::string& path, const std::string& source, const CompileError& e) {
    std::cerr << path << ":" << e.line << ":" << e.col << ": error " << e.code << ": " << e.what() << "\n";
    std::istringstream lines(source);
    std::string text;
    for (int i = 1; std::getline(lines, text); ++i) {
        if (i != e.line) continue;
        std::cerr << "    " << text << "\n    ";
        for (int c = 1; c < e.col && c <= static_cast<int>(text.size()); ++c) std::cerr << (text[c - 1] == '\t' ? '\t' : ' ');
        std::cerr << "^\n";
        break;
    }
}

// Compile one module file to executable bytes; 0, or the exit code after reporting a mistake.
int Compile(const Options& o, std::vector<unsigned char>& exe, std::string& moduleName, std::vector<MapEntry>& map) {
    std::string source;
    if (!ReadFile(o.input, source)) {
        std::cerr << "okayscript: can't read " << o.input << "\n";
        return 66;
    }
    const StdFile* core = nullptr;
    for (const StdFile& f : StdFiles())
        if (std::strcmp(f.name, "core.okay") == 0) core = &f;
    if (!core) {
        std::cerr << "okayscript: the prelude std/core.okay is missing from this build\n";
        return 70;
    }
    const std::string corePath = "std/core.okay";
    const std::string coreText = core->text;
    std::unique_ptr<ModuleFile> prog;
    std::unique_ptr<ModuleFile> prelude;
    try {
        prog = std::make_unique<ModuleFile>(ParseModule(source, o.input));
    } catch (const CompileError& e) {
        Report(o.input, source, e);
        return 2;
    }
    try {
        prelude = std::make_unique<ModuleFile>(ParseModule(coreText, corePath));
    } catch (const CompileError& e) {
        Report(corePath, coreText, e);
        return 2;
    }
    moduleName = prog->name;
    std::unique_ptr<Program> p;
    try {
        p = CheckProgram(std::move(prog), std::move(prelude));
    } catch (const CompileError& e) {
        if (e.file == 1) Report(corePath, coreText, e);
        else Report(o.input, source, e);
        return 2;
    }
    if (o.command == "check") return 0;
    LowerOptions lower;
    lower.overflowChecks = !o.release;
    okaycodegen::Module m = LowerProgram(*p, map, lower);
    if (o.optimize) okaycodegen::optimizeModule(m);
    if (o.printIr) std::cout << okaycodegen::printModule(m, true);
    std::string error;
    okaycodegen::x64::ExecutableOptions xo;
    xo.debugLine = true;
    exe = okaycodegen::x64::elfExecutable(m, error, xo);
    if (exe.empty()) {
        std::cerr << "okayscript: OkayCodegen could not write the executable: " << error << "\n";
        return 70;
    }
    return 0;
}

bool WriteExecutable(const std::string& path, const std::vector<unsigned char>& bytes) {
    std::remove(path.c_str());
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (!out) return false;
    return chmod(path.c_str(), 0755) == 0;
}

std::string DefaultOutput(const std::string& input) {
    std::string out = input;
    if (out.size() > 5 && out.compare(out.size() - 5, 5, ".okay") == 0) out.resize(out.size() - 5);
    else out += ".out";
    return out;
}

int NativeMain(int argc, char** argv) {
    Options o;
    o.command = argv[1];
    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        if (o.command == "run" && !o.input.empty()) {
            o.runArgs.push_back(a);
        } else if (a == "-o" && o.command == "build") {
            if (i + 1 >= argc) return Usage("-o needs a file name");
            o.output = argv[++i];
        } else if (a == "--map" && o.command == "build") {
            if (i + 1 >= argc) return Usage("--map needs a file name");
            o.mapPath = argv[++i];
        } else if (a == "--ir" && o.command == "build") {
            o.printIr = true;
        } else if (a == "--no-opt" && o.command != "check") {
            o.optimize = false;
        } else if (a == "--release" && o.command != "check") {
            o.release = true;
        } else if (!a.empty() && a[0] == '-' && a != "-") {
            return Usage("unknown option " + a);
        } else if (o.input.empty()) {
            o.input = a;
        } else {
            return Usage("one source file at a time (stage 2 has no imports of other files)");
        }
    }
    if (o.input.empty()) return Usage("no source file");
    std::vector<unsigned char> exe;
    std::string moduleName;
    std::vector<MapEntry> map;
    int rc = Compile(o, exe, moduleName, map);
    if (rc != 0 || o.command == "check") return rc;
    if (o.command == "build") {
        if (o.output.empty()) o.output = DefaultOutput(o.input);
        if (!WriteExecutable(o.output, exe)) {
            std::cerr << "okayscript: can't write " << o.output << "\n";
            return 73;
        }
        if (!o.mapPath.empty()) {
            std::ofstream mf(o.mapPath);
            mf << "program " << moduleName << "\n";
            for (const MapEntry& e : map) mf << e.kind << " " << e.name << " " << e.module << "\n";
            mf << "start _start okaycodegen\n";
            if (!mf) {
                std::cerr << "okayscript: can't write " << o.mapPath << "\n";
                return 73;
            }
        }
        return 0;
    }
    // run: write it to a private temporary file, run it, remove it.
    char path[] = "/tmp/okayscript-run-XXXXXX";
    int fd = mkstemp(path);
    if (fd < 0 || close(fd) != 0 || !WriteExecutable(path, exe)) {
        std::cerr << "okayscript: can't write a temporary executable\n";
        return 73;
    }
    std::vector<char*> args;
    args.push_back(path);
    for (std::string& a : o.runArgs) args.push_back(&a[0]);
    args.push_back(nullptr);
    std::cout.flush();
    pid_t pid = fork();
    if (pid == 0) {
        execv(path, args.data());
        _exit(127);
    }
    int status = 0;
    if (pid > 0) waitpid(pid, &status, 0);
    unlink(path);
    if (pid < 0) return 70;
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    return 70;
}

}  // namespace
}  // namespace native
}  // namespace okayscript

int main(int argc, char** argv) {
    if (argc >= 2 && (std::strcmp(argv[1], "build") == 0 || std::strcmp(argv[1], "check") == 0 ||
                      std::strcmp(argv[1], "run") == 0))
        return okayscript::native::NativeMain(argc, argv);
    return okayscript_vm_main(argc, argv);
}
