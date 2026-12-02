// The module-file checker (Check.hpp). Written for this project from the design note's sections 2 (types, literal
// typing, widening) and 3 (read-only parameters, `unsafe`); definite assignment is the usual forward data-flow idea
// (a variable is set on every path that reaches a read), done while walking the statements. Our own code.
#include "Check.hpp"

#include "Diag.hpp"

#include <set>
#include <utility>

namespace okayscript {
namespace native {
namespace {

using i128 = __int128;

std::string Dec(i128 v) {
    if (v == 0) return "0";
    bool neg = v < 0;
    unsigned __int128 u = neg ? static_cast<unsigned __int128>(-(v + 1)) + 1 : static_cast<unsigned __int128>(v);
    std::string s;
    while (u) {
        s.insert(s.begin(), static_cast<char>('0' + static_cast<int>(u % 10)));
        u /= 10;
    }
    return neg ? "-" + s : s;
}

std::string Plural(std::size_t n, const char* word) {
    return std::to_string(n) + " " + word + (n == 1 ? "" : "s");
}

// Where an expression starts in the source: its leftmost token.
void StartPos(const Expr& e, int& line, int& col) {
    line = e.line;
    col = e.col;
    if ((e.kind == ExprKind::Binary || e.kind == ExprKind::Cast || e.kind == ExprKind::Call ||
         e.kind == ExprKind::Field || e.kind == ExprKind::Index) &&
        !e.kids.empty()) {
        int l = 0, c = 0;
        StartPos(*e.kids[0], l, c);
        if (l < line || (l == line && c < col)) {
            line = l;
            col = c;
        }
    }
}

[[noreturn]] void FailAt(const char* code, const Expr& e, const std::string& msg) {
    int line = 0, col = 0;
    StartPos(e, line, col);
    Fail(code, line, col, msg);
}

// Linux x86-64 system call numbers std.arch.linux_x64 names (the kernel's documented x86-64 system call table).
const std::map<std::string, int>& SyscallNumbers() {
    static const std::map<std::string, int> n = {{"READ", 0},    {"WRITE", 1},   {"OPEN", 2},       {"CLOSE", 3},
                                                 {"WRITEV", 20},  {"GETPID", 39}, {"EXIT", 60},     {"EXIT_GROUP", 231}};
    return n;
}

const char* kArchModule = "std.arch.linux_x64";

struct ModScope {
    std::string name;
    int file = 0;
    std::map<std::string, int> funcs;
    std::map<std::string, int> structs;
    std::map<std::string, std::string> imports;  // alias -> module path
};

class Checker {
public:
    explicit Checker(Program& p) : P(p) {
        i8 = Int("i8", 1, true);
        i16 = Int("i16", 2, true);
        i32 = Int("i32", 4, true);
        i64 = Int("i64", 8, true);
        u8 = Int("u8", 1, false);
        u16 = Int("u16", 2, false);
        u32 = Int("u32", 4, false);
        u64 = Int("u64", 8, false);
        boolT = Make(Type::Kind::Bool, "bool", 1, 1);
        strT = Make(Type::Kind::Str, "str", 16, 8);
        voidT = Make(Type::Kind::Void, "void", 0, 1);
    }

    void Run() {
        // Modules: the program is file 0; the standard library after it.
        for (std::size_t i = 0; i < P.files.size(); ++i) {
            ModScope ms;
            ms.name = P.files[i]->name;
            ms.file = static_cast<int>(i);
            mods.push_back(ms);
        }
        for (std::size_t i = 0; i < P.files.size(); ++i) InFile(static_cast<int>(i), [&] { Declare(mods[i], *P.files[i]); });
        for (std::size_t i = 0; i < P.structs.size(); ++i)
            InFile(ScopeOf(P.structs[i].module).file, [&] { Layout(static_cast<int>(i)); });
        for (std::size_t i = 0; i < P.funcs.size(); ++i) InFile(P.funcs[i].file, [&] { Signature(P.funcs[i]); });
        // The prelude's print helpers.
        ModScope& core = mods.back();
        for (const char* n : {"PrintI64", "PrintU64", "PrintBool", "PrintStr", "PrintNewline"}) {
            auto it = core.funcs.find(n);
            if (it == core.funcs.end()) Fail("OS2001", 1, 1, std::string("the prelude std.core has no ") + n);
            printFn[n] = it->second;
        }
        for (std::size_t i = 0; i < P.funcs.size(); ++i) InFile(P.funcs[i].file, [&] { Body(P.funcs[i]); });
        const ModuleFile& prog = *P.files[0];
        auto it = mods[0].funcs.find("main");
        if (it == mods[0].funcs.end()) Fail("OS2014", prog.line, prog.col, "no `main` function");
        FuncInfo& mainFn = P.funcs[static_cast<std::size_t>(it->second)];
        if (!mainFn.params.empty())
            Fail("OS2014", mainFn.decl->line, mainFn.decl->col, "`main` takes no parameters");
        if (mainFn.result != voidT && mainFn.result != i32)
            Fail("OS2014", mainFn.decl->line, mainFn.decl->col, "`main` returns i32 or nothing");
        P.mainFunc = it->second;
    }

private:
    // A mistake found while `run` works on file `file` is reported in that file.
    template <class Fn>
    static void InFile(int file, Fn run) {
        try {
            run();
        } catch (CompileError& e) {
            if (e.file < 0) e.file = file;
            throw;
        }
    }

    Program& P;
    const Type *i8, *i16, *i32, *i64, *u8, *u16, *u32, *u64, *boolT, *strT, *voidT;
    std::map<const Type*, const Type*> ptrs;
    std::vector<ModScope> mods;
    std::map<std::string, int> printFn;

    // The function being checked.
    FuncInfo* fn = nullptr;
    ModScope* mod = nullptr;
    std::vector<std::map<std::string, int>> scopes;
    struct Flow {
        std::vector<char> set;  // per variable: set on every path to here
        bool dead = false;      // no path reaches here (after `return`)
    } flow;
    int unsafeDepth = 0;

    // ---- types
    const Type* Make(Type::Kind k, const std::string& name, int size, int align) {
        auto t = std::make_unique<Type>();
        t->kind = k;
        t->name = name;
        t->size = size;
        t->align = align;
        P.typeStore.push_back(std::move(t));
        return P.typeStore.back().get();
    }
    const Type* Int(const char* name, int size, bool isSigned) {
        const Type* t = Make(Type::Kind::Int, name, size, size);
        const_cast<Type*>(t)->isSigned = isSigned;
        return t;
    }
    const Type* PtrTo(const Type* elem) {
        auto it = ptrs.find(elem);
        if (it != ptrs.end()) return it->second;
        const Type* t = Make(Type::Kind::Ptr, "ptr<" + elem->name + ">", 8, 8);
        const_cast<Type*>(t)->elem = elem;
        ptrs[elem] = t;
        return t;
    }

    const Type* Resolve(const TypeRef& r, const ModScope& ms) {
        if (r.kind == TypeRef::Kind::Ptr) {
            if (r.elem->kind == TypeRef::Kind::Named && r.elem->name == "void")
                Fail("OS2011", r.elem->line, r.elem->col, "`ptr<void>` is not in the language yet (stage 5)");
            return PtrTo(Resolve(*r.elem, ms));
        }
        static const std::map<std::string, std::string> alias = {
            {"isize", "i64"}, {"usize", "u64"}, {"int", "i32"},    {"long", "i64"},  {"short", "i16"},
            {"sbyte", "i8"},  {"byte", "u8"},   {"uint", "u32"},   {"ulong", "u64"}, {"ushort", "u16"}};
        std::string n = r.name;
        auto a = alias.find(n);
        if (a != alias.end()) n = a->second;
        if (n == "i8") return i8;
        if (n == "i16") return i16;
        if (n == "i32") return i32;
        if (n == "i64") return i64;
        if (n == "u8") return u8;
        if (n == "u16") return u16;
        if (n == "u32") return u32;
        if (n == "u64") return u64;
        if (n == "bool") return boolT;
        if (n == "str") return strT;
        if (n == "f32" || n == "f64" || n == "float" || n == "double" || n == "char")
            Fail("OS2011", r.line, r.col, "`" + r.name + "` is not in the language yet (stage 3)");
        if (n == "String" || n == "string")
            Fail("OS2011", r.line, r.col, "`" + r.name + "` is not in the language yet (stage 5)");
        if (n == "dynamic") Fail("OS2011", r.line, r.col, "`dynamic` is not in the language yet (a later stage)");
        if (n == "void") Fail("OS2002", r.line, r.col, "`void` is not a type of value");
        auto s = ms.structs.find(n);
        if (s != ms.structs.end()) return P.structs[static_cast<std::size_t>(s->second)].type;
        Fail("OS2001", r.line, r.col, "unknown type `" + r.name + "`");
    }

    // ---- declarations
    void Declare(ModScope& ms, const ModuleFile& file) {
        for (const ImportDecl& im : file.imports) {
            if (im.path != kArchModule)
                Fail("OS2011", im.line, im.col,
                     "importing `" + im.path + "` is not in the language yet (stage 3); stage 2 has " + kArchModule);
            std::string alias = im.alias;
            if (alias.empty()) alias = im.path.substr(im.path.rfind('.') + 1);
            ms.imports[alias] = im.path;
        }
        for (const StructDecl& sd : file.structs) {
            auto dup = ms.structs.find(sd.name);
            if (dup != ms.structs.end())
                Fail("OS2004", sd.line, sd.col,
                     "`" + sd.name + "` is already defined (line " +
                         std::to_string(P.structs[static_cast<std::size_t>(dup->second)].decl->line) + ")");
            StructInfo si;
            si.name = sd.name;
            si.module = ms.name;
            si.decl = &sd;
            auto t = std::make_unique<Type>();
            t->kind = Type::Kind::Struct;
            t->name = sd.name;
            t->structId = static_cast<int>(P.structs.size());
            si.type = t.get();
            P.typeStore.push_back(std::move(t));
            ms.structs[sd.name] = static_cast<int>(P.structs.size());
            P.structs.push_back(std::move(si));
        }
        for (const FuncDecl& fd : file.funcs) {
            auto dup = ms.funcs.find(fd.name);
            if (dup != ms.funcs.end())
                Fail("OS2004", fd.line, fd.col,
                     "`" + fd.name + "` is already defined (line " +
                         std::to_string(P.funcs[static_cast<std::size_t>(dup->second)].decl->line) + ")");
            FuncInfo fi;
            fi.name = fd.name;
            fi.module = ms.name;
            fi.file = ms.file;
            fi.decl = &fd;
            fi.isUnsafe = fd.isUnsafe;
            fi.symbol = (ms.file == 0 && fd.name == "main") ? "main" : ms.name + "." + fd.name;
            ms.funcs[fd.name] = static_cast<int>(P.funcs.size());
            P.funcs.push_back(std::move(fi));
        }
    }

    ModScope& ScopeOf(const std::string& module) {
        for (ModScope& ms : mods)
            if (ms.name == module) return ms;
        return mods[0];
    }

    // Fields in order, each at the next offset its alignment allows; the struct's alignment is its largest field's,
    // and its size a multiple of it (the natural layout; design note 6.7 keeps a struct's own layout free until
    // @c_layout, stage 9).
    void Layout(int id) {
        StructInfo& si = P.structs[static_cast<std::size_t>(id)];
        if (si.state == 2) return;
        if (si.state == 1) Fail("OS2018", si.decl->line, si.decl->col, "struct " + si.name + " contains itself");
        si.state = 1;
        const ModScope& ms = ScopeOf(si.module);
        int offset = 0;
        int align = 1;
        std::set<std::string> names;
        for (const FieldDecl& fd : si.decl->fields) {
            if (!names.insert(fd.name).second)
                Fail("OS2004", fd.line, fd.col, "field `" + fd.name + "` is already defined in " + si.name);
            const Type* ft = Resolve(*fd.type, ms);
            if (ft->kind == Type::Kind::Struct) Layout(ft->structId);
            if (offset % ft->align) offset += ft->align - offset % ft->align;
            si.fields.push_back(FieldInfo{fd.name, ft, offset});
            offset += ft->size;
            if (ft->align > align) align = ft->align;
        }
        if (offset % align) offset += align - offset % align;
        si.type->size = offset;
        si.type->align = align;
        si.state = 2;
    }

    void Signature(FuncInfo& f) {
        const ModScope& ms = ScopeOf(f.module);
        f.result = f.decl->result ? Resolve(*f.decl->result, ms) : voidT;
        std::set<std::string> names;
        for (const Param& p : f.decl->params) {
            if (!names.insert(p.name).second)
                Fail("OS2004", p.line, p.col, "parameter `" + p.name + "` is already defined");
            const Type* t = Resolve(*p.type, ms);
            f.params.push_back(t);
            VarInfo v;
            v.name = p.name;
            v.type = t;
            v.isParam = true;
            v.line = p.line;
            f.vars.push_back(v);
        }
    }

    // ---- bodies
    void Body(FuncInfo& f) {
        fn = &f;
        mod = &ScopeOf(f.module);
        scopes.assign(1, {});
        flow = Flow{};
        flow.set.assign(f.vars.size(), 1);
        for (std::size_t i = 0; i < f.vars.size(); ++i) scopes[0][f.vars[i].name] = static_cast<int>(i);
        unsafeDepth = f.isUnsafe ? 1 : 0;
        BlockStmts(*f.decl->body);
        if (!flow.dead && f.result != voidT)
            Fail("OS2008", f.decl->line, f.decl->col, "`" + f.name + "` can reach its end without returning a value");
        fn = nullptr;
    }

    int Lookup(const std::string& name) const {
        for (auto it = scopes.rbegin(); it != scopes.rend(); ++it) {
            auto f = it->find(name);
            if (f != it->end()) return f->second;
        }
        return -1;
    }
    bool IsImportAlias(const std::string& name) const { return Lookup(name) < 0 && mod->imports.count(name); }

    void BlockStmts(const Stmt& block) {
        scopes.emplace_back();
        for (const auto& s : block.body) Statement(*s);
        scopes.pop_back();
    }
    void Scoped(Stmt& s) {
        scopes.emplace_back();
        Statement(s);
        scopes.pop_back();
    }

    static Flow Merge(const Flow& a, const Flow& b) {
        if (a.dead) return b;
        if (b.dead) return a;
        Flow m;
        std::size_t n = a.set.size() > b.set.size() ? a.set.size() : b.set.size();
        m.set.assign(n, 0);
        for (std::size_t i = 0; i < n; ++i)
            m.set[i] = (i < a.set.size() && a.set[i]) && (i < b.set.size() && b.set[i]);
        return m;
    }
    void MarkSet(int v) {
        if (v < 0) return;
        if (static_cast<std::size_t>(v) >= flow.set.size()) flow.set.resize(static_cast<std::size_t>(v) + 1, 0);
        flow.set[static_cast<std::size_t>(v)] = 1;
    }
    bool IsSet(int v) const {
        return flow.dead || (static_cast<std::size_t>(v) < flow.set.size() && flow.set[static_cast<std::size_t>(v)]);
    }

    void Statement(Stmt& s) {
        switch (s.kind) {
        case StmtKind::Block:
            BlockStmts(s);
            return;
        case StmtKind::Unsafe:
            ++unsafeDepth;
            BlockStmts(s);
            --unsafeDepth;
            return;
        case StmtKind::VarDecl: {
            int prev = Lookup(s.name);
            if (prev >= 0)
                Fail("OS2004", s.nameLine, s.nameCol,
                     "`" + s.name + "` is already defined (line " +
                         std::to_string(fn->vars[static_cast<std::size_t>(prev)].line) + ")");
            const Type* t = nullptr;
            if (s.declType) {
                t = Resolve(*s.declType, *mod);
                if (s.expr) Require(*s.expr, Check(*s.expr, t), t);
            } else {
                t = Check(*s.expr, nullptr);
                if (t == voidT) FailAt("OS2002", *s.expr, "expected a value, found void");
            }
            VarInfo v;
            v.name = s.name;
            v.type = t;
            v.line = s.nameLine;
            s.var = static_cast<int>(fn->vars.size());
            fn->vars.push_back(v);
            scopes.back()[s.name] = s.var;
            if (s.expr) MarkSet(s.var);
            else if (static_cast<std::size_t>(s.var) < flow.set.size()) flow.set[static_cast<std::size_t>(s.var)] = 0;
            return;
        }
        case StmtKind::Assign:
        case StmtKind::IncDec: {
            Expr& target = *s.target;
            bool plain = s.kind == StmtKind::Assign && s.op == "=";
            const Type* t = Target(target, plain);
            if (s.kind == StmtKind::IncDec) {
                if (!t->IsInt()) FailAt("OS2012", target, "`" + s.op + "` needs an integer, found " + t->name);
            } else if (plain) {
                Require(*s.expr, Check(*s.expr, t), t);
            } else {
                std::string op = s.op.substr(0, 1);
                if (t->kind == Type::Kind::Ptr && (op == "+" || op == "-")) {
                    NeedUnsafe(s.line, s.col, "pointer arithmetic");
                    const Type* rt = Check(*s.expr, nullptr);
                    if (!rt->IsInt()) FailAt("OS2002", *s.expr, "expected an integer, found " + rt->name);
                } else {
                    if (!t->IsInt()) FailAt("OS2012", target, "`" + s.op + "` needs an integer, found " + t->name);
                    Require(*s.expr, Check(*s.expr, t), t);
                    if ((op == "/" || op == "%") && s.expr->isConst && s.expr->value == 0)
                        FailAt("OS2015", *s.expr, "division by zero");
                }
            }
            if (target.kind == ExprKind::Name) MarkSet(target.var);
            return;
        }
        case StmtKind::ExprStmt:
            if (s.expr->kind != ExprKind::Call) Fail("OS2013", s.line, s.col, "this statement does nothing");
            Check(*s.expr, nullptr);
            return;
        case StmtKind::If: {
            Condition(*s.expr);
            Flow before = flow;
            Scoped(*s.thenS);
            Flow afterThen = flow;
            flow = before;
            if (s.elseS) Scoped(*s.elseS);
            flow = Merge(afterThen, flow);
            return;
        }
        case StmtKind::While: {
            Condition(*s.expr);
            Flow before = flow;
            Scoped(*s.loop);
            flow = before;
            // Stage 2 has no `break`: `while (true)` is only left by `return`.
            if (s.expr->isConst && s.expr->value != 0) flow.dead = true;
            return;
        }
        case StmtKind::Return: {
            if (fn->result == voidT) {
                if (s.expr)
                    FailAt("OS2017", *s.expr, "`" + fn->name + "` returns nothing: `return` takes no value here");
            } else {
                if (!s.expr) Fail("OS2017", s.line, s.col, "`" + fn->name + "` must return a " + fn->result->name);
                Require(*s.expr, Check(*s.expr, fn->result), fn->result);
            }
            flow.dead = true;
            return;
        }
        }
    }

    void Condition(Expr& e) { Require(e, Check(e, boolT), boolT); }

    void NeedUnsafe(int line, int col, const std::string& what) {
        if (unsafeDepth == 0) Fail("OS2009", line, col, what + " needs an `unsafe` block");
    }

    // The left side of an assignment: a local variable (not a parameter), a field of one, *p or p[i].
    const Type* Target(Expr& e, bool plain) {
        const Expr* root = &e;
        while (root->kind == ExprKind::Field) root = root->kids[0].get();
        if (root->kind == ExprKind::Name) {
            int v = Lookup(root->text);
            if (v < 0) Fail("OS2001", root->line, root->col, "unknown name `" + root->text + "`");
            const VarInfo& vi = fn->vars[static_cast<std::size_t>(v)];
            if (vi.isParam)
                Fail("OS2006", root->line, root->col, "`" + vi.name + "` is a parameter: it can be read, not changed");
            if (&e == root) {
                if (!plain && !IsSet(v))
                    Fail("OS2007", e.line, e.col, "`" + e.text + "` is used before it is set");
                e.var = v;
                e.ty = vi.type;
                return vi.type;
            }
            return Check(e, nullptr);
        }
        if ((root->kind == ExprKind::Unary && root->op == "*") || root->kind == ExprKind::Index)
            return Check(e, nullptr);
        FailAt("OS2019", e, "this cannot be assigned to");
    }

    void Require(const Expr& e, const Type* from, const Type* to) {
        if (from == to) return;
        if (from->IsInt() && to->IsInt() && from->isSigned == to->isSigned && from->size <= to->size) return;
        FailAt("OS2002", e, "expected " + to->name + ", found " + from->name);
    }

    // ---- constants
    bool IsArchConstant(const Expr& e) const {
        return e.kind == ExprKind::Field && e.kids[0]->kind == ExprKind::Name && IsImportAlias(e.kids[0]->text) &&
               mod->imports.at(e.kids[0]->text) == kArchModule && SyscallNumbers().count(e.text);
    }
    // Whole-number literal arithmetic: typed as a whole by the context (design note 2.4).
    bool IsLiteralConst(const Expr& e) const {
        switch (e.kind) {
        case ExprKind::Int: return true;
        case ExprKind::Unary: return e.op == "-" && IsLiteralConst(*e.kids[0]);
        case ExprKind::Binary:
            return e.op != "&&" && e.op != "||" && e.op != "==" && e.op != "!=" && e.op != "<" && e.op != "<=" &&
                   e.op != ">" && e.op != ">=" && IsLiteralConst(*e.kids[0]) && IsLiteralConst(*e.kids[1]);
        case ExprKind::Field: return IsArchConstant(e);
        default: return false;
        }
    }
    static bool Fits(i128 v, const Type* t) {
        int bits = t->size * 8;
        if (t->isSigned) {
            i128 lo = -(static_cast<i128>(1) << (bits - 1));
            i128 hi = (static_cast<i128>(1) << (bits - 1)) - 1;
            return v >= lo && v <= hi;
        }
        return v >= 0 && v <= (static_cast<i128>(1) << bits) - 1;
    }
    i128 Eval(Expr& e, const Type* t) {
        e.ty = t;
        e.isConst = true;
        i128 v = 0;
        switch (e.kind) {
        case ExprKind::Int: {
            for (char c : e.text) {
                v = v * 10 + (c - '0');
                if (v > (static_cast<i128>(1) << 64)) FailAt("OS2003", e, e.text + " does not fit in u64");
            }
            break;
        }
        case ExprKind::Field: v = SyscallNumbers().at(e.text); break;
        case ExprKind::Unary: v = -Eval(*e.kids[0], t); break;
        case ExprKind::Binary: {
            i128 a = Eval(*e.kids[0], t);
            i128 b = Eval(*e.kids[1], e.op == "<<" || e.op == ">>" ? i32 : t);
            const std::string& op = e.op;
            if ((op == "/" || op == "%") && b == 0) FailAt("OS2015", *e.kids[1], "division by zero");
            if ((op == "<<" || op == ">>") && (b < 0 || b >= t->size * 8))
                FailAt("OS2015", *e.kids[1], "shift by " + Dec(b) + " is past the width of " + t->name);
            if (op == "+") v = a + b;
            else if (op == "-") v = a - b;
            else if (op == "*") v = a * b;
            else if (op == "/") v = a / b;
            else if (op == "%") v = a % b;
            else if (op == "&") v = a & b;
            else if (op == "|") v = a | b;
            else if (op == "^") v = a ^ b;
            else if (op == "<<") v = a * (static_cast<i128>(1) << static_cast<int>(b));
            else v = a >> static_cast<int>(b);  // arithmetic on the exact value: floor for negatives, as SAR
            break;
        }
        default: break;
        }
        e.value = v;
        return v;
    }
    const Type* ConstAt(Expr& e, const Type* t) {
        i128 v = Eval(e, t);
        if (!Fits(v, t)) FailAt("OS2003", e, Dec(v) + " does not fit in " + t->name);
        return t;
    }

    // ---- expressions
    const Type* Check(Expr& e, const Type* want) {
        if (IsLiteralConst(e)) return ConstAt(e, want && want->IsInt() ? want : i32);
        const Type* t = CheckInner(e, want);
        e.ty = t;
        return t;
    }

    const Type* Unify(const Expr& e, const Type* a, const Type* b) {
        if (!a->IsInt() || !b->IsInt())
            Fail("OS2012", e.line, e.col, "`" + e.op + "` needs integers, found " + (a->IsInt() ? b : a)->name);
        if (a == b) return a;
        if (a->isSigned != b->isSigned)
            Fail("OS2012", e.line, e.col,
                 "`" + e.op + "` mixes " + a->name + " and " + b->name + ": convert one side with `as`");
        return a->size >= b->size ? a : b;
    }

    const Type* CheckInner(Expr& e, const Type* want) {
        switch (e.kind) {
        case ExprKind::Int: return ConstAt(e, i32);  // not reached: literals are constants
        case ExprKind::Bool:
            e.isConst = true;
            e.value = e.boolValue ? 1 : 0;
            return boolT;
        case ExprKind::Str: return strT;
        case ExprKind::Name: {
            int v = Lookup(e.text);
            if (v < 0) {
                if (mod->funcs.count(e.text))
                    Fail("OS2011", e.line, e.col, "function values are not in the language yet (stage 4)");
                if (mod->imports.count(e.text))
                    Fail("OS2001", e.line, e.col, "`" + e.text + "` is a module, not a value");
                Fail("OS2001", e.line, e.col, "unknown name `" + e.text + "`");
            }
            if (!IsSet(v)) Fail("OS2007", e.line, e.col, "`" + e.text + "` is used before it is set");
            e.var = v;
            return fn->vars[static_cast<std::size_t>(v)].type;
        }
        case ExprKind::Unary: return Unary(e, want);
        case ExprKind::Binary: return Binary(e, want);
        case ExprKind::Call: return Call(e);
        case ExprKind::Field: {
            Expr& base = *e.kids[0];
            if (base.kind == ExprKind::Name && IsImportAlias(base.text))
                Fail("OS2001", e.line, e.col,
                     "`" + base.text + "." + e.text + "` is not in " + mod->imports.at(base.text));
            const Type* bt = Check(base, nullptr);
            if (bt->kind == Type::Kind::Struct) {
                const StructInfo& si = P.structs[static_cast<std::size_t>(bt->structId)];
                for (const FieldInfo& f : si.fields) {
                    if (f.name == e.text) {
                        e.fieldOffset = f.offset;
                        return f.type;
                    }
                }
                Fail("OS2010", e.line, e.col, si.name + " has no field `" + e.text + "`");
            }
            if (bt->kind == Type::Kind::Ptr)
                Fail("OS2010", e.line, e.col, "a pointer has no fields: write (*p)." + e.text);
            if (bt->kind == Type::Kind::Str)
                Fail("OS2010", e.line, e.col, "str has no fields: use Length() and Data()");
            Fail("OS2010", e.line, e.col, bt->name + " has no field `" + e.text + "`");
        }
        case ExprKind::Index: {
            NeedUnsafe(e.line, e.col, "indexing a pointer");
            const Type* bt = Check(*e.kids[0], nullptr);
            if (bt->kind != Type::Kind::Ptr)
                Fail("OS2012", e.line, e.col, "`[ ]` needs a pointer, found " + bt->name + " (arrays come in stage 3)");
            const Type* it = Check(*e.kids[1], nullptr);
            if (!it->IsInt()) FailAt("OS2002", *e.kids[1], "expected an integer, found " + it->name);
            return bt->elem;
        }
        case ExprKind::Cast: return Cast(e);
        case ExprKind::StructLit: return StructLit(e);
        }
        return voidT;
    }

    const Type* Unary(Expr& e, const Type* want) {
        Expr& k = *e.kids[0];
        if (e.op == "-") {
            const Type* t = Check(k, want);
            if (!t->IsInt() || !t->isSigned) Fail("OS2012", e.line, e.col, "`-` needs a signed integer, found " + t->name);
            return t;
        }
        if (e.op == "!") {
            const Type* t = Check(k, boolT);
            if (t != boolT) Fail("OS2012", e.line, e.col, "`!` needs a bool, found " + t->name);
            return boolT;
        }
        if (e.op == "*") {
            NeedUnsafe(e.line, e.col, "`*`");
            const Type* t = Check(k, nullptr);
            if (t->kind != Type::Kind::Ptr) Fail("OS2012", e.line, e.col, "`*` needs a pointer, found " + t->name);
            return t->elem;
        }
        // &x
        NeedUnsafe(e.line, e.col, "`&`");
        Expr* root = &k;
        while (root->kind == ExprKind::Field) root = root->kids[0].get();
        if (root->kind == ExprKind::Name) {
            int v = Lookup(root->text);
            if (v >= 0) {
                if (root == &k) fn->vars[static_cast<std::size_t>(v)].addrTaken = true;
                MarkSet(v);  // its address may be written through
            }
        } else if (!((root->kind == ExprKind::Unary && root->op == "*") || root->kind == ExprKind::Index)) {
            FailAt("OS2019", k, "this has no address: only variables, fields, *p and p[i] have one");
        }
        return PtrTo(Check(k, nullptr));
    }

    const Type* Binary(Expr& e, const Type* want) {
        Expr& l = *e.kids[0];
        Expr& r = *e.kids[1];
        const std::string& op = e.op;
        if (op == "&&" || op == "||") {
            const Type* a = Check(l, boolT);
            if (a != boolT) FailAt("OS2002", l, "expected bool, found " + a->name);
            const Type* b = Check(r, boolT);
            if (b != boolT) FailAt("OS2002", r, "expected bool, found " + b->name);
            return boolT;
        }
        bool cmp = op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=";
        if (cmp) {
            const Type *a = nullptr, *b = nullptr;
            if (IsLiteralConst(l) && !IsLiteralConst(r)) {
                b = Check(r, nullptr);
                a = Check(l, b->IsInt() ? b : nullptr);
            } else {
                a = Check(l, nullptr);
                b = Check(r, a->IsInt() ? a : nullptr);
            }
            if (a->IsInt() || b->IsInt()) {
                Unify(e, a, b);
            } else if (a != b) {
                Fail("OS2012", e.line, e.col, "`" + op + "` compares " + a->name + " and " + b->name);
            } else if (a->kind == Type::Kind::Bool) {
                if (op != "==" && op != "!=") Fail("OS2012", e.line, e.col, "`" + op + "` does not order bool values");
            } else if (a->kind != Type::Kind::Ptr) {
                Fail("OS2012", e.line, e.col, "`" + op + "` cannot compare " + a->name + " values");
            }
            return boolT;
        }
        if (op == "<<" || op == ">>") {
            const Type* a = Check(l, want && want->IsInt() ? want : nullptr);
            if (!a->IsInt()) Fail("OS2012", e.line, e.col, "`" + op + "` needs an integer, found " + a->name);
            const Type* b = Check(r, nullptr);
            if (!b->IsInt()) FailAt("OS2002", r, "expected an integer, found " + b->name);
            if (r.isConst && (r.value < 0 || r.value >= a->size * 8))
                FailAt("OS2015", r, "shift by " + Dec(r.value) + " is past the width of " + a->name);
            return a;
        }
        // + - * / % & | ^
        const Type* t = nullptr;
        if (IsLiteralConst(l)) {
            const Type* b = Check(r, want);
            if (!b->IsInt()) Fail("OS2012", e.line, e.col, "`" + op + "` needs integers, found " + b->name);
            Check(l, b);
            t = b;
        } else {
            const Type* a = Check(l, want);
            if (a->kind == Type::Kind::Ptr && (op == "+" || op == "-")) {
                NeedUnsafe(e.line, e.col, "pointer arithmetic");
                const Type* b = Check(r, nullptr);
                if (!b->IsInt()) FailAt("OS2002", r, "expected an integer, found " + b->name);
                return a;
            }
            if (IsLiteralConst(r)) {
                if (!a->IsInt()) Fail("OS2012", e.line, e.col, "`" + op + "` needs integers, found " + a->name);
                Check(r, a);
                t = a;
            } else {
                t = Unify(e, a, Check(r, want));
            }
        }
        if ((op == "/" || op == "%") && r.isConst && r.value == 0) FailAt("OS2015", r, "division by zero");
        return t;
    }

    const Type* Call(Expr& e) {
        Expr& callee = *e.kids[0];
        std::size_t nargs = e.kids.size() - 1;
        if (callee.kind == ExprKind::Name) {
            const std::string& name = callee.text;
            if (Lookup(name) >= 0) Fail("OS2002", callee.line, callee.col, "`" + name + "` is a variable, not a function");
            if (name == "print" && !mod->funcs.count(name)) {
                if (nargs > 1)
                    Fail("OS2005", callee.line, callee.col, "`print` takes 1 argument, got " + std::to_string(nargs));
                if (nargs == 0) {
                    e.callee = printFn["PrintNewline"];
                    return voidT;
                }
                const Type* t = Check(*e.kids[1], nullptr);
                if (t->IsInt()) e.callee = printFn[t->isSigned ? "PrintI64" : "PrintU64"];
                else if (t == boolT) e.callee = printFn["PrintBool"];
                else if (t == strT) e.callee = printFn["PrintStr"];
                else FailAt("OS2002", *e.kids[1], "`print` takes an integer, a bool or a str, found " + t->name);
                return voidT;
            }
            auto it = mod->funcs.find(name);
            if (it == mod->funcs.end()) Fail("OS2001", callee.line, callee.col, "unknown name `" + name + "`");
            const FuncInfo& g = P.funcs[static_cast<std::size_t>(it->second)];
            if (g.isUnsafe && unsafeDepth == 0)
                Fail("OS2009", callee.line, callee.col,
                     "calling the unsafe function `" + name + "` needs an `unsafe` block");
            if (nargs != g.params.size())
                Fail("OS2005", callee.line, callee.col,
                     "`" + name + "` takes " + Plural(g.params.size(), "argument") + ", got " + std::to_string(nargs));
            for (std::size_t i = 0; i < nargs; ++i) Require(*e.kids[i + 1], Check(*e.kids[i + 1], g.params[i]), g.params[i]);
            e.callee = it->second;
            return g.result;
        }
        // callee is a field: a module member (sys.Syscall3) or a method (s.Length())
        Expr& base = *callee.kids[0];
        const std::string& member = callee.text;
        if (base.kind == ExprKind::Name && IsImportAlias(base.text)) {
            std::string full = base.text + "." + member;
            if (member.size() == 8 && member.compare(0, 7, "Syscall") == 0 && member[7] >= '0' && member[7] <= '6') {
                int n = member[7] - '0';
                if (unsafeDepth == 0)
                    Fail("OS2009", callee.line, base.col, "calling `" + full + "` needs an `unsafe` block");
                if (nargs != static_cast<std::size_t>(n + 1))
                    Fail("OS2005", base.line, base.col,
                         "`" + full + "` takes " + Plural(static_cast<std::size_t>(n + 1), "argument") + ", got " +
                             std::to_string(nargs));
                for (std::size_t i = 0; i < nargs; ++i) Require(*e.kids[i + 1], Check(*e.kids[i + 1], i64), i64);
                e.builtin = kSyscall0 + n;
                return i64;
            }
            Fail("OS2001", callee.line, callee.col, "`" + full + "` is not in " + mod->imports.at(base.text));
        }
        const Type* bt = Check(base, nullptr);
        if (bt == strT && (member == "Length" || member == "Data")) {
            if (nargs != 0)
                Fail("OS2005", callee.line, callee.col, "`" + member + "` takes no arguments, got " + std::to_string(nargs));
            e.builtin = member == "Length" ? kStrLength : kStrData;
            return member == "Length" ? u64 : PtrTo(u8);
        }
        if (bt->kind == Type::Kind::Struct)
            Fail("OS2011", callee.line, callee.col, "methods are not in the language yet (stage 4)");
        Fail("OS2010", callee.line, callee.col, bt->name + " has no method `" + member + "`");
    }

    const Type* Cast(Expr& e) {
        const Type* to = Resolve(*e.type, *mod);
        Expr& k = *e.kids[0];
        const Type* from = nullptr;
        if (IsLiteralConst(k)) {
            // A literal converted with `as` takes the target type when it fits, else the widest that holds it.
            i128 v = Eval(k, i64);
            from = to->IsInt() && Fits(v, to) ? to : Fits(v, i64) ? i64 : u64;
            ConstAt(k, from);
        } else {
            from = Check(k, nullptr);
        }
        if (from == to) return to;
        bool fromInt = from->IsInt() || from == boolT;
        if (to->IsInt() && fromInt) return to;
        bool ptrInt = (to->kind == Type::Kind::Ptr && (from->IsInt() || from->kind == Type::Kind::Ptr)) ||
                      (to->IsInt() && from->kind == Type::Kind::Ptr);
        if (ptrInt) {
            if (unsafeDepth == 0)
                Fail("OS2009", e.line, e.col, "converting between pointers and integers needs an `unsafe` block");
            return to;
        }
        Fail("OS2016", e.line, e.col, "cannot convert " + from->name + " to " + to->name + " with `as`");
    }

    const Type* StructLit(Expr& e) {
        auto it = mod->structs.find(e.text);
        if (it == mod->structs.end()) Fail("OS2001", e.line, e.col, "unknown type `" + e.text + "`");
        const StructInfo& si = P.structs[static_cast<std::size_t>(it->second)];
        std::set<std::string> seen;
        for (std::size_t i = 0; i < e.fieldNames.size(); ++i) {
            const std::string& n = e.fieldNames[i];
            const FieldInfo* f = nullptr;
            for (const FieldInfo& fi : si.fields)
                if (fi.name == n) f = &fi;
            if (!f) Fail("OS2010", e.fieldLines[i], e.fieldCols[i], si.name + " has no field `" + n + "`");
            if (!seen.insert(n).second) Fail("OS2004", e.fieldLines[i], e.fieldCols[i], "field `" + n + "` is set twice");
            Require(*e.kids[i], Check(*e.kids[i], f->type), f->type);
        }
        for (const FieldInfo& fi : si.fields)
            if (!seen.count(fi.name))
                Fail("OS2010", e.line, e.col, "field `" + fi.name + "` of " + si.name + " is not set");
        return si.type;
    }
};

}  // namespace

std::unique_ptr<Program> CheckProgram(std::unique_ptr<ModuleFile> program, std::unique_ptr<ModuleFile> core) {
    auto p = std::make_unique<Program>();
    p->files.push_back(std::move(program));
    p->files.push_back(std::move(core));
    Checker c(*p);
    c.Run();
    return p;
}

}  // namespace native
}  // namespace okayscript
