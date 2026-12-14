// Script Editor (ScriptIdeRunKinds.hpp): the kinds of script files and what the okayscript command does with each. Moved here from
// ScriptIdeAppRun.cpp (2026-12-08) so it is unit tested without the engine, and grown by the compiled OkayScript module kind.
// Written from the okayscript command's usage text and messages (okayscript/native/src/Driver.cpp, ModuleParser.cpp) and general
// editor behaviour; no code, names or look from any other editor (rule 19a).
#include "ScriptIdeRunKinds.hpp"
#include "ScriptIde.hpp"        // CodeMaskFor: which bytes are code (not comments or strings)
#include "ChildProcess.hpp"     // okayproc::PathFolders: the PATH folders FindOkayScriptCompiler looks in

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <set>

namespace scriptide {

namespace fs = std::filesystem;

const char* RunKindName(RunKind kind) {
    switch (kind) {
        case RunKind::Auto: return "Auto";
        case RunKind::GameScript: return "Game script";
        case RunKind::Program: return "Program";
        case RunKind::ScriptVm: return "Script VM";
        case RunKind::Module: return "Module";
    }
    return "Auto";
}

const char* RunKindHelp(RunKind kind) {
    switch (kind) {
        case RunKind::Auto: return "Worked out from the text: a `module` line makes it compiled OkayScript, on_start / on_update or Okay. a game script";
        case RunKind::GameScript: return "A script for an object: the engine runs it in the game (Run tries it in an empty test scene)";
        case RunKind::Program: return "An OkayScript program: the okayscript command compiles it and runs it (its errors come from the compiler)";
        case RunKind::ScriptVm: return "The whole file on OkayScript's script VM (okayscript script), as a game script's code runs";
        case RunKind::Module: return "An OkayScript module: code that programs import. It has no main, so it is checked and built, not run";
    }
    return "";
}

RunKind DetectRunKind(const std::string& language, const std::string& text) {
    if (language != "okayscript") return RunKind::GameScript;   // Lua, JavaScript, C#: only the sandbox scene runs them
    // The names the engine calls on a script's object (docs/scripting: the script lifecycle), in the spellings scripts use.
    static const std::set<std::string> kGame = {
        "on_start", "on_update", "on_fixed_update", "on_late_update", "on_destroy", "on_enable", "on_disable", "on_awake",
        "on_collision", "on_collision_enter", "on_collision_exit", "on_trigger_enter", "on_trigger_exit", "on_message",
        "start", "update", "fixed_update", "late_update", "awake", "Start", "Update", "FixedUpdate", "LateUpdate", "Awake",
        "OnStart", "OnUpdate", "OnDestroy", "OnCollisionEnter", "OnTriggerEnter"};
    // Words a line may start with at the top level and still not be a statement that runs.
    static const std::set<std::string> kDeclare = {
        "var", "let", "const", "function", "async", "class", "struct", "enum", "event", "import", "module", "using", "export",
        "public", "private", "protected", "static", "interface", "type", "extern", "namespace", "@", "else", "}"};
    static const std::set<std::string> kRuns = {"for", "while", "if", "do", "return", "foreach", "switch", "try", "await", "emit"};
    const std::vector<char> mask = CodeMaskFor(language, text);
    bool hasMain = false, hasGame = false, usesApi = false, topStatement = false;
    int depth = 0;
    std::size_t i = 0;
    while (i < text.size()) {
        // one line, its comments and strings blanked
        const std::size_t end = std::min(text.find('\n', i), text.size());
        std::string code;
        for (std::size_t k = i; k < end; ++k) code += (k < mask.size() && mask[k]) ? text[k] : ' ';
        const int lineDepth = depth;
        for (char c : code) { if (c == '{') ++depth; else if (c == '}') depth = std::max(0, depth - 1); }
        if (code.find("Okay.") != std::string::npos) usesApi = true;
        // the words of the line
        std::vector<std::string> words;
        for (std::size_t k = 0; k < code.size();) {
            if (std::isalnum((unsigned char)code[k]) || code[k] == '_') {
                std::size_t e = k;
                while (e < code.size() && (std::isalnum((unsigned char)code[e]) || code[e] == '_')) ++e;
                words.push_back(code.substr(k, e - k));
                k = e;
            } else ++k;
        }
        for (std::size_t w = 0; w + 1 < words.size(); ++w)
            if (words[w] == "function") {
                if (kGame.count(words[w + 1])) hasGame = true;
                if (words[w + 1] == "main" && lineDepth == 0) hasMain = true;
            }
        // a module's `void main() {` / `int main() {`: a type word, then main and its brackets, at the top level
        if (lineDepth == 0 && words.size() >= 2 && words[1] == "main" && words[0] != "function" && kDeclare.count(words[0]) == 0) {
            const std::size_t at = code.find("main");
            const std::size_t after = at == std::string::npos ? std::string::npos : code.find_first_not_of(" \t", at + 4);
            if (after != std::string::npos && code[after] == '(' && code.find('{') != std::string::npos) hasMain = true;
        }
        const std::size_t first = code.find_first_not_of(" \t\r");
        if (lineDepth == 0 && first != std::string::npos && !words.empty() && code.compare(first, words[0].size(), words[0]) == 0 &&
            !kDeclare.count(words[0])) {
            // a top-level line that does something: a call (print(...), Console.write(...)), or a loop or a branch
            const std::size_t after = code.find_first_not_of(" \t", first + words[0].size());
            const char next = after == std::string::npos ? '\0' : code[after];
            if (kRuns.count(words[0]) || next == '(' || (next == '.' && words[0] != "Okay")) topStatement = true;
        }
        i = end + 1;
    }
    if (!ModuleNameOf(text).empty()) return hasMain ? RunKind::Program : RunKind::Module;   // the compiler's own rule
    if (hasGame || usesApi) return RunKind::GameScript;
    if (hasMain || topStatement) return RunKind::Program;
    return RunKind::GameScript;
}

std::string ModuleNameOf(const std::string& text) {
    // the first word of code (comments and blank lines skipped) is `module`, and a name follows on the same line
    const std::vector<char> mask = CodeMaskFor("okayscript", text);
    std::size_t i = 0;
    auto isCode = [&](std::size_t k) { return k < mask.size() && mask[k]; };
    while (i < text.size() && (!isCode(i) || std::isspace((unsigned char)text[i]))) ++i;
    if (text.compare(i, 6, "module") != 0) return std::string();
    std::size_t k = i + 6;
    if (k < text.size() && (std::isalnum((unsigned char)text[k]) || text[k] == '_')) return std::string();   // `modules = 1`
    while (k < text.size() && (text[k] == ' ' || text[k] == '\t')) ++k;
    const std::size_t a = k;
    while (k < text.size() && isCode(k) && (std::isalnum((unsigned char)text[k]) || text[k] == '_' || text[k] == '.')) ++k;
    if (k == a || std::isdigit((unsigned char)text[a])) return std::string();
    return text.substr(a, k - a);
}

std::string CompiledStarter(RunKind kind, const std::string& name) {
    const std::string n = name.empty() ? std::string("Main") : name;
    if (kind == RunKind::Module)
        return "module " + n + "\n\n"
               "// An OkayScript module: code that programs use after `import " + n + "`. It has no main, so it is not run:\n"
               "// Run checks it for mistakes and Run > Build makes its object file.\n\n"
               "// The sum of a and b.\n"
               "public function Add(long a, long b) -> long {\n"
               "    return a + b\n"
               "}\n";
    return "module " + n + "\n\n"
           "// An OkayScript program: the okayscript command compiles it into a program of its own. Run (F5) builds and runs it.\n"
           "function main() {\n"
           "    print(\"Hello from " + n + "!\")\n"
           "}\n";
}

std::vector<std::string> CompilerArguments(RunKind kind, CompilerAction action, const std::string& file,
                                           const std::vector<std::string>& extra) {
    std::vector<std::string> out;
    switch (kind) {
        case RunKind::Program:
            out = {action == CompilerAction::Run ? "run" : action == CompilerAction::Check ? "check" : "build", file};
            break;
        case RunKind::ScriptVm:
            out = {action == CompilerAction::Run ? "script" : action == CompilerAction::Check ? "check" : "build", file};
            break;
        case RunKind::Module:   // no main: it is checked or made into an object file, never run
            out = {action == CompilerAction::Build ? "build" : "check", file, "--emit", "obj"};
            return out;
        default:
            return out;
    }
    if (action == CompilerAction::Run) out.insert(out.end(), extra.begin(), extra.end());
    return out;
}

const char* RunVerb(RunKind kind) { return kind == RunKind::Module ? "Check" : "Run"; }

CompilerLookup FindOkayScriptCompiler(const std::string& setting, const std::string& exeFolder) {
#if defined(_WIN32)
    const std::string name = "okayscript.exe";
#else
    const std::string name = "okayscript";
#endif
    CompilerLookup r;
    auto tryPath = [&](const fs::path& p) {
        const std::string s = p.u8string();
        r.looked.push_back(s);
        std::error_code ec;
        if (fs::is_regular_file(p, ec)) { r.path = s; return true; }
        return false;
    };
    if (!setting.empty()) {
        std::error_code ec;
        const fs::path p = fs::u8path(setting);
        if (tryPath(fs::is_directory(p, ec) ? p / name : p)) return r;
    }
    if (!exeFolder.empty()) {
        if (tryPath(fs::u8path(exeFolder) / name)) return r;
        if (tryPath(fs::u8path(exeFolder) / "Tools" / name)) return r;
    }
    for (const std::string& dir : okayproc::PathFolders())
        if (tryPath(fs::u8path(dir) / name)) return r;
    return r;
}

bool ParseOutputPlace(const std::string& text, OutputPlace& out) {
    for (std::size_t p = text.find(':'); p != std::string::npos; p = text.find(':', p + 1)) {
        std::size_t k = p + 1;
        int line = 0;
        while (k < text.size() && std::isdigit((unsigned char)text[k]) && line < 100000000) line = line * 10 + (text[k++] - '0');
        if (k == p + 1 || line <= 0) continue;
        int col = 0;
        if (k + 1 < text.size() && text[k] == ':' && std::isdigit((unsigned char)text[k + 1])) {
            ++k;
            while (k < text.size() && std::isdigit((unsigned char)text[k]) && col < 100000000) col = col * 10 + (text[k++] - '0');
        }
        if (k < text.size() && text[k] != ':' && text[k] != ')' && text[k] != ' ' && text[k] != ',') continue;
        // the file: from the last '(' before it (a panic's "at main (file:7:15)"), else from the line's first non-space
        std::size_t start = text.rfind('(', p);
        start = start == std::string::npos ? text.find_first_not_of(" \t") : start + 1;
        if (start >= p) continue;
        std::string file = text.substr(start, p - start);
        if (file.rfind("at ", 0) == 0) file = file.substr(3);
        const std::size_t dot = file.find_last_of('.');
        if (file.empty() || dot == std::string::npos || dot + 1 >= file.size() || file.find_first_of("<>|\"*?") != std::string::npos) continue;
        out.file = file;
        out.line = line;
        out.col = col;
        return true;
    }
    return false;
}

std::vector<std::string> SplitRunArguments(const std::string& text) {   // dup-allow: quote-aware argument splitting, not a plain Split
    std::vector<std::string> out;
    std::string cur;
    bool quoted = false, any = false;
    for (char c : text) {
        if (c == '"') { quoted = !quoted; any = true; continue; }
        if (!quoted && (c == ' ' || c == '\t')) {
            if (any) out.push_back(cur);
            cur.clear();
            any = false;
            continue;
        }
        cur += c;
        any = true;
    }
    if (any) out.push_back(cur);
    return out;
}

} // namespace scriptide
