#pragma once
// Compile errors of the native compiler (design note section 4.3): a code, a line, a column and a short plain message.
// The driver prints each as "file:line:col: error CODE: message" with the source line and a caret under the column.
// Since design note 117 one run reports every independent mistake it can (the parser goes on at the next top-level
// declaration, and since step 13 at the next statement inside a body; the checker at the next statement or
// function), up to kMaxErrorsShown, and the warnings (Warn.hpp,
// OS3xxx). Inside the parser and the checker a mistake is still a thrown CompileError; the places that go on catch it.
// Our own code.
#include <stdexcept>
#include <string>
#include <vector>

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
//   Stages 4 and 5 (section 22): OS2045 Cleanup called by hand    OS2046 Init/Cleanup of the wrong shape
//   OS2048 `ref`/`own` missing or wrong   OS2049 a value lent to change used again in the call   OS2050 `match` misses
//   cases   OS2051 an arm never reached   OS2052 a pattern that does not fit   OS2053 type arguments not worked out
//   OS2054 not valid as zeros   OS2055 `this` misused   OS2056 type argument count   OS2057 move out of a lent value
//   OS2058 move out of a field, element or `ref` result   OS2059 use after move, move in a loop
//   OS2060 a module variable that needs cleanup   OS2061 a `ref` result not inside a parameter
//   OS2062 not an interface it implements, unmet constraint   OS2063 an interface method missing or of the wrong shape
//   OS2064 a lambda that borrows kept too long   OS2065 an operator method misused   OS2066 a default value misused
//   Round E1 (expressions): OS2103 an `if` used as a value without `else`   OS2104 an `is` pattern that names a value
//   outside a condition, or on a value that ends too soon   OS2105 `throw`/`return`/`break`/`continue` where a value
//   is wanted   OS2106 a `from` case misused   OS2107 `with` misused   OS2108 a branch's value looks into a value that
//   ends with the branch   OS2109 a removed library call (math.WrappingAdd/Sub/Mul: the operators +% -% *%)
//   Round E2 (generic maths): OS2120 an okay.math name before E2 (`math.AbsF32`, `math.PI_F32`)   OS2121 `Self` outside
//   an interface or a type's methods   OS2122 a constraint-only interface (its methods take Self; a built-in one) used
//   as a value's type   OS2123 `when T == type` where T is not a type parameter   OS2124 an operation a type
//   parameter's constraints do not give   OS2125 a struct that lists math.Number, math.Integer or math.Floating
//   Round E3 (reflection): OS2130 an attribute misused (unknown, misplaced, wrong arguments)   OS2131 okay.meta misused
//   OS2132 a field (or a case's value) that cannot take part in a method made from the fields (Equality ...)
//   OS2133 math.Fieldwise on mixed fields   OS2134 enum reflection on the wrong kind of enum   OS2135 a T[E] array
//   indexed by something other than E
//   Round E4 (serialization): OS2140 a type a library refused while compiling (meta.Refuse)   OS2141 a word an
//   attribute does not take
//   Round E5 (text): OS2150 a hole with no text form   OS2151 an interpolated string written wrongly (marks, empty or
//   open hole)   OS2152 a format mark that does not fit the value   OS2153 an okay.text name from before E5 (find)
//   OS2154 interpolation where a value is needed while compiling   OS2155 a view used after its string changed
//   OS2156 a view kept longer than its string   OS2157 a returned view of the function's own string   OS2158 a
//   function value with a view given away with `own`
//   Round E6 (queries): OS2160 a method's own type parameters or a generic `extend` misused (an interface method with
//   type parameters, `extend List<long>`, an interface value passed on as its second base)   OS2161 `ref` misused (a
//   new value, a class object's field, `foreach (ref ..)` over text), a range kept as a value, a slice in a class
//   OS2162 a tuple misused (an item by name, the wrong count, more than 4 items)   OS2163 foreach names that do not fit
//   (a Map with one, a range with an index, a query's two values)   OS2164 a lambda in a query that is not one
//   expression or takes the wrong number of values   OS2165 a query misused (a view kept, Reversed later, Iterate
//   without an end, at module level)
//   Syntax wave 3 (owner points 3, 8, 9; design note 75): OS2190 a member used where it is not visible (private to its
//   type, internal to its module)   OS2191 `protected`   OS2192 a visibility word that means nothing there (twice, on
//   a destructor, in an interface, on `extend`, an accessor wider than its property) or an interface method implemented
//   without `public`   OS2193 a named argument that is not a parameter   OS2194 an argument given twice   OS2195 a
//   positional argument after a named one   OS2196 a parameter without a default left out, or names for a function
//   value or a built-in   OS2197 named arguments that call something written out of the parameters' order
//   OS2198 a property used as it cannot be (no set, no get, `ref`, `()`, `+=` on code that calls)   OS2199 a property
//   written wrongly
struct CompileError : std::runtime_error {
    std::string code;
    int line = 0;
    int col = 0;
    int file = -1;  // index into Program::files when the checker knows it; -1: the file being parsed
    // Design note 117. `silent`: not a mistake of its own, only the end of work on something that depends on an
    // earlier, reported mistake (a variable whose declaration failed): never printed. `note`: a second line for the
    // report ("did you mean `count`?"); `fix`: the word that would replace the word `fixOf` on that line.
    bool silent = false;
    std::string note;
    std::string fix;
    std::string fixOf;
    CompileError(std::string c, int ln, int cl, const std::string& msg)
        : std::runtime_error(msg), code(std::move(c)), line(ln), col(cl) {}
};

[[noreturn]] inline void Fail(const char* code, int line, int col, const std::string& msg) {
    throw CompileError(code, line, col, msg);
}

// One reported mistake or warning of a run (design note 117), in the form the driver and the language server print.
struct Diagnostic {
    std::string code;
    int file = 0;  // index into FrontendResult::files
    int line = 0;
    int col = 0;
    std::string message;
    bool warning = false;
    std::string note;  // a second line ("did you mean `count`?"), or empty
    std::string fix;   // the word that would replace the word `fixOf` on that line (the one nearest the column), or empty
    std::string fixOf;
};
inline Diagnostic ToDiagnostic(const CompileError& e, int file) {
    Diagnostic d;
    d.code = e.code;
    d.file = e.file >= 0 ? e.file : file;
    d.line = e.line;
    d.col = e.col;
    d.message = e.what();
    d.note = e.note;
    d.fix = e.fix;
    d.fixOf = e.fixOf;
    return d;
}
// The most mistakes one run prints; the rest are counted ("... and N more").
constexpr int kMaxErrorsShown = 20;
// The most the parser and the checker collect before they stop looking.
constexpr int kMaxErrorsKept = 100;

// "Did you mean" (design note 117): the one name of `names` that is clearly the closest to `word`, or "". Close: an
// edit distance (letters added, removed, changed, or two neighbours swapped) of at most 1 for a word of up to 4
// letters, 2 up to 8, else 3; or the same word in other capitals. Clearly: no second name as close.
std::string ClosestName(const std::string& word, const std::vector<std::string>& names);

}  // namespace native
}  // namespace okayscript
