#pragma once
// OkayScript bytecode: a function, lambda or top-level body compiled for the stack machine in detail/Vm.ipp.
//
// Written for this project from general compiler design (code generation over a syntax tree, an operand stack, jump
// targets patched once known); no other VM's code or instruction set was used. Variables stay in the runtime's scopes
// (dynamic scoping, as before): an instruction that names a variable keeps a small cache of where it found it, which
// is thrown away whenever a scope opens or closes or a variable is declared (BasicRuntime::varEpoch). A function's
// or lambda's own locals live in slots of its frame instead, and are still found by name from the functions it calls
// (dynamic scoping). Every node has instructions: this is the only way OkayScript runs.
// Design note: docs/scripting/okayscript_vm.md.
#include "okayscript/Ast.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace okayscript {

// The instruction set ("OkayScript IR"). Every operand is a plain number: a, b, c, d are small integers whose meaning
// each instruction states, f is a 32-bit float, and k indexes one of the chunk's own pools (strings, ints, lists,
// lambdas: which one each instruction states). Nothing points into the syntax tree, so a chunk can be saved, loaded,
// checked (Verify.hpp) and later handed to a JIT or an AOT compiler. The numbers of the ops are the file encoding
// (BytecodeFile.hpp): new ops are added before Count only, and the format version goes up. Full table with stack
// effects: docs/scripting/okayscript_bytecode.md.
enum class Op : unsigned char {
    Line,          ///< curLine = a (the start of a statement)
    PushNum,       ///< push the number f
    PushInt,       ///< push the whole number ints[k] (a 123L literal; a float where V has no Int); a: its type (IntKind)
    PushBool,      ///< push a != 0
    PushStr,       ///< push the text strings[k]
    PushNull,      ///< push 0 (an unset value)
    PushDefault,   ///< push the starting value of a variable of kind a (DefaultForKind)
    Pop,           ///< drop the top value
    Load,          ///< push the variable strings[k], found by name (cache b)
    Store,         ///< assign the top value to the variable strings[k] by name (cache b), keep it on the stack
    StorePop,      ///< the same, and drop it (an assignment used as a statement)
    LoadSlot,      ///< push local slot a; while the slot is not declared yet, as Load (name strings[k], cache b)
    StoreSlot,     ///< assign the top value to local slot a (its type rule applies); while not declared, as Store
    StoreSlotPop,  ///< the same, and drop it
    Define,        ///< `var strings[k] = <top>` by name in the current scope (top-level code), drop the value
    DefineSlot,    ///< `var <slot a> = <top>` (named strings[k]): declare local slot a, drop the value
    DefineTyped,   ///< a typed or const declaration of strings[k], kind b, of the top value: slot a, or by name when a < 0
    StaticSetJump, ///< go to a when the static strings[k] is already set (its initializer does not run again)
    DefineStatic,  ///< `static` declaration of strings[k], kind b (without KStatic), of the top value; drop it
    LoadQualified, ///< push the dotted or `this.` name strings[k]
    AssignQualified,   ///< assign the top value to the dotted or `this.` name strings[k], keep it
    GetName,       ///< push the variable or field strings[k] (no host names), for `x ??= v`
    AssignName,    ///< assign the top value to the name strings[k], keep it
    Binary,        ///< a op b (op = tok), both popped, the result pushed
    BinaryK,       ///< top op f (a number constant on the right), in place
    CompareJump,   ///< pop b and a; go to a when `a tok b` is false (a comparison and an if/loop test, fused)
    CompareJumpK,  ///< pop a; go to a when `a tok f` is false
    Unary,         ///< -x / !x / +x (op = tok)
    ToBool,        ///< the top value as true/false
    Jump,          ///< go to a
    JumpIfFalse,   ///< pop; go to a when it is false
    JumpIfTrue,    ///< pop; go to a when it is true
    JumpIfFalseKeep,   ///< go to a when the top is false, keeping it; else pop it
    JumpIfTrueKeep,    ///< go to a when the top is true, keeping it; else pop it
    JumpIfNullishNull, ///< when the top is null (IsNullish), make it 0 and go to a (`?.`)
    JumpUnlessNullishKeep, ///< go to a when the top is not null, keeping it; else pop it (`??`, `??=`)
    SkipUnlessIndexable,   ///< the value b down is not a list or map: drop b values, push the top one (c == 1) or
                           ///< 0, and go to a (an index is then never worked out, as before)
    Index,         ///< pop the index and a; push a[index]
    IndexStore,    ///< pop the index, the value and a; a[index] = value; push the value
    IndexCompound, ///< pop the index, the value and a; a[index] (op tok)= value; push the result
    Member,        ///< the top value's member strings[k] (line d for the error)
    MemberSet,     ///< pop the value and the target; target.strings[k] = value (line d); push the value
    Cast,          ///< (strings[k])top: the type word of the cast
    MethodCall,    ///< the method strings[k] on the value under its a arguments (line d)
    Call,          ///< call strings[k] with the top a values as its positional arguments (call cache b, line d)
    CallNamed,     ///< call strings[k] with the top a values; lists[b] names them ("" = positional) (line d)
    MakeList,      ///< pop a values into a new list
    MakeMap,       ///< pop a values into a new map, under the keys lists[k]
    MakeLambda,    ///< push the lambda lambdas[k]
    New,           ///< `new strings[k]` with the top a values
    AppendLit,     ///< append the text strings[k] to the text on top
    AppendText,    ///< pop a value and append it as text to the text under it
    EventVar,      ///< `strings[k] += f` / `-= f` (c = 1 for -=) with f the name strings[b], a lambda variable or a
                   ///< function name: subscribe, push it and go to a; else go on (plain compound assignment follows)
    Subscribe,     ///< subscribe (c == 0) / unsubscribe (c == 1) the top value for the event strings[k], keep it
    CompoundCur,   ///< push the current value of the name strings[k] (`name op= rhs`)
    CompoundStore, ///< store the top value back into the name strings[k], keep it
    SwitchCase,    ///< pop a case value; when it matches the subject under it, pop the subject too and go to a
    Throw,         ///< throw the top value as an error on line a (b == 0: "error", nothing on the stack)
    TryBegin,      ///< an error until the matching TryEnd goes to a, first pushing (b) 0: nothing, 1: the thrown value
                   ///< (its message for text and runtime errors), 2: an error object {message, line, value}, 3: nothing,
                   ///< the error is kept for the Rethrow at the end of the finally code
    Rethrow,       ///< throw the error the last b == 3 handler kept (the end of a finally run by an error)
    TryEnd,        ///< the try body ended normally: forget its handler
    TryPop,        ///< leave a try bodies (a break or continue out of them)
    Yield,         ///< pop the value and hand it to the host's coroutine (line a)
    GenYield,      ///< a generator's `yield value`: pop the value, keep the frame and end with Flow::Yield (line a)
    Unpack,        ///< push item a of the value on top (a list), or its key strings[k] when k >= 0
    Import,        ///< push the module strings[k] (the path as written), loading it the first time (line a)
    Return,        ///< pop into retVal and end the body with Flow::Return
    ReturnNone,    ///< retVal = 0 and end with Flow::Return
    EndFlow,       ///< end the body with Flow a (a stray break or continue: no loop around it here)
    ForEachStart,  ///< pop a list or map into iterator a; declare the loop variable strings[k] (slot c, or by name)
    ForEachNext,   ///< iterator a's next item into the loop variable strings[k] (slot c, or by name), or go to b when
                   ///< there is none; d = 1: a map gives {Key, Value} pairs
    LoopInit,      ///< loop counter a = 0
    LoopCount,     ///< count one iteration of loop a (strings[k] names it in the error)
    End,           ///< the end of the body: Flow::Normal
    // async and events (design note 73). Added after End so the numbers of the older ops stay the same.
    Await,         ///< the value on top is a task: replace it by its result once it has ended (line a). In an async
                   ///< body whose task has not ended, the body stops here and runs this op again when it is woken
    Emit,          ///< pop a arguments and the event under them, call its handlers in order, push null (line b)
    // The typed number model (2026-12-08, Limits::nativeNumbers). PushInt's a is then the whole number's type
    // (IntKind; 0: the engine-compatible whole number, as in older files).
    PushReal,      ///< push the float whose 64 bits are ints[k], of type a (RealKind: 0 double, 1 float, 2 a literal)
    // `for i in lo..hi` and `repeat n` (2026-12-10, design note 125).
    RangeStart,    ///< the two values on top are a range's end (under) and start (top): both must be whole numbers and
                   ///< get one type, as natively (a = 1: the errors name `repeat`); they stay on the stack
    // Struct values (2026-12-10, design note 129; typed number model only).
    CopyValue,     ///< the top value, when it is an object of a `struct`, becomes a copy of it (its struct fields copied
                   ///< too): a value kept by an assignment, a declaration, an argument, a return or a list item
    // Places a body may only read (2026-12-10, design note 134; typed number model only): a parameter, a `foreach`
    // name, and a struct method's `this` without `ref this` cannot change a struct, as natively (OS2006).
    PlaceGuard,    ///< a: 1 start (walk the dotted name strings[k] from its first part, kind b: 0 a parameter, 1 a
                   ///< `foreach` name, 2 the `this` of a struct method; on while every value walked is a struct),
                   ///< 2 a step (the top value is a class object: off), 4 the end (on and the place written, the walked
                   ///< value or the top one, is a struct, a list or a map: the error), 8 the end of a method call
                   ///< (on and strings[c] is a `ref this` method of the struct on top: the error); line d
    // Text appends in place (2026-12-12, design note 241): `s.Append(x)` as a statement on a local `string`.
    AppendSlot,    ///< pop the value on top and add it to local slot a (named strings[k], cache b): appended in place
                   ///< when the slot holds text and the value is text (the text's room grows by doubling, so n appends
                   ///< copy O(n) bytes in all); anything else as LoadSlot, Binary +, StoreSlotPop
    Count         ///< not an instruction: the number of ops
};

struct Instr {
    Op op = Op::End;
    Tok tok = Tok::End;
    int a = 0;
    int b = 0;
    int c = -1;
    int d = 0;
    int k = -1;          ///< an index into one of the chunk's pools (which one: see the op)
    float f = 0.0f;
};

/// Where a Load/Store found its variable, valid while the runtime's varEpoch (or, for a global no local can hide,
/// its globalEpoch) is the same.
struct NameCache {
    unsigned long long epoch = 0;
    void* value = nullptr;   ///< the variable's value (a V in one of the scopes)
    bool writable = false;   ///< no type or const rule on it: a Store may write straight through
};

/// What a Call found last time: a script function, while no function was (re)defined (BasicRuntime::callEpoch) and
/// no builtin or native was added (their counts), outside a class method.
struct CallCache {
    unsigned long long epoch = 0;
    std::size_t builtins = 0, natives = 0;
    const FunctionDecl* fn = nullptr;
};

struct LambdaProto;

struct Chunk {
    std::vector<Instr> code;
    int maxStack = 0;    ///< operand stack slots it needs
    // ---- The chunk's own pools (Instr::k) ----
    std::vector<std::string> strings;                 ///< text constants and names
    std::vector<std::int64_t> ints;                   ///< 64-bit whole-number constants
    std::vector<std::vector<std::string>> lists;      ///< key lists (MakeMap) and argument names (CallNamed)
    std::vector<std::shared_ptr<const LambdaProto>> lambdas;   ///< the lambdas MakeLambda makes
    /// The body's local variables, one slot each: parameters first (paramSlot), then every name a declaration in the
    /// body gives (var, a typed declaration, foreach, catch). A lambda's body is its own chunk. Top-level code has none.
    std::vector<std::string> slotNames;
    std::vector<int> paramSlot;   ///< parameter i lives in slot paramSlot[i]
    int loops = 0;       ///< loop counters it needs
    int iterators = 0;   ///< foreach iterators it needs
    /// Locals a lambda inside the body uses (CollectCapturedNames): they have no slot but live by name in the frame's
    /// shared box (BasicEnvironment::env), so a lambda made here keeps them after the body returns.
    std::vector<std::string> boxNames;
    bool generator = false;   ///< a `yield value` in the body: calling it makes a generator
    bool async = false;       ///< an `async function`'s body: calling it makes a task (design note 73)
    // ---- Run-time caches (not saved: a loaded chunk gets empty ones of these sizes) ----
    mutable std::vector<NameCache> caches;
    mutable std::vector<CallCache> calls;
};

/// A lambda the code can make: its parameters, default arguments (null: none) and body, all compiled. `id` keys
/// BasicRuntime::lambdas; ids are unique in the process (NextLambdaId).
struct LambdaProto {
    int id = 0;
    std::vector<std::string> params;
    std::vector<unsigned char> paramKinds, paramItems;   ///< as LambdaExpr's (design note 135)
    std::vector<ChunkPtr> defaults;
    ChunkPtr body;
};

/// `count` new lambda ids in a row, unique in the process (the parser's counter: source and loaded bytecode share
/// it); returns the first.
int NextLambdaId(int count = 1);

/// Compile top-level code (no local slots: its declarations are globals).
ChunkPtr CompileBody(const StmtList& body);
/// Compile a function or lambda body with these parameters: its locals get slots.
ChunkPtr CompileFunction(const std::vector<std::string>& params, const StmtList& body, bool isAsync = false,
                         const FunctionDecl* decl = nullptr);
/// Compile one expression (a default argument, a field's starting value): the code returns its value.
ChunkPtr CompileExpr(const Expr& e);

/// The compiled code of a body, compiled the first time.
inline const Chunk& CodeFor(const StmtList& body, ChunkPtr& slot) {
    if (!slot) slot = CompileBody(body);
    return *slot;
}
inline const Chunk& CodeFor(const std::vector<std::string>& params, const StmtList& body, ChunkPtr& slot,
                            bool isAsync = false, const FunctionDecl* decl = nullptr) {
    if (!slot) slot = CompileFunction(params, body, isAsync, decl);
    return *slot;
}

/// Compile every body of a program now (top level, functions, methods, constructors, defaults, field starting values;
/// lambdas are compiled with the chunk that makes them). Running compiles lazily; the bytecode writer needs it all.
void CompileProgram(const Program& prog);

/// A readable listing of a chunk, one instruction per line (for tests and debugging).
std::string Disassemble(const Chunk& c);
/// The op's name in listings ("load_slot"), "?" for a number that is no op.
const char* OpName(Op op);

} // namespace okayscript
