#pragma once
// The module-file parser: the tokens of OkayScript's own lexer (okayscript/src/Lexer.cpp, called) to a
// ModuleFile (ModuleAst.hpp). Grammar: design note 1.4, the part stage 2 accepts (docs/scripting/
// okayscript_native_reference.md). Throws CompileError (Diag.hpp) at the first mistake. Our own code.
//
// Known duplicate (CLAUDE.md rule 19c, listed in docs/engine/shared_code.md): this is a second parser beside
// okayscript/src/Parser.cpp, for the module grammar only. Design note 6.1 puts the module grammar inside that one
// parser; open PR #1517 rewrites Parser.cpp, so this one waits here and folds into it after #1517 merges.
// dup-allow: the module grammar waits outside okayscript/src/Parser.cpp until PR #1517 merges (design note 6.1)
#include "Diag.hpp"
#include "ModuleAst.hpp"
#include "okayscript/Token.hpp"

#include <map>
#include <string>
#include <vector>

namespace okayscript {
namespace native {

// The tokens of one module file: okayscript/src/Lexer.cpp's, then the module lexer's fixes (range dots, hex, binary and
// exponent literals, character literals, escapes). Throws CompileError OS1001 at the first mistake. ParseModule reads
// these; the OkayScript port of the lexer (okayscript/native/selfhost/lexer.okay, design note 27) is compared with them.
std::vector<Token> LexModule(const std::string& source);

// Lex and parse one module file. `path` is only for the tree (messages are printed by the driver).
// The build constants a `when` block tests (design note 23.4, 48): what the program is built for. The language server
// parses with the defaults (a Linux x86-64 debug build).
struct BuildConstants {
    std::string os = "linux";  // linux, windows
    std::string arch = "x64";  // x64, arm64
    bool release = false;      // `okayscript build --release`
    bool panicHook = false;    // `okayscript build --emit obj --panic-hook`: the host program handles panics (design note 58)
    bool object = false;       // `--emit obj` or `--emit runtime`: linked into a C or C++ program, whose C library owns
                               // the threads and the thread pointer (design note 96)
    bool freestanding = false;  // `--freestanding` (design note 123): no operating system layer
    bool hosted = false;        // a linux-x64 program that loads libraries (okay.dylib, design note 60): it starts
                                // through the C library, which owns the threads (okay.thread starts them with it)
    // `-D NAME=VALUE` (design note 157; C-8): each sets the program file's top-level `const NAME` to VALUE (a bool, a
    // number or text); a `const bool` set this way, or written in the file, is a build flag `when` can test.
    std::map<std::string, std::string> flags;
};

// What the file is to the program (design note 65). Module: a module file (`module name`, declarations only; the
// prelude). Program: the file given to build/run/check: without a `module` line it is a program file, whose top-level
// statements run in written order as a `main` the parser makes; with one it is a module file that has `function main()`.
// Import: a file another file imports as `importedAs`: it must start with `module`, so it never runs statements.
enum class FileRole { Module, Program, Import };

// `more` (design note 117): with a list, the parser goes on after a mistake at the next top-level declaration; the
// file's first mistake is still what is thrown, and the list gets the later ones, in file order.
ModuleFile ParseModule(const std::string& source, const std::string& path, const BuildConstants& build = BuildConstants(),
                       FileRole role = FileRole::Module, const std::string& importedAs = std::string(),
                       std::vector<CompileError>* more = nullptr);

// True when the source's first token is `module` followed by a name on the same line (design note 1.1: a script
// whose first line is `module = 5` stays a script). False also when the lexer refuses the source.
bool IsModuleSource(const std::string& source);

}  // namespace native
}  // namespace okayscript
