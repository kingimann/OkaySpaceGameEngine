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
struct FuncDecl;
struct Stmt;
struct Pattern;

struct Attribute;  // below Expr
using Attributes = std::vector<std::shared_ptr<Attribute>>;

// Who may use a declaration (owner point 3, design note 75). A member (field, method, constructor, property, accessor)
// with no word is Private: only the code of its own type (its methods, constructor, destructor, accessors, and the
// `extend` blocks of the module that declares it) may use it. Internal: any code of the same module. Public: any code.
// A top-level item with no word is visible in its own module only (Private and Internal mean the same there).
// `protected` is refused (OS2191): OkayScript types do not inherit, so there is nothing for it to mean.
enum class Visibility : unsigned char { Private, Internal, Public };
inline const char* VisibilityWord(Visibility v) {
    return v == Visibility::Public ? "public" : v == Visibility::Internal ? "internal" : "private";
}

struct TypeRef {
    // Value (design note 122): a number given for a `const` type parameter (`Fixed<int, 4>`, `Fixed<int, N * 2>`); `size`
    // holds it. A single name (`Fixed<int, SIZE>`) stays Named: the checker reads it as a constant there.
    enum class Kind { Named, Ptr, Array, Slice, Func, Value } kind = Kind::Named;
    std::string name;               // Named: int, bool, Vec2, ...
    std::unique_ptr<TypeRef> elem;  // Ptr: ptr<elem>; Array: T[N]; Slice: T[]; Func: the result (null: void)
    std::unique_ptr<Expr> size;     // Array: the N, a constant expression
    std::vector<std::unique_ptr<TypeRef>> args;  // Named: the type arguments of a generic (`List<int>`); Func: parameters
    bool cFunc = false;  // Func written `extern "C" (T, U) => R`: a C function pointer (design note 41)
    bool readOnly = false;  // Slice written `const T[]` (a parameter's type, design note 210): its items are only read
    std::unique_ptr<TypeRef> error;  // Func written `(T) => R throws E`: a function value whose call can fail (note 50)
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
    ArrayLit,   // [a, b, c]: kids are the elements; with op ":" a map literal {k: v, ..}: kids are key, value, key, ..
                // (design note 126; where a List<T> or a Map<K, V> is wanted the checker makes it a Query that fills one)
    Slice,      // kids[0][kids[1] .. kids[2]]: kids[1] or kids[2] may be null (`a[..n]`, `a[i..]`)
    IsType,     // kids[0] is T: `type` is T; `text` names the struct it is seen as, in `if (x is T name)`
    Lambda,     // (T a, U b) => expr, (a, b) => { ... }, own (..) => ..: `lambda`; after checking, kids are the names it
                // captures (as the code around it sees them)
    // Expressiveness round E1 (2026-12-05):
    IfExpr,     // if (kids[0]) kids[1] else kids[2]: a value; op "?." when it is `a?.b` read as
                // `if (a is Has($o)) $o.b else None`
    MatchExpr,  // match (kids[0]) { pattern => kids[1 + i] }: `stmt` holds the arms (patterns and guards; no bodies)
    Leave,      // `throw E.Case`, or `return v` / `continue` / `break` after `catch`: `stmt` is that statement; it gives
                // no value (the code after it does not run)
    Coalesce,   // kids[0] ?? kids[1]: the value inside a `T?`, or kids[1] (only worked out when kids[0] is None)
    With,       // kids[0] with { fieldNames[i] = kids[1 + i] }: a copy of kids[0] (moved when it needs cleanup) with
                // those fields changed
    // Round E3 (2026-12-05):
    AttrRef,    // `@name` or `@name(args)` as an argument of okay.meta's queries (`f.Has(@json)`): `attr` holds it
    // Round E5 (2026-12-05):
    Interp,     // $"text {hole} text {hole:marks}": kids are the holes, fieldNames the texts around them (one more than
                // the holes), `marks` each hole's format marks. Checked into `stmt`, a block of appends into the hidden
                // string variable `var` (the value), or written straight into a string by `s.Append($"..")`
    // Round E6 (2026-12-05):
    Range,      // kids[0] .. kids[1]: the whole numbers from kids[0] up to, not including, kids[1]; walked by `for i in`,
                // `foreach`, or a query (`(0..n).Convert(..)`), not a value of its own
    Tuple,      // (a, b, ..): a value of an unnamed tuple type (T, U, ..); kids are the items
    Query,      // a query (`xs.Keep(..).Total()`) compiled into the loop written by hand: `stmt` is that code, which sets
                // the hidden variable `var` (the value); kids[0] is the source, for the view rule
    // async and await (design note 73):
    Await,      // await kids[0]: the task's result once it has ended (`try await t`, `await t catch v` as for a call);
                // only in an `async function`, as a whole statement, a variable's value, an assignment or a `return`
};

// A hole's format marks (round E5, X7, owner default 10): our own short set, in this order:
// [x|X] hex digits (lower or upper case; a width is the digit count, filled with zeros), [+] a sign on positive
// numbers too, [0] fill a width with zeros (after the sign), [width] at least this many bytes (spaces on the left),
// [.N] N digits after the point (float and double). `{id:x16}`, `{hp:+}`, `{n:08}`, `{t:.3}`, `{v:+10.2}`.
struct FormatMarks {
    char hex = 0;        // 'x', 'X' or 0
    bool plus = false;
    bool zero = false;
    int width = 0;       // 0: none
    int decimals = -1;   // -1: none
};
// Read `text` (what follows the hole's ':') into `out`; "" or what is wrong with it.
std::string ReadFormatMarks(const std::string& text, FormatMarks& out);

// Design note 98: two places a call is given that may be the same item of a List (`F(ref xs.At(i), ref xs.At(j))`):
// the call panics when they are (address of kids[a] - address of kids[b] == delta; kid 0 is the receiver).
struct SameItemCheck {
    int a = 0;
    int b = 0;
    long long delta = 0;
};
inline constexpr const char* kSameItemMessage = "the same List item is given twice to one call that changes it with `ref`";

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
    bool refArg = false;            // a call argument written `ref x` (design note 3.1 rule 3)
    bool ownArg = false;            // a call argument written `own x`
    bool spawn = false;             // a Call written `spawn F(args)`: F runs on a new thread (design note 30)
    // Typed errors (design note 35): a Call of a function that `throws` is written `try F(args)` (1: the error goes to
    // the enclosing `try { } catch` block, or up to the caller) or `F(args) catch value` (2: on an error the call gives
    // `orElse` instead).
    int tryKind = 0;
    std::unique_ptr<Expr> orElse;
    std::vector<std::unique_ptr<TypeRef>> typeArgs;  // Name or Field callee: `Max<long>(..)`, `List<int>()`
    // Call (owner point 8, design note 75): `F(1, height: 4)`: argNames[i] names kids[i + 1] ("" for a positional
    // argument), at argNameLines/argNameCols. Empty when no argument is named. The checker puts the arguments in
    // parameter order (the same tree a positional call gives) and clears these.
    std::vector<std::string> argNames;
    std::vector<int> argNameLines, argNameCols;

    // Filled by the checker.
    const Type* ty = nullptr;
    bool isConst = false;    // a number known at compile time (literal arithmetic)
    __int128 value = 0;      // its value when isConst (a float: its bits, 32 or 64)
    double fvalue = 0;       // a float constant's value
    const Type* convTo = nullptr;  // a float that widens to this type where it is used (float to double)
    int var = -1;            // Name: the local variable's index in its function
    int callee = -1;         // Call: index into the program's functions
    int builtin = 0;         // Call: a Builtin (Check.hpp) instead of a function
    int fieldOffset = 0;     // Field: byte offset in the struct
    int global = -1;         // Name: the module-level variable's index in the program's globals
    std::string qual;        // Name: the module it is looked up in (`lib.LIMIT` becomes Name LIMIT with qual "lib"); "" here
    bool isLength = false;   // Field: `.length` of an array (a constant) or a slice (its second word)
    bool toSlice = false;    // an array used where a slice is wanted: the value is a view of it
    int thisMode = -1;       // Call of a method: how the receiver (kids[0]->kids[0]) is passed (a ParamMode)
    int variant = -1;        // an enum case: its index
    const Type* made = nullptr;  // kMake, kSizeOf, kNeedsCleanup: the type
    bool moveFrom = false;   // Name: the value moves out of this variable here (its cleanup will not run)
    bool dropAfter = false;  // a new value that needs cleanup, only lent: it is cleaned up when the statement ends
    bool refPlace = false;   // Call of a function with a `ref` result: the call names a place (it yields its address)
    std::vector<SameItemCheck> sameItem;  // Call (filled by the checker, design note 98): run-time checks before the call
    bool defaultArg = false; // a call argument the call left out: a copy of the parameter's default value (section 29)
    bool fromIndex = false;  // Call: `x[i]` on a struct, turned into x.Get(i) (or x.At(i) where a place is changed)
    bool prechecked = false; // checked already (an operator's left side, looked at before it was turned into a call)
    std::shared_ptr<FuncDecl> lambda;  // Lambda: its parameters (a parameter's type may be left out) and body
    const Type* boxTo = nullptr;  // filled by the checker: this struct value becomes a value of this interface
    bool boxOwn = true;      // boxTo: the interface value owns the struct (moved in); else it only looks at it (lent)
    bool owning = false;     // Lambda written `own (..) => ..`: it keeps copies of what it captures (section 29)
    bool borrowing = false;  // Lambda (filled by the checker): it captures names by reference, so it cannot be kept
    // Classes (design note 38), filled by the checker: `retain` a class reference copied out of a place (the copy adds
    // one to the object's count); `weakField` a Field that reads a `weak` field (its value is `T?`).
    bool retain = false;
    bool weakField = false;
    // SIMD vectors (design note 61), filled by the checker: the operation of a kVecOp (a VecOpCode, Check.hpp) and the
    // lane numbers of a Shuffle.
    int vecOp = 0;
    std::vector<int> vecPick;
    // Expressiveness round E1.
    std::shared_ptr<Stmt> stmt;        // MatchExpr: a Match statement holding the arms; Leave: the statement it runs
    std::shared_ptr<Pattern> pattern;  // IsType written `x is Case(..)`: the pattern tested on an enum value
    int errFrom = -1;                  // filled by the checker: a `try` call whose error becomes case errFrom of errTo
    const Type* errTo = nullptr;       // (an enum case written `Case(from E e)`)
    // Round E3 (okay.meta, design note 67).
    std::shared_ptr<Attribute> attr;   // AttrRef
    bool metaField = false;  // Field made by a `when foreach` over meta.Fields: it may read a field in a default body
    int caseField = -1;      // Field made by `f.Get(v)` over a case's fields: v is an enum, read as case caseField
    int caseMake = -1;       // Call (or Field) made by `c.Make(..)`: the case caseMake of the enum `made`
    // Round E5 (interpolation).
    std::vector<FormatMarks> marks;  // Interp: per hole
};

// `@name` or `@name(args)` before a declaration (design note 1.4 `attribute`; round E3, design note 67): read by the
// compiler (`@packed`, `@align(16)` change a struct's layout) and by okay.meta (`f.Has(@name)`); otherwise it changes
// nothing. `name` may be qualified (`@lib.name`). An argument is a constant or a plain word (kept as a Name).
struct Attribute {
    std::string name;
    int line = 0;
    int col = 0;
    std::vector<std::unique_ptr<Expr>> args;
    // Filled by the checker: which attribute it is (kAttrPacked, kAttrAlign, or an index into the declared ones), and
    // each argument's constant (a word: its text, isWord set).
    mutable int resolved = -1;
    mutable std::vector<std::string> words;    // per argument: the word, or "" for a constant
    mutable std::vector<__int128> values;      // per argument: a whole number's or bool's value
    mutable std::vector<std::string> texts;    // per argument: a string literal's bytes
    mutable std::vector<int> argKinds;         // per argument: 0 word, 1 whole number, 2 bool, 3 text, 4 float
};

enum class StmtKind {
    Block, Unsafe, VarDecl, Assign, IncDec, ExprStmt, If, While, Return,
    DoWhile,   // do loop while (expr): the body runs once before the condition is first tested
    For,       // init (may be null), expr = the condition (may be null), step (may be null), loop = the body
    ForEach,   // name (the item) [and idxName, the index], expr = the array or slice, loop = the body
    Break, Continue,
    Switch,    // expr = the value; per case i: caseValues[i] (empty: default), body[i] a Block
    Const,     // a local `const`: name, declType (may be null), expr
    Match,     // match (expr) { arms }: one arm per case, tried in order
    Throw,     // throw expr: the error goes to the enclosing `try { } catch` block, or up to the caller (design note 35)
    TryCatch,  // try thenS catch (declType name) elseS: an error of a `try` call or `throw` in thenS runs elseS
    // `when T == float { thenS } else elseS` in a generic (round E2): `choice` compares type parameters with types
    // (Binary "==" / "!=" with kids[0] the parameter's Name and `type` the type; "&&", "||", "!"; Bool for a build
    // constant). elseS is another TypeChoice, a Block or null. The checker replaces it by the chosen block.
    TypeChoice,
    // `when foreach (name in meta.Fields<T>()) loop` (round E3, okay.meta): a loop the checker unrolls while compiling,
    // one copy of `loop` per field (or per case, meta.Cases<E>(); per value of a case, c.Fields()), in place of the
    // statement. name is the loop's name, expr what it walks.
    FieldLoop,
    // `const assert(condition, "message")` (design note 116.4): expr = the condition, name = the message (may be
    // empty). Checked while compiling; the checker leaves an empty Block in its place.
    ConstAssert,
    // `defer statement` (round E8, X25): body[0] runs at every way out of the block the `defer` is written in (its end,
    // `return`, `break`, `continue`, an error leaving), the latest `defer` first. Only directly in a block.
    Defer,
};

// A pattern of a `match` arm (design note 1.4): `_`, a name that takes the value, a literal, or a case of an enum
// with patterns for its data (`Number(v)`, `Shape.Rect(w, _)`).
struct Pattern {
    enum class Kind { Wild, Bind, Literal, Variant, Range } kind = Kind::Wild;
    std::string name;                    // Bind: the new name; Variant: the case (maybe `Enum.Case` or `lib.Enum.Case`)
    std::unique_ptr<Expr> literal;       // Literal; Range: the low end
    std::unique_ptr<Expr> high;          // Range: the high end (`'a'..='z'` includes it, `0..10` does not)
    bool inclusive = false;              // Range written with `..=`
    std::vector<Pattern> subs;           // Variant: one per field of the case's data
    bool hasParens = false;              // Variant written with ( )
    int line = 0;
    int col = 0;
    // Filled by the checker.
    int variant = -1;  // Variant: the case's index in its enum
    int var = -1;      // Bind: the variable
};
struct MatchArm;

struct Stmt {
    StmtKind kind = StmtKind::Block;
    int line = 0;
    int col = 0;
    std::vector<std::unique_ptr<Stmt>> body;  // Block, Unsafe, While body (as one Block), If then/else
    // VarDecl
    std::string name;
    std::vector<std::string> names;  // VarDecl `var (a, b) = tuple` (round E6): the names, in order ("_" skips one)
    bool rangeVar = false;           // For made from `for i in a..b` (round E6): `i` is read-only in the body
    int nameLine = 0, nameCol = 0;
    std::unique_ptr<TypeRef> declType;  // null for `var`
    // VarDecl init, Assign rhs, Return value, ExprStmt, If/While condition
    std::unique_ptr<Expr> expr;
    std::unique_ptr<Expr> target;  // Assign, IncDec
    std::string op;                // Assign: "=", "+=", ...; IncDec: "++" or "--"
    std::unique_ptr<Stmt> thenS;   // If
    std::unique_ptr<Stmt> elseS;   // If (may be null)
    std::unique_ptr<Stmt> loop;    // While, DoWhile, For, ForEach body
    // A loop's name (`rows: for ..`), or the loop a Break or Continue names (`break rows`); design note 116.2
    std::string label;
    int labelLine = 0, labelCol = 0;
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
    // Assign in a constructor to a field that needs cleanup and cannot start as zeros (`file = fs.Open(..)`), where the
    // checker cannot prove the field was set before: the hidden variable that says whether it holds a value yet, so the
    // old value is cleaned up only when there is one (design note 22.1, "Fields a constructor sets"). -1 otherwise.
    int fieldSetVar = -1;
    // ForEach over a dynamic list or map (design note 62), filled by the checker: okay.dynamic's LoopItems and Count
    int dynItems = -1, dynCount = -1;
    // ForEach over okay.collections' List (1: its items, in place) or Map (2: idxVar the key, var the value, slot by
    // slot), filled by the checker (round E6); `byRef`: written `foreach (ref x in ..)`, the item is the place itself
    int collKind = 0;
    bool byRef = false;
    std::vector<MatchArm> arms;  // Match
    std::unique_ptr<Expr> choice;  // TypeChoice: the condition
    // FieldLoop over `c.Fields()` (the values of one case), set when the case loop around it is unrolled: the enum, the
    // case, and the names the code around it has tested to hold that case (`if (c.Is(v))`), which f.Get(v) may read.
    const Type* walkType = nullptr;
    int walkCase = -1;
    std::vector<std::string> walkGuards;
};

struct MatchArm {
    Pattern pattern;
    std::unique_ptr<Expr> guard;  // `pattern if cond =>`, may be null
    std::unique_ptr<Stmt> body;
    int line = 0;
    int col = 0;
};

// How a parameter receives its argument (design note 3.1 rule 3): no word, a borrow to read; `ref`, a borrow to
// change (the caller writes `ref x`); `own`, the argument moves in (a copyable one is copied).
enum class ParamMode { Read, Ref, Own };

struct Param {
    std::unique_ptr<TypeRef> type;
    std::string name;
    int line = 0;
    int col = 0;
    ParamMode mode = ParamMode::Read;
    // `T x = expr` (design note 1.4 `param`, 23.4: default argument values, no function overloading): a call may leave
    // this argument out, and every later one; the value is worked out at each such call, in the function's module.
    std::unique_ptr<Expr> def;
};

// `<T, U>` after a generic function's or struct's name.
struct TypeParam {
    std::string name;
    int line = 0;
    int col = 0;
    // `T: Shape` (section 29): the interfaces a type argument must implement. Shared, so declarations copy cheaply.
    std::vector<std::shared_ptr<TypeRef>> constraints;
    // `const unsigned long N` (design note 122): a number known while compiling, of the whole-number type constType,
    // instead of a type. Each value makes its own instance; N reads as a typed constant in the generic's body and types.
    bool isConst = false;
    std::shared_ptr<TypeRef> constType;
    // `const int N = 4` (design note 123): the value a use that leaves the argument out gets. Only a `const` parameter
    // has one, and every parameter after it has one too. Worked out in the generic's module; it may read the
    // parameters before it (`const int H = W`).
    std::shared_ptr<Expr> constDefault;
};

struct FuncDecl {
    std::string name;
    int line = 0;
    int col = 0;
    bool isPublic = false;
    // A member's visibility (design note 75; isPublic is vis == Public), and where its declaration starts (after its
    // attributes: the visibility word if written, else the first word), which the migration tool's `public` goes before.
    Visibility vis = Visibility::Private;
    bool visWritten = false;
    int declLine = 0, declCol = 0;
    // An accessor of a property (design note 75): the property's name; the method is named "get_Name" or "set_Name"
    // (as the script VM names them; a struct cannot have a property and a method of that name).
    std::string propertyOf;
    bool isUnsafe = false;
    std::unique_ptr<TypeRef> result;  // null: void
    std::unique_ptr<TypeRef> errorType;  // `throws E` (design note 35): the error the function can give, null: none
    bool refResult = false;           // `ref T f(..)`: the result is a place inside a parameter (design note 3.1 rule 4)
    std::vector<Param> params;
    std::unique_ptr<Stmt> body;  // null for an `extern "C"` declaration
    // C interop (design note 6.7, section 21): `export "C"` makes the function callable from C under its own name with
    // the platform's C calling convention; `extern "C"` declares a C function defined elsewhere (no body).
    bool cExport = false;
    bool cExtern = false;
    // `extern "C"` only: the parameter list ends with `...` (a C function that takes further arguments, such as
    // printf); a call may pass more arguments after the named ones, with C's default promotions (design note 40).
    bool variadic = false;
    // A method (a function written inside a struct): how it takes the struct it is called on. Without a `this`
    // parameter it borrows it to read (Read); `ref this` borrows it to change; `own this` takes it.
    bool isMethod = false;
    ParamMode thisMode = ParamMode::Read;
    std::vector<TypeParam> typeParams;  // a generic function
    // The `main` the parser makes from the top-level statements of a program file (design note 65): its body is those
    // statements in written order; its position is the first statement's.
    bool generated = false;
    Attributes attrs;  // round E3
    // `async function F(..) -> R` (design note 73): a call gives a Task<R> at once and F runs on okay.async's worker
    // threads, compiled into a state machine that stops at each `await` whose task has not ended.
    bool isAsync = false;
};

struct FieldDecl {
    std::unique_ptr<TypeRef> type;
    std::string name;
    int line = 0;
    int col = 0;
    // `int hp = 100` (design note 1.4 `field`, 23.2 row 5): the field's starting value when a value is made with
    // `T()`, `T(args)` (before Init) or a struct literal that leaves the field out. Worked out in the struct's module.
    std::unique_ptr<Expr> init;
    // `weak Node parent` (design note 38): a reference to a class object that does not keep it alive; reading it gives
    // `Node?` (none once the object is gone). Only in a struct or class, only to a class.
    bool isWeak = false;
    // An enum case's value written `from E e` (`Parse(from ParseError e)`): in a function that throws this enum, the
    // error E of a `try` call becomes this case (expressiveness round E1, X14).
    bool isFrom = false;
    Attributes attrs;  // round E3: `@name` before the field
    Visibility vis = Visibility::Private;  // design note 75
    bool visWritten = false;
    int declLine = 0, declCol = 0;
};

// `double Area { get { return w * h } }`, `long Hp { get => hp  private set { hp = value } }` (owner point 9, design
// note 75): a member read like a field that runs its `get` accessor, and set like one that runs its `set` accessor
// (`value` is the new value). The accessors are methods of the struct named "get_Name" and "set_Name"; each may say a
// visibility of its own, no wider than the property's.
struct PropertyDecl {
    std::unique_ptr<TypeRef> type;
    std::string name;
    int line = 0;
    int col = 0;
    Visibility vis = Visibility::Private;
    bool visWritten = false;
    int declLine = 0, declCol = 0;
    bool hasGet = false, hasSet = false;
};

struct StructDecl {
    std::string name;
    int line = 0;
    int col = 0;
    bool isPublic = false;
    std::vector<FieldDecl> fields;
    std::vector<FuncDecl> methods;
    std::vector<PropertyDecl> props;    // design note 75: their accessors are in `methods`
    std::vector<TypeParam> typeParams;  // a generic struct
    std::vector<std::shared_ptr<TypeRef>> implements;  // `struct Circle : Shape, Named` (section 29)
    // `class Node { .. }` (design note 38): values are references to one object on the heap with a reference count;
    // `shareable class` counts with atomic operations so the object may be used by several threads.
    bool isClass = false;
    bool isShareable = false;
    Attributes attrs;  // round E3: `@packed`, `@align(16)`, declared ones
};

// `interface Shape { float Area(this) void Grow(ref this, float by) }` (design note 2.3, section 29): methods without bodies
// that a struct implementing it must have, with the same parameters, result, and `this` or `ref this`.
struct InterfaceDecl {
    std::string name;
    int line = 0;
    int col = 0;
    bool isPublic = false;
    std::vector<TypeParam> typeParams;  // `interface Container<T>`: a template; each list of type arguments is one interface
    std::shared_ptr<TypeRef> base;  // `interface Solid : Shape`: the interface it extends (its methods come first)
    std::vector<std::shared_ptr<TypeRef>> moreBases;  // `interface C : A, B` (round E6, X11): B and later ones
    std::vector<FuncDecl> methods;  // a body is the method's default (design note 2.3)
    Attributes attrs;  // round E3
};

// `extend Circle : Shape { methods }` (design note 2.3): methods and interfaces added to a struct or class declared
// elsewhere, maybe in another module (so a library type can get our interface). The methods are checked in the module
// that writes the `extend`; no fields can be added.
struct ExtendDecl {
    std::unique_ptr<TypeRef> target;
    int line = 0;
    int col = 0;
    std::vector<std::shared_ptr<TypeRef>> implements;
    std::vector<FuncDecl> methods;
};

// One case of an enum: `Name`, `Name(T a, U b)` (a case with data), or `Name = 5` (a plain enum's number).
struct VariantDecl {
    std::string name;
    int line = 0;
    int col = 0;
    std::vector<FieldDecl> fields;
    std::unique_ptr<Expr> value;  // plain enums only: the case's number
    Attributes attrs;  // round E3
};

struct EnumDecl {
    std::string name;
    int line = 0;
    int col = 0;
    bool isPublic = false;
    std::unique_ptr<TypeRef> base;  // `enum E : unsigned char`: the type of the number that tells the cases apart (int if none)
    std::vector<VariantDecl> variants;
    std::vector<TypeParam> typeParams;
    Attributes attrs;  // round E3
};

// The library's modules are `okay.<name>`, the file okayscript/okay/<name>.okay (inside the compiler, StdFiles.hpp),
// which messages name `okay/<name>.okay` (owner, 2026-12-05: "instead of std.core can we do okay.core").
inline bool IsLibraryModule(const std::string& module) { return module.compare(0, 5, "okay.") == 0; }
inline bool IsLibraryPath(const std::string& path) { return path.compare(0, 5, "okay/") == 0; }
// The library's old names, `std` and `std.<name>`: refused with OS2102, which names the new one.
inline bool IsOldLibraryName(const std::string& name) { return name == "std" || name.compare(0, 4, "std.") == 0; }
// OS2102's message for the old name `module` (`std` or `std.<name>`); `word` is what to write it after.
inline std::string OldLibraryMessage(const std::string& module, const char* word = "import") {
    if (module == "std")
        return "`std` is now `okay`: the library's modules are `okay.<name>` (write `import okay.math`, then `math.Sqrt`)";
    const std::string now = "okay" + module.substr(3);
    return "`" + module + "` is now `" + now + "`: write `" + word + " " + now + "`";
}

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
    bool isThreadLocal = false;  // `threadlocal T name`: one per thread (design note 23.4, 30)
    // `const T[N] name = [...]` / `const T[] name = [...]` (design note 82): a module variable that is only read (isConst
    // stays false: it is data in memory, indexed at run time, not a number folded in)
    bool constArray = false;
    std::string name;
    std::string shownName;  // a constant array declared inside a function (design note 155): its name as written
    int line = 0;
    int col = 0;
    std::unique_ptr<TypeRef> type;  // null: from the value
    std::unique_ptr<Expr> init;     // null: a variable starts as zero
    Attributes attrs;  // round E3
};

// `attribute name` (round E3, design note 67): an attribute this module declares, so `@name` may be written before a
// declaration and okay.meta can ask for it (`f.Has(@name)`). `public`: other modules may use it too.
struct AttributeDecl {
    std::string name;
    // `attribute json(skip, required)` (round E4): the plain words it takes; a word not listed is refused (OS2141). With
    // no list, any word is taken.
    std::vector<std::string> words;
    bool wordsListed = false;
    int line = 0;
    int col = 0;
    bool isPublic = false;
};

// `export "C" "okay_vec3_" { add = Vec3.Plus, dot = Dot }` (round E8, X27): one C function per entry, named the
// prefix followed by the entry's name, that calls the target with C's parameters: a method's `this` comes first (a
// pointer for `ref this`), a `ref` parameter is a pointer, a slice is a pointer and a length. The checker makes them.
struct ExportListEntry {
    std::string name;                 // after the prefix: `add` gives okay_vec3_add
    std::vector<std::string> target;  // `Dot` or `Vec3.Plus`: one or two names
    int line = 0;
    int col = 0;
    int targetLine = 0, targetCol = 0;
};
struct ExportList {
    std::string prefix;
    int line = 0;
    int col = 0;
    std::vector<ExportListEntry> entries;
};

// `type Name = Existing` (design note 116.3): another name for a type; with type parameters (`type Many<T> = List<T>`)
// a name for a family of them. Not a new type.
struct AliasDecl {
    std::string name;
    int line = 0;
    int col = 0;
    bool isPublic = false;
    std::vector<TypeParam> typeParams;
    std::unique_ptr<TypeRef> target;
};

// `const assert(condition, "message")` at module level (design note 116.4).
struct AssertDecl {
    std::unique_ptr<Expr> cond;
    std::string message;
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
    std::vector<EnumDecl> enums;
    std::vector<InterfaceDecl> interfaces;
    std::vector<ExtendDecl> extends;
    std::vector<FuncDecl> funcs;
    std::vector<GlobalDecl> globals;
    std::vector<AttributeDecl> attributes;  // round E3
    std::vector<AliasDecl> aliases;         // design note 116.3
    std::vector<AssertDecl> asserts;        // design note 116.4
    std::vector<ExportList> exportLists;   // round E8
    bool usesDynamic = false;  // the word `dynamic` is written in the file: the program needs okay.dynamic (design note 62)
    // A program file (design note 65): the file given to build/run/check without a `module` line. Its top-level
    // statements became the generated `main` (generatedMain); topVars are the variables those statements declare (locals
    // of that `main`, which a function cannot use: OS2112).
    bool isProgram = false;
    bool generatedMain = false;
    std::vector<std::string> topVars;
};

inline TypeRef::TypeRef() = default;
inline TypeRef::~TypeRef() = default;

}  // namespace native
}  // namespace okayscript
