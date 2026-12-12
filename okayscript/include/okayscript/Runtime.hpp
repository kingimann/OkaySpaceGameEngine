#pragma once
// The OkayScript interpreter core: scopes, calls, natives and the walk over the syntax tree (Ast.hpp).
//
// It is a template over the value type V, so one core runs both the standalone okayscript::Value (Value.hpp) and the
// engine's vs::VsValue. V must have the script-value interface: constructors from float, bool, std::string and its
// vector type; MakeArray/MakeMap; IsNumber/IsBool/IsString/IsVec3/IsArray/IsMap/IsObject; AsFloat/AsBool/AsString/
// AsVec3/AsArray/AsMap/AsObjectId; NumberPtr (the number, or nullptr), SetNumber, SetBool, StringPtr. The definitions are in detail/Runtime.ipp, detail/Eval.ipp and detail/Vm.ipp; the standalone value
// is instantiated in src/Instantiate.cpp, another value type where its program includes those files once.
#include "okayscript/Ast.hpp"
#include "okayscript/Bytecode.hpp"
#include "okayscript/Environment.hpp"
#include "okayscript/Error.hpp"
#include "okayscript/Native.hpp"
#include "okayscript/detail/TypedNumbers.hpp"   // TypedNumbersOn (Limits::nativeNumbers)
#include <atomic>
#include <deque>
#include <exception>
#include <functional>
#include <iosfwd>
#include <type_traits>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace okayscript {

template <class V> class BasicRuntime;

/// A number no runtime has used before: BasicRuntime::varEpoch takes a new one whenever cached variable places may
/// have gone stale, so a cache filled by one runtime (or before a change) never matches.
inline unsigned long long NextVarEpoch() {
    static std::atomic<unsigned long long> next{0};
    return ++next;
}

/// A slot's state byte: 0 while its declaration has not run, else kDeclared with the variable's kind (VarKind).
constexpr unsigned char kDeclared = 0x80;

/// One scope. A function's or lambda's locals are slots in its frame (`slots`, named by `chunk`->slotNames); names
/// declared any other way (top-level code, a host) are in `vars`.
namespace detail {
/// The names a lambda's and a generator's call scopes carry (Env::fnName); a named function's is its own name. Only a
/// named function's call is a boundary of the name lookup under the typed number model (design note 194).
inline const std::string& LambdaScopeName() { static const std::string k("lambda"); return k; }
inline const std::string& GeneratorScopeName() { static const std::string k("generator"); return k; }
} // namespace detail
template <class V> struct BasicEnvironment {
    std::unordered_map<std::string, V> vars;
    std::unordered_map<std::string, unsigned char> kinds;   ///< typed / const variables only
    const Chunk* chunk = nullptr;           ///< the running body's code, when it has slots
    V* slots = nullptr;                     ///< its slot values
    unsigned char* slotState = nullptr;     ///< 0 = not declared yet, else kDeclared | kind
    /// Closures: a map of the variables a lambda made here keeps (the body's Chunk::boxNames, declared into it), whose
    /// "__up" entry is the box of the code the running lambda was made in, and so on outwards. Not a map: none.
    V env;
    const std::vector<std::string>* boxed = nullptr;   ///< the names this scope declares into `env`
    /// For the debugger (call stack): the function this scope is a call of ("Update", "Enemy.Hit", "lambda"; null:
    /// not a call), and the line and column of the statement that called it.
    const std::string* fnName = nullptr;
    int callerLine = 0, callerCol = 0;
    /// The slot named n, or -1.
    int SlotOf(const std::string& n) const {
        if (!chunk) return -1;
        const auto& names = chunk->slotNames;
        for (std::size_t i = 0; i < names.size(); ++i) if (names[i] == n) return (int)i;
        return -1;
    }
};

/// What the program running the interpreter adds to the language. Every hook is optional (return false = "not mine").
/// The engine answers its scene names, object references and components here.
template <class V> class BasicHost {
public:
    virtual ~BasicHost() = default;
    /// A dotted name the language does not know (`Time.deltaTime`): set `out` and return true to answer it.
    virtual bool ReadName(BasicRuntime<V>&, const std::string& /*name*/, V& /*out*/) { return false; }
    /// An assignment to such a name (`Time.timeScale = 0.5`): return true when handled.
    virtual bool WriteName(BasicRuntime<V>&, const std::string& /*name*/, const V& /*v*/) { return false; }
    /// A call to a function that is neither a native nor a script function: set `out` and return true to answer it.
    virtual bool CallUnknown(BasicRuntime<V>&, const std::string& /*name*/, std::vector<V>& /*args*/, V& /*out*/) { return false; }
    /// `value.name` on a value the language has no property for (an object reference, a component): true when answered.
    virtual bool GetMember(BasicRuntime<V>&, const V& /*value*/, const std::string& /*name*/, V& /*out*/) { return false; }
    /// Like GetMember, asked only after the language's own properties (s.Length, xs.Count) did not match.
    virtual bool GetMemberLast(BasicRuntime<V>&, const V& /*value*/, const std::string& /*name*/, V& /*out*/) { return false; }
    /// `value.name = v` on such a value: true when handled.
    virtual bool SetMember(BasicRuntime<V>&, const V& /*value*/, const std::string& /*name*/, const V& /*v*/) { return false; }
    /// `value.Method(args)` on such a value: set `out` and return true when answered.
    virtual bool CallMember(BasicRuntime<V>&, const V& /*value*/, const std::string& /*method*/, std::vector<V>& /*args*/,
                            V& /*out*/) { return false; }
    /// `yield return value;` inside a coroutine the host runs: hand control back and return true when the coroutine
    /// may go on. Without a host that runs coroutines, `yield` is a runtime error.
    virtual bool YieldValue(BasicRuntime<V>&, const V& /*value*/) { return false; }
};

/// A source-line debugger's view of a running program (breakpoints, stepping and error stops are the host's: the engine
/// adapts this to its ScriptDebugger, the CLI's `--debug` to a prompt). Set BasicRuntime::debug. Before each statement
/// the machine asks Active() (cheap); when it says yes it calls AtLine, which may stop there (look at the stack and the
/// locals through the runtime's Debug* functions) before the statement runs. An error that no try will catch goes to
/// AtError first, while the frames it happened in are still there.
template <class V> class BasicDebugHook {
public:
    virtual ~BasicDebugHook() = default;
    virtual bool Active() const = 0;
    /// A statement at `line` is about to run, `depth` calls deep (1: the function the host called, or top-level code).
    virtual void AtLine(BasicRuntime<V>& rt, int line, int depth) = 0;
    virtual bool ErrorsActive() const { return false; }
    virtual void AtError(BasicRuntime<V>& /*rt*/, int /*line*/, const std::string& /*message*/) {}
};
/// One frame of the running program's call stack, innermost first (BasicRuntime::DebugStack).
struct DebugFrame {
    std::string function;   ///< "Update", "Enemy.Hit", "lambda", "(top level)"
    int line = 0, column = 0;   ///< where it is: the statement running (frame 0) or the call it made
    int scope = 0;          ///< its index in BasicRuntime::scopes (0: top-level code)
};
/// Safety limits (the engine's values by default). Going over one is a LimitError (Error.hpp).
struct Limits {
    int maxCallDepth = 200;                    ///< deeper script recursion is a runtime error, not a crash
    long long maxLoopIterations = 1000000;     ///< per loop run; 0 = no limit
    bool runtimeErrorLines = true;             ///< give runtime errors the line they happened on (the engine: off)
    /// Reading a plain name that nothing declared is a runtime error with its line and column, as the native compiler
    /// refuses it (OS2001), instead of reading as 0. The okayscript command line: on. The engine (whose scripts treat
    /// an unset name as null) and the library's default: off.
    bool unknownNamesAreErrors = false;
    /// The typed number model (detail/TypedNumbers.hpp; LANGUAGE_COMPLETENESS U-1): whole numbers with the native
    /// compiler's types and IEEE doubles and floats instead of 32-bit floats, declared types kept exactly, and the
    /// native division, overflow and divide-by-zero rules (a panic). The okayscript command line: on. The engine (whose
    /// scenes keep their numbers as 32-bit floats: changing that is the owner's decision) and the library's default:
    /// off. It decides how code is compiled, so set it before Run. Only the standalone value has these numbers.
    bool nativeNumbers = false;
    /// Per Interpreter::Run or Call (LimitScope): how many bytecode instructions it may run, counting every function
    /// it calls; 0 = no limit. While a budget is set, the machine counts each instruction (a little slower).
    long long maxInstructions = 0;
    /// Per Run or Call: how much `memoryMeter` may grow from where it was when the run started; 0 = no limit. Checked
    /// at every loop turn and call, so one builtin call (a huge list) can go over before it is seen.
    std::size_t maxMemoryBytes = 0;
    /// What maxMemoryBytes measures: bytes in use. The okayscript CLI counts every allocation of the process. None: the
    /// memory limit is off.
    std::size_t (*memoryMeter)() = nullptr;
};

/// The calling thread's run budgets. A script run on another thread (an engine coroutine) has its own.
struct RunBudgets {
    long long steps = -1;          ///< StepBudget
    long long instructions = -1;   ///< instructions left (Limits::maxInstructions); -1 = no budget
    std::size_t memoryLimit = 0;   ///< the meter may not go over this (Limits::maxMemoryBytes, from the run's start)
    std::size_t memoryGiven = 0;   ///< the limit as given, for the message
    std::size_t (*meter)() = nullptr;
};
inline RunBudgets& Budgets() { thread_local RunBudgets b; return b; }

/// A step budget for the calling thread: how many more loop turns and calls the scripts it runs may make before they are
/// stopped with a runtime error; -1 (the default) is no budget. It counts across every loop and call, so nested endless
/// loops stop too (Limits only caps each loop on its own). The engine's automation command script.run sets it around one
/// run; once it is used up, every further loop turn and call fails again, so a catch cannot keep a script going.
inline long long& StepBudget() { return Budgets().steps; }

/// Sets the instruction and memory budgets of Limits for one run, unless an outer run already set them, and puts the
/// old ones back at the end. Interpreter::Run and Call use it; another host can too.
class LimitScope {
public:
    explicit LimitScope(const Limits& l) {
        if (l.nativeNumbers) { m_typedSaved = detail::TypedNumbersOn(); detail::TypedNumbersOn() = true; m_typed = true; }
        RunBudgets& b = Budgets();
        if (l.maxInstructions > 0 && b.instructions < 0) { b.instructions = l.maxInstructions; m_instructions = true; }
        if (l.maxMemoryBytes > 0 && l.memoryMeter && !b.meter) {
            const std::size_t now = l.memoryMeter();
            b.memoryLimit = now + l.maxMemoryBytes < now ? (std::size_t)-1 : now + l.maxMemoryBytes;
            b.memoryGiven = l.maxMemoryBytes;
            b.meter = l.memoryMeter;
            m_memory = true;
        }
    }
    ~LimitScope() {
        if (m_typed) detail::TypedNumbersOn() = m_typedSaved;
        RunBudgets& b = Budgets();
        if (m_instructions) b.instructions = -1;
        if (m_memory) { b.meter = nullptr; b.memoryLimit = 0; b.memoryGiven = 0; }
    }
    LimitScope(const LimitScope&) = delete;
    LimitScope& operator=(const LimitScope&) = delete;

private:
    bool m_instructions = false, m_memory = false;
    bool m_typed = false, m_typedSaved = false;
};

/// `exit(code)` from a script: stops the program; Run lets it through so the host can end with that code.
struct ExitRequest { int code = 0; };

/// `throw value`: a RuntimeError whose message is the value as text, carrying the value itself for the catch.
template <class V> struct ThrownError : RuntimeError {
    V value;
    ThrownError(const V& v, int line) : RuntimeError(v.AsString(), line), value(v) {}
};

/// A try handler in a running chunk: where its catch starts, the stack depth to go back to, what it pushes (TryBegin b).
struct TryHandler { int pc, sp, mode; };

/// One running foreach: the collection, where it is, and a map's keys. kind 1: a generator; 2: an iterator object
/// (MoveNext / Current).
/// A running query (detail/Query.ipp, design note 231): its source, where it is, and its steps.
template <class V> struct QueryCursor;
/// kind 3: a query view, walked by `query`.
template <class V> struct ForEachState {
    V coll;
    std::size_t i = 0, n = 0;
    std::vector<std::string> keys;
    int kind = 0;
    std::shared_ptr<QueryCursor<V>> query;
};

/// A paused generator body: its frame and everything RunChunk had in flight at the `yield` (detail/Vm.ipp).
template <class V> struct GenRun {
    bool started = false;
    int pc = 0, sp = 0;
    std::vector<V> stack;
    std::vector<TryHandler> handlers;
    std::vector<ForEachState<V>> iters;
    std::vector<long long> counters;
    std::vector<std::exception_ptr> pending;
    V value;   ///< what the last `yield` handed back
};
template <class V> struct Generator {
    ChunkPtr code;                     ///< keeps the compiled body alive
    std::vector<V> slots;
    std::vector<unsigned char> state;
    V env;                             ///< its closure box, if any
    const std::vector<std::string>* boxed = nullptr;
    V self;                            ///< a generator method's object
    std::string selfClass;
    const UserClass* methodClass = nullptr;
    GenRun<V> run;
    bool done = false, running = false;
    V result;                          ///< what its `return` gave (an async function's task keeps it)
};

/// The modules a program imported (import "file.okay"), shared by the program and every module it loads: each
/// module runs in its own runtime, so its globals and functions are its own namespace.
template <class V> struct ModuleSystem {
    /// Find `path` as written in the file `from` ("" = the main program): set the resolved path and the source.
    /// False with `error` set when it cannot be read. Unset: import is an error (the engine sets none).
    std::function<bool(const std::string& path, const std::string& from, std::string& resolved, std::string& source,
                       std::string& error)> load;
    struct Module {
        std::unique_ptr<BasicRuntime<V>> rt;
        std::unique_ptr<Program> prog;
        V exports;
        bool done = false;
        std::string path;
    };
    std::unordered_map<std::string, std::unique_ptr<Module>> byPath;
    std::vector<BasicRuntime<V>*> byId;    ///< 0 = the main program's runtime
    std::vector<std::string> loading;       ///< the import chain being loaded (resolved paths, for the cycle check)
    std::vector<std::string> loadingNames;  ///< the same as written in the imports (for messages)
};

/// The arguments of one native call.
template <class V> class BasicArgs {
public:
    BasicArgs(BasicRuntime<V>& rt, const std::string& name, std::vector<V>& values, int line)
        : m_rt(rt), m_name(name), m_values(values), m_line(line) {}

    std::size_t Size() const { return m_values.size(); }
    bool Has(std::size_t i) const { return i < m_values.size(); }
    /// Argument i, or 0 (null) when it was not given.
    V Get(std::size_t i) const { return i < m_values.size() ? m_values[i] : V{}; }
    const V& operator[](std::size_t i) const { return m_values.at(i); }
    std::vector<V>& All() { return m_values; }

    /// Typed reads: fail with "name(): argument N must be a <type>, got <type>" when argument i is something else.
    double Number(std::size_t i) const;
    std::string String(std::size_t i) const;
    bool Bool(std::size_t i) const;
    typename std::decay_t<decltype(std::declval<V>().AsArray())> List(std::size_t i) const;
    typename std::decay_t<decltype(std::declval<V>().AsMap())> Map(std::size_t i) const;

    /// Call a script function value (a lambda, or a function's name as text) with these arguments.
    V Call(const V& fn, std::vector<V> args) const;

    const std::string& Name() const { return m_name; }
    int Line() const { return m_line; }
    BasicRuntime<V>& Rt() const { return m_rt; }
    /// Throw a RuntimeError "name(): message" on the calling line.
    [[noreturn]] void Fail(const std::string& message) const;

private:
    [[noreturn]] void Need(std::size_t i, const char* type) const;
    BasicRuntime<V>& m_rt;
    const std::string& m_name;
    std::vector<V>& m_values;
    int m_line;
};

template <class V> using BasicNativeFn = std::function<V(BasicArgs<V>&)>;
template <class V> struct BasicNative {
    BasicNativeFn<V> fn;
    Arity arity;
};

template <class V> class BasicRuntime {
public:
    using Env = BasicEnvironment<V>;
    BasicRuntime() = default;
    BasicRuntime(const BasicRuntime&) = delete;
    BasicRuntime& operator=(const BasicRuntime&) = delete;
    /// The main program's runtime frees the modules it imported (they hold the module system too).
    ~BasicRuntime() {
        if (modules && moduleId == 0) {
            auto keep = modules;
            keep->byId.clear();
            keep->byPath.clear();
        }
    }
    std::vector<Env> scopes{1};                                ///< scopes[0] = global; one more per running call
    std::unordered_map<std::string, const FunctionDecl*> functions;
    std::unordered_map<std::string, BasicNative<V>> natives;
    BasicHost<V>* hooks = nullptr;   ///< the embedder's hooks (Interpreter::SetHost)
    Limits limits;
    std::ostream* out = nullptr;   ///< where print writes
    std::istream* in = nullptr;    ///< where input reads
    /// Script call depth, counted per thread (a host may run coroutines on their own threads and stacks).
    static int& CallDepth() { thread_local int depth = 0; return depth; }

    /// Raw builtins: called with the argument values only, no arity or type checks, found right after the natives
    /// (the engine registers its several hundred commands this way). Named arguments are refused unless the name is
    /// in namedArgBuiltins; while one runs, activeArgNames holds the names it was given.
    std::unordered_map<std::string, std::function<V(std::vector<V>&)>> builtins;
    /// A call by name finds the script's own functions before the builtins (the standalone interpreter, so a
    /// program's own `sum` or `map` is not hidden by the library's); natives, the embedder's, still come first. Off in
    /// the engine: its builtins come first, as they always did.
    bool scriptFunctionsFirst = false;
    std::unordered_set<std::string> namedArgBuiltins;
    const std::vector<std::string>* activeArgNames = nullptr;

    /// The line to put in a runtime error (0 when Limits::runtimeErrorLines is off).
    int Ln(int line) const { return limits.runtimeErrorLines ? line : 0; }

    /// The lambdas made so far, by id (LambdaProto: parameters, compiled defaults and body).
    std::unordered_map<int, std::shared_ptr<const LambdaProto>> lambdas;

    // ---- Plain classes (class Item { ... }, made with `new`) ----
    std::unordered_map<std::string, const UserClass*> classes;
    V self;                    ///< the class object a method or constructor is running on
    std::string selfClass;
    const UserClass* methodClass = nullptr;   ///< the class the running method is written in (for `super`)
    /// A class's own static fields (`static int count`), made the first time the class is used: ClassName.count.
    std::unordered_map<std::string, V> classStatics;
    const UserClass* FindClass(const std::string& name) const;
    const UserClass* BaseOf(const UserClass& c) const;
    /// For a generic function's constraints (design note 153): class `type` (or a base) has the method `name`; it
    /// implements the interface `iface` (design note 156).
    bool ClassHasMethod(const std::string& type, const char* name) const {
        const UserClass* c = FindClass(type);
        return c && FindMethod(c, name);
    }
    bool ClassImplements(const std::string& type, const std::string& iface) const;
    V IfaceValue(const V& v, const std::string& iface);
    /// The method `name` of class c or a class it extends; `owner` is the class that has it.
    const MethodDef* FindMethod(const UserClass* c, const std::string& name, const UserClass** owner = nullptr) const;
    /// OS2065 when the method `method` of c cannot be the operator `op` (design note 197; natively OperatorCall).
    void OperatorShape(const UserClass* c, const char* method, const char* op);
    const FieldDef* FindField(const UserClass* c, const std::string& name, const UserClass** owner = nullptr) const;
    /// Whether the running code may use a member of class `owner` (design note 75): a public or internal one anywhere
    /// in the script; a private one in the code of `owner` or of a class that extends it, on any object.
    bool MaySee(bool isPublic, bool isInternal, const UserClass* owner) const;
    /// The static field `name` of class c or a base: its value's place (made on first use), or nullptr.
    V* StaticField(const UserClass* c, const std::string& name);
    /// v as the static field `name` of c (or a base) keeps it: its declared type and item type, typed model only.
    V StaticValue(const UserClass* c, const std::string& name, const V& v);
    /// ClassName.Method(args): a static method. False when `cls` is no class or has no such static method.
    bool CallStatic(const std::string& cls, const std::string& method, std::vector<V>& args, V& out);
    /// `a op b` with a class object on either side that defines `operator op`: true with out set.
    bool ClassOperator(Tok op, const V& a, const V& b, V& out);
    /// `-v` for a class object with a `Negate` method (design note 191): true with v replaced by its result.
    bool NegateObject(V& v);
    /// A binary operator off the number fast path: class operators, then the language's rules (detail::Arith).
    V BinarySlow(Tok op, const V& a, const V& b);
    /// AppendSlot's long form (design note 241): `cur + add` as LoadSlot and Binary + work it out (`cur` is the slot's
    /// value when `declared`, else the name `name` is read). Kept out of the machine's loop.
    V AppendSum(bool declared, const V& cur, const V& add, const std::string& name, NameCache* cache, int column);
    /// `v is type`: a class v's class is or extends, or a kind of value (number, int, string, bool, list, map,
    /// function, event, vector, generator, null, object).
    bool IsType(const V& v, const std::string& type);
    /// v as text: a class object with a ToString() method prints what it returns.
    std::string Text(const V& v);
    /// A method a struct has from okay.core's interface it lists (T-60, design note 224): Equals (Equality), Compare
    /// (Ordered), Hash (Hashing), Copy (Copying), made from its fields as natively; false when it has none.
    bool DerivedMethod(const V& inst, const UserClass* c, const std::string& method, std::vector<V>& args, V& out);
    static bool ListsInterface(const UserClass* c, const char* iface);
    /// Queries (L-60, design note 231; detail/Query.ipp): `src.m(args)` when m is a query step on a query source (a
    /// view, or a result worked out); false when it is not a query.
    bool QueryMethod(const V& src, const std::string& m, std::vector<V>& args, V& out);
    std::shared_ptr<QueryCursor<V>> QueryStart(const V& view);
    std::shared_ptr<QueryCursor<V>> QuerySource(const V& src, bool reversed);
    bool QuerySourceNext(QueryCursor<V>& q, std::vector<V>& item);
    bool QueryNext(QueryCursor<V>& q, std::vector<V>& item);
    V QueryApply(const V& f, const std::vector<V>& item, const std::string& op, const V* acc = nullptr);
    /// `xs.Sort()` of a List of struct values: by their Compare (their own, or the one Ordered makes), as natively.
    bool SortObjects(const V& v, const std::string& m, std::vector<V>& a);
    /// super(args) / super.Method(args) inside a method or constructor.
    V CallSuper(const std::string& name, std::vector<V>& args, int line);
    UserClass* ClassOf(const V& inst);
    [[noreturn]] void Private(const std::string& name, const UserClass& owner) const;
    bool HasMethod(const std::string& name);
    const FieldDef* SelfField(const std::string& n);
    /// Inside a method, whether `n` is a property of the object's class (design note 75: written alone, it is this.n).
    bool SelfProperty(const std::string& n) const;
    void WriteField(const V& inst, const FieldDef& f, const V& v);
    V GetMember(const V& inst, const std::string& name, bool external);
    void SetMember(const V& inst, const std::string& name, const V& v, bool external);
    V CallMethod(const V& inst, const std::string& method, std::vector<V>& args, bool external);
    V MakeInstance(const std::string& type, std::vector<V>& args, const std::vector<std::string>* names = nullptr);
    /// `P(1, y: 2)` for a class with no constructor: the values go to its fields (design note 125).
    void FromFields(const UserClass& c, V& inst, std::vector<V>& args, const std::vector<std::string>* names);
    /// `v with { y = 0 }`: a copy of the object v with those fields changed (design note 127).
    V WithFields(const V& v, std::vector<V>& vals);
    /// v itself, or a copy when it is an object of a `struct` (design note 129): a new object with the same fields,
    /// those that are struct objects copied too (natively a struct holds its struct fields in place); a field that
    /// holds a class object or a list still shares it, as natively.
    V CopyStruct(const V& v);
    /// A kept value's own copy: a struct (CopyStruct) or a fixed array `T[N]` with its items (design note 212).
    V CopyKept(const V& v);
    /// Op::PlaceGuard (design note 134): walk the dotted name `path` from a parameter or `foreach` name (kind 0, 1) or
    /// from the `this` of a struct method (kind 2); true while every value walked is a struct object. `obj` is the
    /// last value walked.
    bool GuardWalk(const std::string& path, int kind, V& obj);
    /// The end of a PlaceGuard: when `on`, the place written (`obj`; for a method call, the `ref this` method
    /// `method` of `obj`) belongs to a struct the body can only read: the native error (OS2006).
    void GuardEnd(bool on, const V& obj, const std::string& root, int kind, const std::string* method, int line);

    // ---- Destructors: `destructor() { ... }` in a class (2026-12-05), kept as the method named "~" ----
    /// The objects whose last reference has gone, each waiting for its destructor (its fields, "__class" among them).
    /// An object of a class with a destructor is made with a deleter that moves its fields here; the runtime runs the
    /// destructors when a call returns and when the top-level code ends (RunDestructors). A spin lock, as a host may
    /// drop values on another thread (no <mutex> here: CLAUDE.md rule 21a).
    struct Dying {
        std::atomic<bool> lock{false};
        std::atomic<bool> any{false};
        std::vector<typename V::Map> list;
        void Add(typename V::Map&& fields) {
            while (lock.exchange(true, std::memory_order_acquire)) {}
            list.push_back(std::move(fields));
            any.store(true, std::memory_order_release);
            lock.store(false, std::memory_order_release);
        }
        bool Take(typename V::Map& out) {
            while (lock.exchange(true, std::memory_order_acquire)) {}
            const bool got = !list.empty();
            if (got) { out = std::move(list.back()); list.pop_back(); }
            if (list.empty()) any.store(false, std::memory_order_release);
            lock.store(false, std::memory_order_release);
            return got;
        }
    };
    std::shared_ptr<Dying> dying = std::make_shared<Dying>();
    bool runningDestructors = false;
    /// Whether class c or a class it extends has a destructor.
    bool HasDestructor(const UserClass* c) const;
    /// Runs the destructor of every object waiting in `dying` (and of the objects those destructors let go of).
    void RunDestructors() { if (dying->any.load(std::memory_order_acquire) && !runningDestructors) RunDestructorsNow(); }
    void RunDestructorsNow();

    // ---- `static` variables: one copy shared by every run of the same source (SharedStatics) ----
    std::shared_ptr<Env> statics;
    void DefineStatic(const std::string& n, const V& v, unsigned char kind);
    /// The statics shared by every interpreter that runs `source`.
    static std::shared_ptr<Env> SharedStatics(const std::string& source);

    // ---- Events: `OnHit += Handler` listeners, fired by FireSubs (the host, or a native) ----
    struct Sub { std::string name; V fn; };
    std::vector<Sub> subs;
    /// The host's event names that mean the same event ("OnClick" and "on_click"); the name itself by default.
    std::function<std::string(const std::string&)> canonEvent;
    void AddSub(const std::string& event, const V& fn);
    void RemoveSub(const std::string& event, const V& fn);
    bool HasSub(const std::string& event) const;
    void FireSubs(const std::string& event, std::vector<V>& args);

    Env& Global() { return scopes.front(); }
    void Define(const std::string& n, const V& v);
    void DefineTyped(const std::string& n, const V& v, unsigned char kind);
    void Assign(const std::string& n, const V& v);
    V Get(const std::string& n) const;
    bool Has(const std::string& n) const;
    /// The variable `n` in the scopes or the statics (one search), or nullptr. Not a class field. When it is found in
    /// a scope and `cache` is given, the cache is filled in (bytecode Load and Store).
    const V* Lookup(const std::string& n, NameCache* cache = nullptr) const;
    /// A named function's or method's call scope under the typed number model (`okayscript script`): a name not found
    /// in it is looked for in the globals next, not in its callers' scopes (design note 194: a method's field read found
    /// a caller's local of the same name). Lambdas and generators, and the engine's rules, keep dynamic scoping.
    bool CallBoundary(const Env& e) const {
        return limits.nativeNumbers && e.fnName && e.fnName != &detail::LambdaScopeName() &&
               e.fnName != &detail::GeneratorScopeName();
    }
    /// Assign, and fill `cache` in when the value landed in a scope with no type or const rule on it.
    void AssignCached(const std::string& n, const V& v, NameCache& cache);
    /// Changes whenever a scope opens or closes or a variable is declared: cached variable places are then stale.
    /// Code that pushes, pops or moves scopes itself (a host parking a coroutine) calls BumpVars.
    unsigned long long varEpoch = NextVarEpoch();
    void BumpVars() { varEpoch = NextVarEpoch(); }
    /// Like varEpoch, for cached globals no local can hide (a name not in localNames): those stay good across calls.
    /// Changes when a type rule may change, a static is set, a name becomes a local, or the functions are (re)loaded.
    unsigned long long globalEpoch = NextVarEpoch();
    void BumpGlobals() { globalEpoch = NextVarEpoch(); }
    /// The epoch a cache of the global `n` uses.
    unsigned long long GlobalEpochFor(const std::string& n) const { return localNames.count(n) ? varEpoch : globalEpoch; }
    /// A by-name cache is still good (epoch numbers are never reused, so the two can't be confused).
    bool CacheGood(const NameCache& c) const { return c.epoch == varEpoch || c.epoch == globalEpoch; }
    /// Names that can be locals (Program::localNames of every loaded source, plus any defined in a call's scope at
    /// run time). Lookup only walks the call stack for these; any other name is a global or a static.
    std::unordered_set<std::string> localNames;

    /// Call a native, a script function, `var.Method(...)`, or a variable holding a lambda, by name.
    V Call(const std::string& name, std::vector<V>& args, const std::vector<std::string>* names = nullptr, int line = 0);
    /// Call the script's own function `name` when it defines one, even when a builtin or native has the same name
    /// (the host calling an event handler such as `shake`); else as Call.
    V CallFunction(const std::string& name, std::vector<V>& args, const std::vector<std::string>* names = nullptr);
    /// Call a function value: a lambda, {"__fn": name}, or a function's name as text.
    V CallValue(const V& fn, std::vector<V>& args, const std::vector<std::string>* names = nullptr);
    V CallLambda(const V& f, std::vector<V>& args, const std::vector<std::string>* names = nullptr);
    V CallLambdaBody(const V& f, std::vector<V>& args, const std::vector<std::string>* names);   // CallLambda without the destructors after it
    static bool IsLambda(const V& v);

    /// Dotted names: a property of a variable (`xs.Count`, `m.key`), or the host's. `ok` is false when unknown.
    V GetDotted(const std::string& name, bool& ok);
    bool SetDotted(const std::string& name, const V& v);

    /// Count one loop iteration against Limits::maxLoopIterations (`what` names the loop in the error).
    void CountIteration(long long& n, const char* what) const;

    /// Run top-level code (compiled into `code` the first time).
    Flow RunBody(const StmtList& body, ChunkPtr& code) {
        struct Top { int& n; explicit Top(int& r) : n(r) { ++n; } ~Top() { --n; } } top(topRuns);
        return RunChunk(CodeFor(body, code));
    }
    /// Run compiled code. A function's or lambda's code gets its frame's slots and their states. A generator's body
    /// runs with its GenRun: it starts or goes on where it stopped, and ends with Flow::Yield at a `yield value`.
    Flow RunChunk(const Chunk& c, V* slots = nullptr, unsigned char* slotState = nullptr, GenRun<V>* gen = nullptr);
    /// The machine itself; Counted: every instruction is charged to the thread's instruction budget (RunBudgets).
    template <bool Counted> Flow RunChunkLoop(const Chunk& c, V* slots, unsigned char* slotState, GenRun<V>* gen);

    // ---- Closures: the box each lambda keeps (MakeLambda), by the lambda value's map ----
    struct ClosureRef { std::weak_ptr<const void> fn; V env; };
    std::unordered_map<const void*, ClosureRef> closures;
    std::size_t closureSweepAt = 64;
    /// The box the lambda f keeps, or 0 when it keeps none.
    V ClosureOf(const V& f) const;

    // ---- Generators: a call of a function with a `yield value` returns {"__gen": id} ----
    struct GenEntry { std::weak_ptr<const void> owner; std::unique_ptr<Generator<V>> gen; };
    std::unordered_map<long long, GenEntry> generators;
    long long nextGenerator = 1;
    std::size_t genSweepAt = 64;
    /// Make a generator for a body whose frame is ready (its arguments bound).
    V MakeGenerator(ChunkPtr code, V* slots, unsigned char* state, std::size_t n, const V& env,
                    const std::vector<std::string>* boxed);
    /// The generator a value is, or nullptr.
    Generator<V>* GeneratorOf(const V& v);
    /// Run the generator to its next `yield`: true with `out` set, false once it has finished.
    bool Resume(Generator<V>& g, V& out);
    /// g.next(), g.done(), g.to_list() on a generator; iterator objects in foreach. True when answered.
    bool GeneratorMethod(const V& v, const std::string& name, std::vector<V>& args, V& out);
    /// The generator state for a body whose frame is ready (MakeGenerator and async calls share it).
    std::unique_ptr<Generator<V>> NewGenerator(ChunkPtr code, V* slots, unsigned char* state, std::size_t n,
                                               const V& env, const std::vector<std::string>* boxed);

    // ---- Tasks (design note 73): a call of an `async function` returns {"__task": id} ----
    // Our own cooperative scheduler, one per runtime: a queue of tasks ready to run, each run (Resume) until it ends
    // or stops at an `await` of a task that has not ended; it is queued again when that task ends. delay(ms) is a task
    // with a deadline. Everything runs on the thread that runs the script, in a fixed order (first queued, first run).
    struct TaskEntry {
        std::weak_ptr<const void> owner;     ///< the task value's map (the entry may go once it is gone and seen)
        std::unique_ptr<Generator<V>> gen;   ///< the async body; null for a delay
        bool done = false, failed = false, seen = false;
        V result;
        std::exception_ptr error;            ///< failed: what it stopped with, thrown again by await and wait()
        std::vector<long long> waiters;      ///< tasks stopped at an `await` of this one
        long long deadline = 0;              ///< a delay: when it ends (steady clock, milliseconds)
    };
    std::unordered_map<long long, std::unique_ptr<TaskEntry>> tasks;
    std::deque<long long> readyTasks;
    std::vector<long long> timerTasks;
    long long nextTask = 1;
    long long runningTask = 0;               ///< the task whose body is running (0: none)
    std::size_t taskSweepAt = 64;
    V StartTask(std::unique_ptr<Generator<V>> g, long long deadline = 0);
    TaskEntry* TaskOf(const V& v);
    /// The GenRun of the running task's body: an `await` there stops the body instead of running the scheduler.
    GenRun<V>* RunningTaskRun();
    void StepTask(long long id);
    void FinishTask(TaskEntry& t);
    bool FireTimers(bool wait);
    /// `await t` outside an async body (the top level) and t.wait(): run tasks until t has ended.
    void RunTasksUntil(const V& task, int line);
    /// Run the ready tasks until none is ready; with waitTimers also wait for every delay. A task that failed with
    /// nobody awaiting it has its error thrown here (an error is never lost).
    void RunTasks(bool waitTimers);
    V Delay(std::vector<V>& args, int line);
    /// A host that runs the script in frames (the engine) counts delay(ms) on its own game clock: UseGameClock once,
    /// then AdvanceTaskClock(dt) every frame. The clock then stops while the game is paused, and a top-level `await` or
    /// wait() that would have to sleep is refused instead of stopping the frame. -1: the steady clock (the CLI).
    double gameClockMs = -1;
    void UseGameClock() { if (gameClockMs < 0) gameClockMs = 1; }
    void AdvanceTaskClock(double seconds) { if (gameClockMs >= 0 && seconds > 0) gameClockMs += seconds * 1000.0; }
    long long TaskNowMs() const;
    /// Drop every task (a script reloaded or gone): nothing more of them runs and their errors are not reported.
    void StopTasks() { tasks.clear(); readyTasks.clear(); timerTasks.clear(); runningTask = 0; }
    /// t.done(), t.wait() on a task. True when answered.
    bool TaskMethod(const V& v, const std::string& name, std::vector<V>& args, V& out);

    // ---- Events: emit, and removal while an emit runs (design note 73) ----
    /// `emit ev(args)` and `ev(args)`: the handlers in the order they were added. One removed during the emit is not
    /// called if it has not run yet; one added during it is not called by it.
    void EmitEvent(const V& ev, std::vector<V>& args, int line);
    /// An event's Count(), Clear(), Subscribe(f), Cancel(id), Unsubscribe(f) (design note 232); false for another name.
    bool EventMethod(const V& ev, const std::string& name, std::vector<V>& args, V& out);
    int fireDepth = 0;   ///< FireSubs runs going on: RemoveSub marks instead of erasing until the outermost ends

    // ---- Modules (import "file.okay") ----
    std::shared_ptr<ModuleSystem<V>> modules;
    int moduleId = 0;          ///< 0: the main program; else its index in modules->byId
    std::string currentFile;   ///< the file this runtime's program came from (imports are found from it)
    /// Load (once) and return the module `path`'s exports: a map of its globals and functions. `library`: an
    /// `import okay.<name>` of the standard library, answered from `library` below.
    V Import(const std::string& path, int line, bool library = false);
    /// The standard library modules a script may import as `import okay.<name>` (U-16): for each name, its exports (a
    /// map of constants and function values {"__fn": "okay.<name>.<Function>"}, the functions being natives). The host
    /// fills it (Stdlib.cpp, InstallLibraryModules); imported modules share it. A value that is a map with "__lib":
    /// "<type>" is a library object: `x.M(args)` calls the native "<type>.M" with x first (LibraryMethod).
    std::shared_ptr<std::map<std::string, V>> library;
    bool LibraryMethod(const V& obj, const std::string& method, std::vector<V>& args, V& out);
    /// Add a parsed program's functions, classes and local names (Interpreter::Run and modules).
    void AddProgram(const Program& prog, const std::string& source);
    /// A function value {"__fn", "__mod"} or lambda of another module: run it in that module's runtime.
    BasicRuntime* ModuleOf(const V& fn);
    /// The value of one expression outside any body (a default argument, a field's starting value): its code, compiled
    /// from `e` the first time when it is not there yet (a loaded program has the code and no syntax tree).
    V EvalCode(const Expr* e, ChunkPtr& code);
    V IndexRead(const V& a, const V& index);
    void IndexWrite(const V& a, const V& val, const V& index);
    V CallMethodOn(const V& v, const std::string& name, int line, std::vector<V>& vals);
    // What the nodes do once their operands are worked out (detail/Eval.ipp); the instructions call these.
    void LoadName(const std::string& n, NameCache* cache, V& out);
    void LoadNameAt(const std::string& n, NameCache* cache, V& out, int col, bool emitTarget);
    /// The error for reading a name nothing declared (Limits::unknownNamesAreErrors).
    std::string UnknownNameMessage(const std::string& n) const;
    V ReadQualified(const std::string& n);
    void WriteQualified(const std::string& n, const V& v);
    V ReadMember(const V& v, const std::string& name, int line);
    void WriteMember(const V& target, const std::string& name, int line, const V& v);
    static V CastValue(const std::string& type, const V& v);
    V MakeLambda(const std::shared_ptr<const LambdaProto>& proto, bool owning = false);
    V OwnedEnv(const V& env);   ///< `own (..) => ..`: copies of the boxes it sees (design note 232)
    V IndexCompound(const V& a, const V& rhs, const V& index, Tok op);
    V Subscribe(const std::string& event, bool remove, const V& fn);
    bool SubscribeByName(const std::string& event, const std::string& fnName, bool remove, V& out);
    V CompoundCurrent(const std::string& name);
    // ---- Debugging (BasicDebugHook) ----
    BasicDebugHook<V>* debug = nullptr;
    int topRuns = 0;           ///< top-level code running now (RunBody), so the stack ends in "(top level)"
    int openTries = 0;         ///< try handlers open in every running chunk: 0 means an error will leave the program
    std::exception_ptr debugReported;   ///< the error AtError was last called for (not again while it unwinds)
    /// How many calls deep the running statement is (1: the outermost function, or top-level code).
    int DebugDepth() const {
        const int calls = (int)scopes.size() - 1 + (topRuns > 0 ? 1 : 0);
        return calls > 1 ? calls : 1;
    }
    std::vector<DebugFrame> DebugStack() const;
    /// The variables of frame `frame` (0 = innermost) that are declared so far: parameters, locals, the variables its
    /// lambdas share; sorted by name. For top-level code: none (its variables are the globals).
    std::vector<std::pair<std::string, V>> DebugLocals(int frame) const;
    /// The program's globals, sorted by name (functions and the host's names are not variables).
    std::vector<std::pair<std::string, V>> DebugGlobals() const;
    /// Work out `expression` as code in frame `frame` would (its locals, then outwards, then the globals). False with
    /// `error` set when it does not parse or fails. Calls in it run normally (the hook is off while it runs).
    bool DebugEvaluate(const std::string& expression, int frame, V& out, std::string& error);
    /// The line of the statement running now, and the value a `return` is carrying.
    int curLine = 0;
    int curCol = 0;   ///< the column the running statement starts at (0 = not known)
    V retVal;
    /// Give `e` the line of the statement that was running when it was raised, when it has none (and lines are on),
    /// and that statement's column when the error is on its line and has none.
    void Stamp(ScriptError& e) const {
        if (e.line == 0) e.line = Ln(curLine);
        if (e.column == 0 && e.line != 0 && e.line == curLine) e.column = curCol;
        if (e.file.empty()) e.file = currentFile;
    }

    /// Call the script function fn with argc arguments (the bytecode Call's fast path: no argument list made).
    V Invoke(const FunctionDecl& fn, const V* args, std::size_t argc, const std::vector<std::string>* names);
    V InvokeCall(const FunctionDecl& fn, const V* args, std::size_t argc, const std::vector<std::string>* names);   // Invoke without the destructors after it
    /// Changes whenever the script functions are (re)defined: cached call targets are then stale (Chunk::calls).
    unsigned long long callEpoch = NextVarEpoch();
    void BumpCalls() { callEpoch = NextVarEpoch(); BumpGlobals(); }

private:
    V Invoke(const FunctionDecl& fn, std::vector<V>& args, const std::vector<std::string>* names);
};

} // namespace okayscript
