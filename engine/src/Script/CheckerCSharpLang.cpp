// C# statements and expressions of the script checker (Dialect::CSharp; methods of class Checker, see
// CheckerInternal.hpp): try / catch / finally and throw, `is` / `as` and casts between classes, typeof, default,
// nameof, methods used as delegates (method groups), and the members of strings, chars and numbers.
//
// Written from the C# language specification (ECMA-334: 13.10 the throw statement, 13.11 the try statement, 21
// exceptions, 12.12.12 the is operator, 12.12.13 the as operator, 12.8.18 typeof, 12.8.21 default, 12.8.23 nameof,
// 20.6 delegate creation from a method group) in our own words and structure. No code from any C# compiler or runtime.
#include "CheckerInternal.hpp"
#include <algorithm>
#include <cctype>

namespace okay::script::checker_detail {

bool Checker::IsExceptionClass(int cls) const { return exceptionCls_ >= 0 && cls >= 0 && prog_.IsA(cls, exceptionCls_); }

// ---- try / catch / finally, throw ----
bool Checker::CheckTry(Stmt& s) {
    bool yields = s.then->yields || (s.otherwise && s.otherwise->yields);
    for (CatchClause& c : s.catches) if (c.body->yields) yields = true;
    if (yields) Error(s.loc, "C# feature 'yield inside try' isn't supported yet: move the yield out of the try, catch and finally");
    PushScope();
    bool completes = CheckStmt(*s.then);
    PopScope();
    std::vector<int> seen;
    for (CatchClause& c : s.catches) {
        PushScope();
        c.cls = -1;
        if (!c.type.name.empty()) {
            const Type t = ResolveType(c.type, false);
            if (t.kind == TK::Class && IsExceptionClass(t.id)) c.cls = t.id;
            else if (t.kind != TK::Error) Error(c.type.loc, "catch takes an exception type (Exception or a class derived from it), not " + TypeName(t));
            for (int prev : seen)
                if (prev == -1 || (c.cls >= 0 && prog_.IsA(c.cls, prev))) {
                    Error(c.loc, "This catch can never run: an earlier catch already catches " + (prev >= 0 ? prog_.classes[(std::size_t)prev].name : std::string("every exception")));
                    break;
                }
            if (!c.name.empty()) {
                c.slot = Declare(c.name, t.kind == TK::Class ? t : Type{TK::Class, exceptionCls_, -1}, c.nameLoc);
                scopes_.back().back().used = true;
            }
        } else {
            for (int prev : seen) if (prev == -1) Error(c.loc, "This catch can never run: an earlier catch already catches every exception");
        }
        seen.push_back(c.type.name.empty() || c.cls == exceptionCls_ ? -1 : c.cls);
        ++catchDepth_;
        if (CheckStmt(*c.body)) completes = true;
        --catchDepth_;
        PopScope();
    }
    if (s.otherwise) {
        ++finallyDepth_;
        const int savedLoop = loopDepth_, savedSwitch = switchDepth_;
        loopDepth_ = switchDepth_ = 0;   // break / continue can't leave a finally
        PushScope();
        const bool fin = CheckStmt(*s.otherwise);
        PopScope();
        loopDepth_ = savedLoop; switchDepth_ = savedSwitch;
        --finallyDepth_;
        if (!fin) completes = false;
    }
    return completes;
}

bool Checker::CheckThrow(Stmt& s) {
    if (!s.expr) {
        if (catchDepth_ == 0) Error(s.loc, "throw; on its own throws the caught exception again, so it only works inside a catch");
        return false;
    }
    CheckExpr(*s.expr);
    const Type t = s.expr->type;
    if (t.kind == TK::Error) return false;
    if (t.kind == TK::Null) { Error(s.expr->loc, "throw needs an exception, not null"); return false; }
    if (t.kind != TK::Class || !IsExceptionClass(t.id))
        Error(s.expr->loc, "throw needs an exception (new Exception(\"...\") or a class derived from Exception), not " + TypeName(t));
    return false;
}

// ---- x is T, x is T name, x is null, x as T ----
void Checker::CheckTypeTest(Expr& e) {
    CheckExpr(*e.lhs);
    const Type from = e.lhs->type;
    const bool isAs = e.sval == "as";
    if (from.kind == TK::Error) return;
    if (e.typeArg.name == "null") {
        if (isAs) { Error(e.loc, "as needs a type, not null"); return; }
        if (!CanBeNull(from)) { Error(e.loc, Article(TypeName(from)) + " is never null"); return; }
        e.bind = Bind::IsType; e.member = -100; e.slot = -1;
        e.type = Type::Of(TK::Bool);
        return;
    }
    const Type to = ResolveType(e.typeArg, false);
    if (to.kind == TK::Error) return;
    if (to.kind != TK::Class) {
        Error(e.typeArg.loc, std::string(isAs ? "as" : "is") + " works with the script's classes and interfaces here, not " + TypeName(to));
        return;
    }
    const Type view = MemberView(from);
    if (view.kind != TK::Class) { Error(e.lhs->loc, std::string(isAs ? "as" : "is") + " needs an object of one of the script's classes, not " + TypeName(from)); return; }
    const bool related = prog_.IsA(view.id, to.id) || prog_.IsA(to.id, view.id) || prog_.classes[(std::size_t)to.id].isInterface ||
                         prog_.classes[(std::size_t)view.id].isInterface;
    if (!related) {
        Error(e.loc, Article(TypeName(from)) + " can never be " + Article(TypeName(to)) + ": they aren't related");
        return;
    }
    if (isAs) {
        if (prog_.classes[(std::size_t)to.id].isStruct) { Error(e.loc, "as can't make a struct (it would have to give null): use is " + TypeName(to) + " x"); return; }
        e.bind = Bind::AsType; e.member = to.id; e.type = to;
        return;
    }
    e.bind = Bind::IsType; e.member = to.id; e.slot = -1;
    if (!e.name.empty()) {
        if (e.notPattern) { Error(e.loc, "is not ... can't name a variable (it would only exist when the test fails)"); return; }
        e.slot = Declare(e.name, to, e.loc);
    } else if (prog_.IsA(view.id, to.id) && !e.notPattern) {
        Warning(e.loc, "This is always true when it isn't null: " + TypeName(from) + " already is " + Article(TypeName(to)) + " (use != null)");
    }
    e.type = Type::Of(TK::Bool);
}

// ---- typeof, default, nameof ----
bool Checker::CheckCSharpSpecialCall(Expr& e) {
    if (e.object) return false;
    const std::string& n = e.name;
    if (n == "typeof" && !e.typeArg.name.empty() && e.args.empty()) {
        const Type t = ResolveType(e.typeArg, false);
        if (t.kind == TK::Error) return true;
        e.bind = Bind::TypeOfExpr;   // the same names x.GetType() gives
        e.sval = t.kind == TK::Int ? "Int32" : t.kind == TK::Float ? "Single" : t.kind == TK::String ? "String"
               : t.kind == TK::Bool ? "Boolean" : t.kind == TK::Char ? "Char" : t.kind == TK::Class ? prog_.classes[(std::size_t)t.id].name : TypeName(t);
        e.type = Type::Of(TK::TypeInfo);
        return true;
    }
    if (n == "default" && e.args.empty() && MethodIdx("default") < 0) {
        e.bind = Bind::DefaultOf;
        if (e.typeArg.name.empty()) { e.type = Type::Of(TK::Null); return true; }   // its type comes from where it goes (Expect)
        e.type = ResolveType(e.typeArg, false);
        return true;
    }
    if (n == "nameof" && MethodIdx("nameof") < 0) {
        if (e.args.size() != 1 || (e.args[0]->kind != EK::Name && e.args[0]->kind != EK::Member && e.args[0]->kind != EK::Call)) {
            Error(e.loc, "nameof takes one name: nameof(speed), nameof(Player.Jump)");
            return true;
        }
        e.bind = Bind::ConstValue;
        e.sval = e.args[0]->name;
        e.args.clear();
        e.type = Type::Of(TK::String);
        return true;
    }
    return false;
}

// ---- methods used as values ----
bool Checker::MethodGroup(Expr& e, int cls, ExprPtr receiver) {
    int owner = -1;
    const int mi = FindMethod(cls, e.name, owner);
    if (mi < 0) { if (receiver) e.object = std::move(receiver); return false; }
    MethodDecl& m = prog_.classes[(std::size_t)owner].methods[(std::size_t)mi];
    if (m.name.rfind("get_", 0) == 0 || m.name.rfind("set_", 0) == 0) { if (receiver) e.object = std::move(receiver); return false; }
    if (!CanAccess(owner, m.isPublic, m.isProtected)) { Error(e.loc, AccessError(e.name, owner, m.isProtected)); e.type = Type{}; return true; }
    if (!receiver && !m.isStatic) {
        if (inFieldInit_) { Error(e.loc, "A field's starting value can't use the method '" + e.name + "': set it up in Start()"); e.type = Type{}; return true; }
        if (RejectInStatic(e.name, e.loc)) { e.type = Type{}; return true; }
        UsesSelf();
    }
    m.called = true;
    e.object = std::move(receiver);
    e.bind = Bind::MethodRef;
    e.slot = mi;
    e.member = owner;
    e.type = Type::Of(TK::MethodGroup);
    pending_.push_back(&e);
    return true;
}

void Checker::BindMethodGroup(Expr& e, const Type& to, const std::string& what) {
    Unpend(e);
    const MethodDecl& m = prog_.classes[(std::size_t)e.member].methods[(std::size_t)e.slot];
    e.type = Type{};
    if (to.kind == TK::Error) return;
    if (to.kind != TK::Func) {
        Error(e.loc, "'" + e.name + "' is a method: call it with " + e.name + "(), or use it where a delegate (Action / Func) is expected" +
                     (what.empty() || to.kind == TK::Any ? std::string() : " (" + what + " is " + TypeName(to) + ")"));
        return;
    }
    if (!m.typeParams.empty()) { Error(e.loc, "C# feature 'generic methods as delegates' isn't supported yet: wrap it in a lambda"); return; }
    const Program::FuncSig sig = prog_.funcs[(std::size_t)to.id];
    bool fits = sig.params.size() == m.params.size() && (sig.ret == m.retType || (sig.ret.kind == TK::Void));
    for (std::size_t i = 0; fits && i < sig.params.size(); ++i) {
        if (m.params[i].isOut || m.params[i].isRef || m.params[i].isParams) fits = false;
        else if (sig.params[i] != m.params[i].resolved && !ClassConvertible(sig.params[i], m.params[i].resolved)) fits = false;
    }
    if (fits && sig.ret.kind != TK::Void && sig.ret != m.retType && !ClassConvertible(m.retType, sig.ret)) fits = false;
    if (!fits) {
        std::string have = TypeName(m.retType) + " " + m.name + "(";
        for (std::size_t i = 0; i < m.params.size(); ++i) have += (i ? ", " : "") + TypeName(m.params[i].resolved);
        Error(e.loc, have + ") doesn't fit " + TypeName(to));
        return;
    }
    e.type = to;
}

// ---- the built-in value types' members ----
int Checker::ValueTypeNamed(const std::string& n) const {
    if (n == "string" || n == "String") return api_.valueTypes[0];
    if (n == "int" || n == "Int32") return api_.valueTypes[1];
    if (n == "float" || n == "Single" || n == "double" || n == "Double") return api_.valueTypes[2];
    if (n == "bool" || n == "Boolean") return api_.valueTypes[3];
    if (n == "char" || n == "Char") return api_.valueTypes[4];
    if (n == "Math" || n == "MathF") return api_.valueTypes[5];
    return -1;
}

int Checker::ValueApiOf(const Type& t) const {
    switch (t.kind) {
        case TK::String: return api_.valueTypes[0];
        case TK::Int: return api_.valueTypes[1];
        case TK::Float: return api_.valueTypes[2];
        case TK::Bool: return api_.valueTypes[3];
        case TK::Char: return api_.valueTypes[4];
        default: return -1;
    }
}

bool Checker::CheckValueMember(Expr& e, const Type& ot) {
    if (ot.kind == TK::TypeInfo) {
        if (e.name == "Name") { e.bind = Bind::ToText; e.type = Type::Of(TK::String); return true; }
        Error(e.loc, "A type here has only Name");
        return true;
    }
    const int vt = ValueApiOf(ot);
    if (vt < 0) return false;
    const ApiType& t = api_.types[(std::size_t)vt];
    for (std::size_t i = 0; i < t.props.size(); ++i)
        if (t.props[i].name == e.name) { e.bind = Bind::ApiProp; e.slot = vt; e.member = (int)i; e.type = FromApi(t.props[i].type); return true; }
    for (const ApiMethod& m : t.methods)
        if (m.name == e.name) { Error(e.loc, e.name + " is a method: call it with " + e.name + "(...)"); return true; }
    std::vector<std::string> opts = Names(t.props);
    for (const ApiMethod& m : t.methods) opts.push_back(m.name);
    std::string hint = Suggest(e.name, opts);
    if (hint.empty() && ot.kind == TK::String && (e.name == "Count" || e.name == "length" || e.name == "Size")) hint = ". Did you mean 'Length'?";
    Error(e.loc, TypeName(ot) + " has no '" + e.name + "'" + hint);
    return true;
}

bool Checker::CheckValueCall(Expr& e, const Type& ot0) {
    const Type ot = MemberView(ot0);
    if (ot.kind == TK::Error || ot.kind == TK::Void || ot.kind == TK::Null || ot.kind == TK::Lambda || ot.kind == TK::MethodGroup) return false;
    if (e.name == "ToString" && e.args.empty()) {   // any value as text: an enum as its member's name, a class through its ToString
        if (ot.kind == TK::Enum) e.object->enumStr = ot.id;
        if (ot.kind == TK::Char || ot.kind == TK::Class) e.object->asText = true;
        e.bind = Bind::ToText;
        e.type = Type::Of(TK::String);
        return true;
    }
    if (e.name == "GetType" && e.args.empty() && (ot.kind == TK::Class || ot.kind == TK::TypeParam || ValueApiOf(ot) >= 0)) {
        e.bind = Bind::GetTypeOf;
        e.sval = ot.kind == TK::Int ? "Int32" : ot.kind == TK::Float ? "Single" : ot.kind == TK::String ? "String"
               : ot.kind == TK::Bool ? "Boolean" : ot.kind == TK::Char ? "Char" : "";
        e.type = Type::Of(TK::TypeInfo);
        return true;
    }
    if (e.name == "Equals" && e.args.size() == 1 && (ot.kind == TK::Class || ot.kind == TK::TypeParam)) {
        for (auto& a : e.args) if (a->type.kind == TK::Error) CheckExpr(*a);
        // a class's own Equals override runs; otherwise two references are equal when they are the same object
        int owner = -1;
        if (ot.kind == TK::Class && FindMethod(ot.id, "Equals", owner) >= 0) return false;
        auto bin = std::make_unique<Expr>();
        bin->kind = EK::Binary; bin->loc = e.loc; bin->op = T::EqEq;
        bin->lhs = std::move(e.object); bin->rhs = std::move(e.args[0]);
        e.args.clear();
        bin->type = Type::Of(TK::Bool);
        e.kind = EK::Binary; e.op = T::EqEq; e.lhs = std::move(bin->lhs); e.rhs = std::move(bin->rhs);
        e.type = Type::Of(TK::Bool);
        return true;
    }
    const int vt = ValueApiOf(ot);
    if (vt < 0) return false;
    for (auto& a : e.args) if (a->type.kind == TK::Error && a->kind != EK::Lambda) CheckExpr(*a);
    const ApiType& t = api_.types[(std::size_t)vt];
    const ApiMethod* m = PickOverload(t.methods, TypeName(ot) + ".", e);
    if (!m) {
        bool exists = false;
        for (const ApiMethod& x : t.methods) if (x.name == e.name) exists = true;
        if (!exists) {
            bool prop = false;
            for (const ApiProperty& p : t.props) if (p.name == e.name) prop = true;
            if (prop) { Error(e.loc, e.name + " isn't a method: write ." + e.name + " without ( )"); return true; }
            std::vector<std::string> opts = Names(t.methods);
            for (const ApiProperty& p : t.props) opts.push_back(p.name);
            Error(e.loc, TypeName(ot) + " has no method '" + e.name + "'" + Suggest(e.name, opts));
        }
        return true;
    }
    BindArgs(e, *m);
    e.bind = Bind::ApiMethod;
    e.slot = vt;
    e.member = (int)(m - t.methods.data());
    e.type = FromApi(m->ret);
    return true;
}

} // namespace okay::script::checker_detail
