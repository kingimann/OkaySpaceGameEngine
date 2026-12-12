// The `okayscript` command with the native compiler (design note 6.6, 10, 20 and 65). The command, not the file, says
// how a file runs:
//   okayscript build <file.okay> [-o <executable>] [--target <t>] [--map <file>] [--ir] [--asm] [--no-opt] [-O] [--release]
//   okayscript run <file.okay> [args...]        compile natively and run
//   okayscript check <file.okay> [--target <t>] [--emit exe|obj]  find mistakes without building
//   okayscript script [limits] [-D NAME=VALUE] <file.okay> [args...]  run on the script VM (the engine's scripting mode)
//   okayscript lsp                      the language server for editors (Lsp.hpp, design note 31)
//   okayscript fmt [--check] <files|folders>  one standard layout (Format.hpp)
//   okayscript profile <file.okay> [args...]  compile, run and sample it; the busiest functions and lines (Profile.hpp)
//   okayscript debug <file.okay> [args...]  build with debug information and no optimization, open it in a debugger
//                                       (gdb on Linux, WinDbg or Visual Studio on Windows; Debug.hpp)
//   okayscript test [files|folders] [--filter text] [--release]  run the @test functions of module files (Test.hpp)
//   okayscript doc <files|folders> [-o <folder>]  internal reference pages from `///` comments (Doc.hpp)
//   okayscript migrate <folder> [--apply]  upgrade a project's OkayScript (okayscript/src/Migrate.cpp, run by the VM
//                                       command line; here its upgraded module files are also checked by this compiler)
// Anything else goes to the VM command line (okayscript/cli/main.cpp) as before, so `okayscript file.okay` is the same
// as `okayscript script file.okay`. A program file (no `module` line: its top-level statements are the program) or a
// module file with `function main()` becomes an executable made by OkayCodegen for the
// target (Target.hpp): a static x86-64 Linux ELF (linux-x64, the default), a static AArch64 Linux ELF (linux-arm64) or
// a Windows x64 console program (windows-x64, a PE .exe importing only kernel32.dll, with its PDB written beside it for
// Microsoft's debuggers: OkayCodegen obj/pdb.hpp); nothing from a C library or the engine is in it. The default target is the machine the compiler runs on: windows-x64 for okayscript.exe on Windows,
// linux-x64 elsewhere (also on arm64 Linux, until the compiler itself is built for it). `--windows-stand-ins` (for the tests, with --target windows-x64) writes the Windows program's code as
// a Linux ELF in which each kernel32 function is a stand-in (OkayCodegen x64/windows_pe.hpp, standInElf), so the
// Windows code path runs here.
// Exit codes, as the VM command line's: 0 done, 2 the source has a mistake, 64 usage, 66 the file can't be read,
// 73 the executable can't be written; `run` ends with the program's own exit code.
// Our own code.
#include "Check.hpp"
#include "Debug.hpp"
#include "Diag.hpp"
#include "Doc.hpp"
#include "Format.hpp"
#include "Frontend.hpp"
#include "Lower.hpp"
#include "Lsp.hpp"
#include "SharedRuntime.hpp"
#include "Profile.hpp"
#include "Project.hpp"
#include "StdFiles.hpp"
#include "Target.hpp"
#include "Test.hpp"
#include "WindowsOs.hpp"
#include "okayscript/Migrate.hpp"
#include "okayscript/CoreBuiltins.hpp"  // detail::JsonEscape (--report json)
#include "okayscript/Parser.hpp"
#include "../../../engine/include/okay/Core/Base64.hpp"  // the base64 digits of a source map's VLQ

#include "arm64/linux_elf.hpp"
#include "ir/ir.hpp"
#include "x64/linux_elf.hpp"
#include "x64/listing.hpp"
#include "x64/windows_pe.hpp"
#include "wasm/module.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <process.h>  // _spawnv
#else
#include <cerrno>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

int okayscript_vm_main(int argc, char** argv);  // okayscript/cli/main.cpp's main, renamed by build.sh

namespace okayscript {
namespace native {
namespace {

struct Options {
    std::string command;
    std::map<std::string, std::string> flags;   // `-D NAME=VALUE` (design note 157)
    std::string input;
    std::string output;
    std::string mapPath;
    bool printIr = false;
    bool printAsm = false;  // --asm: the x86-64 listing (OkayCodegen x64/listing.hpp; linux-x64 only)
    bool optimize = true;
    bool release = false;  // integer overflow wraps instead of panicking (design note 3.2); optimizes like -O
    bool fullOpt = false;  // -O, --optimize: level 2 (inlining, loop code motion) with overflow checks kept (note 115)
    bool panicHook = false;  // --panic-hook: panics call the host's okayscript_panic first (design note 58)
    bool emitObj = false;  // --emit obj: a relocatable object for a C or C++ program (ELF sections 21 and 37, COFF section 33)
    // --emit runtime (design note 78): the one standard library object the --shared-runtime objects of a program
    // share, written for the systems named (`inputs`); emitObj is set too (it is an object like theirs)
    bool emitRuntime = false;
    bool sharedRuntime = false;  // --shared-runtime: an object without its own copy of the standard library
    std::vector<std::string> inputs;  // --emit runtime: every system file
    Target target = HostTarget();
    bool standIns = false;  // --windows-stand-ins
    bool noThreads = false;  // --no-threads: a wasm32 module with plain memory and no threads (WasmOptions::threads)
    bool noJspi = false;  // --no-jspi: a wasm32 module that waits without JSPI (WasmOptions::unwind)
    // wasm32, W13 (docs/design/okayscript_web.md): --site <folder> writes app.wasm, app.js and (when the folder has none)
    // index.html there; --package then makes the folder ready to publish (src/package.okay); --deps <file> lists the
    // program's own source files, one a line (what `okayscript serve --app` watches)
    std::string site;
    bool package = false;
    std::string depsPath;
    bool sourceMap = false;  // --source-map: <output>.map (Source Map revision 3) from the module's line table
    bool freestanding = false;  // --freestanding (design note 123): no operating system layer
    std::string entry;          // --entry NAME: the function a --freestanding executable starts at
    bool visibilityList = false;  // check --visibility-list: the migration tool's list (design note 75)
    std::vector<std::string> runArgs;
    std::string pdbPath;   // windows-x64 programs: where their PDB goes (obj/pdb.hpp); empty for none
    std::string debugger;  // debug --debugger <path>
    bool noLaunch = false;  // debug --no-launch
    bool mi = false;        // debug --mi
    // `okayscript test` (Test.hpp): the file's text with the runner's `main` added, compiled instead of the file on disk
    bool haveSource = false;
    std::string sourceText;
};

int Usage(const std::string& why) {
    if (!why.empty()) std::cerr << "okayscript: " << why << "\n";
    std::cerr << "usage: okayscript build <file.okay> [-o <executable>] [--target <t>] [--map <file>] [--ir] [--asm]"
                 " [--no-opt] [-O] [--release]\n"
                 "                        [--emit exe|obj|runtime] [--shared-runtime] [--panic-hook]\n"
                 "                        [--freestanding [--entry <function>]] [--deps <file>]\n"
                 "                        [--no-threads] [--no-jspi] [--source-map] [--site <folder> [--package]] (wasm32)\n"
                 "       okayscript check <file.okay> [--target <t>] [--emit exe|obj] [--freestanding [--entry <function>]]\n"
                 "                        build, check and run also take --warnings-as-errors, --no-warnings, --report json and\n"
                 "                        -D NAME=VALUE (sets the program's top-level `const NAME`)\n"
                 "       okayscript run <file.okay> [args...]\n"
                 "       okayscript script [limits] [-D NAME=VALUE] <file.okay> [args...]   (the script VM; `okayscript <file.okay>` is the same)\n"
                 "       okayscript lsp\n"
                 "       okayscript fmt [--check] <file.okay | folder>...\n"
                 "       okayscript profile <file.okay> [args...]\n"
                 "       okayscript debug [--no-launch] [--mi] [--debugger <path>] [-o <exe>] <file.okay> [args...]\n"
                 "       okayscript test [file.okay | folder]... [--filter text] [--release]\n"
                 "       okayscript doc <file.okay | folder>... [-o <folder>]\n"
                 "       okayscript migrate <project folder> [--apply]   (okayscript migrate --help)\n"
                 "targets: " << TargetNames() << " (default " << TargetName(HostTarget()) << ")\n";
    return 64;
}

// `okayscript`, `okayscript --help`: what each command does (design note 65).
int Help(bool asked) {
    std::ostream& o = asked ? std::cout : std::cerr;
    o << "usage: okayscript <command> <file.okay> ...\n"
         "  build  <file.okay>   compile to a native executable ([-o <exe>] [--target <t>] [-O] [--release] [--ir] [--asm]\n"
         "                       [--map <file>] [--no-opt] [--emit exe|obj|runtime] [--shared-runtime] [--panic-hook];\n"
         "                       --target wasm32: [--site <folder> [--package]] [--source-map] [--no-threads] [--no-jspi])\n"
         "  run    <file.okay>   compile natively and run it ([args...])\n"
         "  check  <file.okay>   find mistakes without building ([--target <t>] [--emit exe|obj] [--visibility-list])\n"
         "  script <file.okay>   run it on the script VM, the engine's scripting mode ([limits] before the file, [args...])\n"
         "  lsp                  the language server for editors\n"
         "  repl                 an interactive prompt on the script VM: each line runs as it is typed (:help)\n"
         "  fmt    <files|folder> format OkayScript files in place, one standard layout ([--check] changes nothing)\n"
         "  profile <file.okay>  compile, run and sample it: the busiest functions and lines (Linux x86-64; [args...])\n"
         "  debug  <file.okay>   build with debug information, no optimization, and open it in a debugger: gdb on Linux,\n"
         "                       WinDbg or Visual Studio on Windows ([--no-launch] [--mi] [--debugger <path>] [args...])\n"
         "  test   [files|folder] run the @test functions of module files that import okay.test ([--filter text] [--release])\n"
         "  doc    <files|folder> internal reference pages (Markdown) from `///` comments on public declarations ([-o <folder>])\n"
         "  migrate <folder>     upgrade a project's OkayScript to today's syntax (a report; --apply writes, after a backup)\n"
         "  serve  <folder>      the development server: the folder on http://127.0.0.1:8000, pages reload on a change\n"
         "                       ([--port N] [--api <server.okay>]: a back end rebuilt and restarted on a change, /api to it;\n"
         "                       [--app <client.okay>]: a front end built for wasm32 into the folder, again on a change)\n"
      << ProjectHelp() <<
         "build, check, run, profile and debug print every mistake they find and the warnings (codes OS3xxx):\n"
         "  --warnings-as-errors makes a warning stop the build (exit code 2), --no-warnings prints none,\n"
         "  --report json prints each as one line of JSON (file, line, column, severity, code, message, note).\n"
         "A program file needs no `main` and no `module`: its top-level statements run in written order.\n"
         "`okayscript <file.okay>` with no command is the same as `okayscript script <file.okay>`.\n"
         "targets: "
      << TargetNames() << " (default " << TargetName(HostTarget()) << ")\n";
    return asked ? 0 : 64;
}

// "file:line:col: error CODE: message", then the source line and a caret under the column; a note (design note 117:
// "did you mean `count`?") is one more line after those. `word` is "error" or "warning".
// Step 13 (2026-12-12): `--report json` prints each mistake and warning as one line of JSON on standard error instead,
// for editors and tools: {"file":..,"line":..,"column":..,"severity":"error"|"warning","code":..,"message":..} and,
// when there is one, "note" (the "did you mean" line) and "replace"/"with" (the quick fix: the word on that line and
// what replaces it).
bool gJsonReport = false;
std::string JsonText(const std::string& s) {  // one JSON string: the VM's escaper (CoreBuiltins.hpp), shared with lsp
    std::string out;
    okayscript::detail::JsonEscape(s, out);
    return out;
}
void Report(const std::string& path, const std::string& source, const CompileError& e, const char* word = "error") {
    if (gJsonReport) {
        std::cerr << "{\"file\":" << JsonText(path) << ",\"line\":" << e.line << ",\"column\":" << e.col
                  << ",\"severity\":\"" << word << "\",\"code\":" << JsonText(e.code) << ",\"message\":" << JsonText(e.what());
        if (!e.note.empty()) std::cerr << ",\"note\":" << JsonText(e.note);
        if (!e.fix.empty()) std::cerr << ",\"replace\":" << JsonText(e.fixOf) << ",\"with\":" << JsonText(e.fix);
        std::cerr << "}\n";
        return;
    }
    std::cerr << path << ":" << e.line << ":" << e.col << ": " << word << " " << e.code << ": " << e.what() << "\n";
    std::istringstream lines(source);
    std::string text;
    for (int i = 1; std::getline(lines, text); ++i) {
        if (i != e.line) continue;
        std::cerr << "    " << text << "\n    ";
        for (int c = 1; c < e.col && c <= static_cast<int>(text.size()); ++c) std::cerr << (text[c - 1] == '\t' ? '\t' : ' ');
        std::cerr << "^\n";
        break;
    }
    if (!e.note.empty()) std::cerr << "    " << e.note << "\n";
}

// Design note 117: how warnings are treated in this run (the command line's --warnings-as-errors and --no-warnings).
bool gWarningsAsErrors = false;
bool gNoWarnings = false;

// Every mistake of a checked program (FrontendResult::errors), then the warnings. Returns the exit code: 2 when there
// was a mistake, or a warning with --warnings-as-errors; else 0.
int ReportAll(const FrontendResult& r, bool warnings = true) {
    auto print = [&](const Diagnostic& d, const char* word) {
        if (d.file < 0 || static_cast<std::size_t>(d.file) >= r.files.size()) return;
        const SourceFile& sf = r.files[static_cast<std::size_t>(d.file)];
        CompileError e(d.code, d.line, d.col, d.message);
        e.note = d.note;
        e.fix = d.fix;
        e.fixOf = d.fixOf;
        Report(sf.path, sf.source, e, word);
    };
    for (const Diagnostic& d : r.errors) print(d, "error");
    if (r.moreErrors > 0 && gJsonReport)
        std::cerr << "{\"more\":" << r.moreErrors << "}\n";
    else if (r.moreErrors > 0)
        std::cerr << "... and " << r.moreErrors << " more " << (r.moreErrors == 1 ? "error" : "errors") << " (the first "
                  << r.errors.size() << " are shown)\n";
    if (warnings && !gNoWarnings) {
        for (const Diagnostic& d : r.warnings) print(d, "warning");
        if (gWarningsAsErrors && r.status == 0 && !r.warnings.empty()) {
            if (gJsonReport) return 2;
            std::cerr << "okayscript: " << r.warnings.size() << (r.warnings.size() == 1 ? " warning" : " warnings")
                      << ", and --warnings-as-errors makes a warning stop the build\n";
            return 2;
        }
    }
    return r.status != 0 ? 2 : 0;
}

// Read, parse and check one program through the one front end (Frontend.hpp): 0, or the exit code after reporting
// the mistake. `r` keeps the sources the Program points into.
int CheckOrReport(const std::string& input, const std::string& source, Target target, bool objectMode, FrontendResult& r,
                  bool release = false, bool panicHook = false, bool warnings = true,
                  const FreestandingBuild& free = FreestandingBuild()) {
    r = CheckSource(input, source, target, objectMode, ReadFileFromDisk, release, panicHook, free);
    if (r.status == 70) {
        std::cerr << "okayscript: " << r.message << "\n";
        return 70;
    }
    return ReportAll(r, warnings);
}

// The DLL functions a windows-x64 program imports: the compiler's operating system layer's (WindowsOs.hpp), then the
// program's `extern "C"` functions (okay.os.layer's Windows file, design note 28; okay.net.layer's, whose Winsock
// functions come from ws2_32.dll: WindowsImportDll), each once; with the argument
// counts of those that take more than 6 (their adapters copy the rest from the stack).
std::vector<std::string> Kernel32Imports(const Program& p, std::map<std::string, int>& args) {
    std::vector<std::string> names = WindowsImports(p.usesThreads);
    for (const FuncInfo& fi : p.funcs) {
        if (!fi.kernel32) continue;  // a windows-x64 object's own `extern "C"` functions come from the C++ program
        bool have = false;
        for (const std::string& n : names) have = have || n == fi.symbol;
        if (!have) names.push_back(fi.symbol);
        if (fi.decl->params.size() > 6) args[fi.symbol] = static_cast<int>(fi.decl->params.size());
    }
    return names;
}

// wasm32 (docs/design/okayscript_wasm.md, "JavaScript interop"): the program's `export "C"` functions are the module's
// exports and its `extern "C"` functions JavaScript functions it imports, each with the JavaScript-facing kind of every
// parameter and of the result (WasmOptions::Boundary). The checker allowed only one-value types there (OS2264).
using WasmBoundary = okaycodegen::wasm::WasmOptions::Boundary;
char WasmKind(const Type* t) {
    switch (t->kind) {
    case Type::Kind::Void: return 'v';
    case Type::Kind::Float: return t->size == 4 ? 'f' : 'd';
    case Type::Kind::Str: return 's';  // a string_view: its address and length, a JavaScript string to the page
    case Type::Kind::Struct: return 'S';  // a struct in C's layout: its address, a JavaScript object to the page
    case Type::Kind::Slice: {  // a slice of numbers: its address and length, a typed array to the page; the letter says
        // the element (b/B 8-bit signed/unsigned, h/H 16, w/W 32, l/L 64, F float, D double; a char is a byte)
        const Type* e = t->elem;
        if (e->kind == Type::Kind::Float) return e->size == 4 ? 'F' : 'D';
        const bool sig = e->kind == Type::Kind::Int && e->isSigned;
        switch (e->size) {
        case 1: return sig ? 'b' : 'B';
        case 2: return sig ? 'h' : 'H';
        case 4: return sig ? 'w' : 'W';
        default: return sig ? 'l' : 'L';
        }
    }
    case Type::Kind::Int: case Type::Kind::Enum:
        if (t->size == 8) return 'I';
        return t->isSigned ? 'i' : 'u';
    default: return 'u';  // bool, char, ptr<T>, a C function's address
    }
}
// A struct that crosses to JavaScript ('S'): named "s<id>" in WasmOptions::structs, where its C layout is written once.
std::string WasmStructName(const Type* t) { return "s" + std::to_string(t->structId); }
std::vector<WasmBoundary> WasmBoundaries(const Program& p, bool imports) {
    std::vector<WasmBoundary> out;
    for (const FuncInfo& fi : p.funcs) {
        if (!fi.cAbi || fi.kernel32 || fi.isExtern != imports) continue;
        if (fi.symbol == "okay_wasm_memory_copy") continue;  // written by OkayCodegen as memory.copy, not imported
        if (!imports && !OwnModule(p, fi)) continue;
        WasmBoundary b;
        b.symbol = fi.symbol;
        b.name = fi.symbol;
        b.result = WasmKind(fi.result);
        if (b.result == 'S') b.structNames.push_back(WasmStructName(fi.result));
        for (const Type* t : fi.params) {
            b.params.push_back(WasmKind(t));
            if (b.params.back() == 'S') b.structNames.push_back(WasmStructName(t));
        }
        out.push_back(b);
    }
    return out;
}
// WasmOptions::structs for the structs that `bs` name and the structs inside them.
std::string WasmStructLayouts(const Program& p, const std::vector<WasmBoundary>& bs) {
    std::vector<int> todo;
    for (const WasmBoundary& b : bs)
        for (const std::string& n : b.structNames) todo.push_back(std::stoi(n.substr(1)));
    std::set<int> done;
    std::string out;
    while (!todo.empty()) {
        const int id = todo.back();
        todo.pop_back();
        if (!done.insert(id).second) continue;
        const StructInfo& si = p.structs[static_cast<std::size_t>(id)];
        out += "struct s" + std::to_string(id) + " " + std::to_string(si.type->size);
        for (const FieldInfo& f : si.fields) {
            const Type* t = f.type;
            long long count = 0;
            while (t->kind == Type::Kind::Array) {
                count = (count ? count : 1) * t->count;
                t = t->elem;
            }
            std::string kind;
            if (t->kind == Type::Kind::Struct) {
                kind = "S" + WasmStructName(t);
                todo.push_back(t->structId);
            } else if (t->kind == Type::Kind::Bool) {
                kind = "z";
            } else if (t->kind == Type::Kind::Ptr || t->kind == Type::Kind::CFunc) {
                kind = "p";
            } else if (t->kind == Type::Kind::Float) {
                kind = t->size == 4 ? "F" : "D";
            } else {
                const bool sig = t->isSigned;
                kind = t->size == 1 ? (sig ? "b" : "B") : t->size == 2 ? (sig ? "h" : "H") : t->size == 4 ? (sig ? "w" : "W")
                                                                                                         : (sig ? "l" : "L");
            }
            out += " " + f.name + ":" + kind + ":" + std::to_string(f.offset) + ":" + std::to_string(count);
        }
        out += "\n";
    }
    return out;
}
std::vector<WasmBoundary> WasmExports(const Program& p) { return WasmBoundaries(p, false); }
std::vector<WasmBoundary> WasmImports(const Program& p) { return WasmBoundaries(p, true); }

// --windows-stand-ins for a program that imports more than the compiler's own layer without threads does: the stand-ins of those
// kernel32 functions are OkayScript (okayscript/native/src/kernel32_standins.okay, built into the compiler), compiled
// here for linux-x64 as an object (its `export "C"` functions are `__okay_standin_<Name>`, which OkayCodegen's stand-in
// ELF calls, windows_pe.hpp) and added to the module. Its other names get the prefix `__okay_si.`, so its own copy of
// the standard library (with Linux system calls) does not meet the program's (with Windows calls). Test code only: the
// real .exe never has it. 0, or the exit code after a mistake.
int AddStandIns(okaycodegen::Module& m) {
    FrontendResult r;
    int rc = CheckOrReport("kernel32_standins.okay", StandInSource(), Target::LinuxX64, true, r, false, false, false);
    if (rc != 0) return rc;
    std::unique_ptr<Program> p = std::move(r.program);
    // The program's threads (okay.async's workers and blocking pool, design note 73.7) call the stand-ins at the same
    // time, and the stand-ins have a heap of their own (their okay.mem): it takes its lock from the start, and tells
    // the threads apart by gettid (LowerOptions::standIns).
    p->usesThreads = true;
    std::vector<MapEntry> map;
    LowerOptions lower;
    lower.objectFile = true;
    lower.standIns = true;
    lower.target = Target::LinuxX64;
    okaycodegen::Module s = LowerProgram(*p, map, lower);
    for (okaycodegen::Global& g : s.globals) {
        const std::string want = "heapShared";
        if (g.name.size() >= want.size() && g.name.compare(g.name.size() - want.size(), want.size(), want) == 0 &&
            g.size >= 1) {
            g.bytes.resize(static_cast<std::size_t>(g.size), 0);
            g.bytes[0] = 1;  // okay.mem.ShareHeap() done already
        }
    }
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

// The shared runtime and its objects (design note 78): an adapter only for the kernel32 functions this object's code
// calls (the runtime's own adapters are private to it).
void KeepCalledImports(const okaycodegen::Module& m, std::vector<std::string>& imports) {
    std::set<std::string> called;
    for (const okaycodegen::Function& f : m.funcs)
        for (const okaycodegen::Block& b : f.blocks)
            for (const okaycodegen::Inst& in : b.code)
                if (!in.func.empty()) called.insert(in.func);
    std::vector<std::string> kept;
    for (const std::string& n : imports)
        if (called.count(okaycodegen::x64::kWin64AdapterPrefix + n) || called.count(n)) kept.push_back(n);
    imports = kept;
}

// The AAPCS64 export stubs of functions this object still has the body of (the runtime has no system's).
std::vector<okaycodegen::arm64::CEdge> PresentEdges(const okaycodegen::Module& m, std::vector<okaycodegen::arm64::CEdge> edges) {
    std::set<std::string> have;
    for (const okaycodegen::Function& f : m.funcs) have.insert(f.name);
    edges.erase(std::remove_if(edges.begin(), edges.end(),
                               [&](const okaycodegen::arm64::CEdge& e) {
                                   return e.kind == okaycodegen::arm64::CEdge::Export && !have.count(e.other);
                               }),
                edges.end());
    return edges;
}

// Compile one module file to executable bytes; 0, or the exit code after reporting a mistake.
// One number of a source map's mappings: base64 VLQ (Source Map revision 3, "mappings"): the sign in the lowest bit,
// then five bits a digit, lowest first, 32 set on every digit but the last.
void Vlq(std::string& out, long long v) {
    const char* digits = okay::base64::Chars(okay::base64::Alphabet::Standard);
    unsigned long long u = v < 0 ? ((static_cast<unsigned long long>(-v)) << 1) | 1 : static_cast<unsigned long long>(v) << 1;
    do {
        unsigned d = static_cast<unsigned>(u & 31);
        u >>= 5;
        if (u != 0) d |= 32;
        out += digits[d];
    } while (u != 0);
}

// --source-map (W13, docs/design/okayscript_web.md): `<output>.map`, a source map of revision 3 for the module: one
// generated line whose columns are byte offsets in the module (how browsers read a WebAssembly module's map), each
// segment the offset, the source, its line and its column (0-based), from the back end's line table; the sources'
// text inside it (sourcesContent), so the map works without the .okay files being served. The module gets a
// "sourceMappingURL" custom section naming the map beside it.
int WriteSourceMap(const std::string& output, const std::vector<std::string>& paths, const std::vector<SourceFile>& files,
                   const std::vector<okaycodegen::Image::LineRow>& rows, std::vector<unsigned char>& module) {
    std::vector<int> used(paths.size(), -1);  // the file index -> its index in "sources"
    std::vector<int> order;
    for (const auto& r : rows)
        if (r.file >= 0 && static_cast<std::size_t>(r.file) < paths.size() && used[static_cast<std::size_t>(r.file)] < 0) {
            used[static_cast<std::size_t>(r.file)] = static_cast<int>(order.size());
            order.push_back(r.file);
        }
    std::string mappings;
    long long lastOffset = 0, lastSource = 0, lastLine = 0, lastCol = 0;
    bool first = true;
    for (const auto& r : rows) {
        if (r.file < 0 || static_cast<std::size_t>(r.file) >= paths.size()) continue;
        if (!first) mappings += ',';
        first = false;
        const long long source = used[static_cast<std::size_t>(r.file)], line = r.line - 1, col = r.col > 0 ? r.col - 1 : 0;
        Vlq(mappings, static_cast<long long>(r.addr) - lastOffset);
        Vlq(mappings, source - lastSource);
        Vlq(mappings, line - lastLine);
        Vlq(mappings, col - lastCol);
        lastOffset = static_cast<long long>(r.addr);
        lastSource = source;
        lastLine = line;
        lastCol = col;
    }
    std::string name = output;
    const std::size_t slash = name.find_last_of("/\\");
    if (slash != std::string::npos) name = name.substr(slash + 1);
    std::string json = "{\"version\":3,\"file\":" + JsonText(name) + ",\"sources\":[";
    std::string contents;
    for (std::size_t i = 0; i < order.size(); ++i) {
        const std::string& path = paths[static_cast<std::size_t>(order[i])];
        json += (i ? "," : "") + JsonText(path);
        std::string text;
        bool found = false;
        for (const SourceFile& f : files)
            if (f.path == path) {
                text = f.source;
                found = true;
            }
        contents += (i ? "," : "") + (found ? JsonText(text) : std::string("null"));
    }
    json += "],\"sourcesContent\":[" + contents + "],\"names\":[],\"mappings\":\"" + mappings + "\"}\n";
    std::ofstream mf(output + ".map", std::ios::binary);
    mf << json;
    mf.close();
    if (!mf) {
        std::cerr << "okayscript: can't write " << output << ".map\n";
        return 73;
    }
    // the custom section (WebAssembly Core Specification 5.5.3): its name, then the map's URL, a name too
    auto uleb = [](std::vector<unsigned char>& b, std::size_t v) {
        do {
            unsigned char c = static_cast<unsigned char>(v & 0x7f);
            v >>= 7;
            if (v) c |= 0x80;
            b.push_back(c);
        } while (v);
    };
    const std::string section = "sourceMappingURL", url = name + ".map";
    std::vector<unsigned char> body;
    uleb(body, section.size());
    body.insert(body.end(), section.begin(), section.end());
    uleb(body, url.size());
    body.insert(body.end(), url.begin(), url.end());
    module.push_back(0);
    uleb(module, body.size());
    module.insert(module.end(), body.begin(), body.end());
    return 0;
}

int Compile(const Options& o, std::vector<unsigned char>& exe, std::string& moduleName,
            std::vector<std::string>& moduleNames, std::vector<MapEntry>& map, std::vector<std::string>& kernel32,
            std::vector<unsigned char>& pdb) {
    std::string entrySymbol;  // --freestanding: the function the start code calls (design note 123)
    std::string source;
    FrontendResult r;
    if (o.emitRuntime) {
        r = CheckRuntimeSources(o.inputs, o.target, ReadFileFromDisk, o.release, o.panicHook);
        if (r.status == 66 || r.status == 70) {
            std::cerr << "okayscript: " << r.message << "\n";
            return r.status;
        }
        if (int rc = ReportAll(r)) return rc;
    } else {
        if (o.haveSource) {
            source = o.sourceText;
        } else if (!ReadFileFromDisk(o.input, source)) {
            std::cerr << "okayscript: can't read " << o.input << "\n";
            return 66;
        }
        okaycodegen::PhaseClock t("check");
        FreestandingBuild free;  // design note 123
        free.on = o.freestanding;
        free.executable = !o.emitObj;
        free.entry = o.entry;
        int rc = CheckOrReport(o.input, source, o.target, o.emitObj, r, o.release, o.panicHook, true, free);
        if (rc != 0) return rc;
    }
    if (!o.depsPath.empty()) {
        // the program's own source files (the standard library's, which are inside the compiler, left out)
        std::ofstream df(o.depsPath, std::ios::binary);
        for (const SourceFile& f : r.files) {
            bool library = false;
            if (f.path.compare(0, 5, "okay/") == 0)
                for (const StdFile& sf : StdFiles())
                    if (f.path.compare(5, std::string::npos, sf.name) == 0) library = true;
            if (!library) df << f.path << "\n";
        }
        df.close();
        if (!df) {
            std::cerr << "okayscript: can't write " << o.depsPath << "\n";
            return 73;
        }
    }
    std::unique_ptr<Program> p = std::move(r.program);
    moduleNames.clear();
    for (const auto& f : p->files) moduleNames.push_back(f->name);
    moduleName = moduleNames[0];
    if (o.command == "check" && !o.freestanding) return 0;  // --freestanding: lowered to find what uses the OS (note 123)
    LowerOptions lower;
    lower.overflowChecks = !o.release;
    lower.objectFile = o.emitObj || o.freestanding;  // design note 123: no main, start code or trace table of ours
    lower.target = o.target;
    okaycodegen::Module m;
    {
        okaycodegen::PhaseClock t("lower");
        m = LowerProgram(*p, map, lower);
    }
    std::set<std::string> systems;  // --emit runtime: the modules of the files named (each has its own object)
    for (std::size_t i = 0; o.emitRuntime && i < r.files.size() && i < p->files.size(); ++i)
        for (const std::string& in : o.inputs)
            if (r.files[i].path == in) systems.insert(p->files[i]->name);
    if (o.emitRuntime) PruneRuntime(*p, m, systems);
    else if (o.freestanding) {
        // design note 123: only what the entry (and the `export "C"` functions) reach, and none of it may use the OS
        const std::string entry = p->entryFn >= 0 ? p->funcs[static_cast<std::size_t>(p->entryFn)].symbol : "";
        PruneFreestanding(m, entry);
        std::vector<Diagnostic> found = FreestandingOsUses(*p, m, o.target);
        if (!found.empty()) {  // each place once, in file order (the sources are still in r.files)
            r.errors = std::move(found);
            r.status = 2;
            return ReportAll(r, false);
        }
        entrySymbol = entry;
        if (o.command == "check") return 0;
    } else if (!o.emitObj) {
        std::set<std::string> roots;  // wasm32: the program's `export "C"` functions are the module's exports
        if (o.target == Target::Wasm32)
            for (const WasmBoundary& b : WasmExports(*p)) {
                roots.insert(b.symbol);
                // a string_view from JavaScript is copied into the heap by the loader (the module exports these)
                // (and a typed array, and a struct argument or result)
                if (b.params.find_first_of("sbBhHwWlLFDS") != std::string::npos || b.result == 'S')
                    roots.insert({"okay.mem.Alloc", "okay.mem.Free"});
            }
        PruneExecutable(m, roots);
    }
    // A normal build keeps every call, so a panic's stack trace lists every frame (design note 16.2, 19); -O and
    // --release also inline small calls and move loop-invariant code, and an inlined call has no frame of its own
    // (section 25). -O keeps the overflow checks; --release also turns them off (design note 115).
    {
        okaycodegen::PhaseClock t("optimize");
        if (o.optimize) okaycodegen::optimizeModule(m, o.release || o.fullOpt ? 2 : 1);
        else
            for (okaycodegen::Function& f : m.funcs) f.debugKeepVars = true;  // a debugger can read every variable to the end
    }
    okaycodegen::PhaseClock writeClock("machine code and file");
    // The shared runtime (design note 78): after optimizing, so what was inlined stays inlined.
    const std::string mark = SharedRuntimeMark(o.target, o.release, o.panicHook);
    if (o.emitRuntime) FinishRuntime(*p, m, systems, mark);
    else if (o.sharedRuntime) PartitionSystemObject(*p, m, mark);
    if (o.printIr) std::cout << okaycodegen::printModule(m, true);
    if (o.printAsm && o.target == Target::LinuxX64) std::cout << okaycodegen::x64::listing(m);
    std::string error;
    okaycodegen::ExecutableOptions xo;
    xo.debugLine = true;
    xo.unwindTables = true;  // .eh_frame and .eh_frame_hdr in Linux programs, for debuggers and profilers (section 44)
    if (o.emitObj && o.target == Target::WindowsX64) {
        // A COFF object for a C or C++ program on Windows (section 33): System V inside, kernel32 through adapters and
        // __imp_ pointers, a Microsoft x64 entry per `export "C"`, unwind tables. With --windows-stand-ins the same code as
        // a Linux ELF object whose kernel32 functions are stand-ins, for the tests here.
        okaycodegen::x64::WindowsObjectOptions wo;
        wo.imports = Kernel32Imports(*p, wo.importArgs);
        if (o.emitRuntime || o.sharedRuntime) KeepCalledImports(m, wo.imports);
        wo.exports = WindowsCExports(*p);
        if (o.emitRuntime) wo.exports.clear();  // the systems' C functions are in their own objects
        kernel32 = wo.imports;
        exe = o.standIns ? okaycodegen::x64::standInObject(m, error, wo) : okaycodegen::x64::coffObject(m, error, wo);
    } else if (o.emitObj) {
        // An ELF object for a C or C++ program on Linux (sections 21 and 37): a non-executable stack and .eh_frame, so a
        // C++ exception or a debugger walks through OkayScript frames; on linux-arm64 the AAPCS64 edge stubs too.
        okaycodegen::ObjectOptions oo;
        oo.noteGnuStack = true;
        oo.unwindTables = true;
        if (o.target == Target::LinuxArm64) exe = okaycodegen::arm64::elfObject(m, error, oo, PresentEdges(m, Arm64CEdges(*p, m)));
        else exe = okaycodegen::x64::elfObject(m, error, oo);
    } else if (o.target == Target::LinuxArm64) {
        xo.entry = entrySymbol;  // --freestanding: the start code calls the entry, with no system call (design note 123)
        exe = okaycodegen::arm64::elfExecutable(m, error, xo);
    } else if (o.target == Target::WindowsX64) {
        // System V inside, kernel32 through adapters (windows_pe.hpp); an 8 MiB stack as Linux gives by default.
        okaycodegen::x64::PeOptions po;
        po.systemVInside = true;
        po.imports = Kernel32Imports(*p, po.importArgs);
        for (const std::string& n : po.imports)
            if (std::string(WindowsImportDll(n)) != "kernel32.dll") po.importDlls[n] = WindowsImportDll(n);
        po.stackReserve = 8u << 20;
        kernel32 = po.imports;
        // (also every program with threads, since 2026-12-05: the OkayScript stand-ins of SleepConditionVariableSRW with
        // a timeout and of QueryPerformanceCounter, which the machine-code ones of windows_pe.cpp do not have)
        if (o.standIns && po.imports.size() > WindowsImports(false).size()) {
            int rc = AddStandIns(m);
            if (rc != 0) return rc;
        }
        // the PDB for Microsoft's debuggers (obj/pdb.hpp), named in the .exe's debug directory; source paths made absolute
        po.pdbPath = o.pdbPath;
        if (!o.pdbPath.empty()) po.pdbSourceDir = AbsolutePath(".");
        if (!po.pdbSourceDir.empty() && po.pdbSourceDir.size() > 1 &&
            (po.pdbSourceDir.back() == '.' && (po.pdbSourceDir[po.pdbSourceDir.size() - 2] == '/' ||
                                               po.pdbSourceDir[po.pdbSourceDir.size() - 2] == '\\')))
            po.pdbSourceDir.resize(po.pdbSourceDir.size() - 2);
        exe = o.standIns ? okaycodegen::x64::standInElf(m, error, po) : okaycodegen::x64::peExecutable(m, error, po, pdb);
    } else if (o.target == Target::Wasm32) {
        // a WebAssembly module for a browser (docs/design/okayscript_wasm.md); the loader is written beside it
        okaycodegen::wasm::WasmOptions wo;
        wo.exports = WasmExports(*p);
        wo.imports = WasmImports(*p);
        std::vector<WasmBoundary> all = wo.exports;
        all.insert(all.end(), wo.imports.begin(), wo.imports.end());
        wo.structs = WasmStructLayouts(*p, all);
        wo.threads = !o.noThreads;
        wo.unwind = o.noJspi;
        std::vector<okaycodegen::Image::LineRow> rows;
        if (o.sourceMap) wo.lines = &rows;
        exe = okaycodegen::wasm::wasmModule(m, error, wo);
        if (o.sourceMap && !exe.empty())
            if (int rc = WriteSourceMap(o.output, m.files, r.files, rows, exe)) return rc;
    } else {
        xo.entry = entrySymbol;
        // A hosted program (Program::hosted, design note 60): dynamically linked with the C library. glibc 2.34 and
        // later have dlopen in libc.so.6; older ones in libdl.so.2, which the newer ones keep as an empty library.
        if (p->hosted) xo.needed = {"libc.so.6", "libdl.so.2"};
        exe = okaycodegen::x64::elfExecutable(m, error, xo);
    }
    if (exe.empty()) {
        std::cerr << "okayscript: OkayCodegen could not write the executable: " << error << "\n";
        return 70;
    }
    return 0;
}

bool WriteExecutable(const std::string& path, const std::vector<unsigned char>& bytes) {
#ifndef _WIN32
    // Only an old regular file (or a link) is removed and made executable. A device such as -o /dev/null is written
    // through as it is: removing it replaced the machine's /dev/null with a plain file (the tests build with -o /dev/null).
    struct stat st;
    const bool special = lstat(path.c_str(), &st) == 0 && !S_ISREG(st.st_mode) && !S_ISLNK(st.st_mode);
    if (!special) std::remove(path.c_str());
#else
    std::remove(path.c_str());
#endif
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (!out) return false;
#ifdef _WIN32
    return true;  // a .exe runs because of its name
#else
    return special || chmod(path.c_str(), 0755) == 0;
#endif
}

std::string DefaultOutput(const std::string& input, Target target) {
    std::string out = input;
    if (out.size() > 5 && out.compare(out.size() - 5, 5, ".okay") == 0) out.resize(out.size() - 5);
    else if (target != Target::WindowsX64 && target != Target::Wasm32) out += ".out";
    if (target == Target::WindowsX64) out += ".exe";
    if (target == Target::Wasm32) out += ".wasm";
    return out;
}

#ifdef _WIN32
// Windows: a temporary .exe in %TEMP% (or the current folder), started with _spawnv, which waits for it.
int RunExecutable(const std::vector<unsigned char>& exe, std::vector<std::string>& runArgs) {
    std::string dir = ".";
    if (const char* temp = std::getenv("TEMP"))
        if (*temp) dir = temp;
    std::string path;
    for (int k = 0; k < 1000 && path.empty(); ++k) {
        std::string candidate = dir + "\\okayscript-run-" + std::to_string(_getpid()) + "-" + std::to_string(k) + ".exe";
        std::ifstream exists(candidate, std::ios::binary);
        if (!exists) path = candidate;
    }
    if (path.empty() || !WriteExecutable(path, exe)) {
        std::cerr << "okayscript: can't write a temporary executable\n";
        return 73;
    }
    // _spawnv joins the arguments into one command line; each is quoted so spaces survive (QuoteWindowsArgument).
    std::vector<std::string> quoted;
    quoted.push_back(QuoteWindowsArgument(path));
    for (const std::string& a : runArgs) quoted.push_back(QuoteWindowsArgument(a));
    std::vector<const char*> args;
    for (const std::string& q : quoted) args.push_back(q.c_str());
    args.push_back(nullptr);
    std::cout.flush();
    intptr_t rc = _spawnv(_P_WAIT, path.c_str(), args.data());
    std::remove(path.c_str());
    if (rc == -1) {
        std::cerr << "okayscript: can't start the program\n";
        return 70;
    }
    return static_cast<int>(rc);
}
#else
volatile pid_t g_runChild = 0;  // the program RunExecutable runs, while it runs
extern "C" void ForwardSignal(int sig) {
    if (g_runChild > 0) kill(g_runChild, sig);
}

int RunExecutable(const std::vector<unsigned char>& exe, std::vector<std::string>& runArgs) {
    char path[] = "/tmp/okayscript-run-XXXXXX";
    int fd = mkstemp(path);
    if (fd < 0 || close(fd) != 0 || !WriteExecutable(path, exe)) {
        std::cerr << "okayscript: can't write a temporary executable\n";
        return 73;
    }
    std::vector<char*> args;
    args.push_back(path);
    for (std::string& a : runArgs) args.push_back(&a[0]);
    args.push_back(nullptr);
    std::cout.flush();
    pid_t pid = fork();
    if (pid == 0) {
        execv(path, args.data());
        _exit(127);
    }
    // Ctrl+C or a SIGTERM while the program runs: passed on to it, and this process waits for it to end, so the
    // temporary file is still removed (`okayscript serve` is stopped this way)
    g_runChild = pid;
    struct sigaction forward {}, oldInt {}, oldTerm {};
    forward.sa_handler = ForwardSignal;
    sigemptyset(&forward.sa_mask);
    if (pid > 0) {
        sigaction(SIGINT, &forward, &oldInt);
        sigaction(SIGTERM, &forward, &oldTerm);
    }
    int status = 0;
    if (pid > 0)
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
    if (pid > 0) {
        sigaction(SIGINT, &oldInt, nullptr);
        sigaction(SIGTERM, &oldTerm, nullptr);
    }
    g_runChild = 0;
    unlink(path);
    if (pid < 0) return 70;
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    return 70;
}
#endif

// `name` inside the folder `site` (--site).
std::string SiteFile(const std::string& site, const char* name) {
    if (site.empty() || site.back() == '/' || site.back() == '\\') return site + name;
    return site + "/" + name;
}

// The page --site writes when the folder has no index.html: the module started by its loader, nothing else (the
// program draws the page with okay.web). Relative names, so the folder works at any path of a site.
const char* kSitePage =
    "<!doctype html>\n"
    "<html lang=\"en\">\n"
    "<head>\n"
    "<meta charset=\"utf-8\">\n"
    "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n"
    "<title>OkayScript</title>\n"
    "</head>\n"
    "<body>\n"
    "<script type=\"module\">import { runOkayScript } from \"./app.js\"; runOkayScript(\"./app.wasm\");</script>\n"
    "</body>\n"
    "</html>\n";

int RunEmbedded(const char* name, const char* source, std::vector<std::string>& args);

// --site: the page beside app.wasm and app.js when there is none; --package: src/package.okay run on the folder.
int FinishSite(const Options& o) {
    const std::string page = SiteFile(o.site, "index.html");
    std::ifstream had(page, std::ios::binary);
    if (!had) {
        std::ofstream pf(page, std::ios::binary);
        pf << kSitePage;
        pf.close();
        if (!pf) {
            std::cerr << "okayscript: can't write " << page << "\n";
            return 73;
        }
    }
    if (!o.package) return 0;
    std::vector<std::string> args{o.site};
    return RunEmbedded("okayscript-package.okay", PackageSource(), args);
}

// `okayscript serve <folder> [--port N] [--api <server.okay>]` (W6): src/serve.okay, which is inside the compiler,
// built for this machine and run with the words after `serve`; OKAYSCRIPT is set to this compiler, which the server
// uses to build and rebuild the back end.
int ServeCommand(int argc, char** argv) {
#ifdef _WIN32
    _putenv_s("OKAYSCRIPT", argv[0]);  // how this program was started (a path, or a name found on PATH)
#else
    char self[4096];
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n > 0) setenv("OKAYSCRIPT", std::string(self, static_cast<std::size_t>(n)).c_str(), 1);
#endif
    std::vector<std::string> args;
    for (int i = 2; i < argc; ++i) args.push_back(argv[i]);
    return RunEmbedded("okayscript-serve.okay", ServeSource(), args);
}

// A program that is inside the compiler as text (serve.okay, package.okay) built for this machine and run with `args`.
int RunEmbedded(const char* name, const char* source, std::vector<std::string>& args) {
    Options o;
    o.command = "build";
    o.input = name;
    o.haveSource = true;
    o.sourceText = source;
    std::string moduleName;
    std::vector<std::string> moduleNames, kernel32;
    std::vector<MapEntry> map;
    std::vector<unsigned char> pdb, exe;
    if (Compile(o, exe, moduleName, moduleNames, map, kernel32, pdb) != 0) {
        std::cerr << "okayscript: " << name << " did not build (a bug of the compiler; please report it)\n";
        return 70;
    }
    return RunExecutable(exe, args);
}

// `okayscript test` (Test.hpp): each test file compiled as `okayscript build` would for this machine, from the text
// the runner gives (the file with its `main` added).
int TestCommandHere(int argc, char** argv) {
    TestBuild tb;
    tb.compile = [](const std::string& path, const std::string& source, bool release, std::vector<unsigned char>& exe) {
        Options o;
        o.command = "build";
        o.input = path;
        o.haveSource = true;
        o.sourceText = source;
        o.release = release;
        std::string moduleName;
        std::vector<std::string> moduleNames, kernel32;
        std::vector<MapEntry> map;
        std::vector<unsigned char> pdb;
        return Compile(o, exe, moduleName, moduleNames, map, kernel32, pdb);
    };
    tb.write = WriteExecutable;
    return TestCommand(argc, argv, tb);
}

int NativeMain(int argc, char** argv) {
    Options o;
    o.command = argv[1];
    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        if ((o.command == "run" || o.command == "profile" || o.command == "debug") && !o.input.empty()) {
            o.runArgs.push_back(a);
        } else if (a == "--no-launch" && o.command == "debug") {
            o.noLaunch = true;
        } else if (a == "--mi" && o.command == "debug") {
            o.mi = true;
        } else if (a == "--debugger" && o.command == "debug") {
            if (i + 1 >= argc) return Usage("--debugger needs a program");
            o.debugger = argv[++i];
        } else if (a == "-o" && (o.command == "build" || o.command == "debug")) {
            if (i + 1 >= argc) return Usage("-o needs a file name");
            o.output = argv[++i];
        } else if (a == "--map" && o.command == "build") {
            if (i + 1 >= argc) return Usage("--map needs a file name");
            o.mapPath = argv[++i];
        } else if (a == "--ir" && o.command == "build") {
            o.printIr = true;
        } else if (a == "--asm" && o.command == "build") {
            o.printAsm = true;
        } else if (a == "--no-opt" && o.command != "check") {
            o.optimize = false;
        } else if (a == "--release" && o.command != "check") {
            o.release = true;
        } else if ((a == "-O" || a == "--optimize") && o.command != "check") {
            o.fullOpt = true;
        } else if (a == "--panic-hook" && o.command == "build") {
            o.panicHook = true;
        } else if (a == "--emit" && o.command != "run") {  // check --emit obj: checked as an object (no main of its own)
            if (i + 1 >= argc || (std::strcmp(argv[i + 1], "obj") != 0 && std::strcmp(argv[i + 1], "exe") != 0 &&
                                  std::strcmp(argv[i + 1], "runtime") != 0))
                return Usage("--emit takes exe, obj or runtime");
            ++i;
            o.emitRuntime = std::strcmp(argv[i], "runtime") == 0;
            o.emitObj = o.emitRuntime || std::strcmp(argv[i], "obj") == 0;
        } else if (a == "--shared-runtime" && o.command == "build") {
            o.sharedRuntime = true;
        } else if (a == "--target") {
            if (i + 1 >= argc) return Usage("--target needs a target (" + TargetNames() + ")");
            if (!ParseTarget(argv[++i], o.target))
                return Usage(std::string("unknown target ") + argv[i] + " (the targets are " + TargetNames() + ")");
        } else if (a == "--no-threads" && o.command == "build") {
            o.noThreads = true;
        } else if (a == "--no-jspi" && o.command == "build") {
            o.noJspi = true;
        } else if (a == "--site" && o.command == "build") {
            if (i + 1 >= argc) return Usage("--site needs a folder");
            o.site = argv[++i];
        } else if (a == "--package" && o.command == "build") {
            o.package = true;
        } else if (a == "--source-map" && o.command == "build") {
            o.sourceMap = true;
        } else if (a == "--deps" && o.command == "build") {
            if (i + 1 >= argc) return Usage("--deps needs a file name");
            o.depsPath = argv[++i];
        } else if (a == "--windows-stand-ins" && o.command == "build") {
            o.standIns = true;
        } else if (a == "--freestanding" && (o.command == "build" || o.command == "check")) {
            o.freestanding = true;  // design note 123
        } else if (a == "--entry" && (o.command == "build" || o.command == "check")) {
            if (i + 1 >= argc) return Usage("--entry needs the name of a function");
            o.entry = argv[++i];
        } else if ((a == "-D" || (a.size() > 2 && a.compare(0, 2, "-D") == 0)) && o.command != "script") {
            // `-D NAME=VALUE` / `-D NAME` (= true): the program file's top-level `const NAME` (design note 157)
            std::string d = a == "-D" ? (i + 1 < argc ? argv[++i] : std::string()) : a.substr(2);
            std::string name, value;
            const std::string wrong = okayscript::ReadBuildFlag(d, name, value);   // one reader with `script` (note 195)
            if (!wrong.empty()) return Usage(wrong);
            o.flags[name] = value;
        } else if (a == "--warnings-as-errors") {  // design note 117: a warning (OS3xxx) stops the build, exit code 2
            gWarningsAsErrors = true;
        } else if (a == "--no-warnings") {  // none is printed
            gNoWarnings = true;
        } else if (a == "--report") {  // step 13: `--report json`, one JSON object per mistake or warning
            if (i + 1 >= argc || std::string(argv[i + 1]) != "json") return Usage("--report takes `json`");
            ++i;
            gJsonReport = true;
        } else if (a == "--visibility-list" && o.command == "check") {
            // the migration tool (scripts/okayscript_migrate_types.py --visibility, design note 75): each declaration a
            // use needs made visible, "file:line:col: public" (or internal) on standard output, instead of OS2190
            o.visibilityList = true;
        } else if (!a.empty() && a[0] == '-' && a != "-") {
            return Usage("unknown option " + a);
        } else {
            if (o.input.empty()) o.input = a;
            o.inputs.push_back(a);  // --emit runtime: every system of the program
        }
    }
    SetBuildFlags(o.flags);   // design note 157
    if (o.input.empty() && !o.emitRuntime) return Usage("no source file");  // a runtime for no systems: only its mark
    if (o.inputs.size() > 1 && !o.emitRuntime)
        return Usage("one source file at a time (the others are found through `import`)");
    if (o.emitRuntime && o.command != "build") return Usage("--emit runtime is for `okayscript build`");
    if (o.emitRuntime && o.sharedRuntime) return Usage("--shared-runtime is for the systems' objects, not the runtime itself");
    if (o.sharedRuntime && !o.emitObj) return Usage("--shared-runtime is for --emit obj (a program of ours has one runtime already)");
    if (o.emitRuntime && o.output.empty()) return Usage("--emit runtime needs -o <file>");
    if (o.panicHook && !o.emitObj) return Usage("--panic-hook is for --emit obj (a program of ours handles its own panics)");
    if (o.standIns && o.target != Target::WindowsX64) return Usage("--windows-stand-ins goes with --target windows-x64");
    // design note 123: a program with no operating system layer, for linux-x64 and linux-arm64 machine code (ELF)
    if (!o.entry.empty() && !o.freestanding) return Usage("--entry goes with --freestanding (a program of ours starts at main)");
    if (o.freestanding && o.target == Target::WindowsX64)
        return Usage("--freestanding writes ELF for linux-x64 and linux-arm64 machines; a windows-x64 image needs the "
                     "Windows loader and kernel32, which is the operating system layer");
    if (o.freestanding && (o.emitRuntime || o.sharedRuntime || o.panicHook))
        return Usage("--freestanding has no shared runtime or panic hook: the program sets its own panic handler "
                     "(SetPanicHandler)");
    if (o.target == Target::Wasm32 && (o.emitObj || o.sharedRuntime || o.freestanding || o.panicHook))
        return Usage("--target wasm32 writes a WebAssembly module and its JavaScript loader; --emit obj, --emit runtime, "
                     "--shared-runtime, --freestanding and --panic-hook are not done for it yet");
    if (o.noThreads && o.target != Target::Wasm32)
        return Usage("--no-threads is for --target wasm32 (a module for hosts without shared memory)");
    if (o.noJspi && o.target != Target::Wasm32)
        return Usage("--no-jspi is for --target wasm32 (a module that waits without WebAssembly.Suspending)");
    if (!o.site.empty() && o.target != Target::Wasm32)
        return Usage("--site is for --target wasm32 (a folder with the module, its loader and a page)");
    if (!o.site.empty() && !o.output.empty()) return Usage("--site names the files itself (app.wasm, app.js): leave out -o");
    if (o.package && o.site.empty()) return Usage("--package goes with --site <folder> (it packages that folder)");
    if (o.sourceMap && o.target != Target::Wasm32)
        return Usage("--source-map is for --target wasm32 (native programs carry DWARF or a PDB)");
    if (!o.site.empty()) o.output = SiteFile(o.site, "app.wasm");
    if ((o.command == "run" || o.command == "profile" || o.command == "debug") && o.target != HostTarget())
        return Usage(std::string("`run` runs ") + TargetName(HostTarget()) + " programs on this machine; build a " +
                     TargetName(o.target) +
                     " program with `okayscript build --target " + TargetName(o.target) + "` and run it there");
    std::vector<unsigned char> exe;
    std::string moduleName;
    std::vector<std::string> moduleNames;
    std::vector<MapEntry> map;
    std::vector<std::string> kernel32;
    std::vector<unsigned char> pdb;
    if (o.command == "debug") o.optimize = false;  // every variable keeps a place a debugger can read
    if (o.command == "build" && o.output.empty())
        o.output = o.emitObj ? DefaultOutput(o.input, Target::LinuxX64) + ".o" : DefaultOutput(o.input, o.target);
    if (o.command == "debug" && o.output.empty()) o.output = DebugOutputFor(o.input);
    // A Windows program gets its PDB beside it (prog.exe, prog.pdb); the .exe names it by its full path.
    if ((o.command == "build" || o.command == "debug") && o.target == Target::WindowsX64 && !o.emitObj && !o.standIns) {
        std::string base = o.output;
        if (base.size() > 4 && (base.compare(base.size() - 4, 4, ".exe") == 0 || base.compare(base.size() - 4, 4, ".EXE") == 0))
            base.resize(base.size() - 4);
        o.pdbPath = AbsolutePath(base + ".pdb");
    }
    std::vector<std::string> visList;
    if (o.visibilityList) SetVisibilityList(&visList);
    int rc = Compile(o, exe, moduleName, moduleNames, map, kernel32, pdb);
    if (o.visibilityList) {
        SetVisibilityList(nullptr);
        std::set<std::string> once;
        for (const std::string& v : visList)
            if (once.insert(v).second) std::cout << v << "\n";
    }
    if (rc != 0 || o.command == "check") return rc;
    if (o.command == "build" || o.command == "debug") {
        if (!WriteExecutable(o.output, exe)) {
            std::cerr << "okayscript: can't write " << o.output << "\n";
            return 73;
        }
        if (o.target == Target::Wasm32 && o.output != "/dev/null") {
            // the loader beside the module: prog.wasm, prog.js (an ES module: loadOkayScript, runOkayScript)
            std::string js = o.output;
            if (js.size() > 5 && js.compare(js.size() - 5, 5, ".wasm") == 0) js.resize(js.size() - 5);
            js += ".js";
            std::ofstream jf(js, std::ios::binary);
            jf << WebLoaderSource();
            jf.close();
            if (!jf) {
                std::cerr << "okayscript: can't write " << js << "\n";
                return 73;
            }
        }
        if (!o.site.empty())
            if (int rc = FinishSite(o)) return rc;
        if (!pdb.empty()) {
            std::ofstream pf(o.pdbPath, std::ios::binary);
            pf.write(reinterpret_cast<const char*>(pdb.data()), static_cast<std::streamsize>(pdb.size()));
            pf.close();
            if (!pf) {
                std::cerr << "okayscript: can't write " << o.pdbPath << "\n";
                return 73;
            }
        }
    }
    if (o.command == "debug") {
        DebugPlan plan;
        plan.exe = AbsolutePath(o.output);
        plan.pdb = pdb.empty() ? std::string() : o.pdbPath;
        std::string src = AbsolutePath(o.input);
        const std::size_t slash = src.find_last_of("/\\");
        plan.sourceDir = slash == std::string::npos ? std::string(".") : src.substr(0, slash);
        plan.args = o.runArgs;
        plan.debugger = o.debugger;
        plan.noLaunch = o.noLaunch;
        plan.mi = o.mi;
        return LaunchDebugger(plan);
    }
    if (o.command == "build") {
        if (!o.mapPath.empty()) {
            std::ofstream mf(o.mapPath);
            mf << "program " << moduleName << "\n";
            for (std::size_t i = 2; i < moduleNames.size(); ++i) mf << "module " << moduleNames[i] << "\n";
            for (const MapEntry& e : map) mf << e.kind << " " << e.name << " " << e.module << "\n";
            if (!o.emitObj) mf << "start _start okaycodegen\n";
            if (o.target == Target::WindowsX64)
                for (const std::string& n : kernel32) mf << "import " << n << " " << WindowsImportDll(n) << "\n";
            if (!mf) {
                std::cerr << "okayscript: can't write " << o.mapPath << "\n";
                return 73;
            }
        }
        return 0;
    }
    if (o.command == "profile") return ProfileExecutable(exe, o.runArgs);
    // run: write it to a private temporary file, run it, remove it.
    return RunExecutable(exe, o.runArgs);
}

}  // namespace
}  // namespace native
}  // namespace okayscript

// `okayscript migrate` (okayscript/src/Migrate.cpp) checks each upgraded module file with this compiler's front end, as
// `okayscript check` does: a module with no main as an object, a program as a program.
okayscript::migrate::ModuleCheck MigrateCheck(const std::string& path, const std::string& source,
                                              const okayscript::migrate::ReadText& read) {
    using namespace okayscript::native;
    FrontendResult r = CheckSource(path, source, HostTarget(), false, read);
    if (r.status != 0 && r.code == "OS2014") r = CheckSource(path, source, HostTarget(), true, read);
    okayscript::migrate::ModuleCheck mc;
    if (r.status == 0) return mc;
    mc.ok = false;
    mc.inThisFile = r.errorFile == 0;
    mc.code = r.code;
    mc.line = r.line;
    mc.message = r.message;
    return mc;
}

// Step 9 of `okayscript migrate` (visibility, design note 75): the same check with the list on, as
// `okayscript check --visibility-list` (a module with no main as an object).
std::vector<okayscript::migrate::VisibilityMark> MigrateVisibility(const std::string& path, const std::string& source,
                                                                   const okayscript::migrate::ReadText& read) {
    using namespace okayscript::native;
    std::vector<std::string> list;
    SetVisibilityList(&list);
    FrontendResult r = CheckSource(path, source, HostTarget(), false, read);
    if (r.status != 0 && r.code == "OS2014") {
        list.clear();
        r = CheckSource(path, source, HostTarget(), true, read);
    }
    SetVisibilityList(nullptr);
    std::vector<okayscript::migrate::VisibilityMark> out;
    for (const std::string& line : list) {
        okayscript::migrate::VisibilityMark m;
        if (okayscript::migrate::ParseVisibilityMark(line, m)) out.push_back(m);
    }
    return out;
}

// A command line given as words, run as if typed (Project.cpp's project commands).
int RunWords(std::vector<std::string>& words, int (*command)(int, char**)) {
    std::vector<char*> argv;
    for (std::string& w : words) argv.push_back(&w[0]);
    argv.push_back(nullptr);
    return command(static_cast<int>(words.size()), argv.data());
}

int main(int argc, char** argv) {
    {
        okayscript::native::ProjectTools tools;
        tools.native = [](std::vector<std::string>& w) { return RunWords(w, okayscript::native::NativeMain); };
        tools.test = [](std::vector<std::string>& w) { return RunWords(w, okayscript::native::TestCommandHere); };
        tools.doc = [](std::vector<std::string>& w) { return RunWords(w, okayscript::native::DocCommand); };
        const int rc = okayscript::native::ProjectCommand(argc, argv, tools);
        if (rc >= 0) return rc;
    }
    if (argc >= 2 && std::strcmp(argv[1], "migrate") == 0) {
        okayscript::migrate::SetModuleChecker(MigrateCheck);
        okayscript::migrate::SetVisibilityLister(MigrateVisibility);
    }
    if (argc >= 2 && (std::strcmp(argv[1], "build") == 0 || std::strcmp(argv[1], "check") == 0 ||
                      std::strcmp(argv[1], "run") == 0 || std::strcmp(argv[1], "profile") == 0 ||
                      std::strcmp(argv[1], "debug") == 0))
        return okayscript::native::NativeMain(argc, argv);
    if (argc >= 2 && std::strcmp(argv[1], "fmt") == 0) return okayscript::native::FormatCommand(argc, argv);
    if (argc >= 2 && (std::strcmp(argv[1], "test") == 0 || std::strcmp(argv[1], "bench") == 0))
        return okayscript::native::TestCommandHere(argc, argv);
    if (argc >= 2 && std::strcmp(argv[1], "doc") == 0) return okayscript::native::DocCommand(argc, argv);
    if (argc >= 2 && std::strcmp(argv[1], "serve") == 0) return okayscript::native::ServeCommand(argc, argv);
    if (argc == 2 && std::strcmp(argv[1], "lsp") == 0) return okayscript::native::RunLanguageServer();
    if (argc == 1) return okayscript::native::Help(false);
    if (argc == 2 && (std::strcmp(argv[1], "--help") == 0 || std::strcmp(argv[1], "-h") == 0))
        return okayscript::native::Help(true);
    // `okayscript repl [limits]`: the VM's interactive prompt (okayscript/cli/main.cpp, RunRepl)
    if (std::strcmp(argv[1], "repl") == 0) {
        std::vector<char*> words{argv[0]};
        for (int i = 2; i < argc; ++i) words.push_back(argv[i]);
        std::string flag = "--repl";
        words.push_back(&flag[0]);
        words.push_back(nullptr);
        return okayscript_vm_main(static_cast<int>(words.size()) - 1, words.data());
    }
    // `okayscript script ...`: the VM command line gets everything after `script`, unchanged (its own argv[0] first)
    if (std::strcmp(argv[1], "script") == 0) {
        argv[1] = argv[0];
        return okayscript_vm_main(argc - 1, argv + 1);
    }
    return okayscript_vm_main(argc, argv);
}
