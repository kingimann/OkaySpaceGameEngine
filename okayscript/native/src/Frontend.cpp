// The front of the compiler (Frontend.hpp): find, read, parse and check the files of a program. The import search and
// the order of the files were Driver.cpp's (moved here unchanged); `okayscript lsp` reads the same way, with the
// editor's unsaved text for open files. Our own code.
#include "Frontend.hpp"

#include "ModuleParser.hpp"
#include "StdFiles.hpp"

#include <cstring>
#include <fstream>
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

// `a.b` is the file a/b.okay: beside the importing file, then beside the program, then in the standard library.
bool FindModule(const std::string& module, const std::string& importer, const std::string& rootDir, Target target,
                const ReadSource& read, std::string& path, std::string& text) {
    const std::string rel = RelativePath(module);
    for (const std::string& dir : {DirectoryOf(importer), rootDir}) {
        path = dir + rel;
        if (read(path, text)) return true;
    }
    if (IsLibraryModule(module)) {
        std::string stdRel = rel.substr(5);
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

struct LoadFailure {
    int index;  // the file the mistake is in
    CompileError error;
};

// Read every file `files[index]` imports, and what those import, once each. `chain` is the modules being read.
void LoadImports(std::vector<SourceFile>& files, std::size_t index, const std::string& rootDir, Target target,
                 const ReadSource& read, std::vector<std::string>& chain, const BuildConstants& build) {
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
        if (!FindModule(im.path, files[index].path, rootDir, target, read, f.path, f.source))
            throw LoadFailure{static_cast<int>(index),
                              CompileError("OS2027", im.line, im.col,
                                           "cannot find module `" + im.path + "` (looked for " +
                                               RelativePath(im.path) + " beside this file)")};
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
        LoadImports(files, static_cast<std::size_t>(self), rootDir, target, read, chain, build);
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
}

}  // namespace

FrontendResult CheckSource(const std::string& path, const std::string& source, Target target, bool objectMode,
                           const ReadSource& read, bool release, bool panicHook) {
    FrontendResult r;
    BuildConstants build;  // what `when` blocks test (design note 48)
    build.os = target == Target::WindowsX64 ? "windows" : "linux";
    build.arch = target == Target::LinuxArm64 ? "arm64" : "x64";
    build.release = release;
    build.panicHook = panicHook;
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
        try {
            // files[0] may be a program file (no `module` line, design note 65); okay.core is a module file
            files[i].tree = std::make_unique<ModuleFile>(
                ParseModule(files[i].source, files[i].path, build, i == 0 ? FileRole::Program : FileRole::Module));
        } catch (const CompileError& e) {
            SetError(r, static_cast<int>(i), e);
            return r;
        }
    }
    try {
        std::vector<std::string> chain;
        LoadImports(files, 0, DirectoryOf(path), target, read, chain, build);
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
        LoadImports(files, 1, DirectoryOf(path), target, read, chain, build);
    } catch (const LoadFailure& f) {
        SetError(r, f.index, f.error);
        return r;
    }
    std::vector<std::unique_ptr<ModuleFile>> trees;
    for (SourceFile& f : files) trees.push_back(std::move(f.tree));
    try {
        r.program = CheckProgram(std::move(trees), target, objectMode);
    } catch (const CompileError& e) {
        SetError(r, e.file >= 0 ? e.file : 0, e);
    }
    return r;
}

}  // namespace native
}  // namespace okayscript
