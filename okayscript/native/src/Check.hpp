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

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace okayscript {
namespace native {

struct Type {
    enum class Kind { Int, Bool, Str, Void, Struct, Ptr } kind = Kind::Int;
    int size = 0;
    int align = 1;
    bool isSigned = false;
    const Type* elem = nullptr;  // Ptr
    int structId = -1;           // Struct
    std::string name;            // as messages print it: i32, ptr<u8>, Vec2

    bool IsInt() const { return kind == Kind::Int; }
    // Kept in memory and handled by address (copied as bytes): structs and str (a pointer and a length).
    bool IsAggregate() const { return kind == Kind::Struct || kind == Kind::Str; }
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
};

// Calls that are not calls of a function in the program.
enum Builtin { kNoBuiltin = 0, kStrLength = 1, kStrData = 2, kSyscall0 = 10 };  // kSyscall0 + n: SyscallN

struct Program {
    std::vector<std::unique_ptr<ModuleFile>> files;  // [0] the program, then the standard library files
    std::vector<std::unique_ptr<Type>> typeStore;
    std::vector<StructInfo> structs;
    std::vector<FuncInfo> funcs;
    int mainFunc = -1;
};

// Check `program` (the file being built) together with the prelude std.core (`core`, from okayscript/std/core.okay).
// Both trees are moved into the returned Program.
std::unique_ptr<Program> CheckProgram(std::unique_ptr<ModuleFile> program, std::unique_ptr<ModuleFile> core);

}  // namespace native
}  // namespace okayscript
