// The `okayscript` command with the native compiler (design note 6.6, 10 and 20):
//   okayscript build <file.okay> [-o <executable>] [--target <t>] [--map <file>] [--ir] [--no-opt] [--release]
//   okayscript check <file.okay> [--target <t>]
//   okayscript run <file.okay> [args...]
// Anything else goes to the VM command line (okayscript/cli/main.cpp, unchanged), so `okayscript file.okay` runs a
// script exactly as before. A module file (first line `module name`) becomes an executable made by OkayCodegen for the
// target (Target.hpp): a static x86-64 Linux ELF (linux-x64, the default), a static AArch64 Linux ELF (linux-arm64) or
// a Windows x64 console program (windows-x64, a PE .exe importing only kernel32.dll); nothing from a C library or the
// engine is in it. `--windows-stand-ins` (for the tests, with --target windows-x64) writes the Windows program's code as
// a Linux ELF in which each kernel32 function is a stand-in (OkayCodegen x64/windows_pe.hpp, standInElf), so the
// Windows code path runs here.
// Exit codes, as the VM command line's: 0 done, 2 the source has a mistake, 64 usage, 66 the file can't be read,
// 73 the executable can't be written; `run` ends with the program's own exit code.
// Our own code.
#include "Check.hpp"
#include "Diag.hpp"
#include "Lower.hpp"
#include "ModuleParser.hpp"
#include "StdFiles.hpp"
#include "Target.hpp"
#include "WindowsOs.hpp"

#include "arm64/linux_elf.hpp"
#include "ir/ir.hpp"
#include "x64/linux_elf.hpp"
#include "x64/windows_pe.hpp"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <set>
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
    bool emitObj = false;  // --emit obj: an ELF relocatable object for a C or C++ program (section 21)
    Target target = Target::LinuxX64;
    bool standIns = false;  // --windows-stand-ins
    std::vector<std::string> runArgs;
};

int Usage(const std::string& why) {
    if (!why.empty()) std::cerr << "okayscript: " << why << "\n";
    std::cerr << "usage: okayscript build <file.okay> [-o <executable>] [--target <t>] [--map <file>] [--ir] [--no-opt]"
                 " [--release]\n"
                 "                        [--emit exe|obj]\n"
                 "       okayscript check <file.okay> [--target <t>]\n"
                 "       okayscript run <file.okay> [args...]\n"
                 "targets: " << TargetNames() << " (default linux-x64)\n";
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

// One source file of the program being built.
struct SourceFile {
    std::string path;    // for messages
    std::string source;
    std::unique_ptr<ModuleFile> tree;
};

std::string DirectoryOf(const std::string& path) {
    std::size_t slash = path.rfind('/');
    return slash == std::string::npos ? std::string() : path.substr(0, slash + 1);
}

std::string RelativePath(std::string module) {
    for (char& c : module)
        if (c == '.') c = '/';
    return module + ".okay";
}

// The operating system layer (design note 8 and 28): one module name, one file per operating system; the target picks
// the file. std.os and std.fs import it and never name an OS.
const char* const kOsLayer = "std.os.layer";

// `a.b` is the file a/b.okay: beside the importing file, then beside the program, then in the standard library.
bool FindModule(const std::string& module, const std::string& importer, const std::string& rootDir, Target target,
                std::string& path, std::string& text) {
    const std::string rel = RelativePath(module);
    for (const std::string& dir : {DirectoryOf(importer), rootDir}) {
        path = dir + rel;
        if (ReadFile(path, text)) return true;
    }
    if (module.compare(0, 4, "std.") == 0) {
        std::string stdRel = rel.substr(4);
        if (module == kOsLayer) stdRel = target == Target::WindowsX64 ? "os/windows.okay" : "os/linux.okay";
        for (const StdFile& f : StdFiles())
            if (stdRel == f.name) {
                path = "std/" + stdRel;
                text = f.text;
                return true;
            }
    }
    return false;
}

struct LoadFailure {
    int index;  // the file the mistake is in
    CompileError error;
};

// Read every file `files[index]` imports, and what those import, once each. `chain` is the modules being read.
void LoadImports(std::vector<SourceFile>& files, std::size_t index, const std::string& rootDir, Target target,
                 std::vector<std::string>& chain) {
    chain.push_back(files[index].tree->name);
    for (std::size_t k = 0; k < files[index].tree->imports.size(); ++k) {
        const ImportDecl im = files[index].tree->imports[k];
        if (im.path == kArchModule) continue;
        bool cycle = false;
        for (const std::string& c : chain)
            if (c == im.path) cycle = true;
        if (cycle) {
            std::string text;
            for (const std::string& c : chain) text += c + " -> ";
            // the chain starts at the first file of the cycle
            std::size_t from = 0;
            while (chain[from] != im.path) ++from;
            text.clear();
            for (std::size_t i = from; i < chain.size(); ++i) text += chain[i] + " -> ";
            throw LoadFailure{static_cast<int>(index), CompileError("OS2028", im.line, im.col, "import cycle: " + text + im.path)};
        }
        bool have = false;
        for (const SourceFile& f : files)
            if (f.tree->name == im.path) have = true;
        if (have) continue;
        SourceFile f;
        if (!FindModule(im.path, files[index].path, rootDir, target, f.path, f.source))
            throw LoadFailure{static_cast<int>(index),
                              CompileError("OS2027", im.line, im.col,
                                           "cannot find module `" + im.path + "` (looked for " +
                                               RelativePath(im.path) + " beside this file)")};
        files.push_back(std::move(f));
        const int self = static_cast<int>(files.size()) - 1;
        try {
            files[static_cast<std::size_t>(self)].tree = std::make_unique<ModuleFile>(
                ParseModule(files[static_cast<std::size_t>(self)].source, files[static_cast<std::size_t>(self)].path));
        } catch (const CompileError& e) {
            throw LoadFailure{self, e};
        }
        if (files[static_cast<std::size_t>(self)].tree->name != im.path)
            throw LoadFailure{self, CompileError("OS2029", 1, 1,
                                                 "this file is imported as `" + im.path + "` but says `module " +
                                                     files[static_cast<std::size_t>(self)].tree->name + "`")};
        LoadImports(files, static_cast<std::size_t>(self), rootDir, target, chain);
    }
    chain.pop_back();
}

// Read, parse and check one program: the module file `source` (read from `input`), the prelude and everything they
// import. 0, or the exit code after reporting a mistake. `files` keeps the sources the Program points into.
int Front(const std::string& input, const std::string& source, Target target, bool objectMode,
          std::vector<SourceFile>& files, std::unique_ptr<Program>& p) {
    const StdFile* core = nullptr;
    for (const StdFile& f : StdFiles())
        if (std::strcmp(f.name, "core.okay") == 0) core = &f;
    if (!core) {
        std::cerr << "okayscript: the prelude std/core.okay is missing from this build\n";
        return 70;
    }
    files.clear();
    files.resize(2);
    files[0].path = input;
    files[0].source = source;
    files[1].path = "std/core.okay";
    files[1].source = core->text;
    for (std::size_t i = 0; i < 2; ++i) {
        try {
            files[i].tree = std::make_unique<ModuleFile>(ParseModule(files[i].source, files[i].path));
        } catch (const CompileError& e) {
            Report(files[i].path, files[i].source, e);
            return 2;
        }
    }
    try {
        std::vector<std::string> chain;
        LoadImports(files, 0, DirectoryOf(input), target, chain);
        chain.clear();
        LoadImports(files, 1, DirectoryOf(input), target, chain);
    } catch (const LoadFailure& f) {
        const SourceFile& sf = files[static_cast<std::size_t>(f.index)];
        Report(sf.path, sf.source, f.error);
        return 2;
    }
    std::vector<std::unique_ptr<ModuleFile>> trees;
    for (SourceFile& f : files) trees.push_back(std::move(f.tree));
    try {
        p = CheckProgram(std::move(trees), target, objectMode);
    } catch (const CompileError& e) {
        std::size_t at = e.file >= 0 ? static_cast<std::size_t>(e.file) : 0;
        Report(files[at].path, files[at].source, e);
        return 2;
    }
    return 0;
}

// The kernel32.dll functions a windows-x64 program imports: the compiler's operating system layer's (WindowsOs.hpp),
// then the program's `extern "C"` functions (std.os.layer's Windows file, design note 28), each once; with the argument
// counts of those that take more than 6 (their adapters copy the rest from the stack).
std::vector<std::string> Kernel32Imports(const Program& p, std::map<std::string, int>& args) {
    std::vector<std::string> names = WindowsImports();
    for (const FuncInfo& fi : p.funcs) {
        if (!fi.isExtern) continue;
        bool have = false;
        for (const std::string& n : names) have = have || n == fi.symbol;
        if (!have) names.push_back(fi.symbol);
        if (fi.decl->params.size() > 6) args[fi.symbol] = static_cast<int>(fi.decl->params.size());
    }
    return names;
}

// --windows-stand-ins for a program that imports more than the compiler's own layer does: the stand-ins of those
// kernel32 functions are OkayScript (okayscript/native/src/kernel32_standins.okay, built into the compiler), compiled
// here for linux-x64 as an object (its `export "C"` functions are `__okay_standin_<Name>`, which OkayCodegen's stand-in
// ELF calls, windows_pe.hpp) and added to the module. Its other names get the prefix `__okay_si.`, so its own copy of
// the standard library (with Linux system calls) does not meet the program's (with Windows calls). Test code only: the
// real .exe never has it. 0, or the exit code after a mistake.
int AddStandIns(okaycodegen::Module& m) {
    std::vector<SourceFile> files;
    std::unique_ptr<Program> p;
    int rc = Front("kernel32_standins.okay", StandInSource(), Target::LinuxX64, true, files, p);
    if (rc != 0) return rc;
    std::vector<MapEntry> map;
    LowerOptions lower;
    lower.objectFile = true;
    lower.target = Target::LinuxX64;
    okaycodegen::Module s = LowerProgram(*p, map, lower);
    okaycodegen::optimizeModule(s, 1);
    std::set<std::string> own;
    for (const okaycodegen::Function& f : s.funcs) own.insert(f.name);
    for (const okaycodegen::Global& g : s.globals) own.insert(g.name);
    auto rename = [&](std::string& name) {
        if (own.count(name) && name.compare(0, std::strlen(okaycodegen::x64::kStandInPrefix),
                                            okaycodegen::x64::kStandInPrefix) != 0)
            name = "__okay_si." + name;
    };
    const int fileBase = static_cast<int>(m.files.size());
    for (const std::string& f : s.files) m.files.push_back("standins/" + f);
    for (okaycodegen::Function& f : s.funcs) {
        rename(f.name);
        for (okaycodegen::Block& b : f.blocks)
            for (okaycodegen::Inst& in : b.code) {
                if (!in.func.empty()) rename(in.func);
                if (in.pos.file >= 0) in.pos.file += fileBase;
            }
        m.funcs.push_back(std::move(f));
    }
    for (okaycodegen::Global& g : s.globals) {
        rename(g.name);
        if (!g.reloc.empty()) rename(g.reloc);
        for (auto& r : g.relocs) rename(r.second);
        m.globals.push_back(std::move(g));
    }
    return 0;
}

// Compile one module file to executable bytes; 0, or the exit code after reporting a mistake.
int Compile(const Options& o, std::vector<unsigned char>& exe, std::string& moduleName,
            std::vector<std::string>& moduleNames, std::vector<MapEntry>& map, std::vector<std::string>& kernel32) {
    std::string source;
    if (!ReadFile(o.input, source)) {
        std::cerr << "okayscript: can't read " << o.input << "\n";
        return 66;
    }
    std::vector<SourceFile> files;
    std::unique_ptr<Program> p;
    int rc = Front(o.input, source, o.target, o.emitObj, files, p);
    if (rc != 0) return rc;
    moduleNames.clear();
    for (const auto& f : p->files) moduleNames.push_back(f->name);
    moduleName = moduleNames[0];
    if (o.command == "check") return 0;
    LowerOptions lower;
    lower.overflowChecks = !o.release;
    lower.objectFile = o.emitObj;
    lower.target = o.target;
    okaycodegen::Module m = LowerProgram(*p, map, lower);
    // A normal build keeps every call, so a panic's stack trace lists every frame (design note 16.2, 19); --release
    // also inlines small calls and moves loop-invariant code, and an inlined call has no frame of its own (section 25).
    if (o.optimize) okaycodegen::optimizeModule(m, o.release ? 2 : 1);
    if (o.printIr) std::cout << okaycodegen::printModule(m, true);
    std::string error;
    okaycodegen::ExecutableOptions xo;
    xo.debugLine = true;
    if (o.emitObj) {
        okaycodegen::x64::ObjectOptions oo;
        oo.noteGnuStack = true;
        exe = okaycodegen::x64::elfObject(m, error, oo);
    } else if (o.target == Target::LinuxArm64) {
        exe = okaycodegen::arm64::elfExecutable(m, error, xo);
    } else if (o.target == Target::WindowsX64) {
        // System V inside, kernel32 through adapters (windows_pe.hpp); an 8 MiB stack as Linux gives by default.
        okaycodegen::x64::PeOptions po;
        po.systemVInside = true;
        po.imports = Kernel32Imports(*p, po.importArgs);
        po.stackReserve = 8u << 20;
        kernel32 = po.imports;
        if (o.standIns && po.imports.size() > WindowsImports().size()) {
            rc = AddStandIns(m);
            if (rc != 0) return rc;
        }
        exe = o.standIns ? okaycodegen::x64::standInElf(m, error, po) : okaycodegen::x64::peExecutable(m, error, po);
    } else {
        exe = okaycodegen::x64::elfExecutable(m, error, xo);
    }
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

std::string DefaultOutput(const std::string& input, Target target) {
    std::string out = input;
    if (out.size() > 5 && out.compare(out.size() - 5, 5, ".okay") == 0) out.resize(out.size() - 5);
    else if (target != Target::WindowsX64) out += ".out";
    if (target == Target::WindowsX64) out += ".exe";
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
        } else if (a == "--emit" && o.command == "build") {
            if (i + 1 >= argc || (std::strcmp(argv[i + 1], "obj") != 0 && std::strcmp(argv[i + 1], "exe") != 0))
                return Usage("--emit takes exe or obj");
            o.emitObj = std::strcmp(argv[++i], "obj") == 0;
        } else if (a == "--target") {
            if (i + 1 >= argc) return Usage("--target needs a target (" + TargetNames() + ")");
            if (!ParseTarget(argv[++i], o.target))
                return Usage(std::string("unknown target ") + argv[i] + " (the targets are " + TargetNames() + ")");
        } else if (a == "--windows-stand-ins" && o.command == "build") {
            o.standIns = true;
        } else if (!a.empty() && a[0] == '-' && a != "-") {
            return Usage("unknown option " + a);
        } else if (o.input.empty()) {
            o.input = a;
        } else {
            return Usage("one source file at a time (the others are found through `import`)");
        }
    }
    if (o.input.empty()) return Usage("no source file");
    if (o.emitObj && o.target != Target::LinuxX64)
        return Usage("--emit obj writes linux-x64 objects only so far (section 21)");
    if (o.standIns && o.target != Target::WindowsX64) return Usage("--windows-stand-ins goes with --target windows-x64");
    if (o.command == "run" && o.target != Target::LinuxX64)
        return Usage(std::string("`run` runs linux-x64 programs on this machine; build a ") + TargetName(o.target) +
                     " program with `okayscript build --target " + TargetName(o.target) + "` and run it there");
    std::vector<unsigned char> exe;
    std::string moduleName;
    std::vector<std::string> moduleNames;
    std::vector<MapEntry> map;
    std::vector<std::string> kernel32;
    int rc = Compile(o, exe, moduleName, moduleNames, map, kernel32);
    if (rc != 0 || o.command == "check") return rc;
    if (o.command == "build") {
        if (o.output.empty()) o.output = DefaultOutput(o.input, o.target) + (o.emitObj ? ".o" : "");
        if (!WriteExecutable(o.output, exe)) {
            std::cerr << "okayscript: can't write " << o.output << "\n";
            return 73;
        }
        if (!o.mapPath.empty()) {
            std::ofstream mf(o.mapPath);
            mf << "program " << moduleName << "\n";
            for (std::size_t i = 2; i < moduleNames.size(); ++i) mf << "module " << moduleNames[i] << "\n";
            for (const MapEntry& e : map) mf << e.kind << " " << e.name << " " << e.module << "\n";
            if (!o.emitObj) mf << "start _start okaycodegen\n";
            if (o.target == Target::WindowsX64)
                for (const std::string& n : kernel32) mf << "import " << n << " kernel32.dll\n";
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
