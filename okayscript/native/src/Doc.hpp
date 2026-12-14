#pragma once
// `okayscript doc <files or folders> [-o <folder>]`: internal reference pages (Markdown) of OkayScript module files,
// from the `///` comments on their public declarations (design note 114, the tools table of design note 10; CLAUDE.md
// rule 5: for our own use, plain pages, no website). Our own design and code.
//
// In plain words:
//   - each module file named (a folder: every .okay file under it) is checked as `okayscript check --emit obj` checks
//     it, so a page is only written for code that compiles; a program file (no `module` line) has nothing public and is
//     left out
//   - a doc comment is the run of lines starting with `///` right above a declaration (its attributes may stand
//     between); `//` comments are not doc comments. The lines right above the `module` line describe the module
//   - one page per module: its public types (structs and classes with their public fields, properties and methods;
//     enums with their cases; interfaces with their methods), public constants and module variables, and public
//     functions, each with its declaration as the compiler sees it (the language server's hover text, DeclText.hpp;
//     a constant's value and a variable's type worked out by the checker) and its doc comment; in written order
//     within each group. A public declaration with no doc comment is listed too
//   - with -o, the pages are written to that folder as <module name>.md; without it, they go to standard output
//   - exit 0 done, 2 a file has a mistake (the other files are still done), 64 usage, 66 a file can't be read,
//     73 a page can't be written

namespace okayscript {
namespace native {

int DocCommand(int argc, char** argv);

}  // namespace native
}  // namespace okayscript
