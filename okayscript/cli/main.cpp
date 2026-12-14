// okayscript: run an OkayScript program from the command line. Links only okayscript_lang (never the engine).
//
//   okayscript file.okay [args...]    run the file's top level, then main() if it defines one
//   okayscript file.okbc [args...]    the same from a precompiled bytecode file (checked before it runs)
//   okayscript -- file.okay [args...] the same, for a file name that starts with '-'
//   okayscript -e "code" [args...]    run code given on the command line
//   okayscript --compile file.okay [-o file.okbc]   compile to a bytecode file (default: the same name, .okbc)
//   okayscript --verify file.okbc     read and check a bytecode file without running it; print what it holds
//   okayscript --disasm file          list the instructions of a source or bytecode file
//   okayscript migrate <project folder> [--apply] [--check] [--diff] ...   upgrade a project's OkayScript to today's syntax
//                                     (a dry-run report unless --apply; a backup first; okayscript/src/Migrate.cpp)
//   okayscript --repl [limits]        an interactive prompt: each line (or block) runs as it is typed, and an
//                                     expression's value is printed; the globals and functions stay (RunRepl below)
//   okayscript --version | --help
// Limits, before the file: --max-instructions N, --max-memory N (bytes; K, M or G after the number), --max-depth N.
// --debug before the file: a debugger prompt on stderr, commands read from stdin (`help` lists them); it stops at the
// first statement, at breakpoints and at an error nothing catches.
//
// The extra arguments are the global list `args` (and main's first parameter, when it has one).
// Exit codes: 0 success, 1 runtime error (also out of memory and a limit), 2 syntax error or a bytecode file that
// can't be read, 64 usage error, 66 unreadable file, 73 the output file can't be written; exit(n) in a script ends
// with n (0..255), `return n` at the top level with its low eight bits (as natively, design note 191). Errors go to stderr as "file:line: message"; for a bytecode file, the file is the source it was
// compiled from.
#include "okayscript/OkayScript.hpp"
#include "okayscript/Bytecode.hpp"
#include "okayscript/Parser.hpp"
#include "okayscript/Debug.hpp"
#include "okayscript/Migrate.hpp"
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <new>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

// ---- The memory meter for --max-memory: every allocation of this program, counted ----
// Each block gets a 16-byte header holding its size, so a free knows what to take off. Written for this program.
namespace {
std::atomic<std::size_t> g_heapInUse{0};
constexpr std::size_t kHeader = 16;
void* CountedAlloc(std::size_t n) {
    if (n > (std::size_t)-1 - kHeader) return nullptr;
    unsigned char* p = static_cast<unsigned char*>(std::malloc(n + kHeader));
    if (!p) return nullptr;
    *reinterpret_cast<std::size_t*>(p) = n;
    g_heapInUse.fetch_add(n, std::memory_order_relaxed);
    return p + kHeader;
}
void CountedFree(void* q) {
    if (!q) return;
    unsigned char* p = static_cast<unsigned char*>(q) - kHeader;
    g_heapInUse.fetch_sub(*reinterpret_cast<std::size_t*>(p), std::memory_order_relaxed);
    std::free(p);
}
std::size_t HeapInUse() { return g_heapInUse.load(std::memory_order_relaxed); }
} // namespace

void* operator new(std::size_t n) {
    if (void* p = CountedAlloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
    if (void* p = CountedAlloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void* operator new(std::size_t n, const std::nothrow_t&) noexcept { return CountedAlloc(n ? n : 1); }   // dup-allow: the CLI's memory meter; it links no test or engine code
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept { return CountedAlloc(n ? n : 1); }
void operator delete(void* p) noexcept { CountedFree(p); }
void operator delete[](void* p) noexcept { CountedFree(p); }
void operator delete(void* p, std::size_t) noexcept { CountedFree(p); }
void operator delete[](void* p, std::size_t) noexcept { CountedFree(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { CountedFree(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { CountedFree(p); }

namespace {

constexpr const char* kVersion = "0.2.0";
constexpr int kUsage = 64;      // EX_USAGE: the command line was wrong
constexpr int kNoInput = 66;    // EX_NOINPUT: the file could not be read
constexpr int kCantCreate = 73; // EX_CANTCREAT: the output file could not be written

void Usage(std::ostream& o) {
    o << "usage: okayscript [script] [limits] <file.okay|file.okbc> [args...]\n"
         "       okayscript [limits] -e \"code\" [args...]\n"
         "       okayscript --compile <file.okay> [-o <file.okbc>]\n"
         "       okayscript --verify <file.okbc>\n"
         "       okayscript --disasm <file.okay|file.okbc>\n"
         "       okayscript --repl [limits]   an interactive prompt (:help lists its commands)\n"
         "       okayscript migrate <project folder> [--apply] [--check] [--diff]   (okayscript migrate --help)\n"
         "       okayscript --version\n"
         "Runs the program's top level, then main() if it is defined.\n"
         "Limits: --max-instructions N, --max-memory N[K|M|G], --max-depth N.\n"
         "--debug: stop at the first statement and take debugger commands from stdin (help lists them).\n"
         "-D NAME=VALUE (or -D NAME, meaning true): the program file's top-level `const NAME` takes VALUE (a build flag).\n"
         "Exit codes: 0 ok, 1 runtime error, 2 syntax error or unreadable bytecode, 64 usage error, 66 unreadable file;\n"
         "exit(n) or `return n` at the top level ends with n.\n";
}

bool ReadFile(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

// import "x.okay": found next to the file that imports it (the working folder for -e), read whole. A module may be a
// bytecode file too (it is recognised by its first bytes).
// The library search path, OKAYSCRIPT_PATH: folders separated by ':' (';' on Windows). An entry `name=folder` holds the
// files of `import "name/..."`; a plain folder is searched for any relative import. The native compiler reads the same
// variable (okayscript/native/src/Project.cpp), and `okayscript script` in a project sets it to the project's folders.
std::vector<std::pair<std::string, std::string>> LibraryPath() {
    std::vector<std::pair<std::string, std::string>> out;
    const char* env = std::getenv("OKAYSCRIPT_PATH");
    if (!env) return out;
#ifdef _WIN32
    const char sep = ';';
#else
    const char sep = ':';
#endif
    std::stringstream ss(env);
    std::string item;
    while (std::getline(ss, item, sep)) {
        if (item.empty()) continue;
        const std::size_t eq = item.find('=');
        if (eq != std::string::npos && eq > 0 && item.find_first_of("/\\") > eq) out.push_back({item.substr(0, eq), item.substr(eq + 1)});
        else out.push_back({std::string(), item});
    }
    return out;
}

bool LoadModule(const std::string& path, const std::string& from, std::string& resolved, std::string& source,
                std::string& error) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path p(path);
    const bool relative = p.is_relative();
    if (relative && !from.empty() && from != "-e") p = fs::path(from).parent_path() / p;
    fs::path canon = fs::weakly_canonical(p, ec);
    resolved = (ec ? p : canon).generic_string();
    if (ReadFile(resolved, source)) return true;
    // not beside the importing file: the library search path
    if (relative)
        for (const auto& entry : LibraryPath()) {
            fs::path q;
            if (entry.first.empty()) {
                q = fs::path(entry.second) / path;
            } else {
                const std::string prefix = entry.first + "/";
                if (path.compare(0, prefix.size(), prefix) != 0) continue;
                q = fs::path(entry.second) / path.substr(prefix.size());
            }
            fs::path c = fs::weakly_canonical(q, ec);
            const std::string r = (ec ? q : c).generic_string();
            if (ReadFile(r, source)) {
                resolved = r;
                return true;
            }
        }
    error = "can't read '" + p.generic_string() + "'" + (relative && std::getenv("OKAYSCRIPT_PATH") ? " (nor on OKAYSCRIPT_PATH)" : "");
    return false;
}

struct Options {
    long long maxInstructions = 0;
    std::size_t maxMemory = 0;
    int maxDepth = 0;
    bool debug = false;
};

// ---- --debug: a line debugger on the terminal ----
std::string Shown(okayscript::Runtime& rt, const okayscript::Value& v) {
    std::string t = rt.Text(v);
    if (v.IsString()) t = "\"" + t + "\"";
    return t;
}
void DebugPrompt(okayscript::LineDebugger& dbg, okayscript::Runtime& rt, const char* why, int line,
                 const std::string& message) {
    std::ostream& o = std::cerr;
    std::cout.flush();
    o << "[debug] stopped (" << why << ") at line " << line;
    if (!message.empty()) o << ": " << message;
    o << "\n";
    int frame = 0;
    std::string cmd;
    for (;;) {
        o << "(okdb) " << std::flush;
        if (!std::getline(std::cin, cmd)) { dbg.breakpoints.clear(); dbg.RequestStep(okayscript::DebugStep::None); return; }
        std::istringstream in(cmd);
        std::string w;
        in >> w;
        if (w.empty()) continue;
        if (w == "c" || w == "continue") { dbg.RequestStep(okayscript::DebugStep::None); return; }
        if (w == "s" || w == "step") { dbg.RequestStep(okayscript::DebugStep::Into); return; }
        if (w == "n" || w == "next") { dbg.RequestStep(okayscript::DebugStep::Over); return; }
        if (w == "o" || w == "out") { dbg.RequestStep(okayscript::DebugStep::Out); return; }
        if (w == "q" || w == "quit") throw okayscript::ExitRequest{1};
        if (w == "b" || w == "break" || w == "d" || w == "delete") {
            int n = 0;
            if (!(in >> n) || n <= 0) { o << "give a line number\n"; continue; }
            if (w[0] == 'b') dbg.breakpoints.insert(n); else dbg.breakpoints.erase(n);
            o << (w[0] == 'b' ? "breakpoint at line " : "no breakpoint at line ") << n << "\n";
            continue;
        }
        if (w == "bt" || w == "stack") {
            const auto st = rt.DebugStack();
            for (std::size_t i = 0; i < st.size(); ++i)
                o << (i == (std::size_t)frame ? "* " : "  ") << "#" << i << " " << st[i].function << " line " << st[i].line << "\n";
            continue;
        }
        if (w == "f" || w == "frame") {
            int n = 0;
            if (!(in >> n) || n < 0 || n >= (int)rt.DebugStack().size()) { o << "no such frame\n"; continue; }
            frame = n;
            o << "frame " << n << "\n";
            continue;
        }
        if (w == "l" || w == "locals" || w == "g" || w == "globals") {
            const auto vars = w[0] == 'l' ? rt.DebugLocals(frame) : rt.DebugGlobals();
            if (vars.empty()) o << "(none)\n";
            for (const auto& kv : vars) o << kv.first << " = " << Shown(rt, kv.second) << "\n";
            continue;
        }
        if (w == "p" || w == "print") {
            std::string expr;
            std::getline(in, expr);
            okayscript::Value v;
            std::string err;
            if (rt.DebugEvaluate(expr, frame, v, err)) o << Shown(rt, v) << "\n";
            else o << "can't work that out: " << err << "\n";
            continue;
        }
        o << "commands: c(ontinue) s(tep into) n(ext: step over) o(ut) b(reak) N  d(elete) N  bt  f(rame) N  l(ocals)  "
             "g(lobals)  p(rint) <expression>  q(uit)\n";
    }
}

/// `file` is where the program came from (imports are found next to it); `shown` names it in error messages.
// The interpreter as the command line runs programs: the standard and system libraries, file imports, the typed
// number model, the limits asked for, and the program's arguments.
void SetUp(okayscript::Interpreter& in, const std::vector<std::string>& extra, const std::string& shown, const Options& opt,
           okayscript::Value& args) {
    okayscript::InstallStandardLibrary(in);
    okayscript::InstallSystemLibrary(in);   // files, sleep and env: the CLI's only (Stdlib.hpp)
    in.SetModuleLoader(LoadModule);
    in.GetLimits().maxLoopIterations = 0;   // a program may loop as long as it likes; recursion stays capped
    in.GetLimits().unknownNamesAreErrors = true;   // a name nothing declared is an error, as natively (OS2001)
    in.GetLimits().nativeNumbers = true;   // the typed number model: the native compiler's numbers (LANGUAGE_COMPLETENESS U-1)
    if (opt.maxInstructions > 0) in.GetLimits().maxInstructions = opt.maxInstructions;
    if (opt.maxMemory > 0) { in.GetLimits().maxMemoryBytes = opt.maxMemory; in.GetLimits().memoryMeter = HeapInUse; }
    if (opt.maxDepth > 0) in.GetLimits().maxCallDepth = opt.maxDepth;
    args = okayscript::Value::MakeArray();
    for (const std::string& a : extra) args.AsArray()->push_back(okayscript::Value{a});
    in.SetGlobal("args", args);
    in.SetGlobal("__program", okayscript::Value{shown});   // os.Args()[0] (StdlibSystem.cpp)
}

int RunProgram(const std::string& source, const std::string& file, const std::string& shown,
               const std::vector<std::string>& extra, const Options& opt) {
    okayscript::Interpreter in;
    okayscript::Value args;
    SetUp(in, extra, shown, opt, args);
    okayscript::detail::TypedNumbersScope typed(true);   // also for the tasks RunTasks runs after Run
    okayscript::LineDebugger dbg;
    if (opt.debug) {
        dbg.onStop = [&dbg](okayscript::Runtime& rt, const char* why, int line, const std::string& msg) {
            DebugPrompt(dbg, rt, why, line, msg);
        };
        dbg.RequestPause();   // stop at the first statement
        in.Rt().debug = &dbg;
    }
    try {
        in.Run(source, file);
        int code = 0;
        if (in.TopReturned(code)) {   // `return n` at the top level is the exit code, as natively (design note 191)
            std::cout.flush();
            return code;
        }
        int mainCode = 0;
        if (in.HasFunction("main")) {
            std::vector<okayscript::Value> mainArgs;
            if (!in.FunctionParams("main").empty()) mainArgs.push_back(args);
            const okayscript::Value r = in.Call("main", mainArgs);
            // `function main() -> int`: its result is the exit code, as natively (design note 242)
            if (const std::int64_t* n = r.IntPtr()) mainCode = (int)(*n & 255);
        }
        in.RunTasks(true);   // the program ends once its tasks and delays have (design note 73)
        if (mainCode != 0) {
            std::cout.flush();
            return mainCode;
        }
    } catch (const okayscript::ExitRequest& e) {
        std::cout.flush();
        return e.code;
    } catch (const okayscript::PanicError& e) {   // as a native program: "panic: ...", the place, exit code 70
        std::cout.flush();
        std::cerr << "panic: " << e.what() << "\n  at " << shown;
        if (e.line > 0) std::cerr << ":" << e.line << (e.column > 0 ? ":" + std::to_string(e.column) : std::string());
        std::cerr << "\n";
        return 70;
    } catch (const okayscript::BytecodeError& e) {   // the file itself can't be read: name the file, not its source
        std::cout.flush();
        std::cerr << okayscript::FormatError(file, e) << "\n";
        return 2;
    } catch (const okayscript::SyntaxError& e) {
        std::cout.flush();
        std::cerr << okayscript::FormatError(shown, e) << "\n";
        return 2;
    } catch (const okayscript::ScriptError& e) {
        std::cout.flush();
        std::cerr << okayscript::FormatError(shown, e) << "\n";
        return 1;
    } catch (const std::bad_alloc&) {
        std::cout.flush();
        std::cerr << shown << ": out of memory\n";
        return 1;
    } catch (const std::exception& e) {
        std::cout.flush();
        std::cerr << shown << ": " << e.what() << "\n";
        return 1;
    }
    std::cout.flush();
    return 0;
}

// ---- --repl: the interactive prompt ----
// How far a piece of code is from complete: the brackets ( [ { still open, outside strings and // comments. A line that
// leaves one open is continued on the next.
int OpenBrackets(const std::string& code) {
    int depth = 0;
    char quote = 0;
    for (std::size_t i = 0; i < code.size(); ++i) {
        const char c = code[i];
        if (quote) {
            if (c == '\\') ++i;
            else if (c == quote) quote = 0;
            continue;
        }
        if (c == '"' || c == '\'') quote = c;
        else if (c == '/' && i + 1 < code.size() && code[i + 1] == '/') {
            while (i < code.size() && code[i] != '\n') ++i;
        } else if (c == '(' || c == '[' || c == '{') ++depth;
        else if (c == ')' || c == ']' || c == '}') --depth;
    }
    return depth;
}

// Reads code from standard input and runs each complete piece in one interpreter, so variables, functions and imports
// stay from one piece to the next. A piece that is an expression has its value printed (text in quotes). A mistake
// prints its message and the prompt comes back. The prompts ("> ", and "... " while brackets are open) are written
// only when standard input is a terminal. Exit code: 0 at the end of the input or :quit, or exit(n)'s n.
int RunRepl(const Options& opt) {
    okayscript::Interpreter in;
    okayscript::Value args;
    SetUp(in, {}, "repl", opt, args);
    okayscript::detail::TypedNumbersScope typed(true);
#ifdef _WIN32
    const bool terminal = _isatty(_fileno(stdin)) != 0;
#else
    const bool terminal = isatty(0) != 0;
#endif
    if (terminal)
        std::cout << "OkayScript " << kVersion << " (the script VM). :help for commands, :quit or end of input to leave.\n";
    std::string code, line;
    int piece = 0;
    while (true) {
        if (terminal) std::cout << (code.empty() ? "> " : "... ") << std::flush;
        if (!std::getline(std::cin, line)) break;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (code.empty()) {
            const std::string t = line.substr(0, line.find_last_not_of(" \t") + 1);
            if (t == ":quit" || t == ":q") break;
            if (t == ":help") {
                std::cout << "Type OkayScript; a line with an open bracket continues on the next. An expression's value is\n"
                             "printed. Variables, functions and imports stay until :reset.\n"
                             "  :reset  start again with nothing defined\n  :quit   leave (so does the end of the input)\n";
                continue;
            }
            if (t == ":reset") {
                return RunRepl(opt);
            }
            if (t.empty()) continue;
        }
        code += line + "\n";
        if (OpenBrackets(code) > 0) continue;
        const std::string name = "repl" + std::to_string(++piece);
        try {
            bool value = false;
            try {
                // an expression: its value kept in a variable of the session's own, then printed
                in.Run("var __repl_value = (" + code + ")", name);
                value = true;
            } catch (const okayscript::SyntaxError&) {
                in.Run(code, name);   // not an expression: a statement, a declaration, a function...
            }
            in.RunTasks(true);
            if (value) {
                okayscript::Value v = in.GetGlobal("__repl_value");
                // A call that gives nothing leaves the VM's old untyped 0, which no value of the typed number model is.
                if (!v.NumberPtr()) std::cout << (v.IsString() ? "\"" + in.Rt().Text(v) + "\"" : in.Rt().Text(v)) << "\n";
            }
        } catch (const okayscript::ExitRequest& e) {
            std::cout.flush();
            return e.code;
        } catch (const okayscript::PanicError& e) {
            std::cout.flush();
            std::cerr << "panic: " << e.what() << "\n";
        } catch (const okayscript::ScriptError& e) {
            // the line within the piece when it has more than one; no column (an expression ran inside a wrapper)
            std::cout.flush();
            std::cerr << "error";
            if (e.line > 0 && code.find('\n') + 1 < code.size()) std::cerr << " (line " << e.line << ")";
            std::cerr << ": " << e.what() << "\n";
        } catch (const std::bad_alloc&) {
            std::cerr << "out of memory\n";
        } catch (const std::exception& e) {
            std::cerr << e.what() << "\n";
        }
        std::cout.flush();
        code.clear();
    }
    std::cout.flush();
    return 0;
}

int Compile(const std::string& path, std::string outPath) {
    std::string source;
    if (!ReadFile(path, source)) { std::cerr << "okayscript: can't read '" << path << "'\n"; return kNoInput; }
    if (outPath.empty()) outPath = std::filesystem::path(path).replace_extension(".okbc").generic_string();
    std::string bytes;
    try {
        okayscript::detail::TypedNumbersScope typed(true);   // compiled for the typed number model, as `script` runs it
        okayscript::Program prog;
        okayscript::ParseSource(source, prog);
        bytes = okayscript::WriteBytecode(prog, path);
    } catch (const okayscript::ScriptError& e) {
        std::cerr << okayscript::FormatError(path, e) << "\n";
        return 2;
    }
    std::ofstream f(outPath, std::ios::binary);
    if (!f || !f.write(bytes.data(), (std::streamsize)bytes.size())) {
        std::cerr << "okayscript: can't write '" << outPath << "'\n";
        return kCantCreate;
    }
    std::cout << "okayscript: compiled " << path << " to " << outPath << " (" << bytes.size() << " bytes, bytecode format "
              << okayscript::kBytecodeFormatMajor << "." << okayscript::kBytecodeFormatMinor << ")\n";
    return 0;
}

int Verify(const std::string& path) {
    std::string bytes;
    if (!ReadFile(path, bytes)) { std::cerr << "okayscript: can't read '" << path << "'\n"; return kNoInput; }
    okayscript::Program prog;
    okayscript::BytecodeInfo info;
    try {
        okayscript::ReadBytecode(bytes, prog, &info);
    } catch (const okayscript::ScriptError& e) {
        std::cerr << okayscript::FormatError(path, e) << "\n";
        return 2;
    }
    std::cout << path << ": ok, bytecode format " << info.formatMajor << "." << info.formatMinor << ", language "
              << info.languageVersion << ", compiled from " << (info.sourceName.empty() ? "?" : info.sourceName) << "\n"
              << "  " << info.bytes << " bytes, " << info.chunks << " chunks, " << info.instructions << " instructions, "
              << info.functions << " functions, " << info.classes << " classes, " << info.lambdas << " lambdas"
              << (info.valueKind == 2 ? ", uses the typed number model" : info.valueKind ? ", uses 64-bit whole numbers" : "")
              << "\n";
    return 0;
}

void ListChunk(std::ostream& o, const std::string& title, const okayscript::ChunkPtr& c) {
    if (!c) return;
    o << "== " << title << " (stack " << c->maxStack << ", slots " << c->slotNames.size() << ")\n"
      << okayscript::Disassemble(*c);
    for (std::size_t i = 0; i < c->lambdas.size(); ++i) {
        const auto& l = c->lambdas[i];
        for (std::size_t d = 0; d < l->defaults.size(); ++d)
            ListChunk(o, title + " / lambda " + std::to_string(i) + " default " + std::to_string(d), l->defaults[d]);
        ListChunk(o, title + " / lambda " + std::to_string(i), l->body);
    }
}
void ListFunction(std::ostream& o, const std::string& title, const okayscript::FunctionDecl& fn) {
    for (std::size_t d = 0; d < fn.defaultCode.size(); ++d) ListChunk(o, title + " default " + std::to_string(d), fn.defaultCode[d]);
    ListChunk(o, title, fn.code);
}

int Disasm(const std::string& path) {
    std::string text;
    if (!ReadFile(path, text)) { std::cerr << "okayscript: can't read '" << path << "'\n"; return kNoInput; }
    okayscript::Program prog;
    try {
        okayscript::detail::TypedNumbersScope typed(true);
        okayscript::LoadProgram(text, prog);
        okayscript::CompileProgram(prog);
    } catch (const okayscript::ScriptError& e) {
        std::cerr << okayscript::FormatError(path, e) << "\n";
        return 2;
    }
    std::ostringstream o;
    ListChunk(o, "top level", prog.topCode);
    std::vector<std::string> names;
    for (const auto& kv : prog.functions) names.push_back(kv.first);
    std::sort(names.begin(), names.end());
    for (const std::string& n : names) ListFunction(o, "function " + n, prog.functions.at(n));
    std::vector<std::string> classes;
    for (const auto& kv : prog.classes) classes.push_back(kv.first);
    std::sort(classes.begin(), classes.end());
    for (const std::string& cn : classes) {
        const okayscript::UserClass& k = prog.classes.at(cn);
        for (const auto& f : k.fields) ListChunk(o, "class " + cn + " field " + f.name, f.initCode);
        for (const auto& f : k.staticFields) ListChunk(o, "class " + cn + " static field " + f.name, f.initCode);
        for (const auto& m : k.methods) ListFunction(o, "class " + cn + " method " + m.first, m.second.decl);
        for (const auto& m : k.ctors) ListFunction(o, "class " + cn + " constructor/" + std::to_string(m.first), m.second.decl);
        for (const auto& m : k.staticMethods) ListFunction(o, "class " + cn + " static " + m.first, m.second.decl);
    }
    std::cout << o.str();
    return 0;
}

/// A whole number for a limit; K, M or G after it multiply by 1024 each.
bool ParseCount(const std::string& s, long long& out) {
    if (s.empty()) return false;
    std::size_t used = 0;
    long long v = 0;
    try { v = std::stoll(s, &used); } catch (...) { return false; }
    if (v <= 0) return false;
    long long mul = 1;
    if (used + 1 == s.size()) {
        const char u = s[used];
        if (u == 'K' || u == 'k') mul = 1024LL;
        else if (u == 'M' || u == 'm') mul = 1024LL * 1024;
        else if (u == 'G' || u == 'g') mul = 1024LL * 1024 * 1024;
        else return false;
    } else if (used != s.size()) {
        return false;
    }
    if (v > (1LL << 62) / mul) return false;
    out = v * mul;
    return true;
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::string> argsIn(argv + 1, argv + argc);
    if (argsIn.empty()) { Usage(std::cerr); return kUsage; }
    std::size_t at = 0;
    if (argsIn[0] == "migrate") {  // upgrade a project's OkayScript to today's syntax (okayscript/src/Migrate.cpp)
        std::string out, err;
        const int code = okayscript::migrate::RunCommand(std::vector<std::string>(argsIn.begin() + 1, argsIn.end()), out, err);
        std::cout << out;
        std::cerr << err;
        return code;
    }
    if (argsIn[0] == "script") {  // `okayscript script f.okay`: the same as `okayscript f.okay` (design note 65)
        argsIn.erase(argsIn.begin());
        if (argsIn.empty()) { Usage(std::cerr); return kUsage; }
    } else if (argsIn[0] == "build" || argsIn[0] == "run" || argsIn[0] == "check" || argsIn[0] == "lsp") {
        std::cerr << "okayscript: this okayscript has only the script VM, so `" << argsIn[0]
                  << "` is not here: use the okayscript built by okayscript/native/build.sh, or `okayscript script <file>`\n";
        return kUsage;
    }
    const std::string first = argsIn[0];
    if (first == "--help" || first == "-h") { Usage(std::cout); return 0; }
    if (first == "--version") { std::cout << "okayscript " << kVersion << " (bytecode format " << okayscript::kBytecodeFormatMajor
                                          << "." << okayscript::kBytecodeFormatMinor << ")\n"; return 0; }
    if (first == "--compile") {
        if (argsIn.size() == 2) return Compile(argsIn[1], "");
        if (argsIn.size() == 4 && argsIn[2] == "-o") return Compile(argsIn[1], argsIn[3]);
        std::cerr << "okayscript: --compile needs a file (and optionally -o <output>)\n";
        Usage(std::cerr);
        return kUsage;
    }
    if (first == "--verify" || first == "--disasm") {
        if (argsIn.size() != 2) { std::cerr << "okayscript: " << first << " needs one file\n"; Usage(std::cerr); return kUsage; }
        return first == "--verify" ? Verify(argsIn[1]) : Disasm(argsIn[1]);
    }
    Options opt;
    while (at < argsIn.size() && (argsIn[at] == "--max-instructions" || argsIn[at] == "--max-memory" ||
                                  argsIn[at] == "--max-depth" || argsIn[at] == "--debug" ||
                                  argsIn[at].compare(0, 2, "-D") == 0)) {
        const std::string flag = argsIn[at];
        if (flag == "--debug") { opt.debug = true; ++at; continue; }
        if (flag.compare(0, 2, "-D") == 0) {   // `-D NAME=VALUE`: the program file's top-level `const NAME` (note 195)
            if (flag == "-D" && at + 1 >= argsIn.size()) { std::cerr << "okayscript: -D needs NAME=VALUE\n"; Usage(std::cerr); return kUsage; }
            const std::string d = flag == "-D" ? argsIn[at + 1] : flag.substr(2);
            std::string name, value;
            const std::string wrong = okayscript::ReadBuildFlag(d, name, value);
            if (!wrong.empty()) { std::cerr << "okayscript: " << wrong << "\n"; Usage(std::cerr); return kUsage; }
            okayscript::NextProgramBuildFlags()[name] = value;
            at += flag == "-D" ? 2 : 1;
            continue;
        }
        long long n = 0;
        if (at + 1 >= argsIn.size() || !ParseCount(argsIn[at + 1], n) ||
            (flag == "--max-depth" && n > 1000000)) {
            std::cerr << "okayscript: " << flag << " needs a positive number\n";
            Usage(std::cerr);
            return kUsage;
        }
        if (flag == "--max-instructions") opt.maxInstructions = n;
        else if (flag == "--max-memory") opt.maxMemory = (std::size_t)n;
        else opt.maxDepth = (int)n;
        at += 2;
    }
    if (at < argsIn.size() && argsIn[at] == "--repl") {
        if (at + 1 != argsIn.size()) { std::cerr << "okayscript: --repl takes no file (only limits before it)\n"; return kUsage; }
        if (opt.debug) { std::cerr << "okayscript: --debug is for a file\n"; return kUsage; }
        return RunRepl(opt);
    }
    if (at >= argsIn.size()) { Usage(std::cerr); return kUsage; }
    const std::string arg = argsIn[at];
    if (arg == "--") {
        ++at;   // everything after `--` is the file and its arguments, even if it starts with '-'
        if (at >= argsIn.size()) { std::cerr << "okayscript: -- needs a file name\n"; Usage(std::cerr); return kUsage; }
    } else if (arg == "-e") {
        if (at + 1 >= argsIn.size()) { std::cerr << "okayscript: -e needs the code to run\n"; Usage(std::cerr); return kUsage; }
        return RunProgram(argsIn[at + 1], "-e", "-e", std::vector<std::string>(argsIn.begin() + (std::ptrdiff_t)at + 2, argsIn.end()), opt);
    } else if (!arg.empty() && arg[0] == '-') {
        std::cerr << "okayscript: unknown option " << arg << "\n";
        Usage(std::cerr);
        return kUsage;
    }
    const std::string& path = argsIn[at];
    std::string text;
    if (!ReadFile(path, text)) { std::cerr << "okayscript: can't read '" << path << "'\n"; return kNoInput; }
    std::string shown = path;
    if (okayscript::IsBytecode(text)) {
        // Messages name the source the file was compiled from (where the lines are); a damaged file names itself.
        const std::string from = okayscript::BytecodeSourceName(text);
        if (!from.empty()) shown = from;
    }
    return RunProgram(text, path, shown, std::vector<std::string>(argsIn.begin() + (std::ptrdiff_t)at + 1, argsIn.end()), opt);
}
