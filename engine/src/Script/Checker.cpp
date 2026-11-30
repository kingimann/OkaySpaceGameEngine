// The checker: resolves every name, works out every type and reports anything
// that wouldn't run, or would run but do nothing. Only a program with no errors
// is executed.
#include "CheckerInternal.hpp"
#include "okay/Scripting/OkayApi.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <deque>
#include <optional>
#include <set>

namespace okay::script {

const std::vector<Lifecycle>& LifecycleMethods() {
    static const std::vector<Lifecycle> l = {
        {"Awake", "once, when the scene starts, before Start"},
        {"OnEnable", "once, after Awake, before Start"},
        {"Start", "once, before the first Update"},
        {"Update", "every frame"},
        {"LateUpdate", "every frame, after physics and every Update"},
        {"FixedUpdate", "50 times a second, however fast the game draws"},
        {"OnDisable", "when the object is destroyed, before OnDestroy"},
        {"OnDestroy", "when the object is destroyed"},
    };
    return l;
}

std::string TypeName(const Type& t) {
    switch (t.kind) {
        case TK::Void: return "void"; case TK::Null: return "null"; case TK::Bool: return "bool";
        case TK::Int: return "int"; case TK::Float: return "float"; case TK::String: return "string";
        case TK::Vector3: return "Vector3"; case TK::Any: return "any value";
        case TK::Enum: return "enum"; case TK::Array: return "array";
        case TK::Object: {
            const auto& api = EngineApi::Get();
            if (t.id >= 0 && t.id < (int)api.types.size()) return api.types[(std::size_t)t.id].name;
            const auto& cs = EngineApi::CSharp();   // a C#-only type (the value types' members)
            return t.id >= 0 && t.id < (int)cs.types.size() ? cs.types[(std::size_t)t.id].name : "object";
        }
        case TK::Char: return "char";
        case TK::TypeInfo: return "Type";
        case TK::MethodGroup: return "a method";
        default: return "unknown";
    }
}

bool Program::ok() const {
    for (const auto& d : diags) if (d.severity == 0) return false;
    return component >= 0;
}

Type Program::ArrayOf(const Type& elem) {
    for (std::size_t i = 0; i < arrays.size(); ++i) if (arrays[i] == elem) return Type{TK::Array, (int)i};
    arrays.push_back(elem);
    return Type{TK::Array, (int)arrays.size() - 1};
}

std::string Program::NameOf(const Type& t) const {
    if (t.kind == TK::Enum && t.id >= 0 && t.id < (int)enums.size()) return enums[(std::size_t)t.id].name;
    if (t.kind == TK::Array && t.id >= 0 && t.id < (int)arrays.size()) return NameOf(arrays[(std::size_t)t.id]) + "[]";
    if (t.kind == TK::Class && t.id >= 0 && t.id < (int)classes.size()) {
        if (t.args < 0 || t.args >= (int)typeArgLists.size()) return classes[(std::size_t)t.id].name;
        std::string n = classes[(std::size_t)t.id].name + "<";
        const auto& as = typeArgLists[(std::size_t)t.args];
        for (std::size_t i = 0; i < as.size(); ++i) n += (i ? ", " : "") + NameOf(as[i]);
        return n + ">";
    }
    if (t.kind == TK::TypeParam && t.id >= 0 && t.id < (int)typeParams.size()) return typeParams[(std::size_t)t.id].name;
    if (t.kind == TK::Func && t.id >= 0) for (auto& [dn, dt] : delegates) if (dt == t) return dn;
    if ((t.kind == TK::List || t.kind == TK::Dict || t.kind == TK::Pair) && t.id >= 0 && t.id < (int)generics.size()) {
        const Generic& g = generics[(std::size_t)t.id];
        if (t.kind == TK::List) return "List<" + NameOf(g.a) + ">";
        return std::string(t.kind == TK::Dict ? "Dictionary<" : "KeyValuePair<") + NameOf(g.a) + ", " + NameOf(g.b) + ">";
    }
    if (t.kind == TK::Func && t.id >= 0 && t.id < (int)funcs.size()) {
        const FuncSig& f = funcs[(std::size_t)t.id];
        const bool action = f.ret.kind == TK::Void;
        std::string n = action ? "Action" : "Func";
        std::vector<std::string> parts;
        for (const Type& p : f.params) parts.push_back(NameOf(p));
        if (!action) parts.push_back(NameOf(f.ret));
        if (parts.empty()) return n;
        n += "<";
        for (std::size_t i = 0; i < parts.size(); ++i) n += (i ? ", " : "") + parts[i];
        return n + ">";
    }
    if (t.kind == TK::Lambda) return "a lambda";
    return TypeName(t);
}

Type Program::FuncOf(const std::vector<Type>& params, const Type& ret) {
    for (std::size_t i = 0; i < funcs.size(); ++i)
        if (funcs[i].params == params && funcs[i].ret == ret) return Type{TK::Func, (int)i};
    funcs.push_back({params, ret});
    return Type{TK::Func, (int)funcs.size() - 1};
}

Type Program::GenericOf(TK kind, const Type& a, const Type& b) {
    for (std::size_t i = 0; i < generics.size(); ++i)
        if (generics[i].kind == kind && generics[i].a == a && generics[i].b == b) return Type{kind, (int)i};
    generics.push_back({kind, a, b});
    return Type{kind, (int)generics.size() - 1};
}

int Program::MethodIndex(const std::string& name) const {
    const ClassDecl* c = Component();
    if (!c) return -1;
    for (std::size_t i = 0; i < c->methods.size(); ++i) if (c->methods[i].name == name) return (int)i;
    return -1;
}

namespace checker_detail {

int EditDistance(const std::string& a, const std::string& b) {
    std::vector<int> prev(b.size() + 1), cur(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); ++j) prev[j] = (int)j;
    for (std::size_t i = 1; i <= a.size(); ++i) {
        cur[0] = (int)i;
        for (std::size_t j = 1; j <= b.size(); ++j) {
            int sub = prev[j - 1] + (std::tolower((unsigned char)a[i - 1]) == std::tolower((unsigned char)b[j - 1]) ? 0 : 1);
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, sub});
        }
        std::swap(prev, cur);
    }
    return prev[b.size()];
}
std::string Suggest(const std::string& name, const std::vector<std::string>& options) {
    std::string best; int bestD = 99;
    for (const auto& o : options) {
        if (o == name) continue;   // never "did you mean" the very same name
        int d = EditDistance(name, o);
        if (d < bestD) { bestD = d; best = o; }
    }
    return (!best.empty() && bestD <= std::max(2, (int)name.size() / 3)) ? ". Did you mean '" + best + "'?" : "";
}

void Checker::Run() {
    if (prog_.classes.empty()) {
        if (!HasErrors()) Error({1, 1}, cs_ ? "A C# script needs a class: public class Name : Script { ... }" : "A script needs a class: class Name : Behaviour { ... }");
        return;
    }
    // The Behaviour class is the component; any others are plain classes the script makes with new.
    int comp = -1;
    bool badBase = false;
    for (std::size_t i = 0; i < prog_.classes.size(); ++i) {
        ClassDecl& c = prog_.classes[i];
        if ((int)i != ClassIndex(c.name)) Error(c.loc, "'" + c.name + "' is declared twice");
        else if (api_.Find(c.name) >= 0) Error(c.loc, "'" + c.name + "' is already an engine type: pick another name");
        if ((!cs_ && c.base == "Behaviour") || (cs_ && c.base == "Script" && ClassIndex("Script") < 0)) {   // C#: the OkayEngine script base, Okay.Script
            if (comp < 0) comp = (int)i;
            else Error(c.loc, "Only one Behaviour class per script: put '" + c.name + "' in its own script");
        } else if (cs_ && (c.base.empty() || ClassIndex(c.base) >= 0)) {
            // C#: a plain class, struct or interface (its bases are checked by ResolveClasses)
        } else if (!c.base.empty()) {
            badBase = true;
            if (ClassIndex(c.base) >= 0) Error(c.baseLoc, "Inheritance between classes isn't supported yet");
            else if (cs_) Error(c.baseLoc, "'" + c.base + "' isn't a class here: a script's class derives from Script (Okay.Script)" + Suggest(c.base, {"Script"}));
            else Error(c.baseLoc, "'" + c.base + "' isn't something a script can extend. Scripts extend Behaviour" + Suggest(c.base, {"Behaviour"}));
            if (comp < 0 && ClassIndex(c.base) < 0) comp = (int)i;   // check it as the component anyway
        }
    }
    if (comp < 0) {
        if (!badBase) Error(prog_.classes[0].loc, cs_ ? "A script's class derives from Script: public class " + prog_.classes[0].name + " : Script"
                                                      : "A script class must extend Behaviour: class " + prog_.classes[0].name + " : Behaviour");
        comp = 0;
    }
    prog_.component = comp;
    cls_ = &prog_.classes[(std::size_t)comp];
    if (cs_) {
        ResolveClasses();
        exceptionCls_ = ClassIndex("Exception");
        // delegate int Op(int a, int b); is the Func<int, int, int> type under its own name
        for (auto& d : prog_.delegateDecls) {
            std::vector<Type> ps;
            for (Param& p : d.params) ps.push_back(ResolveType(p.type, false));
            const Type r = d.ret.name == "void" && d.ret.rank == 0 ? Type::Of(TK::Void) : ResolveType(d.ret, false);
            if (ClassIndex(d.name) >= 0 || EnumIndex(d.name) >= 0) Error(d.loc, "'" + d.name + "' is already a type's name");
            prog_.delegates.emplace_back(d.name, prog_.FuncOf(ps, r));
        }
    }
    AssignStaticSlots();
    CheckEnums();

    // Every class's members first, so code can use fields and call methods in any order.
    for (ClassDecl& c : prog_.classes) { cls_ = &c; tparamScope_ = c.typeParamIds; DeclareMembers(c); }
    if (cs_) CheckOverrides();
    for (ClassDecl& c : prog_.classes) {
        cls_ = &c;
        tparamScope_ = c.typeParamIds;
        for (FieldDecl& f : c.fields) CheckField(f);
        for (MethodDecl& m : c.methods) if (m.body) CheckMethod(m);
    }
    tparamScope_.clear();

    // Methods nothing calls do nothing: lifecycle methods run by name and public
    // ones can be wired to UI events, everything else must be called somewhere.
    for (ClassDecl& c : prog_.classes) {
        cls_ = &c;
        if (c.builtin) continue;
        for (MethodDecl& m : c.methods)
            if (!m.isCtor && m.lifecycle < 0 && !m.isPublic && !m.called && !m.isOverride && !m.isVirtual && !m.isAbstract && !m.isProtected) {
                std::string hint;
                if (InComponent())
                    for (const auto& l : LifecycleMethods())
                        if (EditDistance(m.name, l.name) <= 2) { hint = ". Did you mean " + std::string(l.name) + "? (names are case-sensitive)"; break; }
                Warning(m.loc, m.name + "() is never called, so it never runs" + hint);
            }
        for (FieldDecl& f : c.fields)
            if (!f.isPublic && !f.read && !f.isProtected && !f.isEvent && !HasAttr(f, "SerializeField") && f.name[0] != '<')
                Warning(f.loc, "'" + f.name + "' is never read, so it does nothing");
    }
    FlushLambdas();
    cls_ = &prog_.classes[(std::size_t)comp];
}

/// An engine binding's type in this program's terms (string[] gets the program's array type).
Type Checker::FromApi(const Type& t) { return t == Type::ApiStrings() ? prog_.ArrayOf(Type::Of(TK::String)) : t; }

bool Checker::HasErrors() const { for (auto& d : prog_.diags) if (d.severity == 0) return true; return false; }

int Checker::ClassIndex(const std::string& n) const {
    for (std::size_t i = 0; i < prog_.classes.size(); ++i) if (prog_.classes[i].name == n) return (int)i;
    return -1;
}

bool Checker::InComponent() const { return cls_ == &prog_.classes[(std::size_t)prog_.component]; }

int Checker::ClassId() const { return (int)(cls_ - prog_.classes.data()); }

// gameObject, transform, enabled and GetComponent belong to the object a Behaviour is on.
bool Checker::RejectOutsideComponent(const std::string& name, SrcLoc loc) {
    if (InComponent()) return false;
    Error(loc, "'" + name + "' only exists in the Behaviour class: " + cls_->name + " isn't on an object");
    return true;
}

std::string Checker::Values(std::size_t n) { return std::to_string(n) + (n == 1 ? " value" : " values"); }

void Checker::DeclareMembers(ClassDecl& c) {
    const bool comp = InComponent();
    std::set<std::string> names;
    std::set<std::size_t> ctorArgs;
    for (std::size_t i = 0; i < c.fields.size(); ++i) {
        FieldDecl& f = c.fields[i];
        f.index = (int)i;
        if (!names.insert(f.name).second) Error(f.loc, "'" + f.name + "' is declared twice");
        if (comp && !cs_ && IsSelfMemberName(f.name)) Error(f.loc, "'" + f.name + "' is already the object's own " + f.name + ": pick another name");
        if (!comp && f.isStatic && !cs_) Error(f.loc, "static members only work in the Behaviour class for now");
        if (!comp && f.isConst && !cs_) Error(f.loc, "const only works in the Behaviour class for now");
        if (cs_ && c.baseClass >= 0) {
            int owner = -1;
            if (FindField(c.baseClass, f.name, nullptr, &owner) && f.name[0] != '<')
                Warning(f.loc, "'" + f.name + "' hides the field of the same name in " + prog_.classes[(std::size_t)owner].name + ": pick another name");
        }
        f.resolved = ResolveType(f.type, false);
        if (f.isEvent && f.resolved.kind != TK::Func && f.resolved.kind != TK::Error)
            Error(f.loc, "An event's type must be a delegate (Action<...>, Func<...> or a delegate type), not " + TypeName(f.resolved));
    }
    for (std::size_t i = 0; i < c.methods.size(); ++i) {
        MethodDecl& m = c.methods[i];
        const std::size_t scopeMark = tparamScope_.size();
        if (cs_ && !m.typeParams.empty()) {   // T Pick<T>(T a, T b)
            m.typeParamIds.clear();
            for (std::size_t k = 0; k < m.typeParams.size(); ++k) {
                if (TypeParamNamed(m.typeParams[k]) >= 0) Error(m.loc, "'" + m.typeParams[k] + "' is already a type parameter here: pick another name");
                prog_.typeParams.push_back({m.typeParams[k], (int)(&c - prog_.classes.data()), (int)i, (int)k, -1});
                m.typeParamIds.push_back((int)prog_.typeParams.size() - 1);
                for (auto& [tp, what] : c.constraints)
                    if (tp == m.typeParams[k] && what.name != "class" && what.name != "struct" && what.name != "new()") {
                        const int kc = ClassIndex(what.name);
                        if (kc < 0) Error(what.loc, "where " + tp + " : needs one of the script's classes or interfaces, not '" + what.name + "'");
                        else prog_.typeParams.back().constraint = kc;
                    }
            }
            tparamScope_.insert(tparamScope_.end(), m.typeParamIds.begin(), m.typeParamIds.end());
        }
        for (auto& p : m.params) p.resolved = ResolveType(p.type, false);
        if (cs_) {   // default values must be fixed (ECMA-334 15.6.2: a constant expression); params is last and an array
            bool seenDefault = false;
            const std::vector<std::vector<LocalVar>> savedScopes = scopes_;
            for (std::size_t k = 0; k < m.params.size(); ++k) {
                Param& p = m.params[k];
                if (p.isParams) {
                    if (k + 1 != m.params.size()) Error(p.loc, "params must be the last parameter");
                    else if (p.resolved.kind != TK::Array && p.resolved.kind != TK::Error) Error(p.loc, "params needs an array type: params int[] " + p.name);
                    continue;
                }
                if (p.def) {
                    seenDefault = true;
                    if (p.isOut || p.isRef) { Error(p.def->loc, "An out or ref parameter can't have a default value"); continue; }
                    inFieldInit_ = true;
                    scopes_.clear();
                    CheckExpr(*p.def);
                    inFieldInit_ = false;
                    if (p.def->kind == EK::Call && p.def->name == "default" && p.def->typeArg.name.empty()) { p.def->type = p.resolved; p.defValue = Value{}; continue; }
                    Expect(*p.def, p.resolved, "The default of '" + p.name + "'");
                    std::optional<Value> v = Fold(*p.def);
                    if (p.def->type.kind == TK::Null) p.defValue = Value{};
                    else if (!v) Error(p.def->loc, "A default value must be fixed (a number, text, true / false, null or a const)");
                    else {
                        p.defValue = *v;
                        if (p.resolved.kind == TK::Float) if (auto* iv = std::get_if<std::int32_t>(&p.defValue)) p.defValue = Value{(float)*iv};
                    }
                } else if (seenDefault) Error(p.loc, "'" + p.name + "' needs a default value too: the parameters after an optional one are optional");
            }
            scopes_ = savedScopes;
        }
        if (m.isCtor) {
            m.retType = Type::Of(TK::Void);
            if (comp) Error(m.loc, "A Behaviour script has no constructor: set things up in Awake() or Start()");
            else if (!ctorArgs.insert(m.params.size()).second)
                Error(m.loc, c.name + " already has a constructor that takes " + Values(m.params.size()));
            tparamScope_.resize(scopeMark);
            continue;
        }
        if (!comp && m.isStatic && !cs_) Error(m.loc, "static members only work in the Behaviour class for now");
        if (!names.insert(m.name).second) Error(m.loc, "'" + m.name + "' is declared twice (methods can't share a name yet)");
        m.retType = m.ret.name == "void" ? Type::Of(TK::Void) : ResolveType(m.ret, false);
        tparamScope_.resize(scopeMark);
        if (cs_) {
            if (comp) CSharpHookSignature(m);   // OnStart, OnUpdate(float dt) ... (the old engine's names are refused by name)
            continue;
        }
        if (comp) CheckLifecycleSignature(m, (int)i);
    }
    if (cs_) {   // a property and a field or method of the same name
        for (PropertyDecl& p : c.props) {
            if (!names.insert(p.name).second) Error(p.loc, "'" + p.name + "' is declared twice");
            if (comp && !cs_ && IsSelfMemberName(p.name)) Error(p.loc, "'" + p.name + "' is already the object's own " + p.name + ": pick another name");
        }
    }
}

// The method's parameters take the call's (checked) arguments.
bool Checker::ArgsFit(Expr& e, const MethodDecl& m) {
    if (e.args.size() != m.params.size()) {
        Error(e.loc, e.name + "() takes " + Values(m.params.size()) + ", not " + std::to_string(e.args.size()));
        return false;
    }
    for (std::size_t i = 0; i < e.args.size(); ++i) Expect(*e.args[i], m.params[i].resolved, m.params[i].name);
    return true;
}

void Checker::Error(SrcLoc l, const std::string& m) { prog_.diags.push_back({l.line, m, 0, l.col}); }

void Checker::Warning(SrcLoc l, const std::string& m) { prog_.diags.push_back({l.line, m, 1, l.col}); }

std::string Checker::TypeName(const Type& t) const { return prog_.NameOf(t); }

int Checker::EnumIndex(const std::string& n) const {
    for (std::size_t i = 0; i < prog_.enums.size(); ++i) if (prog_.enums[i].name == n) return (int)i;
    return -1;
}

// Every enum's members get their values, in order: an explicit value must be a
// fixed whole number; otherwise it is one more than the member before.
void Checker::CheckEnums() {
    enumReady_.assign(prog_.enums.size(), 0);
    for (std::size_t i = 0; i < prog_.enums.size(); ++i) {
        EnumDecl& en = prog_.enums[i];
        if ((int)i != EnumIndex(en.name)) Error(en.loc, "'" + en.name + "' is declared twice");
        else if (api_.Find(en.name) >= 0) Error(en.loc, "'" + en.name + "' is already an engine type: pick another name");
        else if (ClassIndex(en.name) >= 0) Error(en.loc, "'" + en.name + "' is already a class's name: pick another name");
        std::set<std::string> seen;
        std::int64_t next = 0;
        for (std::size_t k = 0; k < en.members.size(); ++k) {
            EnumMember& m = en.members[k];
            if (!seen.insert(m.name).second) Error(m.loc, "'" + m.name + "' is already in " + en.name);
            if (m.value) {
                inFieldInit_ = inEnumValue_ = true;
                CheckExpr(*m.value);
                inFieldInit_ = inEnumValue_ = false;
                std::optional<Value> v;
                const TK k2 = m.value->type.kind;
                if (k2 == TK::Int || k2 == TK::Enum) v = Fold(*m.value);
                if (auto* iv = v ? std::get_if<std::int32_t>(&*v) : nullptr) next = *iv;
                else if (k2 != TK::Error) Error(m.value->loc, "An enum value must be a whole number that's fixed, like " + m.name + " = 3");
            }
            if (next > 2147483647LL) { Error(m.loc, "'" + m.name + "' is too big for an int"); next = 0; }
            m.v = (std::int32_t)next;
            ++next;
            enumReady_[i] = (int)k + 1;
        }
    }
}

// ---- Fields ----
void Checker::CheckField(FieldDecl& f) {
    if (cs_) {   // C#: the Inspector settings are the public fields; a "// setting ..." line above one describes it
        for (Attribute& a : f.attrs)
            Error(a.loc, "[" + a.name + "] is not part of the OkayEngine API; use a public field with a // setting line above it "
                         "(group=\"...\" range=0..10 tip=\"...\")");
        f.attrs.clear();
    }
    for (Attribute& a : f.attrs) {
        if (a.name == "Header" || a.name == "Tooltip") {
            if (a.args.size() != 1 || a.args[0]->kind != EK::StringLit)
                Error(a.loc, "[" + a.name + "(\"text\")] needs one piece of text");
        } else if (a.name == "Range") {
            if (a.args.size() != 2) Error(a.loc, "[Range(min, max)] needs two numbers");
            if (!f.resolved.IsNumeric() && f.resolved.kind != TK::Error) Error(a.loc, "[Range] only works on int or float fields");
        } else if (a.name == "SerializeField") {
            if (f.isPublic) Error(a.loc, "[SerializeField] does nothing on a public field (it's already in the Inspector). Delete it");
        } else if (cs_) {
            continue;   // (C# fields: every attribute is refused above)
        } else {
            Error(a.loc, "[" + a.name + "] isn't an attribute OkayScript uses. Fields can have [Header], [Tooltip], [Range] and [SerializeField]");
            continue;
        }
        if (a.name != "SerializeField" && !f.isPublic && !HasAttr(f, "SerializeField"))
            Error(a.loc, "[" + a.name + "] only shows in the Inspector for public fields: make '" + f.name + "' public or delete it");
    }
    if (f.isConst && f.isPublic && !cs_) Error(f.loc, "A const can't be public: the Inspector can't change it. Remove `public`");
    if (f.init) {
        inFieldInit_ = true;
        scopes_.clear();
        nextSlot_ = maxSlot_ = 0;
        CheckInit(*f.init, f.resolved, "The starting value of '" + f.name + "'");
        inFieldInit_ = false;
        FlushLambdas();
        if (f.isConst && !IsConstant(*f.init))
            Error(f.init->loc, "A const's value must be fixed (numbers, text, true/false), not worked out while playing");
    }
}

bool Checker::IsConstant(const Expr& e) {
    switch (e.kind) {
        case EK::IntLit: case EK::FloatLit: case EK::StringLit: case EK::BoolLit: return true;
        case EK::Unary: return IsConstant(*e.lhs);
        case EK::Binary: return IsConstant(*e.lhs) && IsConstant(*e.rhs);
        case EK::Cast: return IsConstant(*e.lhs);
        case EK::Member: return e.bind == Bind::EnumValue;
        default: return false;
    }
}

// ---- Methods ----
void Checker::CheckMethod(MethodDecl& m) {
    method_ = &m;
    const std::size_t scopeMark = tparamScope_.size();
    tparamScope_.insert(tparamScope_.end(), m.typeParamIds.begin(), m.typeParamIds.end());
    scopes_.clear();
    scopes_.emplace_back();
    nextSlot_ = 0; maxSlot_ = 0; loopDepth_ = 0; switchDepth_ = 0;
    m.localNames.clear();
    for (Param& p : m.params) {
        for (auto& v : scopes_.back()) if (v.name == p.name) Error(p.loc, "Two parameters are called '" + p.name + "'");
        scopes_.back().push_back({p.name, p.resolved, nextSlot_++, p.loc, true});
        m.localNames.push_back({p.name, scopes_.back().back().slot, 0});
    }
    maxSlot_ = nextSlot_;
    if (cs_ && m.isCtor) {   // : base(...) / : this(...), or the base class's constructor without values
        const int ci = ClassId();
        const int target = m.ctorInit == 2 ? ci : cls_->baseClass;
        if (m.ctorInit == 1 && target < 0) Error(m.ctorInitLoc, cls_->name + " has no base class to call: delete ': base(...)'");
        if (target >= 0) {
            ClassDecl& k = prog_.classes[(std::size_t)target];
            Expr call;
            call.kind = EK::Call; call.loc = m.ctorInit ? m.ctorInitLoc : m.loc; call.name = k.name;
            for (auto& a : m.ctorArgs) call.args.push_back(std::move(a));
            m.ctorArgs.clear();
            int ctor = -1;
            bool any = false;
            for (std::size_t i = 0; i < k.methods.size(); ++i) {
                if (!k.methods[i].isCtor) continue;
                any = true;
                std::size_t need = 0;
                for (auto& p : k.methods[i].params) if (!p.def && !p.isParams) ++need;
                if (call.args.size() >= need && (call.args.size() <= k.methods[i].params.size() || (!k.methods[i].params.empty() && k.methods[i].params.back().isParams))) ctor = (int)i;
            }
            if (ctor < 0 && (any || !call.args.empty())) {
                if (m.ctorInit || any) Error(call.loc, k.name + " has no constructor that takes " + Values(call.args.size()) + (m.ctorInit ? "" : ": call one with : base(...)"));
            } else if (ctor >= 0) {
                if (&k.methods[(std::size_t)ctor] == &m) Error(call.loc, "A constructor can't call itself");
                else if (!k.methods[(std::size_t)ctor].isPublic && !k.methods[(std::size_t)ctor].isProtected && target != ci)
                    Error(call.loc, k.name + "'s constructor is private");
                else if (BindMethodArgs(call, k.methods[(std::size_t)ctor], target, SelfType(ci))) {
                    m.ctorTargetCls = target; m.ctorTarget = ctor;
                    for (auto& a : call.args) m.ctorArgs.push_back(std::move(a));
                }
            }
        }
    }
    if (cs_) MarkYields(*m.body);
    bool completes = CheckBlockBody(*m.body);
    if (completes && m.retType.kind != TK::Void && m.retType.kind != TK::Error)
        Error(m.loc, m.name + "() must return a " + TypeName(m.retType) + " on every path");
    PopScope();
    m.localCount = maxSlot_;
    method_ = nullptr;
    tparamScope_.resize(scopeMark);
    FlushLambdas();
}

// Lambdas that ended up somewhere without a Func or Action type.
void Checker::FlushLambdas() {
    for (Expr* e : pending_)
        Error(e->loc, e->type.kind == TK::MethodGroup ? "'" + e->name + "' is a method: call it with " + e->name + "(), or use it where a delegate (Action / Func) is expected"
                                                       : std::string("A lambda only works where a Func or Action is expected"));
    pending_.clear();
}

void Checker::PushScope() { scopes_.emplace_back(); }

void Checker::PopScope() {
    for (auto& v : scopes_.back())
        if (!v.used) Warning(v.loc, "'" + v.name + "' is never used, so it does nothing");
    nextSlot_ -= (int)scopes_.back().size();
    scopes_.pop_back();
}

LocalVar* Checker::FindIn(std::vector<std::vector<LocalVar>>& scopes, std::deque<LocalVar>& captures, const std::string& n) {
    for (auto s = scopes.rbegin(); s != scopes.rend(); ++s)
        for (auto& v : *s) if (v.name == n) return &v;
    for (auto& v : captures) if (v.name == n) return &v;
    return nullptr;
}

// A variable by name. Inside a lambda, one from the code around it becomes a
// capture of this lambda (and of every lambda in between).
LocalVar* Checker::FindLocal(const std::string& n) {
    if (LocalVar* v = FindIn(scopes_, captures_, n)) return v;
    if (outer_.empty()) return nullptr;
    LocalVar* v = FindAt(outer_.size() - 1, n);
    return v ? AddCapture(lambda_, captures_, *v) : nullptr;
}

LocalVar* Checker::FindAt(std::size_t level, const std::string& n) {
    Outer& o = outer_[level];
    if (LocalVar* v = FindIn(o.scopes, o.captures, n)) return v;
    if (level == 0) return nullptr;   // level 0 is the method itself
    LocalVar* v = FindAt(level - 1, n);
    return v ? AddCapture(o.lambda, o.captures, *v) : nullptr;
}

LocalVar* Checker::AddCapture(LambdaDecl* l, std::deque<LocalVar>& captures, LocalVar& from) {
    from.used = true;
    l->captureFrom.push_back(from.captured ? -1 - from.slot : from.slot);
    LocalVar c = from;
    c.slot = (int)captures.size();
    c.captured = true;
    captures.push_back(c);
    return &captures.back();
}

// Is `n` a variable here or in the code around this lambda? (Without capturing it.)
bool Checker::NameTaken(const std::string& n) {
    if (FindIn(scopes_, captures_, n)) return true;
    for (Outer& o : outer_) if (FindIn(o.scopes, o.captures, n)) return true;
    return false;
}

// The lambdas being checked use the object (its fields, methods or `this`).
void Checker::UsesSelf() {
    if (lambda_) lambda_->usesSelf = true;
    for (Outer& o : outer_) if (o.lambda) o.lambda->usesSelf = true;
}

int Checker::Declare(const std::string& n, Type t, SrcLoc loc) {
    if (NameTaken(n)) Error(loc, "'" + n + "' is already a variable here: pick another name");
    else if (FieldIndex(n) >= 0) Warning(loc, "'" + n + "' hides the field with the same name");
    scopes_.back().push_back({n, t, nextSlot_++, loc, false});
    maxSlot_ = std::max(maxSlot_, nextSlot_);
    if (method_ && !lambda_) method_->localNames.push_back({n, scopes_.back().back().slot, loc.line});
    return scopes_.back().back().slot;
}

int Checker::FieldIndex(const std::string& n) const {
    for (auto& f : cls_->fields) if (f.name == n) return cls_->fieldOffset + f.index;
    if (cs_) {   // C#: a base class's field (its index in the object)
        int g = -1;
        if (const_cast<Checker*>(this)->FindField(cls_->baseClass, n, &g)) return g;
    }
    return -1;
}

int Checker::MethodIdx(const std::string& n) const {
    for (std::size_t i = 0; i < cls_->methods.size(); ++i)
        if (!cls_->methods[i].isCtor && cls_->methods[i].name == n) return (int)i;   // constructors run through new
    return -1;
}

} // namespace checker_detail


void Check(Program& prog) {
    if (!prog.classes.empty() || prog.diags.empty()) {
        checker_detail::Checker c(prog);
        c.Run();
    }
    std::stable_sort(prog.diags.begin(), prog.diags.end(),
                     [](const ScriptDiagnostic& a, const ScriptDiagnostic& b) { return a.line < b.line; });
}

namespace {
// C#: the exception classes every script has (ECMA-334 21.5, the common exception classes), written as C# so a
// script's own exceptions derive from them like from any class. Their Message is set by the constructor; a runtime
// error a catch gets becomes one of them (Interpreter.cpp, ExceptionObject).
const char* kCSharpPrelude = R"cs(
public class Exception {
    public readonly string Message;
    public string StackTrace = "";
    public Exception() { Message = "Exception of type " + GetType().Name + " was thrown"; }
    public Exception(string message) { Message = message; }
    public override string ToString() => GetType().Name + ": " + Message;
}
public class SystemException : Exception { public SystemException() : base() {} public SystemException(string message) : base(message) {} }
public class ArgumentException : SystemException { public ArgumentException() : base() {} public ArgumentException(string message) : base(message) {} }
public class ArgumentNullException : ArgumentException { public ArgumentNullException() : base() {} public ArgumentNullException(string message) : base(message) {} }
public class ArgumentOutOfRangeException : ArgumentException { public ArgumentOutOfRangeException() : base() {} public ArgumentOutOfRangeException(string message) : base(message) {} }
public class InvalidOperationException : SystemException { public InvalidOperationException() : base() {} public InvalidOperationException(string message) : base(message) {} }
public class NotSupportedException : SystemException { public NotSupportedException() : base() {} public NotSupportedException(string message) : base(message) {} }
public class NotImplementedException : SystemException { public NotImplementedException() : base() {} public NotImplementedException(string message) : base(message) {} }
public class NullReferenceException : SystemException { public NullReferenceException() : base() {} public NullReferenceException(string message) : base(message) {} }
public class IndexOutOfRangeException : SystemException { public IndexOutOfRangeException() : base() {} public IndexOutOfRangeException(string message) : base(message) {} }
public class KeyNotFoundException : SystemException { public KeyNotFoundException() : base() {} public KeyNotFoundException(string message) : base(message) {} }
public class InvalidCastException : SystemException { public InvalidCastException() : base() {} public InvalidCastException(string message) : base(message) {} }
public class FormatException : SystemException { public FormatException() : base() {} public FormatException(string message) : base(message) {} }
public class ArithmeticException : SystemException { public ArithmeticException() : base() {} public ArithmeticException(string message) : base(message) {} }
public class DivideByZeroException : ArithmeticException { public DivideByZeroException() : base() {} public DivideByZeroException(string message) : base(message) {} }
public class OverflowException : ArithmeticException { public OverflowException() : base() {} public OverflowException(string message) : base(message) {} }
public class TimeoutException : SystemException { public TimeoutException() : base() {} public TimeoutException(string message) : base(message) {} }
)cs";

void AddCSharpPrelude(Program& p) {
    std::vector<ScriptDiagnostic> diags;
    std::vector<Token> toks = Lex(kCSharpPrelude, diags, true);
    for (Token& t : toks) t.loc = SrcLoc{0, 0};   // never a line of the script
    Program pre;
    pre.dialect = Dialect::CSharp;
    Parse(toks, pre);
    for (ClassDecl& c : pre.classes) {
        bool clash = false;
        for (const ClassDecl& u : p.classes)
            if (u.name == c.name) {
                clash = true;
                p.diags.push_back({u.loc.line, "'" + u.name + "' is one of C#'s exception classes already: derive from it with another name (class My" + u.name + " : " + u.name + ")", 0, u.loc.col});
            }
        if (clash) continue;
        c.builtin = true;
        for (MethodDecl& m : c.methods) m.called = true;
        p.classes.push_back(std::move(c));
    }
}
} // namespace

std::shared_ptr<Program> Compile(const std::string& src, Dialect dialect) {
    auto p = std::make_shared<Program>();
    p->dialect = dialect;
    p->api = dialect == Dialect::CSharp ? &EngineApi::CSharp() : &EngineApi::Get();
    std::vector<Token> toks = Lex(src, p->diags, dialect == Dialect::CSharp);
    Parse(toks, *p);
    if (dialect == Dialect::CSharp && !p->classes.empty()) AddCSharpPrelude(*p);
    Check(*p);
    if (dialect == Dialect::CSharp) {
        // The other engine's names (MonoBehaviour, Debug.Log, void Update(), [SerializeField]...) are not part of the
        // OkayEngine API: one error each, with what to use (the shared removed-name table, okay_api.md). The checker's
        // own errors on those lines would only repeat the same problem in other words, so they go.
        std::vector<ScriptDiagnostic> removed = FindRemovedApiUses(src, "csharp");
        if (!removed.empty()) {
            std::vector<ScriptDiagnostic> kept;
            for (ScriptDiagnostic& d : p->diags) {
                bool sameLine = false;
                for (const ScriptDiagnostic& r : removed) if (r.line == d.line) sameLine = true;
                if (!sameLine) kept.push_back(std::move(d));
            }
            for (ScriptDiagnostic& r : removed) kept.push_back(std::move(r));
            p->diags = std::move(kept);
            std::stable_sort(p->diags.begin(), p->diags.end(), [](const ScriptDiagnostic& a, const ScriptDiagnostic& b) {
                return a.line != b.line ? a.line < b.line : a.column < b.column;
            });
        }
    }
    return p;
}

} // namespace okay::script
