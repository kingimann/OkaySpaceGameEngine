#pragma once
// ---------------------------------------------------------------------------
// OkayScript: a C#-style scripting language that runs on OkaySpace's engine.
//
// Pipeline: source -> Lexer (tokens with line/column) -> Parser (syntax tree)
// -> Checker (every name resolved, every type known, diagnostics) -> Interpreter
// (walks the checked tree). Nothing reaches the interpreter unless it passed the
// checker, so a script either works or says why it won't.
//
// Engine access goes through one registry of bindings (EngineApi.cpp): each
// type, property and method there is backed by a real engine call. The checker
// uses the registry to resolve members and the editor uses it for autocomplete,
// so a name that autocompletes is a name that runs.
// ---------------------------------------------------------------------------
#include "okay/Math/Vec3.hpp"
#include "okay/Scripting/ScriptVM.hpp"   // ScriptDiagnostic
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

namespace okay {
class GameObject;
class Scene;
class Component;
}

namespace okay::script {

struct SrcLoc { int line = 0, col = 0; };

/// Which language the pipeline reads. OkayScript is the typed `okayscript-next`; CSharp is the
/// `csharp` language (C# as a game script, written from ECMA-334: namespaces, classes and inheritance,
/// interfaces, structs, generics, properties, delegates and events, exceptions; a script class derives
/// from Script and reaches the engine through the OkayEngine API, Okay.<Area>). Both share the lexer,
/// parser, checker and interpreter; the C# parts are switched on by this.
enum class Dialect : std::uint8_t { OkayScript, CSharp };

// ---- Types -----------------------------------------------------------------
enum class TK : std::uint8_t {
    Error,    ///< couldn't be worked out (an error was already reported)
    Void,
    Null,     ///< the type of the `null` literal
    Bool, Int, Float, String,
    Vector3,
    Object,   ///< an engine reference type (GameObject, Transform, ...): id = ApiType index
    Any,      ///< parameter that accepts every type (Debug.Log)
    Enum,     ///< a script's enum: id = Program::enums index; an int at runtime
    Array,    ///< T[]: id = Program::arrays index (the element type)
    Class,    ///< a plain class from the script: id = Program::classes index
    List,     ///< List<T>: id = Program::generics index (a = T)
    Dict,     ///< Dictionary<K, V>: id = Program::generics index (a = K, b = V)
    Pair,     ///< KeyValuePair<K, V> (foreach over a dictionary): id as Dict
    Func,     ///< Func<..., R> / Action<...>: id = Program::funcs index
    Lambda,   ///< a lambda whose Func / Action type comes from where it's used (checker only)
    Enumerator, ///< C#: IEnumerator (a coroutine not started yet) and Coroutine (a started one)
    Wait,     ///< C#: new WaitForSeconds(...) and the other wait objects: id = WaitKind
    // ---- C# only (CheckerCSharpClasses.cpp, CheckerCSharpValues.cpp) ----
    TypeParam,///< a generic class's or method's type parameter T: id = Program::typeParams index
    Char,     ///< C#: char (a UTF-32 code at runtime, an int32)
    TypeInfo, ///< C#: typeof(T) / x.GetType() (the type's name at runtime, a string)
    MethodGroup, ///< a method's name used as a value (checker only, like Lambda): becomes a delegate where one is expected
};
/// What a C# coroutine waits for after `yield return` (TK::Wait's id).
enum class WaitKind : int { Seconds = 0, Realtime = 1, Until = 2, While = 3, EndOfFrame = 4, FixedUpdate = 5 };
struct Type {
    TK  kind = TK::Error;
    int id = -1;
    /// C# generic classes: Program::typeArgLists index of the type arguments (Box<int>), -1 for none.
    int args = -1;
    bool operator==(const Type& o) const { return kind == o.kind && id == o.id && args == o.args; }
    bool operator!=(const Type& o) const { return !(*this == o); }
    bool IsNumeric() const { return kind == TK::Int || kind == TK::Float; }
    static Type Of(TK k) { return Type{k, -1, -1}; }
    static Type Obj(int apiType) { return Type{TK::Object, apiType, -1}; }
    /// string[] as an engine binding's type (Localization.Languages): the checker
    /// turns it into the program's own array type.
    static Type ApiStrings() { return Type{TK::Array, -2, -1}; }
};

// ---- Runtime values -------------------------------------------------------
/// A reference to an engine object by id: the GameObject, plus which of its
/// components (an ApiType index; the GameObject itself uses its own index).
/// Resolved on every use, so a destroyed object reads as "destroyed", never as
/// freed memory.
struct ObjRef {
    std::uint64_t go = 0;
    int type = -1;
    bool operator==(const ObjRef& o) const { return go == o.go && type == o.type; }
};
struct ArrayObj;
struct ScriptObj;
struct DictObj;
struct FuncObj;
struct Cell;
using ArrayRef = std::shared_ptr<ArrayObj>;
using ObjPtr = std::shared_ptr<ScriptObj>;
using DictRef = std::shared_ptr<DictObj>;
using FuncRef = std::shared_ptr<FuncObj>;
using CellRef = std::shared_ptr<Cell>;
/// CellRef only appears in a method's local slots (a local that a lambda captured); reading the local gives what's inside.
using Value = std::variant<std::monostate, bool, std::int32_t, float, std::string, Vec3, ObjRef, ArrayRef, ObjPtr, DictRef, FuncRef, CellRef>;
/// A T[], a List<T> or a KeyValuePair (items = key, value) at runtime. Arrays
/// and lists are references: copies share the items.
struct ArrayObj {
    std::vector<Value> items;
    std::string typeName;      ///< "int[]", "List<int>": printed when it's turned into text
    std::uint32_t version = 0; ///< a list's adds and removes (foreach notices changes)
    ~ArrayObj();
};
/// Orders dictionary keys (int, string, bool, enum, object references).
struct KeyLess { bool operator()(const Value& a, const Value& b) const; };
/// A Dictionary<K, V>: entries in the order they were added, with an index by key.
struct DictObj {
    std::vector<std::pair<Value, Value>> entries;
    std::map<Value, std::size_t, KeyLess> index;   ///< key -> position in entries
    std::string typeName;
    std::uint32_t version = 0;
    ~DictObj();
};
/// An object of one of the script's plain classes (new Node(...)): a reference, like an array.
struct ScriptObj {
    int cls = -1;                ///< Program::classes index; kNativeCls for a built-in object (below)
    std::string className;       ///< printed when the object is turned into text
    std::vector<Value> fields;
    /// C#'s built-in objects (a coroutine, a WaitForSeconds): cls is kNativeCls and this holds the state.
    std::shared_ptr<void> native;
    static constexpr int kNativeCls = -100;
    /// C# generic classes: the Program::typeArgLists index this object was made with (new Box<int>()), or -1.
    int targs = -1;
    ~ScriptObj();                ///< frees long chains (linked lists) without deep recursion
};

/// A local variable shared between a method and the lambdas that use it.
struct Cell { Value v; };

struct Program;
struct LambdaDecl;
class Instance;
/// A lambda made while running: its code, the variables it captured and the object it runs for.
struct FuncObj {
    const LambdaDecl* decl = nullptr;
    std::shared_ptr<const Program> prog;   ///< keeps decl alive
    std::vector<CellRef> captures;
    Instance* inst = nullptr;              ///< the script object that made it; only used while `alive` holds
    std::weak_ptr<char> alive;
    ObjPtr self;                           ///< made inside a plain class's method: that object
    int cls = -1;
    std::string typeName;
    /// C#: a method used as a delegate (Action a = Jump;): the method index in class `cls` (decl is null).
    int method = -1;
    /// C#: a delegate made with += of several: each one in order (decl null, method -1). The last one's result counts.
    std::vector<std::shared_ptr<FuncObj>> multi;
};

std::string ValueToString(const Value& v);
/// Run a script function value (a lambda or a method used as a delegate) from engine code, e.g. a timer's handler.
/// It runs as code of the script object that made it. Throws RuntimeError (also when that object is gone).
Value InvokeFunction(const FuncRef& f, std::vector<Value>& args, SrcLoc loc);
/// C#: a number written with format `spec` ("F2", "N0", "D3", "P1", "E2", "X4", "G", "0.00", "#,##0" or ""): true and
/// `out` set, or false when the format isn't one scripts know (EngineApi_CSharpText.cpp).
bool FormatNumber(const Value& v, const std::string& spec, std::string& out);
/// What is wrong with a number format for an int (forInt) or a float, or "" when it is fine.
std::string FormatProblem(const std::string& spec, bool forInt);
/// C#: a char code as UTF-8 text.
std::string CharText(std::int32_t code);

/// A runtime failure inside a script (destroyed object, division by zero, ...),
/// reported with the line it happened on.
struct RuntimeError : std::runtime_error {
    SrcLoc loc;
    RuntimeError(const std::string& m, SrcLoc l) : std::runtime_error(m), loc(l) {}
    RuntimeError(const std::string& m, SrcLoc l, const char* exceptionType) : std::runtime_error(m), loc(l), exType(exceptionType) {}
    /// C#: the exception class a catch sees for this error (NullReferenceException...), "" for Exception.
    std::string exType;
    /// C#: the exception object the script threw (throw new X("...")), else null.
    Value thrown;
    /// Stops the script whatever catches it (an endless loop, endless recursion): catch can't hold it.
    bool fatal = false;
    /// The script calls it went through, innermost first ("Enemy.Hit() line 12").
    std::vector<std::string> stack;
    bool debuggerSaw = false;   ///< the debugger was already told about it (ScriptDebugger::AtError)
    /// "message" and then the stack, one call per line (what the log shows).
    std::string Describe() const {
        std::string s = what();
        for (const std::string& f : stack) s += "\n    at " + f;
        return s;
    }
};

// ---- Engine bindings -------------------------------------------------------
/// What a binding needs from the running script: the object it's attached to.
struct CallContext {
    GameObject* self = nullptr;
    Component* component = nullptr;   ///< the Script component running this code
    float deltaTime = 0.0f;
    float fixedDeltaTime = 0.02f;
    SrcLoc loc;
};

struct ApiProperty {
    std::string name;
    Type type;
    std::function<Value(const Value& self, CallContext&)> get;
    std::function<void(const Value& self, const Value& v, CallContext&)> set;   ///< empty = read-only
    std::string doc;
};
struct ApiMethod {
    std::string name;
    std::vector<Type> params;
    std::vector<std::string> paramNames;
    Type ret;
    std::function<Value(const Value& self, std::vector<Value>& args, CallContext&)> fn;
    std::string doc;
    /// Optional compile-time check of literal arguments (key names, axis names):
    /// returns an error message, or "" when fine. `literal` is empty for non-literals.
    std::function<std::string(int argIndex, const std::string& literal)> checkLiteral;
    /// No side effects (maths, queries): the visual-script node generated from it
    /// is a value node instead of a step in the flow.
    bool pure = false;
    /// C#: bit i set = parameter i is `out` (int.TryParse(text, out n)): the call's value must be written `out x`,
    /// and what `fn` leaves in args[i] is stored into it after the call.
    unsigned outMask = 0;
};
struct ApiType {
    std::string name;
    bool isComponent = false;   ///< reachable through GetComponent<T>()
    bool isStatic = false;      ///< only static members (Input, Time, Debug, Mathf)
    bool isValueType = false;   ///< Vector3
    std::vector<ApiProperty> props, staticProps;
    std::vector<ApiMethod> methods, staticMethods;
    std::string doc;
    /// Components only: the component of this type on `go`, or nullptr.
    std::function<Component*(GameObject* go)> find;
};

/// The engine binding registry (built once).
struct EngineApi {
    std::vector<ApiType> types;
    int gameObject = -1, transform = -1, vector3 = -1, rigidbody = -1;
    /// C# table only: the members of values that aren't objects - string, int, float, bool, char - and Math
    /// (s.Length, x.ToString("F2"), string.Join, int.Parse, char.IsDigit, Math.Max). -1 in the shared table.
    int valueTypes[6] = {-1, -1, -1, -1, -1, -1};
    int Find(const std::string& name) const;
    static const EngineApi& Get();
    /// The table C# scripts use: Get()'s types at the same indexes (the OkayEngine API among them), plus the members of
    /// C#'s own values (string, int, float, bool, char) and Math appended. Built once.
    static const EngineApi& CSharp();
};

/// The GameObject behind a reference, or throws a RuntimeError at `loc`.
GameObject* Resolve(const ObjRef& r, SrcLoc loc);
Value MakeRef(GameObject* go, int apiType);

// ---- Tokens ----------------------------------------------------------------
enum class T : std::uint8_t {
    End, Ident, IntLit, FloatLit, StringLit,
    LParen, RParen, LBrace, RBrace, LBracket, RBracket, Comma, Dot, Semicolon, Colon, Question,
    Plus, Minus, Star, Slash, Percent, Not, Lt, Gt, Le, Ge, EqEq, NotEq, AndAnd, OrOr,
    Assign, PlusEq, MinusEq, StarEq, SlashEq, PercentEq, PlusPlus, MinusMinus,
    QuestionDot, QuestionQuestion, QuestionQuestionEq, Arrow /* => */,
    // keywords
    KwClass, KwPublic, KwPrivate, KwVoid, KwInt, KwFloat, KwBool, KwString, KwVar,
    KwIf, KwElse, KwWhile, KwFor, KwReturn, KwBreak, KwContinue, KwTrue, KwFalse, KwNull,
    KwNew, KwThis, KwConst,
    // $"..." (see Lex): InterpBegin, then StringLit parts and InterpHole <tokens> [InterpFormat] InterpHoleEnd, then InterpEnd
    InterpBegin, InterpHole, InterpFormat, InterpHoleEnd, InterpEnd,
    CharLit,   ///< C#: 'a' (text = the character's UTF-8 bytes)
};
struct Token {
    T type = T::End;
    std::string text;
    SrcLoc loc;
};
/// Tokenize; lexical errors (bad character, unterminated string) go to `diags`. `csharp`: C#'s
/// extra lexical forms (#region lines, @"verbatim" text, 2.5d / 2.5m numbers, clear errors for 'c' chars).
std::vector<Token> Lex(const std::string& src, std::vector<ScriptDiagnostic>& diags, bool csharp = false);
const char* TokenName(T t);

// ---- Syntax tree -----------------------------------------------------------
struct TypeRef {
    std::string name;     ///< "int", "float", "Vector3", "GameObject", "var", "void", ...
    std::vector<TypeRef> args;   ///< List<int>: {int}; Dictionary<string, int>: {string, int}
    int rank = 0;         ///< number of [] after the name: int[] = 1, int[][] = 2
    SrcLoc loc;
};

enum class EK : std::uint8_t {
    IntLit, FloatLit, StringLit, BoolLit, NullLit, This,
    Name,          ///< bare identifier (local, field, method group, type)
    Member,        ///< a.b
    Call,          ///< f(args) / a.f(args) / GetComponent<T>()
    New,           ///< new Vector3(...)
    Unary, Binary, Assign, IncDec, Cast, Conditional,
    Index,         ///< a[i]: object = the array, lhs = the index
    NewArray,      ///< new T[n] / new T[] { ... }: typeArg = the array type, lhs = n (may be null), args = items
    Interp,        ///< $"...": args = the parts (text literals and { } values), joined as text
    Format,        ///< {value:F2} in $"...": lhs = the number, sval = "F2", ival = decimals (checked)
    NullCond,      ///< a chain with ?. in it: lhs = the chain, null if a ?. found null; name = what was null
    ArrayLit,      ///< { a, b } after `T[] x =`: the type comes from the declaration
    Lambda,        ///< x => ..., (a, b) => { ... }: `lambda` holds the parameters and body
    // C#
    TypeTest,      ///< x is T [name] / x is null / x is not ... / x as T: sval = "is" or "as", lhs = x, typeArg = T, name = the new variable
    CharLit,       ///< 'a': ival = the character's code
};

struct Expr;
using ExprPtr = std::unique_ptr<Expr>;
struct LambdaDecl;

/// What a checked name/member refers to (filled by the Checker).
enum class Bind : std::uint8_t {
    None, Local, Field, Method, SelfMember /*gameObject/transform/enabled*/,
    ApiProp, ApiStaticProp, ApiMethod, ApiStaticMethod, StaticType,
    VecField /*x/y/z*/, VecProp /*magnitude/normalized*/, GetComponent, Destroy, StaticField,
    EnumValue /*State.Idle: ival*/, ArrayLength,
    CollCount /*list / dictionary .Count*/, CollMethod /*xs.Add(...): member = CollOp*/,
    DictKeys, DictValues, PairKey, PairValue,
    Captured /*a variable of the method around a lambda: slot = capture index*/,
    Invoke /*f(x), f.Invoke(x): object = the function*/,
    NewCollection /*new List<int>(), new Dictionary<K, V>(); args = { ... } items*/,
    ObjField /*obj.field: slot = field*/, ObjMethod /*obj.M(): slot = method, member = class*/,
    NewObject /*new Node(): slot = class, member = constructor (-1 = none)*/,
    // C# only
    StartCoroutine /*StartCoroutine(Routine()) or StartCoroutine("Routine"): slot = method for the text form*/,
    StopCoroutine /*StopCoroutine(c) or StopCoroutine("Routine"): slot as above*/,
    StopAllCoroutines,
    NewWait /*new WaitForSeconds(x) ...: member = WaitKind*/,
    // C# language (CheckerCSharpClasses.cpp, CheckerCSharpValues.cpp)
    IsType /*x is T (and x is T name: slot = the local, -1 none): member = class index, or -1 - TK for a value type*/,
    AsType /*x as T: member = class index*/,
    ClassCast /*(T)x between classes: member = class index (throws InvalidCastException)*/,
    TypeOfExpr /*typeof(T): sval = the name*/,
    GetTypeOf /*x.GetType(): object = x*/,
    DefaultOf /*default(T) / default: type = T*/,
    MethodRef /*a method used as a delegate: slot = method, member = class; object = the receiver (null: this / static)*/,
    VirtProp /*obj.P through an interface or a virtual property: found by name on the object's class at runtime*/,
    ToText /*x.ToString(): object = x (calls an override of ToString on a class)*/,
    CharAt /*s[i] of a string: object = s, lhs = i*/,
    TextApi /*a member of a string / char / number value (s.Length, s.ToUpper()...): slot = value api type, member = index*/,
    ConstValue /*a value the checker worked out (nameof(x), char.MaxValue...): sval / ival / fval by type*/,
};
/// Methods of List<T> and Dictionary<K, V> (Bind::CollMethod's member).
enum class CollOp : std::uint8_t {
    ListAdd, ListAddRange, ListInsert, ListRemove, ListRemoveAt, ListClear, ListContains, ListIndexOf,
    ListSort, ListReverse, ListToArray,
    DictAdd, DictTryAdd, DictRemove, DictContainsKey, DictContainsValue, DictClear, DictGetValueOrDefault,
    // LINQ-style, on lists and arrays (a lambda or nothing as the argument)
    Where, Select, OrderBy, OrderByDescending, First, FirstOrDefault, Last, LastOrDefault, Any, All, Count,
    Sum, Min, Max, Average, ToList,
    // List<T> methods that take a lambda
    Find, FindAll, FindIndex, Exists, RemoveAll, ForEach, SortBy,
};

struct Expr {
    EK kind;
    SrcLoc loc;
    // Literal payloads
    std::int32_t ival = 0; float fval = 0; bool bval = false; std::string sval;
    // Name / member / call
    std::string name;
    ExprPtr object;                 ///< Member/Call receiver (null = unqualified)
    std::vector<ExprPtr> args;
    TypeRef typeArg;                ///< GetComponent<T>, new T, (T)cast
    // Operators
    T op = T::End;                  ///< Unary/Binary/Assign/IncDec operator
    bool prefix = false;            ///< IncDec
    ExprPtr lhs, rhs, third;        ///< Binary lhs/rhs; Assign target/value; Conditional cond/a/b
    // ---- filled by the Checker ----
    Type type;
    Bind bind = Bind::None;
    int slot = -1;                  ///< local slot / field index / method index / api type
    int member = -1;                ///< api prop / method index, vec field 0..2
    bool isStaticRecv = false;
    bool promoteL = false, promoteR = false;   ///< int -> float before the operator
    bool toFloat = false;           ///< convert this (int) result to float where it's used
    int enumStr = -1;               ///< an enum (Program::enums index) used as text: print the member's name
    bool hasInit = false;           ///< NewArray: has a { ... } list
    bool nullCond = false;          ///< Member/Call reached with ?. (its receiver may be null)
    int prop = -1, propClass = -1;  ///< C#: a property read turned into its getter call (PropertyDecl index, its class)
    std::unique_ptr<LambdaDecl> lambda;   ///< Lambda
    // ---- C# ----
    std::string argName;            ///< a named argument, speed: 2 (the parameter's name)
    bool isOut = false, isRef = false, outDecl = false;   ///< an argument written out x / ref x / out var x (outDecl declares x)
    bool asText = false;            ///< used as text: a char prints as its letter, a class object through its ToString()
    bool noVirtual = false;         ///< base.M(): the base class's own method, not an override
    std::vector<TypeRef> typeArgs;  ///< M<int, string>(...): the type arguments written (typeArg holds the first)
    int targs = -1;                 ///< checked: Program::typeArgLists index of a generic method's or new Box<T>'s type arguments
    bool notPattern = false;        ///< x is not null / x is not T
};

enum class SK : std::uint8_t { Block, Expr, Local, If, While, For, Return, Break, Continue, Switch, Foreach, DoWhile,
                               Yield /*C#: yield return expr; (expr may be null)*/, YieldBreak /*C#: yield break;*/,
                               Try /*C#: try { then } catches... finally { otherwise }*/,
                               Throw /*C#: throw expr; (expr null: throw; again inside a catch)*/ };
struct Stmt;
using StmtPtr = std::unique_ptr<Stmt>;
/// C#: one `catch (Type name) { ... }` of a try (no type: it catches every exception).
struct CatchClause {
    TypeRef type;
    std::string name;     ///< may be empty: catch (InvalidOperationException) { }
    SrcLoc loc, nameLoc;
    std::unique_ptr<Stmt> body;
    int cls = -1;         ///< checked: the exception class it catches (-1 = every one)
    int slot = -1;        ///< checked: the local that holds the exception (-1 = none)
};
struct LocalDecl { TypeRef type; std::string name; SrcLoc loc; ExprPtr init; int slot = -1; Type resolved; bool promote = false; };
/// One `case a: case b: ... statements` group of a switch.
struct SwitchSection {
    std::vector<ExprPtr> labels;        ///< the case values
    std::vector<SrcLoc> labelLocs;      ///< where each `case` is
    bool isDefault = false;
    SrcLoc loc, defaultLoc;
    std::vector<StmtPtr> body;
    std::vector<Value> values;          ///< checked: the labels' constant values
};
struct Stmt {
    SK kind;
    SrcLoc loc;
    std::vector<StmtPtr> body;          ///< Block
    ExprPtr expr;                       ///< Expr / If cond / While cond / For cond / Return value
    std::vector<LocalDecl> locals;      ///< Local
    StmtPtr then, otherwise;            ///< If
    StmtPtr init;                       ///< For init (Local or Expr stmt)
    std::vector<ExprPtr> step;          ///< For step expressions
    StmtPtr loopBody;                   ///< While / For / Foreach / DoWhile
    bool promoteReturn = false;
    std::vector<SwitchSection> sections; ///< Switch (expr = the value switched on)
    bool yields = false;                ///< C#: a yield is in here (a coroutine runs it step by step)
    std::vector<CatchClause> catches;   ///< Try (then = the try block, otherwise = finally)
    // Foreach: locals[0] is the loop variable, expr the array.
};

struct Attribute { std::string name; std::vector<ExprPtr> args; SrcLoc loc; };

struct FieldDecl {
    std::vector<Attribute> attrs;
    bool isPublic = false, isConst = false, isStatic = false;   ///< static: one value shared by every object running the script
    bool isReadonly = false;   ///< C#: readonly (set only by its starting value or a constructor)
    bool isProperty = false;   ///< C#: an auto-property { get; set; } (a field the Inspector doesn't show)
    bool setterPrivate = false;   ///< C#: { get; private set; } (only the class itself sets it)
    bool isProtected = false;  ///< C#: protected (the class and the classes derived from it)
    bool isEvent = false;      ///< C#: event Action<...> Name; (other classes only += and -=)
    int staticSlot = -1;       ///< C#: static and const fields: the index in the program's static values
    TypeRef type;
    std::string name;
    SrcLoc loc;
    ExprPtr init;
    // checked
    Type resolved;
    int index = -1;
    bool promote = false;
    bool read = false;
};
struct Param {
    TypeRef type; std::string name; SrcLoc loc; Type resolved;
    ExprPtr def;                         ///< C#: the default value (int count = 1), or null
    Value defValue;                      ///< checked: that default worked out (it must be fixed)
    bool isOut = false, isRef = false;   ///< C#: out / ref (copied back to the caller's variable when the method returns)
    bool isParams = false;               ///< C#: params T[] (the last parameter takes the rest of the values)
};
struct LambdaDecl {
    std::vector<Param> params;
    ExprPtr value;                  ///< x => value
    std::unique_ptr<Stmt> body;     ///< x => { body }
    // checked
    Type ret;                       ///< void for an Action
    int localCount = 0;
    /// Where each captured variable comes from when the lambda is made: a local
    /// slot of the code around it (>= 0), or that code's own capture -1 - i.
    std::vector<int> captureFrom;
    bool usesSelf = false;          ///< uses the object's fields, methods or `this`
};
struct MethodDecl {
    bool isPublic = false, isStatic = false;   ///< static: can't use the object's own fields, methods or members
    bool isCtor = false;                       ///< a plain class's constructor (name = the class)
    TypeRef ret;
    std::string name;
    SrcLoc loc;
    std::vector<Param> params;
    std::unique_ptr<Stmt> body;
    // checked
    Type retType;
    int localCount = 0;
    bool called = false;
    int lifecycle = -1;   ///< index into the lifecycle table, -1 = an ordinary method
    bool isCoroutine = false;   ///< C#: returns IEnumerator (calling it makes a coroutine, it doesn't run it)
    int eventArg = -1;    ///< C#: an engine event (OnTriggerEnter...): 0 or 1 parameters; -1 = not one
    // ---- C# classes (ECMA-334 15.6) ----
    bool isProtected = false;
    bool isVirtual = false, isOverride = false, isAbstract = false, isSealed = false;
    std::vector<std::string> typeParams;      ///< a generic method: T Pick<T>(T a, T b)
    std::vector<int> typeParamIds;            ///< checked: their Program::typeParams indexes
    /// A constructor's `: base(...)` (ctorInit 1) or `: this(...)` (2) and its values.
    int ctorInit = 0;
    std::vector<ExprPtr> ctorArgs;
    SrcLoc ctorInitLoc;
    int ctorTargetCls = -1, ctorTarget = -1;  ///< checked: the constructor it calls first
    std::string vkey;                         ///< checked: "Name/arity", how overrides find each other
    bool hasOutParams = false;                ///< checked: some parameter is out or ref (copied back after the call)
    std::string ownerName;                    ///< checked: the class's name (stack traces)
    /// checked: every local and parameter by name, its slot and the line it is declared on (the debugger's locals)
    struct LocalName { std::string name; int slot; int line; };
    std::vector<LocalName> localNames;
};
/// C#: a property with a body (get / set code), turned into methods get_Name / set_Name.
struct PropertyDecl {
    std::string name;
    SrcLoc loc;
    bool isPublic = false, isStatic = false;
    int getter = -1, setter = -1;   ///< method indexes in the class, -1 = none
    bool setterPrivate = false;
};
struct EnumMember { std::string name; SrcLoc loc; ExprPtr value; std::int32_t v = 0; };
struct EnumDecl {
    std::string name;
    SrcLoc loc;
    std::vector<EnumMember> members;
    /// The member's name for `v`, or "" if no member has that value.
    const std::string* NameOf(std::int32_t v) const {
        for (auto& m : members) if (m.v == v) return &m.name;
        return nullptr;
    }
};

struct ClassDecl {
    std::string name, base;
    SrcLoc loc, baseLoc;
    std::vector<FieldDecl> fields;
    std::vector<MethodDecl> methods;
    std::vector<PropertyDecl> props;   ///< C# only
    // ---- C# (ECMA-334 15 classes, 16 structs, 18 interfaces) ----
    std::vector<TypeRef> bases;        ///< everything after ':' (the base class first, then interfaces)
    bool isInterface = false, isStruct = false, isAbstract = false, isStatic = false, isSealed = false;
    bool builtin = false;              ///< one of the engine's own classes (Exception...): never "unused"
    std::vector<std::string> typeParams;   ///< a generic class: class Box<T>
    std::vector<int> typeParamIds;     ///< checked: their Program::typeParams indexes
    /// `where T : ...` lines: (type parameter, what it must be).
    std::vector<std::pair<std::string, TypeRef>> constraints;
    // checked
    int baseClass = -1;                ///< the class it derives from (-1: none, or the engine's script base)
    Type baseType;                     ///< the base class with its type arguments (class D : B<int>)
    std::vector<int> interfaces;       ///< every interface it implements, also through its bases
    int fieldOffset = 0;               ///< fields of the base classes come first in an object
    int fieldCount = 0;                ///< every field of an object, the base classes' too
};

/// `static` fields' values: one set shared by every object running the same
/// script in a scene, the first of them setting the starting values.
struct StaticStore {
    std::vector<Value> values;   ///< by field index (instance fields' slots stay unused)
    bool ready = false;
};
/// The store for scripts with this exact source in `scene` (made on first use).
/// It lasts until the scene is cleared or destroyed (ForgetSceneStatics).
std::shared_ptr<StaticStore> SceneStatics(const Scene* scene, const std::string& source);
void ForgetSceneStatics(const Scene* scene);

/// A checked, runnable script.
struct Program {
    std::vector<ClassDecl> classes;
    std::vector<EnumDecl> enums;   ///< every enum in the file (top level or inside a class)
    std::vector<Type> arrays;      ///< element type of each array type (Type{Array, i})
    /// List / Dictionary / KeyValuePair types: their type arguments.
    struct Generic { TK kind; Type a, b; };
    std::vector<Generic> generics;
    /// Func / Action types: parameter types and result (void for an Action).
    struct FuncSig { std::vector<Type> params; Type ret; };
    std::vector<FuncSig> funcs;
    // ---- C# ----
    /// Every generic type parameter (T of class Box<T>, T of method Pick<T>).
    struct TypeParamInfo { std::string name; int ownerClass = -1; int ownerMethod = -1; int position = 0; int constraint = -1; /*a class or interface*/ };
    std::vector<TypeParamInfo> typeParams;
    std::vector<std::vector<Type>> typeArgLists;   ///< Type::args and Expr::targs point here
    int TypeArgsOf(const std::vector<Type>& args);  ///< the list's index (made on first use)
    /// Per class: "Name/arity" -> (class, method) of the method an object of that class runs (overrides replace).
    std::vector<std::unordered_map<std::string, std::pair<int, int>>> vtables;
    int staticCount = 0;           ///< static and const fields of every class (StaticStore::values)
    std::vector<std::pair<int, int>> staticFields;  ///< by static slot: (class, field)
    /// delegate int Op(int a, int b); -> its name and Func type.
    std::vector<std::pair<std::string, Type>> delegates;
    struct DelegateDecl { std::string name; TypeRef ret; std::vector<Param> params; SrcLoc loc; };
    std::vector<DelegateDecl> delegateDecls;
    /// True when class `d` is class `b`, derives from it or implements it (interfaces).
    bool IsA(int d, int b) const;
    int ClassByName(const std::string& n) const;
    int component = -1;            ///< the class that is the component
    std::vector<ScriptDiagnostic> diags;
    Dialect dialect = Dialect::OkayScript;
    const EngineApi* api = nullptr;   ///< the binding table this program was checked against (C# adds a few)
    bool CSharp() const { return dialect == Dialect::CSharp; }
    bool ok() const;
    const ClassDecl* Component() const { return component >= 0 ? &classes[(std::size_t)component] : nullptr; }
    int MethodIndex(const std::string& name) const;
    /// The array type with elements of `elem` (made on first use).
    Type ArrayOf(const Type& elem);
    /// The List<a> / Dictionary<a, b> / KeyValuePair<a, b> type (made on first use).
    Type GenericOf(TK kind, const Type& a, const Type& b = Type{});
    /// The Func<params..., ret> (or Action<params...> when ret is void) type (made on first use).
    Type FuncOf(const std::vector<Type>& params, const Type& ret);
    /// TypeName that also knows this program's enums and arrays.
    std::string NameOf(const Type& t) const;
};

/// Parse + check `src`. The program is runnable only if it has no errors.
std::shared_ptr<Program> Compile(const std::string& src, Dialect dialect = Dialect::OkayScript);
/// Parser entry (used by Compile).
void Parse(const std::vector<Token>& toks, Program& out);
/// Checker entry (used by Compile).
void Check(Program& prog);

/// The lifecycle methods the engine calls, by name.
struct Lifecycle { const char* name; const char* when; };
const std::vector<Lifecycle>& LifecycleMethods();
/// C#: the OkayEngine API's hooks in C#'s spelling (docs/scripting/okay_api.md): the engine event, the hook a script
/// defines, what it gets (0 nothing, 1 the seconds `float dt`, 2 the other object `GameObject other`) and when it runs.
struct CSharpHook { const char* event; const char* hook; int arg; const char* when; };
const std::vector<CSharpHook>& CSharpHooks();
/// The hook for an engine event ("Update" -> OnUpdate, "on_trigger_enter" and its 2D form -> OnOverlapBegin), or null.
const CSharpHook* CSharpHookForEvent(const std::string& event);
/// The hook with this name, or null.
const CSharpHook* CSharpHookNamed(const std::string& name);

std::string TypeName(const Type& t);

// ---- Running ---------------------------------------------------------------
/// One running instance of a component class.
class Instance {
public:
    Instance(std::shared_ptr<Program> prog, GameObject* self);
    /// Run the field initializers. Throws RuntimeError.
    void Init();
    /// Share `static` fields through `store` from now on, setting their starting
    /// values if it's new. Until then the instance has statics of its own.
    void AttachStatics(std::shared_ptr<StaticStore> store);
    /// Call a method by index with args. Throws RuntimeError.
    Value Call(int method, std::vector<Value> args);
    bool HasMethod(const std::string& name) const { return prog_->MethodIndex(name) >= 0; }
    Value GetField(const std::string& name) const;
    bool SetField(const std::string& name, const Value& v);
    CallContext& Context() { return ctx_; }
    const Program& program() const { return *prog_; }
    const std::shared_ptr<Program>& programPtr() const { return prog_; }
    /// Expires when this instance is destroyed (lambdas it made check it before running).
    std::weak_ptr<char> AliveToken() const { return alive_; }
    std::vector<Value>& Fields() { return fields_; }
    std::vector<Value>& Statics() { return statics_->values; }
    /// Statements executed in the current callback (a guard against endless loops).
    std::uint64_t steps = 0;
    std::uint64_t stepLimit = 50'000'000;

    // ---- C# coroutines ----
    /// Start the coroutine `routine` holds (an IEnumerator value): it runs at once up to its first
    /// yield. Returns the started coroutine (a Coroutine value). Throws RuntimeError.
    Value StartCoroutine(const Value& routine, SrcLoc loc);
    /// Stop one coroutine (a Coroutine or IEnumerator value), or every coroutine started from `method`.
    void StopCoroutine(const Value& routine);
    void StopCoroutinesOf(const std::string& method);
    void StopAllCoroutines();
    /// When the coroutines resume (CSharp): after Update, after FixedUpdate, after LateUpdate.
    enum class Tick { Update, FixedUpdate, LateUpdate };
    /// Resume the coroutines whose wait is over. `dt` is this frame's (scaled) time, `realDt` the real time.
    /// A coroutine that fails stops; `onError` hears about it (the method's name and the error).
    void TickCoroutines(Tick when, float dt, float realDt, const std::function<void(const std::string&, const RuntimeError&)>& onError);
    /// How many coroutines are running (started, not finished or stopped).
    int RunningCoroutines() const;
    struct Routines;   ///< the running coroutines (Interpreter.cpp)
private:
    std::shared_ptr<Routines> routines_;
    void InitStatics();
    std::shared_ptr<Program> prog_;
    std::vector<Value> fields_;
    std::shared_ptr<StaticStore> statics_;
    CallContext ctx_;
    std::shared_ptr<char> alive_ = std::make_shared<char>(0);
};

} // namespace okay::script
