// The script checker's class, shared by Checker.cpp and the Checker<Topic>.cpp files that hold its methods
// (docs/engine/modularization_plan.md, section 3.1). Private to engine/src/Script: not part of the script API.
#pragma once
#include "ScriptInternal.hpp"
#include <deque>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace okay::script::checker_detail {

int EditDistance(const std::string& a, const std::string& b);
std::string Suggest(const std::string& name, const std::vector<std::string>& options);

struct LocalVar {
    std::string name; Type type; int slot; SrcLoc loc; bool used = false; bool readOnly = false;
    bool captured = false;   ///< a lambda's copy of a variable from the code around it: slot = capture index
};

class Checker {
public:
    explicit Checker(Program& p) : prog_(p), api_(p.api ? *p.api : EngineApi::Get()), cs_(p.CSharp()) {}

    void Run();

private:
    Program& prog_;
    const EngineApi& api_;
    const bool cs_;   ///< checking C# (Dialect::CSharp)
    /// An engine binding's type in this program's terms (string[] gets the program's array type).
    Type FromApi(const Type& t);
    ClassDecl* cls_ = nullptr;
    MethodDecl* method_ = nullptr;
    std::vector<std::vector<LocalVar>> scopes_;
    int nextSlot_ = 0, maxSlot_ = 0, loopDepth_ = 0, switchDepth_ = 0;
    bool inFieldInit_ = false;
    bool inEnumValue_ = false;   ///< checking an enum member's value (fields aren't declared yet)
    std::vector<int> enumReady_;   ///< per enum: how many members have their value worked out

    // ---- Lambdas ----
    // A lambda is checked like a small method inside the code around it: its own
    // scopes and slots, plus captures for the variables it uses from outside.
    struct Outer {
        std::vector<std::vector<LocalVar>> scopes;
        std::deque<LocalVar> captures;
        LambdaDecl* lambda;
        int nextSlot, maxSlot, loopDepth, switchDepth;
        Type ret;
        bool inferRet;
        int retState;
    };
    std::vector<Outer> outer_;            ///< the code around the lambda being checked, innermost last
    LambdaDecl* lambda_ = nullptr;        ///< the lambda being checked
    std::deque<LocalVar> captures_;       ///< its captured variables (stable addresses)
    Type lambdaRet_;
    bool inferRet_ = false;               ///< its result type comes from its returns (Select, OrderBy)
    int retState_ = 0;                    ///< while inferring: 0 no return yet, 1 `return;`, 2 a value
    std::vector<Expr*> pending_;          ///< lambdas not yet given a Func / Action type

    bool HasErrors() const;
    int ClassIndex(const std::string& n) const;
    bool InComponent() const;
    int ClassId() const;
    // gameObject, transform, enabled and GetComponent belong to the object a Behaviour is on.
    bool RejectOutsideComponent(const std::string& name, SrcLoc loc);
    static std::string Values(std::size_t n);

    void DeclareMembers(ClassDecl& c);
    // The method's parameters take the call's (checked) arguments.
    bool ArgsFit(Expr& e, const MethodDecl& m);
    void Error(SrcLoc l, const std::string& m);
    void Warning(SrcLoc l, const std::string& m);
    std::string TypeName(const Type& t) const;

    int EnumIndex(const std::string& n) const;

    // Every enum's members get their values, in order: an explicit value must be a
    // fixed whole number; otherwise it is one more than the member before.
    void CheckEnums();

    // The value of a constant expression (literals, const fields, enum values and
    // operators on them), or nothing if it is worked out while playing.
    std::optional<Value> Fold(const Expr& e);
    // How a case value reads in a message.
    std::string ConstText(const Value& v, const Type& t) const;

    static bool IsSelfMemberName(const std::string& n);
    static bool HasAttr(const FieldDecl& f, const char* n);

    Type ResolveType(const TypeRef& t, bool allowVar);

    // List<T>, Dictionary<K, V> and KeyValuePair<K, V> (what foreach over a dictionary gives).
    Type ResolveGeneric(const TypeRef& t);
    static bool IsKeyType(const Type& t);
    const Program::Generic& Gen(const Type& t) const;

    void CheckLifecycleSignature(MethodDecl& m, int);

    // ---- Conversions ----
    bool Convertible(const Type& from, const Type& to) const;
    std::string ConvertError(const Type& from, const Type& to, const std::string& what);
    // Check `e` can be used as `to`; mark int->float promotion.
    void Expect(Expr& e, const Type& to, const std::string& what);
    // Check a starting value, which may be a { ... } list when `to` is an array.
    void CheckInit(Expr& init, const Type& to, const std::string& what);
    void CheckItems(Expr& e, const Type& arr);

    // ---- Fields ----
    void CheckField(FieldDecl& f);
    static bool IsConstant(const Expr& e);

    // ---- Methods ----
    void CheckMethod(MethodDecl& m);
    // Lambdas that ended up somewhere without a Func or Action type.
    void FlushLambdas();

    void PushScope();
    void PopScope();
    static LocalVar* FindIn(std::vector<std::vector<LocalVar>>& scopes, std::deque<LocalVar>& captures, const std::string& n);
    // A variable by name. Inside a lambda, one from the code around it becomes a
    // capture of this lambda (and of every lambda in between).
    LocalVar* FindLocal(const std::string& n);
    LocalVar* FindAt(std::size_t level, const std::string& n);
    static LocalVar* AddCapture(LambdaDecl* l, std::deque<LocalVar>& captures, LocalVar& from);
    // Is `n` a variable here or in the code around this lambda? (Without capturing it.)
    bool NameTaken(const std::string& n);
    // The lambdas being checked use the object (its fields, methods or `this`).
    void UsesSelf();
    int Declare(const std::string& n, Type t, SrcLoc loc);
    int FieldIndex(const std::string& n) const;
    int MethodIdx(const std::string& n) const;

    // Statements; return whether execution can reach the end.
    bool CheckBlockBody(Stmt& b);
    bool CheckStmts(std::vector<StmtPtr>& body);
    bool CheckStmt(Stmt& s);

    bool CheckLambdaReturn(Stmt& s);

    // C#'s rules: the value is an int, string or enum; every case is a
    // fixed value of that type, none twice; one default at most; and no section
    // runs into the next (each ends in break, return or continue).
    bool CheckSwitch(Stmt& s);
    static bool IsTrueLiteral(const Expr& e);
    static bool ContainsBreak(const Stmt& s);
    void CheckCondition(Expr& e, const char* what);

    // ---- Expressions ----
    std::vector<std::string> VisibleNames();

    void CheckExpr(Expr& e);

    void Unpend(Expr& e);

    // A lambda used as `to` (a Func or Action).
    void CheckLambda(Expr& e, const Type& to, const std::string& what);
    // A lambda whose result type is worked out from its body (Select, OrderBy, Sum):
    // its Func type, or an error type. `who` names the method taking it.
    Type InferLambda(Expr& e, const std::vector<Type>& params, const std::string& who);
    static bool IsStatementLike(const Expr& v);
    // Check a lambda's body with these parameter types; returns its result type
    // (worked out from the body when `infer`).
    Type LambdaBody(Expr& e, const std::vector<Type>& params, Type ret, bool infer);

    // new[] { ... }: every item has the same type (ints mixed with floats make floats).
    void CheckImplicitArray(Expr& e);

    void CheckIndex(Expr& e);

    void CheckNewArray(Expr& e);

    // A static method runs without an object, so it can't use the object's own members.
    bool RejectInStatic(const std::string& name, SrcLoc loc);
    // `T` in T.member, when T is the script's class (and nothing local hides it).
    bool IsOwnClass(const Expr& e);

    // e.name as one of the current class's own members (a field, or the object's
    // gameObject / transform / enabled); false if it's neither.
    bool BindOwnMember(Expr& e);

    void CheckName(Expr& e);

    // Resolve `obj` as a member receiver: a static type, `this`, or a value.
    // Returns: 0 = value, 1 = static type (id in typeId), 2 = this, 3 = enum (id in typeId),
    // 4 = the script's own class (T.staticMember), -1 = error.
    int Receiver(Expr& obj, int& typeId);

    template <typename L>
    std::vector<std::string> Names(const std::vector<L>& v) { std::vector<std::string> n; for (auto& x : v) n.push_back(x.name); return n; }

    void CheckMember(Expr& e);

    // Pick the overload whose parameters fit the (already checked) arguments.
    const ApiMethod* PickOverload(const std::vector<ApiMethod>& ms, const std::string& owner, Expr& e);
    void BindArgs(Expr& e, const ApiMethod& m);
    bool ApiArgFits(const Type& from, const Type& to) const;

    // f(x) / f.Invoke(x): call the function `e.object` holds.
    void CheckInvoke(Expr& e);
    // Turn `name(...)` (or `obj.name(...)`) into calling the function stored in that variable or field.
    void AsInvoke(Expr& e, ExprPtr receiver);

    void CheckCall(Expr& e);

    void CheckGetComponent(Expr& e);

    // xs.Count, d.Keys / d.Values, kv.Key / kv.Value.
    void CheckCollectionMember(Expr& e, const Type& ot);

    // The LINQ-style methods of lists and arrays, and the List<T> methods that take
    // a lambda. False when `e` isn't one of them (the plain List methods come next).
    bool CheckLinq(Expr& e, const Type& ot, const Type& elem);

    // The methods of List<T> and Dictionary<K, V>, with the old runtime's names.
    void CheckCollectionCall(Expr& e, const Type& ot);

    // new List<int>() / new List<int> { 1, 2 } / new Dictionary<string, int>()
    void CheckNewCollection(Expr& e);

    void CheckNew(Expr& e);

    // new Node(...): the constructor whose parameters fit, or none (all fields at their starting values).
    void CheckNewObject(Expr& e, int ci);

    void CheckUnary(Expr& e);

    bool CanBeNull(const Type& t) const;
    static std::string Article(const std::string& n);
    // ?. only on something that might be null: an object or an array.
    bool BadNullCond(Expr& e, int receiverKind);

    void CheckBinary(Expr& e);

    // Can `e` be assigned to? Explains why not.
    bool Assignable(Expr& e);

    void CheckAssign(Expr& e);

    void CheckIncDec(Expr& e);

    void CheckCast(Expr& e);

    void CheckConditional(Expr& e);

    // ---- C# (CheckerCSharp.cpp) ----
    /// The C# names of built-in types (double, IEnumerator, Collider, WaitForSeconds...): true and `out` set when
    /// `name` is one (an error type when it is a C# type that isn't supported yet, after an error).
    bool CSharpType(const TypeRef& t, Type& out);
    /// OnUpdate(float dt), OnOverlapBegin(GameObject other) and the other hooks: marks `m` (a hook or not).
    bool CSharpHookSignature(MethodDecl& m);
    /// Marks every statement holding a yield (Stmt::yields); true when `s` holds one.
    static bool MarkYields(Stmt& s);
    /// C# calls the checker handles itself (sizeof): true when `e` was one of them.
    bool CheckCSharpCall(Expr& e);
    /// new of a C# type that isn't supported: true when `e` was one (after its error).
    bool CheckCSharpNew(Expr& e);
    /// `e` (a name or member already resolved to class `k`) is property `name` of `k`: bind it to the getter.
    bool BindProperty(Expr& e, ClassDecl& k, bool viaObject);
    /// `prop = value` / `prop += value` on a property with code: a call of its setter.
    void AssignProperty(Expr& e);
    /// The yield statement (C# iterators are refused: waiting is Okay.Timer).
    bool CheckYield(Stmt& s);

    // ---- C# classes: inheritance, interfaces, structs, static classes, generics (CheckerCSharpClasses.cpp) ----
    /// Bases, interfaces, type parameters, field layout and statics of every class, before members are declared.
    void ResolveClasses();
    /// After every member is declared: overrides, abstract members, interfaces implemented, the vtables.
    void CheckOverrides();
    /// The field `name` of class `cls` or a base class (global index in the object, owner class), or nullptr.
    FieldDecl* FindField(int cls, const std::string& name, int* globalIndex = nullptr, int* owner = nullptr);
    /// The field at `globalIndex` of an object of class `cls`.
    FieldDecl& FieldAt(int cls, int globalIndex);
    /// The method `name` of class `cls` or a base class (not a constructor), or -1; `owner` gets its class.
    int FindMethod(int cls, const std::string& name, int& owner);
    /// The property `name` of class `cls` or a base class, or -1; `owner` gets its class.
    int FindProp(int cls, const std::string& name, int& owner);
    /// Can code in the current class use a member of class `owner` with this access?
    bool CanAccess(int owner, bool isPublic, bool isProtected) const;
    std::string AccessError(const std::string& name, int owner, bool isProtected) const;
    /// The class's own type (with its own type parameters as arguments when it is generic).
    Type SelfType(int cls);
    /// The type arguments class `owner` (an ancestor of the receiver's class) sees for receiver type `recv`.
    std::vector<Type> ArgsAt(const Type& recv, int owner);
    /// `t` with class `owner`'s type parameters replaced by `classArgs` and the method's by `methodArgs`.
    Type Subst(const Type& t, int owner, const std::vector<Type>& classArgs, const std::vector<int>& methodParams = {},
               const std::vector<Type>& methodArgs = {});
    /// A member's declared type seen through receiver type `recv` (generic classes: Box<int>.value is an int).
    Type MemberType(const Type& recv, int owner, const Type& declared);
    /// Class `ci` given type arguments `args` (checks how many).
    Type GenericClassType(const TypeRef& t, int ci);
    /// A type parameter visible here by that name, or -1.
    int TypeParamNamed(const std::string& n) const;
    /// What a value of type `t` offers members as (a constrained type parameter as its constraint).
    Type MemberView(const Type& t) const;
    std::vector<int> tparamScope_;          ///< type parameters visible now (class, then method)
    /// A call of a script method `m` (of class `owner`, receiver type `recv`): generic arguments worked out, named and
    /// default values put in place, params gathered, out / ref checked. False after an error.
    bool BindMethodArgs(Expr& e, MethodDecl& m, int owner, const Type& recv);
    /// Can `from` be used where `to` is wanted, counting classes and interfaces?
    bool ClassConvertible(const Type& from, const Type& to) const;
    /// The script's static fields: assigned a slot each.
    void AssignStaticSlots();

    // ---- C# statements and expressions (CheckerCSharpLang.cpp) ----
    bool CheckTry(Stmt& s);
    bool CheckThrow(Stmt& s);
    void CheckTypeTest(Expr& e);
    /// typeof(T), default(T), default, nameof(x): true when `e` was one of them.
    bool CheckCSharpSpecialCall(Expr& e);
    /// e.name used as a value names a method: make it a method group (a delegate where one is expected). False if not one.
    bool MethodGroup(Expr& e, int cls, ExprPtr receiver);
    /// A method group used as `to` (a Func / Action / delegate): checks the method fits.
    void BindMethodGroup(Expr& e, const Type& to, const std::string& what);
    /// x.ToString(), x.GetType(), x.Equals(y) and the members of strings, chars and numbers: true when `e` was one.
    bool CheckValueCall(Expr& e, const Type& ot);
    bool CheckValueMember(Expr& e, const Type& ot);
    /// int.Parse, string.Join, char.IsDigit...: the static members of the built-in value types. Returns the value api type or -1.
    int ValueTypeNamed(const std::string& n) const;
    int ValueApiOf(const Type& t) const;
    /// The exception class names: true for Exception and the classes derived from it.
    bool IsExceptionClass(int cls) const;
    int catchDepth_ = 0;   ///< inside a catch block (throw; works there)
    int finallyDepth_ = 0; ///< inside a finally block (no return / break out of it)
    int exceptionCls_ = -1;
    bool addingHandler_ = false;   ///< checking the target of += / -= (an event of another class takes those)
};

} // namespace okay::script::checker_detail
