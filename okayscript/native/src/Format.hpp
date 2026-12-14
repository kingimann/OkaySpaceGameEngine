#pragma once
// `okayscript fmt`: one standard layout for OkayScript files (design note 66, stage 12 of the roadmap). Written from the
// OkayScript design notes and the lexer's own rules (okayscript/src/Lexer.cpp): our own code, not modelled on any other
// formatter.
//
// The layout, in plain words:
//   - every line is indented 4 spaces per open `{`, `(` or `[` of the lines before it (several opened on one line count
//     once); a line that starts by closing one goes back to the opening line's indent; inside a `switch`, `case` and
//     `default` lines sit one step left of the statements; a line that continues an expression (the line before ends
//     with an operator, or this one starts with one, or with `.`) gets one step more, except inside `( )` and `[ ]`,
//     where the bracket's own step is enough; a line inside `( )` or `[ ]`
//     written further right than that (arguments aligned under the line above) keeps its place
//   - one space around assignments and binary operators, after `,` and `;`, between a keyword and its `(`, before `{`;
//     none inside `( )` and `[ ]`, before `,` `;` `)` `]`, between a name and its call's `(`; a `+ - * &` that starts a
//     value (after an operator, an opening bracket, or the `)` of `if (...)`) keeps its written spacing
//   - `<`, `>`, `.`, `?`, `:`, `++`, `--` and `@` keep the spacing they were written with (a generic's `<` and a
//     comparison look the same to a lexer, and `>>`, `..` and `+%` are tokens side by side)
//   - at most one blank line in a row, none after a line that ends with `{` or before one that starts with `}`; no
//     spaces at the end of a line; Unix line ends; one line end at the end of the file
//   - comments stay where they are (a comment after code keeps the gap it was written with, so aligned comments stay
//     aligned); the inside of a comment or a string that spans lines is never changed
//   - lines are never joined or split, so a statement's line (newlines end statements) never changes
// The result is checked before it is used: the lexer's tokens of the new text must be the same as the old text's (kind,
// text, value, which tokens share a line, and whether the pairs the parser joins, `<<` `>>` `..` `+%` `@name`, touch), else the file is left as it was and
// the reason is given. Formatting twice gives the same text as formatting once.

#include <string>
#include <vector>

namespace okayscript {
namespace native {

struct FormatResult {
    bool ok = false;     // false: `text` is the input unchanged and `why` says why it was not formatted
    std::string text;
    std::string why;
};

FormatResult FormatSource(const std::string& source);

// `okayscript fmt [--check] <files or folders>`: format each .okay file in place (a folder: every .okay file under it).
// --check writes nothing and lists the files that are not formatted; exit 1 when there is one. Exit 0 done, 2 a file
// could not be formatted (the lexer refuses it), 64 usage, 66 a file can't be read, 73 can't be written.
int FormatCommand(int argc, char** argv);

// The .okay files named: a file as it is, a folder as every .okay file under it (sorted; folders starting with '.'
// skipped). Shared by `fmt`, `test` and `doc`.
std::vector<std::string> OkayFilesOf(const std::vector<std::string>& inputs);

// The text without the spaces and tabs around it (and without a '\r' at its end). Shared by `doc` and the project
// files (Project.cpp).
std::string Trimmed(const std::string& s);

}  // namespace native
}  // namespace okayscript
