#pragma once
// The syntax tree of a module file (design note 1.4, the stage 2 part of the grammar). The checker (Check.hpp) fills
// the "filled by the checker" fields; the lowering (Lower.hpp) reads them. Our own code.
//
// After PR #1517 merges, these nodes move into okayscript/include/okayscript/Ast.hpp next to the script nodes (design
// note 6.1: one syntax tree, module nodes beside script nodes); until then they live here so #1517's Ast.hpp is not
// touched.
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace okayscript {
namespace native {

struct Type;  // Check.hpp

struct TypeRef {
    enum class Kind { Named, Ptr } kind = Kind::Named;
    std::string name;               // Named: i32, bool, Vec2, ...
    std::unique_ptr<TypeRef> elem;  // Ptr: ptr<elem>
    int line = 0;
    int col = 0;
};

enum class ExprKind {
    Int,        // text: the digits
    Bool,       // boolValue
    Str,        // text: the bytes
    Name,       // text
    Unary,      // op ("-", "!", "*" deref, "&" address-of); kids[0]
    Binary,     // op; kids[0], kids[1]  (arithmetic, bits, shifts, comparisons, && ||)
    Call,       // kids[0] the callee (Name or Field), kids[1..] the arguments
    Field,      // kids[0].text
    Index,      // kids[0][kids[1]]
    Cast,       // kids[0] as type
    StructLit,  // text: struct name; fieldNames[i] = kids[i]
};

struct Expr {
    ExprKind kind = ExprKind::Int;
    int line = 0;
    int col = 0;
    std::string text;
    std::string op;
    bool boolValue = false;
    std::vector<std::unique_ptr<Expr>> kids;
    std::vector<std::string> fieldNames;
    std::vector<int> fieldLines, fieldCols;
    std::unique_ptr<TypeRef> type;  // Cast
    bool parens = false;            // written inside ( )

    // Filled by the checker.
    const Type* ty = nullptr;
    bool isConst = false;    // a number known at compile time (literal arithmetic)
    __int128 value = 0;      // its value when isConst
    int var = -1;            // Name: the local variable's index in its function
    int callee = -1;         // Call: index into the program's functions
    int builtin = 0;         // Call: a Builtin (Check.hpp) instead of a function
    int fieldOffset = 0;     // Field: byte offset in the struct
};

enum class StmtKind { Block, Unsafe, VarDecl, Assign, IncDec, ExprStmt, If, While, Return };

struct Stmt {
    StmtKind kind = StmtKind::Block;
    int line = 0;
    int col = 0;
    std::vector<std::unique_ptr<Stmt>> body;  // Block, Unsafe, While body (as one Block), If then/else
    // VarDecl
    std::string name;
    int nameLine = 0, nameCol = 0;
    std::unique_ptr<TypeRef> declType;  // null for `var`
    // VarDecl init, Assign rhs, Return value, ExprStmt, If/While condition
    std::unique_ptr<Expr> expr;
    std::unique_ptr<Expr> target;  // Assign, IncDec
    std::string op;                // Assign: "=", "+=", ...; IncDec: "++" or "--"
    std::unique_ptr<Stmt> thenS;   // If
    std::unique_ptr<Stmt> elseS;   // If (may be null)
    std::unique_ptr<Stmt> loop;    // While

    int var = -1;  // VarDecl: filled by the checker
};

struct Param {
    std::unique_ptr<TypeRef> type;
    std::string name;
    int line = 0;
    int col = 0;
};

struct FuncDecl {
    std::string name;
    int line = 0;
    int col = 0;
    bool isPublic = false;
    bool isUnsafe = false;
    std::unique_ptr<TypeRef> result;  // null: void
    std::vector<Param> params;
    std::unique_ptr<Stmt> body;
};

struct FieldDecl {
    std::unique_ptr<TypeRef> type;
    std::string name;
    int line = 0;
    int col = 0;
};

struct StructDecl {
    std::string name;
    int line = 0;
    int col = 0;
    bool isPublic = false;
    std::vector<FieldDecl> fields;
};

struct ImportDecl {
    std::string path;
    std::string alias;
    int line = 0;
    int col = 0;
};

struct ModuleFile {
    std::string path;  // the file, for messages
    std::string name;  // `module a.b`
    int line = 0;
    int col = 0;
    std::vector<ImportDecl> imports;
    std::vector<StructDecl> structs;
    std::vector<FuncDecl> funcs;
};

}  // namespace native
}  // namespace okayscript
