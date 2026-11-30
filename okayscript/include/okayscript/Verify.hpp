#pragma once
// The bytecode verifier: checks a Chunk (Bytecode.hpp) before it may run, so that bytecode read from a file can never
// make the machine read or write outside its stack, slots, pools or code, whatever bytes the file holds.
//
// Written for this project from the general idea of bytecode verification by abstract interpretation (follow every
// path through the code with an abstract state instead of values, and require all paths that meet to agree); no other
// VM's verifier was used. What it checks, per instruction and per path:
//   - the op and its token are known; every pool index (strings, ints, lists, lambdas), slot, cache, call site, loop
//     counter and iterator index is in range for the chunk;
//   - every jump and handler target is inside the code, and no path runs off the end;
//   - the operand stack height is the same on every path into an instruction, never below what the instruction pops
//     and never above Chunk::maxStack;
//   - the try-handler depth is the same on every path, and TryEnd / TryPop never drop more handlers than are open;
//   - types where they are knowable: AppendLit / AppendText only ever run on a value known to be text;
//   - the chunk's shape fits its role: top-level and expression code have no slots; a function's parameter slots
//     match its parameters, and a parameter without a slot is in the closure box.
// docs/scripting/okayscript_bytecode.md lists each instruction's operands and stack effect.
#include "okayscript/Bytecode.hpp"
#include <string>
#include <vector>

namespace okayscript {

/// How a chunk is run, which decides what it may contain.
enum class ChunkRole : unsigned char {
    TopLevel = 0,    ///< a program's top-level code (RunBody): no slots
    Expression = 1,  ///< a default argument or a field's starting value (EvalCode): no slots
    Function = 2,    ///< a function, method or constructor body (Invoke): slots, parameters in paramSlot
    Lambda = 3       ///< a lambda body (CallLambda): slots; parameters are declared by name
};

/// The largest chunk the verifier accepts (a bytecode file cannot ask for more).
constexpr std::size_t kMaxCodeLength = 1u << 22;
constexpr int kMaxStackSlots = 1 << 20;
constexpr std::size_t kMaxLocalSlots = 1u << 16;
constexpr int kMaxLoopCounters = 1 << 16;

/// "" when `c` is safe to run as `role`; else the first problem found ("instruction 12 (load): string 40 is out of
/// range (the chunk has 3)"). `params` are the parameter names of a Function or Lambda chunk (else empty).
std::string VerifyChunk(const Chunk& c, ChunkRole role, const std::vector<std::string>& params = {});

} // namespace okayscript
