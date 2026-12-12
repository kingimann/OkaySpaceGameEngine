#pragma once
// The front of the compiler, shared by `okayscript build/check/run` (Driver.cpp) and `okayscript lsp` (Lsp.cpp): read
// the program file, the prelude okay.core and every module they import, parse them and check them. Moved out of
// Driver.cpp unchanged in behaviour so the language server checks exactly what the compiler checks (design note 31).
// Our own code.
#include "Check.hpp"
#include "Diag.hpp"
#include "Target.hpp"

#include <functional>
#include <memory>
#include <map>
#include <string>
#include <vector>

namespace okayscript {
namespace native {

// One source file of the program being checked, in the order of Program::files: [0] the program, [1] okay.core, then
// the imported modules. A standard library file has the path "okay/<name>.okay" (its text is inside the compiler).
struct SourceFile {
    std::string path;
    std::string source;
    std::unique_ptr<ModuleFile> tree;  // moved into the Program once everything is parsed
};

// Reads a file (the editor's unsaved text for an open file, or the disk). False: it can't be read.
using ReadSource = std::function<bool(const std::string& path, std::string& text)>;
bool ReadFileFromDisk(const std::string& path, std::string& out);

// Where a project's code and its packages are found (`okayscript.toml`, Project.hpp), set once by the command before
// it compiles. An import `a.b` is looked for beside the importing file, then beside the program, then in each of
// `dirs` (the project's own src folder), then, when `a` names a package (or the project itself), in that package's
// source folder: `a` is <src>/a.okay and `a.b.c` is <src>/b/c.okay; then in the standard library. Folders end with '/'.
struct PackagePaths {
    std::vector<std::string> dirs;
    std::map<std::string, std::string> packages;  // package name -> its source folder
};
void SetPackagePaths(const PackagePaths& paths);

struct FrontendResult {
    std::vector<SourceFile> files;     // the files read, in Program order (trees moved into `program`)
    std::unique_ptr<Program> program;  // the checked program; null when there was a mistake
    // The first mistake (the checker stops at it): its code, place and message, and the index into `files` of the file
    // it is in. errorFile is -1 when there was no mistake.
    int errorFile = -1;
    std::string code;
    int line = 0;
    int col = 0;
    std::string message;
    int status = 0;  // 0 checked, 2 a mistake (above), 70 the compiler itself is incomplete (message says why)
    // Design note 117: every mistake of the run, the first-found one first (the fields above are errors[0]) and the
    // rest in file order (file, line, column), at most kMaxErrorsShown; `moreErrors` counts the ones left out.
    std::vector<Diagnostic> errors;
    int moreErrors = 0;
    // The warnings (Warn.hpp, OS3xxx) of the program's own files (not the standard library's, unless one is the file
    // being checked), in file order. Only when no mistake was found before the function bodies were checked.
    std::vector<Diagnostic> warnings;
    // When the only mistakes are inside function bodies, constants or variables: the Program all the same, for
    // reading (the language server's hover, definition and completion in a file with a mistake). Never compiled.
    std::unique_ptr<Program> partial;
};

// Parse and check `source` (the text of the program file `path`) with everything it imports, as `okayscript check`
// does. `read` reads imported files (beside the importing file, then beside the program, then the standard library
// inside the compiler).
// `release`: an `okayscript build --release` (the `release` build constant of `when`, design note 48).
// `-D NAME=VALUE` of the command line (design note 157): the program file's top-level constants they set, for every
// CheckSource of this run after the call.
void SetBuildFlags(const std::map<std::string, std::string>& flags);
FrontendResult CheckSource(const std::string& path, const std::string& source, Target target, bool objectMode,
                           const ReadSource& read = ReadFileFromDisk, bool release = false, bool panicHook = false,
                           const FreestandingBuild& free = FreestandingBuild());

// `okayscript build --emit runtime <system.okay>...` (design note 78): the program the shared runtime is lowered from,
// a module that imports every listed system (module files: each is found as its own file, whatever its folder).
// status 66 and `message`: a file can't be read.
FrontendResult CheckRuntimeSources(const std::vector<std::string>& systems, Target target,
                                   const ReadSource& read = ReadFileFromDisk, bool release = false,
                                   bool panicHook = false);

// The folder part of a path, with its last '/' or '\' ("" when none).
std::string DirectoryOf(const std::string& path);

}  // namespace native
}  // namespace okayscript
