// The front of the compiler (Frontend.hpp): find, read, parse and check the files of a program. The import search and
// the order of the files were Driver.cpp's (moved here unchanged); `okayscript lsp` reads the same way, with the
// editor's unsaved text for open files. Our own code.
#include "Frontend.hpp"

#include "ModuleParser.hpp"
#include "StdFiles.hpp"
#include "Warn.hpp"

#include <algorithm>

#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

namespace okayscript {
namespace native {

bool ReadFileFromDisk(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

std::string DirectoryOf(const std::string& path) {
    std::size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? std::string() : path.substr(0, slash + 1);
}

namespace {
PackagePaths g_packagePaths;
}  // namespace

void SetPackagePaths(const PackagePaths& paths) { g_packagePaths = paths; }

namespace {

std::string RelativePath(std::string module) {
    for (char& c : module)
        if (c == '.') c = '/';
    return module + ".okay";
}

// The operating system layer (design note 8 and 28): one module name, one file per operating system; the target picks
// the file. okay.os and okay.fs import it and never name an OS.
const char* const kOsLayer = "okay.os.layer";
// okay.net's operating system layer (stage 14), chosen the same way: okay/net/linux.okay or okay/net/windows.okay.
const char* const kNetLayer = "okay.net.layer";

// The folder above `dir` (which ends with '/' or '\\'), or false at the top of the path as written (a relative path
// goes up through its own named folders only, not past a `..`).
bool ParentDirectory(std::string& dir) {
    if (dir.empty() || dir == "/") return false;
    std::string d = dir.substr(0, dir.size() - 1);
    std::size_t slash = d.find_last_of("/\\");
    std::string last = slash == std::string::npos ? d : d.substr(slash + 1);
    if (last == ".." || last == "." || (last.size() == 2 && last[1] == ':')) return false;
    dir = slash == std::string::npos ? std::string() : d.substr(0, slash + 1);
    return true;
}

// `a.b` is the file a/b.okay: beside the importing file, then beside the program, then in the standard library.
// `engine.a.b` (the engine's own modules, design note 78) is also found from the engine package root: the nearest
// folder above the importing file that has engine/a/b.okay, or okayscript/engine/a/b.okay (the repository's root).
// `known`: modules whose file is already named (`okayscript build --emit runtime`'s systems).
bool FindModule(const std::string& module, const std::string& importer, const std::string& rootDir, Target target,
                const ReadSource& read, std::string& path, std::string& text,
                const std::map<std::string, std::string>* known = nullptr) {
    const std::string rel = RelativePath(module);
    if (known) {
        auto it = known->find(module);
        if (it != known->end()) {
            path = it->second;
            return read(path, text);
        }
    }
    for (const std::string& dir : {DirectoryOf(importer), rootDir}) {
        path = dir + rel;
        if (read(path, text)) return true;
    }
    for (const std::string& dir : g_packagePaths.dirs) {
        path = dir + rel;
        if (read(path, text)) return true;
    }
    if (!g_packagePaths.packages.empty()) {
        const std::size_t dot = module.find('.');
        auto it = g_packagePaths.packages.find(module.substr(0, dot));
        if (it != g_packagePaths.packages.end()) {
            path = it->second + (dot == std::string::npos ? rel : RelativePath(module.substr(dot + 1)));
            if (read(path, text)) return true;
        }
    }
    if (module.compare(0, 7, "engine.") == 0) {
        std::string dir = DirectoryOf(importer);
        do {
            for (const char* sub : {"", "okayscript/"}) {
                path = dir + sub + rel;
                if (read(path, text)) return true;
            }
        } while (ParentDirectory(dir));
    }
    if (IsLibraryModule(module)) {
        std::string stdRel = rel.substr(5);
        // wasm32 uses the Linux layer: its system calls (by their Linux numbers) are answered by the JavaScript loader
        // (okayscript/native/src/web/okay_loader.js), which does the ones a browser can and says ENOSYS to the rest
        if (module == kOsLayer) stdRel = target == Target::WindowsX64 ? "os/windows.okay" : "os/linux.okay";
        if (module == kNetLayer) stdRel = target == Target::WindowsX64 ? "net/windows.okay" : "net/linux.okay";
        for (const StdFile& f : StdFiles())
            if (stdRel == f.name) {
                path = "okay/" + stdRel;
                text = f.text;
                return true;
            }
    }
    return false;
}

// "Did you mean" for a module that was not found: the standard library's modules and the ones already read.
void ModuleNote(CompileError& e, const std::string& module, const std::vector<SourceFile>& files) {
    std::vector<std::string> names;
    for (const StdFile& f : StdFiles()) {
        std::string m = std::string("okay.") + f.name;
        if (m.size() > 5) m.resize(m.size() - 5);
        for (char& c : m)
            if (c == '/') c = '.';
        names.push_back(m);
    }
    for (const SourceFile& f : files)
        if (f.tree && !f.tree->name.empty()) names.push_back(f.tree->name);
    const std::string best = ClosestName(module, names);
    if (best.empty()) return;
    e.note = "did you mean `" + best + "`?";
    e.fix = best;
    e.fixOf = module;
}

struct LoadFailure {
    int index;  // the file the mistake is in
    CompileError error;
};

// Read every file `files[index]` imports, and what those import, once each. `chain` is the modules being read.
void LoadImports(std::vector<SourceFile>& files, std::size_t index, const std::string& rootDir, Target target,
                 const ReadSource& read, std::vector<std::string>& chain, const BuildConstants& build,
                 const std::map<std::string, std::string>* known = nullptr) {
    chain.push_back(files[index].tree->name);
    for (std::size_t k = 0; k < files[index].tree->imports.size(); ++k) {
        const ImportDecl im = files[index].tree->imports[k];
        if (im.path == kArchModule) continue;
        bool cycle = false;
        for (const std::string& c : chain)
            if (c == im.path) cycle = true;
        if (cycle) {
            // the chain starts at the first file of the cycle
            std::size_t from = 0;
            while (chain[from] != im.path) ++from;
            std::string text;
            for (std::size_t i = from; i < chain.size(); ++i) text += chain[i] + " -> ";
            throw LoadFailure{static_cast<int>(index), CompileError("OS2028", im.line, im.col, "import cycle: " + text + im.path)};
        }
        bool have = false;
        for (const SourceFile& f : files)
            if (f.tree->name == im.path) have = true;
        if (have) continue;
        SourceFile f;
        if (!FindModule(im.path, files[index].path, rootDir, target, read, f.path, f.source, known)) {
            CompileError notFound("OS2027", im.line, im.col,
                                  "cannot find module `" + im.path + "` (looked for " + RelativePath(im.path) +
                                      " beside this file" +
                                      (im.path.compare(0, 7, "engine.") == 0
                                           ? " and in the folders above it, and their okayscript/"
                                           : "") +
                                      ")");
            ModuleNote(notFound, im.path, files);
            throw LoadFailure{static_cast<int>(index), notFound};
        }
        files.push_back(std::move(f));
        const int self = static_cast<int>(files.size()) - 1;
        try {
            files[static_cast<std::size_t>(self)].tree = std::make_unique<ModuleFile>(
                ParseModule(files[static_cast<std::size_t>(self)].source, files[static_cast<std::size_t>(self)].path, build,
                            FileRole::Import, im.path));
        } catch (const CompileError& e) {
            throw LoadFailure{self, e};
        }
        if (files[static_cast<std::size_t>(self)].tree->name != im.path)
            throw LoadFailure{self, CompileError("OS2029", 1, 1,
                                                 "this file is imported as `" + im.path + "` but says `module " +
                                                     files[static_cast<std::size_t>(self)].tree->name + "`")};
        LoadImports(files, static_cast<std::size_t>(self), rootDir, target, read, chain, build, known);
    }
    chain.pop_back();
}

void SetError(FrontendResult& r, int file, const CompileError& e) {
    r.status = 2;
    r.errorFile = file;
    r.code = e.code;
    r.line = e.line;
    r.col = e.col;
    r.message = e.what();
    r.errors.insert(r.errors.begin(), ToDiagnostic(e, file));
    r.errors.front().file = file;
}

// Design note 117: the run's mistakes as they are shown. The first one found stays first (it is the one mistake a
// compiler that stops at once reports); the others follow in file order, each place and code once.
void SetErrors(FrontendResult& r, int file, const CompileError& first, const std::vector<CompileError>& rest) {
    std::vector<Diagnostic> more;
    for (const CompileError& e : rest) {
        Diagnostic d = ToDiagnostic(e, file);
        bool have = d.file == (first.file >= 0 ? first.file : file) && d.line == first.line && d.col == first.col &&
                    d.code == first.code;
        for (const Diagnostic& m : more) have = have || (m.file == d.file && m.line == d.line && m.col == d.col && m.code == d.code);
        if (!have) more.push_back(std::move(d));
    }
    std::stable_sort(more.begin(), more.end(), [](const Diagnostic& a, const Diagnostic& b) {
        if (a.file != b.file) return a.file < b.file;
        if (a.line != b.line) return a.line < b.line;
        return a.col < b.col;
    });
    if (static_cast<int>(more.size()) > kMaxErrorsShown - 1) {
        r.moreErrors = static_cast<int>(more.size()) - (kMaxErrorsShown - 1);
        more.resize(static_cast<std::size_t>(kMaxErrorsShown - 1));
    }
    r.errors = std::move(more);
    SetError(r, first.file >= 0 ? first.file : file, first);
}


// CheckSource's work; `extra` are imports the program file gets beside its own (the systems of a shared runtime,
// found through `known`).
std::map<std::string, std::string>& BuildFlags() {
    static std::map<std::string, std::string> flags;
    return flags;
}

FrontendResult CheckFiles(const std::string& path, const std::string& source, Target target, bool objectMode,
                          const ReadSource& read, bool release, bool panicHook, const std::vector<ImportDecl>& extra,
                          const std::map<std::string, std::string>* known, const FreestandingBuild& free,
                          bool hosted = false) {
    FrontendResult r;
    BuildConstants build;  // what `when` blocks test (design note 48)
    build.flags = BuildFlags();   // `-D NAME=VALUE` (design note 157)
    build.os = TargetOs(target);
    build.arch = TargetArch(target);
    build.release = release;
    build.panicHook = panicHook;
    build.object = objectMode && !free.on;  // design note 123: no C library's malloc or threads either
    build.freestanding = free.on;
    build.hosted = hosted;
    const StdFile* core = nullptr;
    for (const StdFile& f : StdFiles())
        if (std::strcmp(f.name, "core.okay") == 0) core = &f;
    if (!core) {
        r.status = 70;
        r.message = "the prelude okay/core.okay is missing from this build";
        return r;
    }
    std::vector<SourceFile>& files = r.files;
    files.resize(2);
    files[0].path = path;
    files[0].source = source;
    files[1].path = "okay/core.okay";
    files[1].source = core->text;
    for (std::size_t i = 0; i < 2; ++i) {
        std::vector<CompileError> more;  // design note 117: the parser goes on at the next declaration
        try {
            // files[0] may be a program file (no `module` line, design note 65); okay.core is a module file
            files[i].tree = std::make_unique<ModuleFile>(ParseModule(
                files[i].source, files[i].path, build, i == 0 ? FileRole::Program : FileRole::Module, std::string(), &more));
        } catch (const CompileError& e) {
            SetErrors(r, static_cast<int>(i), e, more);
            return r;
        }
    }
    for (const ImportDecl& im : extra) files[0].tree->imports.push_back(im);
    try {
        std::vector<std::string> chain;
        LoadImports(files, 0, DirectoryOf(path), target, read, chain, build, known);
        chain.clear();
        // A program that writes the word `dynamic` gets okay.dynamic in the prelude, as okay.core's own imports are
        // (design note 62); other programs never read it.
        bool dynamic = false;
        for (const SourceFile& f : files)
            if (f.tree && f.tree->usesDynamic) dynamic = true;
        if (dynamic) {
            ImportDecl im;
            im.path = "okay.dynamic";
            im.alias = "dynamic";
            im.line = 1;
            im.col = 1;
            files[1].tree->imports.push_back(im);
        }
        LoadImports(files, 1, DirectoryOf(path), target, read, chain, build, known);
    } catch (const LoadFailure& f) {
        SetError(r, f.index, f.error);
        return r;
    }
    // A linux-x64 program that loads libraries (okay.dylib, design note 60) is hosted: it starts through the C library
    // and the system's loader, which dlopen needs. The files are read again with `hosted` true, so `when hosted`
    // blocks (okay.thread's) choose the C library's way.
    if (!hosted && target == Target::LinuxX64 && !objectMode && !free.on) {
        for (const SourceFile& f : files)
            if (f.tree && f.tree->name == "okay.dylib")
                return CheckFiles(path, source, target, objectMode, read, release, panicHook, extra, known, free, true);
    }
    // The warnings that need no types (Warn.hpp), found on the trees as the parser made them: the program's own files
    // (a standard library file only when it is the file being checked).
    std::vector<WarnList> warn(files.size());
    {
        std::vector<const ModuleFile*> all;
        for (const SourceFile& f : files) all.push_back(f.tree.get());
        for (std::size_t i = 0; i < files.size(); ++i)
            if (i == 0 || (i != 1 && !IsLibraryPath(files[i].path)))
                WarnFile(*files[i].tree, static_cast<int>(i), files[i].source, all, warn[i]);
    }
    std::vector<std::unique_ptr<ModuleFile>> trees;
    for (SourceFile& f : files) trees.push_back(std::move(f.tree));
    CheckReport report;
    report.warn = &warn;
    std::unique_ptr<Program> program;
    try {
        program = CheckProgram(std::move(trees), target, objectMode, &report, free, hosted);
    } catch (const CompileError& e) {  // not expected with a report; kept as the one mistake
        report.errors.insert(report.errors.begin(), e);
        report.bodiesOnly = false;
    }
    if (!report.errors.empty()) {
        const CompileError first = report.errors.front();
        report.errors.erase(report.errors.begin());
        SetErrors(r, 0, first, report.errors);
        if (report.bodiesOnly) r.partial = std::move(program);
    } else {
        r.program = std::move(program);
    }
    if (r.errors.empty() || report.bodiesOnly) {
        for (std::size_t i = 0; i < warn.size(); ++i) {
            for (Diagnostic& d : warn[i].ready) r.warnings.push_back(std::move(d));
            for (WarnVar& v : warn[i].vars)
                if (v.seen && !v.cleanup) r.warnings.push_back(std::move(v.d));
        }
        for (Diagnostic& d : report.warnings)
            if (d.file == 0 || (d.file >= 0 && static_cast<std::size_t>(d.file) < files.size() && d.file != 1 &&
                                !IsLibraryPath(files[static_cast<std::size_t>(d.file)].path)))
                r.warnings.push_back(std::move(d));
        // a line with `// allow(CODE)` silences that code there; each place and code once; in file order
        std::vector<Diagnostic> kept;
        for (Diagnostic& d : r.warnings) {
            bool drop = d.file < 0 || static_cast<std::size_t>(d.file) >= files.size() ||
                        WarningAllowed(files[static_cast<std::size_t>(d.file)].source, d.line, d.code);
            for (const Diagnostic& k : kept) drop = drop || (k.file == d.file && k.line == d.line && k.col == d.col && k.code == d.code);
            if (!drop) kept.push_back(std::move(d));
        }
        std::stable_sort(kept.begin(), kept.end(), [](const Diagnostic& a, const Diagnostic& b) {
            if (a.file != b.file) return a.file < b.file;
            if (a.line != b.line) return a.line < b.line;
            return a.col < b.col;
        });
        r.warnings = std::move(kept);
    }
    return r;
}

}  // namespace

void SetBuildFlags(const std::map<std::string, std::string>& flags) { BuildFlags() = flags; }

FrontendResult CheckSource(const std::string& path, const std::string& source, Target target, bool objectMode,
                           const ReadSource& read, bool release, bool panicHook, const FreestandingBuild& free) {
    return CheckFiles(path, source, target, objectMode, read, release, panicHook, {}, nullptr, free);
}

FrontendResult CheckRuntimeSources(const std::vector<std::string>& systems, Target target, const ReadSource& read,
                                   bool release, bool panicHook) {
    FrontendResult r;
    BuildConstants build;
    build.os = TargetOs(target);
    build.arch = TargetArch(target);
    build.release = release;
    build.panicHook = panicHook;
    build.object = true;
    std::map<std::string, std::string> known;
    std::vector<ImportDecl> extra;
    for (const std::string& path : systems) {
        SourceFile f;
        f.path = path;
        if (!read(path, f.source)) {
            r.status = 66;
            r.message = "can't read " + path;
            return r;
        }
        std::string name;
        try {
            name = ParseModule(f.source, path, build, FileRole::Module).name;
        } catch (const CompileError& e) {
            r.files.push_back(std::move(f));
            SetError(r, static_cast<int>(r.files.size()) - 1, e);
            return r;
        }
        if (known.count(name)) continue;  // named twice
        known[name] = path;
        ImportDecl im;
        im.path = name;
        im.alias = "__system" + std::to_string(extra.size());  // never written in code
        im.line = 1;
        im.col = 1;
        extra.push_back(im);
    }
    // The program file is only the list of systems: a module with nothing in it but those imports.
    const std::string root = (systems.empty() ? std::string() : DirectoryOf(systems[0])) + "okayscript_runtime.okay";
    return CheckFiles(root, "module okayscript_runtime\n", target, true, read, release, panicHook, extra, &known,
                      FreestandingBuild());
}

}  // namespace native
}  // namespace okayscript
