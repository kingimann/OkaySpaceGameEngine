// The C# class rules of the script checker (Dialect::CSharp; methods of class Checker, see CheckerInternal.hpp):
// a class derived from another script class (fields of the base first, virtual / override / abstract methods, base
// calls, protected members), interfaces, structs (values that are copied), static classes, and generic classes and
// methods (class Box<T>, T Pick<T>(T a, T b)) with their type arguments worked out at each use.
//
// Written from the C# language specification (ECMA-334: 15.3 class members and inheritance, 15.6.4 virtual, override
// and abstract methods, 16 structs, 18 interfaces, 15.2.3 and 15.6.1 type parameters, 12.6.3 type inference) in our
// own words and structure. Generic code is checked once with its type parameters as types of their own; each use
// replaces them by the arguments it gives. No code from any C# compiler or runtime.
#include "CheckerInternal.hpp"
#include <algorithm>
#include <functional>
#include <set>

namespace okay::script {

int Program::TypeArgsOf(const std::vector<Type>& args) {
    for (std::size_t i = 0; i < typeArgLists.size(); ++i) if (typeArgLists[i] == args) return (int)i;
    typeArgLists.push_back(args);
    return (int)typeArgLists.size() - 1;
}

int Program::ClassByName(const std::string& n) const {
    for (std::size_t i = 0; i < classes.size(); ++i) if (classes[i].name == n) return (int)i;
    return -1;
}

bool Program::IsA(int d, int b) const {
    if (d < 0 || b < 0) return false;
    for (int k = d, guard = 0; k >= 0 && guard < 256; k = classes[(std::size_t)k].baseClass, ++guard) {
        if (k == b) return true;
        for (int i : classes[(std::size_t)k].interfaces) if (i == b) return true;
    }
    return false;
}

namespace checker_detail {

namespace {
bool ObjectMember(const std::string& n, std::size_t arity) {   // what every class has from `object` (ECMA-334 8.2.3)
    return (n == "ToString" && arity == 0) || (n == "Equals" && arity == 1) || (n == "GetHashCode" && arity == 0);
}
} // namespace

int Checker::TypeParamNamed(const std::string& n) const {
    for (auto it = tparamScope_.rbegin(); it != tparamScope_.rend(); ++it)
        if (prog_.typeParams[(std::size_t)*it].name == n) return *it;
    return -1;
}

Type Checker::MemberView(const Type& t) const {
    if (t.kind == TK::TypeParam && t.id >= 0) {
        const int c = prog_.typeParams[(std::size_t)t.id].constraint;
        if (c >= 0) return Type{TK::Class, c, -1};
    }
    return t;
}

Type Checker::SelfType(int cls) {
    const ClassDecl& k = prog_.classes[(std::size_t)cls];
    if (k.typeParamIds.empty()) return Type{TK::Class, cls, -1};
    std::vector<Type> own;
    for (int id : k.typeParamIds) own.push_back(Type{TK::TypeParam, id, -1});
    return Type{TK::Class, cls, prog_.TypeArgsOf(own)};
}

Type Checker::Subst(const Type& t, int owner, const std::vector<Type>& classArgs, const std::vector<int>& methodParams,
                    const std::vector<Type>& methodArgs) {
    switch (t.kind) {
        case TK::TypeParam: {
            const Program::TypeParamInfo& p = prog_.typeParams[(std::size_t)t.id];
            if (p.ownerMethod < 0 && p.ownerClass == owner && p.position < (int)classArgs.size()) return classArgs[(std::size_t)p.position];
            for (std::size_t i = 0; i < methodParams.size() && i < methodArgs.size(); ++i)
                if (methodParams[i] == t.id) return methodArgs[i];
            return t;
        }
        case TK::Array: {
            const Type e = Subst(prog_.arrays[(std::size_t)t.id], owner, classArgs, methodParams, methodArgs);
            return prog_.ArrayOf(e);
        }
        case TK::List: case TK::Dict: case TK::Pair: {
            const Program::Generic g = prog_.generics[(std::size_t)t.id];
            const Type a = Subst(g.a, owner, classArgs, methodParams, methodArgs);
            const Type b = g.b.kind == TK::Error ? g.b : Subst(g.b, owner, classArgs, methodParams, methodArgs);
            return prog_.GenericOf(t.kind, a, b);
        }
        case TK::Func: {
            const Program::FuncSig sig = prog_.funcs[(std::size_t)t.id];
            std::vector<Type> ps;
            for (const Type& p : sig.params) ps.push_back(Subst(p, owner, classArgs, methodParams, methodArgs));
            return prog_.FuncOf(ps, Subst(sig.ret, owner, classArgs, methodParams, methodArgs));
        }
        case TK::Class: {
            if (t.args < 0) return t;
            std::vector<Type> as = prog_.typeArgLists[(std::size_t)t.args];
            for (Type& a : as) a = Subst(a, owner, classArgs, methodParams, methodArgs);
            return Type{TK::Class, t.id, prog_.TypeArgsOf(as)};
        }
        default: return t;
    }
}

std::vector<Type> Checker::ArgsAt(const Type& recv, int owner) {
    Type cur = recv;
    for (int guard = 0; cur.kind == TK::Class && cur.id != owner && guard < 64; ++guard) {
        const ClassDecl& k = prog_.classes[(std::size_t)cur.id];
        if (k.baseClass < 0) break;
        const std::vector<Type> args = cur.args >= 0 ? prog_.typeArgLists[(std::size_t)cur.args] : std::vector<Type>{};
        cur = Subst(k.baseType, cur.id, args);
    }
    if (cur.kind == TK::Class && cur.id == owner && cur.args >= 0) return prog_.typeArgLists[(std::size_t)cur.args];
    return {};
}

Type Checker::MemberType(const Type& recv, int owner, const Type& declared) {
    if (owner < 0 || prog_.classes[(std::size_t)owner].typeParamIds.empty()) return declared;
    const std::vector<Type> args = ArgsAt(recv, owner);
    if (args.empty()) return declared;
    return Subst(declared, owner, args);
}

Type Checker::GenericClassType(const TypeRef& t, int ci) {
    ClassDecl& k = prog_.classes[(std::size_t)ci];
    if (k.typeParams.size() != t.args.size()) {
        Error(t.loc, k.typeParams.empty() ? "'" + k.name + "' isn't generic: write " + k.name + " without <...>"
                                          : k.name + " takes " + std::to_string(k.typeParams.size()) + " type argument" +
                                                (k.typeParams.size() == 1 ? "" : "s") + ": " + k.name + "<" +
                                                [&] { std::string x; for (std::size_t i = 0; i < k.typeParams.size(); ++i) x += (i ? ", " : "") + k.typeParams[i]; return x; }() + ">");
        return Type{};
    }
    std::vector<Type> args;
    for (const TypeRef& a : t.args) {
        Type r = ResolveType(a, false);
        if (r.kind == TK::Error) return r;
        if (r.kind == TK::Void) { Error(a.loc, "A type argument can't be void"); return Type{}; }
        args.push_back(r);
    }
    for (std::size_t i = 0; i < k.typeParamIds.size(); ++i) {   // where T : IShape
        const int c = prog_.typeParams[(std::size_t)k.typeParamIds[i]].constraint;
        if (c >= 0 && !ClassConvertible(args[i], Type{TK::Class, c, -1}))
            Error(t.args[i].loc, TypeName(args[i]) + " can't be " + k.name + "'s " + k.typeParams[i] + ": it must be " +
                                 prog_.classes[(std::size_t)c].name);
    }
    return Type{TK::Class, ci, prog_.TypeArgsOf(args)};
}

bool Checker::ClassConvertible(const Type& from, const Type& to) const {
    if (to.kind != TK::Class) return false;
    if (from.kind == TK::TypeParam) {
        const int c = prog_.typeParams[(std::size_t)from.id].constraint;
        return c >= 0 && prog_.IsA(c, to.id);
    }
    if (from.kind != TK::Class) return false;
    if (from.id == to.id) return from.args == to.args || to.args < 0 || from.args < 0;
    return prog_.IsA(from.id, to.id);
}

FieldDecl* Checker::FindField(int cls, const std::string& name, int* globalIndex, int* owner) {
    for (int k = cls, guard = 0; k >= 0 && guard < 256; k = prog_.classes[(std::size_t)k].baseClass, ++guard) {
        ClassDecl& c = prog_.classes[(std::size_t)k];
        for (std::size_t i = 0; i < c.fields.size(); ++i)
            if (c.fields[i].name == name) {
                if (globalIndex) *globalIndex = c.fieldOffset + (int)i;
                if (owner) *owner = k;
                return &c.fields[i];
            }
    }
    return nullptr;
}

FieldDecl& Checker::FieldAt(int cls, int g) {
    for (int k = cls, guard = 0; k >= 0 && guard < 256; k = prog_.classes[(std::size_t)k].baseClass, ++guard) {
        ClassDecl& c = prog_.classes[(std::size_t)k];
        if (g >= c.fieldOffset && g < c.fieldOffset + (int)c.fields.size()) return c.fields[(std::size_t)(g - c.fieldOffset)];
    }
    return prog_.classes[(std::size_t)cls].fields[(std::size_t)g];   // (unreachable for a checked index)
}

int Checker::FindMethod(int cls, const std::string& name, int& owner) {
    for (int k = cls, guard = 0; k >= 0 && guard < 256; k = prog_.classes[(std::size_t)k].baseClass, ++guard) {
        ClassDecl& c = prog_.classes[(std::size_t)k];
        for (std::size_t i = 0; i < c.methods.size(); ++i)
            if (!c.methods[i].isCtor && c.methods[i].name == name) { owner = k; return (int)i; }
    }
    // an interface's own methods, and those of the interfaces it extends
    if (cls >= 0 && prog_.classes[(std::size_t)cls].isInterface)
        for (int i : prog_.classes[(std::size_t)cls].interfaces) {
            ClassDecl& c = prog_.classes[(std::size_t)i];
            for (std::size_t m = 0; m < c.methods.size(); ++m)
                if (c.methods[m].name == name) { owner = i; return (int)m; }
        }
    owner = -1;
    return -1;
}

int Checker::FindProp(int cls, const std::string& name, int& owner) {
    for (int k = cls, guard = 0; k >= 0 && guard < 256; k = prog_.classes[(std::size_t)k].baseClass, ++guard) {
        ClassDecl& c = prog_.classes[(std::size_t)k];
        for (std::size_t i = 0; i < c.props.size(); ++i)
            if (c.props[i].name == name) { owner = k; return (int)i; }
    }
    if (cls >= 0 && prog_.classes[(std::size_t)cls].isInterface)
        for (int i : prog_.classes[(std::size_t)cls].interfaces) {
            ClassDecl& c = prog_.classes[(std::size_t)i];
            for (std::size_t p = 0; p < c.props.size(); ++p)
                if (c.props[p].name == name) { owner = i; return (int)p; }
        }
    owner = -1;
    return -1;
}

bool Checker::CanAccess(int owner, bool isPublic, bool isProtected) const {
    if (isPublic) return true;
    const int here = (int)(cls_ - prog_.classes.data());
    if (owner == here) return true;
    // a class nested in another may use its private members, and the other way round: here every class of the file is
    // checked as a class of its own, so private stays private, but protected reaches the derived classes
    if (isProtected) return prog_.IsA(here, owner);
    return false;
}

std::string Checker::AccessError(const std::string& name, int owner, bool isProtected) const {
    const std::string& on = prog_.classes[(std::size_t)owner].name;
    if (isProtected) return "'" + name + "' is protected in " + on + ": only " + on + " and the classes derived from it can use it";
    return "'" + name + "' is private to " + on + ": make it public to use it here";
}

void Checker::AssignStaticSlots() {
    prog_.staticFields.clear();
    for (std::size_t c = 0; c < prog_.classes.size(); ++c)
        for (std::size_t i = 0; i < prog_.classes[c].fields.size(); ++i) {
            FieldDecl& f = prog_.classes[c].fields[i];
            if (f.isStatic || (cs_ && f.isConst)) {
                f.staticSlot = (int)prog_.staticFields.size();
                prog_.staticFields.emplace_back((int)c, (int)i);
            }
        }
    prog_.staticCount = (int)prog_.staticFields.size();
}

void Checker::ResolveClasses() {
    const int n = (int)prog_.classes.size();
    // type parameters first: a base list can name them (class D<T> : B<T>)
    for (int ci = 0; ci < n; ++ci) {
        ClassDecl& c = prog_.classes[(std::size_t)ci];
        c.typeParamIds.clear();
        std::set<std::string> seen;
        for (std::size_t i = 0; i < c.typeParams.size(); ++i) {
            if (!seen.insert(c.typeParams[i]).second) Error(c.loc, "'" + c.typeParams[i] + "' is a type parameter of " + c.name + " twice");
            if (ClassIndex(c.typeParams[i]) >= 0) Error(c.loc, "The type parameter '" + c.typeParams[i] + "' has the name of a class: pick another (T, TItem...)");
            prog_.typeParams.push_back({c.typeParams[i], ci, -1, (int)i, -1});
            c.typeParamIds.push_back((int)prog_.typeParams.size() - 1);
        }
    }
    // the base class and interfaces of each class
    for (int ci = 0; ci < n; ++ci) {
        ClassDecl& c = prog_.classes[(std::size_t)ci];
        cls_ = &c;
        tparamScope_ = c.typeParamIds;
        for (std::size_t bi = 0; bi < c.bases.size(); ++bi) {
            const TypeRef& b = c.bases[bi];
            if (b.name == "MonoBehaviour" || b.name == "Behaviour") continue;   // the engine's script base (Checker::Run)
            const int bc = ClassIndex(b.name);
            if (bc < 0) continue;   // reported by Run (not something a class can extend)
            Type bt = b.args.empty() ? Type{TK::Class, bc, -1} : GenericClassType(b, bc);
            if (bt.kind == TK::Error) continue;
            if (!b.args.empty() || prog_.classes[(std::size_t)bc].typeParams.empty()) {}
            else { Error(b.loc, prog_.classes[(std::size_t)bc].name + " is generic: give its type arguments, " + b.name + "<...>"); continue; }
            ClassDecl& base = prog_.classes[(std::size_t)bc];
            if (bc == ci) { Error(b.loc, c.name + " can't derive from itself"); continue; }
            if (base.isInterface) { c.interfaces.push_back(bc); continue; }
            if (c.isInterface) { Error(b.loc, "An interface can only extend interfaces: " + base.name + " is a " + (base.isStruct ? "struct" : "class")); continue; }
            if (bi > 0) { Error(b.loc, "The base class comes first after ':', then the interfaces: move " + base.name + " to the front"); continue; }
            if (c.isStruct) { Error(b.loc, "A struct can't derive from a class (structs only implement interfaces)"); continue; }
            if (base.isStruct) { Error(b.loc, base.name + " is a struct: nothing can derive from a struct"); continue; }
            if (base.isStatic) { Error(b.loc, base.name + " is a static class: nothing can derive from it"); continue; }
            if (base.isSealed) { Error(b.loc, base.name + " is sealed: nothing can derive from it"); continue; }
            if (c.isStatic) { Error(b.loc, "A static class can't derive from another class"); continue; }
            c.baseClass = bc;
            c.baseType = bt;
        }
    }
    // inheritance that goes round in a circle
    for (int ci = 0; ci < n; ++ci) {
        std::set<int> seen;
        for (int k = ci; k >= 0; k = prog_.classes[(std::size_t)k].baseClass)
            if (!seen.insert(k).second) {
                Error(prog_.classes[(std::size_t)ci].baseLoc, prog_.classes[(std::size_t)ci].name + " derives from itself through its base classes");
                prog_.classes[(std::size_t)ci].baseClass = -1;
                break;
            }
    }
    // every interface a class implements, also through its base classes and through interfaces that extend others
    std::function<void(int, std::vector<int>&, int)> addIfaces = [&](int k, std::vector<int>& out, int depth) {
        if (depth > 64) return;
        for (int i : prog_.classes[(std::size_t)k].interfaces) {
            if (std::find(out.begin(), out.end(), i) == out.end()) out.push_back(i);
            addIfaces(i, out, depth + 1);
        }
    };
    std::vector<std::vector<int>> all((std::size_t)n);
    for (int ci = 0; ci < n; ++ci) {
        for (int k = ci, g = 0; k >= 0 && g < 256; k = prog_.classes[(std::size_t)k].baseClass, ++g) addIfaces(k, all[(std::size_t)ci], 0);
        std::vector<int>& own = all[(std::size_t)ci];
        own.erase(std::remove(own.begin(), own.end(), ci), own.end());
    }
    for (int ci = 0; ci < n; ++ci) prog_.classes[(std::size_t)ci].interfaces = all[(std::size_t)ci];
    // the field layout: the base's fields first (ECMA-334 15.3.4: a derived class has every field of its bases)
    std::vector<int> state((std::size_t)n, 0);
    std::function<void(int)> layout = [&](int ci) {
        if (state[(std::size_t)ci] == 2 || state[(std::size_t)ci] == 1) return;
        state[(std::size_t)ci] = 1;
        ClassDecl& c = prog_.classes[(std::size_t)ci];
        c.fieldOffset = 0;
        if (c.baseClass >= 0) { layout(c.baseClass); c.fieldOffset = prog_.classes[(std::size_t)c.baseClass].fieldCount; }
        c.fieldCount = c.fieldOffset + (int)c.fields.size();
        state[(std::size_t)ci] = 2;
    };
    for (int ci = 0; ci < n; ++ci) layout(ci);
    // where T : ... (constraints), now that every class is known
    for (int ci = 0; ci < n; ++ci) {
        ClassDecl& c = prog_.classes[(std::size_t)ci];
        cls_ = &c;
        tparamScope_ = c.typeParamIds;
        for (auto& [tp, what] : c.constraints) {
            int id = -1;
            for (int x : c.typeParamIds) if (prog_.typeParams[(std::size_t)x].name == tp) id = x;
            bool forMethod = false;
            if (id < 0) for (const MethodDecl& m : c.methods) for (const std::string& mt : m.typeParams) if (mt == tp) forMethod = true;
            if (id < 0 && !forMethod) { Error(what.loc, "'" + tp + "' isn't a type parameter here"); continue; }
            if (what.name == "class" || what.name == "struct" || what.name == "new()") continue;   // nothing to check here
            if (forMethod) continue;   // the method's own (DeclareMembers)
            const int k = ClassIndex(what.name);
            if (k < 0) { Error(what.loc, "where " + tp + " : needs one of the script's classes or interfaces, not '" + what.name + "'"); continue; }
            prog_.typeParams[(std::size_t)id].constraint = k;
        }
    }
    // class-level rules
    for (int ci = 0; ci < n; ++ci) {
        ClassDecl& c = prog_.classes[(std::size_t)ci];
        for (FieldDecl& f : c.fields) {
            if (c.isStatic && !f.isStatic && !f.isConst) Error(f.loc, c.name + " is a static class, so '" + f.name + "' must be static too");
            if (c.isStruct && f.init && !f.isStatic && !f.isConst) Error(f.init->loc, "A struct's field can't have a starting value: set it in a constructor");
        }
        for (MethodDecl& m : c.methods) {
            if (c.isStatic && !m.isStatic) Error(m.loc, c.name + " is a static class, so " + (m.isCtor ? "it can't have a constructor" : m.name + "() must be static too"));
            if (m.isAbstract && !c.isAbstract && !c.isInterface) Error(m.loc, m.name + " is abstract, so " + c.name + " must be abstract too: abstract class " + c.name);
            if (m.isAbstract && m.isStatic) Error(m.loc, "A static method can't be abstract");
            if ((m.isVirtual || m.isOverride || m.isAbstract) && c.isStruct) Error(m.loc, "A struct's methods can't be virtual, abstract or override (nothing derives from a struct)");
            if (m.isVirtual && m.isOverride) Error(m.loc, "override is already virtual: delete virtual");
            if ((m.isVirtual || m.isAbstract || m.isOverride) && !m.isPublic && !m.isProtected && !c.isInterface)
                Error(m.loc, "A virtual or abstract method can't be private: make it public or protected");
            if (m.isCtor && c.isStruct && m.params.empty()) Error(m.loc, "A struct can't have a constructor without parameters (its fields already start at their defaults)");
            if (m.isCtor && c.isInterface) Error(m.loc, "An interface can't have a constructor");
        }
    }
    cls_ = &prog_.classes[(std::size_t)prog_.component];
    tparamScope_.clear();
}

void Checker::CheckOverrides() {
    const int n = (int)prog_.classes.size();
    prog_.vtables.assign((std::size_t)n, {});
    std::vector<int> done((std::size_t)n, 0);
    std::function<void(int)> build = [&](int ci) {
        if (done[(std::size_t)ci]) return;
        done[(std::size_t)ci] = 1;
        ClassDecl& c = prog_.classes[(std::size_t)ci];
        cls_ = &c;
        auto& vt = prog_.vtables[(std::size_t)ci];
        if (c.baseClass >= 0) { build(c.baseClass); vt = prog_.vtables[(std::size_t)c.baseClass]; cls_ = &c; }
        for (std::size_t i = 0; i < c.methods.size(); ++i) {
            MethodDecl& m = c.methods[i];
            m.ownerName = c.name;
            if (m.isCtor || m.isStatic) continue;
            m.vkey = m.name + "/" + std::to_string(m.params.size());
            auto it = vt.find(m.vkey);
            if (m.isOverride) {
                if (it == vt.end()) {
                    if (!ObjectMember(m.name, m.params.size()))
                        Error(m.loc, m.name + "() overrides nothing: " + (c.baseClass >= 0 ? prog_.classes[(std::size_t)c.baseClass].name + " has no virtual " + m.name + "()" : c.name + " has no base class"));
                } else {
                    const MethodDecl& b = prog_.classes[(std::size_t)it->second.first].methods[(std::size_t)it->second.second];
                    if (!b.isVirtual && !b.isAbstract && !b.isOverride)
                        Error(m.loc, m.name + "() can't override " + prog_.classes[(std::size_t)it->second.first].name + "." + m.name + "(): it isn't virtual or abstract");
                    else if (b.isSealed) Error(m.loc, m.name + "() can't override a sealed method");
                    else if (m.retType != b.retType && m.retType.kind != TK::Error && b.retType.kind != TK::Error)
                        Error(m.loc, m.name + "() must return " + TypeName(b.retType) + ", like the method it overrides");
                    else {
                        for (std::size_t p = 0; p < m.params.size() && p < b.params.size(); ++p)
                            if (m.params[p].resolved != b.params[p].resolved && m.params[p].resolved.kind != TK::Error)
                                Error(m.params[p].loc, "The parameter '" + m.params[p].name + "' must be " + TypeName(b.params[p].resolved) + ", like in the method it overrides");
                    }
                }
            } else if (it != vt.end() && !c.isInterface) {
                const MethodDecl& b = prog_.classes[(std::size_t)it->second.first].methods[(std::size_t)it->second.second];
                if (b.isVirtual || b.isAbstract || b.isOverride)
                    Warning(m.loc, m.name + "() hides the virtual " + prog_.classes[(std::size_t)it->second.first].name + "." + m.name +
                                   "(): write override to replace it for every " + prog_.classes[(std::size_t)it->second.first].name);
            }
            vt[m.vkey] = {ci, (int)i};
        }
    };
    for (int ci = 0; ci < n; ++ci) build(ci);
    // a class that isn't abstract has code for every abstract method and every interface member
    for (int ci = 0; ci < n; ++ci) {
        ClassDecl& c = prog_.classes[(std::size_t)ci];
        if (c.isAbstract || c.isInterface) continue;
        cls_ = &c;
        for (auto& [key, at] : prog_.vtables[(std::size_t)ci]) {
            const MethodDecl& m = prog_.classes[(std::size_t)at.first].methods[(std::size_t)at.second];
            if (m.isAbstract)
                Error(c.loc, c.name + " must override the abstract " + prog_.classes[(std::size_t)at.first].name + "." +
                             (m.name.rfind("get_", 0) == 0 || m.name.rfind("set_", 0) == 0 ? m.name.substr(4) : m.name + "()") +
                             " (or be abstract itself)");
        }
        for (int i : c.interfaces) {
            const ClassDecl& ifc = prog_.classes[(std::size_t)i];
            for (const MethodDecl& m : ifc.methods) {
                if (m.isStatic) continue;
                const bool accessor = m.name.rfind("get_", 0) == 0 || m.name.rfind("set_", 0) == 0;
                const std::string key = m.name + "/" + std::to_string(m.params.size());
                auto it = prog_.vtables[(std::size_t)ci].find(key);
                bool ok = it != prog_.vtables[(std::size_t)ci].end() &&
                          prog_.classes[(std::size_t)it->second.first].methods[(std::size_t)it->second.second].isPublic;
                if (!ok && accessor) {   // an interface property may be a plain field or auto-property of the class
                    if (FieldDecl* f = FindField(ci, m.name.substr(4)); f && f->isPublic && !f->isStatic)
                        ok = m.name[0] == 'g' || !f->isReadonly;
                }
                if (!ok)
                    Error(c.loc, c.name + " must have a public " + (accessor ? m.name.substr(4) + (m.name[0] == 'g' ? " (get)" : " (set)") : m.name + "()") +
                                 " to implement " + ifc.name);
            }
        }
    }
    cls_ = &prog_.classes[(std::size_t)prog_.component];
}

// A call of a script method: type arguments (written or worked out from the values), named and default values,
// params, out / ref.
bool Checker::BindMethodArgs(Expr& e, MethodDecl& m, int owner, const Type& recv) {
    const std::vector<Type> classArgs = owner >= 0 && recv.kind == TK::Class ? ArgsAt(recv, owner) : std::vector<Type>{};
    // 1. put the values where their parameters are: named ones by name, the rest in order
    std::vector<ExprPtr> placed(m.params.size());
    std::vector<ExprPtr> extra;   // the rest of a params call
    bool named = false;
    std::size_t pos = 0;
    for (auto& a : e.args) {
        if (!a->argName.empty()) {
            named = true;
            std::size_t pi = 0;
            for (; pi < m.params.size(); ++pi) if (m.params[pi].name == a->argName) break;
            if (pi == m.params.size()) {
                CheckExpr(*a);
                std::vector<std::string> opts;
                for (auto& p : m.params) opts.push_back(p.name);
                Error(a->argNameLoc.line > 0 ? a->argNameLoc : a->loc, m.name + "() has no parameter called '" + a->argName + "'" + Suggest(a->argName, opts));
                return false;
            }
            if (placed[pi]) { CheckExpr(*a); Error(a->loc, "'" + a->argName + "' is given twice"); return false; }
            placed[pi] = std::move(a);
            continue;
        }
        if (named) { CheckExpr(*a); Error(a->loc, "After a named value (name: value) every value must be named"); return false; }
        if (pos < m.params.size() && !(m.params[pos].isParams)) { placed[pos++] = std::move(a); continue; }
        if (pos < m.params.size() && m.params[pos].isParams) { extra.push_back(std::move(a)); continue; }
        CheckExpr(*a);
        Error(e.loc, m.name + "() takes " + Values(m.params.size()) + ", not " + std::to_string(e.args.size()));
        return false;
    }
    e.args.clear();
    // 2. the values themselves (lambdas wait until their parameter's type is known)
    for (auto& a : placed) if (a && a->kind != EK::Lambda && !a->outDecl) CheckExpr(*a);
    for (auto& a : extra) if (a->kind != EK::Lambda) CheckExpr(*a);
    // 3. a generic method's type arguments: written, or worked out from the values
    std::vector<Type> margs;
    if (!m.typeParamIds.empty()) {
        if (!e.typeArgs.empty()) {
            if (e.typeArgs.size() != m.typeParamIds.size()) {
                Error(e.loc, m.name + " takes " + std::to_string(m.typeParamIds.size()) + " type argument" + (m.typeParamIds.size() == 1 ? "" : "s"));
                return false;
            }
            for (const TypeRef& t : e.typeArgs) { margs.push_back(ResolveType(t, false)); if (margs.back().kind == TK::Error) return false; }
        } else {
            margs.assign(m.typeParamIds.size(), Type{});
            std::function<void(const Type&, const Type&)> unify = [&](const Type& p, const Type& a) {
                if (a.kind == TK::Error || a.kind == TK::Null || a.kind == TK::Lambda || a.kind == TK::MethodGroup) return;
                if (p.kind == TK::TypeParam) {
                    for (std::size_t i = 0; i < m.typeParamIds.size(); ++i)
                        if (m.typeParamIds[i] == p.id) {
                            if (margs[i].kind == TK::Error) margs[i] = a;
                            else if (margs[i].kind == TK::Int && a.kind == TK::Float) margs[i] = a;   // 1 and 2.5 make float
                        }
                    return;
                }
                if (p.kind == TK::Array && a.kind == TK::Array) { unify(prog_.arrays[(std::size_t)p.id], prog_.arrays[(std::size_t)a.id]); return; }
                if ((p.kind == TK::List || p.kind == TK::Dict || p.kind == TK::Pair) && a.kind == p.kind) {
                    const Program::Generic pg = prog_.generics[(std::size_t)p.id], ag = prog_.generics[(std::size_t)a.id];
                    unify(pg.a, ag.a);
                    if (pg.b.kind != TK::Error) unify(pg.b, ag.b);
                    return;
                }
                if (p.kind == TK::Func && a.kind == TK::Func) {
                    const Program::FuncSig ps = prog_.funcs[(std::size_t)p.id], as = prog_.funcs[(std::size_t)a.id];
                    for (std::size_t i = 0; i < ps.params.size() && i < as.params.size(); ++i) unify(ps.params[i], as.params[i]);
                    unify(ps.ret, as.ret);
                    return;
                }
                if (p.kind == TK::Class && a.kind == TK::Class && p.args >= 0) {
                    const std::vector<Type> pa = prog_.typeArgLists[(std::size_t)p.args];
                    const std::vector<Type> aa = ArgsAt(a, p.id);
                    for (std::size_t i = 0; i < pa.size() && i < aa.size(); ++i) unify(pa[i], aa[i]);
                }
            };
            for (std::size_t i = 0; i < placed.size(); ++i)
                if (placed[i] && placed[i]->kind != EK::Lambda) unify(Subst(m.params[i].resolved, owner, classArgs), placed[i]->type);
            for (auto& a : extra)
                if (m.params.back().resolved.kind == TK::Array) unify(prog_.arrays[(std::size_t)m.params.back().resolved.id], a->type);
            // a lambda's result can fix the last ones: Map(xs, x => x.name)
            for (std::size_t i = 0; i < placed.size(); ++i) {
                if (!placed[i] || placed[i]->kind != EK::Lambda) continue;
                std::vector<Type> known = margs;   // the ones not worked out yet stay type parameters
                for (std::size_t k = 0; k < known.size(); ++k) if (known[k].kind == TK::Error) known[k] = Type{TK::TypeParam, m.typeParamIds[k], -1};
                const Type pt = Subst(m.params[i].resolved, owner, classArgs, m.typeParamIds, known);
                if (pt.kind != TK::Func) continue;
                const Program::FuncSig sig = prog_.funcs[(std::size_t)pt.id];
                bool paramsKnown = true;
                std::function<bool(const Type&)> open = [&](const Type& t) -> bool {
                    if (t.kind == TK::TypeParam) return std::find(m.typeParamIds.begin(), m.typeParamIds.end(), t.id) != m.typeParamIds.end();
                    return false;
                };
                for (const Type& p : sig.params) if (open(p)) paramsKnown = false;
                if (!paramsKnown || !open(sig.ret)) continue;
                CheckExpr(*placed[i]);
                const Type f = InferLambda(*placed[i], sig.params, m.name + "()");
                if (f.kind == TK::Func) unify(sig.ret, prog_.funcs[(std::size_t)f.id].ret);
            }
            for (std::size_t i = 0; i < margs.size(); ++i)
                if (margs[i].kind == TK::Error) {
                    Error(e.loc, "Can't tell what " + m.typeParams[i] + " is for " + m.name + "(): write it, " + m.name + "<type>(...)");
                    for (auto& a : placed) if (a && a->kind == EK::Lambda && a->type.kind == TK::Error) { CheckExpr(*a); Unpend(*a); }
                    return false;
                }
        }
        e.targs = prog_.TypeArgsOf(margs);
    }
    auto ptype = [&](std::size_t i) { return Subst(m.params[i].resolved, owner, classArgs, m.typeParamIds, margs); };
    // 4. check each value against its parameter; missing ones take their default
    for (std::size_t i = 0; i < m.params.size(); ++i) {
        Param& p = m.params[i];
        const Type pt = ptype(i);
        if (p.isParams) {
            if (placed[i] && extra.empty() && Convertible(placed[i]->type, pt) && placed[i]->type.kind != TK::Null) {   // an array given as it is
                if (placed[i]->kind == EK::Lambda) CheckExpr(*placed[i]);
                Expect(*placed[i], pt, "'" + p.name + "'");
                e.args.push_back(std::move(placed[i]));
                continue;
            }
            auto arr = std::make_unique<Expr>();   // the rest of the values become a new array
            arr->kind = EK::NewArray; arr->loc = e.loc; arr->hasInit = true;
            if (placed[i]) arr->args.push_back(std::move(placed[i]));
            for (auto& x : extra) arr->args.push_back(std::move(x));
            const Type elem = pt.kind == TK::Array ? prog_.arrays[(std::size_t)pt.id] : Type{};
            for (auto& x : arr->args) { if (x->kind == EK::Lambda) CheckExpr(*x); Expect(*x, elem, "A value of '" + p.name + "'"); }
            arr->type = pt;
            arr->bind = Bind::None;
            e.args.push_back(std::move(arr));
            continue;
        }
        if (!placed[i]) {
            if (!p.def) {
                Error(e.loc, m.name + "() needs a value for '" + p.name + "'" + (named ? "" : ": it takes " + Values(m.params.size()) + ", not " + std::to_string(i)));
                return false;
            }
            auto d = std::make_unique<Expr>();   // the parameter's default, worked out when it was declared
            d->kind = EK::Call; d->loc = e.loc; d->bind = Bind::ConstValue; d->type = pt;
            if (auto* x = std::get_if<std::int32_t>(&p.defValue)) d->ival = *x;
            else if (auto* f = std::get_if<float>(&p.defValue)) d->fval = *f;
            else if (auto* s = std::get_if<std::string>(&p.defValue)) d->sval = *s;
            else if (auto* b = std::get_if<bool>(&p.defValue)) d->bval = *b;
            else d->member = 1;   // null / default
            e.args.push_back(std::move(d));
            continue;
        }
        Expr& a = *placed[i];
        if (p.isOut || p.isRef || a.isOut || a.isRef) {
            const char* word = p.isOut ? "out" : "ref";
            if ((p.isOut && !a.isOut) || (p.isRef && !a.isRef)) { if (!a.outDecl) {} Error(a.loc, "'" + p.name + "' is " + Article(word) + " parameter: write " + word + " before the value (" + word + " x)"); return false; }
            if ((!p.isOut && a.isOut) || (!p.isRef && a.isRef)) { Error(a.loc, "'" + p.name + "' isn't " + Article(a.isOut ? "out" : "ref") + " parameter: delete '" + (a.isOut ? "out" : "ref") + "'"); return false; }
            if (a.outDecl) {   // out var x / out int x: a new variable
                const bool isVar = a.typeArg.name == "var" && a.typeArg.rank == 0;
                Type dt = isVar ? pt : ResolveType(a.typeArg, false);
                if (dt.kind != TK::Error && pt.kind != TK::Error && dt != pt) Error(a.loc, "out " + TypeName(dt) + " " + a.name + " doesn't fit: '" + p.name + "' is " + TypeName(pt));
                a.slot = Declare(a.name == "_" ? "_" + std::to_string(a.loc.line) + "_" + std::to_string(a.loc.col) : a.name, dt, a.loc);
                if (a.name == "_") scopes_.back().back().used = true;
                a.bind = Bind::Local;
                a.type = dt;
            } else {
                if (a.type.kind == TK::Error) return false;
                if (a.prop >= 0) { Error(a.loc, std::string(word) + " needs a variable or a field, not a property with code"); return false; }
                if (a.kind != EK::Name && a.kind != EK::Member && a.kind != EK::Index) { Error(a.loc, std::string(word) + " needs a variable, a field or an item"); return false; }
                if (!Assignable(a)) return false;
                if (a.type != pt && pt.kind != TK::Error) { Error(a.loc, std::string(word) + " needs a variable of type " + TypeName(pt) + " here, not " + TypeName(a.type)); return false; }
                if (a.bind == Bind::Local || a.bind == Bind::Captured) if (LocalVar* v = FindLocal(a.name)) v->used = true;
            }
            m.hasOutParams = true;
            e.args.push_back(std::move(placed[i]));
            continue;
        }
        if (a.kind == EK::Lambda && a.type.kind != TK::Func) CheckExpr(a);
        Expect(a, pt, "'" + p.name + "'");
        e.args.push_back(std::move(placed[i]));
    }
    return true;
}

} // namespace checker_detail

} // namespace okay::script
