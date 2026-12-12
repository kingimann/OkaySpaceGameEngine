#pragma once
// The compiler's warnings (design note 117): code that is allowed but is probably a mistake. A warning never stops a
// build (unless `--warnings-as-errors`), and has a code of its own range, OS3xxx:
//   OS3001 a local variable that is never used          OS3002 a parameter that is never used
//   OS3003 an import that is never used                 OS3004 code that is never reached
//   OS3005 a value assigned and never read              OS3006 a comparison that is always true or always false
//   OS3007 a local or parameter that hides a function, a type or `print` (step 13)
//   OS3008 a dropped result of a call that changes nothing (step 13)
// OS3001 to OS3005 and OS3007 are found here, on the syntax tree as the parser made it (before the checker changes
// it); the checker then drops the variables whose type has cleanup (a lock's guard, a file: holding one is its use)
// and adds OS3006 and OS3008, which need the types (Check.cpp). A name that starts with `_` is never reported, and a comment
// `// allow(OS3002)` on the line silences that code there (`allow(OS3001, OS3005)` for several).
// Our own code, written from the rules above; no code from any other compiler or lint tool.
#include "Diag.hpp"
#include "ModuleAst.hpp"

#include <string>
#include <vector>

namespace okayscript {
namespace native {

// A local variable WarnFile would report, kept until the checker has seen its type.
struct WarnVar {
    Diagnostic d;        // what is printed if it stays
    std::string name;    // the variable (the checker finds it by file, line and name)
    bool seen = false;   // the checker met it in a function it checked
    bool cleanup = false;  // its type has cleanup in some use: not reported
};

struct WarnList {
    std::vector<Diagnostic> ready;  // OS3002, OS3003, OS3004, OS3007
    std::vector<WarnVar> vars;      // OS3001, OS3005
};

// The warnings of one parsed file (index `file` of the program). `source` is its text; `imported` are the trees of
// every file of the program (an import of a file that adds `extend` methods, C exports or attributes is in use
// without its name being written).
void WarnFile(const ModuleFile& m, int file, const std::string& source,
              const std::vector<const ModuleFile*>& imported, WarnList& out);

// Whether the source line `line` (1-based) of `source` has a comment `allow(.. CODE ..)`.
bool WarningAllowed(const std::string& source, int line, const std::string& code);

}  // namespace native
}  // namespace okayscript
