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
struct Expr;

struct TypeRef {
    enum class Kind { Named, Ptr, Array, Slice } kind = Kind::Named;
    std::string name;               // Named: i32, bool, Vec2, ...
    std::unique_ptr<TypeRef> elem;  // Ptr: ptr<elem>; Array: T[N]; Slice: T[]
    std::unique_ptr<Expr> size;     // Array: the N, a constant expression
    int line = 0;
    int col = 0;
    TypeRef();   // defined below Expr, which the size member needs complete
    ~TypeRef();
};

enum class ExprKind {
    Int,        // text: the digits
    Float,      // text: the number as written ("1.5", "2e10", "1.5e-7"); fvalue is set by the checker
    Char,       // value: the code point of a character literal ('a', '\n', '\u{1F600}')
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
    ArrayLit,   // [a, b, c]: kids are the elements
    Slice,      // kids[0][kids[1] .. kids[2]]: kids[1] or kids[2] may be null (`a[..n]`, `a[i..]`)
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
    __int128 value = 0;      // its value when isConst (a float: its bits, 32 or 64)
    double fvalue = 0;       // a float constant's value
    const Type* convTo = nullptr;  // a float that widens to this type where it is used (f32 to f64)
    int var = -1;            // Name: the local variable's index in its function
    int callee = -1;         // Call: index into the program's functions
    int builtin = 0;         // Call: a Builtin (Check.hpp) instead of a function
    int fieldOffset = 0;     // Field: byte offset in the struct
    int global = -1;         // Name: the module-level variable's index in the program's globals
    std::string qual;        // Name: the module it is looked up in (`lib.LIMIT` becomes Name LIMIT with qual "lib"); "" here
    bool isLength = false;   // Field: `.length` of an array (a constant) or a slice (its second word)
    bool toSlice = false;    // an array used where a slice is wanted: the value is a view of it
};

enum class StmtKind {
    Block, Unsafe, VarDecl, Assign, IncDec, ExprStmt, If, While, Return,
    For,       // init (may be null), expr = the condition (may be null), step (may be null), loop = the body
    ForEach,   // name (the item) [and idxName, the index], expr = the array or slice, loop = the body
    Break, Continue,
    Switch,    // expr = the value; per case i: caseValues[i] (empty: default), body[i] a Block
    Const,     // a local `const`: name, declType (may be null), expr
};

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
    std::unique_ptr<Stmt> loop;    // While, For, ForEach body
    std::unique_ptr<Stmt> init;    // For
    std::unique_ptr<Stmt> step;    // For
    int opLine = 0, opCol = 0;     // Assign, IncDec: where the operator is (panic messages point there)
    // ForEach
    std::string idxName;
    int idxLine = 0, idxCol = 0;
    // Switch: one entry per case, in order
    std::vector<std::vector<std::unique_ptr<Expr>>> caseValues;
    std::vector<int> caseLines, caseCols;

    int var = -1;     // VarDecl, ForEach (the item): filled by the checker
    int idxVar = -1;  // ForEach (the index)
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
    std::unique_ptr<Stmt> body;  // null for an `extern "C"` declaration
    // C interop (design note 6.7, section 21): `export "C"` makes the function callable from C under its own name with
    // the platform's C calling convention; `extern "C"` declares a C function defined elsewhere (no body).
    bool cExport = false;
    bool cExtern = false;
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

// A module-level `const` or variable.
struct GlobalDecl {
    bool isConst = false;
    bool isPublic = false;
    std::string name;
    int line = 0;
    int col = 0;
    std::unique_ptr<TypeRef> type;  // null: from the value
    std::unique_ptr<Expr> init;     // null: a variable starts as zero
};

struct ModuleFile {
    std::string path;  // the file, for messages
    std::string name;  // `module a.b`
    int line = 0;
    int col = 0;
    std::vector<ImportDecl> imports;
    std::vector<StructDecl> structs;
    std::vector<FuncDecl> funcs;
    std::vector<GlobalDecl> globals;
};

inline TypeRef::TypeRef() = default;
inline TypeRef::~TypeRef() = default;

}  // namespace native
}  // namespace okayscript
