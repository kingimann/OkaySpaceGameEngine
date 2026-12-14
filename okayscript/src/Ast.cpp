// Dump(): the syntax tree as small S-expressions, for tests and debugging. Written for this project.
#include "okayscript/Ast.hpp"
#include "okayscript/Environment.hpp"
#include "okayscript/Value.hpp"
#include "okayscript/Error.hpp"
#include <functional>
#include <set>

namespace okayscript {

namespace {
// An operator as written: TokName gives it in quotes ("'+'"); the tree prints it bare.
std::string OpText(Tok t) {
    const std::string s = TokName(t);
    return s.size() > 2 && s.front() == '\'' ? s.substr(1, s.size() - 2) : std::string("?");
}
std::string Opt(const ExprPtr& e) { return e ? e->Dump() : std::string("nil"); }
std::string Quote(const std::string& s) { return "\"" + s + "\""; }
std::string ArgList(const std::vector<ExprPtr>& a) {
    std::string s;
    for (auto& e : a) s += " " + e->Dump();
    return s;
}
} // namespace

std::string DumpList(const StmtList& list) {
    std::string s = "(block";
    for (auto& st : list) s += " " + st->Dump();
    return s + ")";
}

std::string NumberExpr::Dump() const { return isInt ? std::to_string(iv) + "L" : Value::FormatNumber((float)v); }
std::string StringExpr::Dump() const { return Quote(v); }
std::string BoolExpr::Dump() const { return v ? "true" : "false"; }
std::string InterpStringExpr::Dump() const {
    std::string s = "(interp";
    for (auto& g : segs) s += " " + (g.isExpr ? g.expr->Dump() : Quote(g.lit));
    return s + ")";
}
std::string VarExpr::Dump() const { return n; }
std::string AssignExpr::Dump() const { return "(= " + n + " " + value->Dump() + ")"; }
std::string UnaryExpr::Dump() const { return std::string("(") + (op == Tok::Minus ? std::string("neg") : OpText(op)) + " " + e->Dump() + ")"; }
std::string LogicalExpr::Dump() const { return std::string("(") + OpText(op) + " " + l->Dump() + " " + r->Dump() + ")"; }
std::string CoalesceExpr::Dump() const { return "(?? " + l->Dump() + " " + r->Dump() + ")"; }
std::string NullishAssignExpr::Dump() const { return "(?\?= " + n + " " + value->Dump() + ")"; }
std::string BinaryExpr::Dump() const {
    if (postfixUndo) return l->Dump();   // x++: the assignment is its shape (its value is the old x)
    return std::string("(") + OpText(op) + " " + l->Dump() + " " + r->Dump() + ")";
}
std::string MemberExpr::Dump() const { return std::string(safe ? "(?. " : "(. ") + obj->Dump() + " " + name + ")"; }
std::string MemberAssignExpr::Dump() const { return "(=. " + obj->Dump() + " " + name + " " + value->Dump() + ")"; }
std::string CastExpr::Dump() const { return "(cast " + type + " " + e->Dump() + ")"; }
std::string MethodCallExpr::Dump() const { return "(method " + obj->Dump() + " " + name + ArgList(args) + ")"; }
std::string CallExpr::Dump() const {
    std::string s = "(call " + name;
    for (std::size_t i = 0; i < args.size(); ++i) {
        s += " ";
        if (i < argNames.size() && !argNames[i].empty()) s += argNames[i] + ":";
        s += args[i]->Dump();
    }
    return s + ")";
}
std::string CatchExpr::Dump() const { return "(catch " + e->Dump() + " " + (orElse ? orElse->Dump() : "from " + fromEnum + "." + fromCase) + ")"; }
std::string TernaryExpr::Dump() const { return "(? " + cond->Dump() + " " + a->Dump() + " " + b->Dump() + ")"; }
std::string ArrayExpr::Dump() const { return "(list" + ArgList(elems) + ")"; }
std::string MapExpr::Dump() const {
    std::string s = "(map";
    for (std::size_t i = 0; i < keys.size(); ++i) s += " " + Quote(keys[i]) + ":" + values[i]->Dump();
    return s + ")";
}
std::string IndexExpr::Dump() const { return "([] " + arr->Dump() + " " + index->Dump() + ")"; }
std::string IndexAssignExpr::Dump() const { return "([]= " + arr->Dump() + " " + index->Dump() + " " + value->Dump() + ")"; }
std::string IndexCompoundAssignExpr::Dump() const {
    return std::string("([]") + OpText(op) + "= " + arr->Dump() + " " + index->Dump() + " " + value->Dump() + ")";
}
std::string LambdaExpr::Dump() const {
    std::string s = "(lambda (";
    for (std::size_t i = 0; i < params.size(); ++i) s += (i ? " " : "") + params[i];
    return s + ") " + DumpList(body) + ")";
}

std::string NewExpr::Dump() const { return "(new " + type + ArgList(args) + ")"; }
std::string EventOrCompoundExpr::Dump() const {
    return std::string("(") + (remove ? "-=" : "+=") + " " + name + " " + rhs->Dump() + ")";
}
std::string YieldStmt::Dump() const { return std::string(generator ? "(gen-yield " : "(yield ") + Opt(e) + ")"; }

std::string ExprStmt::Dump() const { return e->Dump(); }
std::string VarDeclStmt::Dump() const {
    return std::string("(var") + ((kind & 0x0F) && !loopInit ? std::string(" ") + KindName(kind) : "") + ((kind & KConst) ? " const" : "") +
           " " + n + " " + Opt(init) + ")";
}
std::string ReturnStmt::Dump() const { return "(return " + Opt(e) + ")"; }
std::string BreakStmt::Dump() const { return label.empty() ? "(break)" : "(break " + label + ")"; }
std::string ContinueStmt::Dump() const { return label.empty() ? "(continue)" : "(continue " + label + ")"; }
std::string ThrowStmt::Dump() const { return "(throw " + Opt(e) + ")"; }
std::string TryStmt::Dump() const {
    return "(try " + DumpList(body) + (hasCatch ? " (catch " + (catchVar.empty() ? std::string("_") : catchVar) + " " + DumpList(catchB) + ")" : "") +
           (hasFinally ? " (finally " + DumpList(finallyB) + ")" : "") + ")";
}
std::string DestructureStmt::Dump() const {
    std::string s = std::string("(") + (declare ? "var" : "set") + (isMap ? " {" : " [");
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (i) s += " ";
        s += (isMap && keys[i] != names[i]) ? keys[i] + ":" + names[i] : (names[i].empty() ? std::string("_") : names[i]);
    }
    return s + (isMap ? "} " : "] ") + init->Dump() + ")";
}
std::string ImportStmt::Dump() const { return "(import " + Quote(path) + " " + alias + ")"; }
std::string BlockStmt::Dump() const { return DumpList(body); }
std::string IfStmt::Dump() const { return "(if " + cond->Dump() + " " + DumpList(thenB) + (elseB.empty() ? "" : " " + DumpList(elseB)) + ")"; }
std::string WhileStmt::Dump() const { return "(while " + cond->Dump() + " " + DumpList(body) + ")"; }
std::string DoWhileStmt::Dump() const { return "(do " + DumpList(body) + " " + cond->Dump() + ")"; }
std::string SwitchStmt::Dump() const {
    std::string s = "(switch " + subject->Dump();
    for (auto& c : cases) s += " (" + (c.isDefault ? std::string("default") : "case " + c.match->Dump()) + " " + DumpList(c.body) + ")";
    return s + ")";
}
std::string ForStmt::Dump() const {
    return "(for " + (init ? init->Dump() : std::string("nil")) + " " + Opt(cond) + " " + Opt(step) + " " + DumpList(body) + ")";
}
std::string ForEachStmt::Dump() const {
    if (rangeEnd) return std::string(repeatCount ? "(repeat " : "(for-range " + var + " ") + iterable->Dump() + " " +
                         rangeEnd->Dump() + " " + DumpList(body) + ")";
    return "(foreach " + var + " " + iterable->Dump() + " " + DumpList(body) + ")";
}
std::string MultiStmt::Dump() const {
    std::string s = "(multi";
    for (auto& st : list) s += " " + st->Dump();
    return s + ")";
}

// ---- Local names -------------------------------------------------------------------------------------------------
namespace {
// The parts a node is made of, for the walkers below: a statement's expressions, its statement lists and a for
// loop's first statement; an expression's sub-expressions (a lambda's defaults, not its body: each walker decides
// what a lambda means). One traversal, so the walkers only say what they do with names.
template <class FE, class FL, class FS> void StmtChildren(const Stmt& st, FE expr, FL list, FS stmt) {
    switch (st.kind) {
        case StmtKind::Expr: expr(*static_cast<const ExprStmt&>(st).e); break;
        case StmtKind::VarDecl: { auto& s = static_cast<const VarDeclStmt&>(st); if (s.init) expr(*s.init); break; }
        case StmtKind::Return: { auto& s = static_cast<const ReturnStmt&>(st); if (s.e) expr(*s.e); break; }
        case StmtKind::Throw: { auto& s = static_cast<const ThrowStmt&>(st); if (s.e) expr(*s.e); break; }
        case StmtKind::Yield: { auto& s = static_cast<const YieldStmt&>(st); if (s.e) expr(*s.e); break; }
        case StmtKind::Try: { auto& s = static_cast<const TryStmt&>(st); list(s.body); list(s.catchB); list(s.finallyB); break; }
        case StmtKind::Block: list(static_cast<const BlockStmt&>(st).body); break;
        case StmtKind::If: { auto& s = static_cast<const IfStmt&>(st); expr(*s.cond); list(s.thenB); list(s.elseB); break; }
        case StmtKind::While: { auto& s = static_cast<const WhileStmt&>(st); expr(*s.cond); list(s.body); break; }
        case StmtKind::DoWhile: { auto& s = static_cast<const DoWhileStmt&>(st); expr(*s.cond); list(s.body); break; }
        case StmtKind::Switch: {
            auto& s = static_cast<const SwitchStmt&>(st);
            expr(*s.subject);
            for (auto& c : s.cases) { if (c.match) expr(*c.match); list(c.body); }
            break;
        }
        case StmtKind::For: {
            auto& s = static_cast<const ForStmt&>(st);
            if (s.init) stmt(*s.init);
            if (s.cond) expr(*s.cond);
            if (s.step) expr(*s.step);
            list(s.body);
            break;
        }
        case StmtKind::ForEach: {
            auto& s = static_cast<const ForEachStmt&>(st);
            if (s.rangeEnd) expr(*s.rangeEnd);   // a range's end is worked out first
            expr(*s.iterable);
            list(s.body);
            break;
        }
        case StmtKind::Multi: list(static_cast<const MultiStmt&>(st).list); break;
        case StmtKind::Destructure: expr(*static_cast<const DestructureStmt&>(st).init); break;
        case StmtKind::Import: case StmtKind::Break: case StmtKind::Continue: break;
    }
}
template <class FE> void ExprChildren(const Expr& ex, FE expr) {
    auto all = [&](const std::vector<ExprPtr>& a) { for (auto& e : a) expr(*e); };
    switch (ex.kind) {
        case ExprKind::Number: case ExprKind::String: case ExprKind::Bool: case ExprKind::Var: break;
        case ExprKind::InterpString:
            for (auto& g : static_cast<const InterpStringExpr&>(ex).segs) if (g.isExpr) expr(*g.expr);
            break;
        case ExprKind::Assign: expr(*static_cast<const AssignExpr&>(ex).value); break;
        case ExprKind::Unary: expr(*static_cast<const UnaryExpr&>(ex).e); break;
        case ExprKind::Logical: { auto& e = static_cast<const LogicalExpr&>(ex); expr(*e.l); expr(*e.r); break; }
        case ExprKind::Coalesce: { auto& e = static_cast<const CoalesceExpr&>(ex); expr(*e.l); expr(*e.r); break; }
        case ExprKind::NullishAssign: expr(*static_cast<const NullishAssignExpr&>(ex).value); break;
        case ExprKind::Binary: { auto& e = static_cast<const BinaryExpr&>(ex); expr(*e.l); expr(*e.r); break; }
        case ExprKind::Member: expr(*static_cast<const MemberExpr&>(ex).obj); break;
        case ExprKind::MemberAssign: { auto& e = static_cast<const MemberAssignExpr&>(ex); expr(*e.obj); expr(*e.value); break; }
        case ExprKind::Cast: expr(*static_cast<const CastExpr&>(ex).e); break;
        case ExprKind::MethodCall: { auto& e = static_cast<const MethodCallExpr&>(ex); expr(*e.obj); all(e.args); break; }
        case ExprKind::Call: all(static_cast<const CallExpr&>(ex).args); break;
        case ExprKind::Ternary: { auto& e = static_cast<const TernaryExpr&>(ex); expr(*e.cond); expr(*e.a); expr(*e.b); break; }
        case ExprKind::Catch: { auto& e = static_cast<const CatchExpr&>(ex); expr(*e.e); if (e.orElse) expr(*e.orElse); break; }
        case ExprKind::Array: all(static_cast<const ArrayExpr&>(ex).elems); break;
        case ExprKind::Map: all(static_cast<const MapExpr&>(ex).values); break;
        case ExprKind::Index: { auto& e = static_cast<const IndexExpr&>(ex); expr(*e.arr); expr(*e.index); break; }
        case ExprKind::IndexAssign: { auto& e = static_cast<const IndexAssignExpr&>(ex); expr(*e.arr); expr(*e.index); expr(*e.value); break; }
        case ExprKind::IndexCompoundAssign: {
            auto& e = static_cast<const IndexCompoundAssignExpr&>(ex);
            expr(*e.arr); expr(*e.index); expr(*e.value);
            break;
        }
        case ExprKind::Lambda: for (auto& d : static_cast<const LambdaExpr&>(ex).defaults) if (d) expr(*d); break;
        case ExprKind::New: all(static_cast<const NewExpr&>(ex).args); break;
        case ExprKind::EventOrCompound: expr(*static_cast<const EventOrCompoundExpr&>(ex).rhs); break;
    }
}

struct LocalNameWalker {
    std::unordered_set<std::string>& out;
    std::vector<std::string>* order = nullptr;            ///< CollectBodyLocals: first-seen order
    std::unordered_set<std::string>* statics = nullptr;   ///< CollectBodyLocals: names declared `static`
    bool lambdas = true;                                   ///< look into expressions for lambdas
    void Add(const std::string& n) { if (out.insert(n).second && order) order->push_back(n); }
    void Fn(const FunctionDecl& f) {
        for (auto& p : f.params) Add(p);
        for (auto& d : f.defaults) if (d) E(*d);
        List(f.body, true);
    }
    void List(const StmtList& l, bool local) { for (auto& s : l) S(*s, local); }
    void S(const Stmt& st, bool local) {
        if (local) {   // the names a statement declares
            switch (st.kind) {
                case StmtKind::VarDecl: {
                    auto& s = static_cast<const VarDeclStmt&>(st);
                    if ((s.kind & KStatic) && statics) statics->insert(s.n);
                    else Add(s.n);
                    break;
                }
                case StmtKind::Try: { auto& s = static_cast<const TryStmt&>(st); if (!s.catchVar.empty()) Add(s.catchVar); break; }
                case StmtKind::ForEach: {
                    auto& s = static_cast<const ForEachStmt&>(st);
                    if (!s.var.empty()) Add(s.var);
                    if (s.rangeEnd) { Add(s.counterVar); Add(s.endVar); }
                    break;
                }
                case StmtKind::Destructure: {
                    auto& s = static_cast<const DestructureStmt&>(st);
                    if (s.declare) for (auto& n : s.names) if (!n.empty()) Add(n);
                    break;
                }
                case StmtKind::Import: Add(static_cast<const ImportStmt&>(st).alias); break;
                default: break;
            }
        }
        StmtChildren(st, [&](const Expr& e) { E(e); }, [&](const StmtList& l) { List(l, local); },
                     [&](const Stmt& s) { S(s, local); });
    }
    void E(const Expr& ex) {
        if (!lambdas) return;
        if (ex.kind == ExprKind::Lambda) {   // a lambda's parameters and declarations are locals of its own scope
            auto& e = static_cast<const LambdaExpr&>(ex);
            for (auto& p : e.params) Add(p);
            List(e.body, true);
        }
        ExprChildren(ex, [&](const Expr& e) { E(e); });
    }
};
} // namespace

void CollectBodyLocals(const StmtList& body, std::vector<std::string>& names, std::unordered_set<std::string>& statics) {
    std::unordered_set<std::string> seen(names.begin(), names.end());
    LocalNameWalker w{seen};
    w.order = &names;
    w.statics = &statics;
    w.lambdas = false;
    w.List(body, true);
}

void CollectLocalNames(Program& prog) {
    LocalNameWalker w{prog.localNames};
    w.List(prog.top, false);   // top-level declarations are globals
    for (auto& kv : prog.functions) w.Fn(kv.second);
    for (auto& kv : prog.classes) {
        for (auto& f : kv.second.fields) if (f.init) w.E(*f.init);
        for (auto& f : kv.second.staticFields) if (f.init) w.E(*f.init);
        for (auto& m : kv.second.methods) w.Fn(m.second.decl);
        for (auto& m : kv.second.staticMethods) w.Fn(m.second.decl);
        for (auto& c : kv.second.ctors) w.Fn(c.second.decl);
    }
}


// ---- Closures: which locals a lambda inside a body uses ----------------------------------------------------------
namespace {
/// The name a use refers to: the variable before the first '.', without a "this." in front of it.
std::string BaseName(const std::string& n) {
    if (n.compare(0, 5, "this.") == 0) return std::string();
    const auto dot = n.find('.');
    return dot == std::string::npos ? n : n.substr(0, dot);
}
/// Every variable name a piece of code reads or writes (`uses`), and the free names of the lambdas in it (`inLambdas`:
/// what each uses that it does not declare itself, nested lambdas included).
struct UseWalker {
    std::unordered_set<std::string>* uses = nullptr;
    std::unordered_set<std::string>* inLambdas = nullptr;
    void Use(const std::string& n) {
        const std::string b = BaseName(n);
        if (!b.empty() && uses) uses->insert(b);
    }
    void List(const StmtList& l) { for (auto& s : l) S(*s); }
    void S(const Stmt& st) {
        switch (st.kind) {   // the names a statement writes
            case StmtKind::VarDecl: Use(static_cast<const VarDeclStmt&>(st).n); break;
            case StmtKind::Try: { auto& s = static_cast<const TryStmt&>(st); if (!s.catchVar.empty()) Use(s.catchVar); break; }
            case StmtKind::ForEach: {
                auto& s = static_cast<const ForEachStmt&>(st);
                if (!s.var.empty()) Use(s.var);
                if (s.rangeEnd) { Use(s.counterVar); Use(s.endVar); }
                break;
            }
            case StmtKind::Destructure:
                for (auto& n : static_cast<const DestructureStmt&>(st).names) if (!n.empty()) Use(n);
                break;
            case StmtKind::Import: Use(static_cast<const ImportStmt&>(st).alias); break;
            default: break;
        }
        StmtChildren(st, [&](const Expr& e) { E(e); }, [&](const StmtList& l) { List(l); }, [&](const Stmt& s) { S(s); });
    }
    void E(const Expr& ex) {
        switch (ex.kind) {   // the names an expression reads or writes
            case ExprKind::Var: Use(static_cast<const VarExpr&>(ex).n); break;
            case ExprKind::Assign: Use(static_cast<const AssignExpr&>(ex).n); break;
            case ExprKind::NullishAssign: Use(static_cast<const NullishAssignExpr&>(ex).n); break;
            case ExprKind::Call: Use(static_cast<const CallExpr&>(ex).name); break;
            case ExprKind::EventOrCompound: Use(static_cast<const EventOrCompoundExpr&>(ex).name); break;
            case ExprKind::Lambda: {
                // What the lambda uses minus what it declares itself is free in it: a capture of the code around it.
                auto& e = static_cast<const LambdaExpr&>(ex);
                std::unordered_set<std::string> inner;
                UseWalker w{&inner, &inner};
                w.List(e.body);
                for (auto& d : e.defaults) if (d) w.E(*d);
                std::unordered_set<std::string> own(e.params.begin(), e.params.end());
                std::vector<std::string> order;
                std::unordered_set<std::string> statics;
                CollectBodyLocals(e.body, order, statics);
                own.insert(order.begin(), order.end());
                for (const std::string& n : inner)
                    if (!own.count(n)) {
                        if (inLambdas) inLambdas->insert(n);
                        if (uses) uses->insert(n);
                    }
                return;   // its defaults were walked above, in its own walker
            }
            default: break;
        }
        ExprChildren(ex, [&](const Expr& e) { E(e); });
    }
};
} // namespace

// ---- Set before it is read (design note 145) ---------------------------------------------------------------------
// The native checker's rule (Check.cpp IsSet, MarkSet, Merge), on the VM's syntax tree: a variable declared with a type
// and no value is "unset" until every path to a read has set it. `if` joins its two sides; a loop's body may run no
// time (`while (true)` and `for (;;)` end only by `break`; `do` runs its body once); a `switch` without `default` may
// run no case; `return`, `break`, `continue`, `throw` and `panic(..)` end a path; a value set inside `&&`, `||`, `??`
// or one side of `?:` is not set after it; a lambda may be made only once what it uses is set.
namespace {
struct SetFlow {
    std::set<std::string> unset;   ///< the names declared without a value that some path to here has not set
    bool dead = false;             ///< no path reaches here
};
SetFlow Join(const SetFlow& a, const SetFlow& b) {
    if (a.dead) return b;
    if (b.dead) return a;
    SetFlow m = a;
    m.unset.insert(b.unset.begin(), b.unset.end());
    return m;
}
bool IsTrue(const Expr* e) { return !e || (e->kind == ExprKind::Bool && static_cast<const BoolExpr*>(e)->v); }
struct SetWalker {
    SetFlow flow;
    struct Target { std::string label; bool isSwitch; std::vector<SetFlow> breaks, continues; };
    std::vector<Target> targets;
    int line = 0, column = 0;   // the statement being walked (for a read that keeps no column of its own)

    [[noreturn]] static void Unset(const std::string& n, int l, int c) {
        throw ScriptError("error OS2007: `" + n + "` is used before it is set", l, c);
    }
    void Read(const std::string& written, int l, int c) {
        const std::string n = BaseName(written);
        if (flow.dead || n.empty() || !flow.unset.count(n)) return;
        if (l == 0) l = line, c = column;
        else if (l == line && c == 0) c = column;
        Unset(n, l, c);
    }
    void Set(const std::string& n) { flow.unset.erase(n); }
    void List(const StmtList& l) { for (auto& s : l) S(*s); }
    Target* Find(const std::string& label, bool cont) {
        for (auto it = targets.rbegin(); it != targets.rend(); ++it) {
            if (cont && it->isSwitch) continue;
            if (label.empty() ? true : it->label == label) return &*it;
        }
        return nullptr;
    }
    // A loop's body from `entry`; the flow after it: only its `break`s when `forever`, else also `entry` (no round).
    void Loop(const std::string& label, const SetFlow& entry, bool forever, const std::function<void()>& body) {
        targets.push_back({label, false, {}, {}});
        body();
        Target t = std::move(targets.back());
        targets.pop_back();
        SetFlow after;
        after.dead = true;
        if (!forever) after = entry;
        for (auto& b : t.breaks) after = Join(after, b);
        flow = after;
    }
    void S(const Stmt& st) {
        if (st.line > 0) { line = st.line; column = st.column; }
        switch (st.kind) {
            case StmtKind::VarDecl: {
                auto& s = static_cast<const VarDeclStmt&>(st);
                if (s.init) E(*s.init);
                if (s.noValue && !flow.dead) flow.unset.insert(s.n);
                else Set(s.n);
                return;
            }
            case StmtKind::Expr: {
                auto& e = *static_cast<const ExprStmt&>(st).e;
                E(e);
                if (e.kind == ExprKind::Call && static_cast<const CallExpr&>(e).name == "panic") flow.dead = true;
                return;
            }
            case StmtKind::Return: { auto& s = static_cast<const ReturnStmt&>(st); if (s.e) E(*s.e); flow.dead = true; return; }
            case StmtKind::Throw: { auto& s = static_cast<const ThrowStmt&>(st); if (s.e) E(*s.e); flow.dead = true; return; }
            case StmtKind::Break: case StmtKind::Continue: {
                const bool brk = st.kind == StmtKind::Break;
                const std::string& label = brk ? static_cast<const BreakStmt&>(st).label : static_cast<const ContinueStmt&>(st).label;
                if (Target* t = Find(label, !brk)) (brk ? t->breaks : t->continues).push_back(flow);
                flow.dead = true;
                return;
            }
            case StmtKind::If: {
                auto& s = static_cast<const IfStmt&>(st);
                E(*s.cond);
                const SetFlow before = flow;
                List(s.thenB);
                const SetFlow thenEnd = flow;
                flow = before;
                List(s.elseB);
                flow = Join(thenEnd, flow);
                return;
            }
            case StmtKind::While: {
                auto& s = static_cast<const WhileStmt&>(st);
                E(*s.cond);
                const SetFlow entry = flow;
                Loop(s.label, entry, IsTrue(s.cond.get()), [&] { List(s.body); });
                return;
            }
            case StmtKind::DoWhile: {
                auto& s = static_cast<const DoWhileStmt&>(st);
                targets.push_back({s.label, false, {}, {}});
                List(s.body);
                for (auto& c : targets.back().continues) flow = Join(flow, c);
                E(*s.cond);
                Target t = std::move(targets.back());
                targets.pop_back();
                SetFlow after = flow;
                if (IsTrue(s.cond.get())) after.dead = true;
                for (auto& b : t.breaks) after = Join(after, b);
                flow = after;
                return;
            }
            case StmtKind::For: {
                auto& s = static_cast<const ForStmt&>(st);
                if (s.init) S(*s.init);
                if (s.cond) E(*s.cond);
                const SetFlow entry = flow;
                Loop(s.label, entry, IsTrue(s.cond.get()), [&] {
                    List(s.body);
                    for (auto& c : targets.back().continues) flow = Join(flow, c);
                    if (s.step) E(*s.step);
                });
                return;
            }
            case StmtKind::ForEach: {
                auto& s = static_cast<const ForEachStmt&>(st);
                if (s.rangeEnd) E(*s.rangeEnd);
                if (s.iterable) E(*s.iterable);
                const SetFlow entry = flow;
                Loop(s.label, entry, false, [&] { List(s.body); });
                return;
            }
            case StmtKind::Switch: {
                auto& s = static_cast<const SwitchStmt&>(st);
                E(*s.subject);
                const SetFlow entry = flow;
                bool hasDefault = false;
                SetFlow after;
                after.dead = true;
                targets.push_back({"", true, {}, {}});
                for (auto& c : s.cases) {
                    hasDefault = hasDefault || c.isDefault;
                    flow = entry;
                    if (c.match) E(*c.match);
                    if (c.body.empty()) continue;   // shares the next case's statements
                    List(c.body);
                    after = Join(after, flow);
                }
                Target t = std::move(targets.back());
                targets.pop_back();
                for (auto& b : t.breaks) after = Join(after, b);
                if (!hasDefault) after = Join(after, entry);
                flow = after;
                return;
            }
            case StmtKind::Try: {
                auto& s = static_cast<const TryStmt&>(st);
                const SetFlow entry = flow;
                List(s.body);
                if (s.hasCatch) {
                    const SetFlow bodyEnd = flow;
                    flow = entry;   // an error may come before anything in the body was set
                    List(s.catchB);
                    flow = Join(bodyEnd, flow);
                }
                if (s.hasFinally) List(s.finallyB);
                return;
            }
            case StmtKind::Block: List(static_cast<const BlockStmt&>(st).body); return;
            case StmtKind::Multi: List(static_cast<const MultiStmt&>(st).list); return;
            case StmtKind::Destructure: {
                auto& s = static_cast<const DestructureStmt&>(st);
                if (s.init) E(*s.init);
                for (auto& n : s.names) if (!n.empty()) Set(n);
                return;
            }
            default:
                StmtChildren(st, [&](const Expr& e) { E(e); }, [&](const StmtList& l) { List(l); }, [&](const Stmt& x) { S(x); });
                return;
        }
    }
    // `e` worked out on one path only: what it sets is not set after it.
    void Maybe(const Expr& e) {
        const SetFlow before = flow;
        E(e);
        flow = Join(before, flow);
    }
    void E(const Expr& ex) {
        switch (ex.kind) {
            case ExprKind::Var: {
                auto& e = static_cast<const VarExpr&>(ex);
                Read(e.n, e.line, e.column);
                return;
            }
            case ExprKind::Assign: {
                auto& e = static_cast<const AssignExpr&>(ex);
                E(*e.value);
                if (e.plain) Set(e.n);
                else Read(e.n, e.line, 0);
                return;
            }
            case ExprKind::NullishAssign: {
                auto& e = static_cast<const NullishAssignExpr&>(ex);
                Read(e.n, e.line, 0);
                Maybe(*e.value);
                return;
            }
            case ExprKind::EventOrCompound: {
                auto& e = static_cast<const EventOrCompoundExpr&>(ex);
                Read(e.name, e.line, 0);
                E(*e.rhs);
                return;
            }
            case ExprKind::Logical: { auto& e = static_cast<const LogicalExpr&>(ex); E(*e.l); Maybe(*e.r); return; }
            case ExprKind::Coalesce: { auto& e = static_cast<const CoalesceExpr&>(ex); E(*e.l); Maybe(*e.r); return; }
            case ExprKind::Ternary: {
                auto& e = static_cast<const TernaryExpr&>(ex);
                E(*e.cond);
                const SetFlow before = flow;
                E(*e.a);
                const SetFlow aEnd = flow;
                flow = before;
                E(*e.b);
                flow = Join(aEnd, flow);
                return;
            }
            case ExprKind::Call: {
                auto& e = static_cast<const CallExpr&>(ex);
                Read(e.name, e.line, 0);   // a lambda kept in a variable
                for (auto& a : e.args) E(*a);
                return;
            }
            case ExprKind::Lambda: {
                auto& e = static_cast<const LambdaExpr&>(ex);
                for (auto& d : e.defaults) if (d) E(*d);
                if (!flow.dead && !flow.unset.empty()) {   // what it uses of the code around it must be set by now
                    std::unordered_set<std::string> used;
                    UseWalker w{&used, &used};
                    w.List(e.body);
                    std::vector<std::string> own(e.params.begin(), e.params.end());
                    std::unordered_set<std::string> statics;
                    CollectBodyLocals(e.body, own, statics);
                    const std::unordered_set<std::string> mine(own.begin(), own.end());
                    for (const std::string& n : flow.unset)
                        if (used.count(n) && !mine.count(n)) Unset(n, e.line, e.column);
                }
                SetWalker inner;   // its own body: a function of its own
                inner.line = e.line;
                inner.List(e.body);
                return;
            }
            default:
                ExprChildren(ex, [&](const Expr& x) { E(x); });
                return;
        }
    }
};
void CheckBody(const StmtList& body, int& bestLine, int& bestCol, std::string& bestMsg) {
    try {
        SetWalker w;
        w.List(body);
    } catch (const ScriptError& e) {
        if (bestMsg.empty() || e.line < bestLine || (e.line == bestLine && e.column < bestCol)) {
            bestLine = e.line;
            bestCol = e.column;
            bestMsg = e.what();
        }
    }
}
} // namespace

void CheckSetBeforeUse(const Program& prog) {
    int line = 0, col = 0;
    std::string msg;
    CheckBody(prog.top, line, col, msg);
    for (auto& kv : prog.functions) CheckBody(kv.second.body, line, col, msg);
    for (auto& kv : prog.classes) {
        for (auto& m : kv.second.methods) CheckBody(m.second.decl.body, line, col, msg);
        for (auto& m : kv.second.staticMethods) CheckBody(m.second.decl.body, line, col, msg);
        for (auto& c : kv.second.ctors) CheckBody(c.second.decl.body, line, col, msg);
    }
    if (!msg.empty()) throw ScriptError(msg, line, col);
}

bool AssignsName(const Expr& e, const std::string& n) {
    if ((e.kind == ExprKind::Assign && static_cast<const AssignExpr&>(e).n == n) ||
        (e.kind == ExprKind::NullishAssign && static_cast<const NullishAssignExpr&>(e).n == n) ||
        (e.kind == ExprKind::EventOrCompound && static_cast<const EventOrCompoundExpr&>(e).name == n))
        return true;
    bool found = false;
    ExprChildren(e, [&](const Expr& x) { found = found || AssignsName(x, n); });
    return found;
}

void CollectCapturedNames(const std::vector<std::string>& params, const StmtList& body, std::unordered_set<std::string>& out) {
    std::unordered_set<std::string> captured;
    UseWalker w{nullptr, &captured};
    w.List(body);
    if (captured.empty()) return;
    std::vector<std::string> names(params.begin(), params.end());
    std::unordered_set<std::string> statics;
    CollectBodyLocals(body, names, statics);
    for (const std::string& n : names)
        if (captured.count(n) && !statics.count(n)) out.insert(n);
}

} // namespace okayscript

