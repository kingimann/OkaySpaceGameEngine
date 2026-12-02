#pragma once
// Compile errors of the native compiler (design note section 4.3): a code, a line, a column and a short plain message.
// The first error stops the compile; the driver prints it as "file:line:col: error CODE: message" with the source line
// and a caret under the column. Our own code.
#include <stdexcept>
#include <string>

namespace okayscript {
namespace native {

// The codes, one per kind of mistake (also listed in docs/scripting/okayscript_systems_design.md, section 15):
//   OS1001 the lexer refused a character or a string     OS1002 syntax: expected one thing, found another
//   OS1003 not a module file                              OS2001 unknown name
//   OS2002 wrong type                                     OS2003 a number literal does not fit its type
//   OS2004 defined twice                                  OS2005 wrong number of arguments
//   OS2006 a parameter changed                            OS2007 used before set
//   OS2008 missing return                                 OS2009 needs `unsafe`
//   OS2010 struct field missing or unknown                OS2011 not in the language yet (a later stage)
//   OS2012 operator not allowed for these types           OS2013 statement does nothing
//   OS2014 no or wrong `main`                             OS2015 constant division by zero or shift past the width
//   OS2016 conversion not allowed                         OS2017 return value where none is allowed, or missing
//   OS2018 a struct contains itself                       OS2019 not assignable
//   C interop (section 21): OS2040 `extern`/`export` used wrongly (not "C", not a function, a body on an extern)
//   OS2041 a type that cannot cross the C boundary        OS2042 a C symbol name defined twice
struct CompileError : std::runtime_error {
    std::string code;
    int line = 0;
    int col = 0;
    int file = -1;  // index into Program::files when the checker knows it; -1: the file being parsed
    CompileError(std::string c, int ln, int cl, const std::string& msg)
        : std::runtime_error(msg), code(std::move(c)), line(ln), col(cl) {}
};

[[noreturn]] inline void Fail(const char* code, int line, int col, const std::string& msg) {
    throw CompileError(code, line, col, msg);
}

}  // namespace native
}  // namespace okayscript
