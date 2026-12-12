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
#include "obj/image.hpp"  // Image::LineRow, the line table's row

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
    // A function at the JavaScript boundary (OkayScript's `export "C"` and `extern "C"` on wasm32): its IR name, the
    // name JavaScript knows it by, and the kind of each parameter and of the result: 'i' a signed number of 32 bits or
    // fewer (wasm i32), 'u' an unsigned one, a bool, a char or an address (i32), 'I' a 64-bit number (i64, a BigInt in
    // JavaScript), 'f' float (f32), 'd' double (f64); the result may also be 'v', none. In the IR the parameters are
    // where the front end placed them for a C call (System V AMD64 3.2.3: integer-class ones in order, float ones in
    // order), all six or fewer of each class.
    struct Boundary {
        std::string symbol;
        std::string name;
        std::string params;
        char result = 'v';
        // the struct of each 'S' kind, in order (the result's first when it is 'S'), as named in `structs` below
        std::vector<std::string> structNames;
    };
    // The structs that cross (an 'S' kind: a struct in C's layout, passed by its address; a result through a hidden
    // first address): one line each, "struct <name> <size>" and then "<field>:<kind>:<offset>:<count>" for each field
    // (kind: b/B h/H w/W l/L whole numbers of 1, 2, 4, 8 bytes signed/unsigned, F/D float/double, z bool, p a pointer,
    // S<name> a struct; count 0 for one value, else the items of an array). Written to the "okay.structs" section.
    std::string structs;
    // Functions exported for JavaScript to call (a wrapper of the JavaScript-facing type calls each).
    std::vector<Boundary> exports;
    // Threads: a module whose code can start one gets shared, imported memory and runs in the loader's Web Workers.
    // False: one thread, plain memory (for hosts that refuse shared memory, such as Supabase's Edge Runtime); starting a
    // thread gives -11 (EAGAIN, as clone(2) says when it cannot), which the program sees as an error.
    bool threads = true;
    // Waiting without JSPI (for hosts without WebAssembly.Suspending, such as Supabase's Edge Runtime 1.79.1): the
    // functions that can reach a call that waits are built so that they can return to JavaScript in the middle (saving
    // their values: "unwinding") and be called again to go on where they were ("rewinding"); the loader drives it. The
    // technique of Alon Zakai's "Asyncify" (described in his 2019 article "Pause and Resume WebAssembly with Binaryen's
    // Asyncify"), done here in our own code on OkayCodegen's IR. docs/design/okayscript_wasm.md section 4b.
    bool unwind = false;
    // Functions the module calls but does not define that JavaScript provides, imported from the module "env" with
    // their JavaScript-facing type (an adapter of the IR's form calls each). One no call reaches is left out.
    std::vector<Boundary> imports;
    // When set: filled with the line table of the module's code, in offset order (one row where the source position
    // changes; `addr` the byte offset in the module's file), for a source map (OkayScript's --source-map).
    std::vector<Image::LineRow>* lines = nullptr;
};

// The module's bytes, or empty with `error` set (a function uses something the target does not have yet).
std::vector<unsigned char> wasmModule(const Module& m, std::string& error, const WasmOptions& options);

}  // namespace wasm
}  // namespace okaycodegen
