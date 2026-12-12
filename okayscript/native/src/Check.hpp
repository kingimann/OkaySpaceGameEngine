#pragma once
// The checker for module files (design note 2 and 3, the stage 2 part): names, types, literal typing and widening,
// struct layout, definite assignment ("used before set"), missing returns, read-only parameters, and what needs
// `unsafe`. It annotates the syntax tree (ModuleAst.hpp, "filled by the checker") and builds the Program the lowering
// reads. Throws CompileError (Diag.hpp) at the first mistake. Our own code.
//
// Design note 6.6 puts the checker in okayscript/src/Check*.cpp inside okayscript_lang (built by CMake, used by the
// editor too). It lives here until PR #1517 merges, because the checker reads the syntax tree that #1517 changes;
// then it moves there unchanged in behaviour (only its includes change).
#include "Diag.hpp"
#include "ModuleAst.hpp"
#include "Target.hpp"
#include "Warn.hpp"

#include <deque>
#include <map>
#include <set>
#include <memory>
#include <string>
#include <vector>

namespace okayscript {
namespace native {

// The one module with no file: the Linux x86-64 system call numbers and `syscall` (on the other targets the compiler
// turns each call into the target's own, Target.hpp).
inline const char* const kArchModule = "okay.arch.linux_x64";

struct Type {
    enum class Kind { Int, Bool, Str, Void, Struct, Ptr, Array, Slice, Float, Char, Enum, Func, Iface, Param, Weak,
                      CFunc, Value } kind = Kind::Int;  // CFunc: a C function's address, `extern "C" (T) => R` (design note 41)
    // Value (design note 122): the argument of a `const` type parameter, the number `cvalue` of the whole-number type
    // `elem`. Only a type argument (an instance's targs and tbind), never the type of a value; one per type and number,
    // so instances compare their arguments by address as for types.
    __int128 cvalue = 0;
    int size = 0;
    int align = 1;
    bool isSigned = false;
    const Type* elem = nullptr;  // Ptr, Array, Slice
    long long count = 0;         // Array: the number of elements
    // Array: a SIMD vector type (design note 61): f32x4, f64x2, i8x16, u8x16, i16x8, u16x8, i32x4, u32x4, i64x2, u64x2.
    // 16 bytes, `count` lanes of `elem`; indexed, copied and laid out like the array it is, with its own operators and
    // methods that work on all lanes at once.
    bool simd = false;
    bool readOnly = false;       // Slice: `const T[]` (design note 210), whose items are only read
    // Array: `T[E]` (round E3, design note 67): one element per case of the plain enum E, indexed by E's values.
    const Type* indexEnum = nullptr;
    int structId = -1;           // Struct
    // Struct of a `class` (design note 38): the value is one word, the address of the object on the heap (a 16-byte
    // header: the strong count, the weak count and the busy word; then the fields). Weak: a `weak` field's reference to
    // the class `elem`, read as `elem?`.
    bool isClass = false;
    bool shareable = false;      // a `shareable class`: atomic counts, fields fixed after Init
    int enumId = -1;             // Enum
    bool payload = false;        // Enum: some case carries data (then it is kept in memory: a tag, then the data)
    std::string name;            // as messages print it: int, ptr<unsigned char>, Vec2, List<int>, (int, int) => bool
    // Func (section 29): a function value, 16 bytes {code, env}. Its parameters are read only; env is 0 or points at
    // the closure's captures, whose first word is the function that cleans them up (0: nothing to clean up).
    std::vector<const Type*> fparams;
    const Type* fresult = nullptr;
    const Type* ferror = nullptr;  // `(T) => R throws E`: its calls give an error word as a throwing function's do (note 50)
    // Round E6 (X12): the type of one lambda (or one named function) given to a generic: laid out as the function type
    // `plainFn` it fits, but a call through it is a direct call of P.funcs[lambdaFn] (with the env when fnEnv), so each
    // copy made for it can inline it. Only made by the checker (Specialize); never written.
    int lambdaFn = -1;
    bool fnEnv = true;
    const Type* plainFn = nullptr;
    // Iface (section 29): a value of an interface, 16 bytes {data, vtable}: data points at the struct value (a block of
    // its own when the interface value owns it); the vtable is [cleanup or 0, size, the struct's index, methods...].
    int ifaceId = -1;
    // Param: a type parameter while a generic body is checked against its constraints (never compiled): what it must
    // implement.
    std::vector<int> bounds;
    mutable int cleanup = -1;    // worked out on first use: 1 when the value owns something (design note 3.1 rule 1)
    mutable int inits = -1;      // worked out on first use: 1 when a new value has field starting values to set

    bool IsInt() const { return kind == Kind::Int; }
    bool IsFloat() const { return kind == Kind::Float; }  // float or double: size 4 or 8, held as its IEEE 754 bits
    bool IsChar() const { return kind == Kind::Char; }    // a Unicode scalar value in 32 bits
    // Kept in memory and handled by address (copied as bytes): structs, arrays, and str and slices (a pointer and a
    // length, 16 bytes).
    bool IsAggregate() const {
        return kind == Kind::Struct || kind == Kind::Str || kind == Kind::Array || kind == Kind::Slice ||
               (kind == Kind::Enum && payload) || kind == Kind::Func || kind == Kind::Iface || kind == Kind::Param ||
               kind == Kind::Weak;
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
    std::vector<int> implements;  // the interfaces it implements (index into Program::ifaces)
    std::vector<std::shared_ptr<FuncDecl>> defaultDecls;
    bool implementsDone = false;  // Implements has run (an instance may be made before or after the pass)
    // interfaces added by `extend S : I` (design note 2.3), each with the module that wrote it (names resolve there)
    std::vector<std::pair<std::shared_ptr<TypeRef>, std::string>> extendImplements;  // its copies of interface default bodies it did not write
    int boxDrop = -1;             // the cleanup function of a block that an interface value owns (see Type::Iface)
    // A `class` (design note 38): fields sit after the 16-byte object header (their offsets count it); objSize is the
    // whole object's size. weakUsed: some `weak` field refers to this class, so the object's memory waits for its weak
    // count (else it is freed as soon as the strong count reaches zero). release / destroy: the functions that drop one
    // reference (an interface value's cleanup) and that clean up and free an object whose count reached zero.
    bool isClass = false;
    bool isShareable = false;
    int objSize = 16;
    int objAlign = 8;
    bool weakUsed = false;
};

struct FuncInfo;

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
    bool ownCopy = false;           // in an `own` lambda: the copy of a name it captures
    bool borrowingClosure = false;  // holds a lambda that borrows names (section 29): it cannot move
    int lentToClosure = 0;          // a lambda kept in a variable (made on this line) borrows it: it cannot move
    int frozenAt = 0;               // walked by a `foreach` over a dynamic (its line): it cannot change in the loop
    // A name a `match` or `is` pattern gives that points into the local variable lentFrom (round E1): it cannot be
    // used after that variable is changed, moved or lent with `ref` (what it pointed at may be gone).
    int lentFrom = -1;
    // The view rule (round E5, design note 69): the variables whose bytes this value may look into (a string_view, or a
    // value that holds one), kRootShared for a string inside a class object, kRootTemp for a new string of a statement;
    // when one of them changes, moves or is lent with `ref`, this variable cannot be read again until it is set again.
    std::vector<int> viewRoots;
    int depth = 0;                  // how many scopes deep it was declared (a view cannot be kept in a shallower one)
    std::vector<int> closureCaps;   // a borrowing lambda kept here: the variables it captures (a call may change them)
    bool refLocal = false;          // `ref var x = place` (round E6, X21): x is that place (lentFrom its variable)
    // Design note 98: where in lentFrom a `ref` local's place is, step by step (".f" a field, "[k]" an array item at a
    // constant index, "" one at an index not known while compiling, "@k" / "@" an item of a List at a constant / other
    // index); a change to a part of lentFrom that does not overlap it leaves x usable. Set only when it is known.
    std::vector<std::string> lentPath;
    bool lentPathKnown = false;
    bool threadShared = false;      // design note 71: a name a lambda on other threads (thread.Gather ..) uses: read only
    bool ctorField = false;         // hidden: a constructor's field that cannot start as zeros holds a value (Stmt::fieldSetVar)
    // UH-3 (design note 30.6): an okay.sync Guard kept here holds the lock of a Mutex inside these local variables;
    // while it lives they cannot be replaced, moved or lent with `ref` (its Cleanup unlocks the Mutex it came from).
    std::vector<int> guardOf;
};
constexpr int kRootTemp = -10;    // a new string that ends with its statement
constexpr int kRootShared = -11;  // a string inside a class object (any holder of the object can change it)
constexpr int kRootCaller = -12;  // what a parameter's views look into: the caller's, unchanged while this function runs
constexpr int kRootFrame = -13;   // round E6: an array this function made in place (`int[] s = [1, 2]`): its frame holds it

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
    // Round E5, the view rule: its body has been checked, and whether it keeps a view its caller gave it in a place of
    // the caller's (a `ref` parameter, `this`, memory behind a pointer). A call of one that does not lets the caller's
    // `ref` places keep nothing new.
    bool viewsChecked = false;
    bool keepsViews = false;
    int defaultOf = -1;            // a method made from an interface's default body: the interface (sees only its methods)
    std::string display;           // as messages print it: f, Vec2.Length, Max<int>
    // Generics: a generic function is a template that is never checked or lowered itself; each distinct list of type
    // arguments makes one instance with its own copy of the declaration, checked and lowered like any function.
    bool isGeneric = false;
    std::map<std::string, const Type*> tbind;
    std::shared_ptr<FuncDecl> ownDecl;
    std::string usedAt;            // an instance: "file:line:col" of the first use (for messages)
    // round E4: an instance first used in a copy okay.meta made for one field (or in an instance that was): that field,
    // so a meta.Refuse in it is shown at the field ("the field `x` (T) of S"), in its file, not inside the library.
    std::string originText;
    int originFile = -1;
    int originLine = 0;
    int originCol = 0;
    // `ref T f(..)` (design note 3.1 rule 4): the result is the address of a place inside a parameter. It may be
    // changed through when the function has a `ref` parameter (refChangeable), else it is only read.
    bool refResult = false;
    bool refChangeable = false;
    // `throws E` (design note 35): the error it can give (an enum of at most 8 bytes), or null. Returned beside the
    // result: the second result register holds 0, or the error's bytes plus one.
    const Type* error = nullptr;
    // A method of a generic struct's instance is checked and compiled only when something calls it (as a C++ template's
    // members are), so List<String> works although List.Sort needs `<` (section 22). Cleanup is always used.
    bool lazy = false;
    bool used = false;
    bool checked = false;  // its body was checked: it is compiled
    // C interop (section 21): cAbi functions use the C calling convention of the target (System V on linux-x64, the
    // Microsoft x64 one in a windows-x64 object, section 33) and C layout (export "C" and extern "C"); isExtern ones
    // have no body here (a C function linked in from elsewhere). Their symbol is their own name. kernel32: an extern of
    // the standard library on windows-x64 (okay.os.layer, design note 28), reached through OkayCodegen's adapter.
    bool cAbi = false;
    bool isExtern = false;
    bool kernel32 = false;
    // A lambda's body (section 29): it takes the closure's env as one more integer argument after the others.
    // envKind 1: env holds the addresses of the names it borrows (8 bytes each, after the first word); 2: env is a heap
    // block that owns copies of them (at capOffsets). capVars are the variables in the body that stand for them.
    bool isLambda = false;
    bool inferError = false;  // design note 71: a lambda given to okay.thread whose error type its `throw`s and `try`s say
    int envKind = 0;
    int envSize = 0;
    std::vector<int> capVars;
    std::vector<int> capOffsets;
    int closureOf = -1;  // the cleanup function of an owning lambda's env: the lambda's index (no body of its own)
    int boxDropOf = -1;  // the cleanup function of a struct's block owned by an interface value: the struct's index
    int dropFn = -1;     // an owning lambda: its env's cleanup function
    int classDropOf = -1;  // design note 38: the function that cleans up and frees an object of this class (its one argument)
    // Round E6 (X12): a function with a parameter of a function type keeps an unchecked copy of its declaration, from
    // which a copy is made for each lambda given to it (`paramOverride`: those parameters' lambda types).
    std::shared_ptr<FuncDecl> pristine;
    std::vector<std::pair<int, const Type*>> paramOverride;
    int specialOf = -1;  // a copy made for lambdas: the function it was made from
    bool probe = false;  // a lambda checked only to learn its result type (a query's step): never compiled
    bool templateCheck = false;  // design note 71: the instance a generic is checked as (against its constraints) only
};

// An interface (section 29). Each method is described by a FuncInfo that is never compiled (params[0] is the
// interface itself, as `this`), so calls are checked like a method's.
struct IfaceInfo {
    std::string name;
    std::string module;
    const InterfaceDecl* decl = nullptr;
    Type* type = nullptr;
    std::vector<FuncInfo> methods;  // the base interface's first, then its own: the vtable order
    std::vector<int> owner;         // per method: the interface that declares it (whose default body it is)
    int base = -1;                  // `interface Solid : Shape`: Shape
    std::vector<int> moreBases;     // `interface C : A, B` (round E6): B and later ones (their methods follow A's)
    // `interface Container<T>`: the template (isGeneric, never used as a type) and its instances (templ, tbind, ownDecl)
    bool isGeneric = false;
    int templ = -1;
    std::map<std::string, const Type*> tbind;
    std::shared_ptr<InterfaceDecl> ownDecl;
    int state = 0;                  // 0 methods not worked out, 1 in progress, 2 done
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
    bool isText = false;  // `const string_view NAME = "text"` (design note 150): each use reads as the literal `text`
    std::string text;
};

// One piece of a variable's starting value: a whole number of `size` bytes at `offset`, or a str's text (16 bytes).
struct InitItem {
    int offset = 0;
    int size = 0;
    __int128 value = 0;
    bool isStr = false;
    std::string text;
    std::string code;  // a C function pointer: the symbol whose address goes here (design note 41)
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
    bool mapped = false;  // over 1 MiB: the data item holds the address of memory main maps at start (design note 56)
};

// Calls that are not calls of a function in the program.
enum Builtin {
    kNoBuiltin = 0, kStrLength = 1, kStrData = 2, kFramePointer = 3, kTraceTable = 4,
    kStrFind = 5, kStrStarts = 6, kStrEnds = 7,  // s.find(t), s.startsWith(t), s.endsWith(t): okay.core helpers
    kStrEq = 8,                                  // a == b and a != b on strs (okay.core's StrEq)
    kStrCompare = 18,  // a < b, <=, >, >= on strs (round E2): okay.core's StrCompare(a, b) compared with 0
    kValueCompare = 19,  // x.Compare(y) on a number, char or str (round E2): below 0, 0 or above 0
    kProcessArgs = 9,  // okay.arch.linux_x64's ProcessArgs(): where main's argc and argv are kept (okay.os, section 27)
    kSyscall0 = 10,                              // kSyscall0 + n: SyscallN
    // Stage 4 and 5 (design note section 22)
    kMake = 20,         // `T()` or `T(args)`: a struct's zero value, then its Init method when it has one
    kEnumMake = 21,     // `E.Case(..)` or `E.Case`: an enum value with data (Expr::variant)
    kSizeOf = 22,       // SizeOf<T>(): the bytes a T takes, an unsigned long constant
    kCleanupAt = 23,    // CleanupAt(p): in `unsafe`, run the cleanup of the value p points at
    kNeedsCleanup = 24, // NeedsCleanup<T>(): a bool constant
    kHash = 25,         // Hash(x): an unsigned long from an integer, bool, char or str (okay.core's HashU64 / HashStr)
    kPanic = 26,        // panic("message"): the message must be a literal
    kCheckIndex = 27,   // CheckIndex(i, n): panics with "index out of bounds" unless i < n
    // okay.math intrinsics (section 21): math.Sqrt and math.Floor of float/double. (Wrapping arithmetic is the
    // operators `+%`, `-%`, `*%` since round E1; math.WrappingAdd/Sub/Mul are refused with OS2109.)
    kMathSqrt = 30, kMathFloor = 31,
    // okay.math's whole-number intrinsics (design note 116.5): whether a + b, a - b, a * b or a / b has no value in
    // the operands' type (kids[1], kids[2]), a bool; and MinValue<T>() / MaxValue<T>(), constants.
    // okay.math's bit functions (design note 116.7), on the integer in kids[1] (the rotates' count in kids[2]): the
    // counts give an int, the others the operand's type. Real instructions where the CPU has them (Lower.cpp, Op::Bit).
    kCountOnes = 70, kLeadingZeros = 71, kTrailingZeros = 72, kRotateLeft = 73, kRotateRight = 74, kSwapBytes = 75,
    kPtrDiff = 76,  // `q - p` on two pointers of one type (design note 116.6): how many elements apart, a long
    kAddOverflows = 65, kSubOverflows = 66, kMulOverflows = 67, kDivOverflows = 68, kIntLimit = 69,
    // Threads (design note 30): okay.arch.linux_x64's thread intrinsics; Expr::made is the atomic value's type.
    kAtomicLoad = 80, kAtomicStore = 81, kAtomicStoreRelease = 82, kAtomicExchange = 83, kAtomicCas = 84,
    kAtomicAdd = 85, kAtomicFence = 86, kSpinHint = 87, kThreadPointer = 88, kSetThreadPointer = 89,
    kStartThread = 90, kEndThread = 91, kOnWindows = 92, kTlsImage = 93, kTlsSize = 94,
    kSpawn = 95,  // `spawn F(args)`: Expr::callee is F, Expr::made the result type (okay.thread.NoResult for void)
    kThreadsUsed = 96,  // sys.ThreadsUsed(): whether the program starts threads, a constant once the whole program is checked
    kCleanupAndFree = 97,  // CleanupAndFree(p, size): CleanupAt(p), then okay.mem's Free(p, size), with a work list (Box)
    kCFuncName = 98,   // a C function (export or extern "C") named as a value: its address (design note 41)
    kCallCValue = 99,  // f(args) where f is a C function pointer (kids[0]): a call with the C convention through it
    kAsyncCall = 100,  // a call of an `async function` (design note 73): its Task; Expr::made is the task's result type
    // Function values (section 29)
    kCallValue = 40,    // f(args) where f is a function value (kids[0] is it): through its code, env last
    kFuncName = 41,     // a function named as a value (Expr::callee): {its code, 0}
    kIfaceCall = 42,    // x.M(args) on an interface value: through its vtable (Expr::made the interface, variant M's index)
    // Classes (design note 38)
    kClassSame = 50,    // a == b, a != b on references to class objects with no Equals method: the same object
    // SIMD vectors (design note 61); Expr::made is the vector type
    kVecMake = 60,      // T(), T(x), T(l0, l1, ..): zeros, every lane x, or the lanes
    kVecLoad = 61,      // T.Load(src, i): lanes src[i] .. src[i + n - 1] of an array or slice (bounds checked)
    kVecStore = 62,     // v.Store(dst, i): the lanes into dst[i] .. dst[i + n - 1]
    kVecOp = 63,        // an operator or method on vectors: Expr::vecOp (VecOpCode) says which
    kVecFromBits = 64   // T.FromBits(v): the same 16 bytes seen as T
};

// What an okay.math whole-number intrinsic gives for known operands of the integer type with `size` bytes (`isSigned`):
// the checker's folding and the compile-time evaluator share it, so both agree with the compiled code.
inline __int128 IntIntrinsicValue(int builtin, int size, bool isSigned, __int128 a, __int128 b) {
    const int bits = size * 8;
    const __int128 lo = isSigned ? -(static_cast<__int128>(1) << (bits - 1)) : 0;
    const __int128 hi = isSigned ? (static_cast<__int128>(1) << (bits - 1)) - 1 : (static_cast<__int128>(1) << bits) - 1;
    auto outside = [&](__int128 v) { return v < lo || v > hi; };
    switch (builtin) {
    case kAddOverflows: return outside(a + b);
    case kSubOverflows: return outside(a - b);
    case kMulOverflows: return outside(a * b);
    case kDivOverflows: return b == 0 || (isSigned && a == lo && b == -1);
    default: break;
    }
    // the bit functions work on the value's `bits` bits, as an unsigned number; a result that is a value of the type
    // is read back with the type's sign
    const unsigned __int128 mask = (static_cast<unsigned __int128>(1) << bits) - 1;
    unsigned __int128 x = static_cast<unsigned __int128>(a) & mask;
    auto typed = [&](unsigned __int128 v) {
        v &= mask;
        if (isSigned && ((v >> (bits - 1)) & 1)) return static_cast<__int128>(v) - (static_cast<__int128>(1) << bits);
        return static_cast<__int128>(v);
    };
    switch (builtin) {
    case kCountOnes: {
        int n = 0;
        for (; x != 0; x &= x - 1) ++n;
        return n;
    }
    case kLeadingZeros: {
        int n = 0;
        while (n < bits && !((x >> (bits - 1 - n)) & 1)) ++n;
        return n;
    }
    case kTrailingZeros: {
        int n = 0;
        while (n < bits && !((x >> n) & 1)) ++n;
        return n;
    }
    case kRotateLeft:
    case kRotateRight: {
        int n = static_cast<int>(static_cast<unsigned __int128>(b) & static_cast<unsigned>(bits - 1));  // modulo the width
        if (builtin == kRotateRight) n = (bits - n) % bits;
        if (n == 0) return typed(x);
        return typed((x << n) | (x >> (bits - n)));
    }
    case kSwapBytes: {
        unsigned __int128 r = 0;
        for (int i = 0; i < size; ++i) r = (r << 8) | ((x >> (8 * i)) & 0xff);
        return typed(r);
    }
    default: return 0;
    }
}


// The vector operations of kVecOp (design note 61). Binary operators and methods take the receiver (or left side) and
// one more vector; Select takes the mask as receiver and two vectors; Shuffle and ShuffleWith their lane numbers in
// Expr::vecPick.
enum VecOpCode {
    kVNone = 0, kVAdd, kVSub, kVMul, kVDiv, kVAnd, kVOr, kVXor, kVAndNot, kVNot, kVNeg, kVAbs, kVSqrt, kVMin, kVMax,
    kVEq, kVNe, kVLt, kVLe, kVGt, kVGe, kVShl, kVShr, kVShuffle, kVSum, kVAny, kVAll, kVToFloat, kVToInt,
    kVSame,      // a == b: every lane equal (a bool)
    kVDiffer,    // a != b: some lane not equal (a bool)
    kVSelect     // mask.Select(a, b): a's lane where the mask's lane is all ones, else b's
};

struct Program {
    std::vector<std::unique_ptr<ModuleFile>> files;  // [0] the program, [1] the prelude okay.core, then imported modules
    std::vector<std::unique_ptr<Type>> typeStore;
    // deques: instances of generics are added while other entries are being worked on, so references must stay valid
    std::deque<StructInfo> structs;
    std::deque<EnumInfo> enums;
    std::deque<FuncInfo> funcs;
    std::deque<IfaceInfo> ifaces;
    std::set<std::pair<int, int>> vtables;  // (struct, interface) pairs a value is converted for: one vtable each
    std::vector<ConstInfo> consts;
    std::vector<GlobalInfo> globals;
    int mainFunc = -1;
    int panicFn = -1;  // okay.core's PanicSite, which every failed run-time check calls
    std::map<std::string, int> preludeFn;  // the okay.core helpers the compiler calls itself (StrEq, Utf8Decode, ...)
    // `okayscript build --emit obj` (section 21): no `main` is needed, and a `main` there is an ordinary function.
    bool objectMode = false;
    // `--freestanding` (design note 123): no operating system layer. Checked as an object (objectMode: no main), with the
    // `freestanding` build constant; `freestandingExe` when the output is an executable (no C program links it, so
    // `extern "C"` is refused as in a program), whose start code calls `entry` (a function of the program file).
    bool freestanding = false;
    bool freestandingExe = false;
    // A linux-x64 program that loads libraries (okay.dylib, design note 60): it is a dynamically linked program that
    // starts through the C library (libc.so.6 and the system's loader), so the standard library's `extern "C"`
    // functions (dlopen, pthread_create) are the C library's; threads are started by the C library and the thread
    // pointer of OkayScript's own blocks is GS's base (the C library owns FS).
    bool hosted = false;
    std::string entry;
    int entryFn = -1;
    // The program calls okay.arch.linux_x64's ProcessArgs() (okay.os's Args): main keeps its argc and argv for it.
    bool usesProcessArgs = false;
    // Threads (design note 30): the program starts threads or has threadlocal variables, so main sets up the main
    // thread's block; the thread-local area's size (a multiple of 16); the functions `spawn` starts (each gets an entry
    // function); okay.thread's SpawnBlock, SpawnStart, ThreadEnter and ThreadLeave.
    bool usesThreads = false;
    bool usesMappedGlobals = false;  // a module variable over 1 MiB (design note 56): main maps its memory first
    int tlsSize = 0;
    std::vector<int> cleanupGlobals;  // module variables holding a `C?` (class), cleaned up when main ends (38.7)
    std::vector<int> spawns;
    std::map<std::string, int> threadFn;
    int memAlloc = -1, memFree = -1;  // okay.mem's Alloc and Free: an owning closure's env is a block of its own
    // Classes (design note 38): the program makes class objects; `classDrop[structId]` is the index of that class's
    // cleanup-and-free function (Program::funcs).
    bool usesClasses = false;
    std::map<int, int> classDrop;
    // async functions (design note 73): okay.async's NewTask, Start, AwaitReady and FreeTask, which the lowering calls.
    std::map<std::string, int> asyncFn;
};

// Check the program (the file being built) together with the prelude okay.core (from okayscript/okay/core.okay) and the
// modules it imports. The trees are moved into the returned Program.
// `files` is the program (file 0), the prelude (file 1), then every module they import, directly or not.
// `target`: on linux-arm64 and windows-x64 each system call must be one the target has (Target.hpp, error OS2031).
// `report` (design note 117): with one, the checker goes on after a mistake where that is safe (the next item of a
// declaration pass, the next statement, the next function) and never throws CompileError: every mistake is in
// report->errors, in the order found (the first is the one a run without a report throws). The Program is then for
// reading only (hover, completion), and only when report->bodiesOnly says the declarations were all right.
struct CheckReport {
    std::vector<CompileError> errors;
    std::vector<Diagnostic> warnings;        // the checker's own warnings (OS3006)
    std::vector<WarnList>* warn = nullptr;   // per file: Warn.cpp's variables; the checker marks the ones it met
    bool bodiesOnly = false;                 // every mistake is inside a function body, a constant or a variable
};
// A `--freestanding` build (design note 123; Program::freestanding): on, whether the output is an executable, and the
// entry function's name (empty: none, an object whose `export "C"` functions are called by the code it is linked with).
struct FreestandingBuild {
    bool on = false;
    bool executable = false;
    std::string entry;
};
std::unique_ptr<Program> CheckProgram(std::vector<std::unique_ptr<ModuleFile>> files,
                                      Target target = Target::LinuxX64, bool objectMode = false,
                                      CheckReport* report = nullptr, const FreestandingBuild& free = FreestandingBuild(),
                                      bool hosted = false);
// objectMode: the files become an object file for a C or C++ program (`--emit obj`, section 21), not an executable.

// Whether a value of type `t` needs cleanup (design note 3.1 rule 1): its type has a Cleanup method or holds a value
// that does. For a checked program (all its types are laid out).
bool TypeNeedsCleanup(const Program& p, const Type* t);
bool TypeHoldsLock(const Program& p, const Type* t);  // design note 22.1: never copied (okay.sync state)
// A call's arguments as its callee takes them: the receiver first for a method call (`x.M(a)`: x, a), then the rest.
std::vector<const Expr*> CallArgsWithReceiver(const Expr& call);
// The name a method is shown by in messages and traces: "constructor" and "destructor" for the methods Init and Cleanup.
std::string MemberWord(const std::string& name);
// Visibility (owner point 3, design note 75). A struct, or the template a generic struct's instance was made from (the
// instances of one template are one type's code for privacy).
int RootStruct(const Program& P, int sid);
// One module for `internal`: the module itself; the library's modules (okay.*) are one module for it, built and shipped
// together (okay.dynamic reads a List's items, okay.json a string's bytes).
bool SameModule(const std::string& a, const std::string& b);
// Whether code of module `useModule` (in a method of struct `useMethodOf`, or -1) may use a member of struct `sid` with
// visibility `vis` declared in `declModule`: public anywhere, internal in its module, private in its type's own code
// (methods, constructor, destructor, accessors, and `extend` methods of that module).
bool MemberSeen(const Program& P, int sid, Visibility vis, const std::string& declModule, const std::string& useModule,
                int useMethodOf);
// The migration tool's list (`okayscript check --visibility-list`, design note 75): while set, a member used where it is
// not visible (OS2190) and an interface method not written `public` (OS2192) are noted here as
// "file:line:col: word" (the declaration and the word it needs) and checking goes on. Null: they are errors.
void SetVisibilityList(std::vector<std::string>* out);
std::vector<std::string>* VisibilityListOut();
// Whether a new value of type `t` has field starting values to set after it is zero-filled (section 29): a struct with
// a `$init` method (some field written `T f = value`), or one that holds such a value, or an array of them.
bool TypeHasInits(const Program& p, const Type* t);
// The checked place `e` is behind a raw pointer (`*p`, `p[i]`, or a field or array element of one).
bool BehindRawPointer(const Expr& e);

}  // namespace native
}  // namespace okayscript
