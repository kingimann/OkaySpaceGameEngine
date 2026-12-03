#pragma once
// The checker for module files (design note 2 and 3, the stage 2 part): names, types, literal typing and widening,
// struct layout, definite assignment ("used before set"), missing returns, read-only parameters, and what needs
// `unsafe`. It annotates the syntax tree (ModuleAst.hpp, "filled by the checker") and builds the Program the lowering
// reads. Throws CompileError (Diag.hpp) at the first mistake. Our own code.
//
// Design note 6.6 puts the checker in okayscript/src/Check*.cpp inside okayscript_lang (built by CMake, used by the
// editor too). It lives here until PR #1517 merges, because the checker reads the syntax tree that #1517 changes;
// then it moves there unchanged in behaviour (only its includes change).
#include "ModuleAst.hpp"
#include "Target.hpp"

#include <deque>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace okayscript {
namespace native {

// The one module with no file: the Linux x86-64 system call numbers and `syscall` (on the other targets the compiler
// turns each call into the target's own, Target.hpp).
inline const char* const kArchModule = "std.arch.linux_x64";

struct Type {
    enum class Kind { Int, Bool, Str, Void, Struct, Ptr, Array, Slice, Float, Char, Enum } kind = Kind::Int;
    int size = 0;
    int align = 1;
    bool isSigned = false;
    const Type* elem = nullptr;  // Ptr, Array, Slice
    long long count = 0;         // Array: the number of elements
    int structId = -1;           // Struct
    int enumId = -1;             // Enum
    bool payload = false;        // Enum: some case carries data (then it is kept in memory: a tag, then the data)
    std::string name;            // as messages print it: i32, ptr<u8>, Vec2, List<i32>
    mutable int cleanup = -1;    // worked out on first use: 1 when the value owns something (design note 3.1 rule 1)

    bool IsInt() const { return kind == Kind::Int; }
    bool IsFloat() const { return kind == Kind::Float; }  // f32 or f64: size 4 or 8, held as its IEEE 754 bits
    bool IsChar() const { return kind == Kind::Char; }    // a Unicode scalar value in 32 bits
    // Kept in memory and handled by address (copied as bytes): structs, arrays, and str and slices (a pointer and a
    // length, 16 bytes).
    bool IsAggregate() const {
        return kind == Kind::Struct || kind == Kind::Str || kind == Kind::Array || kind == Kind::Slice ||
               (kind == Kind::Enum && payload);
    }
    bool IsPlainEnum() const { return kind == Kind::Enum && !payload; }  // a number with names: held like an integer
};

struct FieldInfo {
    std::string name;
    const Type* type = nullptr;
    int offset = 0;
};

struct StructInfo {
    std::string name;
    std::string module;
    const StructDecl* decl = nullptr;
    Type* type = nullptr;
    std::vector<FieldInfo> fields;
    int state = 0;  // 0 not laid out, 1 in progress, 2 done
    std::map<std::string, int> methods;  // name -> index into Program::funcs
    // Generics (design note 2.2): a generic struct is a template (isGeneric) that is never laid out; each distinct
    // list of type arguments makes one instance with its own copy of the declaration (ownDecl).
    bool isGeneric = false;
    int templ = -1;                          // an instance: the template's index
    std::vector<const Type*> targs;          // an instance: its type arguments
    std::map<std::string, const Type*> tbind;  // an instance: type parameter name -> type argument
    std::shared_ptr<StructDecl> ownDecl;
};

struct VariantInfo {
    std::string name;
    const VariantDecl* decl = nullptr;
    std::vector<FieldInfo> fields;  // the case's data; offsets count from the start of the enum value
    __int128 value = 0;             // the tag
};

// An enum (design note 2.1): a plain enum is a number (its tag type); one with data is a tag followed by the largest
// case's data, kept in memory like a struct.
struct EnumInfo {
    std::string name;
    std::string module;
    const EnumDecl* decl = nullptr;
    Type* type = nullptr;
    const Type* tagType = nullptr;
    std::vector<VariantInfo> variants;
    int state = 0;
    bool isGeneric = false;
    int templ = -1;
    std::vector<const Type*> targs;
    std::map<std::string, const Type*> tbind;
    std::shared_ptr<EnumDecl> ownDecl;
};

struct VarInfo {
    std::string name;
    const Type* type = nullptr;
    bool isParam = false;
    bool addrTaken = false;  // `&x` somewhere: kept in memory, not in a register
    bool readOnly = false;   // a `foreach` item or index: it can be read, not changed
    int line = 0;
    ParamMode mode = ParamMode::Read;  // a parameter: how it was passed
    bool isRef = false;      // holds the address of the value, not the value: `ref` parameters, `match` names
    bool borrowed = false;   // may not be moved out of: parameters without `own`, `foreach` items, `match` names
    bool everMoved = false;  // some statement moves its value out (the lowering then keeps a drop flag for it)
};

struct FuncInfo {
    std::string name;
    std::string module;
    std::string symbol;  // the name in the executable: "main", or "module.name"
    int file = 0;        // index into Program::files
    const FuncDecl* decl = nullptr;
    const Type* result = nullptr;  // Void for none
    std::vector<const Type*> params;
    std::vector<VarInfo> vars;  // parameters first, in order
    bool isUnsafe = false;
    std::vector<ParamMode> modes;  // per parameter
    int methodOf = -1;             // a method: the struct's index (params[0] is `this`)
    std::string display;           // as messages print it: f, Vec2.Length, Max<i32>
    // Generics: a generic function is a template that is never checked or lowered itself; each distinct list of type
    // arguments makes one instance with its own copy of the declaration, checked and lowered like any function.
    bool isGeneric = false;
    std::map<std::string, const Type*> tbind;
    std::shared_ptr<FuncDecl> ownDecl;
    std::string usedAt;            // an instance: "file:line:col" of the first use (for messages)
    // `ref T f(..)` (design note 3.1 rule 4): the result is the address of a place inside a parameter. It may be
    // changed through when the function has a `ref` parameter (refChangeable), else it is only read.
    bool refResult = false;
    bool refChangeable = false;
    // A method of a generic struct's instance is checked and compiled only when something calls it (as a C++ template's
    // members are), so List<String> works although List.Sort needs `<` (section 22). Cleanup is always used.
    bool lazy = false;
    bool used = false;
    bool checked = false;  // its body was checked: it is compiled
    // C interop (section 21): cAbi functions use the System V C calling convention and layout (export "C" and extern
    // "C"); isExtern ones have no body here (a C function linked in from elsewhere). Their symbol is their own name.
    bool cAbi = false;
    bool isExtern = false;
};

// A module-level `const` (its value is known while compiling) or variable.
struct ConstInfo {
    std::string name;
    std::string module;
    int file = 0;
    const GlobalDecl* decl = nullptr;
    const Type* type = nullptr;
    int line = 0;
    bool untyped = false;  // `const N = 4`: like a literal, it takes the type its use needs
    bool isFloat = false;  // a float constant (an untyped one is `const N = 0.5`); fvalue is its value
    double fvalue = 0;
    __int128 value = 0;     // a float's bits
    int state = 0;  // 0 not worked out, 1 in progress, 2 done
};

// One piece of a variable's starting value: a whole number of `size` bytes at `offset`, or a str's text (16 bytes).
struct InitItem {
    int offset = 0;
    int size = 0;
    __int128 value = 0;
    bool isStr = false;
    std::string text;
};

struct GlobalInfo {
    std::string name;
    std::string module;
    std::string symbol;  // the data item's name in the executable: "module.name"
    int file = 0;
    const GlobalDecl* decl = nullptr;
    const Type* type = nullptr;
    std::vector<InitItem> init;  // everything not listed starts as zero
    int state = 0;
    int tlsOffset = -1;  // a `threadlocal` variable: its offset in each thread's thread-local area (design note 30)
};

// Calls that are not calls of a function in the program.
enum Builtin {
    kNoBuiltin = 0, kStrLength = 1, kStrData = 2, kFramePointer = 3, kTraceTable = 4,
    kStrFind = 5, kStrStarts = 6, kStrEnds = 7,  // s.find(t), s.startsWith(t), s.endsWith(t): std.core helpers
    kStrEq = 8,                                  // a == b and a != b on strs (std.core's StrEq)
    kProcessArgs = 9,  // std.arch.linux_x64's ProcessArgs(): where main's argc and argv are kept (std.os, section 27)
    kSyscall0 = 10,                              // kSyscall0 + n: SyscallN
    // Stage 4 and 5 (design note section 22)
    kMake = 20,         // `T()` or `T(args)`: a struct's zero value, then its Init method when it has one
    kEnumMake = 21,     // `E.Case(..)` or `E.Case`: an enum value with data (Expr::variant)
    kSizeOf = 22,       // SizeOf<T>(): the bytes a T takes, a u64 constant
    kCleanupAt = 23,    // CleanupAt(p): in `unsafe`, run the cleanup of the value p points at
    kNeedsCleanup = 24, // NeedsCleanup<T>(): a bool constant
    kHash = 25,         // Hash(x): a u64 from an integer, bool, char or str (std.core's HashU64 / HashStr)
    kPanic = 26,        // panic("message"): the message must be a literal
    kCheckIndex = 27,   // CheckIndex(i, n): panics with "index out of bounds" unless i < n
    // std.math intrinsics (section 21): math.Sqrt and math.Floor of f32/f64; math.WrappingAdd, WrappingSub and
    // WrappingMul of two values of one integer type, which wrap (two's complement) also in debug builds.
    kMathSqrt = 30, kMathFloor = 31, kWrapAdd = 32, kWrapSub = 33, kWrapMul = 34,
    // Threads (design note 30): std.arch.linux_x64's thread intrinsics; Expr::made is the atomic value's type.
    kAtomicLoad = 80, kAtomicStore = 81, kAtomicStoreRelease = 82, kAtomicExchange = 83, kAtomicCas = 84,
    kAtomicAdd = 85, kAtomicFence = 86, kSpinHint = 87, kThreadPointer = 88, kSetThreadPointer = 89,
    kStartThread = 90, kEndThread = 91, kOnWindows = 92, kTlsImage = 93, kTlsSize = 94,
    kSpawn = 95,  // `spawn F(args)`: Expr::callee is F, Expr::made the result type (std.thread.NoResult for void)
    kThreadsUsed = 96  // sys.ThreadsUsed(): whether the program starts threads, a constant once the whole program is checked
};

struct Program {
    std::vector<std::unique_ptr<ModuleFile>> files;  // [0] the program, [1] the prelude std.core, then imported modules
    std::vector<std::unique_ptr<Type>> typeStore;
    // deques: instances of generics are added while other entries are being worked on, so references must stay valid
    std::deque<StructInfo> structs;
    std::deque<EnumInfo> enums;
    std::deque<FuncInfo> funcs;
    std::vector<ConstInfo> consts;
    std::vector<GlobalInfo> globals;
    int mainFunc = -1;
    int panicFn = -1;  // std.core's PanicSite, which every failed run-time check calls
    std::map<std::string, int> preludeFn;  // the std.core helpers the compiler calls itself (StrEq, Utf8Decode, ...)
    // `okayscript build --emit obj` (section 21): no `main` is needed, and a `main` there is an ordinary function.
    bool objectMode = false;
    // The program calls std.arch.linux_x64's ProcessArgs() (std.os's Args): main keeps its argc and argv for it.
    bool usesProcessArgs = false;
    // Threads (design note 30): the program starts threads or has threadlocal variables, so main sets up the main
    // thread's block; the thread-local area's size (a multiple of 16); the functions `spawn` starts (each gets an entry
    // function); std.thread's SpawnBlock, SpawnStart, ThreadEnter and ThreadLeave.
    bool usesThreads = false;
    int tlsSize = 0;
    std::vector<int> spawns;
    std::map<std::string, int> threadFn;
};

// Check the program (the file being built) together with the prelude std.core (from okayscript/std/core.okay) and the
// modules it imports. The trees are moved into the returned Program.
// `files` is the program (file 0), the prelude (file 1), then every module they import, directly or not.
// `target`: on linux-arm64 and windows-x64 each system call must be one the target has (Target.hpp, error OS2031).
std::unique_ptr<Program> CheckProgram(std::vector<std::unique_ptr<ModuleFile>> files,
                                      Target target = Target::LinuxX64, bool objectMode = false);
// objectMode: the files become an object file for a C or C++ program (`--emit obj`, section 21), not an executable.

// Whether a value of type `t` needs cleanup (design note 3.1 rule 1): its type has a Cleanup method or holds a value
// that does. For a checked program (all its types are laid out).
bool TypeNeedsCleanup(const Program& p, const Type* t);
// The checked place `e` is behind a raw pointer (`*p`, `p[i]`, or a field or array element of one).
bool BehindRawPointer(const Expr& e);

}  // namespace native
}  // namespace okayscript
