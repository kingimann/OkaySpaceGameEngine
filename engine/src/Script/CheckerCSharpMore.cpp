// The C# parts of the script checker, round 2 (Dialect::CSharp; methods of class Checker, see CheckerInternal.hpp):
// the members of values (string, int, float, bool, Vector2, Quaternion, Color, Exception) through the C# binding
// table, Vector2 / Quaternion / Color operators, out / ref / params / optional parameters, try / catch / finally
// and throw, and the engine calls Instantiate, Destroy(obj, delay), Invoke, InvokeRepeating, CancelInvoke,
// IsInvoking, AddComponent<T>() and nameof.
//
// Written from the C# language specification (ECMA-334: 12.6.2 argument lists, 15.6.2 method parameters (value,
// ref, output and parameter arrays, optional parameters), 13.10 the throw statement, 13.11 the try statement,
// 21 exceptions) in our own words and structure, and from the engine's own binding table. The engine names
// (Instantiate, InvokeRepeating, Quaternion.Euler) are API names; what they do here is the engine's. No code from
// any C# compiler or runtime.
#include "CheckerInternal.hpp"
#include <algorithm>
#include <climits>
#include <set>

namespace okay::script::checker_detail {

int Checker::ValueApi(const Type& t) const {
    if (!cs_) return -1;
    switch (t.kind) {
        case TK::String: return api_.text;
        case TK::Int: return api_.intType;
        case TK::Float: return api_.floatType;
        case TK::Bool: return api_.boolType;
        case TK::Small: return t.id >= 0 && t.id < 3 ? api_.small[t.id] : -1;
        case TK::Exception: return api_.exception;
        default: return -1;
    }
}

std::string Checker::CSharpTypeAlias(const std::string& n) {
    if (n == "String") return "string";
    if (n == "Int32") return "int";
    if (n == "Single" || n == "Double" || n == "double") return "float";   // double is a float here (docs/scripting/csharp.md)
    if (n == "Boolean") return "bool";
    if (n == "Char") return "char";
    return n;
}

bool Checker::CheckCSharpMember(Expr& e, const Type& ot) {
    const int vt = ValueApi(ot);
    if (vt < 0) return false;
    std::vector<std::string> opts;
    if (ot.kind == TK::Small) {   // the parts: v.x, q.w, c.r
        static const char* const parts[3][4] = {{"x", "y", nullptr, nullptr}, {"x", "y", "z", "w"}, {"r", "g", "b", "a"}};
        for (int i = 0; i < 4; ++i) {
            if (!parts[ot.id][i]) continue;
            opts.push_back(parts[ot.id][i]);
            if (e.name == parts[ot.id][i]) { e.bind = Bind::SmallField; e.member = i; e.type = Type::Of(TK::Float); return true; }
        }
    }
    const ApiType& t = api_.types[(std::size_t)vt];
    for (std::size_t i = 0; i < t.props.size(); ++i)
        if (t.props[i].name == e.name) { e.bind = Bind::ApiProp; e.slot = vt; e.member = (int)i; e.type = FromApi(t.props[i].type); return true; }
    for (const ApiMethod& m : t.methods)
        if (m.name == e.name) { Error(e.loc, e.name + " is a method: call it with " + e.name + "(...)"); return true; }
    for (const ApiProperty& p : t.props) opts.push_back(p.name);
    for (const ApiMethod& m : t.methods) opts.push_back(m.name);
    std::string hint = Suggest(e.name, opts);
    if (hint.empty() && ot.kind == TK::String && (e.name == "Count" || e.name == "length" || e.name == "Size")) hint = ". Did you mean 'Length'?";
    Error(e.loc, TypeName(ot) + " has no '" + e.name + "'" + hint);
    return true;
}

bool Checker::CheckCSharpValueCall(Expr& e, const Type& ot) {
    if (e.name == "ToString" && e.args.empty() && ot.kind != TK::Void && ot.kind != TK::Error && ot.kind != TK::Null &&
        ot.kind != TK::Lambda) {   // any value as text (an enum as its member's name)
        if (ot.kind == TK::Enum) e.object->enumStr = ot.id;
        e.bind = Bind::ToText;
        e.type = Type::Of(TK::String);
        return true;
    }
    const int vt = ValueApi(ot);
    if (vt < 0) return false;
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

void Checker::CheckRefArg(Expr& a, const Type& t, bool isOut, bool isRef, const std::string& what) {
    if (isOut && !a.isOut) { Error(a.loc, what + " is an out parameter: write out before the variable (out x, or out var x to make one)"); return; }
    if (isRef && !a.isRef) { Error(a.loc, what + " is a ref parameter: write ref before the variable (ref x)"); return; }
    if (!isOut && a.isOut) { Error(a.loc, what + " isn't an out parameter: delete 'out'"); return; }
    if (!isRef && a.isRef) { Error(a.loc, what + " isn't a ref parameter: delete 'ref'"); return; }
    if (a.outDecl) {   // out var x / out int x: a new variable of the parameter's type
        const bool isVar = a.typeArg.name == "var" && a.typeArg.rank == 0;
        Type dt = isVar ? t : a.type;
        if (!isVar && dt.kind != TK::Error && t.kind != TK::Error && dt != t)
            Error(a.loc, "out " + TypeName(dt) + " " + a.name + " doesn't fit: " + what + " is " + TypeName(t));
        static int discards = 0;
        const std::string name = a.name == "_" ? "_#" + std::to_string(++discards) : a.name;   // out _ throws the value away
        a.slot = Declare(name, dt, a.loc);
        if (a.name == "_") scopes_.back().back().used = true;
        a.bind = Bind::Local;
        a.type = dt;
        return;
    }
    if (a.type.kind == TK::Error || t.kind == TK::Error) return;
    if (a.prop >= 0) { Error(a.loc, std::string(isOut ? "out" : "ref") + " needs a variable or a field, not a property with code"); return; }
    if (!Assignable(a)) return;
    if (a.type != t) Error(a.loc, std::string(isOut ? "out" : "ref") + " needs a variable of type " + TypeName(t) + " here, not " + TypeName(a.type));
}

void Checker::CheckApiOutArgs(Expr& e, const ApiMethod& m) {
    for (std::size_t i = 0; i < e.args.size() && i < m.params.size(); ++i) {
        const bool out = (m.outMask >> i) & 1u, ref = (m.refMask >> i) & 1u;
        Expr& a = *e.args[i];
        if (out || ref || a.isOut || a.isRef) CheckRefArg(a, m.params[i], out, ref, "'" + (i < m.paramNames.size() ? m.paramNames[i] : std::string("value")) + "'");
    }
}

void Checker::RejectStrayRefArgs(Expr& e) {
    if (e.bind == Bind::None || e.bind == Bind::Method || e.bind == Bind::ObjMethod || e.bind == Bind::ApiMethod ||
        e.bind == Bind::ApiStaticMethod)
        return;   // those check their own out / ref arguments (or an error was given already)
    for (auto& a : e.args)
        if (a->isOut || a->isRef) Error(a->loc, std::string("'") + (a->isOut ? "out" : "ref") + "' only works for a method's " + (a->isOut ? "out" : "ref") + " parameter: delete it here");
}

void Checker::CheckParamDefaults(MethodDecl& m) {
    bool seenDefault = false;
    for (std::size_t i = 0; i < m.params.size(); ++i) {
        Param& p = m.params[i];
        if (p.isParams) {
            if (i + 1 != m.params.size()) Error(p.loc, "params must be the last parameter");
            else if (p.resolved.kind != TK::Array && p.resolved.kind != TK::Error) Error(p.loc, "params needs an array type: params int[] " + p.name);
            if (p.def) Error(p.def->loc, "A params parameter can't have a default value");
            continue;
        }
        if ((p.isOut || p.isRef) && p.def) { Error(p.def->loc, "An out or ref parameter can't have a default value"); continue; }
        if (!p.def) {
            if (seenDefault) Error(p.loc, "'" + p.name + "' needs a default value too: the parameters with defaults come last");
            continue;
        }
        seenDefault = true;
        CheckExpr(*p.def);
        if (p.def->type.kind == TK::Error || p.resolved.kind == TK::Error) continue;
        Expect(*p.def, p.resolved, "The default value of '" + p.name + "'");
        if (p.def->kind == EK::NullLit) { p.defValue = Value{}; continue; }
        std::optional<Value> v = Fold(*p.def);
        if (!v) Error(p.def->loc, "A default value must be fixed (a number, text, true/false, null, an enum value or a const)");
        else p.defValue = *v;
    }
    if (m.ret.name == "IEnumerator" && m.ret.rank == 0)   // a coroutine (checked before isCoroutine is set)
        for (const Param& p : m.params)
            if (p.isOut || p.isRef) Error(p.loc, "A coroutine can't have out or ref parameters");
}

bool Checker::ArgsFitCSharp(Expr& e, const MethodDecl& m) {
    const std::size_t n = m.params.size();
    const bool hasParams = n > 0 && m.params.back().isParams;
    std::size_t required = 0;
    for (std::size_t i = 0; i < n; ++i) if (!m.params[i].def && !m.params[i].isParams) required = i + 1;
    if (e.args.size() < required || (!hasParams && e.args.size() > n)) {
        const std::string want = required == n ? Values(n) : hasParams ? "at least " + Values(required)
                                                                       : std::to_string(required) + " to " + Values(n);
        Error(e.loc, e.name + "() takes " + want + ", not " + std::to_string(e.args.size()));
        return false;
    }
    // The optional values left out (before any params array) take their defaults.
    const std::size_t fixed = hasParams ? n - 1 : n;
    for (std::size_t i = e.args.size(); i < fixed; ++i) {
        const Param& p = m.params[i];
        auto d = std::make_unique<Expr>();
        d->loc = e.loc;
        d->type = p.resolved;
        const Value& v = p.defValue;
        if (auto* x = std::get_if<std::int32_t>(&v)) {
            if (p.resolved.kind == TK::Float) { d->kind = EK::FloatLit; d->fval = (float)*x; }
            else { d->kind = EK::IntLit; d->ival = *x; }
        } else if (auto* f = std::get_if<float>(&v)) { d->kind = EK::FloatLit; d->fval = *f; }
        else if (auto* s = std::get_if<std::string>(&v)) { d->kind = EK::StringLit; d->sval = *s; }
        else if (auto* b = std::get_if<bool>(&v)) { d->kind = EK::BoolLit; d->bval = *b; }
        else d->kind = EK::NullLit;
        e.args.push_back(std::move(d));
    }
    // params T[]: the values from its place on become one array (unless one array is given).
    bool packed = false;
    if (hasParams && m.params.back().resolved.kind == TK::Array) {
        const std::size_t at = n - 1;
        const Type arr = m.params.back().resolved;
        const bool direct = e.args.size() == n && !e.args[at]->isOut && !e.args[at]->isRef &&
                            (e.args[at]->type == arr || e.args[at]->type.kind == TK::Null);
        if (!direct) {
            auto pack = std::make_unique<Expr>();
            pack->kind = EK::ArrayLit;
            pack->loc = at < e.args.size() ? e.args[at]->loc : e.loc;
            const Type elem = prog_.arrays[(std::size_t)arr.id];
            for (std::size_t i = at; i < e.args.size(); ++i) {
                if (e.args[i]->isOut || e.args[i]->isRef) Error(e.args[i]->loc, "A params value can't be out or ref");
                Expect(*e.args[i], elem, "This value");
                pack->args.push_back(std::move(e.args[i]));
            }
            e.args.resize(at);
            pack->type = arr;
            e.args.push_back(std::move(pack));
            packed = true;
        }
    }
    for (std::size_t i = 0; i < n && i < e.args.size(); ++i) {
        const Param& p = m.params[i];
        Expr& a = *e.args[i];
        if (packed && i == n - 1) continue;
        if (p.isOut || p.isRef || a.isOut || a.isRef) { CheckRefArg(a, p.resolved, p.isOut, p.isRef, "'" + p.name + "'"); continue; }
        Expect(a, p.resolved, p.name);
    }
    return true;
}

bool Checker::CheckSmallBinary(Expr& e, const Type& a, const Type& b) {
    auto is = [](const Type& t, SmallKind k) { return t.kind == TK::Small && t.id == (int)k; };
    const bool aq = is(a, SmallKind::Quaternion), bq = is(b, SmallKind::Quaternion);
    const bool av = is(a, SmallKind::Vector2) || is(a, SmallKind::Color), bv = is(b, SmallKind::Vector2) || is(b, SmallKind::Color);
    switch (e.op) {
        case T::Plus: case T::Minus:
            if (av && a == b) { e.type = a; return true; }
            break;
        case T::Star:
            if (aq && bq) { e.type = a; return true; }   // one turn, then the other
            if (aq && b.kind == TK::Vector3) { e.type = b; return true; }   // the vector turned
            if (av && b.IsNumeric()) { e.type = a; return true; }
            if (a.IsNumeric() && bv) { e.type = b; return true; }
            if (av && a == b) { e.type = a; return true; }
            break;
        case T::Slash:
            if (av && b.IsNumeric()) { e.type = a; return true; }
            if (is(a, SmallKind::Vector2) && a == b) { e.type = a; return true; }
            break;
        case T::EqEq: case T::NotEq:
            if (a == b) { e.type = Type::Of(TK::Bool); return true; }
            break;
        default: break;
    }
    if (aq && b.kind == TK::Vector3 && e.op != T::Star) return false;
    if (aq && e.op == T::Star && b.kind != TK::Error) {
        Error(e.loc, "A Quaternion can be multiplied by a Quaternion (one turn after the other) or a Vector3 (turns it), not " + TypeName(b) +
                     (b.kind == TK::Small && b.id == (int)SmallKind::Vector2 ? ": use a Vector3" : ""));
        e.type = Type{};
        return true;
    }
    return false;
}

void Checker::CheckAddComponent(Expr& e) {
    for (auto& a : e.args) CheckExpr(*a);
    if (e.typeArg.name.empty()) { Error(e.loc, "Say which component: AddComponent<Rigidbody>()"); return; }
    if (!e.args.empty()) { Error(e.loc, "AddComponent<T>() takes no values"); return; }
    const int ti = api_.Find(e.typeArg.name);
    if (ti < 0 || !api_.types[(std::size_t)ti].add) {
        std::string list;
        for (const ApiType& t : api_.types) if (t.add) list += (list.empty() ? "" : ", ") + t.name;
        const bool comp = ti >= 0 && api_.types[(std::size_t)ti].isComponent;
        Error(e.typeArg.loc, "AddComponent<" + e.typeArg.name + ">() can't add " + (comp ? "that yet: add it in the Inspector" : "that: it isn't a component scripts know") +
                             ". It can add " + list);
        return;
    }
    if (e.object && e.object->kind != EK::This) {
        int typeId = -1;
        const int r = Receiver(*e.object, typeId);
        if (r < 0) return;
        if (r != 0 || e.object->type.kind != TK::Object) { Error(e.loc, "AddComponent works on a GameObject or a component"); return; }
    } else {
        e.object.reset();
        if (RejectOutsideComponent("AddComponent", e.loc) || RejectInStatic("AddComponent", e.loc)) return;
        if (inFieldInit_) { Error(e.loc, "A field's starting value can't add components: do it in Start()"); return; }
        UsesSelf();
    }
    e.bind = Bind::AddComponent;
    e.slot = ti;
    e.type = Type::Obj(ti);
}

bool Checker::CheckCSharpEngineCall(Expr& e) {
    const std::string& n = e.name;
    if (e.object || MethodIdx(n) >= 0) return false;   // the script's own method of that name wins
    if (n == "nameof") {   // nameof(Spawn): the name as text (ECMA-334 12.8.23)
        if (e.args.size() != 1 || (e.args[0]->kind != EK::Name && e.args[0]->kind != EK::Member)) {
            for (auto& a : e.args) CheckExpr(*a);
            Error(e.loc, "nameof takes one name: nameof(Spawn)");
            return true;
        }
        const Expr& a = *e.args[0];
        if (a.kind == EK::Name && !FindLocal(a.name) && FieldIndex(a.name) < 0 && MethodIdx(a.name) < 0 && ClassIndex(a.name) < 0 &&
            EnumIndex(a.name) < 0 && api_.Find(a.name) < 0 &&
            std::none_of(cls_->props.begin(), cls_->props.end(), [&](const PropertyDecl& p) { return p.name == a.name; })) {
            Error(a.loc, "Unknown name '" + a.name + "'" + Suggest(a.name, VisibleNames()));
            return true;
        }
        const std::string name = a.name;
        e.args.clear();
        e.kind = EK::StringLit;
        e.sval = name;
        e.type = Type::Of(TK::String);
        return true;
    }
    const bool inst = n == "Instantiate", invoke = n == "Invoke" || n == "InvokeRepeating";
    const bool cancel = n == "CancelInvoke", isInv = n == "IsInvoking", later = n == "Destroy" && e.args.size() == 2;
    if (!inst && !invoke && !cancel && !isInv && !later) return false;
    for (auto& a : e.args) CheckExpr(*a);
    if (inFieldInit_) { Error(e.loc, "A field's starting value can't call " + n + ": do it in Start()"); return true; }
    if (later) {   // Destroy(gameObject, 2f): the scene destroys it after that many seconds
        const Type t = e.args[0]->type;
        if (t.kind != TK::Object || t.id != api_.gameObject) {
            if (t.kind != TK::Error)
                Error(e.args[0]->loc, "Destroy needs a GameObject, not " + TypeName(t) + (t.kind == TK::Object ? " (use .gameObject)" : ""));
            return true;
        }
        Expect(*e.args[1], Type::Of(TK::Float), "The delay");
        e.bind = Bind::DestroyLater;
        e.type = Type::Of(TK::Void);
        return true;
    }
    if (inst) {
        if (e.args.empty() || e.args.size() > 4) {
            Error(e.loc, "Instantiate takes the object to copy, then a parent Transform, or a position and a rotation (and a parent): "
                         "Instantiate(prefab, transform.position, Quaternion.identity)");
            return true;
        }
        const Type t = e.args[0]->type;
        if (t.kind == TK::Error) return true;
        if (t.kind != TK::Object || t.id == api_.collider) {
            Error(e.args[0]->loc, "Instantiate copies a GameObject (or the object of a component), not " + TypeName(t));
            return true;
        }
        const Type tr = Type::Obj(api_.transform);
        if (e.args.size() == 2) Expect(*e.args[1], tr, "The parent");
        else if (e.args.size() >= 3) {
            Expect(*e.args[1], Type::Of(TK::Vector3), "The position");
            Expect(*e.args[2], Type{TK::Small, (int)SmallKind::Quaternion}, "The rotation");
            if (e.args.size() == 4) Expect(*e.args[3], tr, "The parent");
        }
        e.bind = Bind::Instantiate;
        e.member = (int)e.args.size();
        e.type = t;
        return true;
    }
    // Invoke, InvokeRepeating, CancelInvoke, IsInvoking: a method of this script, by name.
    if (RejectOutsideComponent(n, e.loc) || RejectInStatic(n, e.loc)) return true;
    UsesSelf();
    if (invoke) {
        const std::size_t want = n == "Invoke" ? 2 : 3;
        if (e.args.size() != want) {
            Error(e.loc, n == "Invoke" ? "Invoke takes the method's name and the delay in seconds: Invoke(\"Spawn\", 2f)"
                                       : "InvokeRepeating takes the method's name, the delay and the repeat time: InvokeRepeating(\"Spawn\", 1f, 0.5f)");
            return true;
        }
    } else if (e.args.size() > 1) {
        Error(e.loc, n + " takes nothing (every method) or one method's name: " + n + "(\"Spawn\")");
        return true;
    }
    e.slot = -1;
    if (!e.args.empty()) {
        Expr& a = *e.args[0];
        if (a.kind != EK::StringLit) {
            if (a.type.kind != TK::Error) Error(a.loc, n + " needs the method's name in quotes (or nameof(Method)), like " + n + "(\"Spawn\"" + (invoke ? ", 1f)" : ")"));
            return true;
        }
        const int mi = MethodIdx(a.sval);
        if (mi < 0) {
            Error(a.loc, "There's no method called \"" + a.sval + "\" in " + cls_->name + Suggest(a.sval, Names(cls_->methods)));
            return true;
        }
        MethodDecl& m = cls_->methods[(std::size_t)mi];
        if (m.isCoroutine) { Error(a.loc, n + " doesn't start coroutines: use StartCoroutine(" + m.name + "())"); return true; }
        if (!m.params.empty()) { Error(a.loc, n + " only calls methods without parameters, and " + m.name + "() takes " + Values(m.params.size())); return true; }
        m.called = true;
        e.slot = mi;
    }
    if (invoke) {
        Expect(*e.args[1], Type::Of(TK::Float), "The delay");
        if (e.args.size() == 3) Expect(*e.args[2], Type::Of(TK::Float), "The repeat time");
        e.bind = Bind::InvokeLater;
        e.type = Type::Of(TK::Void);
    } else if (cancel) {
        e.bind = Bind::CancelInvoke;
        e.type = Type::Of(TK::Void);
    } else {
        e.bind = Bind::IsInvoking;
        e.type = Type::Of(TK::Bool);
    }
    return true;
}

bool Checker::CheckTry(Stmt& s) {
    ++tryDepth_;
    bool completes = CheckStmt(*s.then);
    std::vector<int> earlier;
    for (CatchClause& c : s.catches) {
        int id = 0;   // catch { } and catch (Exception) catch everything
        if (!c.type.name.empty()) {
            const Type t = ResolveType(c.type, false);
            if (t.kind == TK::Exception) id = t.id;
            else if (t.kind != TK::Error) Error(c.type.loc, "catch takes an exception type, like catch (Exception e), not " + TypeName(t));
        }
        for (int x : earlier)
            if (CSharpExceptionIsA(id, x)) {
                Error(c.loc, std::string("This catch never runs: the catch (") + CSharpExceptionName(x) + ") before it already catches " + CSharpExceptionName(id));
                break;
            }
        earlier.push_back(id);
        c.typeId = id;
        PushScope();
        if (!c.name.empty()) {
            c.slot = Declare(c.name, Type{TK::Exception, id}, c.nameLoc);
            scopes_.back().back().used = true;
        }
        ++catchDepth_;
        if (CheckStmt(*c.body)) completes = true;
        --catchDepth_;
        PopScope();
    }
    if (s.otherwise) {   // nothing may jump out of a finally (ECMA-334 13.11)
        const int loops = loopDepth_, switches = switchDepth_;
        loopDepth_ = switchDepth_ = 0;
        ++finallyDepth_;
        if (!CheckStmt(*s.otherwise)) completes = false;
        --finallyDepth_;
        loopDepth_ = loops;
        switchDepth_ = switches;
    }
    --tryDepth_;
    return completes;
}

bool Checker::CheckThrow(Stmt& s) {
    if (!s.expr) {
        if (catchDepth_ == 0 || lambda_) Error(s.loc, "throw; on its own throws the caught exception again, so it only works inside a catch");
        return false;
    }
    CheckExpr(*s.expr);
    const Type t = s.expr->type;
    if (t.kind != TK::Exception && t.kind != TK::Error && t.kind != TK::Null)
        Error(s.expr->loc, "throw needs an exception, like throw new InvalidOperationException(\"...\"), not " + TypeName(t));
    return false;
}

} // namespace okay::script::checker_detail
