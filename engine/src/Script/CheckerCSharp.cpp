// The C# parts of the script checker (Dialect::CSharp; methods of class Checker, see CheckerInternal.hpp): C#'s
// built-in type names, the OkayEngine API's hooks (OnStart, OnUpdate(float dt), OnOverlapBegin(GameObject other)...),
// properties with code, and clear "C# feature X isn't supported yet" errors for what scripts can't do yet.
//
// Written from the C# language specification (ECMA-334: 8 types, 15.7 properties) and the OkayEngine script API
// (docs/scripting/okay_api.md: the hooks are its hook table in C#'s PascalCase). No code from any C# compiler,
// runtime or game engine.
#include "CheckerInternal.hpp"
#include <algorithm>
#include <cctype>

namespace okay::script {

const std::vector<CSharpHook>& CSharpHooks() {
    // The engine event each hook answers (what ScriptComponent hands the VM) and what the hook gets.
    static const std::vector<CSharpHook> h = {
        {"Awake", "OnCreate", 0, "once, when the script is created in a running scene"},
        {"Start", "OnStart", 0, "once, before the first OnUpdate"},
        {"Update", "OnUpdate", 1, "every frame; dt is the seconds since the last frame"},
        {"on_fixed_update", "OnStep", 1, "every physics step (50 a second by default)"},
        {"on_late_update", "OnAfterUpdate", 1, "every frame, after every OnUpdate (a camera that follows)"},
        {"on_enable", "OnSwitchOn", 0, "when the object is switched on"},
        {"on_disable", "OnSwitchOff", 0, "when the object is switched off"},
        {"on_destroy", "OnRemove", 0, "when the object is removed"},
        {"on_collision_enter", "OnHitBegin", 2, "this object's body started touching another solid one"},
        {"on_collision_stay", "OnHitContinue", 2, "every step while it keeps touching"},
        {"on_collision_exit", "OnHitEnd", 2, "it stopped touching"},
        {"on_trigger_enter", "OnOverlapBegin", 2, "another object came into this object's trigger zone (or this one into another's)"},
        {"on_trigger_stay", "OnOverlapContinue", 2, "every step while it stays inside"},
        {"on_trigger_exit", "OnOverlapEnd", 2, "it left the zone"},
        {"on_mouse_enter", "OnPointerEnter", 0, "the pointer moved onto the object"},
        {"on_mouse_exit", "OnPointerLeave", 0, "the pointer moved off the object"},
        {"on_mouse_over", "OnPointerOver", 0, "every frame the pointer is over the object"},
        {"on_mouse_down", "OnPointerPress", 0, "a press began over the object"},
        {"on_mouse_up", "OnPointerRelease", 0, "the press that began on it ended"},
        {"on_click", "OnClick", 0, "the object (or its UI button) was clicked"},
        {"on_anim_event", "OnAnimationMark", 0, "a mark in a playing animation was passed"},
    };
    return h;
}

const CSharpHook* CSharpHookForEvent(const std::string& event) {
    for (const CSharpHook& h : CSharpHooks()) {
        if (event == h.event) return &h;
        if (event == "on_collision_enter_2d" || event == "on_trigger_enter_2d" || event == "on_collision_exit_2d" ||
            event == "on_trigger_exit_2d" || event == "on_collision_stay_2d" || event == "on_trigger_stay_2d") {
            const std::string plain = event.substr(0, event.size() - 3);   // 2D bodies use the same hooks
            if (plain == h.event) return &h;
        }
    }
    return nullptr;
}

const CSharpHook* CSharpHookNamed(const std::string& name) {
    for (const CSharpHook& h : CSharpHooks()) if (name == h.hook) return &h;
    return nullptr;
}

namespace checker_detail {

namespace {
// C# types scripts can't use yet, with what to use instead.
const char* UnsupportedType(const std::string& n) {
    static const std::pair<const char*, const char*> t[] = {
        {"long", "use int"}, {"ulong", "use int"}, {"uint", "use int"}, {"short", "use int"}, {"ushort", "use int"},
        {"byte", "use int"}, {"sbyte", "use int"}, {"decimal", "use float"},
        {"object", "use a class of your own, or an interface"}, {"dynamic", ""}, {"Object", "use a class of your own, or an interface"},
        {"StringBuilder", "join text with + or $\"...\""}, {"HashSet", "use a List or a Dictionary"},
        {"Queue", "use a List"}, {"Stack", "use a List"}, {"Tuple", "use a struct"}, {"IEnumerable", "use a List<T>"},
        {"Task", "wait with Okay.Timer.After(seconds, ...)"},
    };
    for (const auto& p : t) if (n == p.first) return p.second;
    return nullptr;
}
} // namespace

bool Checker::CSharpType(const TypeRef& t, Type& out) {
    const std::string& n = t.name;
    if (n == "double" || n == "Double" || n == "Single") { out = Type::Of(TK::Float); return true; }   // stored as float (32-bit)
    if (n == "Int32") { out = Type::Of(TK::Int); return true; }
    if (n == "String") { out = Type::Of(TK::String); return true; }
    if (n == "Boolean") { out = Type::Of(TK::Bool); return true; }
    if (n == "IEnumerator" || n == "IEnumerator<T>") {
        Error(t.loc, "C# feature 'iterators' (IEnumerator and yield) isn't supported: to wait, use Okay.Timer.After(seconds, ...) or Okay.Timer.Every");
        out = Type{};
        return true;
    }
    if (EnumIndex(n) >= 0 || ClassIndex(n) >= 0 || api_.Find(n) >= 0) return false;
    if (const char* hint = UnsupportedType(n)) {
        Error(t.loc, "C# type '" + n + "' isn't supported yet" + (*hint ? std::string(": ") + hint : std::string()));
        out = Type{};
        return true;
    }
    return false;
}

// A method named like a hook is the hook: void, not static, and only the values the engine gives it (OkayEngine API
// hook table: dt for the update hooks, the other object for the hit and overlap hooks, which may be left out).
bool Checker::CSharpHookSignature(MethodDecl& m) {
    const CSharpHook* h = CSharpHookNamed(m.name);
    if (!h) return false;
    m.lifecycle = 1000 + (int)(h - CSharpHooks().data());   // the engine calls it by name: never "unused"
    if (m.isStatic) Error(m.loc, m.name + "() can't be static: the engine calls it on each object");
    if (m.retType.kind != TK::Void && m.retType.kind != TK::Error) Error(m.loc, m.name + "() must be void: the engine ignores anything it returns");
    if (!m.typeParams.empty()) Error(m.loc, m.name + "() can't be generic");
    if (h->arg == 0 && !m.params.empty()) Error(m.loc, m.name + "() takes no values (the engine calls it " + h->when + ")");
    if (h->arg == 1) {
        if (m.params.size() > 1) Error(m.loc, m.name + "() takes the frame's seconds only: void " + m.name + "(float dt)");
        else if (m.params.size() == 1 && m.params[0].resolved.kind != TK::Float && m.params[0].resolved.kind != TK::Error)
            Error(m.params[0].loc, m.name + "() gets the seconds as a float: void " + m.name + "(float dt)");
    }
    if (h->arg == 2) {
        m.eventArg = (int)m.params.size();
        if (m.params.size() > 1) Error(m.loc, m.name + "() takes the other object only: void " + m.name + "(GameObject other)");
        else if (m.params.size() == 1) {
            const Type& p = m.params[0].resolved;
            if (p.kind != TK::Error && !(p.kind == TK::Object && p.id == api_.gameObject))
                Error(m.params[0].loc, m.name + "() gets the other object: write " + m.name + "(GameObject other), not " + TypeName(p));
        }
    }
    for (const Param& p : m.params)
        if (p.isOut || p.isRef || p.isParams || p.def) Error(p.loc, m.name + "()'s value can't be out, ref, params or have a default");
    return true;
}

bool Checker::MarkYields(Stmt& s) {
    bool y = s.kind == SK::Yield || s.kind == SK::YieldBreak;
    for (auto& c : s.body) y = MarkYields(*c) || y;
    if (s.then) y = MarkYields(*s.then) || y;
    if (s.otherwise) y = MarkYields(*s.otherwise) || y;
    if (s.loopBody) y = MarkYields(*s.loopBody) || y;
    for (SwitchSection& sec : s.sections) for (auto& c : sec.body) y = MarkYields(*c) || y;
    for (CatchClause& c : s.catches) y = MarkYields(*c.body) || y;
    s.yields = y;
    return y;
}

bool Checker::CheckYield(Stmt& s) {
    if (s.expr) CheckExpr(*s.expr);
    Error(s.loc, "C# feature 'iterators' (yield) isn't supported: to wait, use Okay.Timer.After(seconds, ...) or Okay.Timer.Every");
    return s.kind == SK::Yield;
}

bool Checker::CheckCSharpCall(Expr& e) {
    if (e.object) return false;
    if (e.name == "sizeof") {
        for (auto& a : e.args) CheckExpr(*a);
        Error(e.loc, "C# feature 'sizeof' isn't supported");
        return true;
    }
    return false;
}

bool Checker::CheckCSharpNew(Expr& e) {
    const std::string& n = e.typeArg.name;
    if (!e.typeArg.args.empty() || e.typeArg.rank > 0) return false;
    if (EnumIndex(n) < 0 && ClassIndex(n) < 0)
        if (const char* hint = UnsupportedType(n)) {
            Error(e.loc, "C# type '" + n + "' isn't supported yet" + (*hint ? std::string(": ") + hint : std::string()));
            return true;
        }
    return false;
}

bool Checker::BindProperty(Expr& e, ClassDecl& k, bool viaObject) {
    int pi = -1;
    for (std::size_t i = 0; i < k.props.size(); ++i) if (k.props[i].name == e.name) pi = (int)i;
    if (pi < 0) return false;
    const PropertyDecl& p = k.props[(std::size_t)pi];
    MethodDecl& g = k.methods[(std::size_t)p.getter];
    const int ci = (int)(&k - prog_.classes.data());
    if (!viaObject) {
        if (!g.isStatic && RejectInStatic(e.name, e.loc)) return true;
        if (!g.isStatic) UsesSelf();
        e.object.reset();
        e.bind = Bind::Method;
        e.member = ci;
    } else {
        e.bind = Bind::ObjMethod;
        e.member = ci;
    }
    e.kind = EK::Call;
    e.args.clear();
    e.slot = p.getter;
    e.type = g.retType;
    e.prop = pi;
    e.propClass = ci;
    return true;
}

void Checker::AssignProperty(Expr& e) {
    Expr& lhs = *e.lhs;
    ClassDecl& k = prog_.classes[(std::size_t)lhs.propClass];
    const PropertyDecl p = k.props[(std::size_t)lhs.prop];
    if (p.setter < 0) { CheckExpr(*e.rhs); Error(lhs.loc, "'" + p.name + "' has no set, so it can only be read"); return; }
    if (p.setterPrivate && &k != cls_) { CheckExpr(*e.rhs); Error(lhs.loc, "'" + p.name + "' has a private set: only " + k.name + " can change it"); return; }
    const Type pt = k.methods[(std::size_t)p.setter].params[0].resolved;
    ExprPtr value;
    if (e.op == T::Assign) {
        CheckExpr(*e.rhs);
        value = std::move(e.rhs);
    } else {
        T op = T::End;
        switch (e.op) {
            case T::PlusEq: op = T::Plus; break; case T::MinusEq: op = T::Minus; break; case T::StarEq: op = T::Star; break;
            case T::SlashEq: op = T::Slash; break; case T::PercentEq: op = T::Percent; break; default: break;
        }
        if (op == T::End || lhs.bind != Bind::Method) {
            CheckExpr(*e.rhs);
            Error(e.loc, "C# feature '" + [&] { std::string t = TokenName(e.op); return t.size() > 2 ? t.substr(1, t.size() - 2) : t; }() + " on " + (lhs.bind != Bind::Method ? "another object's property" : "a property") +
                         " with code' isn't supported yet: write " + p.name + " = " + p.name + " + ...");
            return;
        }
        auto get = std::make_unique<Expr>();   // read it again through the getter
        get->kind = EK::Name; get->loc = lhs.loc; get->name = p.name;
        auto bin = std::make_unique<Expr>();
        bin->kind = EK::Binary; bin->loc = e.loc; bin->op = op;
        bin->lhs = std::move(get);
        bin->rhs = std::move(e.rhs);
        CheckExpr(*bin);
        value = std::move(bin);
    }
    if (value->type.kind == TK::Error) return;
    Expect(*value, pt, "The value of '" + p.name + "'");
    ExprPtr recv = lhs.bind == Bind::ObjMethod ? std::move(lhs.object) : nullptr;
    const Bind b = lhs.bind;
    const int member = lhs.member;
    e.lhs.reset();
    e.kind = EK::Call;   // the setter's call: set_Name(value)
    e.name = p.name;
    e.object = std::move(recv);
    e.args.clear();
    e.args.push_back(std::move(value));
    e.bind = b;
    e.slot = p.setter;
    e.member = member;
    e.type = Type::Of(TK::Void);
}

} // namespace checker_detail

} // namespace okay::script
