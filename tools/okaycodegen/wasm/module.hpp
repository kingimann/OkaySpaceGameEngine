#pragma once
// A whole module as a WebAssembly module (OkayCodegen's wasm32 target): every function of the IR, its data in linear
// memory, a stack in linear memory for the IR's Local slots, and the start code. Written from the WebAssembly Core
// Specification 2.0 (binary format, chapter 5; validation, chapter 3) and the published "Beyond Relooper" method for
// turning a reducible control-flow graph into structured blocks and loops (Norman Ramsey, "Beyond Relooper: recursive
// translation of unstructured control flow to structured control flow", ICFP 2022), in our own code and structure.
//
// How the IR maps (docs/design/okayscript_wasm.md has the full table):
// - Every value of a function is a wasm local of type i64, floats too: a float value is its IEEE 754 bits, as in the
//   IR (a 4-byte float in the low 32 bits). A float operation reinterprets its operands and its result.
// - Addresses stay 64-bit values in the IR; a load or store wraps the address to the 32-bit offset wasm32 memory takes.
//   The front end's layouts (8-byte pointers) do not change.
// - A function takes its integer arguments and then its float arguments, all i64, and returns two i64 (the IR's result
//   and its second result); a missing one is 0.
// - A function's address is its index in the module's table (0 is the null function); a call through a pointer is
//   call_indirect with the type of its argument count.
// - The IR's Local slots live on a stack in linear memory: global 0 is its pointer (it grows down from the top of the
//   stack area), global 1 the thread pointer (one thread).
// - System calls (the IR's call of "syscall" with a Linux x86-64 number) are calls of the import env.syscall(n, a..f),
//   which the JavaScript loader answers (okayscript/native/src/web/okay_loader.js).
// - Control flow: the blocks are ordered in reverse postorder and nested as blocks and loops from the dominator tree
//   (the method above); a function whose graph is not reducible is run by a dispatch loop instead (a label variable
//   and a br_table), which is slower but always right.
#include "ir/ir.hpp"

#include <string>
#include <vector>

namespace okaycodegen {
namespace wasm {

struct WasmOptions {
    // The function the exported `_start` calls after the __okay_init_* functions; its result is passed to the exit
    // system call (231, exit_group) after the __okay_fini_* functions. Empty: no `_start` (a library module).
    std::string entry = "main";
    // Bytes of linear memory for the stack of Local slots (rounded up to 16).
    std::uint32_t stackBytes = 8u << 20;
    // Functions exported under a name of their own for JavaScript to call: (IR function, export name).
    std::vector<std::pair<std::string, std::string>> exports;
    // Functions the module calls but does not define that JavaScript provides: (IR function, import name), imported
    // from the module "env" with the IR call's argument counts as their type (all i64, one i64 result).
    std::vector<std::pair<std::string, std::string>> imports;
};

// The module's bytes, or empty with `error` set (a function uses something the target does not have yet).
std::vector<unsigned char> wasmModule(const Module& m, std::string& error, const WasmOptions& options);

}  // namespace wasm
}  // namespace okaycodegen
