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
    enum class Kind { Int, Bool, Str, Void, Struct, Ptr, Array, Slice, Float, Char } kind = Kind::Int;
    int size = 0;
    int align = 1;
    bool isSigned = false;
    const Type* elem = nullptr;  // Ptr, Array, Slice
    long long count = 0;         // Array: the number of elements
    int structId = -1;           // Struct
    std::string name;            // as messages print it: i32, ptr<u8>, Vec2

    bool IsInt() const { return kind == Kind::Int; }
    bool IsFloat() const { return kind == Kind::Float; }  // f32 or f64: size 4 or 8, held as its IEEE 754 bits
    bool IsChar() const { return kind == Kind::Char; }    // a Unicode scalar value in 32 bits
    // Kept in memory and handled by address (copied as bytes): structs, arrays, and str and slices (a pointer and a
    // length, 16 bytes).
    bool IsAggregate() const {
        return kind == Kind::Struct || kind == Kind::Str || kind == Kind::Array || kind == Kind::Slice;
    }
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
};

struct VarInfo {
    std::string name;
    const Type* type = nullptr;
    bool isParam = false;
    bool addrTaken = false;  // `&x` somewhere: kept in memory, not in a register
    bool readOnly = false;   // a `foreach` item or index: it can be read, not changed
    int line = 0;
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
};

// Calls that are not calls of a function in the program.
enum Builtin {
    kNoBuiltin = 0, kStrLength = 1, kStrData = 2, kFramePointer = 3, kTraceTable = 4,
    kStrFind = 5, kStrStarts = 6, kStrEnds = 7,  // s.find(t), s.startsWith(t), s.endsWith(t): std.core helpers
    kStrEq = 8,                                  // a == b and a != b on strs (std.core's StrEq)
    kSyscall0 = 10,
    // std.math intrinsics (section 21): math.Sqrt and math.Floor of f32/f64; math.WrappingAdd, WrappingSub and
    // WrappingMul of two values of one integer type, which wrap (two's complement) also in debug builds.
    kMathSqrt = 30, kMathFloor = 31, kWrapAdd = 32, kWrapSub = 33, kWrapMul = 34
};  // kSyscall0 + n: SyscallN  // kSyscall0 + n: SyscallN

struct Program {
    std::vector<std::unique_ptr<ModuleFile>> files;  // [0] the program, [1] the prelude std.core, then imported modules
    std::vector<std::unique_ptr<Type>> typeStore;
    std::vector<StructInfo> structs;
    std::vector<FuncInfo> funcs;
    std::vector<ConstInfo> consts;
    std::vector<GlobalInfo> globals;
    int mainFunc = -1;
    int panicFn = -1;  // std.core's PanicSite, which every failed run-time check calls
    std::map<std::string, int> preludeFn;  // the std.core helpers the compiler calls itself (StrEq, Utf8Decode, ...)
    // `okayscript build --emit obj` (section 21): no `main` is needed, and a `main` there is an ordinary function.
    bool objectMode = false;
};

// Check the program (the file being built) together with the prelude std.core (from okayscript/std/core.okay) and the
// modules it imports. The trees are moved into the returned Program.
// `files` is the program (file 0), the prelude (file 1), then every module they import, directly or not.
// `target`: on linux-arm64 and windows-x64 each system call must be one the target has (Target.hpp, error OS2031).
std::unique_ptr<Program> CheckProgram(std::vector<std::unique_ptr<ModuleFile>> files,
                                      Target target = Target::LinuxX64, bool objectMode = false);
// objectMode: the files become an object file for a C or C++ program (`--emit obj`, section 21), not an executable.

}  // namespace native
}  // namespace okayscript
