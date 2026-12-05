// Running OkayScript functions while compiling (design note 57): a module variable's starting value may be a call,
// `u32[256] crcTable = MakeCrcTable()`, and the checker runs it here, on the checked syntax tree, so the table is in
// the program's data and nothing runs at start. Our own code, written from the language's own rules (sections 2, 3.2
// and 22: integer widths, the debug build's overflow and bounds checks, IEEE 754 arithmetic as the targets do it).
#pragma once
#include "Check.hpp"

#include <functional>
#include <vector>

namespace okayscript {
namespace native {

// The value of `call` (a checked call of a function of the program) as the bytes of its result type, laid out as in
// memory. `defaults` writes a struct's field starting values (for a struct literal that leaves fields out); `ready(f)`
// is called before function f runs, so its body is checked by then (a constant is worked out while other bodies are
// still being checked, round E3). A mistake (a panic, something not done while compiling, too many steps) throws
// CompileError at its place, with file set.
std::vector<unsigned char> RunAtCompileTime(const Program& p, const Expr& call, int file,
                                            const std::function<void(const Type*, std::vector<InitItem>&)>& defaults,
                                            const std::function<void(int)>& ready);

}  // namespace native
}  // namespace okayscript
