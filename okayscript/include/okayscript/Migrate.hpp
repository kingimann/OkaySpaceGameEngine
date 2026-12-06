#pragma once
// `okayscript migrate`: upgrades OkayScript source written in the older syntax to today's, for a person's own project
// (the repository's own files go through scripts/okayscript_migrate_types.py, which applies the same rules).
//
// The renamings (type names, `std.` modules, wrapping calls, okay.math's F32 names, okay.text's names) are read from
// okayscript/src/MigrateRules.inc, the one copy both tools use; the steps that rewrite declarations, loops and appends
// are written here from the script's description of them (its docstring), step by step, and checked against the
// script on the same inputs (scripts/test_okayscript_migrate_cmd.py). Our own code, from our own rules.
//
// Only the C++ standard library; no engine header, so the command line and the editor both use it.
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace okayscript {
namespace migrate {

/// The rules, as read from MigrateRules.inc. `pairs` keep the file's order.
struct RuleSection {
    std::vector<std::pair<std::string, std::string>> pairs;   ///< `old = new` lines
    std::vector<std::string> words;                           ///< the words of the other lines
    std::vector<std::string> lines;                           ///< every line, as written (without comments)
};
struct Rules {
    std::vector<std::pair<std::string, RuleSection>> sections;
    const RuleSection& Get(const std::string& name) const;     ///< an empty section when there is none
    std::string Pair(const std::string& section, const std::string& key) const;   ///< "" when there is none
};
/// Reads rules text (the format of MigrateRules.inc, without the C++ string's first and last lines). False and `error`
/// on a line it cannot read.
bool ParseRules(const std::string& text, Rules& out, std::string& error);
/// The rules built into this program (MigrateRules.inc).
const Rules& BuiltInRules();
/// The text of the built-in rules.
const char* BuiltInRulesText();

/// What a file is.
enum class FileKind { Code, Scene };

/// The steps, in the order they run (each leaves source it already rewrote as it is).
enum Step : unsigned {
    kModules = 1u << 0,      ///< import std.math -> import okay.math
    kWrapping = 1u << 1,     ///< math.WrappingAdd(a, b) -> a +% b
    kMaths = 1u << 2,        ///< math.SinF32(x) -> math.Sin(x); a module's own copies of Clamp/Min/Max/Abs
    kTypes = 1u << 3,        ///< i32 -> int, str -> string_view ..
    kDeclarations = 1u << 4, ///< long Add(..) { } -> function Add(..) -> long { }
    kAppends = 1u << 5,      ///< runs of s.Append(..) -> one s.Append($"..") (module files)
    kLoops = 1u << 6,        ///< index loops -> foreach / for i in 0..n (module files)
    kVisibility = 1u << 7,   ///< `public` before a member used outside its type (native files; needs the compiler)
};
/// The names of the steps set in `mask`, in order ("type names", "declarations" ..).
std::vector<std::string> StepNames(unsigned mask);

struct Options {
    bool native = false;   ///< every .okay file is for the native compiler (as the script's --native)
    bool appends = true;   ///< step 7 on module files
    bool loops = true;     ///< step 8 on module files
    bool visibility = true;   ///< step 9 on native files, when this program has the compiler (SetVisibilityLister)
};

/// One file converted in memory.
struct Converted {
    std::string text;              ///< the new text (the same as the input when nothing changed)
    unsigned steps = 0;            ///< the steps that changed something
    std::vector<std::string> notes;   ///< things left as they are, and why (a float Min kept ..)
};
/// Converts OkayScript source (FileKind::Code) or a scene/prefab file's scripts (FileKind::Scene). Line ends must be
/// "\n" (ConvertFile handles "\r\n").
Converted Convert(const std::string& text, FileKind kind, const Options& opt = Options());

/// The single steps, for tests (the same functions the script has).
std::string Types(const std::string& code);                         // step 1: code()
std::string Prose(const std::string& text);                         // step 1 on comments and messages: prose()
std::string Declarations(const std::string& src, int script = -1, bool strict = false, bool native = false);   // step 2
std::string Modules(const std::string& text, FileKind kind);        // step 3
std::string Wrapping(const std::string& code);                      // step 4 (code files)
std::string Maths(const std::string& code, std::vector<std::string>* notes = nullptr);   // step 5 (code files)
std::string TextTools(const std::string& code);                     // step 7
std::string Loops(const std::string& code);                         // step 8
std::string Scene(const std::string& text, bool types, bool declarations);   // the scripts of a scene file
bool IsModuleFile(const std::string& src);                          // starts with `module name` (comments before it)

/// The native compiler's check of a module file, when this program has the compiler (the `okayscript` that
/// okayscript/native/build.sh builds sets it; the script-VM-only one has none, and then module files get the structure
/// check only). `read` gives another file's text: the project's own files as they will be after the upgrade.
struct ModuleCheck {
    bool ok = true;
    bool inThisFile = true;   ///< the mistake is in the file checked (not in a module it imports)
    std::string code;         ///< "OS2100" ..
    int line = 0;
    std::string message;
};
using ReadText = std::function<bool(const std::string& path, std::string& text)>;
using ModuleChecker = std::function<ModuleCheck(const std::string& path, const std::string& source, const ReadText& read)>;
void SetModuleChecker(ModuleChecker check);

/// Step 9 (visibility, design note 75): a member with no visibility word is private to its type, so old code that uses
/// one outside its type is refused (OS2190, OS2192). The native compiler lists the declarations that need a word
/// (`okayscript check --visibility-list`); this tool writes the word there. `file` is the path as the compiler printed
/// it (`okay/...` for the library, which this tool never edits); `line` and `col` are 1-based.
struct VisibilityMark {
    std::string file;
    int line = 0, col = 0;
    std::string word;   ///< "public" or "internal"
};
using VisibilityLister = std::function<std::vector<VisibilityMark>(const std::string& path, const std::string& source,
                                                                   const ReadText& read)>;
void SetVisibilityLister(VisibilityLister list);
/// Reads one line of the compiler's list ("file:line:col: word"); false when it is not one.
bool ParseVisibilityMark(const std::string& line, VisibilityMark& out);
/// Writes `word` before the declaration at line:col of `text` ("\n" line ends). A visibility word already there is
/// replaced only by a wider one (private, internal, public: the [visibility] rules). True when the text changed.
bool PutVisibility(std::string& text, int line, int col, const std::string& word);

/// What happened to one file of a project.
struct FileResult {
    enum class State { Current, Changes, Refused };
    std::string path;              ///< relative to the project folder, with '/'
    FileKind kind = FileKind::Code;
    State state = State::Current;
    unsigned steps = 0;            ///< the steps that would change it
    std::size_t linesChanged = 0;  ///< lines that differ (a rough size of the change)
    std::string reason;            ///< Refused: why, in plain words; Changes: what was checked
    std::vector<std::string> notes;
    std::string before, after;     ///< the file's text now and after the upgrade (empty for Current and Refused)
};
struct ProjectResult {
    std::string root;
    std::vector<FileResult> files;     ///< every OkayScript and scene file looked at, sorted by path
    std::size_t scanned = 0, changes = 0, refused = 0;
    std::string error;                 ///< the folder could not be read
    std::string visibility;            ///< why step 9 did not run, when it did not ("" when it ran or was not wanted)
};
/// Looks at every .okay, .okayscene and .okayprefab file under `root` (not in folders whose name starts with '.', so
/// not in a backup this tool made) and works out the upgrade of each. Writes nothing.
ProjectResult ScanProject(const std::string& root, const Options& opt = Options());

struct ApplyResult {
    bool ok = false;
    std::string backupDir;             ///< where the old files were copied (absolute)
    std::size_t written = 0;
    std::string error;                 ///< what went wrong (every file written so far was put back)
};
/// Writes the changes ScanProject found. First every file to change is copied to `backupDir` (default:
/// <root>/.okayscript-backup/<date-time>/, the same relative paths, with MIGRATE.txt listing them), then each file is
/// written. Refuses (writes nothing) when any file was refused, unless `skipRefused`.
ApplyResult ApplyProject(const ProjectResult& scan, const std::string& backupDir = "", bool skipRefused = false);

/// A plain-language report of a scan (what `okayscript migrate` prints). `diff`: the changed lines too.
std::string Report(const ProjectResult& scan, bool diff);

/// `okayscript migrate <folder> [--apply] [--check] [--diff] [--native] [--no-loops] [--no-appends] [--skip-refused]
/// [--backup <folder>] [--rules]`; returns the exit code (0 ok, 1 --check found files to upgrade, 3 files refused,
/// 64 usage, 66 the folder can't be read, 73 a write failed).
int RunCommand(const std::vector<std::string>& args, std::string& out, std::string& err);

}  // namespace migrate
}  // namespace okayscript
