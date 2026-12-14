#pragma once
// The OkayScript syntax tree: plain data with no value type in it. The parser (Parser.hpp) builds it; the interpreter
// core (Runtime.hpp, a template over the value type) walks it by `kind`. The node set and what each one does are the ones of
// the engine's OkayScriptVM (engine/src/Scripting/OkayScriptVM.cpp) without its engine-only nodes (classes,
// coroutines, events, scene objects). Every node keeps the source line it started on, so runtime errors can say where.
//
// Dump() prints a node as a small S-expression, e.g. `1 + 2 * 3` -> "(+ 1 (* 2 3))", so tests can check the tree's shape.
#include "okayscript/Environment.hpp"
#include "okayscript/Token.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace okayscript {

enum class ExprKind {
    Number,
    String,
    Bool,
    InterpString,
    Var,
    Assign,
    Unary,
    Logical,
    Coalesce,
    NullishAssign,
    Binary,
    Member,
    MemberAssign,
    Cast,
    MethodCall,
    Call,
    Ternary,
    Array,
    Index,
    IndexAssign,
    IndexCompoundAssign,
    Lambda,
    New,
    EventOrCompound,
    Map,
    Catch
};
enum class StmtKind {
    Expr,
    VarDecl,
    Return,
    Break,
    Continue,
    Throw,
    Try,
    Block,
    If,
    While,
    DoWhile,
    Switch,
    For,
    ForEach,
    Multi,
    Yield,
    Destructure,
    Import
};

struct Expr {
    const ExprKind kind;
    int line = 0;
    explicit Expr(ExprKind k) : kind(k) {}
    virtual ~Expr() = default;
    virtual std::string Dump() const = 0;
};
struct Stmt {
    const StmtKind kind;
    int line = 0;
    int column = 0;   ///< 1-based column where the statement starts (0 = not known); runtime errors and the debugger use it
    explicit Stmt(StmtKind k) : kind(k) {}
    virtual ~Stmt() = default;
    virtual std::string Dump() const = 0;
};
template <ExprKind K> struct ExprOf : Expr { ExprOf() : Expr(K) {} };
template <StmtKind K> struct StmtOf : Stmt { StmtOf() : Stmt(K) {} };
using ExprPtr = std::unique_ptr<Expr>;
using StmtPtr = std::unique_ptr<Stmt>;
using StmtList = std::vector<StmtPtr>;

/// How a statement ended: normally, or by return / break / continue. Control flow is a returned status, not an
/// exception, so it costs nothing on the hot path (a `return` value waits in BasicRuntime::retVal).
/// Yield: a generator handed back a value and waits to be resumed (detail/Vm.ipp, only with a generator's state).
enum class Flow : unsigned char { Normal, Return, Break, Continue, Yield };

/// A body compiled to bytecode (Bytecode.hpp), made the first time the body runs and kept with the syntax tree.
struct Chunk;
using ChunkPtr = std::shared_ptr<const Chunk>;

struct FunctionDecl {
    std::string name;
    std::vector<std::string> params;
    std::vector<unsigned char> paramKinds;   ///< `int dmg` converts / checks its argument
    /// `List<int> xs`: the item type its argument is converted to and checked against (CollectionItems; empty, or
    /// one per parameter, 0 for most)
    std::vector<unsigned char> paramItems;
    std::vector<ExprPtr> defaults;           ///< null unless the parameter was written `a = expr`
    StmtList body;
    unsigned char returnKind = 0;            ///< `int Score()` converts what it returns
    int line = 0;
    /// `async function F()` (design note 73): a call makes a task that runs on the script's own scheduler; `await`
    /// inside it waits for another task without holding up the others.
    bool isAsync = false;
    /// A method written `function M(ref this, ..)`: it may change the object it is called on (design note 134).
    bool refThis = false;
    /// `-> ref T` on a method named Get (the `[ ]` operator's read, design note 197): the VM returns the value; only
    /// for the OS2065 shape check, as natively Get must have a `ref` result.
    bool refResult = false;
    /// `ref long n` (design note 139): 1 for each parameter the caller lends to be changed (`F(ref x)`); empty when none.
    /// The call gives back the parameters' last values, which the caller's code writes into its places.
    std::vector<unsigned char> paramRef;
    bool IsRefParam(std::size_t i) const { return i < paramRef.size() && paramRef[i]; }
    /// A parameter written as a plain slice, `long[] xs` (design note 212): as natively, its items may be changed (the
    /// caller's array changes); the name itself is still read only. A `const T[]` is not one. Empty when none.
    std::vector<unsigned char> paramSlice;
    bool IsSliceParam(std::size_t i) const { return i < paramSlice.size() && paramSlice[i]; }
    /// A method of a `struct` written without `ref this` (design note 134): with the typed number model on, its body
    /// may not change the struct, as natively (OS2006). `selfFields` are the struct's field names and
    /// `selfRefMethods` its `ref this` methods, which such a body may not call on itself. Empty otherwise.
    std::vector<std::string> selfFields, selfRefMethods;
    /// `function Max<T: Ordered>(..)` (design note 153): its type parameters, each with its constraint as written
    /// ("" none; "Ordered", "math.Number", ...) and where it stands. Each has a hidden last parameter "__tp_<name>"
    /// that holds the type it stands for in a call (its name as text: "long", "string_view", "P"): given as
    /// `Max<long>(..)` (the parser passes it by name), or worked out from the arguments when the call runs.
    struct TypeParam { std::string name, constraint; int line = 0, column = 0; };
    std::vector<TypeParam> typeParams;
    /// Per parameter: the type parameter it is written as (`T a`: its index), with 0x40 added for `List<T> xs` or
    /// `T[] xs` (its items); -1 for any other parameter. Empty when the function has no type parameters.
    std::vector<signed char> paramTypeParam;
    signed char resultTypeParam = -1;   ///< `-> T`: what it returns is converted to the type T stands for
    /// `Shape s` (design note 156): per parameter, the interface its argument must implement ("" none; empty: none).
    std::vector<std::string> paramIface;
    /// `body` as bytecode, compiled the first time it runs; set when loaded from a bytecode file (body then empty).
    mutable ChunkPtr code;
    /// The defaults as bytecode (null: none), compiled the first time they are used, or loaded with the program.
    mutable std::vector<ChunkPtr> defaultCode;
    /// Parameter i has a default argument (written in the source, or loaded as bytecode).
    bool HasDefault(std::size_t i) const {
        return (i < defaults.size() && defaults[i]) || (i < defaultCode.size() && defaultCode[i]);
    }
};

/// A plain class (`class Item { ... }`, no base type). Instances are maps tagged {"__class": name}, so copies share
/// one object. (A class WITH a base, `class Hero : Behaviour`, is the script itself: its members are hoisted.)
struct FieldDef {
    std::string name;
    unsigned char kind = 0;
    unsigned char items = 0;   ///< `List<int> xs`: the item type its values are converted to and checked against (CollectionItems)
    bool isPublic = false;
    bool isInternal = false;   ///< `internal` (design note 75): any code of the script file (not shown in the Inspector)
    signed char typeParam = -1;   ///< `T v` in `struct Box<T>`: the index of T (design note 153)
    ExprPtr init;
    mutable ChunkPtr initCode;   ///< `init` as bytecode, once used (or loaded: init is then null)
    bool HasInit() const { return init || initCode; }
};
struct MethodDef {
    FunctionDecl decl;
    bool isPublic = false;
    bool isInternal = false;   ///< `internal` (design note 75); neither: private to the class (and the classes extending it)
};
struct UserClass {
    std::string name;
    std::string base;                           ///< `class Dog : Animal`: the plain class it extends ("" = none)
    /// Written `struct`: a value, copied where it is assigned, passed, returned or put in a list or field, as natively
    /// (Op::CopyValue, design note 129); a `class` is shared.
    bool isStruct = false;
    std::vector<FieldDef> fields;
    std::unordered_map<std::string, MethodDef> methods;   ///< also properties: get_Name / set_Name (parameter `value`)
    std::unordered_map<int, MethodDef> ctors;   ///< one constructor per number of arguments
    std::unordered_map<std::string, MethodDef> staticMethods;   ///< `static` methods and `operator +` (named "operator+")
    std::vector<FieldDef> staticFields;         ///< `static` fields: one copy per class (ClassName.field)
    /// `struct Box<T>` (design note 153): its type parameters. `Box<long> { v = 5 }` and `Box<long>(5)` pass the types
    /// as arguments named "__tp_<name>"; each field written as a type parameter is converted to its type.
    std::vector<std::string> typeParams;
    /// `struct P : Shape` (design note 156): the interfaces it implements, as written (an interface: those it extends).
    std::vector<std::string> interfaces;
    /// An `interface` (design note 156): its default bodies are its methods; no object is made of it.
    bool isInterface = false;
};

/// A parsed source file: its top-level statements, its functions (hoisted: callable before their definition) and
/// its plain classes.
struct Program {
    StmtList top;
    std::unordered_map<std::string, FunctionDecl> functions;
    std::unordered_map<std::string, UserClass> classes;
    /// Every name that can be a local variable somewhere in this program: parameters, and names declared (var, a
    /// typed declaration, foreach, catch) inside a function, method, constructor or lambda. A name that is not here
    /// can only be a global, a static or a field, so reading it skips the walk over the call stack's scopes.
    std::unordered_set<std::string> localNames;
    mutable ChunkPtr topCode;   ///< `top` as bytecode, once it has run
    /// Loaded from a bytecode file (BytecodeFile.hpp): every body is bytecode and the syntax tree is empty.
    bool fromBytecode = false;
    bool topNonEmpty = false;   ///< (bytecode) the source had top-level statements
};
/// The program has top-level statements (the engine's "bare script" rule), source or bytecode.
inline bool HasTopLevel(const Program& p) { return p.fromBytecode ? p.topNonEmpty : !p.top.empty(); }
/// Fill prog.localNames (ParseSource does this).
void CollectLocalNames(Program& prog);
/// The names a function or lambda body declares (var, typed declarations, foreach, catch), in the order they first
/// appear, not looking into lambdas; `statics` gets the ones declared `static`. The compiler gives these slots.
void CollectBodyLocals(const StmtList& body, std::vector<std::string>& names, std::unordered_set<std::string>& statics);
/// With the typed number model on (design note 145, as natively): every variable declared with a type and no value
/// (VarDeclStmt::noValue) is set on every path before it is read, and before a lambda that uses it is made. Throws
/// ScriptError OS2007 at the first read that is not (the earliest in the file).
void CheckSetBeforeUse(const Program& prog);
/// The locals of a function or lambda (its parameters and the names its body declares) that a lambda inside it uses:
/// they live in a shared box, so the lambda still has them after the function returns (closures, by reference).
void CollectCapturedNames(const std::vector<std::string>& params, const StmtList& body, std::unordered_set<std::string>& out);
/// The expression `e` (a lambda's body aside) assigns the name `n`: `n = ..`, `n ??= ..`, `n += ..` (design note 241).
bool AssignsName(const Expr& e, const std::string& n);

// ---- Expressions -------------------------------------------------------------------------------------------------
struct NumberExpr : ExprOf<ExprKind::Number> {
    double v;
    bool isInt = false;     ///< written 123L: a 64-bit whole number (iv)
    std::int64_t iv = 0;
    /// No fraction and no exponent (42, 0xFF): a whole number, `whole` its exact value; `wholeFits` is false when it
    /// is past 64 bits (the typed number model refuses it). The typed model reads these; the engine's rules read `v`.
    bool isWhole = false;
    bool wholeFits = true;
    std::uint64_t whole = 0;
    /// A number the parser makes itself (the 1 of `x++`) is whole when it has no fraction; a literal's token decides.
    explicit NumberExpr(double x) : v(x) {
        if (x >= 0 && x < 9007199254740992.0 && x == (double)(std::uint64_t)x) { isWhole = true; whole = (std::uint64_t)x; }
    }
    std::string Dump() const override;
};
struct StringExpr : ExprOf<ExprKind::String> {
    std::string v;
    /// A character literal ('a'): `v` is its UTF-8 bytes, `codePoint` its code point. The engine's rules keep it as
    /// text; the typed number model makes it a char.
    bool isChar = false;
    std::uint32_t codePoint = 0;
    explicit StringExpr(std::string s) : v(std::move(s)) {}
    std::string Dump() const override;
};
struct BoolExpr : ExprOf<ExprKind::Bool> { bool v; explicit BoolExpr(bool b) : v(b) {} std::string Dump() const override; };
/// $"text {expr} more"
struct InterpStringExpr : ExprOf<ExprKind::InterpString> {
    struct Seg { bool isExpr; std::string lit; ExprPtr expr; };
    std::vector<Seg> segs;
    void AddLiteral(const std::string& s) { if (!s.empty()) segs.push_back({false, s, nullptr}); }
    void AddExpr(ExprPtr e) { segs.push_back({true, "", std::move(e)}); }
    std::string Dump() const override;
};
/// A name; dotted names (`list.Count`, `Math.PI`) are one token and read a property of a variable, or a global.
struct VarExpr : ExprOf<ExprKind::Var> {
    std::string n;
    bool dotted = false;      ///< has a '.' (worked out once here, not on every read)
    bool thisPrefix = false;  ///< starts with "this."
    int column = 0;           ///< where the name is written (0: not known), for the error of a name nothing declared
    bool emitTarget = false;  ///< the event of `emit Name(..)` (a function's name there gets emit's own error)
    explicit VarExpr(std::string s) : n(std::move(s)) {
        dotted = n.find('.') != std::string::npos;
        thisPrefix = n.rfind("this.", 0) == 0;
    }
    std::string Dump() const override;
};
struct AssignExpr : ExprOf<ExprKind::Assign> {
    std::string n; ExprPtr value;
    bool plain = true;   ///< no '.' and no "this." prefix (worked out once here, not on every assignment)
    AssignExpr(std::string s, ExprPtr e) : n(std::move(s)), value(std::move(e)) {
        plain = n.find('.') == std::string::npos;
    }
    std::string Dump() const override;
};
struct UnaryExpr : ExprOf<ExprKind::Unary> {
    Tok op; ExprPtr e;
    UnaryExpr(Tok o, ExprPtr x) : op(o), e(std::move(x)) {}
    std::string Dump() const override;
};
/// && and || (the right side is only worked out when it decides the result).
struct LogicalExpr : ExprOf<ExprKind::Logical> {
    Tok op; ExprPtr l, r;
    LogicalExpr(Tok o, ExprPtr a, ExprPtr b) : op(o), l(std::move(a)), r(std::move(b)) {}
    std::string Dump() const override;
};
/// a ?? b
struct CoalesceExpr : ExprOf<ExprKind::Coalesce> {
    ExprPtr l, r;
    CoalesceExpr(ExprPtr a, ExprPtr b) : l(std::move(a)), r(std::move(b)) {}
    std::string Dump() const override;
};
/// x ??= value
struct NullishAssignExpr : ExprOf<ExprKind::NullishAssign> {
    std::string n; ExprPtr value;
    NullishAssignExpr(std::string s, ExprPtr e) : n(std::move(s)), value(std::move(e)) {}
    std::string Dump() const override;
};
struct BinaryExpr : ExprOf<ExprKind::Binary> {
    Tok op; ExprPtr l, r;
    bool postfixUndo = false;   ///< `x++` as a value: (x = x + 1) - 1; as a statement only l runs
    BinaryExpr(Tok o, ExprPtr a, ExprPtr b) : op(o), l(std::move(a)), r(std::move(b)) {}
    std::string Dump() const override;
};
/// expr.member (after `)` or `]`)
struct MemberExpr : ExprOf<ExprKind::Member> {
    ExprPtr obj; std::string name; bool safe = false;
    MemberExpr(ExprPtr o, std::string n, bool s = false) : obj(std::move(o)), name(std::move(n)), safe(s) {}
    std::string Dump() const override;
};
/// expr.member = value (a map's entry)
struct MemberAssignExpr : ExprOf<ExprKind::MemberAssign> {
    ExprPtr obj; std::string name; ExprPtr value;
    MemberAssignExpr(ExprPtr o, std::string n, ExprPtr v) : obj(std::move(o)), name(std::move(n)), value(std::move(v)) {}
    std::string Dump() const override;
};
/// (int)x, (float)x, (string)x, (bool)x, (char)x
struct CastExpr : ExprOf<ExprKind::Cast> {
    std::string type; ExprPtr e;
    CastExpr(std::string t, ExprPtr x) : type(std::move(t)), e(std::move(x)) {}
    std::string Dump() const override;
};
/// expr.Method(args): a method of a string, list, map or number.
struct MethodCallExpr : ExprOf<ExprKind::MethodCall> {
    ExprPtr obj; std::string name; std::vector<ExprPtr> args; bool safe = false;
    MethodCallExpr(ExprPtr o, std::string n, bool s = false) : obj(std::move(o)), name(std::move(n)), safe(s) {}
    std::string Dump() const override;
};
/// name(args) or name(param: value, ...)
struct CallExpr : ExprOf<ExprKind::Call> {
    std::string name; std::vector<ExprPtr> args;
    std::vector<std::string> argNames;   ///< parallel to args; empty string = positional
    explicit CallExpr(std::string n) : name(std::move(n)) {}
    std::string Dump() const override;
};
struct TernaryExpr : ExprOf<ExprKind::Ternary> {
    ExprPtr cond, a, b;
    TernaryExpr(ExprPtr c, ExprPtr x, ExprPtr y) : cond(std::move(c)), a(std::move(x)), b(std::move(y)) {}
    std::string Dump() const override;
};
/// `F(x) catch v` (as natively): the call's value, or v when it throws (design note 182)
struct CatchExpr : ExprOf<ExprKind::Catch> {
    ExprPtr e, orElse;
    /// `try F(x)` whose error E becomes the case `Case(from E e)` of the enum the code throws (design note 234): orElse
    /// is not used; the error E is thrown again as fromEnum.fromCase(e), any other error goes on.
    std::string fromErr, fromEnum, fromCase;
    double fromValue = 0;   ///< the case's number
    CatchExpr(ExprPtr x, ExprPtr y) : e(std::move(x)), orElse(std::move(y)) {}
    std::string Dump() const override;
};
/// [a, b, c] and { a, b, c }
struct ArrayExpr : ExprOf<ExprKind::Array> { std::vector<ExprPtr> elems; std::string Dump() const override; };
/// {"key": value, name: value}: a new map (a bare name before ':' is the key as text). `{}` stays an empty list.
struct MapExpr : ExprOf<ExprKind::Map> {
    std::vector<std::string> keys;
    std::vector<ExprPtr> values;
    std::string Dump() const override;
};
/// list[i], map["key"]
struct IndexExpr : ExprOf<ExprKind::Index> {
    ExprPtr arr, index; bool safe = false;
    IndexExpr(ExprPtr a, ExprPtr i, bool s = false) : arr(std::move(a)), index(std::move(i)), safe(s) {}
    std::string Dump() const override;
};
struct IndexAssignExpr : ExprOf<ExprKind::IndexAssign> {
    ExprPtr arr, index, value;
    IndexAssignExpr(ExprPtr a, ExprPtr i, ExprPtr v) : arr(std::move(a)), index(std::move(i)), value(std::move(v)) {}
    std::string Dump() const override;
};
/// list[i] op= value, list[i]++
struct IndexCompoundAssignExpr : ExprOf<ExprKind::IndexCompoundAssign> {
    ExprPtr arr, index, value; Tok op;
    IndexCompoundAssignExpr(ExprPtr a, ExprPtr i, Tok o, ExprPtr v)
        : arr(std::move(a)), index(std::move(i)), value(std::move(v)), op(o) {}
    std::string Dump() const override;
};
/// x => x * 2, (a, b) => { ... }. A lambda does not capture: it runs on top of the scopes of the code that calls it.
struct LambdaExpr : ExprOf<ExprKind::Lambda> {
    int id = 0;
    int column = 0;   ///< where it starts (0: not known), for OS2007 on a name it uses that is not set yet
    std::vector<std::string> params;
    /// `(long n, List<int> xs) =>`: each parameter's declared kind and list or map item type (CollectionItems), as a
    /// function's (design note 135); empty when none is written.
    std::vector<unsigned char> paramKinds, paramItems;
    std::vector<ExprPtr> defaults;
    StmtList body;   ///< compiled with the code that makes the lambda (LambdaProto in Bytecode.hpp)
    bool owning = false;   ///< `own (x) => ..`: it keeps copies of the values it uses (design note 232)
    std::string Dump() const override;
};

/// new Item(args): a plain class instance.
struct NewExpr : ExprOf<ExprKind::New> {
    std::string type; std::vector<ExprPtr> args;
    std::vector<std::string> argNames;   ///< parallel to args (design note 75: `new P(h: 3)`); empty string = positional
    explicit NewExpr(std::string t) : type(std::move(t)) {}
    std::string Dump() const override;
};
/// `name += rhs` / `name -= rhs`: subscribes / unsubscribes a function or lambda to the event `name` when rhs is one
/// (OnHit += Handler), and is plain compound assignment otherwise (score += 1).
struct EventOrCompoundExpr : ExprOf<ExprKind::EventOrCompound> {
    std::string name; ExprPtr rhs; bool remove; Tok bin;
    EventOrCompoundExpr(std::string n, ExprPtr r, bool rem, Tok b) : name(std::move(n)), rhs(std::move(r)), remove(rem), bin(b) {}
    std::string Dump() const override;
};

// ---- Statements --------------------------------------------------------------------------------------------------
struct ExprStmt : StmtOf<StmtKind::Expr> { ExprPtr e; explicit ExprStmt(ExprPtr x) : e(std::move(x)) {} std::string Dump() const override; };
struct VarDeclStmt : StmtOf<StmtKind::VarDecl> {
    std::string n; ExprPtr init; unsigned char kind = KAny;
    /// The first part of `for (int i = 0; ...)`: the engine's rules keep its variable untyped, as they always did; the
    /// typed number model gives it its type (`for (long i ...)` is a long).
    bool loopInit = false;
    /// Written with a type and no value (`long x`, `long? x`, `List<int> xs`): with the typed number model on it must be
    /// set on every path before it is read, as natively (OS2007, design note 145; CheckSetBeforeUse).
    bool noValue = false;
    VarDeclStmt(std::string s, ExprPtr e, unsigned char k = KAny) : n(std::move(s)), init(std::move(e)), kind(k) {}
    std::string Dump() const override;
};
struct ReturnStmt : StmtOf<StmtKind::Return> { ExprPtr e; explicit ReturnStmt(ExprPtr x) : e(std::move(x)) {} std::string Dump() const override; };
/// `break` / `continue`, or `break rows` for the loop named `rows: for ..` (design note 137).
struct BreakStmt : StmtOf<StmtKind::Break> { std::string label; std::string Dump() const override; };
struct ContinueStmt : StmtOf<StmtKind::Continue> { std::string label; std::string Dump() const override; };
struct ThrowStmt : StmtOf<StmtKind::Throw> { ExprPtr e; explicit ThrowStmt(ExprPtr x) : e(std::move(x)) {} std::string Dump() const override; };
/// try { ... } catch (e) { ... } finally { ... }. The catch variable holds the error's message, or the value a script
/// threw when that is not text; `catch (Error e)` (any type word) holds an error object {message, line, value}.
/// `finally` runs however the body is left (normally, by an error, return, break or continue).
struct TryStmt : StmtOf<StmtKind::Try> {
    StmtList body, catchB, finallyB; std::string catchVar; bool hasCatch = false;
    bool typedCatch = false;   ///< `catch (Exception e)`: e is an error object
    bool hasFinally = false;
    std::string Dump() const override;
};
struct BlockStmt : StmtOf<StmtKind::Block> { StmtList body; std::string Dump() const override; };
struct IfStmt : StmtOf<StmtKind::If> { ExprPtr cond; StmtList thenB, elseB; std::string Dump() const override; };
// `label`: the loop's name, `rows: while (..)` (design note 137; empty when it has none).
struct WhileStmt : StmtOf<StmtKind::While> { ExprPtr cond; StmtList body; std::string label; std::string Dump() const override; };
struct DoWhileStmt : StmtOf<StmtKind::DoWhile> { ExprPtr cond; StmtList body; std::string label; std::string Dump() const override; };
/// switch (x) { case 1: ...; default: ... }: a case with statements ends the switch (no fall-through, design notes
/// 128 and 136); a case with none shares the next one's.
struct SwitchStmt : StmtOf<StmtKind::Switch> {
    struct Case { ExprPtr match; StmtList body; bool isDefault = false; };
    ExprPtr subject; std::vector<Case> cases;
    std::string Dump() const override;
};
/// for (init; cond; step) body. The init runs in the current scope (function-level scoping).
struct ForStmt : StmtOf<StmtKind::For> { StmtPtr init; ExprPtr cond; ExprPtr step; StmtList body; std::string label; std::string Dump() const override; };
/// for x in list / foreach (var x in list): a list's items, or a map's keys (or {Key, Value} pairs).
struct ForEachStmt : StmtOf<StmtKind::ForEach> {
    std::string var; ExprPtr iterable; StmtList body; bool pairs = false;
    std::string label;   ///< `cells: foreach (..)` (design note 137)
    /// `for i in lo..hi` and `repeat n` (owner point 6, design note 125), as the native compiler has them: when set,
    /// `iterable` is lo and this is hi (b not included). hi is worked out first and once, then lo; both must be whole
    /// numbers and get one type (Op::RangeStart); `var` (empty for `repeat`) is read only in the body. The two hidden
    /// locals hold the next number and the end.
    ExprPtr rangeEnd;
    std::string counterVar, endVar;
    bool repeatCount = false;   ///< `repeat n`: the errors name `repeat`
    std::string Dump() const override;
};
/// int a = 1, b = 2;
struct MultiStmt : StmtOf<StmtKind::Multi> { StmtList list; std::string Dump() const override; };

/// yield return <wait>; (a coroutine hands control back to its host), or `yield <value>;` in a generator: a function
/// with a `yield <value>` returns a generator that runs its body a step at a time (for x in gen(), g.next()).
struct YieldStmt : StmtOf<StmtKind::Yield> { ExprPtr e; bool generator = false; std::string Dump() const override; };
/// var [a, b] = list / var {x, y} = map / var {x: px} = map, and without `var` the same as assignments ([a, b] = [b, a]).
struct DestructureStmt : StmtOf<StmtKind::Destructure> {
    std::vector<std::string> names;   ///< the variables, in order ("" = skip this item: `_`)
    std::vector<std::string> keys;    ///< map pattern: the key each name reads (else empty)
    bool isMap = false;
    bool declare = true;              ///< `var [...] =` declares; `[...] =` assigns
    ExprPtr init;
    std::string Dump() const override;
};
/// import "file.okay" [as name]: runs the file once in its own namespace and binds name (default: the file's stem)
/// to a map of its globals and functions.
struct ImportStmt : StmtOf<StmtKind::Import> {
    std::string path, alias;
    bool library = false;   ///< `import okay.<name>`: a standard library module (path is "okay.<name>")
    std::string Dump() const override;
};
/// The S-expression of a statement list: "(block s1 s2 ...)".
std::string DumpList(const StmtList& list);

} // namespace okayscript
