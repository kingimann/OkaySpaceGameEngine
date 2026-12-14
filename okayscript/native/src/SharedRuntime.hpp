#pragma once
// One OkayScript runtime for every OkayScript object of a program (design note 78, capability C1 of the engine
// migration). Without it each `--emit obj` object carries its own copy of the standard library: its own okay.core, its
// own okay.mem heap (a block one object allocates must not be freed by another) and its own copy of any engine module
// it imports. With it:
//   okayscript build --emit runtime <system.okay>...  writes the runtime object: the standard library functions and
//       data those systems reach, once, as global symbols with hidden visibility (seen by the other objects of the same
//       program or shared library, not exported from it);
//   okayscript build --emit obj --shared-runtime <system.okay>  writes a system object that defines only its own
//       module's functions and data (global and hidden, so another system can `import` its module) and its `export "C"`
//       functions, and calls the runtime and the other systems for the rest.
// Each object is still lowered and optimized from the whole program, as before, so small functions of the standard
// library and of imported modules are inlined into it as they were; only after optimizing are the bodies that another
// object defines taken out and their uses left to the linker. What every object keeps a private (local) copy of:
// generic instances, lambdas and the copies made for them, cleanup functions, interface default bodies, vtables,
// strings and check records, and the kernel32 adapters of windows-x64 objects.
// Our own code, from the ELF gABI's symbol binding and visibility rules and our own object writers.
#include "Check.hpp"
#include "Diag.hpp"
#include "Target.hpp"

#include "ir/ir.hpp"

#include <set>
#include <string>
#include <vector>

namespace okayscript {
namespace native {

// The symbol the runtime defines and every --shared-runtime object refers to, so that objects built with other
// options than the runtime (--release, --panic-hook, the target) fail to link with its name in the message instead of
// running with two different standard libraries.
std::string SharedRuntimeMark(Target target, bool release, bool panicHook);

// --emit obj --shared-runtime, after optimizing `m` (lowered from `p`): take out what the runtime or another system's
// object defines, make the own module's functions and data global and hidden, drop the private copies nothing uses any
// more, and refer to the runtime's mark.
void PartitionSystemObject(const Program& p, okaycodegen::Module& m, const std::string& mark);

// --emit runtime, before optimizing `m` (lowered from CheckRuntimeSources' program `p`; `systems`: the modules of the
// files named, each built to its own object): keep only the functions the systems reach (so the runtime is not every
// function of every module they import).
void PruneRuntime(const Program& p, okaycodegen::Module& m, const std::set<std::string>& systems);

// An executable, before optimizing: drop the functions main cannot reach (most of the standard library in a small
// program), so they are not optimized and written for nothing (design note 115).
// `roots`: more functions to keep with what they reach (a wasm32 module's exports for JavaScript).
void PruneExecutable(okaycodegen::Module& m, const std::set<std::string>& roots = {});

// --freestanding (design note 123), before optimizing: keep only what `entry` (none for an object), the global
// initializers and finalizers and the `export "C"` functions reach, and the data they name.
void PruneFreestanding(okaycodegen::Module& m, const std::string& entry);
// Then each place in the program's own code (not the standard library's) whose call reaches the operating system:
// a system call, a thread started, or a C function the standard library expects from a C library. Empty when none.
// Each place once, in file order, OS2241, saying what the call reaches and which system call that makes.
std::vector<Diagnostic> FreestandingOsUses(const Program& p, const okaycodegen::Module& m, Target target);

// --emit runtime, after optimizing: take out the systems' own code and data (each is in its own object), make the rest
// global and hidden (the standard library, and an engine module a system imports that is not one of the systems named,
// such as engine.core.checksum when its own system is switched off), drop private copies nothing uses, and define the
// mark.
void FinishRuntime(const Program& p, okaycodegen::Module& m, const std::set<std::string>& systems,
                   const std::string& mark);

}  // namespace native
}  // namespace okayscript
