// The type checker (ISO/IEC 9899 and 14882 constraints): class Checker and typecheckTu.
// Moved out of parser.cpp unchanged (docs/engine/modularization_plan.md, batch T1).
#include "ast.hpp"
#include <algorithm>

namespace okaycc {
namespace compiler {
struct ET {
    SharedType type;
    bool lvalue = false;
    bool mod = false;
    bool nullc = false;
    bool bad = false;
    bool xvalue = false;  // the result of a call returning T&& (std::move): an rvalue for overloads
    bool nullptrLit = false;  // the literal nullptr (still the integer 0 here; deduced as a pointer)
    int line = 1;
    int col = 1;
};

struct Pos2 {
    int line = 1;
    int col = 1;
    std::string file;
};

class Checker {
public:
    explicit Checker(Diagnostics& diags) : diags_(diags) {}

    void check(Tu& tu) {
        tu_ = &tu;
        scopes_.emplace_back();
        // Declare every function first, so a call may come before the definition (class members).
        for (auto& d : tu.decls)
            if (d) declareTop(*d);
        // The decltype expressions of the partial specializations chosen ([temp.spec.partial.match]
        // p2): one that has no type is a substitution failure, and the next round chooses again.
        runSpecChecks(0);
        resolveMemberDecltypes();
        // Inline functions with a deduced return type (auto, decltype(auto); template instances are
        // inline) are checked first, so their callers see the type (std::visit(f, v).c_str()).
        for (std::size_t k = 0; k < tu.decls.size(); ++k)
            if (tu.decls[k]) checkEarly(*tu.decls[k]);
        // (by index: an instance made on demand, makeInstanceNow, is added at the end while this runs)
        std::vector<Decl*> waiting;
        std::vector<Decl*> closureWait;  // functions waiting for a lambda's call (closuresReady)
        std::set<Decl*> done;
        for (std::size_t next = 0; next < tu.decls.size();) {
            for (; next < tu.decls.size(); ++next) {
                Decl* d = tu.decls[next].get();
                if (!d) continue;
                if (early_.count(d)) continue;
                if (d->function && d->fromInstance && !(tu.explicitInst.count(d->methodTag))) {
                    waiting.push_back(d);
                    continue;
                }
                if (d->function && d->fromInstance) done.insert(d);  // (an explicit instantiation's member)
                if (d->function && d->body && d->type && takesClosure(*d->type) && !closuresReady(*d->type)) {
                    // std::sort<It, closure> made before the function whose lambda the closure is
                    // (a lambda inside a lambda of a function template's instance): checked once
                    // that lambda has been, below, so its call is known.
                    closureWait.push_back(d);
                    continue;
                }
                if (d->function) checkFunction(*d);
                else checkVar(*d);
            }
            while (!deferredAuto_.empty()) {  // (not called in this file)
                Decl* d = deferredAuto_.begin()->second;
                deferredAuto_.erase(deferredAuto_.begin());
                checkFunction(*d);
            }
            // Members of class template instances: checked once something refers to them (their own
            // bodies may refer to more), the others are dropped ([temp.inst] p4). Functions that wait
            // for a lambda (closureWait) are checked once it is ready, and any left at the end as
            // they are; each may use more members, so both go on until nothing changes.
            // The dynamic initializers' function (finishDynamicInits), checked here so the members
            // and instances it uses are checked and kept like any function's.
            if (next >= tu.decls.size()) finishDynamicInits(tu);
            for (bool any = true; any;) {
                any = false;
                for (bool more = true; more;) {
                    more = false;
                    for (std::size_t w = 0; w < waiting.size(); ++w) {
                        Decl* d = waiting[w];
                        if (done.count(d)) continue;
                        if (!usedFns_.count(d->name) && !(d->asmName.size() && usedFns_.count(d->asmName))) continue;
                        done.insert(d);
                        checkFunction(*d);
                        more = true;
                    }
                }
                for (std::size_t w = 0; w < closureWait.size(); ++w) {
                    if (!closuresReady(*closureWait[w]->type)) continue;
                    Decl* d = closureWait[w];
                    closureWait.erase(closureWait.begin() + static_cast<std::ptrdiff_t>(w));
                    checkFunction(*d);
                    any = true;
                    break;
                }
                if (!any && next >= tu.decls.size() && !closureWait.empty()) {
                    // (any still waiting: checked as they are, for their messages)
                    std::vector<Decl*> rest = std::move(closureWait);
                    closureWait.clear();
                    for (Decl* d : rest) checkFunction(*d);
                    any = true;
                }
            }
        }
        finishDynamicInits(tu);
        placeDynamicInits(tu);
        std::vector<std::unique_ptr<Decl>> kept;
        for (auto& d : tu.decls)
            if (d && (!d->fromInstance || done.count(d.get()))) kept.push_back(std::move(d));
        tu.decls = std::move(kept);
        for (auto& d : lambdaDecls_) tu.decls.push_back(std::move(d));
        lambdaDecls_.clear();
        for (auto& d : tiDecls_) tu.decls.push_back(std::move(d));  // type_info objects typeid made
        tiDecls_.clear();
        scopes_.pop_back();
    }

private:
    // A data member whose type is written with decltype (Table *table; with using Table =
    // decltype(Runtime::builtins)): the type is worked out once, from the class's namespace, before
    // any member access needs it ([dcl.type.decltype]). One that has no type yet stays as it is.
    void resolveMemberDecltypes() {
        for (auto& cs : canonStructs()) {
            if (!cs.second) continue;
            for (Param& f : cs.second->params) {
                if (!f.mangled.empty() || !f.type || f.type->kind == Type::Kind::Function || !hasDecltype(f.type.get()))
                    continue;
                auto t = cloneType(*f.type);
                const std::string savedNs = inNs_;
                inNs_ = outerScope(cs.first);
                ++quiet_;
                if (resolveDecltype(t)) f.type = std::move(t);
                --quiet_;
                inNs_ = savedNs;
            }
        }
    }
    // Declared before anything is checked (check), or when made on demand (makeInstanceNow).
    void declareTop(Decl& d) {
        if (d.function && d.type) addFunction(d);
        else if (!d.vt.empty() && d.type) add(d.name, cloneType(*d.type), false, d.line, d.col);
        for (const std::string& sym : d.vt) usedFns_.insert(sym);  // a vtable uses its slots
        if (d.name.compare(0, 4, "_ZTI") == 0 || d.name.compare(0, 4, "_ZTS") == 0)
            tiDone_.insert(d.name);  // the parser's (for vtables)
    }
    // An inline function with a deduced return type is checked before the others (check); one that
    // takes a lambda is checked at its first call (deferredAuto_).
    void checkEarly(Decl& d) {
        if (early_.count(&d)) return;
        if (d.function && !d.fromInstance && d.body && d.type && isAutoRet(d.type->inner.get()) && d.isInline) {
            early_.insert(&d);
            // One that takes a lambda (a closure parameter, F &&f) is checked when its first
            // call is, after the lambda: f() needs the lambda's own function.
            if (takesClosure(*d.type)) deferredAuto_[d.name] = &d;
            else checkFunction(d);
        } else if (d.function && d.body && d.type && hasDecltype(d.type->inner.get()) && takesClosure(*d.type)) {
            early_.insert(&d);  // -> decltype(f()) with f a lambda: the same
            deferredAuto_[d.name] = &d;
        }
    }
    std::set<Decl*> early_;  // checked by checkEarly, not again in order
    // The decltype checks of partial specializations from 'from' on; false when one has no type
    // (a new round is asked for).
    bool runSpecChecks(std::size_t from) {
        bool ok = true;
        for (std::size_t i = from; i < specChecks().size(); ++i) {
            std::vector<Expr*> xs;
            for (auto& x : specChecks()[i].exprs)
                if (x) xs.push_back(x.get());
            const std::string key = specChecks()[i].key;
            bool failed = false;
            for (Expr* x : xs) {
                ++quiet_;
                ET r = checkExpr(*x);
                --quiet_;
                memo_.clear();
                if (r.bad) failed = true;
            }
            if (failed && sfinaeFailed().insert(key).second) {
                instDirty() = true;
                ok = false;
            }
        }
        return ok;
    }
    // A function template instance asked for while the file is checked: made now (instantiateNow),
    // declared, and checked at once when its return type is deduced, as check does with the ones
    // a round begins with. False: it is left to a new round (the caller sets instDirty).
    bool makeInstanceNow(const std::string& tmpl, const std::string& name, const std::vector<TArg>& args) {
        if (!instantiateNow() || !tu_) return false;
        InstReq r;
        r.tmpl = tmpl;
        r.name = name;
        r.args = cloneArgs(args);
        const std::size_t mark = tu_->decls.size();
        const std::size_t specMark = specChecks().size();
        if (!instantiateNow()(*tu_, r)) return false;
        bool ok = true;
        auto savedMemo = std::move(memo_);
        memo_.clear();
        const std::string savedFile = file_;
        inFileScope([&] {
            for (std::size_t k = mark; k < tu_->decls.size(); ++k)
                if (tu_->decls[k]) declareTop(*tu_->decls[k]);
            if (!runSpecChecks(specMark)) {
                ok = false;
                return;
            }
            for (std::size_t k = mark; k < tu_->decls.size(); ++k)
                if (tu_->decls[k]) checkEarly(*tu_->decls[k]);
        });
        file_ = savedFile;
        memo_ = std::move(savedMemo);
        return ok;
    }

    struct Sym {
        SharedType type;  // shared with the results that name it (lookup)
        bool func = false;
        const Expr* constInit = nullptr;  // a const scalar local's constant initializer (captureName)
    };

    Diagnostics& diags_;
    std::string file_;
    std::vector<std::map<std::string, Sym>> scopes_;
    int loops_ = 0;
    int switches_ = 0;
    const Type* ret_ = nullptr;
    const Type* method_ = nullptr;
    std::string inNs_;
    // The scope around 'sc' (N::C is in N). A class template instance's tag and a function
    // template instance's name are not qualified: they are in the namespace of their template
    // (instNamespaces), so std::variant<..>'s members find std::variant_npos.
    static std::string outerScope(const std::string& sc) {
        int depth = 0;
        for (std::size_t k = sc.size(); k-- > 1;) {
            if (sc[k] == '>') ++depth;
            else if (sc[k] == '<') --depth;
            else if (depth == 0 && sc[k] == ':' && sc[k - 1] == ':') return sc.substr(0, k - 1);
        }
        auto it = instNamespaces().find(sc);
        return it == instNamespaces().end() ? std::string() : it->second;
    }

    int quiet_ = 0;  // above 0: a probing check that must not report
    void err(int line, int col, const std::string& msg) {
        if (quiet_ > 0) return;
        diags_.error(file_.empty() ? "t.c" : file_, line, col, msg + (std::getenv("OKDBG") && curFn_ ? " [in " + curFn_->name + " at line " + std::to_string(stmtLine_) + "]" : std::string()));
    }

    std::unique_ptr<Type> prim(Type::Kind k) {
        auto t = std::make_unique<Type>();
        t->kind = k;
        return t;
    }
    std::unique_ptr<Type> ptrTo(std::unique_ptr<Type> inner) {
        auto t = prim(Type::Kind::Pointer);
        t->inner = std::move(inner);
        return t;
    }

    ET bad(int line, int col) {
        ET e;
        e.type = prim(Type::Kind::Int);
        e.bad = true;
        e.line = line;
        e.col = col;
        return e;
    }

    void add(const std::string& name, std::unique_ptr<Type> type, bool func, int line, int col) {
        if (name.empty()) return;
        auto& sc = scopes_.back();
        auto it = sc.find(name);
        if (it != sc.end()) {
            if (func && it->second.func && it->second.type && type && sameType(*it->second.type, *type)) {
                // A later declaration (or the definition) adds default arguments to the parameters
                // that had none ([dcl.fct.default] p4): static bool f(.., T *w); then
                // static bool f(.., T *w = nullptr) {..} and a call without w.
                bool more = false;
                for (std::size_t i = 0; i < it->second.type->params.size() && i < type->params.size(); ++i)
                    if (!it->second.type->params[i].defArg && type->params[i].defArg) more = true;
                if (more) {
                    Type* old = it->second.type.mut();
                    for (std::size_t i = 0; i < old->params.size() && i < type->params.size(); ++i)
                        if (!old->params[i].defArg && type->params[i].defArg)
                            old->params[i].defArg = cloneExpr(*type->params[i].defArg);
                }
                return;
            }
            if (func && it->second.func && it->second.type && hasDecltype(it->second.type.get())) {
                it->second.type = std::move(type);  // its return type is now worked out (checkFunction)
                return;
            }
            // A file-scope variable declared (extern, or a static data member in its class) and then
            // defined: the same object ([basic.def]).
            // extern const char *const k[]; and then the definition with its length: the array type
            // is completed ([basic.types.general] p6), so sizeof(k) after it has the length.
            if (!func && !it->second.func && scopes_.size() == 1 && it->second.type && type &&
                it->second.type->kind == Type::Kind::Array && type->kind == Type::Kind::Array &&
                (it->second.type->unsized || !it->second.type->bound) && type->bound && !type->unsized &&
                it->second.type->inner && type->inner && sameType(*it->second.type->inner, *type->inner)) {
                it->second.type = std::move(type);
                return;
            }
            if (!func && !it->second.func && scopes_.size() == 1 && it->second.type && type &&
                sameType(*it->second.type, *type))
                return;
            err(line, col, "redefined '" + name + "'");
            return;
        }
        Sym s;
        s.type = std::move(type);
        s.func = func;
        sc.emplace(name, std::move(s));
    }

    std::set<std::string> usedFns_;  // functions some checked code refers to
    // auto locals whose initializer has no type until the file is read again with new instances
    // (deduceAuto): until then a use has no type either.
    std::set<std::string> pendingAuto_;
    std::map<std::string, Decl *> slAuto_;  // globals of "static auto x = e;" locals, typed by slauto:
    ET lookup(const std::string& name, int line, int col, bool quiet = false) {
        if (!pendingAuto_.empty() && instDirty() && pendingAuto_.count(name)) return bad(line, col);
        if (!deferredAuto_.empty()) {
            auto da = deferredAuto_.find(name);
            if (da != deferredAuto_.end()) {
                Decl* d = da->second;
                deferredAuto_.erase(da);
                checkFunctionNow(*d);
            }
        }
        for (int i = static_cast<int>(scopes_.size()) - 1; i >= 0; --i) {
            auto it = scopes_[static_cast<std::size_t>(i)].find(name);
            if (it == scopes_[static_cast<std::size_t>(i)].end() || !it->second.type) continue;
            if (it->second.func) usedFns_.insert(name);
            ET e;
            // An object of a finished class: its name (members through canonOf), not a full copy.
            if (finishedClassCopy(*it->second.type)) e.type = classByName(*it->second.type);
            else e.type = it->second.type;  // shared (SharedType)
            e.line = line;
            e.col = col;
            if (e.type->kind == Type::Kind::Reference && e.type->inner) {
                e.type = finishedClassCopy(*e.type->inner) ? classByName(*e.type->inner) : cloneType(*e.type->inner);
                e.lvalue = true;
                e.mod = true;
                return e;
            }
            if (e.type->kind == Type::Kind::Function) {
                e.lvalue = false;
                e.mod = false;
            } else if (e.type->kind == Type::Kind::Array) {
                e.lvalue = true;
                e.mod = false;
            } else if (e.type->kind == Type::Kind::Struct) {
                e.lvalue = true;
                e.mod = true;
            } else {
                e.lvalue = true;
                e.mod = true;
            }
            return e;
        }
        if (!quiet) err(line, col, "undeclared identifier '" + name + "'");
        return bad(line, col);
    }

    ET decay(ET e) {
        if (!e.type) return e;
        if (e.type->kind == Type::Kind::Array && e.type->inner) {
            e.type = ptrTo(std::move(e.type.mut()->inner));
            e.lvalue = false;
            e.mod = false;
        } else if (e.type->kind == Type::Kind::Function) {
            e.type = ptrTo(std::move(e.type));
            e.lvalue = false;
            e.mod = false;
        }
        return e;
    }

    bool scalar(const Type& t) const { return isIntish(t) || isPtr(t) || isFp(t); }

    bool canAssign(const Type& dst, const ET& src) {
        if (src.bad || !src.type) return true;
        if (dst.kind == Type::Kind::Bool && isPtr(*src.type)) return true;  // [conv.bool] (convertTo casts it)
        if ((isIntish(dst) || isFp(dst)) && src.type && (isIntish(*src.type) || isFp(*src.type))) return true;
        if (dst.kind == Type::Kind::Struct && src.type->kind == Type::Kind::Struct && sameType(dst, *src.type))
            return true;
        if (isPtr(dst) && src.nullc) return true;
        if (isPtr(dst) && isPtr(*src.type)) {
            if (isVoidPtr(dst) || isVoidPtr(*src.type)) return true;
            if (dst.inner && src.type->inner && derivedFrom(*src.type->inner, *dst.inner)) return true;
            return dst.inner && src.type->inner && sameType(*dst.inner, *src.type->inner);
        }
        return false;
    }

    // Global const (or constexpr) scalars with constant initializers, by full name: their value
    // can be used in another constant initializer ([expr.const]).
    std::map<std::string, std::unique_ptr<Expr>> constInits_;
    static bool isScalarConst(const Type& t) {
        using K = Type::Kind;
        return t.kind == K::Int || t.kind == K::Long || t.kind == K::Short || t.kind == K::Char ||
               t.kind == K::Bool || t.kind == K::Float || t.kind == K::Double;
    }
    // Replace each checked name of such a constant by (T)(its value); true if any was replaced.
    bool foldConstNames(Expr& e) {
        if (e.kind == Expr::Kind::Name) {
            auto it = constInits_.find(e.text);
            if (it == constInits_.end()) return false;
            const Type* t = lookupType(e.text);
            if (!t) return false;
            auto val = cloneExpr(*it->second);
            e.kind = Expr::Kind::Cast;
            e.text.clear();
            e.ty = cloneType(*t);
            e.ty->cnst = false;
            e.kids.clear();
            e.kids.push_back(std::move(val));
            return true;
        }
        if (e.kind == Expr::Kind::Call && e.kids.size() == 1 && e.kids[0] && e.kids[0]->kind == Expr::Kind::Name && tu_) {
            // f() of a function whose body is return <constant>; (a constexpr function such as
            // numeric_limits<float>::infinity(), [dcl.constexpr]): the constant, as (R)(value).
            for (const auto& d : tu_->decls) {
                if (!d || !d->function || !d->body || !d->type || !d->type->inner || !d->type->params.empty()) continue;
                if (d->name != e.kids[0]->text && d->asmName != e.kids[0]->text) continue;
                const Stmt* b = d->body.get();
                if (b->kind == Stmt::Kind::Block && b->stmts.size() == 1 && b->stmts[0]) b = b->stmts[0].get();
                if (b->kind != Stmt::Kind::Return || !b->expr || !isConst(*b->expr) || !isScalarConst(*d->type->inner))
                    return false;
                auto val = cloneExpr(*b->expr);
                e.kind = Expr::Kind::Cast;
                e.text.clear();
                e.ty = cloneType(*d->type->inner);
                e.kids.clear();
                e.kids.push_back(std::move(val));
                return true;
            }
            return false;
        }
        bool any = false;
        for (auto& k : e.kids)
            if (k && foldConstNames(*k)) any = true;
        return any;
    }
    const Type* lookupType(const std::string& name) {
        auto it = scopes_.front().find(name);
        return it == scopes_.front().end() || !it->second.type ? nullptr : it->second.type.get();
    }

    bool isConst(const Expr& e) {
        switch (e.kind) {
        case Expr::Kind::Int:
        case Expr::Kind::Char:
        case Expr::Kind::String:
        case Expr::Kind::Float:
            return true;
        case Expr::Kind::Unary:
            // sizeof of a type or of an expression: a constant; its operand is not evaluated
            // ([expr.sizeof] p1, [expr.const]; no variable-length arrays here).
            if (e.text == "sizeof" || e.text == "alignof") return true;
            if (e.text == "&" && !e.kids.empty() && e.kids[0] && e.kids[0]->kind == Expr::Kind::Name &&
                scopes_.size() == 1 && scopes_.front().count(e.kids[0]->text))
                return true;  // the address of an object with static storage ([expr.const], ISO C 6.6 p9)
            return !e.kids.empty() && e.kids[0] && isConst(*e.kids[0]);
        case Expr::Kind::Cond:
            return e.kids.size() == 3 && e.kids[0] && e.kids[1] && e.kids[2] && isConst(*e.kids[0]) &&
                   isConst(*e.kids[1]) && isConst(*e.kids[2]);
        case Expr::Kind::Bin:
            return e.kids.size() == 2 && e.kids[0] && e.kids[1] && isConst(*e.kids[0]) && isConst(*e.kids[1]);
        case Expr::Kind::Cast:
            return !e.kids.empty() && e.kids[0] && isConst(*e.kids[0]);
        case Expr::Kind::Member:
            return false;
        default:
            return false;
        }
    }

    ET checkExprBody(Expr& e) {
        ET r;
        r.line = e.line;
        r.col = e.col;
        auto need = [&](std::size_t n) {
            return e.kids.size() > n && e.kids[n] != nullptr;
        };
        switch (e.kind) {
        case Expr::Kind::Int:
            if (e.text == "true" || e.text == "false") {
                r.type = prim(Type::Kind::Bool);  // the boolean literals have type bool ([lex.bool])
                r.type.mut()->unsign = true;            // as the parser spells bool
                return r;
            }
            if (e.ty && !e.ty->enumOf.empty()) {
                // An enumerator: of its enumeration's type ([dcl.enum] p5; the parser's tagEnumerator).
                r.type = cloneType(*e.ty);
                if (e.ty->enumOf == "\x03") r.type.mut()->enumOf.clear();  // of an unnamed one: its underlying type
                return r;
            }
            if (e.litRank > 0) r.type = prim(Type::Kind::Long);
            else if (!e.litUnsigned && e.ival > 0x7fffffffull) r.type = prim(Type::Kind::Long);
            else r.type = prim(Type::Kind::Int);
            if (e.litUnsigned || (e.litRank == 0 && e.ival > 0x7fffffffffffffffull)) r.type.mut()->unsign = true;
            if (e.litUnsigned && e.ival > 0xffffffffull) r.type.mut()->kind = Type::Kind::Long;
            if (e.litRank == 2) r.type.mut()->longLong = true;  // 1LL, 1ULL ([lex.icon] p3)
            r.nullc = e.ival == 0;
            r.nullptrLit = e.text == "nullptr";
            return r;
        case Expr::Kind::Float:
            r.type = prim(e.litRank == 1 ? Type::Kind::Float : Type::Kind::Double);
            return r;
        case Expr::Kind::Char: {
            // 'c' is an int in C (ISO C 6.4.4.4 p10) and a char in C++ ([lex.ccon] p2: os << 'c'
            // prints the character). C sources are the .c and .h files.
            bool cSrc = e.file.size() >= 2 && (e.file.compare(e.file.size() - 2, 2, ".c") == 0 ||
                                              e.file.compare(e.file.size() - 2, 2, ".h") == 0);
            r.type = prim(cSrc || e.ival > 255 ? Type::Kind::Int : Type::Kind::Char);
            r.nullc = e.ival == 0 && cSrc;
            return r;
        }
        case Expr::Kind::String: {
            r.type = prim(Type::Kind::Array);
            r.type.mut()->inner = prim(Type::Kind::Char);
            auto bound = std::make_unique<Expr>();
            bound->kind = Expr::Kind::Int;
            bound->ival = static_cast<std::uint64_t>(e.text.size()) + 1;
            r.type.mut()->bound = std::move(bound);
            r.lvalue = true;
            return r;
        }
        case Expr::Kind::Name: {
            if (e.text.compare(0, 4, "\x01" "sb:") == 0) return checkBinding(e);
            if (e.text.compare(0, 8, "\x01" "lambda:") == 0) return checkLambda(e);
            if (e.text.compare(0, 7, "\x01" "lateq:") == 0) {
                // L::e with L a late type (the parser's lateQualified): an enumerator of the class
                // L turns out to be ([class.qual], [dcl.enum] p11); the node becomes its value.
                std::unique_ptr<Type> cls = e.ty ? cloneType(*e.ty) : nullptr;
                std::unique_ptr<Type> et;
                std::int64_t v = 0;
                if (!cls || !resolveDecltype(cls) || !lateMemberLookup()) return bad(e.line, e.col);
                if (cls->kind == Type::Kind::Reference && cls->inner) cls = std::move(cls->inner);
                // (L an enumeration: its enumerator, by the enumeration's name)
                const std::string owner = !cls->enumOf.empty() && cls->enumOf != "\x03" ? cls->enumOf
                                          : cls->kind == Type::Kind::Struct ? cls->tag : std::string();
                if (!owner.empty() && !lateMemberLookup()(owner + "::" + e.text.substr(7), et, &v) &&
                    globalNamed(owner + "::" + e.text.substr(7))) {
                    // Vec::Zero with using Vec = VecOf<V> (a decltype): a static data member of the
                    // class ([class.static.data], [class.qual]), named by its qualified name.
                    e.text = owner + "::" + e.text.substr(7);
                    e.ty.reset();
                    return checkExprBody(e);
                }
                if (owner.empty() || !lateMemberLookup()(owner + "::" + e.text.substr(7), et, &v)) {
                    err(e.line, e.col, "no enumerator '" + e.text.substr(7) + "' in this class");
                    return bad(e.line, e.col);
                }
                e.kind = Expr::Kind::Int;
                e.ival = static_cast<std::uint64_t>(v);
                e.text.clear();
                e.ty = et && !et->enumOf.empty() ? std::move(et) : nullptr;
                if (!e.ty && et && et->kind == Type::Kind::Long) e.litRank = 1;
                if (!e.ty && et && et->unsign) e.litUnsigned = true;
                return checkExprBody(e);
            }
            if (captureName(e)) return checkExprBody(e);
            if (method_ && scopeOf(e.text) <= 0) {  // a parameter or local hides a member ([basic.scope.block])
                const Type* st = canonOf(method_);
                if (st && !anonHolder(st, e.text).empty()) {
                    // a member of an anonymous union member: this->name (the Member case finds it)
                    std::string nm = e.text;
                    e.kind = Expr::Kind::Member;
                    e.text = "->";
                    e.kids.clear();
                    e.kids.push_back(mkName("this", e));
                    e.kids.push_back(mkName(nm, e));
                    return checkExprBody(e);
                }
                if (st) {
                    const bool viaBase = !viaOtherBase(st, e.text, false).empty();
                    for (const Param& f : st->params) {
                        if (!viaBase && (f.name != e.text || !f.mangled.empty())) continue;
                        if (!viaBase && (!f.type || f.type->kind == Type::Kind::Function)) continue;
                        auto obj = std::make_unique<Expr>();
                        obj->kind = Expr::Kind::Name;
                        obj->text = "this";
                        obj->line = e.line;
                        obj->col = e.col;
                        auto field = std::make_unique<Expr>();
                        field->kind = Expr::Kind::Name;
                        field->text = e.text;
                        field->line = e.line;
                        field->col = e.col;
                        e.kind = Expr::Kind::Member;
                        e.text = "->";
                        e.kids.clear();
                        e.kids.push_back(std::move(obj));
                        e.kids.push_back(std::move(field));
                        return checkExprBody(e);
                    }
                }
            }
            if (!inNs_.empty() && e.text.compare(0, 2, "::") != 0 &&
                (e.text.find("::") == std::string::npos ? scopeOf(e.text) == 0 : !e.text.empty())) {
                // Found only at file scope: a name of an enclosing namespace hides it
                // ([basic.lookup.unqual] p2: remove inside std::filesystem is filesystem::remove,
                // not the C library's ::remove). The same for the first name of a qualified one
                // ([basic.lookup.qual] p1: V::One inside namespace eng is eng::V::One when eng
                // has a V, also beside a global V).
                for (std::string sc = inNs_; !sc.empty();) {
                    std::string q = sc + "::" + e.text;
                    if (scopes_.front().count(q) || overloads_.count(q)) {
                        ET ns = lookup(q, e.line, e.col, true);
                        if (!ns.bad) {
                            e.text = q;
                            return ns;
                        }
                    }
                    sc = outerScope(sc);
                    if (sc.empty()) break;
                }
            }
            ET hit = lookup(e.text, e.line, e.col, true);
            if (!hit.bad) return hit;
            if (method_ && e.text.find("::") != std::string::npos) {
                // Base::m in a member function ([class.qual], [class.member.lookup]): this->m of the
                // base's part, also when the class hides it with a member of the same name.
                std::string field = qualifiedField(e.text);
                if (!field.empty()) {
                    e.kind = Expr::Kind::Member;
                    e.text = "->";
                    e.kids.clear();
                    e.kids.push_back(mkName("this", e));
                    e.kids.push_back(mkName(field, e));
                    return checkExprBody(e);
                }
            }
            if (method_ && e.text.find("::") == std::string::npos) {
                // A member function of the class hides the namespace's functions of that name
                // ([basic.lookup.unqual]/8): the call rewrites it as this->f, so leave the name.
                const Type* mst = canonOf(method_);
                if (mst)
                    for (const Param& f : mst->params)
                        if (f.name == e.text && !f.mangled.empty() && !isSpecialName(f.name)) {
                            if (!quiet_) err(e.line, e.col, "a member function name used without a call");
                            return bad(e.line, e.col);
                        }
            }
            if (std::size_t qcut = e.text.rfind("::"); qcut != std::string::npos) {
                // C::x where x is a member of a base class of C ([class.member.lookup]):
                // std::ofstream::app.
                auto cs = canonStructs().find(e.text.substr(0, qcut));
                for (int hops = 0; cs != canonStructs().end() && cs->second && !cs->second->base.empty() && hops < 64;
                     ++hops) {
                    std::string bq = cs->second->base + e.text.substr(qcut);
                    ET bs = lookup(bq, e.line, e.col, true);
                    if (!bs.bad) {
                        e.text = bq;
                        return bs;
                    }
                    cs = canonStructs().find(cs->second->base);
                }
            }
            {
                // The enclosing namespaces and classes, innermost first; for N::x too (the first
                // part of a qualified name is looked up the same way, [basic.lookup.qual]).
                std::string scope = inNs_;
                while (!scope.empty()) {
                    std::string q = scope + "::" + e.text;
                    ET ns = lookup(q, e.line, e.col, true);
                    if (!ns.bad) {
                        e.text = q;
                        return ns;
                    }
                    // A class scope includes its base classes' members ([class.member.lookup]):
                    // a static member of a base, used by name in a derived class's function.
                    auto cs = canonStructs().find(scope);
                    for (int hops = 0; cs != canonStructs().end() && cs->second && !cs->second->base.empty() && hops < 64;
                         ++hops) {
                        std::string bq = cs->second->base + "::" + e.text;
                        ET bs = lookup(bq, e.line, e.col, true);
                        if (!bs.bad) {
                            e.text = bq;
                            return bs;
                        }
                        cs = canonStructs().find(cs->second->base);
                    }
                    scope = outerScope(scope);
                    if (scope.empty()) break;
                }
            }
            if (tu_) {
                // using N::name; and using namespace N; (searched after the enclosing scopes;
                // a qualified name is tried inside each used namespace as well)
                auto ud = tu_->usingDecl.find(e.text);
                if (ud != tu_->usingDecl.end()) {
                    std::string base = ud->second;
                    std::vector<std::string> tries = {base};
                    for (std::string sc = inNs_; !sc.empty();) {
                        tries.push_back(sc + "::" + base);
                        sc = outerScope(sc);
                        if (sc.empty()) break;
                    }
                    for (const std::string& q : tries) {
                        ET hit2 = lookup(q, e.line, e.col, true);
                        if (!hit2.bad) {
                            e.text = q;
                            return hit2;
                        }
                    }
                }
                for (const std::string& u : usingList()) {
                    ET hit2 = lookup(u + "::" + e.text, e.line, e.col, true);
                    if (!hit2.bad) {
                        e.text = u + "::" + e.text;
                        return hit2;
                    }
                }
            }
            if (e.text == "__builtin_sqrt" || e.text == "__builtin_sqrtf") {
                // The square root instruction (lowered to SQRTSD / SQRTSS).
                ET b;
                b.line = e.line;
                b.col = e.col;
                Type::Kind k = e.text == "__builtin_sqrtf" ? Type::Kind::Float : Type::Kind::Double;
                b.type = prim(Type::Kind::Function);
                b.type.mut()->inner = prim(k);
                Param a;
                a.type = prim(k);
                b.type.mut()->params.push_back(std::move(a));
                return b;
            }
            // (_Znwm, _Znam, _ZdlPv, _ZdaPv: the global operator new, new[], delete and delete[] that
            // new- and delete-expressions call, [expr.new] p11, [expr.delete] p7; lib/alloc.c gives weak
            // ones, which a program's own replace, [replacement.functions])
            // (operator new(n) and the like called by name with no declaration in sight: the same functions)
            if (e.text == "operatornew") e.text = "_Znwm";
            else if (e.text == "operatornew[]") e.text = "_Znam";
            else if (e.text == "operatordelete") e.text = "_ZdlPv";
            else if (e.text == "operatordelete[]") e.text = "_ZdaPv";
            if (e.text == "malloc" || e.text == "free" || e.text == "_Znwm" || e.text == "_Znam" || e.text == "_ZdlPv" ||
                e.text == "_ZdaPv") {
                ET b;
                b.line = e.line;
                b.col = e.col;
                b.type = prim(Type::Kind::Function);
                if (e.text == "malloc" || e.text == "_Znwm" || e.text == "_Znam") {
                    b.type.mut()->inner = ptrTo(prim(Type::Kind::Void));
                    Param a;
                    a.type = prim(Type::Kind::Long);
                    b.type.mut()->params.push_back(std::move(a));
                } else {
                    b.type.mut()->inner = prim(Type::Kind::Void);
                    Param a;
                    a.type = ptrTo(prim(Type::Kind::Char));
                    b.type.mut()->params.push_back(std::move(a));
                }
                return b;
            }
            return lookup(e.text, e.line, e.col);
        }
        case Expr::Kind::Unary: {
            // sizeof(type) has no operand: only its type (it was taken for an error that was not
            // reported, which stopped the check of the arguments after it).
            if (!need(0) && !((e.text == "sizeof" || e.text == "alignof") && e.ty)) return bad(e.line, e.col);
            if (e.text == "alignof") {
                // alignof(type) ([expr.alignof]): a std::size_t constant, of a complete object type.
                if (!e.ty || (hasDecltype(e.ty.get()) && !resolveDecltype(e.ty))) return bad(e.line, e.col);
                if (e.ty->kind == Type::Kind::Void || e.ty->kind == Type::Kind::Function) {
                    err(e.line, e.col, "alignof this type is not allowed");
                    return bad(e.line, e.col);
                }
                r.type = prim(Type::Kind::Long);
                r.type.mut()->unsign = true;
                return r;
            }
            if (e.text == "!") convertIfNeeded(*e.kids[0], nullptr, Conv::ToBool);
            else if (e.text == "-" || e.text == "+" || e.text == "~") convertIfNeeded(*e.kids[0]);
            if (e.text == "sizeof" && !e.ty && e.kids.size() == 1 && e.kids[0] && e.kids[0]->kind == Expr::Kind::Name &&
                e.kids[0]->text.find("::") != std::string::npos && scopeOf(e.kids[0]->text) < 0) {
                // sizeof(C::m) of a non-static data member m ([expr.prim.id] p3: allowed in an
                // unevaluated operand): the size of m's type.
                const std::string& qn = e.kids[0]->text;
                const std::size_t cut = qn.rfind("::");
                const std::string cls = qn.substr(0, cut), mem = qn.substr(cut + 2);
                auto it = canonStructs().find(cls);
                for (std::string sc = inNs_; it == canonStructs().end() && !sc.empty(); sc = outerScope(sc))
                    it = canonStructs().find(sc + "::" + cls);
                if (it != canonStructs().end() && it->second)
                    for (const Param& f : it->second->params)
                        if (f.name == mem && f.mangled.empty() && f.type && f.type->kind != Type::Kind::Function) {
                            e.ty = cloneType(*f.type);
                            e.kids.clear();
                            break;
                        }
            }
            if (e.text == "sizeof") {
                if (e.ty && hasDecltype(e.ty.get()) && !resolveDecltype(e.ty)) return bad(e.line, e.col);
                if (e.ty) {
                    if (e.ty->kind == Type::Kind::Void || e.ty->kind == Type::Kind::Function) {
                        err(e.line, e.col, "sizeof this type is not allowed");
                        return bad(e.line, e.col);
                    }
                } else {
                    if (!need(0)) return bad(e.line, e.col);
                    ET inner = checkExpr(*e.kids[0]);
                    if (inner.bad || !inner.type || inner.type->kind == Type::Kind::Void ||
                        inner.type->kind == Type::Kind::Function) {
                        err(e.line, e.col, "sizeof this expression is not allowed");
                        return bad(e.line, e.col);
                    }
                }
                r.type = prim(Type::Kind::Int);
                return r;
            }
            if (e.text == "&") {
                ET inner = checkExpr(*e.kids[0]);
                if (inner.bad) return bad(e.line, e.col);
                Expr& k0 = *e.kids[0];
                if (!inner.lvalue && (k0.kind == Expr::Kind::Assign || k0.kind == Expr::Kind::Pre) && !k0.kids.empty() &&
                    k0.kids[0] && (k0.kind == Expr::Kind::Pre || (k0.kids.size() == 2 && k0.kids[1]))) {
                    // &(x = v), &(m[k] = g), &++x: a built-in assignment or prefix ++ is an lvalue,
                    // its left operand ([expr.ass] p1, [expr.pre.incr] p1). The left operand is
                    // evaluated once: (p = &x, *p = v, p) with a hidden pointer p.
                    ET lhs = checkExpr(*k0.kids[0]);
                    if (!lhs.bad && lhs.lvalue && lhs.type && lhs.type->kind != Type::Kind::Reference &&
                        lhs.type->kind != Type::Kind::Function) {
                        std::string ptr = newTemp(*ptrTo(cloneType(*lhs.type)), e, false);
                        auto setP = eAssignNode(mkName(ptr, e), eUnary("&", std::move(k0.kids[0]), e), e);
                        k0.kids[0] = eUnary("*", mkName(ptr, e), e);
                        k0.checked.reset();
                        auto first = eCommaNode(std::move(setP), std::move(e.kids[0]), e);
                        auto all = eCommaNode(std::move(first), mkName(ptr, e), e);
                        e.kind = Expr::Kind::Comma;
                        e.text.clear();
                        e.ival = 0;
                        e.kids = std::move(all->kids);
                        e.checked.reset();
                        return checkExprBody(e);
                    }
                }
                if (!inner.lvalue && !(inner.type && inner.type->kind == Type::Kind::Function)) {
                    err(e.line, e.col, "operand of '&' is not an lvalue");
                    return bad(e.line, e.col);
                }
                r.type = ptrTo(std::move(inner.type));
                return r;
            }
            if (e.text == "*") {
                ET inner = decay(checkExpr(*e.kids[0]));
                if (inner.bad) return bad(e.line, e.col);
                if (!inner.type || !isPtr(*inner.type) || !inner.type->inner) {
                    err(e.line, e.col, "operand is not a pointer");
                    return bad(e.line, e.col);
                }
                if (inner.type->inner->kind == Type::Kind::Void) {
                    err(e.line, e.col, "operand is not a pointer");
                    return bad(e.line, e.col);
                }
                r.type = cloneType(*inner.type->inner);
                r.lvalue = true;
                r.xvalue = e.ival == 5;
                r.mod = isIntish(*r.type) || isPtr(*r.type) || isFp(*r.type) || r.type->kind == Type::Kind::Struct;
                return r;
            }
            ET inner = decay(checkExpr(*e.kids[0]));
            if (inner.bad) return bad(e.line, e.col);
            if (e.text == "!" && inner.type && scalar(*inner.type)) {
                r.type = truthType(e);
                return r;
            }
            if ((e.text == "-" || e.text == "+") && inner.type && isFp(*inner.type)) {
                r.type = cloneType(*inner.type);
                return r;
            }
            if (!inner.type || !isIntish(*inner.type)) {
                err(e.line, e.col, "operand is not an integer");
                return bad(e.line, e.col);
            }
            // -x, +x and ~x have the promoted type of x (ISO C 6.5.3.3): a long stays long.
            r.type = prim(inner.type->kind == Type::Kind::Long ? Type::Kind::Long : Type::Kind::Int);
            r.type.mut()->unsign = (inner.type->kind == Type::Kind::Long || inner.type->kind == Type::Kind::Int) && inner.type->unsign;
            r.type.mut()->longLong = inner.type->kind == Type::Kind::Long && inner.type->longLong;  // -1LL is long long
            return r;
        }
        case Expr::Kind::Pre:
        case Expr::Kind::Post: {
            if (!need(0)) return bad(e.line, e.col);
            ET inner = checkExpr(*e.kids[0]);
            if (inner.bad) return bad(e.line, e.col);
            if (inner.mod && inner.type && isFp(*inner.type)) {
                // ++x and x-- of a float or double ([expr.pre.incr] p1, [expr.post.incr] p1): x += 1,
                // and for x-- the value before, kept through the object's address:
                // (p = &x, old = *p, *p -= 1, old).
                const bool post = e.kind == Expr::Kind::Post;
                const std::string op = e.text == "++" ? "+=" : "-=";
                auto one = mkE(Expr::Kind::Int, e);
                one->ival = 1;
                std::unique_ptr<Expr> place = std::move(e.kids[0]);
                std::unique_ptr<Expr> seq;
                std::string old;
                if (post) {
                    auto pt = ptrTo(cloneType(*inner.type));
                    std::string p = newTemp(*pt, e, false);
                    auto vt = cloneType(*inner.type);
                    vt->cnst = false;
                    old = newTemp(*vt, e, false);
                    seq = eAssignNode(mkName(p, e), eUnary("&", std::move(place), e), e);
                    seq = eCommaNode(std::move(seq), eAssignNode(mkName(old, e), eUnary("*", mkName(p, e), e), e), e);
                    place = eUnary("*", mkName(p, e), e);
                }
                auto step = mkE(Expr::Kind::Assign, e);
                step->text = op;
                step->kids.push_back(std::move(place));
                step->kids.push_back(std::move(one));
                if (post) {
                    seq = eCommaNode(std::move(seq), std::move(step), e);
                    seq = eCommaNode(std::move(seq), mkName(old, e), e);
                } else {
                    seq = std::move(step);
                }
                e.kind = seq->kind;
                e.text = seq->text;
                e.ival = seq->ival;
                e.kids = std::move(seq->kids);
                return checkExpr(e);
            }
            if (!inner.mod || !inner.type || !(isIntish(*inner.type) || isPtr(*inner.type))) {
                err(e.line, e.col, "operand of '" + e.text + "' is not a modifiable integer or pointer");
                return bad(e.line, e.col);
            }
            r.type = cloneType(*inner.type);
            return r;
        }
        case Expr::Kind::Bin:
            return checkBin(e);
        case Expr::Kind::Assign:
            return checkAssign(e);
        case Expr::Kind::Cond: {
            if (!need(0) || !need(1) || !need(2)) return bad(e.line, e.col);
            convertIfNeeded(*e.kids[0], nullptr, Conv::ToBool);
            ET c = decay(checkExpr(*e.kids[0]));
            ET a = decay(checkExpr(*e.kids[1]));
            ET b = decay(checkExpr(*e.kids[2]));
            if (c.bad || a.bad || b.bad) return bad(e.line, e.col);
            if (!c.type || !scalar(*c.type)) {
                err(e.line, e.col, "condition is not a scalar");
                return bad(e.line, e.col);
            }
            if (a.lvalue && b.lvalue && a.type && b.type && a.type->kind == Type::Kind::Struct &&
                b.type->kind == Type::Kind::Struct && !sameType(*a.type, *b.type)) {
                // c ? derived : base with two lvalues: the derived one binds to its base part, so
                // both are lvalues of the base class ([expr.cond] p4.1; tag.empty() ? name : tag
                // with a TagString derived from std::string).
                const bool aToB = derivedFrom(*a.type, *b.type), bToA = !aToB && derivedFrom(*b.type, *a.type);
                auto asBase = [&](std::unique_ptr<Expr>& k, const Type& from, const Type& to) {
                    if (!toBaseSubobject(k, &from, &to)) {
                        // the base at the start of the object: *(Base *)&x
                        Expr& at = *k;
                        auto cast = mkE(Expr::Kind::Cast, at);
                        cast->ty = ptrTo(cloneType(to));
                        cast->kids.push_back(eUnary("&", std::move(k), at));
                        k = eUnary("*", std::move(cast), at);
                    }
                    return decay(checkExpr(*k));
                };
                if (aToB) a = asBase(e.kids[1], *a.type, *b.type);
                if (bToA) b = asBase(e.kids[2], *b.type, *a.type);
                if (a.bad || b.bad) return bad(e.line, e.col);
            }
            if (a.lvalue && b.lvalue && a.type && b.type && a.type->kind == Type::Kind::Struct &&
                sameType(*a.type, *b.type)) {
                // c ? x : y with two objects of one class is an lvalue (ISO/IEC 14882 [expr.cond]):
                // *(c ? &x : &y).
                auto cond = mkE(Expr::Kind::Cond, e);
                cond->kids.push_back(std::move(e.kids[0]));
                cond->kids.push_back(eUnary("&", std::move(e.kids[1]), e));
                cond->kids.push_back(eUnary("&", std::move(e.kids[2]), e));
                e.kind = Expr::Kind::Unary;
                e.text = "*";
                e.kids.clear();
                e.kids.push_back(std::move(cond));
                return checkExprBody(e);
            }
            if (a.type && b.type && a.type->kind == Type::Kind::Struct && sameType(*a.type, *b.type) && quiet_ <= quietBase_) {
                // Two objects of one class, not both lvalues: the result is a prvalue, a temporary
                // initialized from the branch that runs ([expr.cond] p7.1, [class.temporary]): the
                // copy constructor copies an lvalue branch, a temporary branch is moved in (its own
                // destruction is then dropped). The result was *(c ? &x : &tmp), an lvalue naming x
                // itself, which a caller taking it as a temporary copied byte for byte and destroyed
                // (ParseGridLine(slash == npos ? v : v.substr(0, slash)) in Browser/Css.cpp freed v's
                // buffer).
                const std::string tag = a.type->tag;
                const std::string tmp = "__cq" + std::to_string(tempN_++);
                for (int bi = 1; bi <= 2; ++bi) {
                    auto& k = e.kids[static_cast<std::size_t>(bi)];
                    auto call = mkE(Expr::Kind::Call, e);
                    call->kids.push_back(mkName("\x01" "cinit:" + tag, e));
                    call->kids.push_back(eUnary("&", mkName(tmp, e), e));
                    k->checked.reset();
                    call->kids.push_back(std::move(k));
                    k = eCommaNode(std::move(call), mkE(Expr::Kind::Int, e), e);  // (both branches int)
                }
                auto cond = mkE(Expr::Kind::Cond, e);
                cond->kids = std::move(e.kids);
                e.kind = Expr::Kind::Comma;
                e.ival = 7;
                e.text = tmp;
                e.ty = cloneType(*a.type);
                e.ty->cnst = false;
                e.kids.clear();
                e.kids.push_back(std::move(cond));
                e.kids.push_back(mkName(tmp, e));
                return checkExprBody(e);
            }
            if (a.type && b.type && a.type->kind == Type::Kind::Struct && sameType(*a.type, *b.type) && quiet_ > quietBase_) {
                r.type = cloneType(*a.type);  // (a probe: the real check names the temporary, above)
                return r;
            }
            if (a.type && b.type && isIntish(*a.type) && isIntish(*b.type) && a.type->kind == b.type->kind &&
                a.type->unsign == b.type->unsign && a.type->kind != Type::Kind::Long && sameType(*a.type, *b.type)) {
                // Two branches of one type (bool and bool, char and char, one enumeration): the
                // result has that type, unpromoted ([expr.cond] p6: no conversion is needed).
                // (c ? flag : true was an int, so V{c ? flag : true} called V(int), not V(bool).)
                r.type = cloneType(*a.type);
                r.type.mut()->cnst = false;
                return r;
            }
            if (a.type && b.type && isIntish(*a.type) && isIntish(*b.type)) {
                // The usual arithmetic conversions ([expr.cond] p7.3, [expr.arith.conv]): a long
                // branch makes the result long (unsigned when that long is), else int, unsigned when
                // an int branch is. (It was always int: c ? f() : 0L with a long f() lost its top half.)
                const Type* at = a.type.get();
                const Type* bt = b.type.get();
                const bool al = at->kind == Type::Kind::Long, bl = bt->kind == Type::Kind::Long;
                auto rt = prim(al || bl ? Type::Kind::Long : Type::Kind::Int);
                if (al || bl) rt->unsign = (al && at->unsign) || (bl && bt->unsign);
                else rt->unsign = (at->kind == Type::Kind::Int && at->unsign) || (bt->kind == Type::Kind::Int && bt->unsign);
                rt->longLong = (al && at->longLong) || (bl && bt->longLong);  // [conv.rank] p1.4
                if (rt->kind == Type::Kind::Long)
                    for (int bi = 1; bi <= 2; ++bi) {
                        const Type* t = bi == 1 ? at : bt;
                        if (t->kind == Type::Kind::Long && t->unsign == rt->unsign) continue;
                        auto cast = mkE(Expr::Kind::Cast, e);
                        cast->ty = cloneType(*rt);
                        cast->kids.push_back(std::move(e.kids[static_cast<std::size_t>(bi)]));
                        cast->checked = cloneType(*rt);
                        e.kids[static_cast<std::size_t>(bi)] = std::move(cast);
                    }
                r.type = std::move(rt);
                return r;
            }
            if (a.type && b.type && (isIntish(*a.type) || isFp(*a.type)) && (isIntish(*b.type) || isFp(*b.type))) {
                // Arithmetic branches with a floating one: both become the common floating type
                // ([expr.cond] p7, the usual arithmetic conversions).
                Type::Kind k = (a.type->kind == Type::Kind::Double || b.type->kind == Type::Kind::Double)
                                   ? Type::Kind::Double
                                   : Type::Kind::Float;
                for (int bi = 1; bi <= 2; ++bi) {
                    const Type* bt = bi == 1 ? a.type.get() : b.type.get();
                    if (bt->kind == k) continue;
                    auto cast = mkE(Expr::Kind::Cast, e);
                    cast->ty = prim(k);
                    cast->kids.push_back(std::move(e.kids[static_cast<std::size_t>(bi)]));
                    cast->checked = prim(k);
                    e.kids[static_cast<std::size_t>(bi)] = std::move(cast);
                }
                r.type = prim(k);
                return r;
            }
            if (a.nullc && b.type && isPtr(*b.type)) {
                r.type = cloneType(*b.type);
                return r;
            }
            if (b.nullc && a.type && isPtr(*a.type)) {
                r.type = cloneType(*a.type);
                return r;
            }
            if (a.type && b.type && isPtr(*a.type) && isPtr(*b.type) && canAssign(*a.type, b)) {
                if (toBaseSubobject(e.kids[2], b.type.get(), a.type.get())) return checkExprBody(e);
                r.type = cloneType(*a.type);
                return r;
            }
            if (a.type && b.type && isPtr(*a.type) && isPtr(*b.type) && canAssign(*b.type, a)) {
                // c ? derived * : base *: the composite pointer type is the base's ([expr.cond] p7,
                // [expr.type] p4); the derived pointer moves to its base subobject.
                if (toBaseSubobject(e.kids[1], a.type.get(), b.type.get())) return checkExprBody(e);
                r.type = cloneType(*b.type);
                return r;
            }
            if (a.type && b.type && a.type->kind == Type::Kind::Void && b.type->kind == Type::Kind::Void) {
                r.type = prim(Type::Kind::Void);  // c ? (void)f() : (void)0 ([expr.cond] p2)
                return r;
            }
            if (a.type && b.type && quiet_ <= quietBase_ &&
                (a.type->kind == Type::Kind::Struct) != (b.type->kind == Type::Kind::Struct)) {
                // c ? str : "null": the other branch converts to the class by a converting
                // constructor ([expr.cond] p4), then both are objects of the class. (Also in a probe
                // that checks a lambda's body for good, quietBase_: a lambda given as an argument
                // kept "," where its std::u16string belonged, test_browser_script's JoinImpl.)
                const bool aCls = a.type->kind == Type::Kind::Struct;
                std::size_t other = aCls ? 2 : 1;
                ET from = decay(copyET(aCls ? b : a));
                if (from.type && convertingTemp(*e.kids[other], *from.type, aCls ? *a.type : *b.type))
                    return checkExprBody(e);
                // ... or the class branch converts to the other's type by its conversion function
                // when no constructor converts the other way (g ? g->active : false with an
                // ActiveFlag that has an explicit constructor and operator bool; [expr.cond] p4.3).
                if (scalar(aCls ? *b.type : *a.type)) {
                    Expr& k = *e.kids[aCls ? 1 : 2];
                    const Expr::Kind before = k.kind;
                    convertIfNeeded(k);
                    if (k.kind != before) return checkExprBody(e);
                }
            }
            if (a.type && b.type && quiet_ > quietBase_ &&
                (a.type->kind == Type::Kind::Struct) != (b.type->kind == Type::Kind::Struct)) {
                // A probe leaves the tree as it is: the result is an object of the class (the real
                // check converts the other branch, above), or the scalar when no constructor of the
                // class takes it and the class converts to it (above: ActiveFlag and bool).
                const bool aCls = a.type->kind == Type::Kind::Struct;
                const Type& cls = aCls ? *a.type : *b.type;
                ET from = decay(copyET(aCls ? b : a));
                if (from.type && scalar(*from.type) && !convertsByCtor(*from.type, cls) && hasConversionFn(cls)) {
                    r.type = cloneType(*from.type);
                    return r;
                }
                r.type = cloneType(cls);
                return r;
            }
            if (a.type && b.type && a.type->kind == Type::Kind::Struct && b.type->kind == Type::Kind::Struct &&
                !sameType(*a.type, *b.type)) {
                // Two classes, not both lvalues ([expr.cond] p4): the branch that converts to the
                // other's class does, and the result is a prvalue of that class. A derived object
                // becomes a copy of its base part (other ? other->tag : std::string() with tag a
                // TagString derived from std::string), another by a converting constructor
                // (c ? Fold(x) : std::nullopt for an optional).
                for (int side = 1; side <= 2; ++side) {
                    const ET& from = side == 1 ? a : b;
                    const ET& to = side == 1 ? b : a;
                    auto& k = e.kids[static_cast<std::size_t>(side)];
                    const bool derived = derivedFrom(*from.type, *to.type);
                    if (quiet_ > quietBase_) {
                        if (derived || userConvertible(*to.type, from) || hasConvertingCtor(*to.type, *from.type)) {
                            r.type = cloneType(*to.type);
                            return r;
                        }
                        continue;
                    }
                    if (derived) {
                        std::string tmp = newTemp(*to.type, e, true);
                        auto ctor = mkE(Expr::Kind::Call, e);
                        ctor->kids.push_back(mkName("\x01" "cinit:" + to.type->tag, e));
                        ctor->kids.push_back(eUnary("&", mkName(tmp, e), e));
                        ctor->kids.push_back(std::move(k));
                        k = eCommaNode(withFlag(std::move(ctor), e), mkName(tmp, e), e);
                        return checkExprBody(e);
                    }
                    if (convertingTemp(*k, *from.type, *to.type)) return checkExprBody(e);
                }
            }
            err(e.line, e.col, "branches of '?:' do not have a common type");
            return bad(e.line, e.col);
        }
        case Expr::Kind::Call:
            return checkCall(e);
        case Expr::Kind::Index: {
            if (!need(0) || !need(1)) return bad(e.line, e.col);
            ET base = decay(checkExpr(*e.kids[0]));
            ET idx = decay(checkExpr(*e.kids[1]));
            if (base.bad || idx.bad) return bad(e.line, e.col);
            ET* ptr = nullptr;
            ET* off = nullptr;
            if (base.type && isPtr(*base.type) && idx.type && isIntish(*idx.type)) {
                ptr = &base;
                off = &idx;
            } else if (idx.type && isPtr(*idx.type) && base.type && isIntish(*base.type)) {
                ptr = &idx;
                off = &base;
            }
            (void)off;
            if (!ptr || !ptr->type->inner) {
                err(e.line, e.col, "operand is not a pointer");
                return bad(e.line, e.col);
            }
            r.type = cloneType(*ptr->type->inner);
            r.lvalue = true;
            r.mod = isIntish(*r.type) || isPtr(*r.type) || isFp(*r.type) || r.type->kind == Type::Kind::Struct;
            return r;
        }
        case Expr::Kind::Member: {
            if (!need(0) || !need(1)) return bad(e.line, e.col);
            ET obj = e.text == "->" ? decay(checkExpr(*e.kids[0])) : checkExpr(*e.kids[0]);
            if (obj.bad || !obj.type) return bad(e.line, e.col);
            const Type* st = obj.type.get();
            if (e.text == "->") {
                if (!isPtr(*obj.type) || !obj.type->inner ||
                    (obj.type->inner->kind != Type::Kind::Struct && obj.type->inner->kind != Type::Kind::Union)) {
                    err(e.line, e.col, "operand of '->' is not a pointer to a struct");
                    return bad(e.line, e.col);
                }
                st = obj.type->inner.get();
            } else if (st->kind != Type::Kind::Struct && st->kind != Type::Kind::Union) {
                err(e.line, e.col, "operand of '.' is not a struct");
                return bad(e.line, e.col);
            } else if (!obj.lvalue && st->kind == Type::Kind::Struct &&
                       (e.kids[0]->kind == Expr::Kind::Call || e.kids[0]->kind == Expr::Kind::Comma) &&
                       (quiet_ <= quietBase_ || dataMember(st, e.kids[1]->text))) {
                // f().n or T(args).n: the object is a temporary; it gets a name that lives to the
                // end of the full expression ([class.temporary]/4) and the field is read from it.
                // A probe does this too for a data member: what a probe leaves in the tree (an
                // argument bound by reference as &f().n) must be what the real check finds. (A
                // probe of f().g, the callee of a member call, leaves it as it is.)
                std::string tmp;
                std::unique_ptr<Expr> first;
                if (e.kids[0]->kind == Expr::Kind::Comma && e.kids[0]->ival == 9 && !e.kids[0]->text.empty()) {
                    tmp = e.kids[0]->text;
                    first = std::move(e.kids[0]);
                } else {
                    tmp = newTemp(*obj.type, e, true);
                    first = withFlag(eAssignNode(mkName(tmp, e), std::move(e.kids[0]), e), e);
                }
                auto mem = mkE(Expr::Kind::Member, e);
                mem->text = ".";
                mem->kids.push_back(mkName(tmp, e));
                mem->kids.push_back(std::move(e.kids[1]));
                auto both = eCommaNode(std::move(first), std::move(mem), e);
                e.kind = Expr::Kind::Comma;
                e.text.clear();
                e.ival = 0;
                e.kids = std::move(both->kids);
                return checkExpr(e);
            }
            st = canonOf(st);
            const std::string& fname = e.kids[1]->text;
            for (const Param& f : st->params) {
                if (f.name != fname || !f.type) continue;
                if (f.type->kind == Type::Kind::Reference && f.type->inner) {
                    // A reference member ([dcl.ref]) is stored as the address of its referent. Its
                    // own slot (ival 11, written only by a constructor's member initializer) is a
                    // pointer; a use of the member is that pointer, dereferenced: this node
                    // becomes "*(obj.member)".
                    auto ptrTy = prim(Type::Kind::Pointer);
                    ptrTy->inner = cloneType(*f.type->inner);
                    if (e.ival == 11) {
                        r.type = std::move(ptrTy);
                        r.lvalue = true;
                        r.mod = true;
                        return r;
                    }
                    auto inner = mkE(Expr::Kind::Member, e);
                    inner->text = e.text;
                    inner->ival = 11;
                    inner->kids = std::move(e.kids);
                    inner->checked = cloneType(*ptrTy);
                    e.kids.clear();
                    e.kind = Expr::Kind::Unary;
                    e.text = "*";
                    e.ival = 0;
                    e.kids.push_back(std::move(inner));
                    return checkExpr(e);
                }
                r.type = cloneType(*f.type);
                r.lvalue = true;
                r.mod = isIntish(*r.type) || isPtr(*r.type) || isFp(*r.type) || r.type->kind == Type::Kind::Struct;
                return r;
            }
            if (std::string via = viaOtherBase(st, fname, false); !via.empty()) {
                // A data member of a base after the primary one: obj.__mb:<B>.x ([class.member.lookup]).
                e.kids[0] = toSubobject(std::move(e.kids[0]), e.text == "->", via, e);
                e.text = ".";
                return checkExpr(e);
            }
            if (scopeOf(st->tag + "::" + fname) == 0 && !hasSideEffects(*e.kids[0])) {
                // obj.s for a static data member s ([expr.ref] p6.1): the object is not read; the
                // member is the class's one object C::s.
                std::string q = st->tag + "::" + fname;
                e.kids.clear();
                e.kind = Expr::Kind::Name;
                e.text = q;
                return checkExpr(e);
            }
            if (std::string holder = anonHolder(st, fname); !holder.empty()) {
                // obj.i with i a member of an anonymous union member: obj.__anonN.i ([class.union.anon]).
                auto inner = mkE(Expr::Kind::Member, e);
                inner->text = e.text;
                inner->kids.push_back(std::move(e.kids[0]));
                inner->kids.push_back(mkName(holder, e));
                e.kids[0] = std::move(inner);
                e.text = ".";
                return checkExpr(e);
            }
            err(e.line, e.col, "struct has no field '" + fname + "'");
            return bad(e.line, e.col);
        }
        case Expr::Kind::Cast: {
            if (!need(0) || !e.ty) return bad(e.line, e.col);
            // static_cast<decltype(x) *>(p) ([dcl.type.decltype]): the type of x, worked out here
            if (hasDecltype(e.ty.get()) && !resolveDecltype(e.ty)) {
                err(e.line, e.col, "decltype of an expression that has no type");
                return bad(e.line, e.col);
            }
            if (e.ty->kind == Type::Kind::Reference && e.ty->rref && e.ty->inner &&
                e.ty->inner->kind == Type::Kind::Struct && !e.ty->inner->tag.empty()) {
                // static_cast<T &&>(x) of an object of class T: x as an xvalue ([expr.static.cast]
                // p3), written *&x with ival 5 as std::move's result is.
                ++quiet_;
                ET p = checkExpr(*e.kids[0]);
                --quiet_;
                const Type* pt = p.type.get();
                if (pt && pt->kind == Type::Kind::Reference && pt->inner) pt = pt->inner.get();
                const Type* want = canonOf(e.ty->inner.get());
                const Type* have = pt && pt->kind == Type::Kind::Struct ? canonOf(pt) : nullptr;
                if (!p.bad && (p.lvalue || p.xvalue) && want && have && want->tag == have->tag) {
                    auto addr = eUnary("&", std::move(e.kids[0]), e);
                    e.kind = Expr::Kind::Unary;
                    e.text = "*";
                    e.ival = 5;
                    e.ty.reset();
                    e.kids.clear();
                    e.kids.push_back(std::move(addr));
                    return checkExpr(e);
                }
            }
            ET refProbe;
            if (e.ty->kind == Type::Kind::Reference && !e.ty->rref && e.ty->inner &&
                e.ty->inner->kind == Type::Kind::Struct) {
                ++quiet_;
                refProbe = checkExpr(*e.kids[0]);
                --quiet_;
            }
            if (e.ty->kind == Type::Kind::Reference && !e.ty->rref && e.ty->inner &&
                e.ty->inner->kind == Type::Kind::Struct && !refProbe.bad && refProbe.lvalue) {
                // static_cast<B &>(d) ([expr.static.cast] p2, p4): *static_cast<B *>(&d), so the
                // address moves to a base subobject that is not at the start.
                auto ptrCast = mkE(Expr::Kind::Cast, e);
                ptrCast->ty = prim(Type::Kind::Pointer);
                ptrCast->ty->inner = cloneType(*e.ty->inner);
                ptrCast->kids.push_back(eUnary("&", std::move(e.kids[0]), e));
                e.kind = Expr::Kind::Unary;
                e.text = "*";
                e.ty.reset();
                e.kids.clear();
                e.kids.push_back(std::move(ptrCast));
                return checkExpr(e);
            }
            // (int)obj for a class with a conversion function: obj.operator int() first
            // ([expr.cast], [class.conv.fct]).
            if (e.ty->kind != Type::Kind::Struct && e.ty->kind != Type::Kind::Void)
                convertTo(*e.kids[0], e.ty.get(), Conv::Explicit);
            if (e.ty->kind == Type::Kind::Struct && !e.ty->tag.empty()) {
                // static_cast<std::string>(w) with W's (explicit) operator std::string ([expr.static.cast]
                // p4, [class.conv.fct] p2): w.operator std::string(), then the cast of a string.
                ++quiet_;
                ET src = decay(checkExpr(*e.kids[0]));
                --quiet_;
                const Type* sc = !src.bad && src.type && src.type->kind == Type::Kind::Struct ? canonOf(src.type.get()) : nullptr;
                const Type* tc = canonOf(e.ty.get());
                if (sc && tc && sc->tag != tc->tag && !derivedFrom(*sc, *tc))
                    convertIfNeeded(*e.kids[0], e.ty.get(), Conv::Explicit);
            }
            ET inner = decay(checkExpr(*e.kids[0]));
            if (inner.bad) return bad(e.line, e.col);
            if (e.ty->kind == Type::Kind::Struct && !e.ty->tag.empty() && inner.type && !inner.lvalue &&
                inner.type->kind == Type::Kind::Struct && sameType(*inner.type, *e.ty) && e.kids[0]->kind != Expr::Kind::Name) {
                // (T)e where e is already a T object made for the cast (a conversion function's
                // result, above): the cast is that object ([expr.static.cast] p4), so the node
                // becomes its operand.
                std::unique_ptr<Expr> k = std::move(e.kids[0]);
                e.kind = k->kind;
                e.text = k->text;
                e.ival = k->ival;
                e.litUnsigned = k->litUnsigned;
                e.litRank = k->litRank;
                e.argsRtl = k->argsRtl;
                e.objLast = k->objLast;
                e.kids = std::move(k->kids);
                e.ty = std::move(k->ty);
                e.checked = std::move(k->checked);
                return checkExprBody(e);
            }
            // (B *)d and (D *)b with B a base after the primary one: the address moves
            // ([expr.static.cast] p11, [expr.cast] p4).
            if (inner.type && (toBaseSubobject(e.kids[0], inner.type.get(), e.ty.get()) ||
                               fromBaseSubobject(e.kids[0], inner.type.get(), e.ty.get())))
                return checkExprBody(e);
            r.type = cloneType(*e.ty);
            r.nullc = inner.nullc && isIntish(*r.type);
            return r;
        }
        case Expr::Kind::Comma: {
            if (e.kids.empty()) return bad(e.line, e.col);
            if (e.ival == 7 && e.ty) {
                // A T(args) temporary: destroyed after the statement unless it initializes an object.
                TempInfo ti;
                ti.name = e.text;
                ti.type = cloneType(*e.ty);
                add(ti.name, cloneType(*e.ty), false, e.line, e.col);
                if (needsDtor(*e.ty)) {
                    ti.tag = e.ty->tag;
                    ti.flag = "__cf" + std::to_string(tempN_++);
                    add(ti.flag, std::make_unique<Type>(), false, e.line, e.col);
                    scopes_.back()[ti.flag].type.mut()->kind = Type::Kind::Int;
                    lastTempFlag_ = ti.flag;
                    lastTempName_ = ti.name;
                    lastTempTag_ = ti.tag;
                    lastTempRec_.clear();
                    if (ehActive()) {
                        ti.rec = "__cr" + std::to_string(tempN_++);
                        lastTempRec_ = ti.rec;
                        auto arr = std::make_unique<Type>();
                        arr->kind = Type::Kind::Array;
                        arr->inner = prim(Type::Kind::Long);
                        arr->bound = std::make_unique<Expr>();
                        arr->bound->kind = Expr::Kind::Int;
                        arr->bound->ival = 14;
                        add(ti.rec, std::move(arr), false, e.line, e.col);
                    }
                    auto first = std::move(e.kids[0]);
                    e.kids[0] = withFlag(std::move(first), e);
                }
                e.ival = 9;
                temps_.push_back(std::move(ti));
            }
            ET last = bad(e.line, e.col);
            for (auto& k : e.kids)
                if (k) last = decay(checkExpr(*k));
            last.lvalue = false;
            last.mod = false;
            return last;
        }
        case Expr::Kind::Brace:
            if (e.ival == 11 && e.ty) {
                // T{a, b, ..} of an aggregate that needs brace elision (made by the parser).
                auto want = cloneType(*e.ty);
                e.ty.reset();
                e.ival = 0;
                braceToTemp(e, *want);
                if (e.kind == Expr::Kind::Comma) return checkExpr(e);
            }
            err(e.line, e.col, "brace initializer is not an expression");
            return bad(e.line, e.col);
        }
        return bad(e.line, e.col);
    }

    // ---- temporaries made while checking (hidden locals, destroyed after the statement) ----
    struct TempInfo {
        std::string name;
        std::string tag;                 // class to destroy ("" = nothing to destroy)
        std::string flag;                // hidden int, set when the object was built (declared with it)
        std::string rec;                 // with exceptions: the unwinding record (14 longs) of the object
        std::unique_ptr<Type> type;      // set when the declaration still has to be inserted
        Pos2 pos;
        bool isStatic = false;           // declared static (static storage, no destructor here)
    };
    std::vector<TempInfo> temps_;
    int tempN_ = 0;
    std::string lastTempFlag_;  // the destruction flag of the temporary newTemp just made, or ""
    std::string lastTempRec_;   // its unwinding record, or ""
    std::string lastTempName_;
    std::string lastTempTag_;
    // "first, flag = 1 (, record the object)": the flag records that the object was built.
    std::unique_ptr<Expr> withFlag(std::unique_ptr<Expr> first, const Expr& at) {
        if (lastTempFlag_.empty()) return first;
        auto one = mkE(Expr::Kind::Int, at);
        one->ival = 1;
        auto set = mkE(Expr::Kind::Assign, at);
        set->text = "=";
        set->ival = 3;
        set->kids.push_back(mkName(lastTempFlag_, at));
        set->kids.push_back(std::move(one));
        auto c = mkE(Expr::Kind::Comma, at);
        c->kids.push_back(std::move(first));
        c->kids.push_back(std::move(set));
        if (!lastTempRec_.empty()) {
            // Record it for unwinding: rec[1] = 0, rec[2] = &object, rec[3] = destructor, push(rec).
            auto idx = [&](std::uint64_t k) {
                auto ix = mkE(Expr::Kind::Index, at);
                ix->kids.push_back(mkName(lastTempRec_, at));
                auto n = mkE(Expr::Kind::Int, at);
                n->ival = k;
                ix->kids.push_back(std::move(n));
                return ix;
            };
            auto toLong = [&](std::unique_ptr<Expr> x) {
                auto cst = mkE(Expr::Kind::Cast, at);
                cst->ty = prim(Type::Kind::Long);
                cst->kids.push_back(std::move(x));
                return cst;
            };
            auto zero = mkE(Expr::Kind::Int, at);
            c->kids.push_back(eAssignNode(idx(1), std::move(zero), at));
            c->kids.push_back(eAssignNode(idx(2), toLong(eUnary("&", mkName(lastTempName_, at), at)), at));
            auto it = canonStructs().find(lastTempTag_);
            const Param* dp = it == canonStructs().end() ? nullptr : findSpecial(it->second.get(), "<dtor>");
            if (dp) c->kids.push_back(eAssignNode(idx(3), toLong(mkName(dp->mangled, at)), at));
            auto push = mkE(Expr::Kind::Call, at);
            push->kids.push_back(mkName("__okay_eh_push", at));
            push->kids.push_back(mkName(lastTempRec_, at));
            c->kids.push_back(std::move(push));
        }
        return c;
    }
    // The temporary (a Comma made by the parser for T(args)) initializes an object or is returned:
    // nothing destroys it separately, and its unwinding record is dropped.
    void consumed(Expr& comma) {
        comma.ival = 8;
        bool hadRecord = false;
        for (TempInfo& t : temps_)
            if (t.name == comma.text) hadRecord = !t.rec.empty() && !t.tag.empty();
        eraseTemp(comma.text);
        if (hadRecord && comma.kids.size() >= 2) {
            auto pop = mkE(Expr::Kind::Call, comma);
            pop->kids.push_back(mkName("__okay_eh_pop", comma));
            comma.kids.insert(comma.kids.end() - 1, std::move(pop));
        }
    }
    // The result of each expression checked in the statement being checked, kept with what the
    // node was when it was checked (its serial, kind, text, value, type and children), so that a
    // node checked again unchanged is not checked again. Operators check their operands once as a
    // probe and once for real, one level after another: a chain a + b + c + ... or o << a << b
    // << ... was checked in time exponential in its length (a 24-term sum took 11 seconds, a 25-link
    // << chain in Components/NetworkSync.hpp several minutes). A probe's result (quiet) is used only
    // by another probe: a real check makes changes a probe does not (the hidden object of f().x,
    // test callmember26), so it checks the node itself. A real check's result serves both.
    struct Memo {
        std::uint64_t serial = 0;
        Expr::Kind kind = Expr::Kind::Int;
        std::string text;
        std::uint64_t ival = 0;
        const Type* ty = nullptr;
        std::vector<const Expr*> kids;
        bool real = false;
        ET et;
    };
    std::unordered_map<const Expr*, Memo> memo_;
    static bool sameNode(const Memo& m, const Expr& e) {
        if (m.serial != e.serial || m.kind != e.kind || m.ival != e.ival || m.ty != e.ty.get() || m.text != e.text ||
            m.kids.size() != e.kids.size())
            return false;
        for (std::size_t i = 0; i < m.kids.size(); ++i)
            if (m.kids[i] != e.kids[i].get()) return false;
        return true;
    }
    void remember(const Expr& e, const ET& r) {
        Memo& m = memo_[&e];
        m.serial = e.serial;
        m.kind = e.kind;
        m.text = e.text;
        m.ival = e.ival;
        m.ty = e.ty.get();
        m.kids.clear();
        for (const auto& k : e.kids) m.kids.push_back(k.get());
        m.real = quiet_ == 0;
        m.et = copyET(r);
    }
    // the type a checked node carries for the lowering
    void markChecked(Expr& e, const ET& r) {
        if (!r.type) return;
        if (finishedClassCopy(*r.type)) e.checked = classByName(*r.type);
        else e.checked = r.type;  // shared with the result, not copied
    }

    // A local object of the function being checked, named (not a parameter, a reference, a static
    // or a global): returning it moves it (the parser's return handling), it is not copied.
    bool ownLocal(const Expr& e) const {
        if (e.kind != Expr::Kind::Name || e.text.find("::") != std::string::npos) return false;
        int sc = scopeOf(e.text);
        if (sc <= 0) return false;
        if (curFn_ && curFn_->type)
            for (const Param& p : curFn_->type->params)
                if (p.name == e.text) return false;
        const auto& sym = scopes_[static_cast<std::size_t>(sc)].at(e.text);
        return sym.type && sym.type->kind == Type::Kind::Struct;
    }

    // f().member after the checker's rewrite: (hidden = f(), hidden.member). The member is an object
    // that lives to the end of the full expression, so it is copied as an lvalue is (by the copy
    // constructor), not taken over bytewise like a temporary ([expr.ref] p6.2).
    static bool subobjectOfTemp(const Expr& e) {
        return e.kind == Expr::Kind::Comma && e.ival == 0 && e.kids.size() >= 2 && e.kids.back() &&
               e.kids.back()->kind == Expr::Kind::Member;
    }

    static ET copyET(const ET& a) {
        ET r;
        r.type = a.type;  // shared (SharedType)
        r.lvalue = a.lvalue;
        r.mod = a.mod;
        r.nullc = a.nullc;
        r.bad = a.bad;
        r.xvalue = a.xvalue;
        r.nullptrLit = a.nullptrLit;
        r.line = a.line;
        r.col = a.col;
        return r;
    }
    static bool needsDtor(const Type& t) {
        if (t.kind != Type::Kind::Struct || t.tag.empty()) return false;
        auto it = canonStructs().find(t.tag);
        return it != canonStructs().end() && it->second && it->second->needDtor;
    }
    static bool hasUserCopy(const Type& t) {
        if (t.kind != Type::Kind::Struct || t.tag.empty()) return false;
        auto it = canonStructs().find(t.tag);
        if (it == canonStructs().end() || !it->second) return false;
        for (const Param& p : it->second->params) {
            if (p.name != "<ctor>" || !p.type || p.type->params.size() != 1) continue;
            const Type* a = p.type->params[0].type.get();
            if (a && a->kind == Type::Kind::Reference && a->inner && a->inner->kind == Type::Kind::Struct &&
                a->inner->tag == t.tag)
                return true;
        }
        return false;
    }
    // A hidden local of type t, declared before the statement being checked.
    std::string newTemp(const Type& t, const Expr& at, bool destroy, const std::string& named = std::string()) {
        TempInfo ti;
        ti.name = named.empty() ? "__ct" + std::to_string(tempN_++) : named;
        ti.type = cloneType(t);
        ti.pos.line = at.line;
        ti.pos.col = at.col;
        ti.pos.file = at.file;
        lastTempFlag_.clear();
        lastTempRec_.clear();
        if (destroy && needsDtor(t)) {
            ti.tag = t.tag;
            ti.flag = "__cf" + std::to_string(tempN_++);
            lastTempFlag_ = ti.flag;
            lastTempName_ = ti.name;
            lastTempTag_ = t.tag;
            if (ehActive()) {
                ti.rec = "__cr" + std::to_string(tempN_++);
                lastTempRec_ = ti.rec;
            }
            add(ti.flag, std::make_unique<Type>(), false, at.line, at.col);
            scopes_.back()[ti.flag].type.mut()->kind = Type::Kind::Int;
        }
        if (!ti.rec.empty()) {
            auto arr = std::make_unique<Type>();
            arr->kind = Type::Kind::Array;
            arr->inner = prim(Type::Kind::Long);
            arr->bound = std::make_unique<Expr>();
            arr->bound->kind = Expr::Kind::Int;
            arr->bound->ival = 14;
            add(ti.rec, std::move(arr), false, at.line, at.col);
        }
        add(ti.name, cloneType(t), false, at.line, at.col);
        std::string name = ti.name;
        temps_.push_back(std::move(ti));
        return name;
    }
    // The named temporary turned out to initialize an object: nothing destroys it separately.
    void eraseTemp(const std::string& name) {
        for (std::size_t i = 0; i < temps_.size(); ++i)
            if (temps_[i].name == name) {
                temps_[i].tag.clear();  // still declared (the flag is set), but not destroyed
                return;
            }
    }
    std::unique_ptr<Expr> eUnary(const char* op, std::unique_ptr<Expr> k, const Expr& at) {
        auto u = mkE(Expr::Kind::Unary, at);
        u->text = op;
        u->kids.push_back(std::move(k));
        return u;
    }
    std::unique_ptr<Expr> eAssignNode(std::unique_ptr<Expr> l, std::unique_ptr<Expr> r, const Expr& at) {
        auto a = mkE(Expr::Kind::Assign, at);
        a->text = "=";
        a->ival = 3;  // a plain copy: operator= is not used
        a->kids.push_back(std::move(l));
        a->kids.push_back(std::move(r));
        return a;
    }
    std::unique_ptr<Expr> eCommaNode(std::unique_ptr<Expr> a, std::unique_ptr<Expr> b, const Expr& at) {
        auto c = mkE(Expr::Kind::Comma, at);
        c->kids.push_back(std::move(a));
        c->kids.push_back(std::move(b));
        return c;
    }

    // An operand that is cheap and safe to check twice: a name, a member, an index or a dereference
    // built from those. (Checking a call twice is avoided; a chain would check itself too often.)
    // ---- Multiple inheritance (parser.cpp: a base after the primary one is the member
    // "__mb:<tag>", its subobject) ----
    // The subobject member of class st through which a member named n of a base after the primary
    // one is found (a data member, or a member function when 'method'), or "".
    std::string viaOtherBase(const Type* st, const std::string& n, bool method, int depth = 0) {
        if (!st || depth > 16) return "";
        for (const Param& m : st->params) {
            if (m.name.compare(0, 5, "__mb:") != 0 || !m.type) continue;
            const Type* b = canonOf(m.type.get());
            if (!b) continue;
            for (const Param& f : b->params)
                if (f.name == n && (method ? !f.mangled.empty() && !isSpecialName(f.name)
                                           : f.mangled.empty() && f.type && f.type->kind != Type::Kind::Function))
                    return m.name;
            if (!viaOtherBase(b, n, method, depth + 1).empty()) return m.name;
        }
        return "";
    }
    // obj.sub (or p->sub when arrow): the subobject member 'sub' of obj.
    std::unique_ptr<Expr> toSubobject(std::unique_ptr<Expr> obj, bool arrow, const std::string& sub, const Expr& at) {
        auto m = mkE(Expr::Kind::Member, at);
        m->text = arrow ? "->" : ".";
        m->kids.push_back(std::move(obj));
        m->kids.push_back(mkName(sub, at));
        return m;
    }

    // A pointer to, or an lvalue of, class 'from' used as its base class 'to' when that base is not
    // at the start of the object ([conv.ptr] p3, [dcl.init.ref] p5): the pointer moves to the base's
    // subobject and a null pointer stays null; the lvalue becomes the subobject member. True when e
    // was changed (the caller checks it again).
    bool toBaseSubobject(std::unique_ptr<Expr>& e, const Type* from, const Type* to) {
        if (!e || !from || !to) return false;
        bool ptr = false;
        if (from->kind == Type::Kind::Pointer && to->kind == Type::Kind::Pointer && from->inner && to->inner) {
            from = from->inner.get();
            to = to->inner.get();
            ptr = true;
        }
        if (from->kind != Type::Kind::Struct || to->kind != Type::Kind::Struct || from->tag.empty() ||
            to->tag.empty() || from->tag == to->tag)
            return false;
        std::vector<std::string> path = basePath(from->tag, to->tag);
        if (path.empty() || (path.size() == 1 && path[0].empty())) return false;
        Expr& pos = *e;  // (the node lives on inside the new expression)
        if (!ptr) {
            for (const std::string& sub : path) e = toSubobject(std::move(e), false, sub, pos);
            return true;
        }
        std::unique_ptr<Expr> first;
        std::unique_ptr<Expr> p;
        if (simpleOperand(*e)) {
            p = cloneExpr(*e);
        } else {
            auto pt = prim(Type::Kind::Pointer);
            pt->inner = cloneType(*from);
            std::string tmp = newTemp(*pt, pos, false);
            auto lhs = mkName(tmp, pos);
            first = eAssignNode(std::move(lhs), std::move(e), pos);
            p = mkName(tmp, pos);
        }
        std::unique_ptr<Expr> sub = toSubobject(cloneExpr(*p), true, path[0], pos);
        for (std::size_t k = 1; k < path.size(); ++k) sub = toSubobject(std::move(sub), false, path[k], pos);
        auto cond = mkE(Expr::Kind::Cond, pos);
        cond->kids.push_back(std::move(p));
        cond->kids.push_back(eUnary("&", std::move(sub), pos));
        auto null = mkE(Expr::Kind::Cast, pos);
        null->ty = prim(Type::Kind::Pointer);
        null->ty->inner = cloneType(*to);
        null->kids.push_back(mkE(Expr::Kind::Int, pos));
        cond->kids.push_back(std::move(null));
        e = first ? eCommaNode(std::move(first), std::move(cond), pos) : std::move(cond);
        return true;
    }

    // The other way, a pointer to base class 'from' cast to its derived class 'to' (the base not at
    // the start): (char *)p - offset of the subobject, a null pointer staying null. The caller's
    // cast then gives the type.
    bool fromBaseSubobject(std::unique_ptr<Expr>& e, const Type* from, const Type* to) {
        if (!e || !from || !to || from->kind != Type::Kind::Pointer || to->kind != Type::Kind::Pointer || !from->inner ||
            !to->inner || from->inner->kind != Type::Kind::Struct || to->inner->kind != Type::Kind::Struct ||
            from->inner->tag.empty() || to->inner->tag.empty() || from->inner->tag == to->inner->tag)
            return false;
        std::vector<std::string> path = basePath(to->inner->tag, from->inner->tag);
        if (path.empty() || (path.size() == 1 && path[0].empty())) return false;
        Expr& pos = *e;  // (the node lives on inside the new expression)
        auto charPtr = [&](std::unique_ptr<Expr> x) {
            auto c = mkE(Expr::Kind::Cast, pos);
            c->ty = prim(Type::Kind::Pointer);
            c->ty->inner = prim(Type::Kind::Char);
            c->kids.push_back(std::move(x));
            return c;
        };
        std::unique_ptr<Expr> first;
        std::unique_ptr<Expr> p;
        if (simpleOperand(*e)) {
            p = cloneExpr(*e);
        } else {
            std::string tmp = newTemp(*from, pos, false);
            auto lhs = mkName(tmp, pos);
            first = eAssignNode(std::move(lhs), std::move(e), pos);
            p = mkName(tmp, pos);
        }
        // &((D *)0)->sub...: the subobject's offset
        auto zero = mkE(Expr::Kind::Cast, pos);
        zero->ty = cloneType(*to);
        zero->kids.push_back(mkE(Expr::Kind::Int, pos));
        std::unique_ptr<Expr> sub = toSubobject(std::move(zero), true, path[0], pos);
        for (std::size_t k = 1; k < path.size(); ++k) sub = toSubobject(std::move(sub), false, path[k], pos);
        auto minus = mkE(Expr::Kind::Bin, pos);
        minus->text = "-";
        minus->kids.push_back(charPtr(cloneExpr(*p)));
        minus->kids.push_back(charPtr(eUnary("&", std::move(sub), pos)));
        auto back = mkE(Expr::Kind::Bin, pos);
        back->text = "+";
        back->kids.push_back(charPtr(mkE(Expr::Kind::Int, pos)));
        back->kids.push_back(std::move(minus));
        auto cond = mkE(Expr::Kind::Cond, pos);
        cond->kids.push_back(std::move(p));
        cond->kids.push_back(std::move(back));
        cond->kids.push_back(charPtr(mkE(Expr::Kind::Int, pos)));
        e = first ? eCommaNode(std::move(first), std::move(cond), pos) : std::move(cond);
        return true;
    }

    // Whether class st has a data member named n (its own or a base's copied into it).
    static bool dataMember(const Type* st, const std::string& n) {
        const Type* c = canonOf(st);
        if (!c) return false;
        for (const Param& p : c->params)
            if (p.name == n) return p.mangled.empty() && p.type && p.type->kind != Type::Kind::Function;
        return false;
    }
    // The hidden name of the anonymous union or struct member (__anonN) of class st that has a
    // member called name, or "" ([class.union.anon] p1).
    static std::string anonHolder(const Type* st, const std::string& name) {
        if (!st) return "";
        for (const Param& f : st->params) {
            if (f.name.compare(0, 6, "__anon") != 0 || !f.type || !f.mangled.empty()) continue;
            for (const Param& q : f.type->params)
                if (q.name == name || (q.name.compare(0, 6, "__anon") == 0 && !anonHolder(f.type.get(), name).empty()))
                    return f.name;
        }
        return "";
    }
    // f().m, f().a.b: a member (through '.') of a call result. The checker makes it a member of a
    // hidden object, (hidden = f(), hidden.m): an lvalue to the end of the full expression.
    static bool memberOfCall(const Expr& e) {
        if (e.kind != Expr::Kind::Member || e.text != "." || e.kids.size() != 2 || !e.kids[0]) return false;
        const Expr& o = *e.kids[0];
        return o.kind == Expr::Kind::Call || memberOfCall(o);
    }
    // f()->m, f()->a.b, f(x)->m->n: a member reached from a call through '->' or '.', so
    // f()->prog->global finds prog's operator-> ([over.ref]).
    static bool memberOfArrowCall(const Expr& e) {
        if (e.kind != Expr::Kind::Member || e.kids.size() != 2 || !e.kids[0]) return false;
        const Expr& o = *e.kids[0];
        return o.kind == Expr::Kind::Call || memberOfArrowCall(o);
    }
    static bool simpleOperand(const Expr& e) {
        switch (e.kind) {
        case Expr::Kind::Name: return true;
        case Expr::Kind::Member: return !e.kids.empty() && e.kids[0] && simpleOperand(*e.kids[0]);
        case Expr::Kind::Unary: return e.text == "*" && !e.kids.empty() && e.kids[0] && simpleOperand(*e.kids[0]);
        case Expr::Kind::Index:
            return e.kids.size() == 2 && e.kids[0] && e.kids[1] && simpleOperand(*e.kids[0]) &&
                   (e.kids[1]->kind == Expr::Kind::Int || e.kids[1]->kind == Expr::Kind::Name ||
                    // v[(size_t)i], v[idx[t * 3 + 1]]: an index with no side effects and no call
                    // (and objs[sl.index]: a member of a plain object)
                    ((e.kids[1]->kind == Expr::Kind::Cast || e.kids[1]->kind == Expr::Kind::Bin ||
                      e.kids[1]->kind == Expr::Kind::Index ||
                      (e.kids[1]->kind == Expr::Kind::Member && simpleOperand(*e.kids[1]))) &&
                     !hasSideEffects(*e.kids[1])));
        default: return false;
        }
    }

    // x[i++] = v, p[f()].m += v, *q++ = v: an assignment, ++ or -- of a class object named by an
    // lvalue whose subscript or pointer has side effects. The member operator is called on that
    // lvalue, so it is read once ([expr.ass] p1, [over.match.oper] p2: x[i++].operator=(v)). (Left
    // out, the assignment copied the bytes of a temporary made from v: s[i++] = "a" with
    // std::string s[] shared one buffer between elements.)
    static bool placeWithEffects(const Expr& e, const Expr& lhs) {
        if (e.kind != Expr::Kind::Assign && e.kind != Expr::Kind::Pre && e.kind != Expr::Kind::Post) return false;
        return lhs.kind == Expr::Kind::Index || lhs.kind == Expr::Kind::Member ||
               (lhs.kind == Expr::Kind::Unary && lhs.text == "*");
    }
    // Member f is operator op with one parameter: that parameter's type without references, else null.
    static const Type* oneParamOf(const Param& f, const std::string& op) {
        if (f.name != op || f.mangled.empty() || !f.type || f.type->params.size() != 1) return nullptr;
        const Type* pt = f.type->params[0].type.get();
        while (pt && pt->kind == Type::Kind::Reference && pt->inner) pt = pt->inner.get();
        return pt;
    }
    // A lambda expression anywhere in e: checking e makes the lambda's function, so e is not checked
    // twice just to learn its type.
    static bool holdsLambda(const Expr& e) {
        if (e.kind == Expr::Kind::Name && e.text.compare(0, 8, "\x01" "lambda:") == 0) return true;
        for (const auto& k : e.kids)
            if (k && holdsLambda(*k)) return true;
        return false;
    }
    // C++ operator overloading for member operators: "a + b" on an object whose class declares
    // operator+ becomes the call a.operator+(b). Written from ISO/IEC 14882 [over.match.oper]
    // (member candidates only; no non-member operators, no conversion sequences).
    // Returns false when the expression is left alone. Only a simple left operand is looked at.
    bool rewriteOperator(Expr& e) {
        std::string op;
        std::size_t lhsAt = 0;
        bool post = false;
        switch (e.kind) {
        case Expr::Kind::Bin:
        case Expr::Kind::Assign:
            if (e.kids.size() != 2 || (e.kind == Expr::Kind::Assign && e.ival == 3)) return false;
            op = "operator" + e.text;
            break;
        case Expr::Kind::Index:
            if (e.kids.size() != 2) return false;
            op = "operator[]";
            break;
        case Expr::Kind::Pre:
            if (e.kids.size() != 1) return false;
            op = "operator" + e.text;
            break;
        case Expr::Kind::Post:
            if (e.kids.size() != 1) return false;
            op = "operator" + e.text;
            post = true;
            break;
        case Expr::Kind::Unary:
            if (e.kids.size() != 1 || (e.text != "-" && e.text != "+" && e.text != "!" && e.text != "~" && e.text != "*"))
                return false;
            op = "operator" + e.text;
            break;
        case Expr::Kind::Call:
            // f(args) and obj.f(args) with f an object of a class with operator() (a std::function
            // member, [expr.call] p1, [over.call])
            // ... and v[i](args), m[k](args) with the element such an object ([expr.sub], [over.call]),
            // and T{}(args), T()(args), make()(args) on a class temporary (std::hash<T>{}(x)).
            // ... and (*p)(args), (*static_cast<C *>(o))(args) through a pointer to such an object.
            if (e.kids.empty() || !e.kids[0] ||
                (e.kids[0]->kind != Expr::Kind::Name && e.kids[0]->kind != Expr::Kind::Member &&
                 e.kids[0]->kind != Expr::Kind::Index && e.kids[0]->kind != Expr::Kind::Comma &&
                 e.kids[0]->kind != Expr::Kind::Call &&
                 !(e.kids[0]->kind == Expr::Kind::Unary && e.kids[0]->text == "*")))
                return false;
            op = "operator()";
            break;
        default: return false;
        }
        if (!e.kids[lhsAt]) return false;
        Expr& lhs = *e.kids[lhsAt];
        const bool simple = simpleOperand(lhs);
        // A left operand that is a call or another operator expression (a + b + c): check it once,
        // keep the result for the check that follows, and use it only for a class with the operator.
        // world().fn(args), get()->fn(args): a call of a member object of a call result.
        const bool callMember = (e.kind == Expr::Kind::Call && lhs.kind == Expr::Kind::Member && lhs.kids.size() == 2 &&
                                 lhs.kids[0] && (memberOfCall(lhs) || lhs.kids[0]->kind == Expr::Kind::Call)) ||
                                (e.kind == Expr::Kind::Call &&
                                 (lhs.kind == Expr::Kind::Index || lhs.kind == Expr::Kind::Comma || lhs.kind == Expr::Kind::Call ||
                                  (lhs.kind == Expr::Kind::Unary && lhs.text == "*")));
        if (!simple && e.kind != Expr::Kind::Bin && e.kind != Expr::Kind::Index && e.kind != Expr::Kind::Unary &&
            !callMember &&
            !((e.kind == Expr::Kind::Assign || e.kind == Expr::Kind::Pre || e.kind == Expr::Kind::Post) &&
              (lhs.kind == Expr::Kind::Call || lhs.kind == Expr::Kind::Member || lhs.kind == Expr::Kind::Index)) &&
            // *out++ = c with out an output iterator whose operator* gives the iterator itself
            // (ostreambuf_iterator, [ostreambuf.iter.ops]): the class's operator= on that result
            !(e.kind == Expr::Kind::Assign && lhs.kind == Expr::Kind::Unary && lhs.text == "*"))
            return false;  // (*s.begin(), -f(), Name() += x, ++Counter(): operators on a call result)
        if (!simple && lhs.kind != Expr::Kind::Call && lhs.kind != Expr::Kind::Bin && lhs.kind != Expr::Kind::Comma &&
            lhs.kind != Expr::Kind::Unary && lhs.kind != Expr::Kind::Cond && !memberOfCall(lhs) && !callMember &&
            // *it++, ++it == end: an operator on the result of a class's ++ or -- ([over.match.oper])
            !((lhs.kind == Expr::Kind::Pre || lhs.kind == Expr::Kind::Post) &&
              (e.kind == Expr::Kind::Bin || e.kind == Expr::Kind::Unary)) &&
            !((lhs.kind == Expr::Kind::Member || lhs.kind == Expr::Kind::Index) &&
              (e.kind == Expr::Kind::Index || e.kind == Expr::Kind::Assign || e.kind == Expr::Kind::Pre ||
               e.kind == Expr::Kind::Post || e.kind == Expr::Kind::Bin || e.kind == Expr::Kind::Unary)))
            return false;  // (a member of a call result: St().cats[k] = v, St().flag = true with State &St())
        if (e.kind == Expr::Kind::Call && lhs.text.compare(0, 1, "\x01") == 0) return false;
        ++quiet_;
        ET probe = checkExpr(lhs);
        --quiet_;
        if (!probe.bad && probe.type && probe.type->kind == Type::Kind::Reference && probe.type->inner &&
            probe.type->inner->kind == Type::Kind::Struct) {
            // A call that returns a reference to an object (f() != nullptr with T &f()): an lvalue.
            probe.type = cloneType(*probe.type->inner);
            probe.lvalue = true;
        }
        const bool usable = !probe.bad && probe.type && probe.type->kind == Type::Kind::Struct;
        const Type* st = usable ? canonOf(probe.type.get()) : nullptr;
        bool found = false;
        if (st)
            for (const Param& f : st->params)
                if (f.name == op && !f.mangled.empty()) found = true;
        if (found && e.kind == Expr::Kind::Bin && e.kids.size() == 2 && e.kids[1] && freeOps_.count(op)) {
            // Member and non-member candidates are considered together ([over.match.oper] p3): an
            // object on the right that no member operator takes (os << v with a non-member
            // operator<<(ostream &, const V &)) goes to the non-member one.
            Expr& rhs = *e.kids[1];
            ++quiet_;
            ET rt = checkExpr(rhs);
            --quiet_;
            const Type* rty = rt.bad || !rt.type ? nullptr : rt.type.get();
            if (rty && rty->kind == Type::Kind::Struct) {
                const Type* rc = canonOf(rty);
                bool fits = false;
                for (const Param& f : st->params) {
                    const Type* pt = oneParamOf(f, op);
                    if (!pt || pt->kind != Type::Kind::Struct) continue;
                    if (f.mangled.compare(0, 7, "\x01" "mtmpl:") == 0 && pt->tag.find('\x02') != std::string::npos &&
                        rc && (pt->tag[0] == '\x02' || (pt->tag.find('<') != std::string::npos &&
                                                        rc->tag.compare(0, pt->tag.find('<') + 1, pt->tag, 0,
                                                                        pt->tag.find('<') + 1) == 0))) {
                        // A member operator template whose parameter is the right operand's class
                        // template, or a template parameter itself (duration::operator<(const
                        // duration<R2, P2> &) for d < milliseconds(5000), with <string>'s
                        // non-member operator< also declared): it deduces, so it is a candidate.
                        fits = true;
                        continue;
                    }
                    const Type* pc = canonOf(pt);
                    if (rc && pc && (rc->tag == pc->tag || derivedFrom(*rc, *pc))) fits = true;
                    // A parameter class that a converting constructor makes from the right
                    // operand ([over.best.ics] p4, [class.conv.ctor]): tp + seconds(30) with
                    // time_point::operator+(const nanoseconds &) and duration's converting
                    // constructor template, beside a non-member operator+ of <string>.
                    if (!fits && userConvertible(*f.type->params[0].type, rt)) fits = true;
                    if (!fits && pc && rc && oneArgCtorTemplate(*pc)) fits = true;
                }
                if (!fits) found = false;
            }
        }
        if (found && e.kind == Expr::Kind::Assign && e.text == "=" && e.kids.size() == 2 && e.kids[1] &&
            !holdsLambda(*e.kids[1])) {
            // x = y with y of x's class (or a class derived from it) and no operator= of the class
            // taking one: the implicitly declared copy assignment ([class.copy.assign] p2), a copy
            // of the members here, not the class's operator=(char) of an output iterator.
            ++quiet_;
            ET rt = checkExpr(*e.kids[1]);
            --quiet_;
            const Type* rty = rt.bad || !rt.type ? nullptr : rt.type.get();
            if (rty && rty->kind == Type::Kind::Reference && rty->inner) rty = rty->inner.get();
            const Type* rc = rty && rty->kind == Type::Kind::Struct ? canonOf(rty) : nullptr;
            if (rc && (rc->tag == st->tag || derivedFrom(*rc, *st))) {
                bool copyOp = false;
                for (const Param& f : st->params) {
                    const Type* pt = oneParamOf(f, op);
                    if (pt && (pt->kind == Type::Kind::Struct || pt->kind == Type::Kind::Union)) copyOp = true;
                }
                if (!copyOp) found = false;
            }
        }
        // (typeid(x) became *(const type_info *)... when the probe checked it: a dereference too.)
        const bool refCall = lhs.kind == Expr::Kind::Call || lhs.kind == Expr::Kind::Member || subobjectOfTemp(lhs) ||
                             (e.kind == Expr::Kind::Call && lhs.kind == Expr::Kind::Index) ||
                             (lhs.kind == Expr::Kind::Unary && lhs.text == "*" && !lhs.kids.empty() && lhs.kids[0] &&
                              (lhs.kids[0]->kind == Expr::Kind::Call || lhs.kids[0]->kind == Expr::Kind::Cast ||
                               lhs.kids[0]->kind == Expr::Kind::Cond ||  // *(c ? &x : &y)
                               // *f() with f returning a class whose operator* the probe called:
                               // *(tmp = f(), &tmp.operator*()), an lvalue ((*v.AsMap())[k]).
                               lhs.kids[0]->kind == Expr::Kind::Comma));
        if (!simple && found && !probe.lvalue && subobjectOfTemp(*e.kids[lhsAt])) {
            // f().m op x: m is a member of the hidden object of f(), destroyed with it at the end
            // of the full expression; the operator is called on m in place, *(.., &tmp.m). (A copy
            // of m's bytes in another hidden local was destroyed too: m's resources twice.)
            Expr& c = *e.kids[lhsAt];
            c.kids.back() = eUnary("&", std::move(c.kids.back()), e);
            e.kids[lhsAt] = eUnary("*", std::move(e.kids[lhsAt]), e);
            probe.lvalue = true;
        } else if (!simple && !(found && probe.lvalue && (refCall || placeWithEffects(e, lhs)))) {
            // (A call that returns a reference to an object, *f() inside, is an lvalue: the member
            // call below is made on it directly.)
            if (probe.bad) return false;
            if (!found || probe.lvalue) return false;
            // An object that is not an lvalue (the result of a call): put it in a hidden local and
            // call the operator on that. A T(args) temporary already is one: use it as it is.
            std::string tmp;
            std::unique_ptr<Expr> assign;
            if (e.kids[lhsAt]->kind == Expr::Kind::Comma && e.kids[lhsAt]->ival == 9 && !e.kids[lhsAt]->text.empty()) {
                tmp = e.kids[lhsAt]->text;
                assign = std::move(e.kids[lhsAt]);
            } else {
                tmp = newTemp(*probe.type, e, true);
                assign = withFlag(eAssignNode(mkName(tmp, e), std::move(e.kids[lhsAt]), e), e);
            }
            auto member = mkE(Expr::Kind::Member, e);
            member->text = ".";
            member->kids.push_back(mkName(tmp, e));
            member->kids.push_back(mkName(op, e));
            auto call = mkE(Expr::Kind::Call, e);
            call->kids.push_back(std::move(member));
            for (std::size_t i = 1; i < e.kids.size(); ++i) call->kids.push_back(std::move(e.kids[i]));
            std::unique_ptr<Expr> last = std::move(call);
            std::unique_ptr<Expr> assignResult;
            // The result type of the operator the call will choose ([over.match.oper]): with
            // overloads (Quat * Quat beside Quat * Vec3) the arguments decide, not the last one
            // declared (qy * qx * qz kept its result in a Vec3).
            std::vector<const Param *> opCands;
            for (const Param& f : st->params)
                if (f.name == op && !f.mangled.empty() && f.type) opCands.push_back(&f);
            const Param* chosenOp = opCands.size() > 1 ? pickOverload(opCands, *last, 1) : (opCands.empty() ? nullptr : opCands[0]);
            const Type* opRet = chosenOp ? chosenOp->type->inner.get() : nullptr;
            // f() @ g() with f()'s object kept in a hidden local: g() goes first, as on an lvalue
            // (objLast). Its result is kept in a hidden local of its own before f() runs, when the
            // operator takes it by reference or it is a number (no copy of an object is added).
            std::unique_ptr<Expr> rhsFirst;
            const bool rtlOp = (e.kind == Expr::Kind::Bin && operandsRtl(e.text)) || e.kind == Expr::Kind::Assign;
            if (rtlOp && chosenOp && last->kids.size() == 2 && last->kids[1] && last->kids[1]->kind == Expr::Kind::Call &&
                !holdsLambda(*last->kids[1]) && chosenOp->type && !chosenOp->type->params.empty()) {
                const Type* pt = chosenOp->type->params.back().type.get();
                ++quiet_;
                ET rp = checkExpr(*last->kids[1]);
                --quiet_;
                const bool num = rp.type && (rp.type->kind == Type::Kind::Int || rp.type->kind == Type::Kind::Long ||
                                             rp.type->kind == Type::Kind::Char || rp.type->kind == Type::Kind::Bool ||
                                             rp.type->kind == Type::Kind::Double || rp.type->kind == Type::Kind::Float);
                // (by value: only a class whose copy nobody sees, no destructor and no copy constructor)
                const bool obj = rp.type && rp.type->kind == Type::Kind::Struct && pt &&
                                 (pt->kind == Type::Kind::Reference || (!needsDtor(*rp.type) && !hasUserCopy(*rp.type)));
                if (!rp.bad && !rp.lvalue && (num || obj)) {
                    std::string rt = newTemp(*rp.type, e, true);
                    rhsFirst = withFlag(eAssignNode(mkName(rt, e), std::move(last->kids[1]), e), e);
                    last->kids[1] = mkName(rt, e);
                }
            }
            if (opRet && opRet->kind == Type::Kind::Struct) {
                // An object result is kept in a hidden local too, so the whole expression is an
                // address-bearing name like any other object.
                std::string res = newTemp(*opRet, e, false);
                assignResult = eAssignNode(mkName(res, e), std::move(last), e);
                last = mkName(res, e);
            }
            // A reference result stays an lvalue ([expr.call] p14): *(tmp = x, &tmp.op()). (*(it - 1)
            // gave a copy of the element, so swap(*j, *(j - 1)) in sort swapped two copies.)
            const bool refRet = opRet && opRet->kind == Type::Kind::Reference;
            if (refRet) last = eUnary("&", std::move(last), e);
            auto both = eCommaNode(std::move(assign), std::move(last), e);
            if (assignResult) both->kids.insert(both->kids.begin() + 1, std::move(assignResult));
            if (rhsFirst) both->kids.insert(both->kids.begin(), std::move(rhsFirst));
            if (refRet) {
                e.kind = Expr::Kind::Unary;
                e.text = "*";
                e.ival = 0;
                e.kids.clear();
                e.kids.push_back(std::move(both));
                return true;
            }
            e.kind = Expr::Kind::Comma;
            e.text.clear();
            e.ival = 0;
            e.kids = std::move(both->kids);
            return true;
        }
        if (probe.bad || !usable || !st) return false;
        if (!found || !probe.lvalue) return false;
        auto member = mkE(Expr::Kind::Member, e);
        member->text = ".";
        member->kids.push_back(std::move(e.kids[lhsAt]));
        member->kids.push_back(mkName(op, e));
        std::vector<std::unique_ptr<Expr>> kids;
        kids.push_back(std::move(member));
        for (std::size_t i = 1; i < e.kids.size(); ++i) kids.push_back(std::move(e.kids[i]));
        if (post) {
            auto zero = mkE(Expr::Kind::Int, e);
            kids.push_back(std::move(zero));
        }
        // a @ b as a.operator@(b): b first, then a, as g++ (operandsRtl); a = b and a @= b too (C++17:
        // the right operand is sequenced before the left, [expr.ass] p1, [over.match.oper] p2).
        const bool rtl = (e.kind == Expr::Kind::Bin && operandsRtl(e.text)) || e.kind == Expr::Kind::Assign;
        e.kids = std::move(kids);
        e.kind = Expr::Kind::Call;
        e.text.clear();
        if (rtl) e.argsRtl = e.objLast = true;
        return true;
    }
    // The binary operators whose overloaded operands go right first, as g++ evaluates them on x86-64
    // (unspecified, [expr.call] p8); not << and >>, whose left operand is sequenced first in C++17
    // ([expr.shift] p4, [over.match.oper] p2), nor && || , ->*, which never become calls this way.
    static bool operandsRtl(const std::string& op) {
        return op != "<<" && op != ">>" && op != "&&" && op != "||" && op != "," && op != "->*";
    }

    // Non-member operators ([over.match.oper] p3, the non-member candidates; [basic.lookup.argdep]):
    // "s * v" with no member operator* in v's class becomes the call operator*(s, v) when a
    // function of that name is declared in the current namespace, an enclosing one, or the
    // namespace of a class operand (argument-dependent lookup). A candidate is viable when it takes
    // as many arguments, every class operand meets a parameter of the same class (by value or
    // reference) and every other operand meets a parameter that is not a class; the call then
    // chooses among the overloads of the name as any call does. Operators on two numbers, and
    // &&, || and the comma, are never rewritten.
    std::set<std::string> freeOps_;  // short names ("operator*") of every non-member operator seen
    // e (an operator expression) becomes the call callee(operands).
    bool toOperatorCall(Expr& e, const std::string& callee, std::size_t arity) {
        // operator@(a, b): b first, as a written call's arguments (operandsRtl)
        const bool rtl = arity == 2 && e.kind == Expr::Kind::Bin && operandsRtl(e.text);
        std::vector<std::unique_ptr<Expr>> kids;
        kids.push_back(mkName(callee, e));
        for (std::size_t i = 0; i < arity; ++i) kids.push_back(std::move(e.kids[i]));
        e.kind = Expr::Kind::Call;
        e.text.clear();
        e.ival = 0;
        e.kids = std::move(kids);
        e.checked.reset();
        if (rtl) e.argsRtl = true;
        return true;
    }
    bool rewriteFreeOperator(Expr& e) {
        std::size_t arity = 0;
        if (e.kind == Expr::Kind::Bin && e.kids.size() == 2) arity = 2;
        else if (e.kind == Expr::Kind::Unary && e.kids.size() == 1 &&
                 (e.text == "-" || e.text == "+" || e.text == "!" || e.text == "~"))
            arity = 1;
        if (arity == 0 || e.text == "&&" || e.text == "||" || e.text == ",") return false;
        std::string op = "operator" + e.text;
        const bool tmplOp = funcTemplateSigs().count(op) > 0;  // template <class T> bool operator==(..)
        if (!freeOps_.count(op) && !tmplOp) return false;
        for (std::size_t i = 0; i < arity; ++i)
            if (!e.kids[i]) return false;
        // The operand types, probed quietly (a probe's result is kept for other probes, memo_).
        std::vector<ET> types;
        bool anyClass = false;
        for (std::size_t i = 0; i < arity; ++i) {
            Expr& k = *e.kids[i];
            if (!simpleOperand(k) && k.kind != Expr::Kind::Int && k.kind != Expr::Kind::Float &&
                k.kind != Expr::Kind::Char && k.kind != Expr::Kind::String && k.kind != Expr::Kind::Call &&
                k.kind != Expr::Kind::Bin && k.kind != Expr::Kind::Comma && k.kind != Expr::Kind::Unary &&
                k.kind != Expr::Kind::Cast && k.kind != Expr::Kind::Member && k.kind != Expr::Kind::Cond)
                return false;  // (f().name + x: a member of a call result too; "k" + (c ? s : t))
            ++quiet_;
            ET t = checkExpr(k);
            --quiet_;
            if (t.bad || !t.type) return false;
            types.push_back(std::move(t));
            if (types.back().type && types.back().type->kind == Type::Kind::Struct) anyClass = true;
            // (an operand of an enumeration type finds operator functions too, [over.match.oper] p1)
            if (types.back().type && !types.back().type->enumOf.empty()) anyClass = true;
        }
        if (!anyClass) return false;
        auto bare = [](const Type* t) {
            while (t && t->kind == Type::Kind::Reference && t->inner) t = t->inner.get();
            return t;
        };
        auto viable = [&](const Type* fn) {
            if (!fn || fn->kind != Type::Kind::Function || fn->params.size() != arity) return false;
            for (std::size_t i = 0; i < arity; ++i) {
                const Type* pt = bare(fn->params[i].type.get());
                const Type* at = types[i].type.get();
                if (!pt || !at) return false;
                bool pc = pt->kind == Type::Kind::Struct, ac = at->kind == Type::Kind::Struct;
                if (pc != ac) return false;
                if (pc) {
                    // the same class, or a class derived from the parameter's ([over.best.ics] p6)
                    const Type* a = canonOf(at);
                    const Type* b = canonOf(pt);
                    if (!a || !b || (a->tag != b->tag && !derivedFrom(*a, *b))) return false;
                } else if (!pt->enumOf.empty() || !at->enumOf.empty()) {
                    // an enumeration parameter takes only its own enumeration; a number parameter
                    // an unscoped enumeration's value (enumFit)
                    if (enumFit(*pt, *at) == -1) return false;
                }
            }
            // A candidate with no class or enumeration parameter is no operator function for
            // these operands ([over.match.oper] p3.2).
            bool own = false;
            for (std::size_t i = 0; i < arity; ++i) {
                const Type* pt = bare(fn->params[i].type.get());
                if (pt && (pt->kind == Type::Kind::Struct || !pt->enumOf.empty())) own = true;
            }
            return own;
        };
        std::vector<std::string> names;
        auto addScopes = [&](std::string scope) {
            for (;;) {
                names.push_back(scope.empty() ? op : scope + "::" + op);
                if (scope.empty()) break;
                std::size_t cut = scope.rfind("::");
                scope = cut == std::string::npos ? std::string() : scope.substr(0, cut);
            }
        };
        addScopes(inNs_);
        for (const ET& t : types) {
            if (t.type && !t.type->enumOf.empty()) {
                // the enumeration's namespace (argument-dependent lookup, [basic.lookup.argdep] p2)
                std::size_t cut = t.type->enumOf.rfind("::");
                if (cut != std::string::npos) addScopes(t.type->enumOf.substr(0, cut));
                continue;
            }
            if (!t.type || t.type->kind != Type::Kind::Struct) continue;
            const Type* c = canonOf(t.type.get());
            std::string tag = c ? c->tag : t.type->tag;
            std::size_t lt = tag.find('<');
            std::size_t cut = tag.rfind("::", lt == std::string::npos ? std::string::npos : lt);
            if (cut != std::string::npos) addScopes(tag.substr(0, cut));
        }
        for (const std::string& name : names) {
            bool ok = false;
            auto ov = overloads_.find(name);
            if (ov != overloads_.end()) {
                for (const Param& p : ov->second)
                    if (viable(p.type.get())) ok = true;
            } else {
                auto f = scopes_.front().find(name);
                ok = f != scopes_.front().end() && f->second.func && viable(f->second.type.get());
            }
            if (!ok) continue;
            return toOperatorCall(e, name, arity);
        }
        if (tmplOp) {
            // Non-member operator templates ([over.match.oper] p3, [temp.deduct.call]): a candidate
            // is viable when its parameters deduce from the operands; the call then goes through
            // the function template call, which chooses among them ("\x01tmpl:operator==").
            bool any = false;
            for (int k = 0; !any; ++k) {
                std::string key = k == 0 ? op : op + "#" + std::to_string(k);
                auto it = funcTemplateSigs().find(key);
                if (it == funcTemplateSigs().end()) break;
                const TemplateSig& cand = it->second;
                if (!cand.fn || cand.fn->params.size() != arity) continue;
                std::vector<std::unique_ptr<Type>> b(cand.names.size());
                bool ok = true;
                for (std::size_t i = 0; i < arity && ok; ++i) {
                    const Type* pt = cand.fn->params[i].type.get();
                    if (pt && !deduceArg(*pt, types[i], cand, b)) ok = false;
                    if (pt && ok && !hasPlaceholder(*pt) && fitScore(*pt, decay(copyET(types[i]))) < 0) ok = false;
                    // A parameter of a class template (const basic_string<C> &) takes only a class:
                    // a number gives no deduction for it ([temp.deduct.call] p4), so x + 1 with x
                    // of a class that converts to int is no use of operator+(C, const basic_string<C> &).
                    const Type* pb = bare(pt);
                    const Type* ab = bare(types[i].type.get());
                    // (and only an instance of that template, or a class with a base, which may be one)
                    if (pt && ok && pb && pb->kind == Type::Kind::Struct && !pb->tag.empty() && pb->tag[0] != '\x02' &&
                        pb->tag.find('\x02') != std::string::npos && pb->tag.find('<') != std::string::npos) {
                        const Type* ac = ab && ab->kind == Type::Kind::Struct ? canonOf(ab) : nullptr;
                        if (!ac) {
                            ok = false;
                        } else if (ac->base.empty()) {
                            const std::string name = pb->tag.substr(0, pb->tag.find('<') + 1);
                            const std::string& at = ac->tag;
                            const std::size_t lt = at.find('<');
                            const std::size_t start = lt == std::string::npos ? std::string::npos : at.rfind("::", lt);
                            const std::size_t from = start == std::string::npos ? 0 : start + 2;
                            if (lt == std::string::npos || at.compare(from, name.size(), name) != 0) ok = false;
                        }
                    }
                }
                for (std::size_t i = 0; i < b.size() && ok; ++i)
                    if (!b[i]) ok = false;
                any = ok;
            }
            if (!any) return false;
            return toOperatorCall(e, "\x01" "tmpl:" + op, arity);
        }
        return false;
    }

    // a.*pm and p->*pm with pm a pointer to a data member (T C::*, kept as offset + 1):
    // *(T *)((char *)&a + (long)pm - 1) ([expr.mptr.oper]).
    // (o.*pf)(args) and (p->*pf)(args) with pf a pointer to member function, R (C::*)(A...): pf is
    // the address of the parser's __okay_pmf_ function for the member (memberFunctionPointer), so
    // the call is ((R (*)(C *, A...))pf)(&o or p, args) ([expr.mptr.oper] p6).
    // The pointer-to-member type T C::* of a checked operand (also through a reference), or null.
    static const Type* memberPointerOf(const ET& pm) {
        const Type* pt = pm.type.get();
        if (pt && pt->kind == Type::Kind::Reference && pt->inner) pt = pt->inner.get();
        if (pm.bad || !pt || pt->kind != Type::Kind::Pointer || pt->memberOf.empty() || !pt->inner) return nullptr;
        return pt;
    }
    void callMemberFunctionPointer(Expr& e) {
        Expr& b = *e.kids[0];
        ++quiet_;
        ET pm = checkExpr(*b.kids[1]);
        --quiet_;
        const Type* pt = memberPointerOf(pm);
        if (!pt || pt->inner->kind != Type::Kind::Function) return;
        auto fnT = cloneType(*pt->inner);
        Param self;
        self.name = "__pmself";
        auto cls = prim(Type::Kind::Struct);
        cls->tag = pt->memberOf;
        self.type = ptrTo(std::move(cls));
        fnT->params.insert(fnT->params.begin(), std::move(self));
        auto cast = mkE(Expr::Kind::Cast, b);
        cast->ty = ptrTo(std::move(fnT));
        cast->kids.push_back(std::move(b.kids[1]));
        std::unique_ptr<Expr> obj = std::move(b.kids[0]);
        if (b.text == ".*") obj = eUnary("&", std::move(obj), b);
        std::vector<std::unique_ptr<Expr>> kids;
        kids.push_back(std::move(cast));
        kids.push_back(std::move(obj));
        for (std::size_t i = 1; i < e.kids.size(); ++i) kids.push_back(std::move(e.kids[i]));
        e.kids = std::move(kids);
    }
    void rewriteMemberPointer(Expr& e) {
        ++quiet_;
        ET pm = checkExpr(*e.kids[1]);
        --quiet_;
        const Type* pt = memberPointerOf(pm);
        if (!pt) {
            err(e.line, e.col, "the right operand of '" + e.text + "' is not a pointer to a data member");
            return;
        }
        auto toT = cloneType(*pt);
        toT->memberOf.clear();
        auto charP = prim(Type::Kind::Pointer);
        charP->inner = prim(Type::Kind::Char);
        auto cast = [&](std::unique_ptr<Type> t, std::unique_ptr<Expr> x) {
            auto c = mkE(Expr::Kind::Cast, e);
            c->ty = std::move(t);
            c->kids.push_back(std::move(x));
            return c;
        };
        auto bin = [&](const char* op, std::unique_ptr<Expr> a, std::unique_ptr<Expr> b) {
            auto n = mkE(Expr::Kind::Bin, e);
            n->text = op;
            n->kids.push_back(std::move(a));
            n->kids.push_back(std::move(b));
            return n;
        };
        auto obj = std::move(e.kids[0]);
        if (e.text == ".*") obj = eUnary("&", std::move(obj), e);
        auto one = mkE(Expr::Kind::Int, e);
        one->ival = 1;
        auto at = bin("-", bin("+", cast(std::move(charP), std::move(obj)), cast(prim(Type::Kind::Long), std::move(e.kids[1]))),
                      std::move(one));
        auto ptr = cast(std::move(toT), std::move(at));
        e.kind = Expr::Kind::Unary;
        e.text = "*";
        e.ival = 0;
        e.kids.clear();
        e.kids.push_back(std::move(ptr));
    }

    // x->m where x is an object of a class with operator->: (x.operator->())->m ([over.ref]). The
    // result is a pointer here (an operator-> that returns another class is not followed further).
    void rewriteArrow(Expr& e) {
        Expr& lhs = *e.kids[0];
        if (!simpleOperand(lhs) && lhs.kind != Expr::Kind::Call && !memberOfCall(lhs) && !memberOfArrowCall(lhs)) return;
        ++quiet_;
        ET probe = checkExpr(lhs);
        --quiet_;
        const Type* pt = probe.type.get();
        if (pt && pt->kind == Type::Kind::Reference && pt->inner) pt = pt->inner.get();
        if (probe.bad || !pt || pt->kind != Type::Kind::Struct) return;
        const Type* st = canonOf(pt);
        bool found = false;
        if (st)
            for (const Param& f : st->params)
                if (f.name == "operator->" && !f.mangled.empty()) found = true;
        if (!found) return;
        auto member = mkE(Expr::Kind::Member, e);
        member->text = ".";
        member->kids.push_back(std::move(e.kids[0]));
        member->kids.push_back(mkName("operator->", e));
        auto call = mkE(Expr::Kind::Call, e);
        call->kids.push_back(std::move(member));
        e.kids[0] = std::move(call);
    }

    // closure.operator F*() of a lambda with no captures (closureToPointer's conversion function):
    // the function it returns, by name, so a table of them is constant data ([expr.const] p11: the
    // address of a function), static const Fn fns[] = {[](..) {..}, ..} (JavaScript/JsLibString.cpp:370).
    void constantClosurePointer(Expr& k) {
        // (the checked call: __lambda_N_conv(&closure))
        if (k.kind != Expr::Kind::Call || k.kids.size() != 2 || !k.kids[0] || k.kids[0]->kind != Expr::Kind::Name)
            return;
        const std::string& conv = k.kids[0]->text;
        if (conv.size() < 6 || conv.compare(0, 8, "__lambda") != 0 || conv.compare(conv.size() - 5, 5, "_conv") != 0)
            return;
        const std::string thunk = conv.substr(0, conv.size() - 5) + "_fp";
        if (!scopes_.front().count(thunk)) return;
        k.kind = Expr::Kind::Name;
        k.text = thunk;
        k.ival = 0;
        k.kids.clear();
        k.checked.reset();
        checkExpr(k);
    }
    // An object of a class with a conversion function used where a number or pointer is needed:
    // e becomes e.operator T() (the first conversion function the class has). Only an lvalue
    // object is converted (a call result is not), and the result is not converted again.
    // A generic lambda with no captures where a pointer to a function is wanted ([expr.prim.lambda.closure]
    // p8: its conversion function template deduces the auto parameters from the pointer's parameter
    // types): the instance for those types, called through a function that passes no closure
    // object, like closureToPointer's. e becomes that function's name.
    bool genericToPointer(Expr& e, const Type* want) {
        if (!want) return false;
        if (want->kind == Type::Kind::Reference && want->inner) want = want->inner.get();
        if (want->kind != Type::Kind::Pointer || !want->inner || want->inner->kind != Type::Kind::Function) return false;
        ++quiet_;
        ET probe = checkExpr(e);
        --quiet_;
        if (probe.bad || !probe.type || probe.type->kind != Type::Kind::Struct) return false;
        auto git = generic_.find(probe.type->tag);
        if (git == generic_.end() || !git->second.caps.empty() || !tu_) return false;
        const Decl& proto = *tu_->lambdas[git->second.idx].fn;
        const Type& fnT = *want->inner;
        if (!proto.type || fnT.params.size() + 1 != proto.type->params.size()) return false;
        std::vector<std::unique_ptr<Type>> types;
        for (std::size_t i = 0; i < fnT.params.size(); ++i) {
            if (!fnT.params[i].type || !proto.type->params[i + 1].type) return false;
            ET a;
            a.type = cloneType(*fnT.params[i].type);
            a.lvalue = fnT.params[i].type->kind == Type::Kind::Reference;
            auto t = autoParam(*proto.type->params[i + 1].type, a);
            if (!t) return false;
            types.push_back(std::move(t));
        }
        const std::string tag = probe.type->tag;
        const std::string inst = genericInstanceOf(tag, std::move(types), e);
        if (inst.empty()) return false;
        const std::string thunkName = inst + "_fp";
        if (!scopes_.front().count(thunkName)) {
            Decl* fn = nullptr;
            for (auto& d : lambdaDecls_)
                if (d && d->name == inst) fn = d.get();
            if (!fn || !fn->type || fn->type->params.empty() || !fn->type->params[0].type) return false;
            auto thunk = noClosureThunk(thunkName, *fn, fnT, e);
            checkFunctionNow(*thunk);
            lambdaDecls_.push_back(std::move(thunk));
        }
        e.kind = Expr::Kind::Name;
        e.text = thunkName;
        e.ival = 0;
        e.kids.clear();
        e.ty.reset();
        e.checked.reset();
        return true;
    }
    // How an object is converted ([class.conv.fct] p2): implicitly (copy-initialization, an
    // argument, an operand), contextually to bool (a condition, !, &&, ||, the first operand of
    // ?:, [conv] p4), or explicitly (a cast). An explicit conversion function counts only for the
    // last two.
    enum class Conv { Implicit, ToBool, Explicit };
    // convertIfNeeded, or genericToPointer when the wanted type is a pointer to a function.
    // f or &f naming a set of overloaded functions where a pointer to function (or a reference
    // to one) is wanted: the one whose type is the target's ([over.over] p1-p2). The name is set
    // to that overload's internal name.
    void overloadByTarget(Expr& e, const Type* want) {
        if (!want) return;
        if (want->kind == Type::Kind::Reference && want->inner) want = want->inner.get();
        if (want->kind == Type::Kind::Pointer && want->inner) want = want->inner.get();
        if (want->kind != Type::Kind::Function) return;
        Expr* n = &e;
        if (n->kind == Expr::Kind::Unary && n->text == "&" && n->kids.size() == 1 && n->kids[0]) n = n->kids[0].get();
        if (n->kind != Expr::Kind::Name || n->text.empty() || n->text[0] == '\x01') return;
        auto pick = [&](const std::string& name) {
            auto set = overloads_.find(name);
            if (set == overloads_.end()) return false;
            for (const Param& p : set->second)
                if (p.type && p.type->kind == Type::Kind::Function && sameSignature(*p.type, *want) &&
                    p.type->inner && want->inner && sameType(*p.type->inner, *want->inner)) {
                    n->text = p.mangled;
                    n->checked.reset();
                    e.checked.reset();
                    return true;
                }
            return false;
        };
        if (pick(n->text)) return;
        ++quiet_;
        checkExpr(*n);  // (the name as the checker resolves it: N::f, C::f)
        --quiet_;
        pick(n->text);
    }
    // A new node with e's contents (kind, text, value, place, children, type), to put under e when
    // e becomes a node around it (a conversion call or a cast).
    static std::unique_ptr<Expr> takeNode(Expr& e) {
        auto self = std::make_unique<Expr>();
        self->kind = e.kind;
        self->text = e.text;
        self->ival = e.ival;
        self->litUnsigned = e.litUnsigned;
        self->litRank = e.litRank;
        self->argsRtl = e.argsRtl;
        self->objLast = e.objLast;
        self->line = e.line;
        self->col = e.col;
        self->file = e.file;
        self->kids = std::move(e.kids);
        self->ty = std::move(e.ty);
        return self;
    }
    void convertTo(Expr& e, const Type* want, Conv how = Conv::Implicit) {
        overloadByTarget(e, want);
        if (!genericToPointer(e, want)) convertIfNeeded(e, want, how);
        if (want && want->kind == Type::Kind::Bool && how == Conv::Implicit) {
            // A pointer to bool, the boolean conversion ([conv.bool]): null is false, any other
            // value true. It becomes (bool)e, so the value is 0 or 1 (bool b = p; return p; f(p)
            // for a bool parameter).
            ++quiet_;
            ET v = decay(checkExpr(e));
            --quiet_;
            if (v.bad || !v.type || (v.type->kind != Type::Kind::Pointer && v.type->kind != Type::Kind::Function)) return;
            auto self = takeNode(e);
            e.kind = Expr::Kind::Cast;
            e.text.clear();
            e.ival = 0;
            e.kids.clear();
            e.kids.push_back(std::move(self));
            e.ty = prim(Type::Kind::Bool);
            e.checked.reset();
        }
    }
    // The class has a conversion function (operator T, [class.conv.fct]).
    bool hasConversionFn(const Type& cls) {
        const Type* st = canonOf(&cls);
        if (!st) return false;
        for (const Param& f : st->params)
            if (f.name.compare(0, 9, "operator ") == 0 && !f.mangled.empty()) return true;
        return false;
    }
    // The class has a conversion function, explicit or not, to class 'to' or a reference to it.
    bool conversionFnTo(const Type& cls, const Type& to) {
        const Type* st = canonOf(&cls);
        if (!st) return false;
        for (const Param& f : st->params) {
            if (f.name.compare(0, 9, "operator ") != 0 || f.mangled.empty() || !f.type || !f.type->inner) continue;
            const Type* rt = f.type->inner.get();
            if (rt->kind == Type::Kind::Reference && rt->inner) rt = rt->inner.get();
            if (rt->kind == Type::Kind::Struct && sameType(*rt, to)) return true;
        }
        return false;
    }
    void convertIfNeeded(Expr& e, const Type* want = nullptr, Conv how = Conv::Implicit) {
        auto isCall = [](const Expr& x) {
            return x.kind == Expr::Kind::Call || (x.kind == Expr::Kind::Unary && x.text == "*" && !x.kids.empty() &&
                                                  x.kids[0] && x.kids[0]->kind == Expr::Kind::Call) ||  // *f(): T&
                   // T(args), a temporary of a class (if (std::ofstream(p)) .., [conv] p4)
                   (x.kind == Expr::Kind::Comma && (x.ival == 7 || x.ival == 9) && !x.text.empty());
        };
        // An operator expression (in >> x in "while (in >> x)") may be an operator call on a class:
        // the probe below rewrites it into one.
        const bool opExpr = e.kind == Expr::Kind::Bin && e.kids.size() == 2 && e.text != "&&" && e.text != "||" &&
                            e.text != "==" && e.text != "!=" && e.text != "<" && e.text != ">" && e.text != "<=" &&
                            e.text != ">=";
        // world().fn or get()->fn: a member of a call's result (an lvalue when the call returns a
        // reference or a pointer), as in "!UIWorld().rectOf" with rectOf a std::function.
        const bool callMember = e.kind == Expr::Kind::Member && e.kids.size() == 2 && e.kids[0] &&
                                (memberOfCall(e) || isCall(*e.kids[0]) || subobjectOfTemp(*e.kids[0]) ||
                                 // it->second.p after it-> became a call of operator-> ([over.ref])
                                 (e.text == "." && memberOfArrowCall(e)));
        if (!simpleOperand(e) && !isCall(e) && !opExpr && !callMember) return;
        ++quiet_;
        ET probe = checkExpr(e);
        --quiet_;
        const bool call = isCall(e);
        // A call result (f() in "if (f())", [conv] p4 contextual conversion) is converted on a hidden
        // copy: the member call below puts an object result in a hidden local.
        if (!probe.bad && probe.type && probe.type->kind == Type::Kind::Reference && probe.type->inner) {
            probe.type = cloneType(*probe.type->inner);  // f() returning T&: the object
            probe.lvalue = true;
        }
        if (probe.bad || !probe.type || probe.type->kind != Type::Kind::Struct || (!probe.lvalue && !call)) return;
        const Type* st = canonOf(probe.type.get());
        if (!st) return;
        // The conversion function: of those that count here, one whose type is the wanted one
        // (bool for a condition), else the first ([over.match.conv] p1; the ranking of the others
        // is not done).
        if (want && want->kind == Type::Kind::Reference && want->inner) want = want->inner.get();
        const Param* conv = nullptr;
        const Param* exact = nullptr;
        for (const Param& f : st->params) {
            if (f.name.compare(0, 9, "operator ") != 0 || f.mangled.empty()) continue;
            if (how == Conv::Implicit && explicitMembers().count(f.mangled)) continue;
            if (!conv) conv = &f;
            const Type* rt = f.type ? f.type->inner.get() : nullptr;
            if (rt && rt->kind == Type::Kind::Reference && rt->inner) rt = rt->inner.get();
            if (!exact && rt &&
                ((want && sameType(*rt, *want)) || (!want && how == Conv::ToBool && rt->kind == Type::Kind::Bool)))
                exact = &f;
        }
        if (exact) conv = exact;
        else if (want && want->kind == Type::Kind::Struct) return;  // a class only from its own conversion
        if (!conv) return;
        auto self = takeNode(e);
        auto member = mkE(Expr::Kind::Member, e);
        member->text = ".";
        member->kids.push_back(std::move(self));
        member->kids.push_back(mkName(conv->name, e));
        e.kind = Expr::Kind::Call;
        e.text.clear();
        e.ival = 0;
        e.kids.clear();
        e.kids.push_back(std::move(member));
        e.checked.reset();
    }

    // The address of an lvalue that may be a conditional: c ? a : (d ? b : x) gives
    // c ? &a : (d ? &b : &x), so a nested conditional is an lvalue too ([expr.cond] p4).
    std::unique_ptr<Expr> condAddress(std::unique_ptr<Expr> x) {
        if (x->kind != Expr::Kind::Cond || x->kids.size() != 3 || !x->kids[1] || !x->kids[2]) {
            Expr& at = *x;
            auto u = mkE(Expr::Kind::Unary, at);
            u->text = "&";
            u->kids.push_back(std::move(x));
            return u;
        }
        x->kids[1] = condAddress(std::move(x->kids[1]));
        x->kids[2] = condAddress(std::move(x->kids[2]));
        return x;
    }
    // const T &r = e; or T &&r = e; in a block, with e a prvalue of T (or of a scalar type): the
    // temporary is bound to r and lives as long as r ([class.temporary] p6). r becomes the object
    // itself, T r = e; (the same for every use: r names that object), and the parser's "dtorref"
    // at the end of r's block destroys it. Not for a base-class reference to a derived temporary
    // (it would be sliced) and not at namespace scope or for a static.
    bool materializeRef(Decl& d) {
        if (scopes_.size() < 2 || d.isStatic || !d.init || !d.type->inner || (!d.type->inner->cnst && !d.type->rref))
            return false;
        const Type* in = d.type->inner.get();
        if (in->kind == Type::Kind::Function || in->kind == Type::Kind::Array || in->kind == Type::Kind::Void ||
            in->kind == Type::Kind::Reference)
            return false;
        ++quiet_;
        ET pr = checkExpr(*d.init);
        --quiet_;
        if (pr.bad || !pr.type || pr.lvalue || pr.xvalue) return false;
        const Type* pt = pr.type.get();
        if (in->kind == Type::Kind::Struct) {
            const Type* a = canonOf(in);
            const Type* b = pt->kind == Type::Kind::Struct ? canonOf(pt) : nullptr;
            if (!a || !b || a->tag != b->tag) return false;
        } else if (!scalar(*in) || !scalar(*pt)) {
            return false;
        }
        d.type = cloneType(*in);
        checkVar(d);
        return true;
    }
    // The declared type of the local x in a placeholder call p(&x) ("dtorref:", "dtorptr:"), or null.
    const Type* localTypeOfAddrArg(const Expr& e) {
        if (e.kids.size() != 2 || !e.kids[1] || e.kids[1]->kind != Expr::Kind::Unary || e.kids[1]->text != "&" ||
            e.kids[1]->kids.empty() || !e.kids[1]->kids[0] || e.kids[1]->kids[0]->kind != Expr::Kind::Name)
            return nullptr;
        const std::string& rn = e.kids[1]->kids[0]->text;
        int at = scopeOf(rn);
        return at >= 0 ? scopes_[static_cast<std::size_t>(at)][rn].type.get() : nullptr;
    }
    // e, a call of the placeholder c0 ("dtorauto:", "dtorref:") with an object's address: the
    // destructor of class cls when it has one, else nothing (the call becomes 0).
    ET dtorOrNothing(Expr& e, Expr& c0, const Type* cls) {
        const Param* d = nullptr;
        if (cls && cls->kind == Type::Kind::Struct)
            if (const Type* st = canonOf(cls))
                for (const Param& q : st->params)
                    if (q.name == "<dtor>" && !q.mangled.empty()) d = &q;
        if (!d) {
            e.kind = Expr::Kind::Int;
            e.ival = 0;
            e.kids.clear();
            e.text.clear();
            return checkExpr(e);
        }
        c0.text = d->mangled;
        return checkCall(e);
    }
    // A conditional of two lvalues of one type is an lvalue ([expr.cond] p4): x becomes
    // *(c ? &a : &b), so a reference can bind to it (T &r = c ? a : b; return c ? a : b; from a
    // function returning T&).
    void lvalueCond(std::unique_ptr<Expr>& x) {
        if (!x || x->kind != Expr::Kind::Cond || x->kids.size() != 3 || !x->kids[1] || !x->kids[2]) return;
        lvalueCond(x->kids[1]);  // c ? a : d ? b : e
        lvalueCond(x->kids[2]);
        ++quiet_;
        ET a = checkExpr(*x->kids[1]);
        ET b = checkExpr(*x->kids[2]);
        --quiet_;
        if (!a.bad && !b.bad && a.lvalue && b.lvalue && a.type && b.type && sameType(*a.type, *b.type) &&
            a.type->kind != Type::Kind::Array && a.type->kind != Type::Kind::Function) {
            Expr& at = *x;
            x = eUnary("*", condAddress(std::move(x)), at);
        }
    }
    ET checkExpr(Expr& e) {
        if (!e.file.empty()) file_ = e.file;
        {
            auto kept = memo_.find(&e);
            if (kept != memo_.end() && (kept->second.real || quiet_ > 0) && sameNode(kept->second, e)) {
                ET r = copyET(kept->second.et);
                markChecked(e, r);
                return r;
            }
        }

        if ((e.kind == Expr::Kind::Assign || e.kind == Expr::Kind::Pre || e.kind == Expr::Kind::Post) &&
            !e.kids.empty() && e.kids[0] && e.kids[0]->kind == Expr::Kind::Cond && e.kids[0]->kids.size() == 3) {
            // (c ? a : b) = v, ++(c ? a : b): with two lvalues of one type the conditional is an
            // lvalue (ISO/IEC 14882 [expr.cond]); it becomes *(c ? &a : &b).
            Expr at = Expr();
            at.line = e.kids[0]->line;
            at.col = e.kids[0]->col;
            at.file = e.kids[0]->file;
            auto addr = condAddress(std::move(e.kids[0]));
            e.kids[0] = eUnary("*", std::move(addr), at);
        }
        if (e.kind == Expr::Kind::Assign && e.text == "=" && e.kids.size() == 2 && e.kids[0] && e.kids[1] &&
            e.kids[1]->kind == Expr::Kind::Brace)
            braceAssign(e);
        if (e.kind == Expr::Kind::Member && e.text == "->" && e.kids.size() == 2 && e.kids[0]) rewriteArrow(e);
        if (e.kind == Expr::Kind::Call && !e.kids.empty() && e.kids[0] && e.kids[0]->kind == Expr::Kind::Bin &&
            (e.kids[0]->text == ".*" || e.kids[0]->text == "->*") && e.kids[0]->kids.size() == 2 &&
            e.kids[0]->kids[0] && e.kids[0]->kids[1])
            callMemberFunctionPointer(e);
        if (e.kind == Expr::Kind::Bin && (e.text == ".*" || e.text == "->*") && e.kids.size() == 2 && e.kids[0] &&
            e.kids[1])
            rewriteMemberPointer(e);
        if (!rewriteOperator(e)) rewriteFreeOperator(e);
        ET r = checkExprBody(e);
        if (r.type && !r.type->enumOf.empty() && !r.bad &&
            ((e.kind == Expr::Kind::Bin && e.text != ",") ||
             (e.kind == Expr::Kind::Unary && (e.text == "+" || e.text == "-" || e.text == "~")))) {
            // A built-in operator on an enumeration's value gives a number of the promoted type,
            // not the enumeration ([expr.arith.conv], [conv.prom] p3): a | b is an int.
            r.type.mut()->enumOf.clear();
            r.lvalue = false;
        }
        // (an object of a finished class is kept by name: its members are the class's, canonOf)
        markChecked(e, r);
        remember(e, r);
        return r;
    }

    ET checkBin(Expr& e) {
        if (e.kids.size() < 2 || !e.kids[0] || !e.kids[1]) return bad(e.line, e.col);
        {
            const Conv how = e.text == "&&" || e.text == "||" ? Conv::ToBool : Conv::Implicit;
            convertIfNeeded(*e.kids[0], nullptr, how);
            convertIfNeeded(*e.kids[1], nullptr, how);
        }
        ET a = decay(checkExpr(*e.kids[0]));
        ET b = decay(checkExpr(*e.kids[1]));
        if (a.bad || b.bad || !a.type || !b.type) return bad(e.line, e.col);
        const std::string& op = e.text;
        auto result = [&](std::unique_ptr<Type> t) {
            ET r;
            r.type = std::move(t);
            r.line = e.line;
            r.col = e.col;
            return r;
        };
        int aw = fpWidthOf(a.type.get());
        int bw = fpWidthOf(b.type.get());
        if ((aw || bw) && (op == "+" || op == "-" || op == "*" || op == "/" || op == "<" || op == ">" || op == "<=" ||
                           op == ">=" || op == "==" || op == "!=")) {
            bool aok = aw || isIntish(*a.type);
            bool bok = bw || isIntish(*b.type);
            if (aok && bok) {
                if (op == "+" || op == "-" || op == "*" || op == "/") {
                    int w = (aw == 8 || bw == 8) ? 8 : 4;
                    return result(prim(w == 8 ? Type::Kind::Double : Type::Kind::Float));
                }
                return result(truthType(e));
            }
        }
        // The usual arithmetic conversions (ISO C 6.3.1.8): char, short and bool become int; a long
        // operand makes the result long, unsigned when that long is unsigned; otherwise int,
        // unsigned when an int operand is. A shift has the promoted type of its left operand.
        auto arithType = [&](const Type& x, const Type& y) {
            bool xl = x.kind == Type::Kind::Long, yl = y.kind == Type::Kind::Long;
            bool xi = x.kind == Type::Kind::Int, yi = y.kind == Type::Kind::Int;
            auto t = prim(xl || yl ? Type::Kind::Long : Type::Kind::Int);
            if (xl || yl) t->unsign = (xl && x.unsign) || (yl && y.unsign);
            else t->unsign = (xi && x.unsign) || (yi && y.unsign);
            // long long has the greater rank ([conv.rank] p1.4): long + long long is long long,
            // and unsigned long + long long is unsigned long long ([expr.arith.conv] p1.5.5).
            t->longLong = (xl && x.longLong) || (yl && y.longLong);
            return t;
        };
        auto promoted = [&](const Type& x) {
            auto t = prim(x.kind == Type::Kind::Long ? Type::Kind::Long : Type::Kind::Int);
            t->unsign = (x.kind == Type::Kind::Long || x.kind == Type::Kind::Int) && x.unsign;
            t->longLong = x.kind == Type::Kind::Long && x.longLong;
            return t;
        };
        if (op == "+" ) {
            if (isIntish(*a.type) && isIntish(*b.type)) return result(arithType(*a.type, *b.type));
            if (isPtr(*a.type) && isIntish(*b.type)) return result(cloneType(*a.type));
            if (isIntish(*a.type) && isPtr(*b.type)) return result(cloneType(*b.type));
        } else if (op == "-") {
            if (isIntish(*a.type) && isIntish(*b.type)) return result(arithType(*a.type, *b.type));
            if (isPtr(*a.type) && isIntish(*b.type)) return result(cloneType(*a.type));
            if (isPtr(*a.type) && isPtr(*b.type) && a.type->inner && b.type->inner &&
                sameType(*a.type->inner, *b.type->inner))
                return result(prim(Type::Kind::Long));  // ptrdiff_t
        } else if (op == "<<" || op == ">>") {
            if (isIntish(*a.type) && isIntish(*b.type)) return result(promoted(*a.type));
        } else if (op == "*" || op == "/" || op == "%" || op == "&" || op == "|" || op == "^") {
            if (isIntish(*a.type) && isIntish(*b.type)) return result(arithType(*a.type, *b.type));
        } else if (op == "<" || op == ">" || op == "<=" || op == ">=" || op == "==" || op == "!=") {
            bool arith = isIntish(*a.type) && isIntish(*b.type);
            bool ptrs = isPtr(*a.type) && isPtr(*b.type) && a.type->inner && b.type->inner &&
                        sameType(*a.type->inner, *b.type->inner);
            bool null = (isPtr(*a.type) && b.nullc) || (isPtr(*b.type) && a.nullc);
            if (arith || ptrs || null) return result(truthType(e));
            if (isPtr(*a.type) && isPtr(*b.type) && a.type->inner && b.type->inner) {
                // Pointers to a class and to its base ([expr.eq] p3, [expr.rel] p2: the composite
                // pointer type): the derived one is converted to the base (moved to the base's
                // subobject when the base is not the primary one), as cs[i].get() != this.
                const Type& ai = *a.type->inner;
                const Type& bi = *b.type->inner;
                if (derivedFrom(ai, bi) || derivedFrom(bi, ai)) {
                    const bool aDerived = derivedFrom(ai, bi);
                    const std::size_t k = aDerived ? 0 : 1;
                    if (toBaseSubobject(e.kids[k], aDerived ? a.type.get() : b.type.get(), aDerived ? b.type.get() : a.type.get()) &&
                        checkExpr(*e.kids[k]).bad)
                        return bad(e.line, e.col);
                    return result(truthType(e));
                }
                // with void * ([conv.ptr] p2)
                if (ai.kind == Type::Kind::Void || bi.kind == Type::Kind::Void) return result(truthType(e));
            }
        } else if (op == "&&" || op == "||") {
            if (scalar(*a.type) && scalar(*b.type)) return result(truthType(e));
        }
        err(e.line, e.col, "invalid operands to '" + op + "'");
        return bad(e.line, e.col);
    }

    // The type of a comparison, !, && and ||: bool in C++ ([expr.rel] p1, [expr.eq], [expr.log.and],
    // [expr.unary.op] p9), int in C (ISO C 6.5.8 p6).
    std::unique_ptr<Type> truthType(const Expr& e) {
        bool cFile = e.file.size() >= 2 && e.file.compare(e.file.size() - 2, 2, ".c") == 0;
        if (cFile) return prim(Type::Kind::Int);
        auto t = prim(Type::Kind::Bool);
        t->unsign = true;
        return t;
    }
    ET checkAssign(Expr& e) {
        if (e.kids.size() < 2 || !e.kids[0] || !e.kids[1]) return bad(e.line, e.col);
        ET lhs = checkExpr(*e.kids[0]);
        if (!lhs.bad && lhs.type && lhs.type->kind != Type::Kind::Struct) convertTo(*e.kids[1], lhs.type.get());
        ET rhs = decay(checkExpr(*e.kids[1]));
        if (lhs.bad || rhs.bad || !lhs.type) return bad(e.line, e.col);
        if (!lhs.mod) {
            err(e.line, e.col, "cannot assign to this expression");
            return bad(e.line, e.col);
        }
        if (e.text == "=") {
            if (!canAssign(*lhs.type, rhs) && lhs.type->kind == Type::Kind::Struct && rhs.type &&
                convertingTemp(*e.kids[1], *rhs.type, *lhs.type)) {
                // x = v for a class x with a converting constructor from v ([over.ics.user]): x = X(v).
                rhs = decay(checkExpr(*e.kids[1]));
            }
            if (!canAssign(*lhs.type, rhs)) {
                err(e.line, e.col, "cannot assign this value");
                return bad(e.line, e.col);
            }
            if (toBaseSubobject(e.kids[1], rhs.type.get(), lhs.type.get())) {
                rhs = decay(checkExpr(*e.kids[1]));
                if (rhs.bad) return bad(e.line, e.col);
            }
        } else if (!isIntish(*lhs.type) || !rhs.type || !isIntish(*rhs.type)) {
            // a op= b on a floating or pointer lvalue: a = a op b ([expr.ass] p7: a is evaluated once,
            // so this is only done when a has no side effects).
            bool arith = (isFp(*lhs.type) && (isFp(*rhs.type) || isIntish(*rhs.type))) ||
                         (isIntish(*lhs.type) && isFp(*rhs.type)) ||
                         (isPtr(*lhs.type) && isIntish(*rhs.type) && (e.text == "+=" || e.text == "-="));
            if (arith && hasSideEffects(*e.kids[0]) && e.text.size() >= 2) {
                // The left side has effects (v[i] *= x with an operator[] call): take its address
                // once, then *p = *p op x ([expr.ass] p7).
                std::string tmp = newTemp(*ptrTo(cloneType(*lhs.type)), e, false);
                auto setp = eAssignNode(mkName(tmp, e), eUnary("&", std::move(e.kids[0]), e), e);
                auto bin = mkE(Expr::Kind::Bin, e);
                bin->text = e.text.substr(0, e.text.size() - 1);
                bin->kids.push_back(eUnary("*", mkName(tmp, e), e));
                bin->kids.push_back(std::move(e.kids[1]));
                auto as = mkE(Expr::Kind::Assign, e);
                as->text = "=";
                as->kids.push_back(eUnary("*", mkName(tmp, e), e));
                as->kids.push_back(std::move(bin));
                e.kind = Expr::Kind::Comma;
                e.text.clear();
                e.ival = 0;
                e.kids.clear();
                e.kids.push_back(std::move(setp));
                e.kids.push_back(std::move(as));
                return checkExprBody(e);
            }
            if (!arith || hasSideEffects(*e.kids[0]) || e.text.size() < 2) {
                err(e.line, e.col, "cannot assign this value");
                return bad(e.line, e.col);
            }
            auto bin = mkE(Expr::Kind::Bin, e);
            bin->text = e.text.substr(0, e.text.size() - 1);
            bin->kids.push_back(cloneExpr(*e.kids[0]));
            bin->kids.push_back(std::move(e.kids[1]));
            e.kids[1] = std::move(bin);
            e.text = "=";
            return checkAssign(e);
        }
        ET r;
        r.type = cloneType(*lhs.type);
        r.line = e.line;
        r.col = e.col;
        return r;
    }

    std::unique_ptr<Expr> mkE(Expr::Kind k, const Expr& at) {
        auto n = std::make_unique<Expr>();
        n->kind = k;
        n->line = at.line;
        n->col = at.col;
        n->file = at.file;
        return n;
    }
    std::unique_ptr<Expr> mkName(const std::string& text, const Expr& at) {
        auto n = mkE(Expr::Kind::Name, at);
        n->text = text;
        return n;
    }

    // Score how well an argument fits a parameter: 0 exact, 1 by conversion, -1 not at all.
    // A parameter of class type (or a reference to const one) that the argument reaches through a
    // converting constructor of the class ([over.ics.user], [class.conv.ctor]): f(const std::string &)
    // given "text".
    bool userConvertible(const Type& param, const ET& arg) {
        if (arg.bad || !arg.type) return false;
        const Type* p = &param;
        if (p->kind == Type::Kind::Reference && p->inner) {
            if (!p->inner->cnst && !p->rref) return false;  // a non-const lvalue reference binds no temporary
            p = p->inner.get();
        }
        if (p->kind != Type::Kind::Struct || p->tag.empty()) return false;
        const Type* cls = canonOf(p);
        if (!cls) return false;
        for (const Param& c : cls->params) {
            if (c.name != "<ctor>" || !c.type || c.type->params.empty() || explicitMembers().count(c.mangled)) continue;
            if (!fitsWithDefaults(*c.type, 1) && c.type->params.size() != 1) continue;
            const Type* a0 = c.type->params[0].type.get();
            if (!a0) continue;
            const Type* a0v = a0->kind == Type::Kind::Reference && a0->inner ? a0->inner.get() : a0;
            if (a0v->kind == Type::Kind::Struct && a0v->tag == cls->tag) continue;  // copy and move
            if (a0v->kind == Type::Kind::Struct) {
                // C(const D &) given a D, or a class derived from D; one conversion only, so not
                // a D made from the argument by another constructor ([over.best.ics] p4).
                if (arg.type->kind == Type::Kind::Struct && (sameType(*a0v, *arg.type) || derivedFrom(*arg.type, *a0v)))
                    return true;
                continue;
            }
            if (fitScore(*a0, arg) >= 0) return true;
        }
        return false;
    }
    // const C& given an object of another class D that a converting constructor of C takes: a
    // temporary C binds ([dcl.init.ref] p5.4, [over.ics.user]), worse than any standard conversion
    // ([over.ics.rank] p2). -1 when there is none.
    int classConversion(const Type& param, const ET& arg) {
        if (param.inner && param.inner->cnst && param.inner->kind == Type::Kind::Struct && arg.type &&
            arg.type->kind != Type::Kind::Struct && arg.type->kind != Type::Kind::Void) {
            // const C& given a number or a pointer: a temporary made by a converting constructor of
            // C that takes it as a standard conversion ([over.ics.ref] p2, [over.ics.user],
            // [class.conv.ctor] p1): fs::is_directory("/tmp") takes the const path& overload,
            // not the file_status one.
            const Type* pc = canonOf(param.inner.get());
            if (!pc) return -1;
            for (const Param& q : pc->params) {
                if (q.name != "<ctor>" || !q.type || q.type->params.empty() || explicitMembers().count(q.mangled) ||
                    q.mangled.compare(0, 7, "\x01" "mtmpl:") == 0)
                    continue;
                if (q.type->params.size() != 1 && !fitsWithDefaults(*q.type, 1)) continue;
                const Type* pt = q.type->params[0].type.get();
                if (!pt) continue;
                const Type* pin = pt->kind == Type::Kind::Reference && pt->inner ? pt->inner.get() : pt;
                if (pin->kind == Type::Kind::Struct || pin->kind == Type::Kind::Union) continue;  // (two user conversions)
                if (fitScore(*pt, arg) >= 0) return 6;
            }
            return -1;
        }
        if (!param.inner || !param.inner->cnst || param.inner->kind != Type::Kind::Struct || !arg.type ||
            arg.type->kind != Type::Kind::Struct)
            return -1;
        const Type* pc = canonOf(param.inner.get());
        if (pc && (userConvertible(param, arg) || oneArgCtorTemplate(*pc))) return 6;
        return -1;
    }
    // An enumeration on either side of an argument's conversion ([over.ics.scs], [conv.prom] p3,
    // [conv.integral] p1): a number or another enumeration does not convert to an enumeration; an
    // unscoped enumeration promotes to int (its underlying type's promotion) and converts to the
    // other arithmetic types; a scoped one converts to none. -2: no enumeration is involved, or
    // both are the same one.
    static int enumFit(const Type& p, const Type& a) {
        const bool pe = !p.enumOf.empty(), ae = !a.enumOf.empty();
        if (!pe && !ae) return -2;
        if (pe && ae && p.enumOf == a.enumOf) return -2;
        const bool arith = [](const Type& t) {
            using K = Type::Kind;
            return t.kind == K::Char || t.kind == K::Short || t.kind == K::Int || t.kind == K::Long ||
                   t.kind == K::Bool || t.kind == K::Float || t.kind == K::Double;
        }(pe ? a : p);
        if (!arith) return -2;
        if (pe) return -1;
        if (scopedEnums().count(a.enumOf)) return -1;
        return p.kind == Type::Kind::Int && !p.unsign && p.enumOf.empty() ? 1 : 4;
    }
    // The type a member conversion function gives (a reference's referred type), or null when f is not
    // one that converts implicitly ([class.conv.fct] p2: an explicit one does not).
    static const Type* implicitConvResult(const Param& f) {
        if (f.name.compare(0, 9, "operator ") != 0 || f.mangled.empty() || !f.type || !f.type->inner ||
            explicitMembers().count(f.mangled))
            return nullptr;
        const Type* rt = f.type->inner.get();
        if (rt->kind == Type::Kind::Reference && rt->inner) rt = rt->inner.get();
        return rt;
    }
    int fitScore(const Type& param, const ET& arg) {
        if (arg.bad || !arg.type) return 0;
        {
            // std::nullptr_t ([conv.ptr] p1, [over.ics.scs]): nullptr or a value of that type is an
            // exact match; a null pointer constant 0 converts to it; nothing else does. nullptr is
            // not a number: a parameter of an arithmetic type does not take it ([conv.integral]).
            const Type* pv = &param;
            if (pv->kind == Type::Kind::Reference && pv->inner && (pv->inner->cnst || pv->rref)) pv = pv->inner.get();
            if (pv->kind == Type::Kind::Pointer && pv->nullT) {
                if (arg.nullptrLit || (arg.type->kind == Type::Kind::Pointer && arg.type->nullT)) return 0;
                return arg.nullc ? 3 : -1;
            }
            if (arg.nullptrLit && isIntish(*pv) && pv->kind != Type::Kind::Bool) return -1;
        }
        {
            const Type* pv = &param;
            if (pv->kind == Type::Kind::Reference && pv->inner && (pv->inner->cnst || pv->rref)) pv = pv->inner.get();
            const int ef = pv->kind == Type::Kind::Reference ? -2 : enumFit(*pv, *arg.type);
            if (ef != -2) return ef;
        }
        if (param.kind == Type::Kind::Reference && param.inner && param.rref) {
            // T&& prefers an rvalue or the result of std::move; an lvalue fits only as a last resort
            // (a forwarding reference in a template instance takes it).
            bool rv = !arg.lvalue || arg.xvalue;
            if (arg.type->cnst && !param.inner->cnst) return -1;  // const B&& does not bind to B&&
            if (sameType(*param.inner, *arg.type)) return rv ? 0 : 3;
            if (derivedFrom(*arg.type, *param.inner)) return rv ? 1 : 3;
            if (param.inner->kind == Type::Kind::Struct && arg.type->kind == Type::Kind::Struct) {
                // C&& given an object of another class that converts to C (unique_ptr<Base>&& given a
                // unique_ptr<Derived>): the reference binds to the converted temporary, an rvalue,
                // and is a better binding than const C& to it ([over.ics.rank] p3.2.3).
                // (only by a converting constructor of C, not by a conversion function of the
                // argument's class, which would make an object of another type first)
                auto asConst = cloneType(param);
                asConst->rref = false;
                asConst->inner->cnst = true;
                const int cc = hasConvertingCtor(*param.inner, *arg.type) ? classConversion(*asConst, arg) : -1;
                if (cc >= 0) return cc - 1;
            }
            return -1;
        }
        if (param.kind == Type::Kind::Reference && param.inner) {
            // const T& of a number or pointer given a value of another type: a converted temporary
            // binds ([dcl.init.ref] p5.4), a conversion as for a by-value parameter.
            if (param.inner->cnst && param.inner->kind != Type::Kind::Struct && param.inner->kind != Type::Kind::Union &&
                arg.type->kind != Type::Kind::Struct && !sameType(*param.inner, *arg.type)) {
                auto plain = cloneType(*param.inner);
                plain->cnst = false;
                return canAssign(*plain, arg) ? 4 : -1;
            }
            // A temporary binds to const T& ([dcl.init.ref]; const is not tracked, so any T&),
            // worse than to T&&.
            if (!arg.lvalue)
                return sameType(*param.inner, *arg.type) || derivedFrom(*arg.type, *param.inner) ? 2 : classConversion(param, arg);
            if (arg.type->cnst && !param.inner->cnst) return -1;  // a const object does not bind to B&
            if (arg.xvalue) return sameType(*param.inner, *arg.type) ? 2 : classConversion(param, arg);  // T& for a moved value: worse than T&&
            if (sameType(*param.inner, *arg.type)) return 0;
            return derivedFrom(*arg.type, *param.inner) ? 1 : classConversion(param, arg);
        }
        if (sameType(param, *arg.type)) return 0;
        // A class parameter given an object of a class derived from it: a derived-to-base
        // conversion, of Conversion rank ([over.best.ics] p6).
        if (param.kind == Type::Kind::Struct && arg.type->kind == Type::Kind::Struct && derivedFrom(*arg.type, param))
            return 3;
        if (param.kind == Type::Kind::Struct && arg.type->kind == Type::Kind::Struct) {
            // A class parameter given an object of another class: a user-defined conversion (a
            // converting constructor of the parameter's class that takes the argument, a template
            // one whose parameter deduces from it, std::function's from a closure, or a conversion
            // function of the argument's to the class), [over.best.ics] p4, [over.ics.user]; none,
            // and the candidate is not viable (an initializer_list<H> parameter given a JobOptions,
            // a shared_ptr<T> given an ActiveFlag).
            if (convertsByCtor(*arg.type, param)) return 6;
            if (const Type* ac = canonOf(arg.type.get()))
                for (const Param& f : ac->params) {
                    const Type* rt = implicitConvResult(f);
                    if (!rt) continue;
                    if (rt->kind == Type::Kind::Struct && sameType(*rt, param)) return 6;
                }
            return -1;
        }
        if (param.kind == Type::Kind::Struct && arg.type->kind != Type::Kind::Struct && arg.type->kind != Type::Kind::Union &&
            arg.type->kind != Type::Kind::Void) {
            // A class parameter by value given a number, pointer or string literal: a user-defined
            // conversion by a converting constructor ([over.best.ics] p4, [over.ics.user]), scored as
            // for const C& (std::string from "x"); none, and the candidate is not viable. It counted as
            // not viable at all, so of two constructors (std::string, int *) and (std::string, F) the
            // first was taken for ("x", F()).
            auto cr = std::make_unique<Type>();
            cr->kind = Type::Kind::Reference;
            cr->inner = cloneType(param);
            cr->inner->cnst = true;
            return classConversion(*cr, arg);
        }
        if (arg.type->kind == Type::Kind::Struct && param.kind != Type::Kind::Struct && param.kind != Type::Kind::Pointer &&
            param.kind != Type::Kind::Function && param.kind != Type::Kind::Array && param.kind != Type::Kind::Union &&
            param.kind != Type::Kind::Void) {
            // A number parameter given an object whose class converts to a number (operator bool,
            // operator int): a user-defined conversion ([over.ics.user]), the worst rank.
            if (const Type* ac = canonOf(arg.type.get()))
                for (const Param& f : ac->params) {
                    const Type* rt = implicitConvResult(f);
                    if (!rt) continue;
                    if (rt->kind != Type::Kind::Struct && rt->kind != Type::Kind::Pointer) return 6;
                }
            return -1;
        }
        if (!canAssign(param, arg)) return -1;
        // [over.ics.rank]: a promotion (float to double, a small integer or bool to int) beats a
        // conversion (float to int, int to long, ...).
        using K = Type::Kind;
        if (param.kind == K::Double && arg.type->kind == K::Float) return 1;
        if (param.kind == K::Int && !param.unsign &&
            (arg.type->kind == K::Char || arg.type->kind == K::Short || arg.type->kind == K::Bool))
            return 1;
        // A pointer to a derived class converts to a pointer to its base better than to void *
        // ([over.ics.rank] p4.4): os << buf.rdbuf() with a filebuf * takes the streambuf * one.
        if (param.kind == K::Pointer && arg.type->kind == K::Pointer && param.inner && arg.type->inner) {
            if (param.inner->kind == K::Void) return 5;
            if (param.inner->kind == K::Struct && arg.type->inner->kind == K::Struct &&
                derivedFrom(*arg.type->inner, *param.inner))
                return 3;
        }
        return 4;
    }

    // A prototype type that names a template parameter ("\x02T", alone or inside an instance tag).
    // True when every template parameter that 't' names is one of the first 'given' of 'sig' (they
    // were given explicitly, so 't' takes part in no deduction: [temp.deduct.call] p1, [temp.arg.explicit] p6).
    static bool onlyGiven(const Type& t, const TemplateSig& sig, std::size_t given) {
        if ((t.kind == Type::Kind::Struct || t.kind == Type::Kind::Union) && t.tag.size() > 1 && t.tag[0] == '\x02') {
            for (std::size_t k = 0; k < sig.names.size(); ++k)
                if (t.tag.compare(1, std::string::npos, sig.names[k]) == 0) return k < given;
            return false;
        }
        if ((t.kind == Type::Kind::Struct || t.kind == Type::Kind::Union) && t.tag.find('\x02') != std::string::npos) {
            // An instance written with parameters (tuple<T...>): each <length>\x02<name> in its tag.
            for (std::size_t at = t.tag.find('\x02'); at != std::string::npos; at = t.tag.find('\x02', at + 1)) {
                std::size_t b = at;
                while (b > 0 && t.tag[b - 1] >= '0' && t.tag[b - 1] <= '9') --b;
                std::size_t n = b < at ? static_cast<std::size_t>(std::stoul(t.tag.substr(b, at - b))) : 0;
                std::string name = n >= 1 ? t.tag.substr(at + 1, n - 1) : std::string();
                for (std::size_t k = 0; k < sig.names.size(); ++k)
                    if (sig.names[k] == name && k >= given) return false;
            }
        }
        if (t.kind == Type::Kind::Array && t.bound && t.bound->kind == Expr::Kind::Name && t.bound->text.size() > 1 &&
            t.bound->text[0] == '\x02')  // T[N] with N a template parameter (the prototype's bound)
            for (std::size_t k = 0; k < sig.names.size(); ++k)
                if (t.bound->text.compare(1, std::string::npos, sig.names[k]) == 0 && k >= given) return false;
        if (t.inner && !onlyGiven(*t.inner, sig, given)) return false;
        for (const Param& p : t.params)
            if (p.type && !onlyGiven(*p.type, sig, given)) return false;
        return true;
    }
    static bool hasPlaceholder(const Type& t) {
        if ((t.kind == Type::Kind::Struct || t.kind == Type::Kind::Union) && t.tag.find('\x02') != std::string::npos)
            return true;
        if (t.kind == Type::Kind::Array && t.bound && t.bound->kind == Expr::Kind::Name && !t.bound->text.empty() &&
            t.bound->text[0] == '\x02')
            return true;  // T[N] with N a value parameter of the template (the prototype's bound)
        if (t.inner && hasPlaceholder(*t.inner)) return true;
        for (const Param& p : t.params)
            if (p.type && hasPlaceholder(*p.type)) return true;
        return false;
    }

    // Choose among overloads by argument count, then by how well the argument types fit.
    // 'firstArg' is the index in call.kids of the first user argument.
    // Fewer arguments than parameters, and every missing one has a default argument.
    static bool fitsWithDefaults(const Type& fn, std::size_t nargs) {
        if (nargs >= fn.params.size()) return false;
        for (std::size_t i = nargs; i < fn.params.size(); ++i)
            if (!fn.params[i].defArg) return false;
        return true;
    }
    // Append the default arguments a call leaves out ([dcl.fct.default]); 'skip' parameters of fn
    // (this) have no argument in the call yet.
    // Each use of a default argument that makes a temporary (T{}) gets its own hidden name.
    static void renameIn(Expr& e, const std::string& from, const std::string& to) {
        if (e.kind == Expr::Kind::Name && e.text == from) e.text = to;
        if (e.kind == Expr::Kind::Comma && e.text == from) e.text = to;
        for (auto& k : e.kids)
            if (k) renameIn(*k, from, to);
    }
    static void freshTemps(Expr& e) {
        static int n = 0;
        if (e.kind == Expr::Kind::Comma && e.ival == 7 && !e.text.empty()) {
            std::string to = e.text + "_d" + std::to_string(n++);
            std::string from = e.text;  // a copy: renameIn changes e.text
            renameIn(e, from, to);
        }
        for (auto& k : e.kids)
            if (k) freshTemps(*k);
    }
    void addDefaults(Expr& call, const Type& fn, std::size_t argsBefore, const std::string& cls = std::string()) {
        std::size_t nargs = call.kids.size() - 1 - argsBefore;
        // A default argument's names are looked up where the function was declared
        // ([dcl.fct.default]/5): in the namespaces of the callee's name, innermost first; for a
        // member function, in its class first (a static member such as npos), then the class's
        // namespaces.
        std::string ns = cls;
        if (ns.empty() && call.kids[0] && call.kids[0]->kind == Expr::Kind::Name) {
            const std::string& cn = call.kids[0]->text;
            std::size_t cut = cn.rfind("::");
            if (cut != std::string::npos && cn.compare(0, 2, "_Z") != 0) ns = cn.substr(0, cut);
            if (cn.compare(0, 3, "_ZN") == 0) {
                // A constructor or member called by its mangled name (_ZN <class parts> C1 E ...):
                // the class is the name parts before the constructor's C1.
                std::size_t k = 3;
                while (k < cn.size() && cn[k] >= '0' && cn[k] <= '9') {
                    std::size_t nx = mangledEnd(cn, k);
                    if (nx == k) break;
                    k = nx;
                }
                if (k < cn.size() && cn[k] == 'C' && k > 3) {
                    auto ct = typeFromMangle("N" + cn.substr(3, k - 3) + "E");
                    if (ct && ct->kind == Type::Kind::Struct) ns = ct->tag;
                }
            }
        }
        for (std::size_t i = nargs; i < fn.params.size(); ++i) {
            if (!fn.params[i].defArg) break;
            auto d = cloneExpr(*fn.params[i].defArg);
            freshTemps(*d);
            if (!ns.empty()) qualifyNames(*d, ns);
            call.kids.push_back(std::move(d));
        }
    }
    void qualifyNames(Expr& e, const std::string& ns) {
        // (also N::x written relative to the declaration's namespace: Vec3::Up in okay::Quat)
        // (a local of the caller is not seen: stringstream(s, in | out) called where a local 'out' is)
        if (e.kind == Expr::Kind::Name && !e.text.empty() && e.text[0] != '\x01' && scopeOf(e.text) != 0 &&
            (e.text.find("::") == std::string::npos || !overloads_.count(e.text))) {
            for (std::string sc = ns; !sc.empty();) {
                if (scopes_.front().count(sc + "::" + e.text)) {
                    e.text = sc + "::" + e.text;
                    return;
                }
                // and the class's base classes ([class.member.lookup])
                auto cs = canonStructs().find(sc);
                for (int hops = 0; cs != canonStructs().end() && cs->second && !cs->second->base.empty() && hops < 64;
                     ++hops) {
                    if (scopes_.front().count(cs->second->base + "::" + e.text)) {
                        e.text = cs->second->base + "::" + e.text;
                        return;
                    }
                    cs = canonStructs().find(cs->second->base);
                }
                sc = outerScope(sc);
                if (sc.empty()) break;
            }
            return;
        }
        for (auto& k : e.kids)
            if (k) qualifyNames(*k, ns);
    }

    // Of two bindings that both fit, the one that adds less const is better ([over.ics.rank] p3.2.5
    // and p3.2.6): f(std::string &) for a plain lvalue, f(const std::string &) for a temporary or a
    // const object, g(int *) for an int * and g(const int *) for a const int *. Counted below one
    // step of fitScore, so it only breaks ties; a binding the standard forbids (a temporary to a
    // non-const reference, a const int * to int *) costs more but is not dropped, as const is not
    // tracked everywhere (const written after the type name).
    // Of two user-defined conversions by the same conversion function, the one whose second standard
    // conversion is better wins ([over.ics.rank] p3.3, [over.ics.user] p1): an object with operator bool
    // given to Val(bool) or Val(float) takes Val(bool); with operator int, f(int) beats f(long). 0 when
    // the conversion function's result is the parameter's type, 1 a promotion, 2 any other conversion
    // (fitScore's ranks, made smaller than its step of 4 so they only break ties). Round 43.
    int userSecond(const Type& param, const ET& arg) {
        if (arg.bad || !arg.type || arg.type->kind != Type::Kind::Struct) return 0;
        const Type* pv = &param;
        if (pv->kind == Type::Kind::Reference && pv->inner) pv = pv->inner.get();
        if (pv->kind == Type::Kind::Struct || pv->kind == Type::Kind::Pointer) return 0;
        const Type* ac = canonOf(arg.type.get());
        if (!ac) return 0;
        int best = 2;
        for (const Param& f : ac->params) {
            const Type* rt = implicitConvResult(f);
            if (!rt) continue;
            if (rt->kind == Type::Kind::Struct || rt->kind == Type::Kind::Pointer || rt->kind == Type::Kind::Void) continue;
            ET r;
            r.type = cloneType(*rt);
            r.type.mut()->cnst = false;
            const int sc = fitScore(*pv, r);
            if (sc < 0) continue;
            const int rank = sc == 0 ? 0 : sc == 1 ? 1 : 2;
            if (rank < best) best = rank;
        }
        return best;
    }
    static int cvPenalty(const Type& param, const ET& arg) {
        if (arg.bad || !arg.type || !param.inner) return 0;
        if (param.kind == Type::Kind::Reference && !param.rref) {
            if (!arg.lvalue || arg.xvalue) return param.inner->cnst ? 0 : 3;
            if (param.inner->cnst == arg.type->cnst) return 0;
            return param.inner->cnst ? 1 : 3;
        }
        if (param.kind == Type::Kind::Pointer && arg.type->kind == Type::Kind::Pointer && arg.type->inner &&
            param.inner->cnst != arg.type->inner->cnst)
            return param.inner->cnst ? 1 : 3;
        return 0;
    }
    const Param* pickOverload(const std::vector<const Param*>& cands, Expr& call, std::size_t firstArg) {
        std::size_t nargs = call.kids.size() - firstArg;
        std::vector<const Param*> same;
        for (const Param* c : cands) {
            if (!c->type) continue;
            if (c->type->params.size() == nargs || (c->type->variadic && nargs >= c->type->params.size()) ||
                fitsWithDefaults(*c->type, nargs))
                same.push_back(c);
        }
        if (same.empty()) return cands.empty() ? nullptr : cands[0];
        if (same.size() == 1) return same[0];
        std::vector<ET> ets;
        for (std::size_t i = 0; i < nargs; ++i) {
            if (call.kids[firstArg + i] && call.kids[firstArg + i]->kind == Expr::Kind::Brace) {
                ets.push_back(bad(call.line, call.col));  // {a, b}: fits any class parameter
                continue;
            }
            Expr& ak = *call.kids[firstArg + i];
            ET raw = checkExpr(ak);
            ets.push_back(decay(std::move(raw)));
        }
        // Positions where some candidate takes an rvalue reference: there a const T& bound to an
        // rvalue ranks below T&& ([over.ics.rank] p3.2.3); elsewhere it is an exact match, as a
        // parameter by value is (the non-template assign(size_type, const T&) beats the template
        // assign(It, It) for two integers, [over.match.best] p2.4; it lost, and called itself).
        std::vector<bool> rrefAt(nargs, false);
        for (const Param* c : same)
            for (std::size_t i = 0; i < nargs && i < c->type->params.size(); ++i)
                if (c->type->params[i].type && c->type->params[i].type->kind == Type::Kind::Reference &&
                    c->type->params[i].type->rref)
                    rrefAt[i] = true;
        const Param* best = nullptr;
        int bestScore = 1 << 30;
        for (const Param* c : same) {
            int total = 0;
            bool ok = true;
            const TemplateSig* tsig = nullptr;
            std::vector<std::unique_ptr<Type>> tb;
            if (c->mangled.compare(0, 7, "\x01" "mtmpl:") == 0) {
                // A member template: it fits when its parameters deduce ([temp.deduct.call]); a
                // non-template that fits as well is better ([over.match.best] p2.4).
                auto st = funcTemplateSigs().find(c->mangled.substr(7));
                if (st == funcTemplateSigs().end()) continue;
                tsig = &st->second;
                tb.resize(tsig->names.size());
                total = 2;  // scores count four times: a template loses only a tie
            }
            std::vector<std::size_t> deduced;  // template parameters scored once deduced
            for (std::size_t i = 0; i < nargs && i < c->type->params.size(); ++i) {
                if (!c->type->params[i].type) continue;
                if (tsig && hasPlaceholder(*c->type->params[i].type)) {
                    const Expr* ak0 = call.kids[firstArg + i].get();
                    if (ak0 && ak0->kind == Expr::Kind::Brace) {
                        // {..} for a parameter that is a template parameter itself (It first): not
                        // deduced from the list ([temp.deduct.call] p1). Our library's templates of
                        // that shape take iterators or forward values, which the standard library
                        // constrains to non-lists, so the candidate is dropped (v.assign(n, {})
                        // takes the count and the value, as with g++).
                        const Type* q = c->type->params[i].type.get();
                        if (q->kind == Type::Kind::Reference && q->inner) q = q->inner.get();
                        if (q->kind == Type::Kind::Struct && q->tag.find('<') == std::string::npos &&
                            q->tag.find('\x02') != std::string::npos) {
                            ok = false;
                            break;
                        }
                    }
                    if (ets[i].bad || !ets[i].type) continue;
                    ET full = checkExpr(*call.kids[firstArg + i]);
                    if (!deduceArg(*c->type->params[i].type, full, *tsig, tb)) {
                        ok = false;
                        break;
                    }
                    deduced.push_back(i);
                    continue;
                }
                const Expr* ak = call.kids[firstArg + i].get();
                if (ak && ak->kind == Expr::Kind::Brace) {
                    // {a, b}: fits a class parameter; a scalar one only with at most one value
                    // ([over.ics.list] p10); an initializer_list parameter is an exact match (p5).
                    const Type* pt = c->type->params[i].type.get();
                    if (pt->kind == Type::Kind::Reference && pt->inner) pt = pt->inner.get();
                    if (isInitListType(pt) && !initListTakes(*pt, *ak)) {
                        ok = false;
                        break;
                    }
                    if (pt->kind == Type::Kind::Struct || pt->kind == Type::Kind::Array) {
                        total += isInitListType(pt) ? 0 : 4;
                    } else if (ak->kids.size() > 1) {
                        ok = false;
                        break;
                    } else {
                        total += 4;
                    }
                    continue;
                }
                int sc = fitScore(*c->type->params[i].type, ets[i]);
                if (sc < 0) {
                    ok = false;
                    break;
                }
                {
                    const Type& pt = *c->type->params[i].type;
                    if (sc == 2 && !rrefAt[i] && pt.kind == Type::Kind::Reference && !pt.rref && pt.inner &&
                        !ets[i].bad && ets[i].type && !ets[i].lvalue && sameType(*pt.inner, *ets[i].type))
                        sc = 0;
                }
                total += 4 * sc + cvPenalty(*c->type->params[i].type, ets[i]);
                if (sc == 6) total += userSecond(*c->type->params[i].type, ets[i]);
            }
            for (std::size_t k = 0; tsig && ok && k < tb.size(); ++k)
                if (!tb[k]) ok = false;  // a parameter no argument deduces: not viable
            if (tsig && ok) {
                // The deduced parameter types are scored like a non-template's ([over.match.best]
                // p2.4): const U& with U = W binds a W&& as the copy constructor's const W& does,
                // and the copy constructor wins the tie.
                std::vector<TArg> targs;
                for (auto& b : tb) {
                    TArg a;
                    a.type = cloneType(*b);
                    targs.push_back(std::move(a));
                }
                for (std::size_t i : deduced) {
                    auto pt = substType(*c->type->params[i].type, *tsig, targs);
                    int sc = pt ? fitScore(*pt, ets[i]) : 0;
                    if (sc > 0) total += 4 * sc;
                }
            }
            if (ok && total < bestScore) {
                bestScore = total;
                best = c;
            }
        }
        return best ? best : same[0];
    }

    // ((R(*)(T*, ...))(*(void***)self)[slot]): the Itanium C++ ABI virtual call sequence.
    std::unique_ptr<Expr> vcallee(const Expr& at, std::unique_ptr<Expr> self, int slot, const std::string& tag,
                                  const Type& userFn) {
        auto cast1 = mkE(Expr::Kind::Cast, at);
        cast1->ty = ptrTo(ptrTo(ptrTo(prim(Type::Kind::Void))));
        cast1->kids.push_back(std::move(self));
        auto deref = mkE(Expr::Kind::Unary, at);
        deref->text = "*";
        deref->kids.push_back(std::move(cast1));
        auto idx = mkE(Expr::Kind::Index, at);
        idx->kids.push_back(std::move(deref));
        auto n = mkE(Expr::Kind::Int, at);
        n->ival = static_cast<std::uint64_t>(slot);
        idx->kids.push_back(std::move(n));
        auto fn = prim(Type::Kind::Function);
        fn->inner = userFn.inner ? cloneType(*userFn.inner) : prim(Type::Kind::Void);
        Param me;
        me.name = "this";
        auto st = prim(Type::Kind::Struct);
        st->tag = tag;
        me.type = ptrTo(std::move(st));
        fn->params.push_back(std::move(me));
        for (const Param& q : userFn.params) {
            Param c;
            c.name = q.name;
            if (q.type) c.type = cloneType(*q.type);
            fn->params.push_back(std::move(c));
        }
        auto cast2 = mkE(Expr::Kind::Cast, at);
        cast2->ty = ptrTo(std::move(fn));
        cast2->kids.push_back(std::move(idx));
        return cast2;
    }

    // Match a prototype type (with "\x02T" placeholders) against an argument type and bind T.
    // One call argument against one parameter pattern. A forwarding reference (T&& with T a
    // parameter of this template, [temp.deduct.call]/3) given an lvalue deduces T as an lvalue
    // reference, so std::forward<T> collapses back to T& ([dcl.ref]/6).
    bool deduceArg(const Type& pat, const ET& a, const TemplateSig& sig, std::vector<std::unique_ptr<Type>>& bound) {
        // (also for a forwarding reference: emplace_back(nullptr) of a vector of pointers, and
        // make_shared<C>(nullptr) for a C made from a std::function, whose function(nullptr_t)
        // then takes the forwarded std::nullptr_t)
        if (a.nullptrLit) {
            // nullptr for T or const T& ([temp.deduct.call] p1): T is std::nullptr_t, which converts
            // to every pointer type ([conv.ptr] p1), so std::remove(v.begin(), v.end(), nullptr)
            // compares pointers, not a pointer and an int.
            const Type* p = &pat;
            if (p->kind == Type::Kind::Reference && p->inner) p = p->inner.get();
            if (p->kind == Type::Kind::Struct && p->tag.size() > 1 && p->tag[0] == '\x02') {
                ET vp;
                auto pt = prim(Type::Kind::Pointer);
                pt->inner = prim(Type::Kind::Void);
                pt->nullT = true;  // std::nullptr_t, a type of its own (Type::nullT)
                vp.type = std::move(pt);
                vp.nullc = true;
                return deduceType(*p, *vp.type, sig, bound);
            }
        }
        if (pat.kind == Type::Kind::Reference && pat.rref && pat.inner && pat.inner->kind == Type::Kind::Struct &&
            !pat.inner->tag.empty() && pat.inner->tag[0] == '\x02' && a.lvalue && !a.xvalue && a.type &&
            a.type->kind != Type::Kind::Function) {
            for (std::size_t i = 0; i < sig.names.size(); ++i) {
                if (sig.names[i] != pat.inner->tag.substr(1)) continue;
                auto r = prim(Type::Kind::Reference);
                r->inner = cloneType(*a.type);
                if (!bound[i]) {
                    bound[i] = std::move(r);
                    return true;
                }
                return sameType(*bound[i], *r);
            }
        }
        if (pat.kind == Type::Kind::Reference && pat.inner && a.type && a.type->kind == Type::Kind::Array) {
            // P is a reference: A is not decayed, so const T& of "abc" makes T char[4]
            // ([temp.deduct.call] p2-p3).
            bool saved = keepArray_;
            keepArray_ = true;
            bool ok = deduceType(*pat.inner, *a.type, sig, bound);
            keepArray_ = saved;
            return ok;
        }
        ET d = decay(copyET(a));
        // P not a reference: the top-level const of A is ignored ([temp.deduct.call] p2), so
        // make_tuple(v) with a const int v makes a tuple<int>.
        if (pat.kind != Type::Kind::Reference && d.type && d.type->kind != Type::Kind::Pointer) d.type.mut()->cnst = false;
        return deduceType(pat, *d.type, sig, bound);
    }
    bool keepArray_ = false;  // deducing through a reference: an array argument stays an array

    // A deduced value parameter (matchInstanceTag's "\x05<number>" type): its value.
    static bool valueOfBound(const Type& t, std::int64_t& out) {
        if (t.kind != Type::Kind::Struct || t.tag.size() < 2 || t.tag[0] != '\x05') return false;
        out = std::stoll(t.tag.substr(1));
        return true;
    }
    bool deduceType(const Type& pat, const Type& arg, const TemplateSig& sig,
                    std::vector<std::unique_ptr<Type>>& bound) {
        if (pat.kind == Type::Kind::Struct && !pat.tag.empty() && pat.tag[0] == '\x02') {
            for (std::size_t i = 0; i < sig.names.size(); ++i) {
                if (sig.names[i] != pat.tag.substr(1)) continue;
                if (packPlaceGetsEnd(sig.names[i], arg)) return false;
                std::unique_ptr<Type> a = cloneType(arg);
                if (a->kind == Type::Kind::Array && a->inner && !keepArray_) a = ptrTo(std::move(a->inner));
                if (pat.cnst) a->cnst = false;  // const T& given a const X: T is X ([temp.deduct.call] p4)
                if (!bound[i]) {
                    bound[i] = std::move(a);
                    return true;
                }
                return sameType(*bound[i], *a);
            }
            return true;
        }
        if (pat.kind == Type::Kind::Struct && pat.tag.find('\x02') != std::string::npos && pat.tag[0] != '\x02' &&
            arg.kind != Type::Kind::Struct && arg.kind != Type::Kind::Union)
            return false;  // a class template instance (Node<T>) is never deduced from a non-class
        if (pat.kind == Type::Kind::Struct && pat.tag.find('\x02') != std::string::npos &&
            arg.kind == Type::Kind::Struct) {
            // A class template instance written with the parameters (Node<T>): its tag holds the
            // marker; match it against the argument's tag piece by piece.
            return matchInstanceTag(pat.tag, arg.tag, false, [&](const std::string& name, std::unique_ptr<Type> found) {
                for (std::size_t b = 0; b < sig.names.size(); ++b)
                    if (sig.names[b] == name) {
                        if (packPlaceGetsEnd(name, *found)) return false;
                        if (!bound[b]) bound[b] = std::move(found);
                        else if (!sameType(*bound[b], *found)) return false;
                        break;
                    }
                return true;
            });
        }
        if (pat.kind == Type::Kind::Pointer && pat.inner) {
            if (pat.memberOf.size() > 1 && pat.memberOf[0] == '\x02') {
                // T Owner::* given &C::m ([temp.deduct.type] p8, the form T T::*): Owner is C.
                if (arg.kind != Type::Kind::Pointer || arg.memberOf.empty() || !arg.inner) return false;
                Type cls;
                cls.kind = Type::Kind::Struct;
                cls.tag = arg.memberOf;
                Type owner;
                owner.kind = Type::Kind::Struct;
                owner.tag = pat.memberOf;
                if (!deduceType(owner, cls, sig, bound)) return false;
                return deduceType(*pat.inner, *arg.inner, sig, bound);
            }
            if ((arg.kind == Type::Kind::Pointer || arg.kind == Type::Kind::Array) && arg.inner)
                return deduceType(*pat.inner, *arg.inner, sig, bound);
            return true;
        }
        if (pat.kind == Type::Kind::Reference && pat.inner) return deduceType(*pat.inner, arg, sig, bound);
        if (pat.kind == Type::Kind::Array && pat.inner) {
            if (arg.kind == Type::Kind::Array && pat.bound && pat.bound->kind == Expr::Kind::Name && arg.bound &&
                arg.bound->kind == Expr::Kind::Int) {
                // char (&dst)[N] given a char[8]: N is 8 ([temp.deduct.type] p8, the form T[i]).
                std::string pn = pat.bound->text;
                if (!pn.empty() && pn[0] == '\x02') pn = pn.substr(1);
                for (std::size_t i = 0; i < sig.names.size(); ++i) {
                    if (sig.names[i] != pn || (i < sig.isType.size() && sig.isType[i])) continue;
                    auto v = prim(Type::Kind::Struct);
                    v->tag = "\x05" + std::to_string(arg.bound->ival);
                    if (!bound[i]) bound[i] = std::move(v);
                    else if (!sameType(*bound[i], *v)) return false;
                }
            }
            if ((arg.kind == Type::Kind::Pointer || arg.kind == Type::Kind::Array) && arg.inner)
                return deduceType(*pat.inner, *arg.inner, sig, bound);
            return true;
        }
        return true;
    }

    // obj.f(args) where f is a member function template: deduce its parameters from the arguments
    // (e.kids[1..]), ask for the instance (made when the file is parsed again) and return its name.
    // Member name lookup stops at the first class that declares the name ([class.member.lookup]):
    // when the class itself declares f, the f's it inherited are hidden (a derived member template
    // erase(A&&...) hid nothing, so std::string::erase was called past it).
    static bool ownedBy(const Param& f, const std::string& tag) {
        static const std::string kMt = "\x01" "mtmpl:";
        if (f.mangled.compare(0, kMt.size(), kMt) == 0) {
            std::string key = f.mangled.substr(kMt.size());
            return key.size() > tag.size() + 2 && key.compare(0, tag.size() + 2, tag + "::") == 0 &&
                   key.find("::", tag.size() + 2) == std::string::npos;
        }
        std::string mn = mangleNested(tag);
        for (const char* pre : {"_ZN", "_ZNK"}) {
            std::string p = pre + mn;
            if (f.mangled.size() > p.size() && f.mangled.compare(0, p.size(), p) == 0 &&
                std::isdigit(static_cast<unsigned char>(f.mangled[p.size()])))
                return true;
        }
        return false;
    }
    void hideBaseMembers(std::vector<const Param*>& cands, const std::string& tag) {
        bool own = false;
        for (const Param* c : cands)
            if (ownedBy(*c, tag)) own = true;
        if (!own) return;
        // Only a candidate known to come from a base class is dropped.
        std::vector<std::string> bases;
        auto classNamed = [&](const std::string& t) -> const Type* {
            auto it = canonStructs().find(t);
            return it == canonStructs().end() ? nullptr : it->second.get();
        };
        for (const Type* c = classNamed(tag); c && !c->base.empty() && bases.size() < 64;) {
            bases.push_back(c->base);
            c = classNamed(c->base);
        }
        std::vector<const Param*> kept;
        for (const Param* c : cands) {
            bool fromBase = false;
            if (!ownedBy(*c, tag))
                for (const std::string& b : bases)
                    if (ownedBy(*c, b)) fromBase = true;
            if (!fromBase) kept.push_back(c);
        }
        cands = std::move(kept);
    }
    // given: the explicit template arguments (obj.f<T, 3>(..), [temp.arg.explicit]) as carriers.
    std::string memberInstance(const std::string& key, Expr& e, std::size_t firstArg = 1,
                               const std::vector<std::unique_ptr<Expr>>* given = nullptr) {
        auto it = funcTemplateSigs().find(key);
        if (it == funcTemplateSigs().end() || !it->second.fn) {
            err(e.line, e.col, "unknown member template");
            return {};
        }
        const TemplateSig& sig = it->second;
        // (fewer arguments when the rest have default arguments: the caller adds the instance's)
        const std::size_t nArgs = e.kids.size() - firstArg;
        if (sig.fn->params.size() != nArgs && !fitsWithDefaults(*sig.fn, nArgs)) {
            err(e.line, e.col, "wrong number of arguments" + (std::getenv("OKDBG") ? " (member template " + key + ")" : std::string()));
            return {};
        }
        std::vector<std::unique_ptr<Type>> bound(sig.names.size());
        std::vector<bool> isValue(sig.names.size(), false);
        std::vector<std::int64_t> values(sig.names.size(), 0);
        std::size_t nGiven = given ? given->size() : 0;
        for (std::size_t i = 0; i < nGiven && i < bound.size(); ++i) {
            const Expr* c = (*given)[i].get();
            if (!c) continue;
            if (c->ty) {
                bound[i] = cloneType(*c->ty);
                // obj.f<T>() with T = std::remove_pointer_t<decltype(p)> in a generic lambda: the
                // type the decltype names here ([dcl.type.decltype])
                if (hasDecltype(bound[i].get()) && !resolveDecltype(bound[i])) return {};
            } else if (c->text == "v") {
                isValue[i] = true;
                values[i] = static_cast<std::int64_t>(c->ival);
            }
        }
        for (std::size_t i = 0; i < sig.fn->params.size() && i < nArgs; ++i) {
            // {..} for a parameter: a non-deduced context ([temp.deduct.call] p1); it initializes
            // the parameter of the instance (AddEnum(name, &C::mode, {"A", "B"}) for a
            // std::vector<std::string> options).
            if (e.kids[i + firstArg] && e.kids[i + firstArg]->kind == Expr::Kind::Brace) continue;
            ET a = checkExpr(*e.kids[i + firstArg]);
            if (a.bad || !a.type) return {};
            ET d = decay(copyET(a));
            if (sig.fn->params[i].type && !(nGiven && hasPlaceholder(*sig.fn->params[i].type) &&
                                            onlyGiven(*sig.fn->params[i].type, sig, nGiven)) &&
                !deduceArg(*sig.fn->params[i].type, a, sig, bound)) {
                err(e.line, e.col, "conflicting types for a template argument");
                return {};
            }
        }
        std::vector<TArg> args;
        for (std::size_t i = 0; i < sig.names.size(); ++i) {
            if (isValue[i]) {
                TArg a;
                a.isValue = true;
                a.value = values[i];
                args.push_back(std::move(a));
                continue;
            }
            if (!bound[i]) {
                err(e.line, e.col, "cannot deduce template argument '" + sig.names[i] + "'");
                return {};
            }
            TArg a;
            if (valueOfBound(*bound[i], a.value)) {  // a value parameter deduced from an instance tag
                a.isValue = true;
                args.push_back(std::move(a));
                continue;
            }
            a.type = std::move(bound[i]);
            args.push_back(std::move(a));
        }
        std::string inst = instFuncName(key, sig, args);
        bool known = false;
        for (const InstReq& r : instRequests())
            if (r.name == inst) known = true;
        if (!known) {
            InstReq r;
            r.tmpl = key;
            r.name = inst;
            r.args = std::move(args);
            instRequests().push_back(std::move(r));
            if (!makeInstanceNow(key, inst, instRequests().back().args)) instDirty() = true;
        }
        return inst;
    }

    // Whether class 'want' has a constructor of one parameter, not its copy or move constructor,
    // whose parameter is class 'from' (or a base of it) or a constructor template: a probe's answer
    // for convertingTemp (which makes the temporary).
    bool hasConvertingCtor(const Type& want, const Type& from) {
        const Type* T = canonOf(&want);
        if (!T || from.kind != Type::Kind::Struct) return false;
        for (const Param& p : T->params) {
            if (p.name != "<ctor>" || !p.type || p.type->params.size() != 1 || !p.type->params[0].type ||
                explicitMembers().count(p.mangled))
                continue;
            if (p.mangled.compare(0, 7, "\x01" "mtmpl:") == 0) return true;
            const Type* pt = p.type->params[0].type.get();
            if (pt->kind == Type::Kind::Reference && pt->inner) pt = pt->inner.get();
            if (pt->kind != Type::Kind::Struct || pt->tag == T->tag) continue;
            const Type* A = canonOf(pt);
            const Type* F = canonOf(&from);
            if (A && F && (A->tag == F->tag || derivedFrom(*F, *A))) return true;
        }
        return false;
    }
    // An argument of another type for a class parameter: if the class has a constructor of one
    // parameter (not its copy constructor) that takes it, the argument becomes T(arg), a temporary.
    // A converting constructor of class 'want' takes a 'from' ([class.conv.ctor]): not the copy
    // constructor, not an explicit one.
    bool convertsByCtor(const Type& from, const Type& want) {
        const Type* T = canonOf(&want);
        if (!T || T->kind != Type::Kind::Struct || T->tag.empty()) return false;
        bool ok = false;
        for (const Param& p : T->params) {
            if (p.name != "<ctor>" || !p.type || p.type->params.size() != 1 || !p.type->params[0].type) continue;
            // (every use is a copy-initialization: an explicit constructor is not a converting one,
            // [class.conv.ctor] p1, [over.match.copy] p1)
            if (explicitMembers().count(p.mangled)) continue;
            const Type* pt = p.type->params[0].type.get();
            if (pt->kind == Type::Kind::Reference && pt->inner && pt->inner->kind == Type::Kind::Struct &&
                pt->inner->tag == T->tag)
                continue;  // the copy constructor
            ET probe;
            probe.type = cloneType(from);
            probe = decay(std::move(probe));  // "text" is a char array: it is passed as const char *
            if (p.mangled.compare(0, 7, "\x01" "mtmpl:") == 0) {
                // A converting constructor template (unique_ptr<Base> from unique_ptr<Derived>&&).
                auto st = funcTemplateSigs().find(p.mangled.substr(7));
                if (st == funcTemplateSigs().end()) continue;
                std::vector<std::unique_ptr<Type>> tb(st->second.names.size());
                ET a;
                a.type = cloneType(from);
                bool all = deduceArg(*p.type->params[0].type, a, st->second, tb);
                for (auto& b : tb)
                    if (!b) all = false;
                if (all) ok = true;
                continue;
            }
            if (sameType(*pt, *probe.type) || canAssign(*pt, probe)) ok = true;
            if (pt->kind == Type::Kind::Reference && pt->inner && pt->inner->kind == Type::Kind::Struct &&
                probe.type->kind == Type::Kind::Struct) {
                // path(const std::string &) given a std::string ([over.ics.ref]: the reference binds
                // to the object or to a base of it).
                const Type* want0 = canonOf(pt->inner.get());
                const Type* have = canonOf(probe.type.get());
                if (want0 && have && (want0->tag == have->tag || derivedFrom(*have, *want0))) ok = true;
            }
        }
        return ok;
    }
    bool convertingTemp(Expr& arg, const Type& fromIn, const Type& want) {
        // nullptr (a literal the checker types as the integer 0) is a std::nullptr_t for the
        // class's constructors: return nullptr; and c ? sp : nullptr for a shared_ptr ([conv.ptr] p1)
        Type nullT;
        const bool nullLit = arg.kind == Expr::Kind::Int && arg.text == "nullptr";
        if (nullLit) {
            nullT.kind = Type::Kind::Pointer;
            nullT.inner = prim(Type::Kind::Void);
            nullT.nullT = true;
        }
        const Type& from = nullLit ? nullT : fromIn;
        if (!convertsByCtor(from, want)) return false;
        const Type* T = canonOf(&want);
        std::string tmp = "__cv" + std::to_string(tempN_++);
        auto call = mkE(Expr::Kind::Call, arg);
        call->kids.push_back(mkName("\x01" "ctor:" + T->tag, arg));
        call->kids.push_back(eUnary("&", mkName(tmp, arg), arg));
        auto inner = std::make_unique<Expr>();
        inner->kind = arg.kind;
        inner->text = arg.text;
        inner->ival = arg.ival;
        inner->litUnsigned = arg.litUnsigned;
        inner->litRank = arg.litRank;
        inner->line = arg.line;
        inner->col = arg.col;
        inner->file = arg.file;
        inner->kids = std::move(arg.kids);
        inner->ty = std::move(arg.ty);
        inner->checked = std::move(arg.checked);
        call->kids.push_back(std::move(inner));
        arg.kind = Expr::Kind::Comma;
        arg.ival = 7;
        arg.text = tmp;
        arg.ty = cloneType(*T);
        arg.kids.clear();
        arg.checked.reset();
        arg.kids.push_back(std::move(call));
        arg.kids.push_back(mkName(tmp, arg));
        return true;
    }

    // A braced list where an object of class T is expected (an argument {a, b}, [dcl.init.list]):
    // a temporary T. A constructor whose parameter count matches takes the values; otherwise the
    // class is an aggregate: its implicit constructor (default member initializers) runs if it has
    // one, then each value goes to the next field, and without one the other fields are zero.
    // x = {a, b} ([expr.ass] p9): for a class, x = T{a, b} (a temporary made from the list, then
    // the class's assignment); for a scalar, x = {} is x = 0 and x = {v} is x = v.
    // A class whose user-declared operator= all take a number or a pointer (none a class).
    bool scalarAssignOnly(const Type& t) {
        const Type* c = canonOf(&t);
        if (!c) return false;
        bool any = false;
        for (const Param& f : c->params) {
            if (f.name != "operator=" || f.mangled.empty() || !f.type || f.type->params.size() != 1) continue;
            const Type* pt = f.type->params[0].type.get();
            if (pt && pt->kind == Type::Kind::Reference && pt->inner) pt = pt->inner.get();
            if (!pt || pt->kind == Type::Kind::Struct || pt->kind == Type::Kind::Union) return false;
            any = true;
        }
        return any;
    }
    void braceAssign(Expr& e) {
        ++quiet_;
        ET lhs = checkExpr(*e.kids[0]);
        --quiet_;
        if (lhs.bad || !lhs.type) return;
        Expr& b = *e.kids[1];
        if (lhs.type->kind == Type::Kind::Struct && !scalarAssignOnly(*lhs.type)) {
            braceToTemp(b, *lhs.type);
            return;
        }
        // (a class whose only assignment takes a number or a pointer, std::atomic<T *>: x = {}
        // is x = T() through it, [expr.ass] p9 with [over.ics.list] p10)
        if (b.kids.size() > 1) return;  // the checker reports the list
        if (b.kids.empty()) {
            auto zero = mkE(Expr::Kind::Int, b);
            zero->ival = 0;
            e.kids[1] = std::move(zero);
        } else {
            e.kids[1] = std::move(b.kids[0]);
        }
    }

    // Store value v into the place `dst` of type ft, as part of a temporary made from a braced list:
    // a braced value for a class becomes a temporary of that class, one for an array is stored
    // element by element (the temporary was zeroed or constructed first, so the rest stay).
    // inPlace: dst is not built yet (zeroed memory of an aggregate built member by member,
    // aggregateInPlace): an element of a class with constructors is copy-initialized there
    // ([dcl.init.aggr] p4) and an element the list leaves out is value-initialized (p5), not
    // assigned (std::array<std::string, 3> s = {"a", "bb", "ccc"} assigned to strings never made).
    template <class Add>
    void braceStore(std::unique_ptr<Expr> dst, const Type& ft, std::unique_ptr<Expr> v, Add& addE, const Expr& at,
                    bool inPlace = false) {
        const Type* fc = ft.kind == Type::Kind::Struct ? canonOf(&ft) : nullptr;
        const bool builds = inPlace && fc && !fc->tag.empty() && (fc->needCtor || fc->needDtor || hasUserCopy(*fc));
        if (v->kind == Expr::Kind::Brace && ft.kind == Type::Kind::Array && ft.inner) {
            std::vector<std::unique_ptr<Expr>> items = std::move(v->kids);
            std::size_t total = items.size();
            const Type* ec = ft.inner->kind == Type::Kind::Struct ? canonOf(ft.inner.get()) : nullptr;
            std::int64_t bound = 0;
            if (inPlace && ec && ec->needCtor && ft.bound && evalInt(*ft.bound, bound) && bound > (std::int64_t)total)
                total = static_cast<std::size_t>(bound);
            for (std::size_t k = 0; k < total; ++k) {
                if (k < items.size() && !items[k]) continue;
                auto ix = mkE(Expr::Kind::Index, at);
                ix->kids.push_back(cloneExpr(*dst));
                auto n = mkE(Expr::Kind::Int, at);
                n->ival = k;
                ix->kids.push_back(std::move(n));
                if (k >= items.size()) {
                    auto call = mkE(Expr::Kind::Call, at);
                    call->kids.push_back(mkName("\x01" "ctor:" + ec->tag, at));
                    call->kids.push_back(eUnary("&", std::move(ix), at));
                    addE(std::move(call));
                    continue;
                }
                braceStore(std::move(ix), *ft.inner, std::move(items[k]), addE, at, inPlace);
            }
            return;
        }
        if (ft.kind == Type::Kind::Reference && dst->kind == Expr::Kind::Member) {
            // A reference member is bound to its value, not assigned through ([dcl.init.aggr] p4,
            // [dcl.init.ref]), as in Parser::braceTemp: its slot (ival 11) takes the address.
            // Builder b{sheets, &ctx, {}, {..}} (brace elision, Browser/Layout.cpp) wrote through
            // the slot's zero: a crash.
            dst->ival = 11;
            addE(eAssignNode(std::move(dst), eUnary("&", std::move(v), at), at));
            return;
        }
        if (v->kind == Expr::Kind::Brace && ft.kind == Type::Kind::Struct) braceToTemp(*v, ft);
        if (builds) {
            auto call = mkE(Expr::Kind::Call, at);
            call->kids.push_back(mkName("\x01" "cinit:" + fc->tag, at));
            call->kids.push_back(eUnary("&", std::move(dst), at));
            call->kids.push_back(std::move(v));
            addE(std::move(call));
            return;
        }
        addE(eAssignNode(std::move(dst), std::move(v), at));
    }

    void braceToTemp(Expr& b, const Type& want) {
        const Type* T = canonOf(&want);
        if (!T || T->tag.empty()) return;
        std::string tag = T->tag;
        std::vector<std::unique_ptr<Expr>> vals = std::move(b.kids);
        b.kids.clear();
        bool viaCtor = false;
        bool listCtor = false;  // [over.match.list] p1.1: the whole list goes to an initializer-list constructor
        for (const Param& p : T->params)
            if (p.name == "<ctor>" && p.type && p.type->params.size() == 1 && isInitListType(p.type->params[0].type.get()))
                listCtor = !vals.empty();
        for (const Param& p : T->params) {
            if (listCtor) break;
            if (p.name != "<ctor>" || !p.type || p.type->params.size() != vals.size()) continue;
            if (vals.empty()) continue;
            const Type* a0 = p.type->params[0].type.get();
            bool copy = vals.size() == 1 && a0 && a0->kind == Type::Kind::Reference && a0->inner &&
                        a0->inner->kind == Type::Kind::Struct && a0->inner->tag == tag;
            if (!copy) viaCtor = true;
        }
        std::string tmp = "__bt" + std::to_string(tempN_++);
        std::unique_ptr<Expr> seq;
        auto addE = [&](std::unique_ptr<Expr> x) { seq = seq ? eCommaNode(std::move(seq), std::move(x), b) : std::move(x); };
        auto self = [&]() { return eUnary("&", mkName(tmp, b), b); };
        if (listCtor) {
            // v = {{1, 2, 3}} for a vector<V3>: one element V3{1, 2, 3} (as T{a, b} below).
            auto call = mkE(Expr::Kind::Call, b);
            call->kids.push_back(mkName("\x01" "ctor:" + tag, b));
            call->kids.push_back(self());
            auto list = mkE(Expr::Kind::Brace, b);
            list->ival = 5;
            for (auto& v : vals) list->kids.push_back(std::move(v));
            call->kids.push_back(std::move(list));
            addE(std::move(call));
        } else if (viaCtor) {
            auto call = mkE(Expr::Kind::Call, b);
            call->kids.push_back(mkName("\x01" "ctor:" + tag, b));
            call->kids.push_back(self());
            for (auto& v : vals) call->kids.push_back(std::move(v));
            addE(std::move(call));
        } else if (!vals.empty() && aggregateInPlace(*T)) {
            // An aggregate whose members construct (as Parser::braceTemp): each member is
            // copy-initialized in place ([dcl.init.aggr] p4), the others take their default member
            // initializers or are value-initialized (p5). v.push_back({"a", 5}) for a struct with
            // a std::string and a class member built the whole object and then assigned members
            // that were never built.
            auto zero = mkE(Expr::Kind::Call, b);
            zero->kids.push_back(mkName("\x01" "zero:", b));
            zero->kids.push_back(self());
            addE(std::move(zero));
            {
                // Brace elision here too ([dcl.init.aggr] p16): v.push_back({a, b, c}) for a
                // std::array<Vec3, 3> gives its one array member the three values.
                std::size_t pos = 0;
                auto rebuilt = elide(T, vals, pos, b, T);
                for (; pos < vals.size(); ++pos) rebuilt->kids.push_back(std::move(vals[pos]));
                vals = std::move(rebuilt->kids);
            }
            auto dmis = memberDefaults().find(tag);
            std::size_t i = 0;
            for (const Param& f : T->params) {
                if (!f.mangled.empty() || !f.type || f.type->kind == Type::Kind::Function || isSpecialName(f.name) ||
                    f.name.empty())
                    continue;
                std::unique_ptr<Expr> v;
                if (i < vals.size()) v = std::move(vals[i]);
                else if (dmis != memberDefaults().end() && dmis->second.count(f.name) && dmis->second.at(f.name))
                    v = cloneExpr(*dmis->second.at(f.name));
                ++i;
                auto field = mkE(Expr::Kind::Member, b);
                field->text = ".";
                field->kids.push_back(mkName(tmp, b));
                field->kids.push_back(mkName(f.name, b));
                const Type* ft = f.type->kind == Type::Kind::Struct ? canonOf(f.type.get()) : nullptr;
                if (ft && !ft->tag.empty() && (ft->needCtor || ft->needDtor || hasUserCopy(*ft))) {
                    if (!v && !ft->needCtor) continue;
                    auto call = mkE(Expr::Kind::Call, b);
                    call->kids.push_back(mkName("\x01" + std::string(v ? "cinit:" : "ctor:") + ft->tag, b));
                    call->kids.push_back(eUnary("&", std::move(field), b));
                    if (v && v->kind == Expr::Kind::Brace) braceToTemp(*v, *ft);
                    if (v) call->kids.push_back(std::move(v));
                    addE(std::move(call));
                    continue;
                }
                if (!v) continue;
                braceStore(std::move(field), *f.type, std::move(v), addE, b, true);
            }
            if (i < vals.size()) err(b.line, b.col, "too many initializers");
        } else {
            if (T->needCtor) {
                auto call = mkE(Expr::Kind::Call, b);
                call->kids.push_back(mkName("\x01" "ctor:" + tag, b));
                call->kids.push_back(self());
                addE(std::move(call));
            } else {
                // An aggregate: members the list does not name are value-initialized, zero here.
                auto call = mkE(Expr::Kind::Call, b);
                call->kids.push_back(mkName("\x01" "zero:", b));
                call->kids.push_back(self());
                addE(std::move(call));
            }
            // Brace elision ([dcl.init.aggr] p15) also for a temporary: Values{x, y, z, w} with
            // Values = std::array<float, 4> gives its one array member all four values; also when
            // the elements construct (std::array<Vec3, 3>{a, b, c}: only an implicit constructor).
            const bool onlyImplicit = [&] {
                if (T->hasVptr || !T->base.empty()) return false;
                for (const Param& q : T->params)
                    if (q.name == "<ctor>" && q.type && !q.type->params.empty()) {
                        const Type* a0 = q.type->params[0].type.get();
                        const bool copy = q.type->params.size() == 1 && a0 && a0->kind == Type::Kind::Reference &&
                                          a0->inner && a0->inner->kind == Type::Kind::Struct && a0->inner->tag == tag;
                        if (!copy) return false;
                    }
                return true;
            }();
            if (aggregateOf(T) || (onlyImplicit && vals.size() > 1)) {
                std::size_t pos = 0;
                auto rebuilt = elide(T, vals, pos, b, aggregateOf(T) ? nullptr : T);
                for (; pos < vals.size(); ++pos) rebuilt->kids.push_back(std::move(vals[pos]));
                vals = std::move(rebuilt->kids);
            }
            std::size_t i = 0;
            for (const Param& f : T->params) {
                if (!f.mangled.empty() || !f.type || f.type->kind == Type::Kind::Function || f.name == "__vptr" ||
                    f.name == "__basepad" || f.name.empty() || f.name[0] == '<')
                    continue;
                std::unique_ptr<Expr> v;
                if (i < vals.size()) v = std::move(vals[i]);
                else if (!T->needCtor && f.type->kind != Type::Kind::Struct && f.type->kind != Type::Kind::Union &&
                         f.type->kind != Type::Kind::Array)
                    v = mkE(Expr::Kind::Int, b);
                ++i;
                if (!v) continue;
                auto field = mkE(Expr::Kind::Member, b);
                field->text = ".";
                field->kids.push_back(mkName(tmp, b));
                field->kids.push_back(mkName(f.name, b));
                braceStore(std::move(field), *f.type, std::move(v), addE, b);
            }
            if (i < vals.size()) err(b.line, b.col, "too many initializers");
        }
        if (!seq) seq = mkE(Expr::Kind::Int, b);
        b.kind = Expr::Kind::Comma;
        b.ival = 7;
        b.text = tmp;
        b.ty = cloneType(*T);
        b.kids.push_back(std::move(seq));
        b.kids.push_back(mkName(tmp, b));
    }

    // ---- RTTI: typeid and dynamic_cast ([expr.typeid], [expr.dynamic.cast]) ----
    std::set<std::string> tiDone_;  // type_info objects already in the file
    std::vector<std::unique_ptr<Decl>> tiDecls_;
    // The type_info object of t: made (weak) if the file does not have it yet; its symbol.
    std::string ensureTypeInfo(const Type& t, const Expr& at) {
        std::string sym = typeInfoSym(t);
        if (scopes_.front().count(sym)) return sym;
        std::vector<std::unique_ptr<Decl>> made;
        makeTypeInfo(t, made, tiDone_, at.line, at.col, at.file);
        for (auto& d : made) {
            Sym s;
            s.type = cloneType(*d->type);
            scopes_.front()[d->name] = std::move(s);
            tiDecls_.push_back(std::move(d));
        }
        return sym;
    }
    std::unique_ptr<Type> constTypeInfoPtr() {
        auto ti = prim(Type::Kind::Struct);
        ti->tag = "std::type_info";
        ti->cnst = true;
        return ptrTo(std::move(ti));
    }
    // ((void **)x.__vptr)[-1]: the type_info address in the vtable of the object x (Itanium ABI 2.5.2:
    // the word before the address point).
    std::unique_ptr<Expr> vtableTypeInfo(std::unique_ptr<Expr> obj, const Expr& at) {
        auto mem = mkE(Expr::Kind::Member, at);
        mem->text = ".";
        mem->kids.push_back(std::move(obj));
        mem->kids.push_back(mkName("__vptr", at));
        auto cast = mkE(Expr::Kind::Cast, at);
        cast->ty = ptrTo(ptrTo(prim(Type::Kind::Void)));
        cast->kids.push_back(std::move(mem));
        auto one = mkE(Expr::Kind::Int, at);
        one->ival = 1;
        auto idx = mkE(Expr::Kind::Index, at);
        idx->kids.push_back(std::move(cast));
        idx->kids.push_back(eUnary("-", std::move(one), at));
        return idx;
    }
    // The class of the structured binding's hidden variable 'var' is tuple-like: the file writes
    // std::tuple_size<E> for it ([dcl.struct.bind] p4). (std::tuple and std::array are read
    // element by element in checkBinding instead.)
    const Type* userTupleLike(const std::string& var, const Expr& at) {
        if (tupleLikeTags().empty()) return nullptr;
        ++quiet_;
        auto probe = mkName(var, at);
        ET v = checkExpr(*probe);
        --quiet_;
        if (v.bad || !v.type) return nullptr;
        const Type* t = v.type.get();
        if (t->kind == Type::Kind::Reference && t->inner) t = t->inner.get();
        const Type* cs = t->kind == Type::Kind::Struct ? canonOf(t) : nullptr;
        return cs && (tupleLikeTags().count(cs->tag) || tupleLikeTags().count(t->tag)) ? cs : nullptr;
    }
    // auto &&e_k = "sbget:e:k"; (the parser's addBindingRefs): for a tuple-like class, e.get<k>()
    // when the class has a member template get, else get<k>(e) ([dcl.struct.bind] p4); for any
    // other hidden variable, a dead int.
    void bindingRef(Decl& d) {
        std::string rest = d.init->text.substr(7);
        std::size_t colon = rest.rfind(':');
        std::string var = rest.substr(0, colon);
        std::uint64_t index = std::stoull(rest.substr(colon + 1));
        const Expr& at = *d.init;
        const Type* cs = userTupleLike(var, at);
        if (!cs) {
            d.type = prim(Type::Kind::Int);
            d.init = mkE(Expr::Kind::Int, at);
            return;
        }
        auto carrier = mkE(Expr::Kind::Cast, at);
        carrier->text = "v";
        carrier->ival = index;
        bool member = false;
        for (const Param& f : cs->params)
            if (f.name == "get" && f.mangled.compare(0, 7, "\x01" "mtmpl:") == 0) member = true;
        auto call = mkE(Expr::Kind::Call, at);
        if (member) {
            auto fn = mkName("get", at);
            fn->kids.push_back(std::move(carrier));
            auto m = mkE(Expr::Kind::Member, at);
            m->text = ".";
            m->kids.push_back(mkName(var, at));
            m->kids.push_back(std::move(fn));
            call->kids.push_back(std::move(m));
        } else {
            auto fn = mkName("\x01" "tmpl:get", at);
            fn->kids.push_back(std::move(carrier));
            call->kids.push_back(std::move(fn));
            call->kids.push_back(mkName(var, at));
        }
        d.init = std::move(call);
    }
    // A structured binding's name ([dcl.struct.bind] p3-p5): element i of the hidden variable, an
    // array element or the i-th non-static data member (base class members first, as laid out).
    ET checkBinding(Expr& e) {
        std::string rest = e.text.substr(4);
        std::size_t colon = rest.rfind(':');
        std::string var = rest.substr(0, colon);
        int index = std::stoi(rest.substr(colon + 1));
        ++quiet_;
        auto probe = mkName(var, e);
        ET v = checkExpr(*probe);
        --quiet_;
        if (v.bad || !v.type) return bad(e.line, e.col);
        const Type* t = v.type.get();
        if (t->kind == Type::Kind::Reference && t->inner) t = t->inner.get();
        if (t->kind == Type::Kind::Array || t->kind == Type::Kind::Pointer) {
            // (auto [x, y] = arr; makes the hidden variable a pointer to arr here, not a copy of
            // the array: the names read and write arr itself.)
            auto idx = mkE(Expr::Kind::Int, e);
            idx->ival = static_cast<std::uint64_t>(index);
            e.kind = Expr::Kind::Index;
            e.text.clear();
            e.kids.clear();
            e.kids.push_back(mkName(var, e));
            e.kids.push_back(std::move(idx));
            return checkExpr(e);
        }
        const Type* cs = t->kind == Type::Kind::Struct ? canonOf(t) : nullptr;
        if (!cs) {
            err(e.line, e.col, "a structured binding needs a class or an array");
            return bad(e.line, e.col);
        }
        if (userTupleLike(var, e)) {
            // A tuple-like class: name i is the hidden reference made from get<i> at the
            // declaration (bindingRef).
            e.text = var + "_" + std::to_string(index);
            e.kids.clear();
            return checkExpr(e);
        }
        auto isStd = [&](const char* name) {
            const std::string a = std::string("std::") + name + "<", b = std::string(name) + "<";
            return cs->tag.compare(0, a.size(), a) == 0 || cs->tag.compare(0, b.size(), b) == 0;
        };
        auto member = [&](std::unique_ptr<Expr> obj, const char* f) {
            auto m = mkE(Expr::Kind::Member, e);
            m->text = ".";
            m->kids.push_back(std::move(obj));
            m->kids.push_back(mkName(f, e));
            return m;
        };
        if (isStd("tuple")) {
            // std::tuple is tuple-like ([dcl.struct.bind] p4, [tuple.helper]): name i is get<i>(e),
            // in our <tuple> the head of the i-th tail (e.__t.__t.__h for i = 2), an lvalue of
            // element type that reads and writes the hidden variable's element.
            std::unique_ptr<Expr> at = mkName(var, e);
            for (int i = 0; i < index; ++i) at = member(std::move(at), "__t");
            ++quiet_;
            ET probeT = checkExpr(*member(cloneExpr(*at), "__h"));
            --quiet_;
            if (probeT.bad) {
                err(e.line, e.col, "too many names in a structured binding");
                return bad(e.line, e.col);
            }
            std::unique_ptr<Expr> h = member(std::move(at), "__h");
            e.kind = h->kind;
            e.text = h->text;
            e.kids = std::move(h->kids);
            return checkExpr(e);
        }
        if (isStd("array")) {
            // std::array<T, N> is tuple-like too ([array.tuple]): name i is element i.
            auto idx = mkE(Expr::Kind::Int, e);
            idx->ival = static_cast<std::uint64_t>(index);
            e.kind = Expr::Kind::Index;
            e.text.clear();
            e.kids.clear();
            e.kids.push_back(member(mkName(var, e), "__e"));
            e.kids.push_back(std::move(idx));
            return checkExpr(e);
        }
        int k = 0;
        for (const Param& f : cs->params) {
            if (!f.mangled.empty() || !f.type || f.type->kind == Type::Kind::Function || f.name.empty() ||
                f.name[0] == '<' || f.name == "__vptr")
                continue;
            if (k++ != index) continue;
            e.kind = Expr::Kind::Member;
            e.text = ".";
            e.kids.clear();
            e.kids.push_back(mkName(var, e));
            e.kids.push_back(mkName(f.name, e));
            return checkExpr(e);
        }
        err(e.line, e.col, "too many names in a structured binding");
        return bad(e.line, e.col);
    }
    ET checkTypeid(Expr& e) {
        auto ti = canonStructs().find("std::type_info");
        if (ti == canonStructs().end() || !ti->second) {
            err(e.line, e.col, "typeid needs <typeinfo>");
            return bad(e.line, e.col);
        }
        std::unique_ptr<Expr> addr;
        if (e.ty) {
            addr = eUnary("&", mkName(ensureTypeInfo(*e.ty, e), e), e);
        } else if (e.kids.size() == 2 && e.kids[1]) {
            ET a = checkExpr(*e.kids[1]);
            if (a.bad || !a.type) return bad(e.line, e.col);
            const Type* t = a.type.get();
            if (t->kind == Type::Kind::Reference && t->inner) t = t->inner.get();
            const Type* cs = t->kind == Type::Kind::Struct ? canonOf(t) : nullptr;
            if (cs && cs->hasVptr && a.lvalue) {
                // An object of a class with virtual functions: its dynamic type ([expr.typeid] p3).
                addr = vtableTypeInfo(std::move(e.kids[1]), e);
            } else {
                // Otherwise the static type; the operand is not evaluated ([expr.typeid] p4).
                std::unique_ptr<Type> st = cloneType(*t);
                if (cs) st->tag = cs->tag;
                addr = eUnary("&", mkName(ensureTypeInfo(*st, e), e), e);
            }
        } else {
            err(e.line, e.col, "typeid needs a type or an expression");
            return bad(e.line, e.col);
        }
        auto cast = mkE(Expr::Kind::Cast, e);
        cast->ty = constTypeInfoPtr();
        cast->kids.push_back(std::move(addr));
        e.kind = Expr::Kind::Unary;
        e.text = "*";
        e.ty.reset();
        e.kids.clear();
        e.kids.push_back(std::move(cast));
        return checkExpr(e);
    }
    // dynamic_cast<C *>(p): an upcast (or to the same class) is a plain conversion ([expr.dynamic.cast]
    // p5); otherwise (C *)__okay_dyncast_ptr(p, &_ZTI<C>) (lib/eh.c), which finds the whole object
    // and a C in it, also through bases after the primary one (a cast down from or across a second
    // base moves the address). dynamic_cast<void *>(p) is the whole object (p7); dynamic_cast<C &>(x)
    // is *(C *)__okay_dyncast_ref(&x, ..), which ends the program on failure.
    ET checkDyncast(Expr& e) {
        if (!e.ty || e.kids.size() != 2 || !e.kids[1]) return bad(e.line, e.col);
        const Type& T = *e.ty;
        const bool toRef = T.kind == Type::Kind::Reference && T.inner && T.inner->kind == Type::Kind::Struct;
        const bool toVoid = T.kind == Type::Kind::Pointer && T.inner && T.inner->kind == Type::Kind::Void;
        if (!toRef && !toVoid && (T.kind != Type::Kind::Pointer || !T.inner || T.inner->kind != Type::Kind::Struct)) {
            err(e.line, e.col, "dynamic_cast is only done to a pointer or a reference to a class");
            return bad(e.line, e.col);
        }
        ET a = toRef ? checkExpr(*e.kids[1]) : decay(checkExpr(*e.kids[1]));
        if (a.bad || !a.type) return bad(e.line, e.col);
        const Type* at = a.type.get();
        if (toRef && at->kind == Type::Kind::Reference && at->inner) at = at->inner.get();
        const Type* to = toVoid ? nullptr : canonOf(T.inner.get());
        const Type* from = toRef ? (at->kind == Type::Kind::Struct ? canonOf(at) : nullptr)
                           : isPtr(*at) && at->inner && at->inner->kind == Type::Kind::Struct ? canonOf(at->inner.get())
                                                                                              : nullptr;
        if ((!to && !toVoid) || !from || (toRef && !a.lvalue)) {
            err(e.line, e.col, toRef ? "dynamic_cast needs an object of a class" : "dynamic_cast needs a pointer to a class");
            return bad(e.line, e.col);
        }
        auto target = cloneType(T);
        std::unique_ptr<Expr> operand = std::move(e.kids[1]);
        e.kids.clear();
        e.ty.reset();
        if (to && (to->tag == from->tag || derivedFrom(*from, *to))) {
            e.kind = Expr::Kind::Cast;
            e.text.clear();
            e.ty = std::move(target);
            e.kids.push_back(std::move(operand));
            return checkExpr(e);
        }
        if (!from->hasVptr) {
            err(e.line, e.col, "dynamic_cast of a class without virtual functions");
            return bad(e.line, e.col);
        }
        // A reference cast throws std::bad_cast when it fails ([expr.dynamic.cast] p9): through
        // __okay_throw_bad_cast of our <exception>, when the file has it; else lib/eh.c's
        // __okay_dyncast_ref ends the program with the message an uncaught one gives.
        const bool throwing = toRef && scopes_.front().count("__okay_throw_bad_cast");
        const char* fname = toRef && !throwing ? "__okay_dyncast_ref" : "__okay_dyncast_ptr";
        if (!scopes_.front().count(fname)) {
            auto fn = prim(Type::Kind::Function);
            fn->inner = ptrTo(prim(Type::Kind::Char));
            fn->params.emplace_back();
            fn->params.back().type = ptrTo(prim(Type::Kind::Char));
            fn->params.emplace_back();
            fn->params.back().type = ptrTo(prim(Type::Kind::Long));
            auto d = std::make_unique<Decl>();
            d->name = fname;
            d->line = e.line;
            d->col = e.col;
            d->file = e.file;
            d->function = true;
            d->type = cloneType(*fn);
            Sym s;
            s.type = std::move(fn);
            s.func = true;
            scopes_.front()[fname] = std::move(s);
            tiDecls_.push_back(std::move(d));
        }
        auto call = mkE(Expr::Kind::Call, e);
        call->kids.push_back(mkName(fname, e));
        auto a1 = mkE(Expr::Kind::Cast, e);
        a1->ty = ptrTo(prim(Type::Kind::Char));
        a1->kids.push_back(toRef ? eUnary("&", std::move(operand), e) : std::move(operand));
        call->kids.push_back(std::move(a1));
        auto a2 = mkE(Expr::Kind::Cast, e);
        a2->ty = ptrTo(prim(Type::Kind::Long));
        if (toVoid) {
            a2->kids.push_back(mkE(Expr::Kind::Int, e));
        } else {
            Type toCls;
            toCls.kind = Type::Kind::Struct;
            toCls.tag = to->tag;
            a2->kids.push_back(eUnary("&", mkName(ensureTypeInfo(toCls, e), e), e));
        }
        call->kids.push_back(std::move(a2));
        e.ival = 0;
        e.text.clear();
        if (!toRef) {
            e.kind = Expr::Kind::Cast;
            e.ty = std::move(target);
            e.kids.push_back(std::move(call));
            return checkExpr(e);
        }
        std::unique_ptr<Expr> found = std::move(call);
        if (throwing) {
            // (p = __okay_dyncast_ptr(..), p ? p : (__okay_throw_bad_cast(), p))
            std::string p = newTemp(*ptrTo(prim(Type::Kind::Char)), e, false);
            auto thrower = mkE(Expr::Kind::Call, e);
            thrower->kids.push_back(mkName("__okay_throw_bad_cast", e));
            auto orThrow = eCommaNode(std::move(thrower), mkName(p, e), e);
            auto pick = mkE(Expr::Kind::Cond, e);
            pick->kids.push_back(mkName(p, e));
            pick->kids.push_back(mkName(p, e));
            pick->kids.push_back(std::move(orThrow));
            found = eCommaNode(eAssignNode(mkName(p, e), std::move(found), e), std::move(pick), e);
        }
        auto cast = mkE(Expr::Kind::Cast, e);
        cast->ty = ptrTo(cloneType(*target->inner));  // (T is gone with e.ty)
        cast->kids.push_back(std::move(found));
        e.kind = Expr::Kind::Unary;
        e.text = "*";
        e.kids.push_back(std::move(cast));
        return checkExpr(e);
    }

    // An ordinary function (or overload set) named 'name' seen from the namespace being checked,
    // innermost enclosing namespace first, then (fileScope) the file scope; empty if none.
    std::string plainFunctionNamed(const std::string& name, bool fileScope) {
        for (std::string sc = inNs_; !sc.empty();) {
            if (scopes_.front().count(sc + "::" + name) || overloads_.count(sc + "::" + name)) return sc + "::" + name;
            sc = outerScope(sc);
        }
        if (fileScope && (scopes_.front().count(name) || overloads_.count(name))) return name;
        return {};
    }
    ET checkCall(Expr& e) {
        if (e.kids.empty() || !e.kids[0]) return bad(e.line, e.col);
        for (std::size_t i = 1; i < e.kids.size(); ++i) {
            // T{a, b, ..} of an aggregate that needs brace elision (std::array<float, 4>{x, 0, 0, 0},
            // made by the parser as a list that knows its type) is a prvalue of type T
            // ([expr.type.conv] p2), not a braced list: it is built here, so a function template
            // deduces T from it ([temp.deduct.call] p1) and overloads see its class.
            Expr* a = e.kids[i].get();
            if (!a || a->kind != Expr::Kind::Brace || a->ival != 11 || !a->ty) continue;
            auto want = cloneType(*a->ty);
            a->ty.reset();
            a->ival = 0;
            braceToTemp(*a, *want);
        }
        if (e.kids[0]->kind == Expr::Kind::Name && e.kids[0]->text == "__builtin___clear_cache" && e.kids.size() == 3 &&
            e.kids[1] && e.kids[2]) {
            // GCC's builtin that makes new code bytes in [begin, end) visible to instruction fetch:
            // nothing to do on x86-64, whose instruction cache follows stores (Intel SDM vol. 3,
            // 11.6 "self-modifying code"). The operands are still evaluated: (void)(begin, end).
            auto both = eCommaNode(std::move(e.kids[1]), std::move(e.kids[2]), e);
            e.kind = Expr::Kind::Cast;
            e.text.clear();
            e.kids.clear();
            e.kids.push_back(std::move(both));
            e.ty = prim(Type::Kind::Void);
            return checkExprBody(e);
        }
        if (e.kids[0]->kind == Expr::Kind::Name && e.kids[0]->text == "\x01" "typeid") return checkTypeid(e);
        if (e.kids[0]->kind == Expr::Kind::Name && e.kids[0]->text == "\x01" "dyncast") return checkDyncast(e);
        if (e.kids[0]->kind == Expr::Kind::Name && e.kids[0]->text == "\x01" "zero:" && e.kids.size() == 2 &&
            e.kids[1]) {
            checkExpr(*e.kids[1]);  // made by braceToTemp: zero an aggregate's bytes (lowerCall)
            ET r;
            r.type = prim(Type::Kind::Void);
            return r;
        }
        if (e.kids[0]->kind == Expr::Kind::Member && e.kids[0]->text == "->" && e.kids[0]->kids.size() == 2 &&
            e.kids[0]->kids[0])
            rewriteArrow(*e.kids[0]);  // p->f() with a smart pointer p: p.operator->()->f()
        if (e.kids[0]->kind == Expr::Kind::Name && e.kids.size() == 2 && e.kids[1] &&
            (e.kids[0]->text == "\x01" "begin" || e.kids[0]->text == "\x01" "end")) {
            // The range of a range-for: an array's first and one-past-last element, or the
            // class's begin() and end() ([stmt.ranged]).
            bool isEnd = e.kids[0]->text == "\x01" "end";
            auto rb = e.kids[1]->kind == Expr::Kind::Name ? rangeBound_.find(e.kids[1]->text) : rangeBound_.end();
            if (rb != rangeBound_.end()) {
                auto arr = std::move(e.kids[1]);
                auto bound = mkE(Expr::Kind::Int, e);
                if (isEnd) bound->ival = rb->second;
                e.kind = Expr::Kind::Bin;
                e.text = "+";
                e.kids.clear();
                e.kids.push_back(std::move(arr));
                e.kids.push_back(std::move(bound));
                return checkExprBody(e);
            }
            auto mem = mkE(Expr::Kind::Member, e);
            mem->text = ".";
            mem->kids.push_back(std::move(e.kids[1]));
            mem->kids.push_back(mkName(isEnd ? "end" : "begin", e));
            e.kids.clear();
            e.kids.push_back(std::move(mem));
        }
        if (e.kids[0]->kind == Expr::Kind::Name && e.kids[0]->text.compare(0, 8, "\x01" "lambda:") == 0) {
            // [&] { .. }(args), a lambda called where it is written ([expr.prim.lambda.closure] p1):
            // the closure object is made ((captures, tmp) or tmp), then called as any closure
            // object is: (captures, tmp(args)).
            if (checkExpr(*e.kids[0]).bad) return bad(e.line, e.col);
            Expr& k = *e.kids[0];
            if (k.kind == Expr::Kind::Comma && k.kids.size() == 2 && k.kids[1] && k.kids[1]->kind == Expr::Kind::Name) {
                auto seq = std::move(k.kids[0]);
                auto obj = std::move(k.kids[1]);
                auto call = mkE(Expr::Kind::Call, e);
                call->kids = std::move(e.kids);
                call->kids[0] = std::move(obj);
                e.kind = Expr::Kind::Comma;
                e.text.clear();
                e.ival = 0;
                e.kids.clear();
                e.kids.push_back(std::move(seq));
                e.kids.push_back(std::move(call));
                return checkExprBody(e);
            }
        }
        if (!closureFn_.empty() && !(e.kids[0]->kind == Expr::Kind::Name &&
                                     (e.kids[0]->text.empty() || e.kids[0]->text[0] == '\x01'))) {
            // f(args) with f a closure object (a name, or a captured one: *__self->f): its
            // function, with &f first. The type decides, so a callee already rewritten counts.
            const Type* ft = nullptr;
            std::unique_ptr<Type> probed;
            bool probedLvalue = true;
            if (e.kids[0]->kind == Expr::Kind::Name) {
                int at = scopeOf(e.kids[0]->text);
                if (at >= 0) ft = scopes_[static_cast<std::size_t>(at)][e.kids[0]->text].type.get();
                else if (!lamStack_.empty()) ft = nullptr;
            } else if (e.kids[0]->kind == Expr::Kind::Unary || e.kids[0]->kind == Expr::Kind::Member ||
                       e.kids[0]->kind == Expr::Kind::Call || e.kids[0]->kind == Expr::Kind::Index) {
                // (also mk(1)(2) with mk returning a lambda, and v[i](args): [expr.call] p1)
                ++quiet_;
                ET t = checkExpr(*e.kids[0]);
                --quiet_;
                if (!t.bad && t.type) probed = cloneType(*t.type);
                probedLvalue = t.lvalue;
                ft = probed.get();
            }
            if (ft && ft->kind == Type::Kind::Reference && ft->inner) {
                ft = ft->inner.get();
                probedLvalue = true;
            }
            if (ft && ft->kind == Type::Kind::Struct && closureFn_.count(ft->tag)) {
                const std::string tag = ft->tag;
                std::string fname = closureFn_[tag];
                auto obj = std::move(e.kids[0]);
                std::unique_ptr<Expr> self;
                if (obj->kind == Expr::Kind::Call && !probedLvalue) {
                    // A closure that is a call's result (mk(1)(2)): it goes into a hidden local,
                    // destroyed at the end of the full expression ([class.temporary] p4), and is
                    // called there.
                    std::string tmp = newTemp(*ft, e, true);
                    auto assign = withFlag(eAssignNode(mkName(tmp, e), std::move(obj), e), e);
                    self = eCommaNode(std::move(assign), eUnary("&", mkName(tmp, e), e), e);
                } else {
                    self = eUnary("&", std::move(obj), e);
                }
                e.kids[0] = mkName(fname, e);
                e.kids.insert(e.kids.begin() + 1, std::move(self));
                if (generic_.count(tag)) {
                    // a generic lambda: the instance for these arguments
                    std::string inst = genericInstance(tag, e);
                    if (!inst.empty()) e.kids[0]->text = inst;
                }
            }
        }
        if (e.kids[0]->kind == Expr::Kind::Name) argumentDependent(e);
        Expr& c0 = *e.kids[0];
        static const std::string kCtor = "\x01" "ctor:";
        static const std::string kTmpl = "\x01" "tmpl:";
        std::string tmplQual;  // N of N::f for a function template f (the parser's "\x04N" suffix)
        if (c0.kind == Expr::Kind::Name && c0.text.compare(0, kTmpl.size(), kTmpl) == 0) {
            std::size_t sep = c0.text.find('\x04');
            if (sep != std::string::npos) {
                tmplQual = c0.text.substr(sep + 1);
                c0.text.erase(sep);
            }
        }
        if (c0.kind == Expr::Kind::Name && c0.text.compare(0, kTmpl.size(), kTmpl) == 0 && c0.kids.empty() &&
            tmplQual.empty() && scopeOf(c0.text.substr(kTmpl.size())) > 0)
            c0.text = c0.text.substr(kTmpl.size());  // a local of that name (a lambda) hides the templates
        if (c0.kind == Expr::Kind::Name && c0.text.compare(0, kTmpl.size(), kTmpl) == 0 && c0.kids.empty() && method_ &&
            tmplQual.empty()) {  // (N::f names N's template, whatever members the class has)
            // Inside a member function a member of the class hides a namespace function template of
            // the same name ([basic.lookup.unqual], [class.member.lookup]): std::string::find
            // calling find(...) means this->find, not std::find.
            std::string bareName = c0.text.substr(kTmpl.size());
            const Type* st = canonOf(method_);
            if (st)
                for (const Param& f : st->params)
                    if (f.name == bareName && !f.mangled.empty() && !isSpecialName(f.name)) c0.text = bareName;
        }
        if (c0.kind == Expr::Kind::Name && c0.text.compare(0, kTmpl.size(), kTmpl) == 0) {
            std::string name = c0.text.substr(kTmpl.size());
            if (!funcTemplateSigs().count(name)) {
                // A static member function template (f or C::f): looked up from the class or
                // namespace the call is in, outwards ([basic.lookup.unqual], [basic.lookup.qual]).
                for (std::string sc = inNs_; !sc.empty();) {
                    if (funcTemplateSigs().count(sc + "::" + name)) {
                        name = sc + "::" + name;
                        break;
                    }
                    sc = outerScope(sc);
                    if (sc.empty()) break;
                }
            }
            if (!tmplQual.empty()) {
                // N::f(args) where N has an ordinary function f that takes this many arguments and
                // no template is known to be N's own (templates are kept by their bare name):
                // N's f ([basic.lookup.qual] p1). std::filesystem::copy(a, b, opts) took the
                // algorithm std::copy.
                const std::string q = tmplQual + "::" + name;
                const std::size_t nargs = e.kids.size() - 1;
                bool fits = false;
                auto ov = overloads_.find(q);
                if (ov != overloads_.end()) {
                    for (const Param& p : ov->second)
                        if (p.type && (p.type->params.size() == nargs || fitsWithDefaults(*p.type, nargs))) fits = true;
                } else {
                    auto f = scopes_.front().find(q);
                    if (f != scopes_.front().end() && f->second.func && f->second.type &&
                        (f->second.type->params.size() == nargs || fitsWithDefaults(*f->second.type, nargs)))
                        fits = true;
                }
                bool ownTemplate = funcTemplateSigs().count(q) > 0;
                if (fits && !ownTemplate && tmplQual != "std") {
                    c0.text = q;
                    return checkCall(e);
                }
            }
            // The function templates of this name (name, name#1, ...): the first whose parameter
            // count fits and whose arguments deduce ([temp.over], [temp.deduct.call]).
            std::vector<std::string> keys;
            for (int k = 0;; ++k) {
                std::string key = k == 0 ? name : name + "#" + std::to_string(k);
                auto it = funcTemplateSigs().find(key);
                if (it == funcTemplateSigs().end()) break;
                // (or fewer arguments, the rest with default arguments, [dcl.fct.default] p1)
                if (it->second.fn && (it->second.fn->params.size() == e.kids.size() - 1 ||
                                      fitsWithDefaults(*it->second.fn, e.kids.size() - 1)))
                    keys.push_back(key);
            }
            if (keys.empty()) {
                // No template of this name takes this many arguments: an ordinary function of the
                // name may (std::filesystem::remove(p, ec) beside the algorithm std::remove).
                std::string plain;
                if (!tmplQual.empty()) {
                    // N::f: only N's own f (or the file scope's when N is not a namespace we know)
                    std::string q = tmplQual + "::" + name;
                    if (scopes_.front().count(q) || overloads_.count(q)) {
                        c0.text = q;
                        return checkCall(e);
                    }
                }
                plain = plainFunctionNamed(name, true);
                if (!plain.empty()) {
                    c0.text = plain;
                    return checkCall(e);
                }
                if (!funcTemplateSigs().count(name)) err(e.line, e.col, "unknown function template '" + name + "'");
                else err(e.line, e.col, "wrong number of arguments" + (std::getenv("OKDBG") ? " (function template " + name + ")" : std::string()));
                return bad(e.line, e.col);
            }
            std::vector<ET> argTypes;
            std::vector<bool> braced;  // f({a, b}): the list's first element stands for it below
            std::set<std::size_t> emptyList;  // f({}): those arguments
            for (std::size_t i = 1; i < e.kids.size(); ++i) {
                const Expr& k = *e.kids[i];
                const bool list = k.kind == Expr::Kind::Brace && !k.kids.empty() && k.kids[0];
                if (k.kind == Expr::Kind::Brace && k.kids.empty()) {
                    // f({}): an empty list deduces nothing, not even an initializer_list<T>
                    // ([temp.deduct.call] p1); it initializes a non-deduced parameter (std::vector<Type>
                    // given {}, Script/EngineApiInternal.hpp's method).
                    ET none;
                    none.type = prim(Type::Kind::Void);
                    argTypes.push_back(std::move(none));
                    braced.push_back(true);
                    emptyList.insert(i - 1);
                    continue;
                }
                ++quiet_;
                ET a = list ? checkExpr(*k.kids[0]) : ET{};
                --quiet_;
                if (!list) a = checkExpr(*e.kids[i]);
                if (a.bad || !a.type) return bad(e.line, e.col);
                argTypes.push_back(std::move(a));
                braced.push_back(list);
            }
            const TemplateSig* chosen = nullptr;
            std::vector<std::unique_ptr<Type>> bound;
            // Explicit value arguments (get<0>(t), [temp.arg.explicit]): carried as "v" casts.
            std::vector<bool> given(c0.kids.size(), false);
            for (std::size_t i = 0; i < c0.kids.size(); ++i)
                given[i] = c0.kids[i] && !c0.kids[i]->ty && c0.kids[i]->text == "v";
            for (const std::string& key : keys) {
                const TemplateSig& cand = funcTemplateSigs()[key];
                std::vector<std::unique_ptr<Type>> b(cand.names.size());
                bool ok = true;
                for (std::size_t i = 0; i < c0.kids.size() && i < b.size(); ++i) {
                    if (c0.kids[i] && c0.kids[i]->ty) {
                        b[i] = cloneType(*c0.kids[i]->ty);
                        if (hasDecltype(b[i].get()) && !resolveDecltype(b[i])) ok = false;
                    }
                    bool wantsValue = i < cand.isType.size() && !cand.isType[i];
                    if (given[i] != wantsValue) ok = false;
                }
                for (std::size_t i = 0; i < cand.fn->params.size() && i < argTypes.size() && ok; ++i) {
                    if (braced[i]) {
                        // A braced list deduces only an initializer_list<T> parameter, T from its
                        // elements ([temp.deduct.call] p1).
                        const Type* pt = cand.fn->params[i].type.get();
                        if (pt && pt->kind == Type::Kind::Reference && pt->inner) pt = pt->inner.get();
                        std::string elem;
                        if (pt && isInitListType(pt) && emptyList.count(i)) {
                            ok = false;
                            continue;
                        }
                        if (pt && isInitListType(pt)) {
                            std::size_t lt = pt->tag.find('<');
                            elem = pt->tag.substr(lt + 1, pt->tag.size() - lt - 2);
                        } else {
                            // Any other parameter: a non-deduced context (std::vector<Type> given
                            // {t}); its type comes from elsewhere or is written out, and the list
                            // initializes it as for an ordinary parameter.
                            continue;
                        }
                        // (an argument in an instance tag is written with its length first: 2\x02T)
                        std::size_t digits = 0;
                        while (digits < elem.size() && elem[digits] >= '0' && elem[digits] <= '9') ++digits;
                        elem = elem.substr(digits);
                        if (elem.find('\x02') == std::string::npos) continue;  // initializer_list<std::uint32_t>: nothing to deduce
                        if (elem.size() < 2 || elem[0] != '\x02') {
                            ok = false;
                            continue;
                        }
                        Type pat;
                        pat.kind = Type::Kind::Struct;
                        pat.tag = elem;
                        if (!deduceArg(pat, argTypes[i], cand, b)) ok = false;
                        continue;
                    }
                    // (a parameter that names no template parameter takes no part in deduction,
                    // [temp.deduct.call] p4: it is checked below like an ordinary one)
                    if (cand.fn->params[i].type && hasPlaceholder(*cand.fn->params[i].type) &&
                        !onlyGiven(*cand.fn->params[i].type, cand, c0.kids.size()) &&
                        !deduceArg(*cand.fn->params[i].type, argTypes[i], cand, b))
                        ok = false;
                }
                // A parameter that names no template parameter must take its argument as an
                // ordinary one does ([temp.deduct.call] p4, [over.match.viable]): operator==(const
                // optional<T> &, nullopt_t) is not a candidate for o == 7.
                for (std::size_t i = 0; i < cand.fn->params.size() && i < argTypes.size() && ok; ++i)
                    if (cand.fn->params[i].type && !braced[i] && !hasPlaceholder(*cand.fn->params[i].type) &&
                        fitScore(*cand.fn->params[i].type, decay(copyET(argTypes[i]))) < 0 &&
                        !userConvertible(*cand.fn->params[i].type, decay(copyET(argTypes[i]))))
                        ok = false;
                for (std::size_t i = 0; i < b.size() && ok; ++i)
                    if (!b[i] && !(i < given.size() && given[i])) {
                        // Not deduced: a defaulted parameter takes its default in the instance.
                        if (i < cand.hasDef.size() && cand.hasDef[i]) {
                            b[i] = prim(Type::Kind::Struct);
                            b[i]->tag = kDefaultArgTag;
                        } else {
                            ok = false;
                        }
                    }
                if (!ok) continue;
                if (!sfinaeFailed().empty()) {
                    // The instance of this candidate could not be formed (SFINAE): try the next one.
                    std::vector<TArg> probe;
                    for (std::size_t i = 0; i < cand.names.size(); ++i) {
                        TArg a;
                        if (i < given.size() && given[i]) {
                            a.isValue = true;
                            a.value = static_cast<std::int64_t>(c0.kids[i]->ival);
                        } else if (b[i]) {
                            a.type = cloneType(*b[i]);
                        }
                        probe.push_back(std::move(a));
                    }
                    if (sfinaeFailed().count(key + "|" + instFuncName(key, cand, probe))) continue;
                }
                chosen = &cand;
                name = key;
                bound = std::move(b);
                break;
            }
            if (!chosen) {
                // No template fits (a substitution failure, [temp.deduct] p8): the ordinary
                // functions of the name are candidates too ([over.match.funcs] p7), as when no
                // template takes this many arguments (above): MixField(h, 1.5f) beside a template
                // enabled only for enumerations.
                std::string plain = plainFunctionNamed(name, tmplQual.empty());
                if (!tmplQual.empty() && (scopes_.front().count(tmplQual + "::" + name) || overloads_.count(tmplQual + "::" + name)))
                    plain = tmplQual + "::" + name;
                if (!plain.empty() && c0.kids.empty()) {
                    c0.text = plain;
                    return checkCall(e);
                }
                err(e.line, e.col, "no function template '" + name + "' fits these arguments");
                return bad(e.line, e.col);
            }
            const TemplateSig& sig = *chosen;
            std::vector<TArg> args;
            for (std::size_t i = 0; i < sig.names.size(); ++i) {
                TArg a;
                if (i < given.size() && given[i]) {
                    a.isValue = true;
                    a.value = static_cast<std::int64_t>(c0.kids[i]->ival);
                    args.push_back(std::move(a));
                    continue;
                }
                if (!bound[i]) {
                    err(e.line, e.col, "cannot deduce template argument '" + sig.names[i] + "'");
                    return bad(e.line, e.col);
                }
                if (valueOfBound(*bound[i], a.value)) {  // a value parameter deduced from an instance tag
                    a.isValue = true;
                    args.push_back(std::move(a));
                    continue;
                }
                a.type = std::move(bound[i]);
                args.push_back(std::move(a));
            }
            std::string inst = instFuncName(name, sig, args);
            bool known = false;
            for (const InstReq& r : instRequests())
                if (r.name == inst && r.tmpl == name) known = true;  // (name#k: another overload's instance)
            if (!known) {
                InstReq r;
                r.tmpl = name;
                r.name = inst;
                r.args = std::move(args);
                instRequests().push_back(std::move(r));
                if (!makeInstanceNow(name, inst, instRequests().back().args)) instDirty() = true;
                if (!scopes_.front().count(inst) && !overloads_.count(inst)) {
                    // Asked for in this round: its return type is known only once the file is read
                    // again with the instance. Until then the call has no type, so nothing is
                    // deduced from it (auto m = make_tuple(..); get<0>(m) chose the copy for no
                    // elements when the call was taken to give an int).
                    return bad(e.line, e.col);
                }
            }
            c0.text = inst;
        } else if (c0.kind == Expr::Kind::Name && c0.text == "\x01" "dtorref:") {
            // The end of a reference local's block: if it was bound to a temporary (which then
            // became the local itself, materializeRef), that object's destructor; else nothing.
            const Type* rt = localTypeOfAddrArg(e);
            return dtorOrNothing(e, c0, rt);
        } else if (c0.kind == Expr::Kind::Name && c0.text == "\x01" "dtorptr:") {
            // The unwinding record of an "auto x = e;" or reference local ([except.ctor] p2): the
            // address of the destructor of the object the local is (its deduced class, or the
            // temporary a reference became, materializeRef), or 0: a reference bound to another
            // object destroys nothing.
            const Type* rt = localTypeOfAddrArg(e);
            const Param* dt = nullptr;
            if (rt && rt->kind == Type::Kind::Struct)
                if (const Type* st = canonOf(rt))
                    for (const Param& q : st->params)
                        if (q.name == "<dtor>" && !q.mangled.empty()) dt = &q;
            e.kids.clear();
            e.text.clear();
            if (!dt) {
                e.kind = Expr::Kind::Int;
                e.ival = 0;
                return checkExpr(e);
            }
            auto fn = mkE(Expr::Kind::Name, e);
            fn->text = dt->mangled;
            e.kind = Expr::Kind::Cast;
            e.ty = prim(Type::Kind::Long);
            e.kids.push_back(std::move(fn));
            return checkExpr(e);
        } else if (c0.kind == Expr::Kind::Name && c0.text.compare(0, 8, "\x01" "slauto:") == 0 && e.kids.size() == 2 &&
                   e.kids[1]) {
            // static auto x = e; ([dcl.type.auto.deduct] p4, [stmt.dcl] p3): the hidden global
            // takes e's type (decayed, without the reference) and is copy-initialized from e.
            const std::string g = c0.text.substr(8);
            auto it = slAuto_.find(g);
            int at = scopeOf(g);
            ET src = decay(checkExpr(*e.kids[1]));
            if (src.bad || !src.type || it == slAuto_.end() || !it->second || at < 0) return bad(e.line, e.col);
            std::unique_ptr<Type> t = cloneType(*src.type);
            if (t->kind == Type::Kind::Reference && t->inner) t = cloneType(*t->inner);
            t->cnst = false;
            it->second->type = cloneType(*t);
            scopes_[static_cast<std::size_t>(at)][g].type = cloneType(*t);
            std::unique_ptr<Expr> init = std::move(e.kids[1]);
            e.kids.clear();
            if (t->kind == Type::Kind::Struct) {
                e.kind = Expr::Kind::Call;
                e.kids.push_back(mkName("\x01" "cinit:" + t->tag, e));
                e.kids.push_back(eUnary("&", mkName(g, e), e));
                e.kids.push_back(std::move(init));
                return checkExpr(e);
            }
            e.kind = Expr::Kind::Assign;
            e.text = "=";
            e.ival = 3;  // an initialization
            e.kids.push_back(mkName(g, e));
            e.kids.push_back(std::move(init));
            return checkExpr(e);
        } else if (c0.kind == Expr::Kind::Name && c0.text == "\x01" "ctorlate:") {
            // T x; with T a decltype the parser could not see through (its addLocal): a class
            // with constructors runs its default one ([dcl.init] p7.1); anything else is left
            // as it is (the call becomes 0).
            const Type* lt = localTypeOfAddrArg(e);
            const Type* st = lt && lt->kind == Type::Kind::Struct ? canonOf(lt) : nullptr;
            bool hasCtor = false;
            if (st)
                for (const Param& q : st->params)
                    if (q.name == "<ctor>") hasCtor = true;
            if (!hasCtor) {
                e.kind = Expr::Kind::Int;
                e.ival = 0;
                e.kids.clear();
                e.text.clear();
                return checkExpr(e);
            }
            c0.text = "\x01" "ctor:" + st->tag;
            return checkCall(e);
        } else if (c0.kind == Expr::Kind::Name && c0.text == "\x01" "dtorauto:") {
            // The end of an "auto x = e;" local: its class's destructor, if it has one.
            std::unique_ptr<Type> cls;
            if (e.kids.size() == 2 && e.kids[1]) {
                ++quiet_;
                ET a = decay(checkExpr(*e.kids[1]));
                --quiet_;
                if (!a.bad && a.type && isPtr(*a.type) && a.type->inner) cls = cloneType(*a.type->inner);
            }
            return dtorOrNothing(e, c0, cls.get());
        } else if (c0.kind == Expr::Kind::Name && c0.text.compare(0, 8, "\x01" "dtorif:") == 0) {
            // The destructor of a local of a class used inside its own body: run it if the
            // finished class has one.
            auto it = canonStructs().find(c0.text.substr(8));
            const Param* d = nullptr;
            if (it != canonStructs().end() && it->second)
                for (const Param& p : it->second->params)
                    if (p.name == "<dtor>" && !p.mangled.empty()) d = &p;
            if (!d) {
                e.kind = Expr::Kind::Int;
                e.ival = 0;
                e.kids.clear();
                e.text.clear();
                return checkExpr(e);
            }
            c0.text = d->mangled;
            return checkCall(e);
        } else if (c0.kind == Expr::Kind::Name && c0.text.compare(0, kCtor.size(), kCtor) == 0) {
            std::string tag = c0.text.substr(kCtor.size());
            auto it = canonStructs().find(tag);
            std::vector<const Param*> cands;
            if (it != canonStructs().end() && it->second)
                for (const Param& p : it->second->params)
                    if (p.name == "<ctor>") cands.push_back(&p);
            if (cands.empty() && e.kids.size() == 2 && it != canonStructs().end() && it->second) {
                // T() for a class without constructors: value-initialized, every field zero
                // ([dcl.init] p8). A class or array field is left as it is.
                std::unique_ptr<Expr> seq;
                for (const Param& f : it->second->params) {
                    if (!f.mangled.empty() || !f.type || f.type->kind == Type::Kind::Function ||
                        f.type->kind == Type::Kind::Struct || f.type->kind == Type::Kind::Union ||
                        f.type->kind == Type::Kind::Array || f.name.empty() || f.name[0] == '<' || f.name == "__vptr")
                        continue;
                    auto field = mkE(Expr::Kind::Member, e);
                    field->text = "->";
                    field->kids.push_back(cloneExpr(*e.kids[1]));
                    field->kids.push_back(mkName(f.name, e));
                    auto as = eAssignNode(std::move(field), mkE(Expr::Kind::Int, e), e);
                    seq = seq ? eCommaNode(std::move(seq), std::move(as), e) : std::move(as);
                }
                if (!seq) seq = mkE(Expr::Kind::Int, e);
                e.kind = Expr::Kind::Comma;
                e.text.clear();
                e.ival = 0;
                e.kids.clear();
                e.kids.push_back(std::move(seq));
                e.kids.push_back(mkE(Expr::Kind::Int, e));
                return checkExprBody(e);
            }
            if (cands.empty() && e.kids.size() == 3 && e.kids[1] && e.kids[2] && it != canonStructs().end() && it->second) {
                // T(e) or T x(e) for a class without constructors and e of a class with a
                // conversion function to T (explicit ones too: a direct-initialization,
                // [dcl.init] p17.6.3, [over.match.copy] p1.2, [expr.type.conv] p2): *obj = (T)e.
                ++quiet_;
                ET a = checkExpr(*e.kids[2]);
                --quiet_;
                const Type* at = a.bad || !a.type ? nullptr : a.type.get();
                if (at && at->kind == Type::Kind::Reference && at->inner) at = at->inner.get();
                if (at && (at->kind == Type::Kind::Struct || at->kind == Type::Kind::Union)) {
                    auto cast = mkE(Expr::Kind::Cast, e);
                    auto ct = prim(Type::Kind::Struct);
                    ct->tag = tag;
                    cast->ty = std::move(ct);
                    cast->kids.push_back(std::move(e.kids[2]));
                    auto as = eAssignNode(eUnary("*", std::move(e.kids[1]), e), std::move(cast), e);
                    e.kind = Expr::Kind::Comma;
                    e.text.clear();
                    e.ival = 0;
                    e.kids.clear();
                    e.kids.push_back(std::move(as));
                    e.kids.push_back(mkE(Expr::Kind::Int, e));
                    return checkExprBody(e);
                }
            }
            if (cands.empty()) {
                err(e.line, e.col, "'" + tag + "' has no constructor");
                return bad(e.line, e.col);
            }
            bool ctorTemplate = false;
            for (const Param* c : cands)
                if (c->mangled.compare(0, 7, "\x01" "mtmpl:") == 0) ctorTemplate = true;
            if (e.kids.size() == 3 && e.kids[2] && e.kids[2]->kind != Expr::Kind::Brace) {
                // T x(obj); with obj of another class that has a conversion function to T and no
                // converting constructor of T takes it: the copy constructor's reference binds to
                // the conversion's result, and in a direct-initialization an explicit conversion
                // function counts too ([dcl.init] p17.6.2, [over.match.copy] p1.2, [class.conv.fct]
                // p2): std::string s(w); with explicit operator std::string.
                ++quiet_;
                ET src = decay(checkExpr(*e.kids[2]));
                --quiet_;
                Type want;
                want.kind = Type::Kind::Struct;
                want.tag = tag;
                if (!src.bad && src.type && src.type->kind == Type::Kind::Struct && src.type->tag != tag &&
                    !derivedFrom(*src.type, want) && conversionFnTo(*src.type, want) &&
                    !hasConvertingCtor(want, *src.type)) {
                    e.kids[2]->checked.reset();
                    convertIfNeeded(*e.kids[2], &want, Conv::Explicit);
                }
            }
            if (e.kids.size() == 3 && e.kids[1] && e.kids[2] && e.kids[2]->kind != Expr::Kind::Brace &&
                !ctorTemplate && !hasCopyCtor(it->second.get())) {
                // T(obj) for a class whose only constructors are others (a default one for its
                // default member initializers): the implicit copy (or move) constructor, which copies
                // the bytes when no member needs more ([class.copy.ctor] p10, p14). It took the
                // default constructor, so new (p) T(std::move(x)) left p's members at their defaults.
                ET src = decay(checkExpr(*e.kids[2]));
                if (src.bad) return bad(e.line, e.col);
                if (src.type && src.type->kind == Type::Kind::Struct && src.type->tag == tag) {
                    std::unique_ptr<Expr> target;
                    if (e.kids[1]->kind == Expr::Kind::Unary && e.kids[1]->text == "&" && e.kids[1]->kids.size() == 1)
                        target = std::move(e.kids[1]->kids[0]);
                    else
                        target = eUnary("*", std::move(e.kids[1]), e);
                    auto rhs = std::move(e.kids[2]);
                    e.kind = Expr::Kind::Assign;
                    e.text = "=";
                    e.ival = 3;  // an initialization: operator= must not be used
                    e.kids.clear();
                    e.kids.push_back(std::move(target));
                    e.kids.push_back(std::move(rhs));
                    return checkExpr(e);
                }
            }
            if (e.kids.size() == 3 && e.kids[1] && e.kids[2] && e.kids[2]->kind == Expr::Kind::Brace &&
                e.kids[2]->ival == 5 && it != canonStructs().end() && it->second && isInitListType(it->second.get())) {
                // std::initializer_list<E> x = {a, b}; ([dcl.init.list] p5-p6): the list is made
                // from its hidden array and copied into x. The array lives as long as x: for a
                // static or namespace-scope x it has static storage duration too (a hidden static
                // local), so the list does not point into the first caller's stack frame
                // (JavaScript/JsLibNumber.cpp's static initializer_lists).
                bool persistent = false;
                const Expr* tgt = e.kids[1].get();
                if (tgt->kind == Expr::Kind::Unary && tgt->text == "&" && tgt->kids.size() == 1 && tgt->kids[0] &&
                    tgt->kids[0]->kind == Expr::Kind::Name)
                    persistent = scopeOf(tgt->kids[0]->text) == 0;
                auto list = initList(*e.kids[2], *it->second, persistent);
                if (!list) return bad(e.line, e.col);
                auto target = eUnary("*", std::move(e.kids[1]), e);
                e.kind = Expr::Kind::Assign;
                e.text = "=";
                e.ival = 3;  // an initialization
                e.kids.clear();
                e.kids.push_back(std::move(target));
                e.kids.push_back(std::move(list));
                return checkExpr(e);
            }
            if (e.kids.size() == 3 && e.kids[2] && e.kids[2]->kind == Expr::Kind::Brace && e.kids[2]->ival == 5) {
                // T{a, b, ...} for a class with an initializer-list constructor ([over.match.list]):
                // the elements go into a hidden array and the constructor gets
                // std::initializer_list<E>{array, n} ([dcl.init.list]/5).
                for (const Param* c : cands) {
                    if (!c->type || c->type->params.size() != 1 || !c->type->params[0].type) continue;
                    const Type* pt = c->type->params[0].type.get();
                    if (pt->kind == Type::Kind::Reference && pt->inner) pt = pt->inner.get();
                    if (!isInitListType(pt) || !initListTakes(*pt, *e.kids[2])) continue;
                    auto list = initList(*e.kids[2], *pt);
                    if (!list) return bad(e.line, e.col);
                    e.kids[2] = std::move(list);
                    c0.text = c->mangled;
                    return checkCall(e);
                }
                // no such constructor: the elements are the arguments
                auto br = std::move(e.kids[2]);
                e.kids.pop_back();
                for (auto& k : br->kids) e.kids.push_back(std::move(k));
                return checkCall(e);
            }
            const Param* pick = pickOverload(cands, e, 2);
            if (pick && deletedMembers().count(pick->mangled)) {
                // A deleted constructor picked by overload resolution: ill-formed
                // ([dcl.fct.def.delete] p2). It used to be called, a symbol no file defines.
                err(e.line, e.col, "use of a deleted constructor of '" + tag + "'");
                return bad(e.line, e.col);
            }
            if (e.kids.size() == 3 && e.kids[2] && e.kids[2]->kind != Expr::Kind::Brace && it->second) {
                // T(x) with x an lvalue of class T, for a class that has a move constructor and no
                // copy constructor taking an lvalue (deleted, [class.copy.ctor] p6 and p10: a
                // member std::unique_ptr): an rvalue reference does not bind to an lvalue
                // ([dcl.init.ref] p5.4.4), so the copy is ill-formed. It used to take the move
                // constructor (a copy through const T& that emptied the original) or another
                // constructor of one parameter (unique_ptr's T*).
                bool lvalueCopy = false, moveCtor = false;
                for (const Param* c : cands) {
                    if (!c->type || c->type->params.size() != 1 || !c->type->params[0].type) continue;
                    const Type* pt = c->type->params[0].type.get();
                    if (c->mangled.compare(0, 7, "\x01" "mtmpl:") == 0) {
                        // template <class U> C(U &&): a forwarding reference takes the lvalue
                        if (pt->kind == Type::Kind::Reference && pt->inner && pt->inner->kind == Type::Kind::Struct &&
                            !pt->inner->tag.empty() && pt->inner->tag[0] == '\x02' &&
                            pt->inner->tag.find('<') == std::string::npos)
                            lvalueCopy = true;
                        continue;
                    }
                    if (pt->kind != Type::Kind::Reference || !pt->inner || pt->inner->kind != Type::Kind::Struct ||
                        pt->inner->tag != tag)
                        continue;
                    if (pt->rref) moveCtor = true;
                    else if (!deletedMembers().count(c->mangled)) lvalueCopy = true;
                }
                // return p; of a parameter p taken by value: p is an rvalue for the constructor that
                // makes the result ([class.copy.elision] p3); the parser names the result __rv<n>.
                bool returnedParam = false;
                if (curFn_ && curFn_->type && e.kids[1] && e.kids[1]->kind == Expr::Kind::Unary &&
                    e.kids[1]->text == "&" && !e.kids[1]->kids.empty() && e.kids[1]->kids[0] &&
                    e.kids[1]->kids[0]->kind == Expr::Kind::Name && e.kids[1]->kids[0]->text.compare(0, 4, "__rv") == 0 &&
                    e.kids[2]->kind == Expr::Kind::Name)
                    for (const Param& prm : curFn_->type->params)
                        if (prm.name == e.kids[2]->text && prm.type && prm.type->kind == Type::Kind::Struct)
                            returnedParam = true;
                if (moveCtor && !lvalueCopy && !returnedParam) {
                    ET a = checkExpr(*e.kids[2]);
                    if (!a.bad && a.lvalue && !a.xvalue && a.type && a.type->kind == Type::Kind::Struct &&
                        a.type->tag == tag) {
                        // In a function the program wrote (not inline, not a template instance's
                        // member) the copy is refused. In code made for a class or a template
                        // instance, which g++ refuses only where it is used ([temp.inst] p4,
                        // [class.copy.ctor] p12: an implicit member is defined when odr-used) and
                        // okay-cc makes whether used or not, the copy stops the program with a
                        // message when it runs (lib/eh.c), never moving from the source.
                        if (!curFn_ || (!curFn_->isInline && !curFn_->fromInstance)) {
                            err(e.kids[2]->line, e.kids[2]->col,
                                "copy of '" + tag + "', whose copy constructor is deleted (use std::move)");
                            return bad(e.line, e.col);
                        }
                        if (!scopes_.front().count("__okay_deleted_copy")) {
                            // void __okay_deleted_copy(char *class_name) (lib/eh.c), declared the
                            // first time it is needed
                            std::vector<Param> one(1);
                            one[0].type = ptrTo(prim(Type::Kind::Char));
                            auto fn = prim(Type::Kind::Function);
                            fn->inner = prim(Type::Kind::Void);
                            fn->params = std::move(one);
                            auto d = std::make_unique<Decl>();
                            d->name = "__okay_deleted_copy";
                            d->function = true;
                            d->type = cloneType(*fn);
                            add(d->name, std::move(fn), true, e.line, e.col);
                            if (tu_) tu_->decls.push_back(std::move(d));
                        }
                        auto trap = mkE(Expr::Kind::Call, *e.kids[2]);
                        trap->kids.push_back(mkName("__okay_deleted_copy", *e.kids[2]));
                        auto name = mkE(Expr::Kind::String, *e.kids[2]);
                        name->text = tag;
                        trap->kids.push_back(std::move(name));
                        auto src = std::move(e.kids[2]);
                        auto seq = eCommaNode(std::move(trap), std::move(src), *e.kids[1]);
                        e.kids[2] = std::move(seq);
                        e.kids[2]->checked.reset();
                    }
                }
            }
            c0.text = pick->mangled;
            if (c0.text.compare(0, 7, "\x01" "mtmpl:") == 0) {
                // A constructor template ([temp.mem]): deduce from the arguments, ask for the instance.
                c0.text = memberInstance(c0.text.substr(7), e, 2);
                if (c0.text.empty()) return bad(e.line, e.col);
            }
        } else if (c0.kind == Expr::Kind::Name && c0.text == "\x01" "throw") {
            if (e.kids.size() == 1) {
                c0.text = "__okay_eh_rethrow";  // throw;
                return checkCall(e);
            }
            // throw e: the object is copied into memory the runtime owns, then thrown with the names
            // of its type (a class: the class, then its bases) and its destructor.
            ET src = decay(checkExpr(*e.kids[1]));
            if (src.bad || !src.type) return bad(e.line, e.col);
            std::unique_ptr<Type> T = cloneType(*src.type);
            std::string types;
            std::string dtorName;
            if (T->kind == Type::Kind::Struct && !T->tag.empty()) {
                std::string walk = T->tag;
                while (!walk.empty()) {
                    auto cit = canonStructs().find(walk);
                    if (cit == canonStructs().end() || !cit->second) break;
                    Type tmp;
                    tmp.kind = Type::Kind::Struct;
                    tmp.tag = walk;
                    types += mangleType(tmp) + "\n";
                    walk = cit->second->base;
                }
                auto cit = canonStructs().find(T->tag);
                const Param* d1 = cit != canonStructs().end() ? findSpecial(cit->second.get(), "<dtor>") : nullptr;
                if (d1) dtorName = d1->mangled;
            } else {
                types = mangleTypeNoCv(*T);
            }
            std::string th = newTemp(*ptrTo(cloneType(*T)), e, false);
            auto sizeOf = mkE(Expr::Kind::Unary, e);
            sizeOf->text = "sizeof";
            sizeOf->ty = cloneType(*T);
            std::vector<std::unique_ptr<Expr>> aa;
            aa.push_back(std::move(sizeOf));
            auto allocCall = mkE(Expr::Kind::Call, e);
            allocCall->kids.push_back(mkName("__okay_alloc", e));
            for (auto& k : aa) allocCall->kids.push_back(std::move(k));
            auto cast = mkE(Expr::Kind::Cast, e);
            cast->ty = ptrTo(cloneType(*T));
            cast->kids.push_back(std::move(allocCall));
            auto allocAssign = eAssignNode(mkName(th, e), std::move(cast), e);
            std::unique_ptr<Expr> copy;
            if (T->kind == Type::Kind::Struct) {
                auto idx0 = mkE(Expr::Kind::Index, e);
                idx0->kids.push_back(mkName(th, e));
                idx0->kids.push_back(mkE(Expr::Kind::Int, e));
                auto self = eUnary("&", std::move(idx0), e);
                auto cc = mkE(Expr::Kind::Call, e);
                cc->kids.push_back(mkName("\x01" "cinit:" + T->tag, e));
                cc->kids.push_back(std::move(self));
                cc->kids.push_back(std::move(e.kids[1]));
                copy = std::move(cc);
            } else {
                auto idx0 = mkE(Expr::Kind::Index, e);
                idx0->kids.push_back(mkName(th, e));
                idx0->kids.push_back(mkE(Expr::Kind::Int, e));
                copy = eAssignNode(std::move(idx0), std::move(e.kids[1]), e);
            }
            auto throwCall = mkE(Expr::Kind::Call, e);
            throwCall->kids.push_back(mkName("__okay_throw", e));
            auto objLong = mkE(Expr::Kind::Cast, e);
            objLong->ty = prim(Type::Kind::Long);
            objLong->kids.push_back(mkName(th, e));
            throwCall->kids.push_back(std::move(objLong));
            auto typesStr = mkE(Expr::Kind::String, e);
            typesStr->text = types;
            throwCall->kids.push_back(std::move(typesStr));
            if (dtorName.empty()) {
                auto zero = mkE(Expr::Kind::Int, e);
                throwCall->kids.push_back(std::move(zero));
            } else {
                auto dl = mkE(Expr::Kind::Cast, e);
                dl->ty = prim(Type::Kind::Long);
                dl->kids.push_back(mkName(dtorName, e));
                throwCall->kids.push_back(std::move(dl));
            }
            e.kind = Expr::Kind::Comma;
            e.text.clear();
            e.ival = 0;
            e.kids.clear();
            e.kids.push_back(std::move(allocAssign));
            e.kids.push_back(std::move(copy));
            e.kids.push_back(std::move(throwCall));
            return checkExprBody(e);
        } else if (c0.kind == Expr::Kind::Name && c0.text.compare(0, 7, "\x01" "cinit:") == 0 && e.kids.size() == 3) {
            // T x = y: the copy constructor when y is an lvalue of class T, else a plain copy of
            // the bytes (y is a temporary: the object is built in place).
            std::string tag = c0.text.substr(7);
            ET src = checkExpr(*e.kids[2]);
            if (src.bad) return bad(e.line, e.col);
            if (e.kids[2]->kind == Expr::Kind::Comma && e.kids[2]->ival == 9) {
                consumed(*e.kids[2]);  // built in place
            }
            bool sameClass = src.type && src.type->kind == Type::Kind::Struct && src.type->tag == tag;
            const Type* agg = nullptr;
            if (!sameClass && src.type) {
                auto cs = canonStructs().find(tag);
                if (cs != canonStructs().end() && cs->second) agg = cs->second.get();
                if (agg && (src.type->kind == Type::Kind::Struct && derivedFrom(*src.type, *agg))) agg = nullptr;
                if (agg && src.type->kind == Type::Kind::Struct)
                    if (const Type* sc = canonOf(src.type.get()))
                        for (const Param& p : sc->params)
                            if (p.name.compare(0, 9, "operator ") == 0) agg = nullptr;  // a conversion function
            }
            if (agg && onlyImplicitCtors(*agg) && agg->base.empty() && !agg->hasVptr) {
                // m{x} for a member of an aggregate class, x not an object of the class: x
                // initializes the first member ([dcl.init.list] p3.4, [dcl.init.aggr] p4).
                auto br = mkE(Expr::Kind::Brace, *e.kids[2]);
                br->kids.push_back(std::move(e.kids[2]));
                braceToTemp(*br, *agg);
                e.kids[2] = std::move(br);
                src = checkExpr(*e.kids[2]);
                if (src.bad) return bad(e.line, e.col);
                if (e.kids[2]->kind == Expr::Kind::Comma && e.kids[2]->ival == 9) consumed(*e.kids[2]);
                sameClass = src.type && src.type->kind == Type::Kind::Struct && src.type->tag == tag;
            }
            // Another type (an int for a constructor taking an int) is an ordinary constructor call;
            // an object of the class is copied (copy constructor, else bytes).
            // (an xvalue, std::move(x), is another object: its move constructor makes the new one; a
            // byte copy left both owning one buffer, freed twice, [class.copy.ctor] p3)
            bool useCtor = !sameClass ||
                           ((src.lvalue || src.xvalue || subobjectOfTemp(*e.kids[2])) && hasUserCopy(*src.type));
            if (useCtor) {
                e.kids[0]->text = "\x01" "ctor:" + tag;
                return checkCall(e);
            }
            auto self = std::move(e.kids[1]);
            auto rhs = std::move(e.kids[2]);
            // self is "&name": assign to the name itself.
            std::unique_ptr<Expr> target = std::move(self->kids[0]);
            e.kind = Expr::Kind::Assign;
            e.text = "=";
            e.ival = 3;  // an initialization: operator= must not be used
            e.kids.clear();
            e.kids.push_back(std::move(target));
            e.kids.push_back(std::move(rhs));
            return checkExpr(e);
        } else if (c0.kind == Expr::Kind::Name && c0.text == "\x01" "delete[]" && e.kids.size() == 2 && e.kids[1]) {
            // delete[] p: a class with a destructor goes through __vdel_ (count in front of the
            // block); anything else is just freed.
            ET a = decay(checkExpr(*e.kids[1]));
            if (a.bad || !a.type) return bad(e.line, e.col);
            const Type* cls = isPtr(*a.type) && a.type->inner ? canonOf(a.type->inner.get()) : nullptr;
            const Param* d1 = cls && cls->kind == Type::Kind::Struct ? findSpecial(cls, "<dtor>") : nullptr;
            if (d1) {
                c0.text = "__vdel_" + mangleNested(cls->tag);
            } else {
                // no destructor to run: operator delete[] on the block
                c0.text = "_ZdaPv";
                auto cast = mkE(Expr::Kind::Cast, e);
                cast->ty = ptrTo(prim(Type::Kind::Char));
                cast->kids.push_back(std::move(e.kids[1]));
                e.kids[1] = std::move(cast);
            }
            return checkCall(e);
        } else if (c0.kind == Expr::Kind::Name && c0.text == "\x01" "delete" && e.kids.size() == 2 && e.kids[1]) {
            ET a = decay(checkExpr(*e.kids[1]));
            if (a.bad || !a.type) return bad(e.line, e.col);
            const Type* cls = isPtr(*a.type) && a.type->inner ? canonOf(a.type->inner.get()) : nullptr;
            const Param* d1 = cls && cls->kind == Type::Kind::Struct ? findSpecial(cls, "<dtor>") : nullptr;
            auto freeCall = [&](const Expr& at, std::unique_ptr<Expr> arg) {
                auto cast = mkE(Expr::Kind::Cast, at);
                cast->ty = ptrTo(prim(Type::Kind::Char));
                cast->kids.push_back(std::move(arg));
                auto call = mkE(Expr::Kind::Call, at);
                call->kids.push_back(mkName("_ZdlPv", at));
                call->kids.push_back(std::move(cast));
                return call;
            };
            if (!d1) {
                c0.text = "_ZdlPv";
                auto cast = mkE(Expr::Kind::Cast, e);
                cast->ty = ptrTo(prim(Type::Kind::Char));
                cast->kids.push_back(std::move(e.kids[1]));
                e.kids[1] = std::move(cast);
            } else {
                if (hasSideEffects(*e.kids[1])) {
                    err(e.line, e.col, "delete of an expression with side effects is not supported");
                    return bad(e.line, e.col);
                }
                auto self = [&]() { return cloneExpr(*e.kids[1]); };
                auto work = mkE(Expr::Kind::Comma, e);
                if (d1->vslot >= 0) {
                    const Param* d0 = findSpecial(cls, "<dtor0>");
                    auto call = mkE(Expr::Kind::Call, e);
                    call->kids.push_back(vcallee(e, self(), d0->vslot, a.type->inner->tag, *d0->type));
                    call->kids.push_back(self());
                    work->kids.push_back(std::move(call));
                } else {
                    auto call = mkE(Expr::Kind::Call, e);
                    call->kids.push_back(mkName(d1->mangled, e));
                    call->kids.push_back(self());
                    work->kids.push_back(std::move(call));
                    work->kids.push_back(freeCall(e, self()));
                }
                auto zero = mkE(Expr::Kind::Int, e);
                work->kids.push_back(std::move(zero));
                auto cond = mkE(Expr::Kind::Cond, e);
                cond->kids.push_back(self());
                cond->kids.push_back(std::move(work));
                cond->kids.push_back(mkE(Expr::Kind::Int, e));
                e.kind = Expr::Kind::Cond;
                e.text.clear();
                e.kids = std::move(cond->kids);
                return checkExprBody(e);
            }
        } else if (c0.kind == Expr::Kind::Name && method_ && c0.text.find("::") == std::string::npos) {
            const Type* st = canonOf(method_);
            bool isMethod = false;
            if (st)
                for (const Param& f : st->params)
                    if (f.name == c0.text && !f.mangled.empty() && !isSpecialName(f.name)) isMethod = true;
            if (!isMethod && st && scopeOf(c0.text) <= 0 && !viaOtherBase(st, c0.text, true).empty()) isMethod = true;
            if (isMethod) {
                std::string fname = c0.text;
                c0.kind = Expr::Kind::Member;
                c0.text = "->";
                c0.kids.clear();
                c0.kids.push_back(mkName("this", c0));
                c0.kids.push_back(mkName(fname, c0));
            }
        } else if (c0.kind == Expr::Kind::Name && method_ && c0.text.find("::") != std::string::npos) {
            std::size_t cc = c0.text.rfind("::");
            std::string prefix = c0.text.substr(0, cc);
            std::string fname = c0.text.substr(cc + 2);
            auto it = canonStructs().find(prefix);
            // Base::f() from a class in a namespace: Base is looked up from the class outward
            // (okay::CraftingStation finds okay::InventoryInteractable).
            for (std::string sc = inNs_; it == canonStructs().end() && !sc.empty(); sc = outerScope(sc))
                it = canonStructs().find(sc + "::" + prefix);
            // C::f() means this->C::f() only for the member function's own class or a base of it
            // ([class.mfct.non.static] p2, [expr.prim.id.qual]); for any other class C, and when only
            // a static member of C fits the arguments, it is C's static member function.
            const Type* self = canonOf(method_);
            const bool ownOrBase = it != canonStructs().end() && it->second && self &&
                                   (self->tag == it->second->tag || derivedFrom(*self, *it->second));
            if (ownOrBase) {
                std::vector<const Param*> cands;
                for (const Param& f : it->second->params)
                    if (f.name == fname && !f.mangled.empty() && !isSpecialName(f.name)) cands.push_back(&f);
                const std::size_t nargs = e.kids.size() - 1;
                const bool staticToo = scopes_.front().count(it->second->tag + "::" + fname) > 0;
                if (staticToo) {
                    bool fits = false;
                    for (const Param* c : cands)
                        if (c->type && (c->type->params.size() == nargs || fitsWithDefaults(*c->type, nargs) ||
                                        (c->type->variadic && nargs >= c->type->params.size())))
                            fits = true;
                    if (!fits) cands.clear();
                }
                if (!cands.empty()) {
                    const Param* pick = pickOverload(cands, e, 1);
                    if (pick->type) addDefaults(e, *pick->type, 0, it->second->tag);
                    c0.text = pick->mangled;
                    e.kids.insert(e.kids.begin() + 1, mkName("this", e));
                }
            }
        }
        if (e.kids[0]->kind == Expr::Kind::Member && e.kids[0]->kids.size() >= 2 && e.kids[0]->kids[0] &&
            e.kids[0]->kids[1]) {
            Expr& mem = *e.kids[0];
            ET obj = mem.text == "->" ? decay(checkExpr(*mem.kids[0])) : checkExpr(*mem.kids[0]);
            const Type* st = obj.type.get();
            if (mem.text == "->" && st && isPtr(*st) && st->inner) st = st->inner.get();
            st = canonOf(st);
            if (st) {
                std::vector<const Param*> cands;
                for (const Param& f : st->params)
                    if (f.name == mem.kids[1]->text && !f.mangled.empty() && !isSpecialName(f.name))
                        cands.push_back(&f);
                hideBaseMembers(cands, st->tag);
                {
                    // A const and a non-const member function of one parameter list (const Viewer
                    // *Who() const; Viewer *Who();): the object expression's constness chooses
                    // ([over.match.funcs] p4-p5: the implicit object parameter is const T& for the
                    // const one; a non-const object binds better to T&). It took the first declared:
                    // const_cast<StreamEvent *>(this)->Who() in the const one called itself forever.
                    const Type* ot = obj.type.get();
                    if (mem.text == "->" && ot && isPtr(*ot) && ot->inner) ot = ot->inner.get();
                    else if (ot && ot->kind == Type::Kind::Reference && ot->inner) ot = ot->inner.get();
                    // (this in a const member function points to a const object, [class.this] p1;
                    // okay-cc's 'this' parameter is not marked const, so the function's name says it)
                    const bool constThis = mem.text == "->" && mem.kids[0]->kind == Expr::Kind::Name &&
                                           mem.kids[0]->text == "this" && curFn_ &&
                                           curFn_->name.compare(0, 4, "_ZNK") == 0;
                    const bool objConst = (ot && ot->cnst) || constThis;
                    auto sameParams = [&](const Param* x, const Param* y) {
                        if (!x->type || !y->type || x->type->params.size() != y->type->params.size()) return false;
                        for (std::size_t k = 0; k < x->type->params.size(); ++k) {
                            const Type* a = x->type->params[k].type.get();
                            const Type* b = y->type->params[k].type.get();
                            if (!a || !b || !sameType(*a, *b)) return false;
                        }
                        return true;
                    };
                    std::vector<const Param*> kept;
                    for (const Param* c : cands) {
                        bool drop = false;
                        for (const Param* o : cands)
                            if (o != c && o->cmethod != c->cmethod && sameParams(c, o) &&
                                c->cmethod != objConst)
                                drop = true;
                        if (!drop) kept.push_back(c);
                    }
                    if (!kept.empty()) cands = std::move(kept);
                }
                if (cands.empty()) {
                    // A member function of a base after the primary one: called on that subobject
                    // (the subobject is the object expression, so 'this' is adjusted).
                    std::string via = viaOtherBase(st, mem.kids[1]->text, true);
                    if (!via.empty()) {
                        mem.kids[0] = toSubobject(std::move(mem.kids[0]), mem.text == "->", via, mem);
                        mem.text = ".";
                        return checkCall(e);
                    }
                }
                if (!cands.empty()) {
                    const Param* fp = pickOverload(cands, e, 1);
                    const Param& f = *fp;
                    std::string target = f.mangled;
                    const bool memberTmpl = target.compare(0, 7, "\x01" "mtmpl:") == 0;
                    if (f.type && !memberTmpl) addDefaults(e, *f.type, 0, st->tag);
                    if (memberTmpl) {
                        target = memberInstance(target.substr(7), e, 1,
                                                mem.kids[1]->kids.empty() ? nullptr : &mem.kids[1]->kids);
                        if (target.empty()) return bad(e.line, e.col);
                        // The default arguments of a member function template are the instance's,
                        // written with its template arguments ([temp.inst] p12): = {} for a
                        // std::function<void(H<T>)> parameter is a std::function<void(H<int>)>,
                        // not a std::function of the template parameter.
                        // (the instance's parameters start with 'this')
                        auto inst = scopes_.front().find(target);
                        const Type* itype = inst != scopes_.front().end() ? inst->second.type.get() : nullptr;
                        if (f.type && itype && itype->kind == Type::Kind::Function &&
                            itype->params.size() == f.type->params.size() + 1) {
                            Type view;
                            view.kind = Type::Kind::Function;
                            for (std::size_t i = 1; i < itype->params.size(); ++i) {
                                Param q;
                                q.name = itype->params[i].name;
                                if (itype->params[i].defArg) q.defArg = cloneExpr(*itype->params[i].defArg);
                                else if (f.type->params[i - 1].defArg) q.defArg = cloneExpr(*f.type->params[i - 1].defArg);
                                view.params.push_back(std::move(q));
                            }
                            addDefaults(e, view, 0, st->tag);
                        } else if (f.type) {
                            addDefaults(e, *f.type, 0, st->tag);
                        }
                        // An instance with a deduced return type asked for in this round: its type is
                        // known once the file is read again with it (as for function templates).
                        if (f.type && isAutoRet(f.type->inner.get()) && !scopes_.front().count(target) &&
                            !overloads_.count(target))
                            return bad(e.line, e.col);
                    }
                    std::unique_ptr<Expr> selfArg;
                    if (mem.text == "->") {
                        selfArg = std::move(mem.kids[0]);
                    } else if (!obj.lvalue && mem.kids[0]->kind == Expr::Kind::Comma && mem.kids[0]->ival == 9 &&
                               !mem.kids[0]->text.empty()) {
                        // T(args).f(): the temporary already has a name and lives to the end of the
                        // full expression ([class.temporary]/4); call on it, do not copy its bytes.
                        std::string tname = mem.kids[0]->text;
                        selfArg = eCommaNode(std::move(mem.kids[0]), eUnary("&", mkName(tname, e), e), e);
                    } else if (!obj.lvalue && subobjectOfTemp(*mem.kids[0])) {
                        // f().m.g(): m is a member of the hidden object of f(), which lives to the
                        // end of the full expression and is destroyed with it; call on m itself (a
                        // copy of its bytes was destroyed as well, a second time).
                        Expr& c = *mem.kids[0];
                        c.kids.back() = eUnary("&", std::move(c.kids.back()), e);
                        selfArg = std::move(mem.kids[0]);
                    } else if (!obj.lvalue && obj.type && obj.type->kind == Type::Kind::Struct && !obj.bad) {
                        // A member call on an object that is a result (f().g()): the object goes into
                        // a hidden local and the call is made on that.
                        std::string tmp = newTemp(*obj.type, e, true);
                        auto assign = withFlag(eAssignNode(mkName(tmp, e), std::move(mem.kids[0]), e), e);
                        selfArg = eCommaNode(std::move(assign), eUnary("&", mkName(tmp, e), e), e);
                    } else {
                        selfArg = std::make_unique<Expr>();
                        selfArg->kind = Expr::Kind::Unary;
                        selfArg->text = "&";
                        selfArg->line = mem.line;
                        selfArg->col = mem.col;
                        selfArg->kids.push_back(std::move(mem.kids[0]));
                    }
                    std::unique_ptr<Expr> callee;
                    if (f.vslot >= 0) {
                        if (hasSideEffects(*selfArg)) {
                            // p->f() where p is a call (a smart pointer's operator->): the object's
                            // address is computed once into a hidden pointer. The callee is lowered
                            // before the arguments, so the vtable load sets it and 'this' reads it.
                            auto cls = prim(Type::Kind::Struct);
                            cls->tag = st->tag;
                            std::string tp = newTemp(*ptrTo(std::move(cls)), e, false);
                            auto set = eCommaNode(eAssignNode(mkName(tp, e), std::move(selfArg), e), mkName(tp, e), e);
                            callee = vcallee(e, std::move(set), f.vslot, st->tag, *f.type);
                            selfArg = mkName(tp, e);
                        } else {
                            callee = vcallee(e, cloneExpr(*selfArg), f.vslot, st->tag, *f.type);
                        }
                    } else {
                        callee = std::make_unique<Expr>();
                        callee->kind = Expr::Kind::Name;
                        callee->text = target;
                        callee->line = e.line;
                        callee->col = e.col;
                    }
                    std::vector<std::unique_ptr<Expr>> kids;
                    kids.push_back(std::move(callee));
                    kids.push_back(std::move(selfArg));
                    for (std::size_t i = 1; i < e.kids.size(); ++i) kids.push_back(std::move(e.kids[i]));
                    e.kids = std::move(kids);
                }
            }
        }
        resolveOverload(e);
        ET callee = decay(checkExpr(*e.kids[0]));
        if (callee.bad || !callee.type) return bad(e.line, e.col);
        if (!isPtr(*callee.type) || !callee.type->inner || callee.type->inner->kind != Type::Kind::Function) {
            err(e.line, e.col, "called expression is not a function");
            return bad(e.line, e.col);
        }
        const Type& fn = *callee.type->inner;
        if (!fn.variadic && e.kids.size() - 1 < fn.params.size()) addDefaults(e, fn, 0);
        for (std::size_t i = 0; i < fn.params.size() && i + 1 < e.kids.size(); ++i) {
            Expr* a = e.kids[i + 1].get();
            const Type* pt = fn.params[i].type.get();
            if (pt && pt->kind == Type::Kind::Reference && pt->inner) pt = pt->inner.get();
            if (a && a->kind == Expr::Kind::Brace && pt && pt->kind == Type::Kind::Struct) {
                if (isInitListType(pt)) {
                    // f({a, b}) for an initializer_list parameter ([dcl.init.list] p5): the list's array.
                    if (auto list = initList(*a, *pt)) e.kids[i + 1] = std::move(list);
                } else {
                    braceToTemp(*a, *pt);
                }
            } else if (a && a->kind == Expr::Kind::Brace && a->ival == 0 && pt && a->kids.size() <= 1 &&
                       (isIntish(*pt) || isFp(*pt) || pt->kind == Type::Kind::Pointer)) {
                // f({}) and f({x}) for a scalar parameter ([dcl.init.list] p3.10-p3.11): the value
                // x, or a value-initialized one (zero).
                auto cast = mkE(Expr::Kind::Cast, *a);
                cast->ty = cloneType(*pt);
                cast->ty->cnst = false;
                if (a->kids.empty() || !a->kids[0]) {
                    auto zero = mkE(Expr::Kind::Int, *a);
                    zero->ival = 0;
                    cast->kids.push_back(std::move(zero));
                } else {
                    cast->kids.push_back(std::move(a->kids[0]));
                }
                e.kids[i + 1] = std::move(cast);
            }
        }
        std::size_t nargs = e.kids.size() - 1;
        if (fn.variadic) {
            if (nargs < fn.params.size()) {
                err(e.line, e.col, "too few arguments");
                return bad(e.line, e.col);
            }
        } else if (nargs != fn.params.size()) {
            err(e.line, e.col, "wrong number of arguments" +
                                   (std::getenv("OKDBG") ? " (" + std::to_string(nargs) + " for " +
                                                               std::to_string(fn.params.size()) + ": " + exprStr(*e.kids[0]) + ")"
                                                         : std::string()));
            return bad(e.line, e.col);
        }
        for (std::size_t i = 0; i < fn.params.size(); ++i) {
            if (fn.params[i].type && fn.params[i].type->kind == Type::Kind::Reference && fn.params[i].type->inner) {
                // A reference parameter receives the address of an lvalue of the referred type.
                if (e.kids[i + 1] && e.kids[i + 1]->ival == 1 &&
                    (e.kids[i + 1]->kind == Expr::Kind::Unary || e.kids[i + 1]->kind == Expr::Kind::Comma)) {
                    // Already wrapped by an earlier check of this call.
                    if (checkExpr(*e.kids[i + 1]).bad) return bad(e.line, e.col);
                    continue;
                }
                // f(c ? y : x) with a float &: a conditional of two lvalues of one type is an lvalue
                // ([expr.cond] p4-p5), and the reference binds to the operand chosen, not to a copy
                // of it (Browser/Css.cpp's num(args[0], name == "scaley" ? y : x) set a copy).
                if (fn.params[i].type->inner->kind != Type::Kind::Struct &&
                    fn.params[i].type->inner->kind != Type::Kind::Union)
                    lvalueCond(e.kids[i + 1]);
                ET src = checkExpr(*e.kids[i + 1]);
                if (src.bad) return bad(e.line, e.col);
                const Type& want = *fn.params[i].type->inner;
                if (src.type && !sameType(want, *src.type) && !derivedFrom(*src.type, want) &&
                    convertingTemp(*e.kids[i + 1], *src.type, want)) {
                    // f(const std::string &) called with "text": a temporary made by the converting
                    // constructor, bound to the reference ([over.ics.user], [class.conv.ctor]).
                    src = checkExpr(*e.kids[i + 1]);
                    if (src.bad) return bad(e.line, e.col);
                }
                if (src.type && src.type->kind == Type::Kind::Struct && want.kind == Type::Kind::Struct &&
                    (want.cnst || fn.params[i].type->rref) && !sameType(want, *src.type) && !derivedFrom(*src.type, want) &&
                    conversionFnTo(*src.type, want)) {
                    // set<string>::insert(m[1]) with m[1] a sub_match: the class's conversion function
                    // makes a temporary std::string, which the const reference binds to ([dcl.init.ref]
                    // p5.2.1.2, [over.match.ref]).
                    e.kids[i + 1]->checked.reset();
                    convertIfNeeded(*e.kids[i + 1], &want, Conv::Implicit);
                    src = checkExpr(*e.kids[i + 1]);
                    if (src.bad) return bad(e.line, e.col);
                }
                if (src.type && src.type->kind == Type::Kind::Function && want.kind == Type::Kind::Pointer) {
                    // Try(Read3mf, bytes) with template <class F> void Try(F &&read, ..): F is deduced
                    // here as a pointer to the function (okay-cc has no references to functions), so
                    // the function's name becomes its address ([conv.func]) and the reference binds
                    // to that pointer.
                    e.kids[i + 1] = eUnary("&", std::move(e.kids[i + 1]), e);
                    src = checkExpr(*e.kids[i + 1]);
                    if (src.bad) return bad(e.line, e.col);
                }
                if (src.type && want.kind != Type::Kind::Struct && want.kind != Type::Kind::Union &&
                    want.kind != Type::Kind::Array && src.type->kind != Type::Kind::Struct &&
                    (want.cnst || fn.params[i].type->rref) && !sameType(want, *src.type) && canAssign(want, src)) {
                    // A const T& (or T&&) of a number or pointer given a value of another type
                    // (std::min<std::uint64_t>(u32, u64)): the value is converted into a temporary
                    // of type T and the reference binds to it ([dcl.init.ref] p5.4).
                    auto wt = cloneType(want);
                    wt->cnst = false;
                    std::string tmp = newTemp(*wt, e, false);
                    auto first = eAssignNode(mkName(tmp, e), std::move(e.kids[i + 1]), e);
                    auto both = eCommaNode(std::move(first), eUnary("&", mkName(tmp, e), e), e);
                    both->ival = 1;
                    e.kids[i + 1] = std::move(both);
                    if (checkExpr(*e.kids[i + 1]).bad) return bad(e.line, e.col);
                    continue;
                }
                if (!src.lvalue && e.kids[i + 1]->kind == Expr::Kind::Comma && e.kids[i + 1]->ival == 0 &&
                    e.kids[i + 1]->kids.size() >= 2 && e.kids[i + 1]->kids.back() &&
                    e.kids[i + 1]->kids.back()->kind == Expr::Kind::Member && src.type && sameType(want, *src.type)) {
                    // f().member: the member of a hidden object that lives to the end of the full
                    // expression is an lvalue ([expr.ref] p6.2); bind to it, do not copy its bytes
                    // (a std::string copied bytewise and destroyed twice: "T x = f().s;" read freed
                    // memory).
                    Expr& cm = *e.kids[i + 1];
                    auto last = std::move(cm.kids.back());
                    cm.kids.back() = eUnary("&", std::move(last), cm);
                    cm.ival = 1;
                    cm.checked.reset();
                    if (checkExpr(cm).bad) return bad(e.line, e.col);
                    continue;
                }
                if (!src.lvalue && e.kids[i + 1]->kind == Expr::Kind::Cond && quiet_ > quietBase_ && src.type &&
                    src.type->kind == Type::Kind::Struct)
                    continue;  // c ? x : f() of a class, in a probe: the real check makes it a named temporary
                if (!src.lvalue) {
                    // A reference to const may bind to a temporary: copy the value into a hidden
                    // local and pass its address.
                    if (!src.type || !sameType(want, *src.type)) {
                        err(e.line, e.col, "a reference argument must be an lvalue");
                        return bad(e.line, e.col);
                    }
                    std::unique_ptr<Expr> first;
                    std::unique_ptr<Expr> addr;
                    if (e.kids[i + 1]->kind == Expr::Kind::Comma && e.kids[i + 1]->ival == 9) {
                        // A T(args) temporary already has a name and a destructor call: bind to it.
                        std::string existing = e.kids[i + 1]->text;
                        first = std::move(e.kids[i + 1]);
                        addr = eUnary("&", mkName(existing, e), e);
                    } else {
                        std::string tmp = newTemp(*src.type, e, true);
                        first = withFlag(eAssignNode(mkName(tmp, e), std::move(e.kids[i + 1]), e), e);
                        addr = eUnary("&", mkName(tmp, e), e);
                    }
                    auto both = eCommaNode(std::move(first), std::move(addr), e);
                    both->ival = 1;
                    e.kids[i + 1] = std::move(both);
                    if (checkExpr(*e.kids[i + 1]).bad) return bad(e.line, e.col);
                    continue;
                }
                if (src.type && !sameType(want, *src.type) && !derivedFrom(*src.type, want)) {
                    err(e.line, e.col, "cannot bind this reference argument");
                    return bad(e.line, e.col);
                }
                if (toBaseSubobject(e.kids[i + 1], src.type.get(), &want) && checkExpr(*e.kids[i + 1]).bad)
                    return bad(e.line, e.col);
                auto wrapped = std::make_unique<Expr>();
                wrapped->kind = Expr::Kind::Unary;
                wrapped->text = "&";
                wrapped->ival = 1;
                wrapped->line = e.kids[i + 1]->line;
                wrapped->col = e.kids[i + 1]->col;
                wrapped->file = e.kids[i + 1]->file;
                wrapped->kids.push_back(std::move(e.kids[i + 1]));
                e.kids[i + 1] = std::move(wrapped);
                ET ptr = checkExpr(*e.kids[i + 1]);
                if (ptr.bad) return bad(e.line, e.col);
                continue;
            }
            if (fn.params[i].type && fn.params[i].type->kind == Type::Kind::Struct && e.kids[i + 1] &&
                !(e.kids[i + 1]->kind == Expr::Kind::Comma && (e.kids[i + 1]->ival == 7 || e.kids[i + 1]->ival == 9) &&
                  e.kids[i + 1]->ty && sameType(*fn.params[i].type, *e.kids[i + 1]->ty))) {
                // A class parameter given a value of another type (f(std::string) called with "abc",
                // T(std::function<..>) with a lambda that owns a copy, itself a class temporary): a
                // temporary made by the converting constructor initializes it ([over.ics.user],
                // [class.conv.ctor], [dcl.init] p17.6).
                ET pre = checkExpr(*e.kids[i + 1]);
                if (pre.bad) return bad(e.line, e.col);
                if (pre.type && !sameType(*fn.params[i].type, *pre.type) && !derivedFrom(*pre.type, *fn.params[i].type))
                    convertingTemp(*e.kids[i + 1], *pre.type, *fn.params[i].type);
            }
            if (fn.params[i].type && fn.params[i].type->kind != Type::Kind::Struct)
                convertTo(*e.kids[i + 1], fn.params[i].type.get());
            ET arg = decay(checkExpr(*e.kids[i + 1]));
            if (arg.bad) return bad(e.line, e.col);
            if (fn.params[i].type && fn.params[i].type->kind == Type::Kind::Struct && arg.type &&
                arg.type->kind == Type::Kind::Struct && !sameType(*fn.params[i].type, *arg.type) &&
                derivedFrom(*arg.type, *fn.params[i].type) &&
                (arg.lvalue || (e.kids[i + 1]->kind == Expr::Kind::Comma && e.kids[i + 1]->ival == 9))) {
                // f(std::string) given an object of a class derived from it (TagString): the
                // parameter is copied from the base subobject ([dcl.init] p17.6.2, [class.copy.ctor]),
                // below as for an object of the parameter's own class. A T(args) temporary stays
                // whole until the end of the full expression; its base part is the source.
                std::unique_ptr<Expr>& a = e.kids[i + 1];
                if (!arg.lvalue) {
                    // (T(args), *&tmp): the temporary as an lvalue
                    auto name = eUnary("&", mkName(a->text, *a), e);
                    a = eUnary("*", eCommaNode(std::move(a), std::move(name), e), e);
                }
                if (!toBaseSubobject(a, arg.type.get(), fn.params[i].type.get())) {
                    auto addr = eUnary("&", std::move(a), e);
                    auto cast = mkE(Expr::Kind::Cast, e);
                    cast->ty = ptrTo(cloneType(*fn.params[i].type));
                    cast->ty->inner->cnst = false;
                    cast->kids.push_back(std::move(addr));
                    a = eUnary("*", std::move(cast), e);
                }
                arg = decay(checkExpr(*a));
                if (arg.bad) return bad(e.line, e.col);
            }
            if (fn.params[i].type && fn.params[i].type->kind == Type::Kind::Struct && arg.type &&
                sameType(*fn.params[i].type, *arg.type)) {
                Expr& argExpr = *e.kids[i + 1];
                if (argExpr.kind == Expr::Kind::Comma && argExpr.ival == 9) {
                    // A T(args) temporary passed by value is the parameter object: the callee gets
                    // its address (lower.cpp byAddress) and it is destroyed after the full
                    // expression, like a copy made for an lvalue ([expr.call] p7; Itanium C++ ABI
                    // 3.1.2.3). It used to be taken over and never destroyed.
                } else if (!arg.lvalue && argExpr.kind == Expr::Kind::Call && needsDtor(*arg.type)) {
                    // f(g()) with g returning a class with a destructor: the result is the
                    // parameter object, held in a hidden local destroyed after the full expression.
                    std::string tmp = newTemp(*arg.type, e, true);
                    auto made = withFlag(eAssignNode(mkName(tmp, e), std::move(e.kids[i + 1]), e), e);
                    e.kids[i + 1] = eCommaNode(std::move(made), mkName(tmp, e), e);
                    arg = decay(checkExpr(*e.kids[i + 1]));
                    if (arg.bad) return bad(e.line, e.col);
                } else if (arg.lvalue && (hasUserCopy(*arg.type) || needsDtor(*arg.type))) {
                    // The caller copies the object into a hidden local (by the copy constructor, or
                    // bytewise) and destroys that copy after the statement.
                    std::string tmp = newTemp(*arg.type, e, true);
                    std::unique_ptr<Expr> made;
                    if (hasUserCopy(*arg.type)) {
                        auto ctorName = mkName("\x01" "ctor:" + arg.type->tag, e);
                        std::vector<std::unique_ptr<Expr>> kids;
                        kids.push_back(std::move(ctorName));
                        kids.push_back(eUnary("&", mkName(tmp, e), e));
                        kids.push_back(std::move(e.kids[i + 1]));
                        auto call = mkE(Expr::Kind::Call, e);
                        call->kids = std::move(kids);
                        made = std::move(call);
                    } else {
                        made = eAssignNode(mkName(tmp, e), std::move(e.kids[i + 1]), e);
                    }
                    made = withFlag(std::move(made), e);
                    e.kids[i + 1] = eCommaNode(std::move(made), mkName(tmp, e), e);
                    arg = decay(checkExpr(*e.kids[i + 1]));
                    if (arg.bad) return bad(e.line, e.col);
                }
            }
            if (fn.params[i].type && !canAssign(*fn.params[i].type, arg)) {
                err(e.line, e.col, "cannot assign argument" + std::string(getenv("OKDBG") ? " " + typeStr(*fn.params[i].type) + " <- " + (arg.type ? typeStr(*arg.type) : "?") + " " + exprStr(*e.kids[i + 1]) : ""));
                return bad(e.line, e.col);
            }
            if (fn.params[i].type && toBaseSubobject(e.kids[i + 1], arg.type.get(), fn.params[i].type.get()) &&
                checkExpr(*e.kids[i + 1]).bad)
                return bad(e.line, e.col);
        }
        for (std::size_t i = fn.params.size(); i < nargs; ++i) {
            ET arg = decay(checkExpr(*e.kids[i + 1]));
            if (arg.bad) return bad(e.line, e.col);
            if (arg.type && (arg.type->kind == Type::Kind::Char || arg.type->kind == Type::Kind::Short)) {
                // The default argument promotion to int ([expr.call] p12). The node keeps its
                // signedness: an unsigned char is loaded zero-extended (168 stays 168).
                auto promoted = prim(Type::Kind::Int);
                promoted->unsign = arg.type->unsign;
                e.kids[i + 1]->checked = std::move(promoted);
            }
        }
        ET r;
        r.line = e.line;
        r.col = e.col;
        r.type = fn.inner ? cloneType(*fn.inner) : prim(Type::Kind::Int);
        if (r.type && r.type->kind == Type::Kind::Reference && r.type->inner && e.ival == 2) {
            auto ptrTy = std::make_unique<Type>();
            ptrTy->kind = Type::Kind::Pointer;
            ptrTy->inner = cloneType(*r.type->inner);
            r.type = std::move(ptrTy);
        } else if (r.type && r.type->kind == Type::Kind::Reference && r.type->inner) {
            // A call that returns a reference is the pointer it returns, dereferenced: the call
            // moves into a child and this node becomes "*call" (ival 5 when it returns T&&).
            const bool xv = r.type->rref;
            auto ptrTy = std::make_unique<Type>();
            ptrTy->kind = Type::Kind::Pointer;
            ptrTy->inner = cloneType(*r.type->inner);
            auto inner = std::make_unique<Expr>();
            inner->kind = e.kind;
            inner->text = e.text;
            inner->ival = 2;
            inner->argsRtl = e.argsRtl;
            inner->objLast = e.objLast;
            inner->line = e.line;
            inner->col = e.col;
            inner->file = e.file;
            inner->kids = std::move(e.kids);
            inner->checked = std::move(ptrTy);
            e.kids.clear();
            e.kind = Expr::Kind::Unary;
            e.text = "*";
            e.ival = xv ? 5 : 0;
            e.kids.push_back(std::move(inner));
            r.type = cloneType(*r.type->inner);
            r.lvalue = true;
            r.xvalue = xv;
            r.mod = true;
        }
        return r;
    }

    // Brace elision ([dcl.init.aggr] p15, ISO C 6.7.9 p20): in "std::array<int, 3> a = {1, 2, 3}" the
    // list for the class is flat, but its one member is an array that takes all three values. The
    // list is rebuilt with the braces written out, so the lowering sees {{1, 2, 3}}. An element that
    // is an aggregate (an array, or a class with no constructor) takes as many of the following
    // values as it needs unless the value is a braced list or an object of the element's own class.
    // A class built from a braced list member by member ([dcl.init.aggr] p1 and p4): no
    // constructor of its own (only the implicit default, copy and move ones), no base, no virtual
    // function, construction that runs code, and no member that the older way must build (an array
    // with a default member initializer or with elements that construct, a default member
    // initializer that is not a literal).
    // No constructor but the default, copy and move ones (which may be implicit).
    static bool onlyImplicitCtors(const Type& T) {
        for (const Param& p : T.params) {
            if (p.name != "<ctor>" || !p.type || p.type->params.empty()) continue;
            const Type* a = p.type->params.size() == 1 ? p.type->params[0].type.get() : nullptr;
            if (a && a->kind == Type::Kind::Reference && a->inner && a->inner->kind == Type::Kind::Struct &&
                a->inner->tag == T.tag)
                continue;
            return false;
        }
        return true;
    }
    bool aggregateInPlace(const Type& T) {
        if (T.kind != Type::Kind::Struct || T.tag.empty() || !T.needCtor || T.hasVptr || !T.base.empty() ||
            !onlyImplicitCtors(T))
            return false;
        auto dmis = memberDefaults().find(T.tag);
        bool any = false;
        for (const Param& p : T.params) {
            if (p.name == "<ctor>") continue;
            if (!p.mangled.empty() || !p.type || p.type->kind == Type::Kind::Function || isSpecialName(p.name) ||
                p.name.empty())
                continue;
            any = true;
            if (p.name.compare(0, 5, "__mb:") == 0 || p.type->kind == Type::Kind::Union) return false;
            const Expr* dm = dmis != memberDefaults().end() && dmis->second.count(p.name) ? dmis->second.at(p.name).get() : nullptr;
            if (dm && !plainConstant(*dm)) return false;
            // (an array of objects that construct is built element by element: braceStore in place)
            if (p.type->kind == Type::Kind::Array && dm) return false;
        }
        return any;
    }
    // An aggregate for brace elision ([dcl.init.aggr] p1, p16): as aggregateOf, and also a class
    // whose only constructors are the implicit ones it needs for its members (std::array<Vec3, 3>,
    // whose elements construct): {a, b, c} fills its array member.
    const Type* elisionAgg(const Type* t) {
        if (const Type* a = aggregateOf(t)) return a;
        if (!t || t->kind != Type::Kind::Struct) return nullptr;
        const Type* c = canonOf(t);
        if (!c || c->hasVptr || !c->base.empty() || userCtorTags().count(c->tag)) return nullptr;
        return c;
    }
    const Type* aggregateOf(const Type* t) {
        if (!t) return nullptr;
        if (t->kind == Type::Kind::Array) return t;
        if (t->kind != Type::Kind::Struct) return nullptr;
        const Type* c = canonOf(t);
        if (!c || c->needCtor || c->hasVptr || !c->base.empty()) return nullptr;
        return c;
    }
    std::vector<const Type*> aggElems(const Type* agg, std::size_t& count) {
        std::vector<const Type*> out;
        count = 0;
        if (agg->kind == Type::Kind::Array) {
            out.push_back(agg->inner.get());
            if (agg->bound && agg->bound->kind == Expr::Kind::Int) count = agg->bound->ival;
            else count = static_cast<std::size_t>(-1);  // T a[] = {...}: every value
            return out;
        }
        for (const Param& f : agg->params)
            if (f.mangled.empty() && f.type && f.type->kind != Type::Kind::Function && !isSpecialName(f.name) &&
                f.bits < 0)
                out.push_back(f.type.get());
        count = out.size();
        return out;
    }
    std::unique_ptr<Expr> elide(const Type* t, std::vector<std::unique_ptr<Expr>>& items, std::size_t& pos,
                                const Expr& at, const Type* top = nullptr) {
        auto out = mkE(Expr::Kind::Brace, at);
        // (top: an aggregate whose members construct, which aggregateOf leaves out, aggregateInPlace)
        const Type* agg = top ? top : elisionAgg(t);
        if (!agg) return out;
        std::size_t count = 0;
        std::vector<const Type*> elems = aggElems(agg, count);
        for (std::size_t k = 0; k < count && pos < items.size(); ++k) {
            const Type* et = agg->kind == Type::Kind::Array ? elems[0] : elems[k];
            std::unique_ptr<Expr>& it = items[pos];
            const Type* sub = elisionAgg(et);
            if (it && it->kind == Expr::Kind::Brace) {
                normalizeBrace(et, *it);
                out->kids.push_back(std::move(it));
                ++pos;
                continue;
            }
            bool direct = !sub || !it;
            // ("abc" fills a char array whole, [dcl.init.string]; for an array of strings it is one element)
            if (!direct && sub->kind == Type::Kind::Array && it->kind == Expr::Kind::String && sub->inner &&
                sub->inner->kind == Type::Kind::Char)
                direct = true;
            if (!direct && sub->kind == Type::Kind::Struct) {
                ++quiet_;
                ET probe = checkExpr(*it);
                --quiet_;
                const Type* pt = probe.type.get();
                if (pt && pt->kind == Type::Kind::Reference && pt->inner) pt = pt->inner.get();
                if (probe.bad || (pt && pt->kind == Type::Kind::Struct && canonOf(pt) == sub)) direct = true;
            }
            if (direct) {
                out->kids.push_back(std::move(it));
                ++pos;
            } else {
                out->kids.push_back(elide(et, items, pos, at));
            }
        }
        return out;
    }
    void normalizeBrace(const Type* t, Expr& b) {
        if (!elisionAgg(t)) return;
        std::vector<std::unique_ptr<Expr>> items = std::move(b.kids);
        std::size_t pos = 0;
        auto rebuilt = elide(t, items, pos, b);
        b.kids = std::move(rebuilt->kids);
        for (; pos < items.size(); ++pos) b.kids.push_back(std::move(items[pos]));  // too many: reported later
    }

    void checkBraceKids(Expr& b) {
        for (auto& k : b.kids) {
            if (!k) continue;
            if (k->kind == Expr::Kind::Brace) checkBraceKids(*k);
            else checkExpr(*k);
        }
    }

    std::map<std::string, std::uint64_t> rangeBound_;

    // ---- Overloaded functions ([over.load], [over.match]) ----
    // The first function of a name keeps it. A later one with other parameter types is an overload:
    // it gets the internal name name\x04k and the Itanium symbol, and a call picks among the set.
    std::map<std::string, std::vector<Param>> overloads_;
    // The global operator new, new[], delete and delete[] ([new.delete]) get their Itanium C++ ABI names
    // (5.1.5 nw na dl da, then the parameter types, std:: written St, 5.1.8): _Znwm, _ZdlPv, _ZnwmRKSt9nothrow_t.
    // new- and delete-expressions call those names (lib/alloc.c has weak defaults), so a program's own
    // definitions replace the defaults ([replacement.functions]).
    static std::string allocSymbol(const std::string& name, const Type& fn) {
        std::string code = name == "operatornew" ? "nw" : name == "operatornew[]" ? "na"
                         : name == "operatordelete" ? "dl" : name == "operatordelete[]" ? "da" : "";
        if (code.empty()) return std::string();
        std::string params;
        for (const Param& p : fn.params) params += p.type ? mangleType(*p.type) : "i";
        for (const char* t : {"nothrow_t", "align_val_t", "destroying_delete_t"}) {
            const std::string longForm = "N3std" + std::to_string(std::strlen(t)) + t + "E";
            const std::string shortForm = "St" + std::to_string(std::strlen(t)) + t;
            for (std::size_t at; (at = params.find(longForm)) != std::string::npos;) params.replace(at, longForm.size(), shortForm);
        }
        return "_Z" + code + (params.empty() ? "v" : params);
    }
    void addFunction(Decl& d) {
        const std::string declared = d.name;
        addFunctionAs(d);
        if (d.methodTag.empty() && d.type) {
            const std::string sym = allocSymbol(declared, *d.type);
            if (!sym.empty()) d.asmName = sym;
        }
    }
    void addFunctionAs(Decl& d) {
        if (d.methodTag.empty()) {
            std::size_t cut = d.name.rfind("::");
            std::string shortN = cut == std::string::npos ? d.name : d.name.substr(cut + 2);
            if (shortN.compare(0, 8, "operator") == 0) freeOps_.insert(shortN);
        }
        auto& sc = scopes_.front();
        auto it = sc.find(d.name);
        bool cFile = d.file.size() >= 2 && d.file.compare(d.file.size() - 2, 2, ".c") == 0;
        // (A static member function is overloaded like a namespace function: Quat::Euler(x, y, z) and
        // Quat::Euler(v), [over.load].)
        bool plain = it == sc.end() || !it->second.func || !it->second.type || (!d.methodTag.empty() && !d.staticMember) ||
                     d.name.compare(0, 2, "_Z") == 0 || cFile;
        if (!overloads_.count(d.name) && (plain || sameSignature(*it->second.type, *d.type))) {
            add(d.name, cloneType(*d.type), true, d.line, d.col);  // C: a conflicting type stays an error
            return;
        }
        std::string base = d.name;
        auto& set = overloads_[base];
        if (set.empty()) {
            Param first;
            first.name = base;
            first.mangled = base;
            first.type = cloneType(*it->second.type);
            set.push_back(std::move(first));
        }
        for (const Param& p : set)
            if (p.type && sameSignature(*p.type, *d.type)) {
                d.name = p.mangled;  // another declaration (or the definition) of one overload
                if (p.mangled != base) d.asmName = mangleFunc(base, *d.type);
                add(d.name, cloneType(*d.type), true, d.line, d.col);
                return;
            }
        Param o;
        o.name = base;
        o.mangled = base + "\x04" + std::to_string(set.size());
        o.type = cloneType(*d.type);
        set.push_back(std::move(o));
        d.name = set.back().mangled;
        d.asmName = mangleFunc(base, *d.type);
        add(d.name, cloneType(*d.type), true, d.line, d.col);
    }
    // A call by name of an overloaded function: choose by the arguments.
    // f(args) with a using-directive in effect: the functions f of the nominated namespaces join
    // those of the innermost enclosing namespace that declares f, and overload resolution chooses
    // among all of them ([namespace.udir] p2, [over.match.funcs]): inside ParseRichText, `using
    // namespace richtext_detail;` makes richtext_detail::ParseColor(s, style) a candidate beside
    // an okay::ParseColor(s) of the same file. True when it chose (e's callee is renamed).
    bool usingOverload(Expr& e, std::string name) {
        if (!tu_ || usingList().empty() || scopeOf(name) > 0) return false;
        if (std::size_t cut = name.rfind("::"); cut != std::string::npos) {
            // (the parser names a function of an enclosing namespace by its qualified name)
            const std::string pre = name.substr(0, cut);
            bool enclosing = false;
            for (std::string sc = inNs_; !sc.empty(); sc = outerScope(sc))
                if (sc == pre) enclosing = true;
            if (!enclosing) return false;
            name = name.substr(cut + 2);
        }
        std::vector<std::unique_ptr<Param>> singles;
        std::vector<const Param*> cands;
        std::set<std::string> seen;
        auto addFrom = [&](const std::string& q) {
            if (!seen.insert(q).second) return false;
            auto ov = overloads_.find(q);
            if (ov != overloads_.end()) {
                for (const Param& p : ov->second) cands.push_back(&p);
                return true;
            }
            auto f = scopes_.front().find(q);
            if (f == scopes_.front().end() || !f->second.func || !f->second.type) return false;
            auto one = std::make_unique<Param>();
            one->name = q;
            one->mangled = q;
            one->type = cloneType(*f->second.type);
            cands.push_back(one.get());
            singles.push_back(std::move(one));
            return true;
        };
        std::size_t sources = 0;
        for (std::string sc = inNs_;;) {
            if (addFrom(sc.empty() ? name : sc + "::" + name)) {
                ++sources;
                break;
            }
            if (sc.empty()) break;
            sc = outerScope(sc);
        }
        for (const std::string& u : usingList())
            if (addFrom(u + "::" + name)) ++sources;
        if (sources < 2) return false;
        const Param* pick = pickOverload(cands, e, 1);
        if (!pick) return false;
        e.kids[0]->text = pick->mangled;
        return true;
    }
    void resolveOverload(Expr& e) {
        if (e.kids.empty() || !e.kids[0] || e.kids[0]->kind != Expr::Kind::Name) return;
        if (usingOverload(e, e.kids[0]->text)) return;
        if (overloads_.empty()) return;
        std::string name = e.kids[0]->text;
        auto it = overloads_.find(name);
        if (name.find("::") == std::string::npos && scopeOf(name) <= 0 && !inNs_.empty()) {
            // The innermost enclosing namespace that declares the name hides the file scope's.
            for (std::string sc = inNs_; !sc.empty();) {
                auto inner = overloads_.find(sc + "::" + name);
                if (inner != overloads_.end()) {
                    it = inner;
                    break;
                }
                if (scopes_.front().count(sc + "::" + name)) break;  // one function there: lookup takes it
                sc = outerScope(sc);
                if (sc.empty()) break;
            }
        }
        if (it == overloads_.end() && name.find("::") == std::string::npos && scopeOf(name) <= 0) {
            std::string scope = inNs_;
            while (!scope.empty() && it == overloads_.end()) {
                it = overloads_.find(scope + "::" + name);
                scope = outerScope(scope);
                if (scope.empty()) break;
            }
        }
        if (it == overloads_.end() && tu_ && name.find("::") == std::string::npos && scopeOf(name) < 0) {
            auto ud = tu_->usingDecl.find(name);
            if (ud != tu_->usingDecl.end()) it = overloads_.find(ud->second);
            const std::vector<std::string> ul = usingList();
            for (std::size_t k = 0; it == overloads_.end() && k < ul.size(); ++k)
                it = overloads_.find(ul[k] + "::" + name);
        }
        if (it == overloads_.end()) return;
        if (scopeOf(name) > 0) return;  // a local of that name hides the functions
        std::vector<const Param*> cands;
        for (const Param& p : it->second) cands.push_back(&p);
        const Param* pick = pickOverload(cands, e, 1);
        if (pick) e.kids[0]->text = pick->mangled;
    }

    // std::initializer_list<E>, or a reference to one ([support.initlist]).
    static bool isInitListType(const Type* t) {
        if (t && t->kind == Type::Kind::Reference && t->inner) t = t->inner.get();
        return t && t->kind == Type::Kind::Struct &&
               (t->tag.compare(0, 22, "std::initializer_list<") == 0 || t->tag.compare(0, 17, "initializer_list<") == 0);
    }
    // Whether each class element of a braced list can become an E ([over.ics.list] p5, [over.best.ics]):
    // an element of another class X, not derived from E, with no conversion function of its own,
    // that no constructor of E takes, makes no E. Then the list is not an initializer_list<E> and
    // the elements are the arguments ([over.match.list] p1.2): std::vector<std::string>{first,
    // last} of two istream_iterators is the vector of the range. (Conservative: anything not
    // known to fail fits.)
    // A constructor template that may take a single argument (a converting one, unless explicit).
    bool oneArgCtorTemplate(const Type& C) {
        for (const Param& q : C.params)
            if (q.name == "<ctor>" && q.mangled.compare(0, 7, "\x01" "mtmpl:") == 0 && q.type &&
                (q.type->params.size() == 1 || fitsWithDefaults(*q.type, 1)))
                return true;
        return false;
    }
    bool classElementsFit(const Type& EC, const Expr& list) {
        if (oneArgCtorTemplate(EC)) return true;
        for (const auto& k : list.kids) {
            if (!k || k->kind == Expr::Kind::Brace) continue;
            ++quiet_;
            ET t = decay(checkExpr(*k));
            --quiet_;
            if (t.bad || !t.type || t.type->kind != Type::Kind::Struct || t.type->tag.empty()) continue;
            const Type* X = canonOf(t.type.get());
            if (!X || X->tag == EC.tag || derivedFrom(*X, EC)) continue;
            bool convFn = false;
            for (const Param& f : X->params)
                if (f.name.compare(0, 9, "operator ") == 0) convFn = true;
            if (convFn) continue;
            bool takes = false;
            for (const Param& q : EC.params) {
                if (q.name != "<ctor>" || !q.type || q.type->params.empty() || !q.type->params[0].type) continue;
                const Type* a0 = q.type->params[0].type.get();
                if (a0->kind == Type::Kind::Reference && a0->inner) a0 = a0->inner.get();
                if (a0->kind != Type::Kind::Struct) continue;
                const Type* A = canonOf(a0);
                if (!A || A->tag == X->tag || derivedFrom(*X, *A)) takes = true;
            }
            if (!takes) return false;
        }
        return true;
    }
    // Whether a braced list can be an initializer_list<E> argument ([over.ics.list] p5): not when E
    // is a class without constructors (an aggregate) and an element is a number, which no E is made
    // from (v.insert(it, {t, x}) for a vector of {float, float} is the insert of one element).
    bool initListTakes(const Type& il, const Expr& list) {
        const Type* L = canonOf(&il);
        const Type* E = nullptr;
        if (L)
            for (const Param& f : L->params)
                if (f.name == "b_" && f.type && f.type->kind == Type::Kind::Pointer && f.type->inner) E = f.type->inner.get();
        const Type* EC = E && E->kind == Type::Kind::Struct ? canonOf(E) : nullptr;
        if (!EC && E) {
            // initializer_list<char> given {w} with w an object of a class: the class would need a
            // conversion to char, so the list does not fit ([over.ics.list] p10); std::string t{w}
            // takes w as one argument instead (std::string's initializer_list<char> constructor).
            for (const auto& k : list.kids) {
                if (!k || k->kind == Expr::Kind::Brace) continue;
                ++quiet_;
                ET a = checkExpr(const_cast<Expr&>(*k));
                --quiet_;
                if (!a.bad && a.type && (a.type->kind == Type::Kind::Struct || a.type->kind == Type::Kind::Union) &&
                    !hasConversionFn(*a.type))
                    return false;
                if (!a.bad && a.type && a.type->kind == Type::Kind::Struct && hasConversionFn(*a.type) &&
                    !conversionFnTo(*a.type, *E))
                    return false;
                if (!a.bad && a.type && (a.type->kind == Type::Kind::Pointer || a.type->kind == Type::Kind::Array) &&
                    E->kind != Type::Kind::Pointer && E->kind != Type::Kind::Bool)
                    return false;  // {"text"} for initializer_list<char>: an array or pointer is not a char
            }
            return true;
        }
        if (!EC) return true;
        if (!classElementsFit(*EC, list)) return false;
        // A constructor that takes one value that is not an E makes an E from a number; the
        // default constructor of an aggregate with default member initializers (Keyframe{float
        // time = 0; ..}) and the copy and move constructors do not.
        for (const Param& q : EC->params) {
            if (q.name != "<ctor>" || !q.type || q.type->params.empty()) continue;
            // (only one that can be called with one argument, [over.ics.list] p7: pair(a, b)
            // does not make a pair from a number)
            if (q.type->params.size() != 1 && !fitsWithDefaults(*q.type, 1)) continue;
            const Type* a = q.type->params[0].type.get();
            if (a && a->kind == Type::Kind::Reference && a->inner && a->inner->kind == Type::Kind::Struct &&
                a->inner->tag == EC->tag && q.type->params.size() == 1)
                continue;
            // (nor a constructor template from another instance of the class, pair(const pair<U, W> &))
            const Type* ai = a && a->kind == Type::Kind::Reference && a->inner ? a->inner.get() : a;
            if (ai && ai->kind == Type::Kind::Struct && ai->tag.find('<') != std::string::npos &&
                ai->tag.find('\x02') != std::string::npos)
                continue;
            return true;
        }
        for (const auto& k : list.kids) {
            if (!k || k->kind == Expr::Kind::Brace) continue;
            ++quiet_;
            ET t = checkExpr(*k);
            --quiet_;
            if (!t.bad && t.type && (isIntish(*t.type) || isFp(*t.type) || isPtr(*t.type))) return false;
        }
        return true;
    }
    // {a, b, ...} as a std::initializer_list<E> (our <initializer_list>: fields b_ and n_): a hidden
    // array E[n] set from the elements and a hidden list pointing at it. Both live to the end of the
    // full expression's statement block, like the temporaries of [dcl.init.list]/6.
    // With persistent, the array is a hidden static local (the list initializes an object of static
    // storage duration, [dcl.init.list] p6).
    std::unique_ptr<Expr> initList(Expr& br, const Type& il, bool persistent = false) {
        auto it = canonStructs().find(il.tag);
        const Type* elem = nullptr;
        if (it != canonStructs().end() && it->second)
            for (const Param& f : it->second->params)
                if (f.name == "b_" && f.type && f.type->inner) elem = f.type->inner.get();
        if (!elem) {
            err(br.line, br.col, "std::initializer_list without its element type");
            return nullptr;
        }
        auto E = cloneType(*elem);
        E->cnst = false;
        std::size_t n = br.kids.size();
        auto arrT = prim(Type::Kind::Array);
        arrT->inner = cloneType(*E);
        arrT->bound = mkE(Expr::Kind::Int, br);
        arrT->bound->ival = n == 0 ? 1 : n;
        std::string arr = newTemp(*arrT, br, false);
        if (persistent) temps_.back().isStatic = true;
        std::string lst = newTemp(il, br, false);
        std::unique_ptr<Expr> seq;
        auto add = [&](std::unique_ptr<Expr> x) { seq = seq ? eCommaNode(std::move(seq), std::move(x), br) : std::move(x); };
        for (std::size_t i = 0; i < n; ++i) {
            auto at = mkE(Expr::Kind::Index, br);
            at->kids.push_back(mkName(arr, br));
            auto ix = mkE(Expr::Kind::Int, br);
            ix->ival = i;
            at->kids.push_back(std::move(ix));
            std::unique_ptr<Expr> v = std::move(br.kids[i]);
            if (v && v->kind == Expr::Kind::Brace && E->kind == Type::Kind::Struct) braceToTemp(*v, *E);
            if (E->kind == Type::Kind::Struct && !E->tag.empty()) {
                auto call = mkE(Expr::Kind::Call, br);
                call->kids.push_back(mkName("\x01" "cinit:" + E->tag, br));
                call->kids.push_back(eUnary("&", std::move(at), br));
                call->kids.push_back(std::move(v));
                add(std::move(call));
            } else {
                add(eAssignNode(std::move(at), std::move(v), br));
            }
        }
        auto fld = [&](const char* f) {
            auto m = mkE(Expr::Kind::Member, br);
            m->text = ".";
            m->kids.push_back(mkName(lst, br));
            m->kids.push_back(mkName(f, br));
            return m;
        };
        auto cnt = mkE(Expr::Kind::Int, br);
        cnt->ival = n;
        add(eAssignNode(fld("b_"), mkName(arr, br), br));
        add(eAssignNode(fld("n_"), std::move(cnt), br));
        return eCommaNode(std::move(seq), mkName(lst, br), br);
    }

    // ---- Lambdas (see LambdaInfo in ast.hpp; [expr.prim.lambda]) ----
    Tu* tu_ = nullptr;
    Decl* curFn_ = nullptr;      // the function being checked (its return type may be deduced)
    std::size_t fnBase_ = 0;     // index in scopes_ of that function's outermost scope
    struct LamCtx {
        LambdaInfo* li;
        std::size_t fnBase;   // the enclosing function's outermost scope
        std::size_t lamBase;  // the lambda's own outermost scope
        std::vector<std::pair<std::string, int>> used;  // captures made: name, 0 copy 1 reference 2 array
    };
    std::vector<LamCtx> lamStack_;
    std::vector<std::unique_ptr<Decl>> lambdaDecls_;
    std::map<std::string, std::string> closureFn_;  // closure class tag -> its function

    // A variable or function of the file's scope by its full name ("ns::C::x").
    bool globalNamed(const std::string& name) const { return !scopes_.empty() && scopes_[0].count(name); }
    int scopeOf(const std::string& name) const {
        for (int i = static_cast<int>(scopes_.size()) - 1; i >= 0; --i)
            if (scopes_[static_cast<std::size_t>(i)].count(name)) return i;
        return -1;
    }

    // The closure class's field for a captured name (once): a pointer to the variable (how 1, by
    // reference), a copy (0), or a pointer to an array's first element (2: indexing it is the same;
    // a copy of an array is not made, it is taken by reference: see the plan). Returns how.
    int captureField(const std::string& tag, const std::string& name, const Sym& sym, int how,
                     std::vector<std::pair<std::string, int>>& used) {
        const Type* referent = sym.type.get();
        if (referent->kind == Type::Kind::Reference && referent->inner) referent = referent->inner.get();
        // An array ([expr.prim.lambda.capture] p10, p15): by reference the closure holds a pointer to
        // the whole array, T (*)[N] (so sizeof and range-for see the array); by copy it holds a copy
        // of it, element by element (arrayCopyLen). Else (no known length, or nested arrays) a
        // pointer to its first element, as before (how 2).
        if (referent->kind == Type::Kind::Array && referent->inner && (how != 1 || !arrayCopyLen(*referent)) &&
            (how != 0 || !arrayCopyLen(*referent)))
            how = 2;
        auto cit = canonStructs().find(tag);
        bool have = false;
        for (const auto& u : used)
            if (u.first == name) have = true;
        if (!have && cit != canonStructs().end() && cit->second) {
            Param f;
            f.name = name;
            if (how == 2) f.type = ptrTo(cloneType(*referent->inner));
            else f.type = how == 1 ? ptrTo(cloneType(*referent)) : cloneType(*referent);
            cit->second->params.push_back(std::move(f));
            used.emplace_back(name, how);
        }
        return how;
    }
    // The length of a one-dimensional array of scalars or pointers with a constant bound (at most
    // 256 elements), else 0.
    static std::size_t arrayCopyLen(const Type& a) {
        if (a.kind != Type::Kind::Array || !a.inner || a.inner->kind == Type::Kind::Array ||
            a.inner->kind == Type::Kind::Struct || a.inner->kind == Type::Kind::Union || !a.bound ||
            a.bound->kind != Expr::Kind::Int || a.bound->ival == 0 || a.bound->ival > 256)
            return 0;
        return static_cast<std::size_t>(a.bound->ival);
    }
    // How a lambda takes a variable: 1 by reference, 0 by copy, -1 not at all.
    static int captureHow(const LambdaInfo& li, const std::string& name) {
        for (const auto& c : li.caps)
            if (c.first == name) return c.second ? 1 : 0;
        if (li.mode == 1) return 1;
        if (li.mode == 2) return 0;
        return -1;
    }

    // ---- Generic lambdas (auto parameters, [expr.prim.lambda.closure] p3-p4) ----
    // The call operator of a generic lambda is a template: each call with new argument types makes
    // an instance. Here the lambda's function stays unchecked in its LambdaInfo; a call (checkCall,
    // the closure call) deduces the auto parameters from the arguments ([temp.deduct.call], as for
    // a template parameter T in place of each auto) and checks a copy of the function with those
    // types as a function of its own (__lambda_N_gK). The captures are decided when the lambda
    // expression is checked, from the names its body uses (a name that is a local of the enclosing
    // function and taken by the capture list or default); the copy reads each one through a local
    // reference to the closure's field (T &n = *__self->n, by reference; T &n = __self->n, by copy),
    // so the copy can be checked anywhere, also inside the instance of a template that calls it
    // (std::sort with a generic comparison). A name of the body that only shadows a local of the
    // enclosing function is captured too (harmless: by reference, or one copy more).
    struct GenericLambda {
        std::size_t idx = 0;  // its LambdaInfo, whose function stays unchecked
        std::vector<std::pair<std::string, int>> caps;  // name, how (captureField)
        std::string methodTag;  // the class of the member function it is in, when it takes this
        std::string inNs;
        std::map<std::string, std::string> instances;  // mangled parameter types -> function
    };
    std::map<std::string, GenericLambda> generic_;  // closure class tag -> its generic lambda
    int lamCopies_ = 0;
    static bool hasAuto(const Type* t) {
        while (t && (t->kind == Type::Kind::Reference || t->kind == Type::Kind::Pointer) && t->inner) t = t->inner.get();
        return isAuto(t);
    }
    static bool isGenericLambda(const Decl& d) {
        if (!d.type) return false;
        for (std::size_t i = 1; i < d.type->params.size(); ++i)
            if (hasAuto(d.type->params[i].type.get())) return true;
        return false;
    }
    // The names an expression or statement uses, also inside the lambdas in it.
    void namesIn(const Expr& x, std::set<std::string>& out) const {
        if (x.kind == Expr::Kind::Name) {
            if (x.text.compare(0, 8, "\x01" "lambda:") == 0) {
                std::size_t n = static_cast<std::size_t>(std::stoul(x.text.substr(8)));
                if (tu_ && n < tu_->lambdas.size() && tu_->lambdas[n].fn && tu_->lambdas[n].fn->body)
                    namesIn(*tu_->lambdas[n].fn->body, out);
            } else {
                out.insert(x.text);
            }
        }
        for (const auto& k : x.kids)
            if (k) namesIn(*k, out);
    }
    void namesIn(const Stmt& s, std::set<std::string>& out) const {
        for (const Expr* x : {s.expr.get(), s.expr2.get(), s.expr3.get()})
            if (x) namesIn(*x, out);
        for (const Stmt* t : {s.thenS.get(), s.elseS.get(), s.body.get(), s.init.get()})
            if (t) namesIn(*t, out);
        for (const auto& t : s.stmts)
            if (t) namesIn(*t, out);
        if (s.decl && s.decl->init) namesIn(*s.decl->init, out);
    }
    // The type an auto parameter takes from an argument ([temp.deduct.call] p2-p3 with T for auto):
    // auto by value decays and drops const; auto & and const auto & keep the argument's type;
    // auto && is T & for an lvalue and T && otherwise; auto * takes a pointer's type. Null when
    // the argument does not fit.
    std::unique_ptr<Type> autoParam(const Type& pat, const ET& a) {
        auto argType = [&]() {
            const Type* t = a.type.get();
            if (t->kind == Type::Kind::Reference && t->inner) t = t->inner.get();
            return finishedClassCopy(*t) ? classByName(*t) : cloneType(*t);
        };
        if (isAuto(&pat) || (pat.kind == Type::Kind::Pointer && pat.inner && isAuto(pat.inner.get()))) {
            ET d = decay(copyET(a));
            if (d.bad || !d.type) return nullptr;
            const Type* t = d.type.get();
            if (t->kind == Type::Kind::Reference && t->inner) t = t->inner.get();
            auto r = finishedClassCopy(*t) ? classByName(*t) : cloneType(*t);
            r->cnst = false;
            if (isAuto(&pat)) return r;
            if (r->kind != Type::Kind::Pointer || !r->inner) return nullptr;
            if (pat.inner->cnst) r->inner->cnst = true;
            return r;
        }
        if (pat.kind == Type::Kind::Reference && pat.inner && isAuto(pat.inner.get())) {
            auto r = prim(Type::Kind::Reference);
            r->inner = argType();
            if (pat.rref && !a.lvalue) r->rref = true;  // auto && from an rvalue: T &&
            else if (!pat.rref && pat.inner->cnst) r->inner->cnst = true;
            return r;
        }
        if (hasAuto(&pat)) return nullptr;
        return cloneType(pat);
    }
    // A copy of lambda n (unchecked), with the lambdas inside it copied too, under new names.
    std::size_t copyLambda(std::size_t n) {
        const LambdaInfo& src = tu_->lambdas[n];
        LambdaInfo li;
        const std::string sfx = "_g" + std::to_string(lamCopies_++);
        li.tag = src.tag + sfx;
        li.mode = src.mode;
        li.caps = src.caps;
        li.fn = cloneDecl(*src.fn);
        li.fn->name = src.fn->name + sfx;
        if (li.fn->type && !li.fn->type->params.empty() && li.fn->type->params[0].type &&
            li.fn->type->params[0].type->inner)
            li.fn->type->params[0].type->inner->tag = li.tag;  // __self
        if (li.fn->body) copyLambdasIn(*li.fn->body);
        tu_->lambdas.push_back(std::move(li));
        return tu_->lambdas.size() - 1;
    }
    void copyLambdasIn(Expr& x) {
        if (x.kind == Expr::Kind::Name && x.text.compare(0, 8, "\x01" "lambda:") == 0) {
            std::size_t n = static_cast<std::size_t>(std::stoul(x.text.substr(8)));
            if (n < tu_->lambdas.size() && tu_->lambdas[n].fn) x.text = "\x01" "lambda:" + std::to_string(copyLambda(n));
        }
        for (auto& k : x.kids)
            if (k) copyLambdasIn(*k);
    }
    void copyLambdasIn(Stmt& s) {
        for (Expr* x : {s.expr.get(), s.expr2.get(), s.expr3.get()})
            if (x) copyLambdasIn(*x);
        for (Stmt* t : {s.thenS.get(), s.elseS.get(), s.body.get(), s.init.get()})
            if (t) copyLambdasIn(*t);
        for (auto& t : s.stmts)
            if (t) copyLambdasIn(*t);
        if (s.decl && s.decl->init) copyLambdasIn(*s.decl->init);
    }
    // The lambda expression of a generic lambda: its captures (the closure's fields), not its body.
    void genericCaptures(LambdaInfo& li, std::size_t idx, std::vector<std::pair<std::string, int>>& used) {
        GenericLambda g;
        g.idx = idx;
        g.inNs = inNs_;
        std::set<std::string> names;
        if (li.fn->body) namesIn(*li.fn->body, names);
        // Its own parameters and the locals of its outermost block are not captures, even where
        // the function around has a name of theirs ([expr.prim.lambda.capture] p7: a capture is
        // of an entity named in the body that is not declared in it): [&](auto *c) {..} inside
        // a function with a parameter c.
        if (li.fn->type)
            for (const Param& p : li.fn->type->params) names.erase(p.name);
        if (li.fn->body && li.fn->body->kind == Stmt::Kind::Block)
            for (const auto& st : li.fn->body->stmts)
                if (st && st->kind == Stmt::Kind::Decl && st->decl) names.erase(st->decl->name);
        for (const auto& c : li.caps) names.insert(c.first);
        const std::size_t root = lamStack_.empty() ? fnBase_ : lamStack_.front().fnBase;
        for (const std::string& n : names) {
            if (n.empty() || n.find("::") != std::string::npos) continue;
            int at = scopeOf(n);
            if (at < 0 || at < static_cast<int>(root)) continue;
            const Sym& sym = scopes_[static_cast<std::size_t>(at)].at(n);
            if (sym.func || !sym.type) continue;
            if (n == "this") continue;
            int how = captureHow(li, n);
            if (how < 0) continue;
            captureField(li.tag, n, sym, how, used);
        }
        // this, for the members the body names ([expr.prim.lambda.capture] p7): by copy.
        if (method_ && (li.mode != 0 || captureHow(li, "this") >= 0)) {
            int at = scopeOf("this");
            if (at >= static_cast<int>(root)) {
                captureField(li.tag, "this", scopes_[static_cast<std::size_t>(at)].at("this"), 0, used);
                g.methodTag = method_->tag;
            }
        }
        g.caps = used;
        generic_[li.tag] = std::move(g);
    }
    // The call of a generic lambda's closure object, call.kids = {callee, &object, args...}: the
    // name of the instance for the argument types (made and checked the first time), or empty.
    std::string genericInstance(const std::string& tag, Expr& call) {
        auto git = generic_.find(tag);
        if (git == generic_.end() || !tu_) return {};
        const std::size_t idx = git->second.idx;
        if (idx >= tu_->lambdas.size() || !tu_->lambdas[idx].fn || !tu_->lambdas[idx].fn->type) return {};
        const Decl& proto = *tu_->lambdas[idx].fn;
        const std::vector<Param>& params = proto.type->params;
        if (params.empty() || call.kids.size() != params.size() + 1) return {};
        std::vector<std::unique_ptr<Type>> types;
        std::string key;
        for (std::size_t i = 1; i < params.size(); ++i) {
            if (!call.kids[i + 1] || !params[i].type) return {};
            ++quiet_;
            ET a = checkExpr(*call.kids[i + 1]);
            --quiet_;
            if (a.bad || !a.type) return {};
            auto t = autoParam(*params[i].type, a);
            if (!t) return {};
            types.push_back(std::move(t));
        }
        return genericInstanceOf(tag, std::move(types), call);
    }
    // The function of generic lambda 'tag' for these parameter types (made and checked once).
    std::string genericInstanceOf(const std::string& tag, std::vector<std::unique_ptr<Type>> types, const Expr& call) {
        auto git = generic_.find(tag);
        if (git == generic_.end() || !tu_) return {};
        const Decl& proto = *tu_->lambdas[git->second.idx].fn;
        const std::vector<Param>& params = proto.type->params;
        if (types.size() + 1 != params.size()) return {};
        std::string key;
        for (const auto& t : types) key += mangleType(*t) + ";";
        GenericLambda& g = git->second;
        auto have = g.instances.find(key);
        if (have != g.instances.end()) return have->second;
        auto d = cloneDecl(proto);
        d->name = proto.name + "_g" + std::to_string(lamCopies_++);
        g.instances[key] = d->name;
        for (std::size_t i = 1; i < params.size(); ++i) d->type->params[i].type = std::move(types[i - 1]);
        if (d->body) copyLambdasIn(*d->body);
        // The captures, as locals: T &n = *__self->n (by reference), T &n = __self->n (by copy),
        // T *n = __self->n (an array).
        std::vector<std::unique_ptr<Stmt>> pre;
        auto cls = canonStructs().find(tag);
        for (const auto& c : g.caps) {
            const Type* ft = nullptr;
            if (cls != canonStructs().end() && cls->second)
                for (const Param& f : cls->second->params)
                    if (f.name == c.first) ft = f.type.get();
            if (!ft) continue;
            auto field = mkE(Expr::Kind::Member, call);
            field->text = "->";
            field->kids.push_back(mkName("__self", call));
            field->kids.push_back(mkName(c.first, call));
            auto v = std::make_unique<Decl>();
            v->name = c.first;
            v->line = d->line;
            v->col = d->col;
            v->file = d->file;
            if (c.second == 2) {
                v->type = cloneType(*ft);
                v->init = std::move(field);
            } else {
                v->type = prim(Type::Kind::Reference);
                v->type->inner = cloneType(c.second == 1 && ft->inner ? *ft->inner : *ft);
                v->init = c.second == 1 ? eUnary("*", std::move(field), call) : std::move(field);
            }
            auto st = std::make_unique<Stmt>();
            st->kind = Stmt::Kind::Decl;
            st->line = d->line;
            st->col = d->col;
            st->file = d->file;
            st->decl = std::move(v);
            pre.push_back(std::move(st));
        }
        if (d->body && d->body->kind == Stmt::Kind::Block)
            d->body->stmts.insert(d->body->stmts.begin(), std::make_move_iterator(pre.begin()),
                                  std::make_move_iterator(pre.end()));
        checkGenericInstance(*d, g);
        std::string name = d->name;
        lambdaDecls_.push_back(std::move(d));
        return name;
    }
    // Check an instance of a generic lambda as a function of its own: only the file scope is seen
    // from it (checkFunctionNow), with the member function's class for the members it names.
    void checkGenericInstance(Decl& d, const GenericLambda& g) {
        inFileScope([&] {
            const Type* savedRet = ret_;
            const Type* savedMethod = method_;
            const std::string savedNs = inNs_;
            Decl* savedFn = curFn_;
            const std::size_t savedBase = fnBase_;
            openLambdaFn(d);  // (its name first: a call of itself, auto &&self)
            method_ = nullptr;
            if (!g.methodTag.empty()) {
                auto it = canonStructs().find(g.methodTag);
                if (it != canonStructs().end()) method_ = it->second.get();
            }
            inNs_ = g.inNs;
            if (d.body) checkStmts(*d.body);
            closeLambdaFn(d);
            ret_ = savedRet;
            method_ = savedMethod;
            inNs_ = savedNs;
            curFn_ = savedFn;
            fnBase_ = savedBase;
        });
    }
    // A lambda's function while its body is checked: its name in the file scope (also its type, as
    // far as it is known), a scope with its parameters, and its return type; closeLambdaFn ends it,
    // with the return type deduced (void when nothing is returned).
    void openLambdaFn(Decl& d) {
        scopes_.front()[d.name].type = cloneType(*d.type);
        scopes_.front()[d.name].func = true;
        scopes_.emplace_back();
        fnBase_ = scopes_.size() - 1;
        for (const Param& p : d.type->params)
            if (!p.name.empty() && p.type) add(p.name, cloneType(*p.type), false, d.line, d.col);
        ret_ = d.type->inner.get();
        curFn_ = &d;
    }
    void closeLambdaFn(Decl& d) {
        if (isAuto(d.type->inner.get())) d.type->inner = prim(Type::Kind::Void);
        scopes_.front()[d.name].type = cloneType(*d.type);
        scopes_.pop_back();
    }

    // A name used inside a lambda that is a local of the enclosing function: a capture. By
    // reference it becomes *__self->name (the closure holds a pointer), by copy __self->name.
    int unevaluated_ = 0;  // inside decltype(..)
    int quietBase_ = 0;    // quiet_ when the lambda body being checked was met (checkLambda)
    bool captureName(Expr& e) {
        if (lamStack_.empty() || e.text.empty() || e.text.find("::") != std::string::npos || unevaluated_ > 0) return false;
        LamCtx& lc = lamStack_.back();
        int at = scopeOf(e.text);
        // A local of the function around the outermost lambda, of an enclosing lambda, or of the
        // function this lambda is in. A capture from further out is taken by this lambda, and its
        // closure is filled in the enclosing lambda, which then captures the name itself.
        const std::size_t root = lamStack_.front().fnBase;
        if (at < static_cast<int>(root) || at >= static_cast<int>(lc.lamBase)) return false;
        const Sym& sym = scopes_[static_cast<std::size_t>(at)].at(e.text);
        if (sym.func || !sym.type) return false;
        int how = captureHow(*lc.li, e.text);
        if (how < 0 && sym.constInit && sym.type->cnst && scalar(*sym.type)) {
            // A const scalar local with a constant initializer is not odr-used where its value is
            // read ([basic.def.odr] p4, [expr.prim.lambda.capture] p7): the value, no capture.
            auto v = cloneExpr(*sym.constInit);
            auto plain = cloneType(*sym.type);
            plain->cnst = false;
            e.kind = Expr::Kind::Cast;
            e.text.clear();
            e.ty = std::move(plain);
            e.kids.clear();
            e.kids.push_back(std::move(v));
            return true;
        }
        if (how < 0 && sym.type->cnst && scalar(*sym.type) && lc.li->mode == 0) {
            // ... and one whose value is known only when the program runs (constexpr float inf =
            // numeric_limits<float>::infinity(), which okay-cc does not fold): taken by copy, the
            // same value (Components/Volume.cpp).
            how = 0;
        }
        if (how < 0) {
            err(e.line, e.col, "'" + e.text + "' is not captured by the lambda");
            return false;
        }
        how = captureField(lc.li->tag, e.text, sym, how, lc.used);
        std::string name = e.text;
        auto mem = mkE(Expr::Kind::Member, e);
        mem->text = "->";
        mem->kids.push_back(mkName("__self", e));
        mem->kids.push_back(mkName(name, e));
        e.kids.clear();
        if (how == 1) {
            e.kind = Expr::Kind::Unary;
            e.text = "*";
            e.kids.push_back(std::move(mem));
        } else {
            e.kind = Expr::Kind::Member;
            e.text = "->";
            e.kids = std::move(mem->kids);
        }
        return true;
    }

    // The class of a closure member that was captured by copy and is copied by a constructor or
    // destroyed by a destructor; empty for any other member.
    std::string copiedClass(const std::string& closure, const std::string& field) {
        auto it = canonStructs().find(closure);
        if (it == canonStructs().end() || !it->second) return {};
        for (const Param& f : it->second->params)
            if (f.name == field && f.type && f.type->kind == Type::Kind::Struct && !f.type->tag.empty() &&
                (needsDtor(*f.type) || hasUserCopy(*f.type)))
                return f.type->tag;
        return {};
    }
    // A closure whose copy captures include a class with a destructor or a copy constructor gets
    // its implicit copy constructor and destructor ([expr.prim.lambda.closure] p13, p14;
    // [class.copy.ctor] p14, [class.dtor] p7): the members are copied by their own copy
    // constructors and destroyed in reverse order. They are written here, as the closure class is
    // only complete once its body has been checked, and checked at once. True when it has them.
    bool closureSpecials(const std::string& tag, const Expr& at) {
        auto it = canonStructs().find(tag);
        if (it == canonStructs().end() || !it->second) return false;
        Type& C = *it->second;
        std::vector<std::pair<std::string, std::string>> parts;  // member, its class ("" = bytes)
        bool any = false;
        for (const Param& f : C.params) {
            std::string cls = copiedClass(tag, f.name);
            if (!cls.empty()) any = true;
            parts.emplace_back(f.name, cls);
        }
        if (!any) return false;
        for (const Param& f : C.params)
            if (f.name == "<dtor>") return true;  // (checked again: already made)
        auto member = [&](const char* obj, const std::string& name) {
            auto m = mkE(Expr::Kind::Member, at);
            m->text = std::string(obj) == "this" ? "->" : ".";
            m->kids.push_back(mkName(obj, at));
            m->kids.push_back(mkName(name, at));
            return m;
        };
        auto stmt = [&](std::unique_ptr<Expr> x) {
            auto s = std::make_unique<Stmt>();
            s->kind = Stmt::Kind::Expr;
            s->line = at.line;
            s->col = at.col;
            s->file = at.file;
            s->expr = std::move(x);
            return s;
        };
        auto method = [&](const char* kind, std::vector<Param> ps) {
            auto ft = prim(Type::Kind::Function);
            ft->inner = prim(Type::Kind::Void);
            for (Param& q : ps) ft->params.push_back(std::move(q));
            Param special;
            special.name = std::string(kind) == "D1" ? "<dtor>" : "<ctor>";
            special.mangled = mangleSpecial(tag, kind, *ft);
            special.type = cloneType(*ft);
            auto d = std::make_unique<Decl>();
            d->name = special.mangled;
            d->function = true;
            d->isInline = true;
            d->methodTag = tag;
            d->line = at.line;
            d->col = at.col;
            d->file = at.file;
            Param self;
            self.name = "this";
            auto cls = prim(Type::Kind::Struct);
            cls->tag = tag;
            self.type = ptrTo(std::move(cls));
            ft->params.insert(ft->params.begin(), std::move(self));
            d->type = std::move(ft);
            d->body = std::make_unique<Stmt>();
            d->body->kind = Stmt::Kind::Block;
            d->body->line = at.line;
            d->body->col = at.col;
            d->body->file = at.file;
            C.params.push_back(std::move(special));
            return d;
        };
        Param from;
        from.name = "__o";
        from.type = prim(Type::Kind::Reference);
        from.type->inner = prim(Type::Kind::Struct);
        from.type->inner->tag = tag;
        from.type->inner->cnst = true;
        std::vector<Param> ps;
        ps.push_back(std::move(from));
        auto copy = method("C1", std::move(ps));
        for (const auto& p : parts) {
            if (p.second.empty()) {
                copy->body->stmts.push_back(stmt(eAssignNode(member("this", p.first), member("__o", p.first), at)));
                continue;
            }
            auto call = mkE(Expr::Kind::Call, at);
            call->kids.push_back(mkName("\x01" "cinit:" + p.second, at));
            call->kids.push_back(eUnary("&", member("this", p.first), at));
            call->kids.push_back(member("__o", p.first));
            copy->body->stmts.push_back(stmt(std::move(call)));
        }
        auto dtor = method("D1", {});
        for (std::size_t k = parts.size(); k-- > 0;) {
            if (parts[k].second.empty() || !needsDtor(*classType(parts[k].second))) continue;
            auto call = mkE(Expr::Kind::Call, at);
            call->kids.push_back(mkName("\x01" "dtorif:" + parts[k].second, at));
            call->kids.push_back(eUnary("&", member("this", parts[k].first), at));
            dtor->body->stmts.push_back(stmt(std::move(call)));
        }
        C.needDtor = true;
        C.nonpod = true;
        checkFunctionNow(*copy);
        checkFunctionNow(*dtor);
        lambdaDecls_.push_back(std::move(copy));
        lambdaDecls_.push_back(std::move(dtor));
        return true;
    }
    // R name(A.. a) { return fn((closure *)0, a..); }: a function of type fnT (R(A..)) that calls the
    // lambda function fn (its first parameter the closure, which it does not read) with no closure
    // object. For closureToPointer and genericToPointer.
    std::unique_ptr<Decl> noClosureThunk(const std::string& name, const Decl& fn, const Type& fnT, const Expr& at) {
        auto thunk = std::make_unique<Decl>();
        thunk->name = name;
        thunk->function = true;
        thunk->isStatic = true;
        thunk->line = at.line;
        thunk->col = at.col;
        thunk->file = at.file;
        auto ft = cloneType(fnT);
        auto call = mkE(Expr::Kind::Call, at);
        call->kids.push_back(mkName(fn.name, at));
        auto nul = mkE(Expr::Kind::Cast, at);
        nul->ty = cloneType(*fn.type->params[0].type);
        nul->kids.push_back(mkE(Expr::Kind::Int, at));
        call->kids.push_back(std::move(nul));
        for (std::size_t i = 0; i < ft->params.size(); ++i) {
            ft->params[i].name = "__a" + std::to_string(i);
            call->kids.push_back(mkName(ft->params[i].name, at));
        }
        thunk->type = std::move(ft);
        auto body = std::make_unique<Stmt>();
        body->kind = Stmt::Kind::Block;
        body->line = at.line;
        body->col = at.col;
        body->file = at.file;
        auto st = std::make_unique<Stmt>();
        st->kind = fnT.inner && fnT.inner->kind == Type::Kind::Void ? Stmt::Kind::Expr : Stmt::Kind::Return;
        st->line = at.line;
        st->col = at.col;
        st->file = at.file;
        st->expr = std::move(call);
        body->stmts.push_back(std::move(st));
        thunk->body = std::move(body);
        return thunk;
    }
    // A lambda with no captures converts to a pointer to a function with its parameters and
    // return type ([expr.prim.lambda.closure] p8): the closure class gets that conversion function,
    // which gives the address of a function that calls the lambda's own one with no closure
    // object (it reads none). Used by convertIfNeeded like any conversion function.
    //   R __lambda_N_fp(A... a) { return __lambda_N((closure *)0, a...); }
    //   R (*__lambda_N_conv(closure *this))(A...) { return __lambda_N_fp; }
    void closureToPointer(const std::string& tag, const Decl& fn, const Expr& at) {
        auto it = canonStructs().find(tag);
        if (it == canonStructs().end() || !it->second || !fn.type || !fn.type->inner || fn.type->params.empty()) return;
        auto ret = cloneType(*fn.type->inner);
        if (isAutoRet(ret.get())) return;
        for (const Param& q : fn.type->params) {  // a generic lambda (auto parameters): none
            const Type* t = q.type.get();
            while (t && (t->kind == Type::Kind::Reference || t->kind == Type::Kind::Pointer) && t->inner) t = t->inner.get();
            if (!t || isAuto(t)) return;
        }
        auto pos = [&](Decl& d) {
            d.line = at.line;
            d.col = at.col;
            d.file = at.file;
        };
        auto block = [&]() {
            auto b = std::make_unique<Stmt>();
            b->kind = Stmt::Kind::Block;
            b->line = at.line;
            b->col = at.col;
            b->file = at.file;
            return b;
        };
        auto retStmt = [&](std::unique_ptr<Expr> x, bool isVoid) {
            auto st = std::make_unique<Stmt>();
            st->kind = isVoid ? Stmt::Kind::Expr : Stmt::Kind::Return;
            st->line = at.line;
            st->col = at.col;
            st->file = at.file;
            st->expr = std::move(x);
            return st;
        };
        auto fnT = prim(Type::Kind::Function);
        fnT->inner = cloneType(*ret);
        for (std::size_t i = 1; i < fn.type->params.size(); ++i) {
            Param q;
            if (fn.type->params[i].type) q.type = cloneType(*fn.type->params[i].type);
            fnT->params.push_back(std::move(q));
        }
        auto thunk = noClosureThunk(fn.name + "_fp", fn, *fnT, at);
        auto fp = prim(Type::Kind::Pointer);
        fp->inner = cloneType(*fnT);
        auto convT = prim(Type::Kind::Function);
        convT->inner = cloneType(*fp);
        Param conv;
        conv.name = "operator " + mangleType(*fp);
        conv.mangled = fn.name + "_conv";
        conv.cmethod = true;
        conv.type = cloneType(*convT);
        auto cd = std::make_unique<Decl>();
        cd->name = conv.mangled;
        cd->function = true;
        cd->isStatic = true;
        cd->methodTag = tag;
        pos(*cd);
        Param self;
        self.name = "this";
        self.type = ptrTo(classType(tag));
        convT->params.push_back(std::move(self));
        cd->type = std::move(convT);
        cd->body = block();
        cd->body->stmts.push_back(retStmt(mkName(thunk->name, at), false));
        it->second->params.push_back(std::move(conv));
        checkFunctionNow(*thunk);
        checkFunctionNow(*cd);
        lambdaDecls_.push_back(std::move(thunk));
        lambdaDecls_.push_back(std::move(cd));
    }
    std::unique_ptr<Type> classType(const std::string& tag) {
        auto t = prim(Type::Kind::Struct);
        t->tag = tag;
        return t;
    }

    // Q::m in a member function of a class T that is Q or derives from it: the name, among T's
    // members, of Q's data member m (the base members come first, in Q's order; a hidden one was
    // renamed m\x05<base>). Empty when Q::m is no data member of such a Q.
    std::string qualifiedField(const std::string& qm) {
        const std::size_t cut = qm.rfind("::");
        const std::string q = qm.substr(0, cut), m = qm.substr(cut + 2);
        const Type* T = canonOf(method_);
        if (!T) return {};
        const Type* Q = nullptr;
        for (const Type* c = T; c;) {
            if (c->tag == q || (c->tag.size() > q.size() + 2 &&
                                c->tag.compare(c->tag.size() - q.size() - 2, std::string::npos, "::" + q) == 0)) {
                Q = c;
                break;
            }
            if (c->base.empty()) break;
            auto it = canonStructs().find(c->base);
            c = it == canonStructs().end() ? nullptr : it->second.get();
        }
        if (!Q) return {};
        auto data = [](const Param& p) {
            return p.mangled.empty() && p.type && p.type->kind != Type::Kind::Function && p.name != "__vptr" &&
                   p.name != "__basepad";
        };
        std::size_t n = 0;
        for (const Param& p : Q->params)
            if (data(p)) ++n;
        std::string found;
        std::size_t k = 0;
        for (const Param& p : T->params) {
            if (!data(p)) continue;
            if (k++ >= n) break;
            if (p.name == m || p.name.compare(0, m.size() + 1, m + "\x05") == 0) found = p.name;
        }
        return found;
    }
    // The init-captures of a lambda ([expr.prim.lambda.capture] p6): each hidden variable is declared
    // where the lambda is, as auto x = e; would be (a class object is copy-constructed from e and
    // destroyed after the full expression; the closure holds its own copy), and the lambda takes it
    // by copy. The assignments, in order, or null when there are none (li.inits is then emptied, so
    // checking the lambda expression again only makes the closure).
    std::unique_ptr<Expr> initCaptures(LambdaInfo& li, const Expr& at) {
        std::unique_ptr<Expr> seq;
        for (auto& ic : li.inits) {
            if (!ic.second) return nullptr;
            ET t = decay(checkExpr(*ic.second));
            if (t.bad || !t.type || t.type->kind == Type::Kind::Void) {
                if (!t.bad) err(at.line, at.col, "an init-capture needs a value");
                li.inits.clear();
                return nullptr;
            }
            auto vt = cloneType(*t.type);
            vt->cnst = false;  // auto drops a top-level const ([dcl.type.auto.deduct])
            std::unique_ptr<Expr> one;
            if (vt->kind == Type::Kind::Struct && (needsDtor(*vt) || hasUserCopy(*vt))) {
                newTemp(*vt, at, true, ic.first);
                auto ctor = mkE(Expr::Kind::Call, at);
                ctor->kids.push_back(mkName("\x01" "cinit:" + vt->tag, at));
                ctor->kids.push_back(eUnary("&", mkName(ic.first, at), at));
                ctor->kids.push_back(std::move(ic.second));
                one = withFlag(std::move(ctor), at);
            } else {
                newTemp(*vt, at, false, ic.first);  // (a hidden local, declared with the statement's temporaries)
                if (vt->kind != Type::Kind::Struct) convertTo(*ic.second, vt.get());
                one = eAssignNode(mkName(ic.first, at), std::move(ic.second), at);
            }
            seq = seq ? eCommaNode(std::move(seq), std::move(one), at) : std::move(one);
        }
        li.inits.clear();
        return seq;
    }
    // The lambda expression: check its body now, inside the enclosing function, then make the
    // closure object: a hidden local whose fields are set from the captured variables.
    ET checkLambda(Expr& e) {
        std::size_t idx = static_cast<std::size_t>(std::stoul(e.text.substr(8)));
        if (!tu_ || idx >= tu_->lambdas.size() || !tu_->lambdas[idx].fn) {
            err(e.line, e.col, "bad lambda");
            return bad(e.line, e.col);
        }
        LambdaInfo& li = tu_->lambdas[idx];
        // [x = e]: the hidden variables get their values first, then the closure is made from them
        const bool hasInits = !li.inits.empty();
        std::unique_ptr<Expr> initCaps = initCaptures(li, e);
        if (hasInits && !initCaps) return bad(e.line, e.col);
        auto cls = prim(Type::Kind::Struct);
        cls->tag = li.tag;
        {
            Param pad;  // an empty closure still has size 1, as in g++
            pad.name = "__pad";
            pad.type = prim(Type::Kind::Char);
            cls->params.push_back(std::move(pad));
        }
        canonStructs()[li.tag] = cloneType(*cls);
        Decl& d = *li.fn;
        if (isGenericLambda(d)) {
            // (its function is made for each call's argument types: genericInstance)
            std::vector<std::pair<std::string, int>> used;
            genericCaptures(li, idx, used);
            closureFn_[li.tag] = d.name;
            return closureObject(e, li.tag, used, std::move(initCaps));
        }
        std::vector<TempInfo> savedTemps = std::move(temps_);
        temps_.clear();
        const Type* savedRet = ret_;
        const Type* savedMethod = method_;
        Decl* savedFn = curFn_;
        std::size_t savedBase = fnBase_;
        int savedLoops = loops_, savedSwitches = switches_;
        lamStack_.push_back(LamCtx{&li, fnBase_, scopes_.size(), {}});
        openLambdaFn(d);
        {
            // A lambda in a member function that captures this ([this], [&] or [=], used members
            // implicitly) reads the members through the captured this ([expr.prim.lambda.capture]/7).
            bool self = li.mode != 0;
            for (const auto& c : li.caps)
                if (c.first == "this") self = true;
            if (!self) method_ = nullptr;
        }
        loops_ = 0;
        switches_ = 0;
        // The body is checked once (its function is taken below), also when the lambda expression
        // is first met in a probe: the rewrites that a probe skips are made in it all the same
        // (quietBase_; a class result c ? T() : x kept no temporary and was not lowered). Its
        // messages stay quiet in a probe, as before.
        const int savedQuietBase = quietBase_;
        quietBase_ = quiet_;
        if (d.body) checkStmts(*d.body);
        quietBase_ = savedQuietBase;
        closeLambdaFn(d);
        std::vector<std::pair<std::string, int>> used = std::move(lamStack_.back().used);
        lamStack_.pop_back();
        ret_ = savedRet;
        method_ = savedMethod;
        curFn_ = savedFn;
        fnBase_ = savedBase;
        loops_ = savedLoops;
        switches_ = savedSwitches;
        temps_ = std::move(savedTemps);
        closureFn_[li.tag] = d.name;
        if (li.mode == 0 && li.caps.empty() && used.empty()) closureToPointer(li.tag, d, e);
        lambdaDecls_.push_back(std::move(li.fn));
        return closureObject(e, li.tag, used, std::move(initCaps));
    }
    // The closure object of a lambda expression e: a hidden local (or a class temporary, when it
    // owns a class object) whose fields are set from the captured variables.
    // The length of closure member 'field' when it is an array (a copy capture of one), else 0.
    std::size_t fieldIsArray(const std::string& tag, const std::string& field) {
        auto it = canonStructs().find(tag);
        if (it == canonStructs().end() || !it->second) return 0;
        for (const Param& f : it->second->params)
            if (f.name == field && f.type) return arrayCopyLen(*f.type);
        return 0;
    }
    // 'pre': the init-captures' assignments (initCaptures), run before the fields are set.
    ET closureObject(Expr& e, const std::string& tag, const std::vector<std::pair<std::string, int>>& used,
                     std::unique_ptr<Expr> pre = nullptr) {
        const bool owning = closureSpecials(tag, e);
        auto full = cloneType(*canonStructs()[tag]);
        // A closure that owns a class object (a copy capture of a class with a destructor or a copy
        // constructor) is a class temporary like T(args): destroyed after the full expression
        // unless it initializes an object ([class.temporary] p4), which then takes it over.
        std::string tmp = owning ? "__ct" + std::to_string(tempN_++) : newTemp(*full, e, false);
        std::unique_ptr<Expr> seq = std::move(pre);
        for (const auto& u : used) {
            auto field = mkE(Expr::Kind::Member, e);
            field->text = ".";
            field->kids.push_back(mkName(tmp, e));
            field->kids.push_back(mkName(u.first, e));
            std::unique_ptr<Expr> as;
            const std::string ftag = owning && u.second == 0 ? copiedClass(tag, u.first) : std::string();
            if (!ftag.empty()) {
                // the member is made by its copy constructor ([expr.prim.lambda.capture] p15)
                as = mkE(Expr::Kind::Call, e);
                as->kids.push_back(mkName("\x01" "cinit:" + ftag, e));
                as->kids.push_back(eUnary("&", std::move(field), e));
                as->kids.push_back(mkName(u.first, e));
            } else if (u.second == 0 && fieldIsArray(tag, u.first)) {
                // an array captured by copy: each element
                std::size_t n = fieldIsArray(tag, u.first);
                for (std::size_t i = 0; i < n; ++i) {
                    auto at = [&](std::unique_ptr<Expr> base) {
                        auto x = mkE(Expr::Kind::Index, e);
                        x->kids.push_back(std::move(base));
                        auto k = mkE(Expr::Kind::Int, e);
                        k->ival = i;
                        x->kids.push_back(std::move(k));
                        return x;
                    };
                    auto f2 = mkE(Expr::Kind::Member, e);
                    f2->text = ".";
                    f2->kids.push_back(mkName(tmp, e));
                    f2->kids.push_back(mkName(u.first, e));
                    auto one = eAssignNode(at(std::move(f2)), at(mkName(u.first, e)), e);
                    as = as ? eCommaNode(std::move(as), std::move(one), e) : std::move(one);
                }
            } else {
                auto val = u.second == 1 ? eUnary("&", mkName(u.first, e), e) : mkName(u.first, e);
                as = eAssignNode(std::move(field), std::move(val), e);
            }
            seq = seq ? eCommaNode(std::move(seq), std::move(as), e) : std::move(as);
        }
        e.kids.clear();
        if (owning) {
            if (!seq) seq = mkE(Expr::Kind::Int, e);
            e.kind = Expr::Kind::Comma;
            e.text = tmp;
            e.ival = 7;
            e.ty = std::move(full);
            e.kids.push_back(std::move(seq));
            e.kids.push_back(mkName(tmp, e));
            return checkExprBody(e);
        }
        if (!seq) {
            e.kind = Expr::Kind::Name;
            e.text = tmp;
            return checkExprBody(e);
        }
        e.kind = Expr::Kind::Comma;
        e.text.clear();
        e.ival = 0;
        e.kids.push_back(std::move(seq));
        e.kids.push_back(mkName(tmp, e));
        return checkExprBody(e);
    }  // hidden range-for pointers to an array: its length
    static bool isAuto(const Type* t) { return t && t->kind == Type::Kind::Struct && t->tag == "\x03" "auto"; }
    // A deduced return type: auto, or auto &, const auto & and auto && ([dcl.spec.auto.general] p3).
    static bool isAutoRet(const Type* t) {
        return isAuto(t) || (t && t->kind == Type::Kind::Reference && isAuto(t->inner.get()));
    }

    // decltype(e) in a type ([dcl.type.decltype] p1): a name or member access gives its declared
    // type; another lvalue gives a reference to its type, any other expression its type. The
    // expression is checked where the declaration is (its names are in scope). False on a bad e.
    // C::m naming a non-static data member of class C (C looked up from the current namespace
    // outward) when C::m is not an ordinary name (a static member, a namespace member): its type.
    const Type* qualifiedDataMember(const Expr& e) {
        if (e.kind != Expr::Kind::Name) return nullptr;
        const std::size_t cut = e.text.rfind("::");
        if (cut == std::string::npos || cut == 0) return nullptr;
        if (!lookup(e.text, e.line, e.col, true).bad) return nullptr;
        const std::string cls = e.text.substr(0, cut);
        const std::string mem = e.text.substr(cut + 2);
        for (std::string sc = inNs_;; sc = outerScope(sc)) {
            auto it = canonStructs().find(sc.empty() ? cls : sc + "::" + cls);
            if (it != canonStructs().end() && it->second) {
                for (const Param& f : it->second->params)
                    if (f.name == mem && f.mangled.empty() && f.type && f.type->kind != Type::Kind::Function)
                        return f.type.get();
                return nullptr;
            }
            if (sc.empty()) break;
        }
        // An alias declared in another namespace (using Table = decltype(Runtime::builtins); in
        // eng, used outside it): the one class of that name in any namespace.
        const Type* only = nullptr;
        for (const auto& cs : canonStructs()) {
            if (!cs.second || cs.first.size() <= cls.size() + 2 ||
                cs.first.compare(cs.first.size() - cls.size() - 2, std::string::npos, "::" + cls) != 0)
                continue;
            if (only) return nullptr;
            only = cs.second.get();
        }
        if (only)
            for (const Param& f : only->params)
                if (f.name == mem && f.mangled.empty() && f.type && f.type->kind != Type::Kind::Function)
                    return f.type.get();
        return nullptr;
    }
    bool resolveDecltype(std::unique_ptr<Type>& t) {
        if (!t) return true;
        if (t->kind == Type::Kind::Struct && t->tag.compare(0, 7, "\x03" "xform:") == 0) {
            // std::remove_pointer_t<decltype(e)> and its kin (the parser's useAliasTemplate): the
            // type of e, then the transformation ([meta.trans.ref], [meta.trans.ptr],
            // [meta.trans.cv], [meta.trans.other] for decay).
            const std::string op = t->tag.substr(7);
            const bool cnst = t->cnst;
            std::unique_ptr<Type> in = std::move(t->inner);
            if (!in || !resolveDecltype(in)) return false;
            if (op.compare(0, 7, "member:") == 0) {
                // L::A (the parser's lateMemberType): the member type A of the class L is
                // ([class.qual], [temp.res] p3).
                if (in->kind == Type::Kind::Reference && in->inner) in = std::move(in->inner);
                std::unique_ptr<Type> m;
                if (in->kind != Type::Kind::Struct || in->tag.empty() || !lateMemberLookup() ||
                    !lateMemberLookup()(in->tag + "::" + op.substr(7), m, nullptr) || !m)
                    return false;
                if (cnst) m->cnst = true;
                t = std::move(m);
                return true;
            }
            auto unref = [&] {
                if (in->kind == Type::Kind::Reference && in->inner) in = std::move(in->inner);
            };
            if (op == "remove_pointer_t") {
                if (in->kind == Type::Kind::Pointer && in->inner) in = std::move(in->inner);
            } else if (op == "remove_reference_t") {
                unref();
            } else if (op == "remove_cv_t" || op == "remove_const_t") {
                in->cnst = false;
            } else if (op == "remove_cvref_t") {
                unref();
                in->cnst = false;
            } else if (op == "decay_t") {
                unref();
                in->cnst = false;
                if (in->kind == Type::Kind::Array && in->inner) {
                    auto p = prim(Type::Kind::Pointer);
                    p->inner = std::move(in->inner);
                    in = std::move(p);
                } else if (in->kind == Type::Kind::Function) {
                    auto p = prim(Type::Kind::Pointer);
                    p->inner = std::move(in);
                    in = std::move(p);
                }
            }
            if (cnst) in->cnst = true;
            t = std::move(in);
            return true;
        }
        if (t->kind == Type::Kind::Struct && t->tag == "\x03" "decltype") {
            if (!t->bound) return false;
            if (const Type* m = qualifiedDataMember(*t->bound)) {
                // decltype(C::m) of a non-static data member: its declared type ([expr.prim.id] p3
                // allows the name in an unevaluated operand; [dcl.type.decltype] p1.3).
                bool cnst = t->cnst;
                t = cloneType(*m);
                if (cnst) t->cnst = true;
                return true;
            }
            bool named = t->bound->kind == Expr::Kind::Name || t->bound->kind == Expr::Kind::Member;
            // An unevaluated operand: a local of the function around a lambda is named, not
            // captured ([expr.prim.lambda.capture] p7, [basic.def.odr] p4): decltype(perChunk) in a
            // lambda that captures nothing (Core/Jobs.hpp).
            ++unevaluated_;
            ET a = checkExpr(*t->bound);
            --unevaluated_;
            if (a.bad || !a.type) return false;
            bool cnst = t->cnst;
            if (!named && a.lvalue && a.type->kind != Type::Kind::Reference) {
                auto r = prim(Type::Kind::Reference);
                r->inner = cloneType(*a.type);
                t = std::move(r);
            } else {
                t = cloneType(*a.type);
            }
            if (cnst) t->cnst = true;
            return true;
        }
        if (t->inner && !resolveDecltype(t->inner)) return false;
        for (Param& p : t->params)
            if (!resolveDecltype(p.type)) return false;
        return true;
    }
    static bool hasDecltype(const Type* t) {
        if (!t) return false;
        if (t->kind == Type::Kind::Struct && (t->tag == "\x03" "decltype" || t->tag.compare(0, 7, "\x03" "xform:") == 0))
            return true;
        if (hasDecltype(t->inner.get())) return true;
        for (const Param& p : t->params)
            if (hasDecltype(p.type.get())) return true;
        return false;
    }

    // auto x = e; auto &x = e; ([dcl.spec.auto]): the type of e, without references, arrays decayed.
    // A hidden range-for variable bound to a value that is not an lvalue holds it by value.
    bool deduceAuto(Decl& d) {
        bool ref = d.type->kind == Type::Kind::Reference && isAuto(d.type->inner.get());
        bool ptr = d.type->kind == Type::Kind::Pointer && isAuto(d.type->inner.get());  // auto *p = e;
        if (!ref && !ptr && !isAuto(d.type.get())) return false;
        if (!d.init) {
            err(d.line, d.col, "'auto' needs an initializer");
            d.type = prim(Type::Kind::Int);
            return true;
        }
        ET src = checkExpr(*d.init);
        if (src.bad || !src.type) {
            if (instDirty()) pendingAuto_.insert(d.name);
            d.type = prim(Type::Kind::Int);
            add(d.name, cloneType(*d.type), false, d.line, d.col);
            return true;
        }
        bool hidden = d.name.compare(0, 4, "__rg") == 0;
        if (hidden && src.type->kind == Type::Kind::Reference && src.type->inner &&
            src.type->inner->kind == Type::Kind::Array && src.type->inner->inner) {
            // an array captured by reference in a lambda ([&] { for (auto &v : box) .. })
            auto inner = cloneType(*src.type->inner);
            src.type = std::move(inner);
            src.lvalue = true;
        }
        if (hidden && src.type->kind == Type::Kind::Array && src.type->inner) {
            // The range is an array: hold a pointer to its first element and remember the length.
            rangeBound_[d.name] = src.type->bound && src.type->bound->kind == Expr::Kind::Int ? src.type->bound->ival : 0;
            d.type = ptrTo(cloneType(*src.type->inner));
            add(d.name, cloneType(*d.type), false, d.line, d.col);
            return true;
        }
        if (ref && src.lvalue) {
            auto r = prim(Type::Kind::Reference);
            r->inner = cloneType(*src.type);
            d.type = std::move(r);
        } else {
            const bool lv = src.lvalue || subobjectOfTemp(*d.init);
            ET v = decay(std::move(src));
            d.type = cloneType(*v.type);
            if (v.type->kind == Type::Kind::Struct && (needsDtor(*v.type) || hasUserCopy(*v.type))) {
                // auto x = e; for a class that copies or destroys ([dcl.init] p17.6): an object e
                // is copied by the copy constructor into a hidden object whose bytes become x (the
                // hidden one is not destroyed: x is); a temporary T(args) becomes x itself. x is
                // destroyed at the end of its block (the parser's "dtorauto").
                if (lv) {
                    std::string tmp = newTemp(*v.type, *d.init, false);
                    auto ctor = mkE(Expr::Kind::Call, *d.init);
                    ctor->kids.push_back(mkName("\x01" "ctor:" + v.type->tag, *d.init));
                    ctor->kids.push_back(eUnary("&", mkName(tmp, *d.init), *d.init));
                    ctor->kids.push_back(std::move(d.init));
                    Expr& at = *ctor;
                    d.init = eCommaNode(std::move(ctor), mkName(tmp, at), at);
                    checkExpr(*d.init);
                } else if (d.init->kind == Expr::Kind::Comma && d.init->ival == 9) {
                    consumed(*d.init);
                }
            }
        }
        add(d.name, cloneType(*d.type), false, d.line, d.col);
        return true;
    }

    // An integer constant expression made of literals, casts and operators.
    static bool evalInt(const Expr& e, std::int64_t& out) {
        if (e.kind == Expr::Kind::Int || e.kind == Expr::Kind::Char) {
            out = static_cast<std::int64_t>(e.ival);
            return true;
        }
        if (e.kind == Expr::Kind::Cast && !e.kids.empty() && e.kids[0]) return evalInt(*e.kids[0], out);
        if (e.kind == Expr::Kind::Unary && e.text == "-" && !e.kids.empty() && e.kids[0]) {
            if (!evalInt(*e.kids[0], out)) return false;
            out = -out;
            return true;
        }
        if (e.kind == Expr::Kind::Bin && e.kids.size() == 2 && e.kids[0] && e.kids[1]) {
            std::int64_t a = 0, b = 0;
            if (!evalInt(*e.kids[0], a) || !evalInt(*e.kids[1], b)) return false;
            if (e.text == "+") out = a + b;
            else if (e.text == "-") out = a - b;
            else if (e.text == "*") out = a * b;
            else if (e.text == "/" && b != 0) out = a / b;
            else if (e.text == "%" && b != 0) out = a % b;
            else if (e.text == "<<" && b >= 0 && b < 63) out = a << b;
            else if (e.text == ">>" && b >= 0 && b < 63) out = a >> b;
            else return false;
            return true;
        }
        return false;
    }
    // T a[N] with N a named constant (a static constexpr member, a const global): the length.
    void foldBound(Type& t) {
        if (t.kind != Type::Kind::Array || !t.bound) return;
        if (t.inner) foldBound(*t.inner);
        if (t.bound->kind == Expr::Kind::Int) return;
        ++quiet_;
        checkExpr(*t.bound);
        --quiet_;
        foldConstNames(*t.bound);
        std::int64_t n = 0;
        if (!evalInt(*t.bound, n) || n <= 0) return;
        auto lit = mkE(Expr::Kind::Int, *t.bound);
        lit->ival = static_cast<std::uint64_t>(n);
        t.bound = std::move(lit);
    }

    void checkVar(Decl& d) {
        if (!d.type) return;
        foldBound(*d.type);
        // A namespace-scope or static member variable N::C::x: its initializer looks up names in
        // N::C, then N ([basic.lookup.unqual]/13).
        std::string savedNs = inNs_;
        struct RestoreNs {
            std::string& ns;
            std::string saved;
            ~RestoreNs() { ns = saved; }
        } restoreNs{inNs_, savedNs};
        if (scopes_.size() == 1 && d.name.find("::") != std::string::npos) inNs_ = d.name.substr(0, d.name.rfind("::"));
        if (!d.vt.empty()) return;  // a vtable: already declared
        if (hasDecltype(d.type.get()) && !d.function && !resolveDecltype(d.type)) {
            err(d.line, d.col, "decltype of an expression that has no type");
            d.type = prim(Type::Kind::Int);
        }
        if (scopes_.size() == 1 && !d.init && d.name.compare(0, 4, "__sl") == 0 &&
            (isAuto(d.type.get()) || (d.type->kind == Type::Kind::Pointer && isAuto(d.type->inner.get())))) {
            // The global of "static auto x = e;" in a function: its type comes from e when the
            // function's "slauto:" placeholder is checked (the parser's addLocal).
            slAuto_[d.name] = &d;
            d.type = prim(Type::Kind::Int);
            add(d.name, cloneType(*d.type), false, d.line, d.col);
            return;
        }
        if (d.init && d.init->kind == Expr::Kind::Name && d.init->text.compare(0, 7, "\x01" "sbget:") == 0) bindingRef(d);
        if (deduceAuto(d)) return;
        if (d.type->kind == Type::Kind::Reference) {
            if (!d.init || !d.type->inner) {
                err(d.line, d.col, "a reference must be initialized");
            } else {
                // T &r = c ? x : v[i]; (a class's conditional is made an lvalue in checkExpr).
                if (d.type->inner->kind != Type::Kind::Struct) lvalueCond(d.init);
                if (materializeRef(d)) return;
                ET src = checkExpr(*d.init);
                if (!src.bad && !src.lvalue) err(d.line, d.col, "a reference must bind to an lvalue");
                if (!src.bad && src.type && !sameType(*d.type->inner, *src.type) && !derivedFrom(*src.type, *d.type->inner))
                    err(d.line, d.col, "cannot bind this reference");
                else if (!src.bad && toBaseSubobject(d.init, src.type.get(), d.type->inner.get()))
                    checkExpr(*d.init);
            }
            add(d.name, cloneType(*d.type), false, d.line, d.col);
            return;
        }
        if (d.type->kind == Type::Kind::Void ||
            (d.type->kind == Type::Kind::Array && d.type->inner && d.type->inner->kind == Type::Kind::Void)) {
            err(d.line, d.col, "variable has type void");
        }
        if (d.type->kind == Type::Kind::Array && d.type->unsized && d.type->inner && d.init &&
            ((d.init->kind == Expr::Kind::String && d.type->inner->kind == Type::Kind::Char) ||
             d.init->kind == Expr::Kind::Brace)) {
            // T a[] = {..} or char a[] = "..": the length is the initializer's ([dcl.array] p3), so
            // sizeof(a) is right where it is checked.
            auto b = mkE(Expr::Kind::Int, *d.init);
            b->ival = d.init->kind == Expr::Kind::String ? d.init->text.size() + 1 : d.init->kids.size();
            if (b->ival > 0) {
                d.type->bound = std::move(b);
                d.type->unsized = false;
            }
        }
        if (d.init && d.init->kind == Expr::Kind::Brace && d.init->ival == 11 && d.init->ty &&
            [&] {
                // (only a class whose members construct or destroy; a plain one, std::array<Cell, 6>
                // of a struct, stays a list: a constant initializer for a static)
                const Type* c = d.init->ty->kind == Type::Kind::Struct ? canonOf(d.init->ty.get()) : nullptr;
                return c && (c->needCtor || c->needDtor);
            }()) {
            // T x = {..} of an aggregate the parser left to the checker (brace elision, members
            // that construct): the temporary T{..}, as checkExpr makes it.
            auto want = cloneType(*d.init->ty);
            d.init->ty.reset();
            d.init->ival = 0;
            braceToTemp(*d.init, *want);
        }
        if (d.init && d.init->kind == Expr::Kind::Brace) {
            normalizeBrace(d.type.get(), *d.init);
            // Fn table[] = {[](int a) { .. }, f}: an element of a scalar array from a class object
            // goes through the class's conversion function, as in T x = obj;
            if (d.type->kind == Type::Kind::Array && d.type->inner && d.type->inner->kind != Type::Kind::Struct &&
                d.type->inner->kind != Type::Kind::Array)
                for (auto& k : d.init->kids)
                    if (k && k->kind != Expr::Kind::Brace) convertTo(*k, d.type->inner.get());
            checkBraceKids(*d.init);
            // const Row kRows[] = {{kVendor, 0x028E, Fam::A}}: a name of a namespace-scope constant
            // in a braced list at namespace scope is its value, as for a scalar initializer, so the
            // whole list stays a constant initializer ([basic.start.static] p2, [expr.const]).
            if (scopes_.size() == 1 && foldConstNames(*d.init)) checkBraceKids(*d.init);
            if (d.type->kind == Type::Kind::Array && d.type->inner && d.type->inner->kind == Type::Kind::Pointer)
                for (auto& k : d.init->kids)
                    if (k) constantClosurePointer(*k);
            if (scopes_.size() == 1 && d.type->kind == Type::Kind::Array && d.type->inner && scalar(*d.type->inner)) {
                bool all = true;
                for (const auto& k : d.init->kids)
                    if (k && !isConst(*k)) all = false;
                if (!all) dynamicInit(d);
            }
        } else if (d.init && d.init->kind == Expr::Kind::String && d.type->kind == Type::Kind::Array) {
            checkExpr(*d.init);
        } else if (d.init && scopes_.size() == 1 && scalar(*d.type) && holdsLambda(*d.init) && dynamicInit(d)) {
            // const bool g = [] { .. }(); at namespace scope: dynamic initialization, checked in the init
            // function (finishDynamicInits), where the lambda's closure object is a local of that function
            // ([expr.prim.lambda.closure] p2, [basic.start.dynamic]). Checked here, the closure became a
            // hidden local of no function ("not lowered").
        } else if (d.init && scopes_.size() == 1 && scalar(*d.type) && initMakesTemps(*d.init) && dynamicInit(d)) {
            // const bool g = (Register("js", [](..) {..}), true); and the like: an initializer that needs
            // a hidden object (a std::function made from a function, a string) is dynamic initialization
            // too, checked in the init function where that object can live.
        } else if (d.init) {
            if (d.type->kind != Type::Kind::Struct) {
                convertTo(*d.init, d.type.get());
            } else if (!d.type->tag.empty()) {
                // T x = obj; with obj of another class that converts to T by a (non-explicit)
                // conversion function and no converting constructor of T takes it
                // ([dcl.init] p17.6.3, [over.match.copy] p1.2).
                ++quiet_;
                ET probe = decay(checkExpr(*d.init));
                --quiet_;
                if (!probe.bad && probe.type && probe.type->kind == Type::Kind::Struct && !sameType(*probe.type, *d.type) &&
                    !derivedFrom(*probe.type, *d.type) && conversionFnTo(*probe.type, *d.type) &&
                    !hasConvertingCtor(*d.type, *probe.type)) {
                    d.init->checked.reset();
                    convertIfNeeded(*d.init, d.type.get(), Conv::Implicit);
                }
            }
            ET src = decay(checkExpr(*d.init));
            if (d.init->kind == Expr::Kind::Comma && d.init->ival == 9) {
                consumed(*d.init);  // T x = T(args): built in place, the temporary is not destroyed
            }
            if (!src.bad && scopes_.size() == 1 && !isConst(*d.init) && foldConstNames(*d.init)) {
                // N::b = N::a / 2 with a a const global of constant value: put the value in.
                src = decay(checkExpr(*d.init));
            }
            if (!src.bad && canAssign(*d.type, src) && toBaseSubobject(d.init, src.type.get(), d.type.get()))
                src = decay(checkExpr(*d.init));
            if (!src.bad && !canAssign(*d.type, src)) err(d.line, d.col, "cannot assign this value");
            else if (!src.bad && scopes_.size() == 1 && !isConst(*d.init) && !dynamicInit(d))
                err(d.line, d.col, "initializer is not a constant");
            if (!src.bad && d.init && scopes_.size() == 1 && isConst(*d.init) && isScalarConst(*d.type) &&
                (d.type->cnst || d.name.find("::") != std::string::npos))
                constInits_[d.name] = cloneExpr(*d.init);
        }
        add(d.name, cloneType(*d.type), false, d.line, d.col);
        if (scopes_.size() > 1 && d.init && d.type->cnst && scalar(*d.type) && d.init->kind != Expr::Kind::Brace &&
            isConst(*d.init))
            scopes_.back()[d.name].constInit = d.init.get();
    }

    // Dynamic initialization ([basic.start.dynamic], [basic.start.static] p2): a variable of
    // static storage duration whose initializer is not a constant expression here (a call of a
    // constexpr function, constexpr uint32_t kGlyf = TagOf("glyf"); a global read at run time) is
    // zero first and gets its value before main, in the order of the definitions, ahead of the
    // unit's objects with constructors (__okay_init_0<unit>, run before __okay_init_<unit>). A
    // scalar, or an array of scalars from a flat braced list (a[i] = e for each element). The
    // statements are checked in the init function (finishDynamicInits).
    bool dynamicInit(Decl& d) {
        if (!d.init || !d.type || d.isExtern || d.function) return false;
        // C has no dynamic initialization (ISO C 6.7.9 p4: a constant expression); a declaration
        // with no file is read as C, as the messages are.
        if (d.file.empty() || (d.file.size() >= 2 && d.file.compare(d.file.size() - 2, 2, ".c") == 0)) return false;
        Expr& at = *d.init;
        if (d.type->kind == Type::Kind::Array) {
            if (d.init->kind != Expr::Kind::Brace || !d.type->inner || !scalar(*d.type->inner)) return false;
            for (const auto& k : d.init->kids)
                if (!k || k->kind == Expr::Kind::Brace) return false;
            std::uint64_t i = 0;
            for (auto& k : d.init->kids) {
                auto idx = mkE(Expr::Kind::Index, at);
                idx->kids.push_back(mkName(d.name, at));
                auto n = mkE(Expr::Kind::Int, at);
                n->ival = i++;
                idx->kids.push_back(std::move(n));
                dynInits_.push_back(eAssignNode(std::move(idx), std::move(k), at));
                dynInitNs_.push_back(nsOfDecl(d));
            }
        } else if (scalar(*d.type)) {
            dynInits_.push_back(eAssignNode(mkName(d.name, at), std::move(d.init), at));
            dynInitNs_.push_back(nsOfDecl(d));
        } else {
            return false;
        }
        d.init.reset();
        return true;
    }
    std::vector<std::unique_ptr<Expr>> dynInits_;
    // Whether checking e at namespace scope would make hidden objects (temporaries): a quiet check of a
    // copy, whose hidden objects are then dropped.
    bool initMakesTemps(const Expr& e) {
        auto probe = cloneExpr(e);
        const int n0 = tempN_;
        const std::size_t t0 = temps_.size();
        ++quiet_;
        checkExpr(*probe);
        --quiet_;
        const bool made = tempN_ != n0;
        if (temps_.size() > t0) temps_.erase(temps_.begin() + static_cast<std::ptrdiff_t>(t0), temps_.end());
        return made;
    }
    // The namespace a namespace-scope declaration is in (its qualified name's prefix).
    static std::string nsOfDecl(const Decl& d) {
        std::size_t cut = d.name.rfind("::");
        return cut == std::string::npos ? std::string() : d.name.substr(0, cut);
    }
    std::vector<std::string> dynInitNs_;  // the namespace of each of dynInits_, where its names are looked up
    void finishDynamicInits(Tu& tu) {
        // One function per run of initializers in one namespace: the function is named in that namespace,
        // so the initializers' names are looked up from there ([basic.lookup.unqual] p3, [basic.start.dynamic]);
        // its symbol stays __okay_init_0<unit>[_n], which the linker runs before __okay_init_<unit>.
        std::size_t i = 0;
        while (i < dynInits_.size()) {
            const std::string ns = i < dynInitNs_.size() ? dynInitNs_[i] : std::string();
            Expr at;
            at.line = dynInits_[i]->line;
            at.col = dynInits_[i]->col;
            at.file = dynInits_[i]->file;
            auto fd = std::make_unique<Decl>();
            const std::string sym =
                "__okay_init_0" + tu.unitSfx + (dynInitFns_.empty() ? std::string() : "_" + std::to_string(dynInitFns_.size()));
            fd->name = ns.empty() ? sym : ns + "::" + sym;
            fd->asmName = sym;
            fd->function = true;
            fd->line = at.line;
            fd->col = at.col;
            fd->file = at.file;
            fd->type = prim(Type::Kind::Function);
            fd->type->inner = prim(Type::Kind::Void);
            fd->body = std::make_unique<Stmt>();
            fd->body->kind = Stmt::Kind::Block;
            fd->body->line = at.line;
            fd->body->col = at.col;
            fd->body->file = at.file;
            for (; i < dynInits_.size() && (i < dynInitNs_.size() ? dynInitNs_[i] : std::string()) == ns; ++i) {
                auto& x = dynInits_[i];
                auto st = std::make_unique<Stmt>();
                st->kind = Stmt::Kind::Expr;
                st->line = x->line;
                st->col = x->col;
                st->file = x->file;
                st->expr = std::move(x);
                fd->body->stmts.push_back(std::move(st));
            }
            addFunction(*fd);
            fd->asmName = sym;
            checkFunctionNow(*fd);
            dynInitFns_.push_back(std::move(fd));
        }
        dynInits_.clear();
        dynInitNs_.clear();
    }
    // The init functions made above, put into the unit once the members they use have been checked.
    std::vector<std::unique_ptr<Decl>> dynInitFns_;
    void placeDynamicInits(Tu& tu) {
        for (auto& fd : dynInitFns_) {
            // before the unit's own __okay_init_ (in the object's symbol order and by name)
            std::size_t at0 = tu.decls.size();
            for (std::size_t k = 0; k < tu.decls.size(); ++k)
                if (tu.decls[k] && tu.decls[k]->name == "__okay_init_" + tu.unitSfx) at0 = k;
            tu.decls.insert(tu.decls.begin() + static_cast<std::ptrdiff_t>(at0), std::move(fd));
        }
        dynInitFns_.clear();
    }

    void checkFunction(Decl& d) {
        if (!d.type) return;
        if (hasDecltype(d.type->inner.get())) {
            // auto f(T a) -> decltype(a + 1): the parameters are in scope for the return type.
            scopes_.emplace_back();
            for (const Param& p : d.type->params)
                if (!p.name.empty() && p.type) add(p.name, cloneType(*p.type), false, d.line, d.col);
            if (!resolveDecltype(d.type->inner)) {
                err(d.line, d.col, "decltype of an expression that has no type");
                d.type->inner = prim(Type::Kind::Int);
            }
            scopes_.pop_back();
        }
        add(d.name, cloneType(*d.type), true, d.line, d.col);
        if (!d.body) return;
        scopes_.emplace_back();
        const Type* saved = ret_;
        const Type* savedMethod = method_;
        std::string savedNs = inNs_;
        Decl* savedFn = curFn_;
        std::size_t savedBase = fnBase_;
        curFn_ = &d;
        fnBase_ = scopes_.size() - 1;
        ret_ = d.type->inner.get();
        method_ = nullptr;
        inNs_.clear();
        {
            std::size_t cut = d.name.rfind("::");
            if (cut != std::string::npos) inNs_ = d.name.substr(0, cut);
        }
        // Inside a member function, names are looked up in the class, then in the namespaces
        // around it ([basic.lookup.unqual]): the class tag is the scope.
        if (!d.methodTag.empty()) inNs_ = d.methodTag;
        else if (inNs_.empty()) inNs_ = outerScope(d.name);  // a function template instance
        if (!d.methodTag.empty() && !d.staticMember) {
            auto it = canonStructs().find(d.methodTag);
            if (it != canonStructs().end()) method_ = it->second.get();
        }
        for (const Param& p : d.type->params) {
            if (p.name.empty() || !p.type) continue;
            add(p.name, cloneType(*p.type), false, d.line, d.col);
        }
        if (d.body->kind == Stmt::Kind::Block) {
            checkStmts(*d.body);
        } else {
            checkStmt(*d.body);
        }
        if (isAuto(d.type->inner.get())) d.type->inner = prim(Type::Kind::Void);
        ret_ = saved;
        method_ = savedMethod;
        inNs_ = savedNs;
        curFn_ = savedFn;
        fnBase_ = savedBase;
        scopes_.pop_back();
    }

    // ---- Deduced return types of functions that take a lambda ----
    std::map<std::string, Decl*> deferredAuto_;
    // Every closure class fn takes has its call operator: its lambda has been checked (or it is a
    // generic lambda, whose instances are made at each call).
    bool closuresReady(const Type& fn) {
        for (const Param& p : fn.params) {
            const Type* t = p.type.get();
            while (t && (t->kind == Type::Kind::Reference || t->kind == Type::Kind::Pointer) && t->inner) t = t->inner.get();
            if (!t || t->kind != Type::Kind::Struct || t->tag.compare(0, 10, "__closure_") != 0) continue;
            if (generic_.count(t->tag)) continue;
            const Type* c = canonOf(t);
            bool call = false;
            if (c)
                for (const Param& f : c->params)
                    if (f.name == "operator()" && !f.mangled.empty()) call = true;
            if (!call) return false;
        }
        return true;
    }
    static bool takesClosure(const Type& fn) {
        for (const Param& p : fn.params) {
            const Type* t = p.type.get();
            while (t && (t->kind == Type::Kind::Reference || t->kind == Type::Kind::Pointer) && t->inner) t = t->inner.get();
            if (t && t->kind == Type::Kind::Struct && t->tag.compare(0, 10, "__closure_") == 0) return true;
        }
        return false;
    }
    // Check function d now, in the middle of another one: only the file scope is seen from it.
    void checkFunctionNow(Decl& d) {
        inFileScope([&] { checkFunction(d); });
    }
    // Run body with only the file scope seen (no locals, temporaries, lambdas or loops of the function
    // being checked), then give those back.
    template <class F>
    void inFileScope(F&& body) {
        std::vector<std::map<std::string, Sym>> outer(std::make_move_iterator(scopes_.begin() + 1),
                                                      std::make_move_iterator(scopes_.end()));
        scopes_.resize(1);
        std::vector<TempInfo> savedTemps = std::move(temps_);
        temps_.clear();
        std::vector<LamCtx> savedLam = std::move(lamStack_);
        lamStack_.clear();
        std::vector<std::string> savedUsing = std::move(blockUsing_);
        blockUsing_.clear();
        const int savedLoops = loops_, savedSwitches = switches_, savedQuiet = quiet_, savedBase = quietBase_;
        loops_ = switches_ = quiet_ = quietBase_ = 0;
        body();
        blockUsing_ = std::move(savedUsing);
        loops_ = savedLoops;
        switches_ = savedSwitches;
        quiet_ = savedQuiet;
        quietBase_ = savedBase;
        lamStack_ = std::move(savedLam);
        temps_ = std::move(savedTemps);
        for (auto& sc : outer) scopes_.push_back(std::move(sc));
    }

    // return e; with a class result: copy-construct an object the function does not own, convert
    // with a converting constructor, and keep a returned temporary alive as the result object.
    void classReturn(Stmt& s, ET& v) {
        if (!v.bad && v.type && v.type->kind == Type::Kind::Struct && ret_->kind == Type::Kind::Struct &&
            hasUserCopy(*v.type) && sameType(*canonOf(ret_), *canonOf(v.type.get())) &&
            (v.lvalue || subobjectOfTemp(*s.expr)) && !ownLocal(*s.expr)) {
            // return m; of an object the function does not own (a member, *this, a parameter,
            // a global, a reference): the result is copy-constructed from it ([stmt.return]
            // p2, [class.copy.ctor]). It was copied bytewise, so the caller's string shared
            // the member's buffer and read it after it was freed.
            std::string tmp = newTemp(*v.type, *s.expr, false);
            auto ctor = mkE(Expr::Kind::Call, *s.expr);
            ctor->kids.push_back(mkName("\x01" "ctor:" + v.type->tag, *s.expr));
            ctor->kids.push_back(eUnary("&", mkName(tmp, *s.expr), *s.expr));
            bool byValueParam = false;
            if (s.expr->kind == Expr::Kind::Name && curFn_ && curFn_->type && scopeOf(s.expr->text) > 0)
                for (const Param& prm : curFn_->type->params)
                    if (prm.name == s.expr->text && prm.type && prm.type->kind == Type::Kind::Struct) byValueParam = true;
            if (byValueParam) {
                // return p; of a parameter taken by value: an rvalue for the constructor
                // ([class.copy.elision] p3), so a std::unique_ptr parameter is moved out.
                Expr& at0 = *s.expr;
                auto xv = eUnary("*", eUnary("&", std::move(s.expr), at0), at0);
                xv->ival = 5;
                s.expr = std::move(xv);
            }
            ctor->kids.push_back(std::move(s.expr));
            Expr& at = *ctor;
            s.expr = eCommaNode(std::move(ctor), mkName(tmp, at), at);
            v = decay(checkExpr(*s.expr));
        }
        if (!v.bad && v.type && ret_->kind == Type::Kind::Struct && !canAssign(*ret_, v) &&
            convertingTemp(*s.expr, *v.type, *ret_)) {
            // return d; for a class with a converting constructor ([stmt.return] p2, copy-initialization).
            v = decay(checkExpr(*s.expr));
        }
        if (s.expr->kind == Expr::Kind::Comma && s.expr->ival == 9) {
            consumed(*s.expr);  // returned: it is the result object
        }
    }

    // Whether ordinary unqualified lookup finds 'n' here: a local, a member of the class whose
    // function this is, or a name of this scope or an enclosing one.
    bool visibleName(const std::string& n) {
        if (scopeOf(n) >= 0 || overloads_.count(n)) return true;
        if (method_)
            if (const Type* st = canonOf(method_))
                for (const Param& f : st->params)
                    if (f.name == n) return true;
        for (std::string sc = inNs_; !sc.empty(); sc = outerScope(sc))
            if (scopes_.front().count(sc + "::" + n) || overloads_.count(sc + "::" + n)) return true;
        return false;
    }
    // f(args) where ordinary lookup finds no f: f in the namespaces of the arguments' classes
    // ([basic.lookup.argdep] p2-p3), which is also how a friend defined in a class is found.
    void argumentDependent(Expr& call) {
        Expr& c0 = *call.kids[0];
        const std::string& n = c0.text;
        if (n.empty() || n[0] == '\x01' || n.find("::") != std::string::npos || visibleName(n)) return;
        for (std::size_t i = 1; i < call.kids.size(); ++i) {
            if (!call.kids[i]) continue;
            // The argument's type from a copy; only plain operands (v, &v, p->m, a[i]) are read
            // this way, as a copy of one that makes a temporary would declare it twice.
            const Expr* ak = call.kids[i].get();
            if (ak->kind == Expr::Kind::Unary && ak->text == "&" && !ak->kids.empty() && ak->kids[0]) ak = ak->kids[0].get();
            if (!simpleOperand(*ak)) continue;
            ++quiet_;
            auto probe = cloneExpr(*call.kids[i]);
            ET a = checkExpr(*probe);
            --quiet_;
            const Type* t = a.type.get();
            while (t && (t->kind == Type::Kind::Pointer || t->kind == Type::Kind::Reference || t->kind == Type::Kind::Array) &&
                   t->inner)
                t = t->inner.get();
            if (!t || (t->kind != Type::Kind::Struct && t->kind != Type::Kind::Union) || t->tag.empty()) continue;
            for (std::string sc = outerScope(t->tag); !sc.empty(); sc = outerScope(sc)) {
                std::string q = sc + "::" + n;
                if (scopes_.front().count(q) || overloads_.count(q)) {
                    c0.text = q;
                    return;
                }
                if (canonStructs().count(sc)) continue;  // a class around the class: go on outward
                break;  // only the innermost namespace is associated
            }
        }
    }

    void checkCond(Expr& e) {
        convertIfNeeded(e, nullptr, Conv::ToBool);
        ET c = decay(checkExpr(e));
        if (!c.bad && c.type && !scalar(*c.type)) err(e.line, e.col, "condition is not a scalar");
    }

    // A single statement that is the body of if, while or for becomes a block, so that hidden
    // temporaries made inside it are destroyed inside it.
    static void blockify(std::unique_ptr<Stmt>& body) {
        if (!body || body->kind == Stmt::Kind::Block) return;
        auto blk = std::make_unique<Stmt>();
        blk->kind = Stmt::Kind::Block;
        blk->line = body->line;
        blk->col = body->col;
        blk->file = body->file;
        blk->stmts.push_back(std::move(body));
        body = std::move(blk);
    }

    // Declarations of the hidden locals and their flags (the flag starts at 0).
    void declareTemps(std::vector<std::unique_ptr<Stmt>>& out, std::vector<TempInfo>& temps) {
        for (TempInfo& t : temps) {
            if (t.type) {
                auto d = std::make_unique<Decl>();
                d->name = t.name;
                d->line = t.pos.line;
                d->col = t.pos.col;
                d->file = t.pos.file;
                d->type = std::move(t.type);
                d->isStatic = t.isStatic;
                auto ds = std::make_unique<Stmt>();
                ds->kind = Stmt::Kind::Decl;
                ds->line = d->line;
                ds->col = d->col;
                ds->decl = std::move(d);
                out.push_back(std::move(ds));
            }
            if (!t.rec.empty()) {
                auto d = std::make_unique<Decl>();
                d->name = t.rec;
                d->line = t.pos.line;
                d->col = t.pos.col;
                d->file = t.pos.file;
                auto arr = std::make_unique<Type>();
                arr->kind = Type::Kind::Array;
                arr->inner = prim(Type::Kind::Long);
                arr->bound = std::make_unique<Expr>();
                arr->bound->kind = Expr::Kind::Int;
                arr->bound->ival = 14;
                d->type = std::move(arr);
                auto ds = std::make_unique<Stmt>();
                ds->kind = Stmt::Kind::Decl;
                ds->line = d->line;
                ds->col = d->col;
                ds->decl = std::move(d);
                out.push_back(std::move(ds));
            }
            if (!t.flag.empty()) {
                auto d = std::make_unique<Decl>();
                d->name = t.flag;
                d->line = t.pos.line;
                d->col = t.pos.col;
                d->file = t.pos.file;
                d->type = std::make_unique<Type>();
                d->init = std::make_unique<Expr>();
                d->init->kind = Expr::Kind::Int;
                d->init->ival = 0;
                auto ds = std::make_unique<Stmt>();
                ds->kind = Stmt::Kind::Decl;
                ds->line = d->line;
                ds->col = d->col;
                ds->decl = std::move(d);
                out.push_back(std::move(ds));
            }
        }
    }
    // "if (flag) dtor(&tmp);" for each temporary that has a destructor, latest first.
    std::vector<std::unique_ptr<Stmt>> dtorStmts(std::vector<TempInfo>& temps, int line, int col,
                                                 const std::string& file) {
        std::vector<std::unique_ptr<Stmt>> dtors;
        for (std::size_t i = temps.size(); i-- > 0;) {
            if (temps[i].tag.empty()) continue;
            auto it = canonStructs().find(temps[i].tag);
            const Param* dp = it == canonStructs().end() ? nullptr : findSpecial(it->second.get(), "<dtor>");
            if (!dp) continue;
            Expr at;
            at.line = line;
            at.col = col;
            at.file = file;
            auto call = mkE(Expr::Kind::Call, at);
            call->kids.push_back(mkName(dp->mangled, at));
            call->kids.push_back(eUnary("&", mkName(temps[i].name, at), at));
            auto es = std::make_unique<Stmt>();
            es->kind = Stmt::Kind::Expr;
            es->line = line;
            es->col = col;
            es->file = file;
            es->expr = std::move(call);
            std::unique_ptr<Stmt> last = std::move(es);
            if (!temps[i].rec.empty()) {
                auto blk2 = std::make_unique<Stmt>();
                blk2->kind = Stmt::Kind::Block;
                blk2->line = line;
                blk2->col = col;
                blk2->file = file;
                blk2->stmts.push_back(std::move(last));
                auto popCall = mkE(Expr::Kind::Call, at);
                popCall->kids.push_back(mkName("__okay_eh_pop", at));
                auto ps = std::make_unique<Stmt>();
                ps->kind = Stmt::Kind::Expr;
                ps->line = line;
                ps->col = col;
                ps->file = file;
                ps->expr = std::move(popCall);
                blk2->stmts.push_back(std::move(ps));
                last = std::move(blk2);
            }
            if (!temps[i].flag.empty()) {
                auto g = std::make_unique<Stmt>();
                g->kind = Stmt::Kind::If;
                g->line = line;
                g->col = col;
                g->file = file;
                g->expr = mkName(temps[i].flag, at);
                g->thenS = std::move(last);
                last = std::move(g);
            }
            checkStmt(*last);
            dtors.push_back(std::move(last));
        }
        return dtors;
    }

    // Puts the hidden locals' declarations before 'st' and the destructor calls after it (before
    // a return, with the returned value kept in another hidden local).
    void flushTemps(std::vector<std::unique_ptr<Stmt>>& out, std::unique_ptr<Stmt> st, std::vector<TempInfo>& temps) {
        declareTemps(out, temps);
        std::vector<std::unique_ptr<Stmt>> dtors = dtorStmts(temps, st->line, st->col, st->file);
        if (dtors.empty()) {
            out.push_back(std::move(st));
            return;
        }
        if (st->kind == Stmt::Kind::Return && st->expr && ret_ && ret_->kind != Type::Kind::Void &&
            ret_->kind != Type::Kind::Reference) {
            // return e; the value is computed, then the temporaries die, then the function returns.
            std::string rv = "__crv" + std::to_string(tempN_++);
            auto d = std::make_unique<Decl>();
            d->name = rv;
            d->line = st->line;
            d->col = st->col;
            d->file = st->file;
            d->type = cloneType(*ret_);
            d->init = std::move(st->expr);
            add(rv, cloneType(*ret_), false, st->line, st->col);
            auto ds = std::make_unique<Stmt>();
            ds->kind = Stmt::Kind::Decl;
            ds->line = st->line;
            ds->col = st->col;
            ds->decl = std::move(d);
            out.push_back(std::move(ds));
            for (auto& dt : dtors) out.push_back(std::move(dt));
            Expr at;
            at.line = st->line;
            at.col = st->col;
            at.file = st->file;
            st->expr = mkName(rv, at);
            st->expr->checked = cloneType(*ret_);
            out.push_back(std::move(st));
            return;
        }
        out.push_back(std::move(st));
        for (auto& dt : dtors) out.push_back(std::move(dt));
    }

    // The namespaces of the using-directives in force ([namespace.udir] p2), nearest first: those
    // of the enclosing blocks, innermost first (the parser's "usingns:" statements, blockUsing_,
    // ended with their block; their names count as declared in a nearer namespace), then those at
    // namespace scope (the parser's list).
    // (A copy: a lookup made while one list is walked may ask again.)
    std::vector<std::string> blockUsing_;
    std::vector<std::string> usingList() const {
        if (!tu_) return {};
        std::vector<std::string> all(blockUsing_.rbegin(), blockUsing_.rend());
        // (in a function, only the directives written before it, Decl::usingAt)
        std::size_t n = tu_->usingNs.size();
        if (curFn_ && curFn_->usingAt >= 0 && static_cast<std::size_t>(curFn_->usingAt) < n)
            n = static_cast<std::size_t>(curFn_->usingAt);
        for (std::size_t k = 0; k < n; ++k)
            if (std::find(all.begin(), all.end(), tu_->usingNs[k]) == all.end()) all.push_back(tu_->usingNs[k]);
        return all;
    }
    // The statements of a block, in the scope the caller opened. Its using-directives end with it.
    void checkStmts(Stmt& block) {
        std::vector<std::unique_ptr<Stmt>> out;
        const std::size_t usingMark = blockUsing_.size();
        for (auto& st : block.stmts) {
            if (!st) continue;
            if (st->kind == Stmt::Kind::Expr && st->expr && st->expr->kind == Expr::Kind::Name &&
                st->expr->text.compare(0, 9, "\x01" "usingns:") == 0) {
                blockUsing_.push_back(st->expr->text.substr(9));
                st->kind = Stmt::Kind::Empty;
                st->expr.reset();
                out.push_back(std::move(st));
                continue;
            }
            std::vector<TempInfo> outer = std::move(temps_);
            temps_.clear();
            checkStmt(*st);
            std::vector<TempInfo> mine = std::move(temps_);
            temps_ = std::move(outer);
            if (mine.empty()) {
                out.push_back(std::move(st));
                continue;
            }
            flushTemps(out, std::move(st), mine);
        }
        block.stmts = std::move(out);
        blockUsing_.resize(usingMark);
    }

    std::set<std::string> voidRv_;  // hidden return values (__rvN) of a void call: dropped
    int stmtLine_ = 0;  // the line of the statement being checked (for OKDBG messages)
    // A condition with temporaries, before its statement: the temporaries declared, T cv = cond;
    // (s.expr moves into it) and their destructors ([stmt.select] p2, [class.temporary] p4).
    std::vector<std::unique_ptr<Stmt>> condPrelude(Stmt& s, std::vector<TempInfo>& condTemps, const std::string& cv,
                                                   std::unique_ptr<Type> type) {
        std::vector<std::unique_ptr<Stmt>> parts;
        declareTemps(parts, condTemps);
        auto d = std::make_unique<Decl>();
        d->name = cv;
        d->line = s.line;
        d->col = s.col;
        d->file = s.file;
        d->type = std::move(type);
        d->init = std::move(s.expr);
        auto ds = std::make_unique<Stmt>();
        ds->kind = Stmt::Kind::Decl;
        ds->line = s.line;
        ds->col = s.col;
        ds->decl = std::move(d);
        parts.push_back(std::move(ds));
        for (auto& dt : dtorStmts(condTemps, s.line, s.col, s.file)) parts.push_back(std::move(dt));
        return parts;
    }
    // The cases of a switch, in order: one default at most, integer case values, each body.
    void checkCases(std::vector<std::unique_ptr<Stmt>>& cases) {
        bool sawDef = false;
        for (auto& cs : cases) {
            if (!cs || cs->kind != Stmt::Kind::Case) continue;
            if (!cs->expr) {
                if (sawDef) err(cs->line, cs->col, "more than one default");
                sawDef = true;
            } else {
                ET v = checkExpr(*cs->expr);
                if (!v.bad && (!v.type || !isIntish(*v.type))) err(cs->line, cs->col, "case value is not an integer");
            }
            if (cs->body) checkStmt(*cs->body);
        }
    }
    void checkStmt(Stmt& s) {
        stmtLine_ = s.line;
        // Kept results (memo_) are only for the statement being checked.
        if (s.kind != Stmt::Kind::Block) {
            memo_.clear();
        }
        if (!s.file.empty()) file_ = s.file;
        switch (s.kind) {
        case Stmt::Kind::Block: {
            scopes_.emplace_back();
            checkStmts(s);
            scopes_.pop_back();
            break;
        }
        case Stmt::Kind::Empty:
            break;
        case Stmt::Kind::Expr:
            if (s.expr) checkExpr(*s.expr);
            break;
        case Stmt::Kind::Return:
            if (!ret_) {
                err(s.line, s.col, "return outside a function");
                break;
            }
            if (s.expr && s.expr->kind == Expr::Kind::Name && voidRv_.count(s.expr->text)) s.expr.reset();
            if (ret_->kind == Type::Kind::Reference && isAuto(ret_->inner.get()) && curFn_ && curFn_->type && s.expr) {
                // auto &f(), const auto &, auto && ([dcl.type.auto.deduct] p4: deduced as for a
                // reference variable): T& of the returned lvalue's type, const when either is; an
                // rvalue for auto && gives T&&. Then checked as a written reference return type.
                ++quiet_;
                ET raw = checkExpr(*s.expr);
                --quiet_;
                if (!raw.bad && raw.type) {
                    const Type* vt = raw.type.get();
                    if (vt->kind == Type::Kind::Reference && vt->inner) vt = vt->inner.get();
                    auto r = prim(Type::Kind::Reference);
                    r->rref = ret_->rref && (!raw.lvalue || raw.xvalue);
                    r->inner = cloneType(*vt);
                    r->inner->cnst = vt->cnst || ret_->inner->cnst;
                    curFn_->type->inner = std::move(r);
                    ret_ = curFn_->type->inner.get();
                    if (scopes_.front().count(curFn_->name))
                        scopes_.front()[curFn_->name].type = cloneType(*curFn_->type);
                }
            }
            if (isAuto(ret_) && curFn_ && curFn_->type) {
                // A deduced return type ([dcl.spec.auto]): the type of the first return.
                ET v;
                bool keepRef = false;
                if (!s.expr) {
                    curFn_->type->inner = prim(Type::Kind::Void);
                } else {
                    const bool dauto = ret_->variadic;
                    ET raw;
                    if (dauto) raw = checkExpr(*s.expr);
                    // decltype(auto) ([dcl.type.auto.deduct] p5, [dcl.type.decltype] p1): an lvalue
                    // that is not a plain name or member access (a call returning T&: *call)
                    // gives T&, an xvalue T&&.
                    if (dauto && !raw.bad && raw.type && raw.lvalue && raw.type->kind != Type::Kind::Function &&
                        raw.type->kind != Type::Kind::Array && s.expr->kind != Expr::Kind::Name &&
                        s.expr->kind != Expr::Kind::Member) {
                        auto r = prim(Type::Kind::Reference);
                        r->rref = raw.xvalue;
                        r->inner = cloneType(*raw.type);
                        curFn_->type->inner = std::move(r);
                        keepRef = true;
                    } else {
                        v = decay(dauto ? std::move(raw) : checkExpr(*s.expr));
                        curFn_->type->inner = v.type ? cloneType(*v.type) : prim(Type::Kind::Int);
                        // Not known in this round (a template instance asked for just now): a call
                        // of this function has no type until the file is read again, so nothing is
                        // deduced from the int put in its place (a lambda returning make_tuple(..)).
                        if (v.bad && instDirty()) pendingAuto_.insert(curFn_->name);
                    }
                }
                ret_ = curFn_->type->inner.get();
                if (scopes_.front().count(curFn_->name))
                    scopes_.front()[curFn_->name].type = cloneType(*curFn_->type);
                if (keepRef) break;  // (the expression was checked above, an lvalue)
                // A class result is built as with a written return type (auto f() { return
                // std::string("tag"); } destroyed the temporary it returned: an empty string).
                if (s.expr && ret_->kind == Type::Kind::Struct) classReturn(s, v);
                break;
            }
            if (ret_->kind == Type::Kind::Void) {
                // return f(); of a void expression in a void function ([stmt.return] p2).
                if (s.expr) {
                    ET v = checkExpr(*s.expr);
                    if (!v.bad && (!v.type || v.type->kind != Type::Kind::Void))
                        err(s.line, s.col, "return type does not match");
                }
            } else if (!s.expr) {
                err(s.line, s.col, "return type does not match");
            } else if (ret_->kind == Type::Kind::Reference && ret_->inner) {
                if (ret_->inner->kind != Type::Kind::Struct) lvalueCond(s.expr);
                ET v = checkExpr(*s.expr);
                if (!v.bad && (!v.lvalue || !v.type ||
                               (!sameType(*ret_->inner, *v.type) && !derivedFrom(*v.type, *ret_->inner))))
                    err(s.line, s.col, "return type does not match");
                else if (!v.bad && toBaseSubobject(s.expr, v.type.get(), ret_->inner.get()))
                    checkExpr(*s.expr);
            } else {
                if (ret_->kind != Type::Kind::Struct) convertTo(*s.expr, ret_);
                ET v = decay(checkExpr(*s.expr));
                classReturn(s, v);
                if (!v.bad && !canAssign(*ret_, v)) err(s.line, s.col, "return type does not match");
                else if (!v.bad && toBaseSubobject(s.expr, v.type.get(), ret_)) checkExpr(*s.expr);
            }
            break;
        case Stmt::Kind::If: {
            blockify(s.thenS);
            blockify(s.elseS);
            std::vector<TempInfo> outer = std::move(temps_);
            temps_.clear();
            if (s.expr) checkCond(*s.expr);
            std::vector<TempInfo> condTemps = std::move(temps_);
            temps_ = std::move(outer);
            if (s.thenS) checkStmt(*s.thenS);
            if (s.elseS) checkStmt(*s.elseS);
            if (!condTemps.empty() && s.expr) {
                // The condition's temporaries die before either branch runs:
                // { decls; int c = cond; dtors; if (c) then else }.
                Expr at;
                at.line = s.line;
                at.col = s.col;
                at.file = s.file;
                auto inner = std::make_unique<Stmt>();
                inner->kind = Stmt::Kind::If;
                inner->line = s.line;
                inner->col = s.col;
                inner->file = s.file;
                std::string cv = "__cc" + std::to_string(tempN_++);
                inner->expr = mkName(cv, at);
                inner->expr->checked = prim(Type::Kind::Long);
                inner->thenS = std::move(s.thenS);
                inner->elseS = std::move(s.elseS);
                // (a long: wide enough for a pointer condition)
                std::vector<std::unique_ptr<Stmt>> parts = condPrelude(s, condTemps, cv, prim(Type::Kind::Long));
                parts.push_back(std::move(inner));
                s.kind = Stmt::Kind::Block;
                s.stmts = std::move(parts);
                s.expr.reset();
            }
            break;
        }
        case Stmt::Kind::While: {
            blockify(s.body);
            std::vector<TempInfo> outer = std::move(temps_);
            temps_.clear();
            if (s.expr) checkCond(*s.expr);
            std::vector<TempInfo> condTemps = std::move(temps_);
            temps_ = std::move(outer);
            ++loops_;
            if (s.body) checkStmt(*s.body);
            --loops_;
            if (!condTemps.empty() && s.expr && s.body) {
                // Temporaries of the condition live for one test: while (1) { decls; if (!cond) {
                // dtors; break; } dtors; body }.
                auto blk = std::make_unique<Stmt>();
                blk->kind = Stmt::Kind::Block;
                blk->line = s.line;
                blk->col = s.col;
                blk->file = s.file;
                declareTemps(blk->stmts, condTemps);
                Expr at;
                at.line = s.line;
                at.col = s.col;
                at.file = s.file;
                auto notc = eUnary("!", std::move(s.expr), at);
                notc->checked = prim(Type::Kind::Int);
                auto stop = std::make_unique<Stmt>();
                stop->kind = Stmt::Kind::If;
                stop->line = s.line;
                stop->col = s.col;
                stop->file = s.file;
                stop->expr = std::move(notc);
                auto exitBlk = std::make_unique<Stmt>();
                exitBlk->kind = Stmt::Kind::Block;
                exitBlk->line = s.line;
                exitBlk->file = s.file;
                for (auto& d : dtorStmts(condTemps, s.line, s.col, s.file)) exitBlk->stmts.push_back(std::move(d));
                auto brk = std::make_unique<Stmt>();
                brk->kind = Stmt::Kind::Break;
                brk->line = s.line;
                brk->file = s.file;
                exitBlk->stmts.push_back(std::move(brk));
                stop->thenS = std::move(exitBlk);
                blk->stmts.push_back(std::move(stop));
                for (auto& d : dtorStmts(condTemps, s.line, s.col, s.file)) blk->stmts.push_back(std::move(d));
                blk->stmts.push_back(std::move(s.body));
                s.body = std::move(blk);
                s.expr = mkE(Expr::Kind::Int, at);
                s.expr->ival = 1;
                s.expr->checked = prim(Type::Kind::Int);
            }
            break;
        }
        case Stmt::Kind::For: {
            blockify(s.body);
            scopes_.emplace_back();
            if (s.init && s.init->kind == Stmt::Kind::Expr && s.init->expr) {
                // An init-statement that is an expression (for (t = sc.Next(); ..)): its
                // temporaries live to the end of that full-expression ([class.temporary] p4), so
                // it becomes { decls; init; dtors }, as the step does below.
                std::vector<TempInfo> around = std::move(temps_);
                temps_.clear();
                checkExpr(*s.init->expr);
                std::vector<TempInfo> initTemps = std::move(temps_);
                temps_ = std::move(around);
                if (!initTemps.empty()) {
                    auto blk = std::make_unique<Stmt>();
                    blk->kind = Stmt::Kind::Block;
                    blk->line = s.line;
                    blk->col = s.col;
                    blk->file = s.file;
                    declareTemps(blk->stmts, initTemps);
                    blk->stmts.push_back(std::move(s.init));
                    for (auto& dt : dtorStmts(initTemps, s.line, s.col, s.file)) blk->stmts.push_back(std::move(dt));
                    s.init = std::move(blk);
                }
            } else if (s.init) {
                checkStmt(*s.init);
            }
            std::vector<TempInfo> outer = std::move(temps_);
            temps_.clear();
            if (s.expr) checkCond(*s.expr);
            std::vector<TempInfo> condTemps = std::move(temps_);
            if (s.expr2) {
                // The step's temporaries (++i, d = d.parent_path() with a class result) live for one
                // step ([class.temporary] p4): the step becomes a block of its own, kept in elseS
                // (unused by a for), { decls; step; dtors }. They were declared before the loop in a
                // scope the loop had already left (undeclared '__cfN', Core/BuildPipeline.cpp).
                temps_.clear();
                checkExpr(*s.expr2);
                std::vector<TempInfo> stepTemps = std::move(temps_);
                temps_.clear();
                if (!stepTemps.empty()) {
                    auto blk = std::make_unique<Stmt>();
                    blk->kind = Stmt::Kind::Block;
                    blk->line = s.line;
                    blk->col = s.col;
                    blk->file = s.file;
                    declareTemps(blk->stmts, stepTemps);
                    auto es = std::make_unique<Stmt>();
                    es->kind = Stmt::Kind::Expr;
                    es->line = s.line;
                    es->col = s.col;
                    es->file = s.file;
                    es->expr = std::move(s.expr2);
                    blk->stmts.push_back(std::move(es));
                    for (auto& dt : dtorStmts(stepTemps, s.line, s.col, s.file)) blk->stmts.push_back(std::move(dt));
                    s.elseS = std::move(blk);
                }
            }
            temps_ = std::move(outer);
            ++loops_;
            if (s.body) checkStmt(*s.body);
            --loops_;
            if (!condTemps.empty() && s.expr && s.body) {
                // The condition's temporaries live for one test:
                // for (init; ; step) { decls; c = cond; dtors; if (!c) break; body }.
                Expr at;
                at.line = s.line;
                at.col = s.col;
                at.file = s.file;
                auto blk = std::make_unique<Stmt>();
                blk->kind = Stmt::Kind::Block;
                blk->line = s.line;
                blk->col = s.col;
                blk->file = s.file;
                declareTemps(blk->stmts, condTemps);
                std::string cv = "__cc" + std::to_string(tempN_++);
                auto d = std::make_unique<Decl>();
                d->name = cv;
                d->line = s.line;
                d->col = s.col;
                d->file = s.file;
                d->type = prim(Type::Kind::Long);
                d->init = std::move(s.expr);
                auto ds = std::make_unique<Stmt>();
                ds->kind = Stmt::Kind::Decl;
                ds->line = s.line;
                ds->col = s.col;
                ds->decl = std::move(d);
                blk->stmts.push_back(std::move(ds));
                for (auto& dt : dtorStmts(condTemps, s.line, s.col, s.file)) blk->stmts.push_back(std::move(dt));
                auto notc = eUnary("!", mkName(cv, at), at);
                notc->checked = prim(Type::Kind::Int);
                notc->kids[0]->checked = prim(Type::Kind::Long);
                auto stop = std::make_unique<Stmt>();
                stop->kind = Stmt::Kind::If;
                stop->line = s.line;
                stop->col = s.col;
                stop->file = s.file;
                stop->expr = std::move(notc);
                auto brk = std::make_unique<Stmt>();
                brk->kind = Stmt::Kind::Break;
                brk->line = s.line;
                brk->file = s.file;
                stop->thenS = std::move(brk);
                blk->stmts.push_back(std::move(stop));
                blk->stmts.push_back(std::move(s.body));
                s.body = std::move(blk);
            }
            scopes_.pop_back();
            break;
        }
        case Stmt::Kind::Break:
            if (loops_ == 0 && switches_ == 0) err(s.line, s.col, "break is not inside a loop or switch");
            break;
        case Stmt::Kind::Switch: {
            if (!s.expr) break;
            std::vector<TempInfo> outer = std::move(temps_);
            temps_.clear();
            ET c = decay(checkExpr(*s.expr));
            std::vector<TempInfo> condTemps = std::move(temps_);
            temps_ = std::move(outer);
            if (!c.bad && (!c.type || !isIntish(*c.type))) err(s.line, s.col, "switch value is not an integer");
            if (!condTemps.empty() && !c.bad && c.type) {
                // The condition's temporaries (switch (Load(dir).kind)) die at the end of the
                // condition, a full-expression ([stmt.select] p2, [class.temporary] p4), before any
                // case runs: { decls; T c = cond; dtors; switch (c) .. }. They were left to the
                // statement around the switch, so a return inside it skipped them (an exception
                // record left on the stack) and a break destroyed them twice.
                Expr at;
                at.line = s.line;
                at.col = s.col;
                at.file = s.file;
                auto inner = std::make_unique<Stmt>();
                inner->kind = Stmt::Kind::Switch;
                inner->line = s.line;
                inner->col = s.col;
                inner->file = s.file;
                std::string cv = "__cc" + std::to_string(tempN_++);
                inner->expr = mkName(cv, at);
                inner->expr->checked = cloneType(*c.type);
                inner->stmts = std::move(s.stmts);
                std::vector<std::unique_ptr<Stmt>> parts = condPrelude(s, condTemps, cv, cloneType(*c.type));
                ++switches_;
                checkCases(inner->stmts);
                --switches_;
                parts.push_back(std::move(inner));
                s.kind = Stmt::Kind::Block;
                s.stmts = std::move(parts);
                s.expr.reset();
                break;
            }
            ++switches_;
            checkCases(s.stmts);
            --switches_;
            break;
        }
        case Stmt::Kind::Continue:
            if (loops_ == 0) err(s.line, s.col, "continue is not inside a loop");
            break;
        case Stmt::Kind::Decl:
            if (s.decl && s.decl->init && s.decl->type && s.decl->name.compare(0, 4, "__rv") == 0 &&
                hasDecltype(s.decl->type.get()))
                resolveDecltype(s.decl->type);
            if (s.decl && s.decl->init && s.decl->type && s.decl->type->kind == Type::Kind::Void &&
                s.decl->name.compare(0, 4, "__rv") == 0) {
                // return f(); with locals to destroy, in a function whose return type turned out
                // to be void (auto g() -> decltype(f())): f() is a statement and the return
                // has no value ([stmt.return] p2).
                voidRv_.insert(s.decl->name);
                s.kind = Stmt::Kind::Expr;
                s.expr = std::move(s.decl->init);
                s.decl.reset();
                checkStmt(s);
                break;
            }
            if (s.decl) checkVar(*s.decl);
            break;
        case Stmt::Kind::Case:
        case Stmt::Kind::Goto:
        case Stmt::Kind::Label:
            break;
        }
    }
};

void typecheckTu(Tu& tu, Diagnostics& diags) {
    Checker checker(diags);
    checker.check(tu);
}


}  // namespace compiler
}  // namespace okaycc
